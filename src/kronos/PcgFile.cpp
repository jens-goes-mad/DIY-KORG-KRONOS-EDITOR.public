#include "PcgFile.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "CombiDecoder.h"
#include "ProgramDecoder.h"

namespace kronos {

namespace {

bool isUpperOrDigit(uint8_t c) {
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// Chunk tags observed in this format (KORG, PCG1, DIV1, SLS1, SLD1, SDB1)
// are all 4 uppercase-alphanumeric characters starting with a letter.
bool looksLikeTag(const uint8_t* p) {
    return p[0] >= 'A' && p[0] <= 'Z' && isUpperOrDigit(p[1]) && isUpperOrDigit(p[2]) && isUpperOrDigit(p[3]);
}

uint32_t readU32BE(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

struct ChunkInfo {
    size_t contentStart = 0;
    size_t contentEnd = 0;
    std::string tag;
};

// Every chunk in this format has a fixed 12-byte header: a 4-char tag, a
// u32be content size, and a 4-byte field of still-unknown purpose ("dwX")
// -- CONFIRMED via docs/external/Synthify-Kronos-PCG-File-Structures.xlsx,
// which independently documents this exact structure ("TAG1, size, dwX,
// Data"). This corrects this project's own earlier model (an AMBIGUOUS
// 4-byte field sometimes preceding the tag, tried at two candidate
// positions) -- the unknown field is not a prefix before the tag at all,
// it's the third word of a fixed header, right after size and right
// before content. See docs/content/format/index.md §1 for the full story of how this
// was found (cross-referencing two independent official/community
// documents against this project's own byte-level findings) and its
// real-world consequence: every top-level chunk's `contentStart` was
// previously computed 4 bytes too early (`p+8`, tag+size only, missing
// dwX), which drifted the whole-file top-level walk (topLevelChunkTags())
// out of sync after the first chunk or two -- see the Internals pane's
// Format Blind Spot notes in STATE.md.
std::optional<ChunkInfo> readChunk(const std::vector<uint8_t>& data, size_t pos, size_t end) {
    if (pos + 12 > end) return std::nullopt;
    if (!looksLikeTag(&data[pos])) return std::nullopt;

    uint32_t size = readU32BE(&data[pos + 4]);
    size_t contentStart = pos + 12;
    size_t contentEnd = contentStart + size;
    if (contentEnd < contentStart || contentEnd > end) return std::nullopt;

    ChunkInfo info;
    info.contentStart = contentStart;
    info.contentEnd = contentEnd;
    info.tag.assign(reinterpret_cast<const char*>(&data[pos]), 4);
    return info;
}

// Depth-first walk collecting every chunk anywhere in the hierarchy whose
// tag satisfies `wanted` (e.g. matches one specific tag, or one of several --
// MBK1/PBK1 Program banks are interleaved in file order under PRG1, so
// collecting "either tag" in one walk is what preserves that order). The
// depth cap is a safety net against pathological/corrupt input, not
// something normal files should hit.
void collectChunks(const std::vector<uint8_t>& data, size_t start, size_t end,
                    const std::function<bool(const std::string&)>& wanted, std::vector<ChunkInfo>& out, int depth) {
    if (depth > 64) return;
    size_t pos = start;
    while (pos + 12 <= end) {
        auto chunk = readChunk(data, pos, end);
        if (!chunk) break;
        if (wanted(chunk->tag)) out.push_back(*chunk);
        collectChunks(data, chunk->contentStart, chunk->contentEnd, wanted, out, depth + 1);
        pos = chunk->contentEnd + (chunk->contentEnd % 2);
    }
}

void collectChunks(const std::vector<uint8_t>& data, size_t start, size_t end, const std::string& wantedTag,
                    std::vector<ChunkInfo>& out, int depth) {
    collectChunks(
        data, start, end, [&wantedTag](const std::string& tag) { return tag == wantedTag; }, out, depth);
}

// The chunks whose dwX carries a checksum in its low byte: the sum of all
// content bytes mod 256 (docs/content/format/index.md §1.3) -- every DATA
// chunk; containers (PCG1, SLS1, SLD1, STL1, PRG1, CMB1, DKT1, WSQ1, DPI1,
// DPS1) and DIV1 have none. Found 2026-12-02 when the first edited full
// backup (K2_20261202.PCG) loaded on the Kronos without its edited banks;
// the Set List chunks (SBK1, SDB1) and the Drum Track pattern chunks were
// added 2026-12-06 after PCG Tools (DaBlick/PCG-Tools, KronosPcgMemory.cs
// FixChecksumValues(): same sum, same byte, lists SBK1 but not SDB1)
// pointed at SBK1. Checked against 18 real PCGs: every one of these matched
// in every unedited file (SBK1 12/12, SDB1 12/12, DPV1 246/246, ...).
// Only when the header's checksum flag (byte 8) is 1, as in every file seen.
bool chunkHasChecksum(const std::string& tag) {
    static const char* const kTags[] = {"MBK1", "PBK1", "CBK1", "DBK1", "WBK1", "GLB1",
                                        "SBK1", "SDB1", "DPN1", "DPD1", "DPV1"};
    for (const char* t : kTags) {
        if (tag == t) return true;
    }
    return false;
}

constexpr size_t kChecksumFlagOffset = 8;

void updateChunkChecksums(std::vector<uint8_t>& data) {
    if (data.size() <= kChecksumFlagOffset || data[kChecksumFlagOffset] != 1) return;
    std::vector<ChunkInfo> chunks;
    collectChunks(data, 16, data.size(), chunkHasChecksum, chunks, 0);
    for (const auto& chunk : chunks) {
        uint8_t sum = 0;
        for (size_t i = chunk.contentStart; i < chunk.contentEnd; ++i) sum = static_cast<uint8_t>(sum + data[i]);
        data[chunk.contentStart - 1] = sum;  // dwX is big-endian: its low byte ends the 12-byte header
    }
}

// DIV1's bank masks -- which Program/Combi banks this file contains (see
// docs/content/format/index.md §2.1). Bit n of `programs` is Program bank n
// (§5.2's index, INT-A..USER-GG), bit n of `combis` Combi bank n (§5.1).
// Confirmed 2026-11-15 against all 17 real PCGs at hand (the set bits always
// count exactly the bank chunks present) and against third-party ground
// truth: Narf's "Ultimate Covers" pack documents its Combis in U-G (K1X
// file, bit 13) / U-F (K2 file, bit 12) and leaves U-G/U-GG free (bits 12
// and 19 clear in both).
constexpr int kProgramBankCount = 20;
constexpr int kCombiBankCount = 14;
constexpr size_t kDiv1ProgramMaskLowOffset = 4;   // u16be, Program banks 0-15
constexpr size_t kDiv1ProgramMaskHighOffset = 8;  // u16be, Program banks 16-19 in bits 0-3
constexpr size_t kDiv1CombiMaskOffset = 12;       // u16be, Combi banks 0-13

uint16_t readU16BE(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

struct BankMasks {
    uint32_t programs = 0;
    uint32_t combis = 0;
};

std::optional<BankMasks> readBankMasks(const std::vector<uint8_t>& data) {
    std::vector<ChunkInfo> div1;
    collectChunks(data, 16, data.size(), "DIV1", div1, 0);
    if (div1.empty() || div1[0].contentStart + kDiv1CombiMaskOffset + 2 > div1[0].contentEnd) return std::nullopt;
    const uint8_t* p = &data[div1[0].contentStart];
    BankMasks masks;
    masks.programs = (uint32_t(readU16BE(p + kDiv1ProgramMaskHighOffset)) << 16) | readU16BE(p + kDiv1ProgramMaskLowOffset);
    masks.programs &= (1u << kProgramBankCount) - 1;
    masks.combis = readU16BE(p + kDiv1CombiMaskOffset) & ((1u << kCombiBankCount) - 1);
    return masks;
}

// The bank number of each bank chunk, in file order: the n-th chunk is the
// n-th set bit of DIV1's mask. Falls back to file position (the only reading
// this project had before DIV1 was decoded) when there's no mask or it
// doesn't count exactly `chunkCount` banks.
std::vector<int> bankNumbersOf(std::optional<uint32_t> mask, int bankCount, size_t chunkCount) {
    std::vector<int> numbers;
    if (mask) {
        for (int bank = 0; bank < bankCount; ++bank) {
            if (*mask & (1u << bank)) numbers.push_back(bank);
        }
    }
    if (numbers.size() != chunkCount) {
        numbers.clear();
        for (size_t i = 0; i < chunkCount; ++i) numbers.push_back(static_cast<int>(i));
    }
    return numbers;
}

// Every bank chunk (SDB1, SBK1, PBK1/MBK1, CBK1, ...) starts with three
// u32be -- record count, record size, bank ID -- and its records follow
// (format doc §2.2): content size == 12 + count * size in every real file.
// Reading from +8 instead (this project until 2026-12-09) framed every
// record 4 bytes early, see STATE.md #131.
constexpr size_t kBankHeaderSize = 12;

// A Set List name record (SDB1): 24-byte null-padded ASCII name + a 4-byte
// trailer -- `28 0f 01 00` on the Set List's own record, `1e 02 00 00` on
// every slot (all 128, in every real file checked). Only the name is ever
// written; the trailer stays.
constexpr size_t kRecordSize = 28;
constexpr size_t kNameLength = 24;

std::string readRecordName(const uint8_t* data, size_t off, size_t end) {
    if (off + kRecordSize > end) return {};
    const uint8_t* nameStart = data + off;
    const uint8_t* nameEnd = data + off + kNameLength;
    const uint8_t* nul = std::find(nameStart, nameEnd, uint8_t{0});
    return std::string(reinterpret_cast<const char*>(nameStart), static_cast<size_t>(nul - nameStart));
}

// SBK1 per-Set-List block, per Korg's SetList.txt ("Number Of Bytes =
// 69416"): the Set List name (24 bytes), 128 slots of 542 bytes, then 16
// bytes of Set List EQ / control-surface settings (69400-69415). A slot is
// its name (0-23, the same text as SDB1's name record in every real file
// checked), the performance params (24-29) and a 512-byte Comment (30).
// Matches the offsets first found by diffing setlist_test.PCG and
// test_1.PCG (docs/content/format/index.md §4.3-4.4) -- until 2026-12-09
// this code read each slot 12 bytes late (a 40-byte "header" + records
// framed 4 bytes early, STATE.md #131), so its "record" ran into the next
// slot's name.
//
// +24 and +29 are each shared by two fields, and +25 by two more --
// Font size and Transpose are packed a few bits at a time into otherwise-
// unrelated bytes (Type+Color, Bank), presumably because this format
// predates spare bytes being cheap. Every mask below exists so reading
// (or writing) one field never touches bits that belong to another.
constexpr size_t kSbkSetlistNameSize = 24;
constexpr size_t kSbkTrailerSize = 16;
constexpr size_t kSbkRecordSize = 542;
constexpr size_t kSbkTypeColorOffset = 24;  // bits0-1: Type (0=Combi/1=Program/2=Song); bits2-5: (color-1); bits6-7: Font size low 2 bits
constexpr uint8_t kSbkTypeMask = 0x03;           // bits 0-1 -- Performance Type, confirmed 2 bits wide via
                                                  // docs/external/KORG/SetList.txt (2026-08-08), not the single
                                                  // bit this project originally assumed -- see docs/content/format/index.md
constexpr uint8_t kSbkTypeColorMask = 0x3F;      // bits 0-5 -- Type+Color's own bits
constexpr uint8_t kSbkFontSizeLowMask = 0xC0;    // bits 6-7 of +24
constexpr size_t kSbkBankOffset = 25;       // bits0-4: bank; bits5-7: Transpose high 3 bits
constexpr uint8_t kSbkBankMask = 0x1F;           // bits 0-4 -- Bank's own bits
constexpr uint8_t kSbkTransposeHighMask = 0xE0;  // bits 5-7 of +25
constexpr size_t kSbkNumberOffset = 26;
constexpr size_t kSbkHoldTimeOffset = 27;  // stored value = Hold Time + 1
constexpr size_t kSbkVolumeOffset = 28;
constexpr size_t kSbkFontTransposeOffset = 29;   // bit4: Font size high bit; bits5-7: Transpose low 3 bits; bit3 and bits0-2 still unexplained, see docs/content/format/index.md
constexpr uint8_t kSbkFontSizeHighMask = 0x10;   // bit 4 of +29
constexpr uint8_t kSbkTransposeLowMask = 0xE0;   // bits 5-7 of +29
constexpr size_t kSbkCommentOffset = 30;
// 512 bytes, confirmed via docs/external/KORG/SetList.txt (2026-08-08) --
// the rest of the slot -- it runs to the slot's very end (30 + 512 = 542).
// (Read 12 bytes late until 2026-12-09, the slot name's two halves looked
// like 12 unexplained bytes at each end, STATE.md #131.)
// Getting this wrong isn't just a decode inaccuracy: the encoder
// (frontend/components/kronos/setlist-editor-comment-and-font.js) writes
// into this same span, so a too-generous bound here risked a long comment overwriting
// whatever those trailing 12 bytes actually are.
constexpr size_t kSbkCommentMaxLength = 512;

// The Comment field can contain embedded \r\n line breaks, so unlike
// readRecordName() this only stops at a genuine NUL byte, not otherwise.
// Scans up to kSbkCommentMaxLength bytes, the largest this field could
// possibly be.
std::string readComment(const uint8_t* data, size_t songOff, size_t end) {
    size_t start = songOff + kSbkCommentOffset;
    size_t recordEnd = songOff + kSbkCommentOffset + kSbkCommentMaxLength;
    if (start >= end) return {};
    const uint8_t* commentStart = data + start;
    const uint8_t* scanEnd = data + std::min(recordEnd, end);
    const uint8_t* nul = std::find(commentStart, scanEnd, uint8_t{0});
    return std::string(reinterpret_cast<const char*>(commentStart), static_cast<size_t>(nul - commentStart));
}

SlotParams readSlotParams(const uint8_t* data, size_t songOff, size_t end) {
    SlotParams params;
    if (songOff + kSbkFontTransposeOffset + 1 > end) return params;  // leaves found=false

    uint8_t typeColor = data[songOff + kSbkTypeColorOffset];
    uint8_t bankByte = data[songOff + kSbkBankOffset];
    uint8_t fontTransposeByte = data[songOff + kSbkFontTransposeOffset];

    // Was `(typeColor & 0x01) != 0` -- only bit 0. Confirmed 2 bits wide
    // (0=Combi/1=Program/2=Song) via docs/external/KORG/SetList.txt
    // (2026-08-08) -- isProgram still only distinguishes "is this a
    // Program slot" (true for exactly type==1), so a Song slot (type==2)
    // isn't separately represented here yet (nothing else in this app
    // handles a third slot type), but the read is now correct rather than
    // accidentally-right: the old bit-0-only check would have also
    // treated the unused/invalid value 3 as a Program.
    params.isProgram = (typeColor & kSbkTypeMask) == 1;
    params.color = ((typeColor & kSbkTypeColorMask) >> 2) + 1;
    // A raw bank code, not a file-order index -- see SlotParams::rawBankCode.
    // CORRECTED 2026-10-31: was used directly as a PBK1 index, which only
    // happens to hold for INT-A..F (code == index). Preload Set List slot 10
    // (K1/PRELOAD.PCG) stores code 24 = USER-AA 039 "Human Beat Box Kit" and
    // showed as a bare "24 039"; USER-A..C (codes 17-19) even resolved to the
    // wrong Program (USER-EE..GG) in files with all 20 banks.
    params.rawBankCode = bankByte & kSbkBankMask;
    params.bank = params.isProgram ? programBankForConfirmedTimbreCode(params.rawBankCode) : params.rawBankCode;
    params.number = data[songOff + kSbkNumberOffset];
    params.holdTime = static_cast<int>(data[songOff + kSbkHoldTimeOffset]) - 1;
    params.volume = data[songOff + kSbkVolumeOffset];

    // Font size: 3 bits, low 2 in +12's top bits, high 1 in +17 bit 4 --
    // see docs/content/format/index.md §4.4. Enum order (S,XS,M,L,XL) matches this
    // value directly, no further lookup needed.
    int fontSizeValue = ((fontTransposeByte & kSbkFontSizeHighMask) ? 4 : 0) |
                         ((typeColor & 0x80) ? 2 : 0) | ((typeColor & 0x40) ? 1 : 0);
    params.fontSize = static_cast<FontSize>(fontSizeValue);

    // Transpose: 6-bit two's complement, high 3 bits in +13's top bits,
    // low 3 bits in +17's top bits -- see docs/content/format/index.md §4.4.
    int unsigned6 = ((bankByte & kSbkTransposeHighMask) >> 2) | ((fontTransposeByte & kSbkTransposeLowMask) >> 5);
    params.transpose = unsigned6 >= 32 ? unsigned6 - 64 : unsigned6;

    params.found = true;
    return params;
}

}  // namespace

// Confirmed via real Combi samples the project owner provided directly,
// cross-checked against an independent external reference (DaBlick/
// PCG-Tools' "PCG Structure Kronos.txt", see docs/references/) -- both
// sources agree at every point they overlap (INT-A/B/C, and USER-F's code
// independently explaining a byte this project had first read from its own
// sample but the project owner had misremembered the Program number for).
// See docs/content/format/index.md's "Combi Timbre references" section for the full
// derivation. Every entry below is a directly-verified byte value, from one
// source or the other -- not an extrapolation.
//
// `programBankIndex` is this project's own PBK1 file-order Program bank
// index (ProgramInfo::bank, see docs/content/format/index.md §5.2); `rawBankCode` is the
// completely separate number a Combi Timbre slot's own byte actually
// stores (TimbreRef::rawBankCode). The two coincide for INT-A..D (both use
// 0..3) but diverge for every other confirmed bank -- one shared table so
// isConfirmedTimbreProgramBank() and the two Combi-usage functions below
// can't drift out of sync with each other as more codes get confirmed
// later.
//
// NO `name` FIELD, DELIBERATELY (2026-08-11): a bank's display name is a
// pure function of its `programBankIndex` -- `frontend/pane.js`'s
// PROGRAM_BANK_NAMES array is this project's one and only source of truth
// for that (see its own doc comment, and PcgFile.h's note above
// datasetInternals()). This table used to also carry a `name` string
// per entry, redundant with PROGRAM_BANK_NAMES for every index that
// appears in both -- which is exactly how the two drifted out of sync
// this same day: this table's indices got corrected (USER-A/D/F/AA
// 8/11/13/14 -> 6/9/11/13, see git history) without anyone noticing
// PROGRAM_BANK_NAMES still had the old wrong order, since nothing forced
// the two to agree. Removed the field instead of just re-syncing the
// strings, so there is now exactly one place that spells out "index 6 =
// USER-A" -- timbreBankName() below only resolves names that have NO
// confirmed index (kConfirmedTimbreBankNamesOnly); for everything in this
// table, `frontend/library.js`'s formatTimbreRef() looks up
// PROGRAM_BANK_NAMES[programBankIndex] instead of reading a name sent over
// the bridge.
//
// CORRECTED 2026-08-10: USER-A/D/F/AA's programBankIndex values below were
// originally 8/11/13/14 -- an extrapolation from the INT-A..D anchors that
// assumed INT ran A..G (7 banks, indices 0..6) with USER-A starting at
// index 8. Real hardware + a real file both contradicted this: the project
// owner confirmed GM and g(d) are NOT stored PBK1/MBK1 chunks at all (no
// "INT-G" bank exists), and confirmed real Program names at file-order
// index 6 ("Doubled Screamer") and index 9/11/13 ("Vibraphone 2"/"Harmonic
// Bass/Lead"/"The Temple SW1") match USER-A/D/F/AA position 0 on real
// hardware -- see setlist_test_2.PCG, index 6 record 47 = "EXi Overdrive
// Organ", exactly the Program the project owner said Combi U-A 016 Timbre 2
// (raw bank 17, raw number 47) should resolve to (the app had been showing
// "Xfade StagePianoATK Kn5", index 8 record 47, before this fix). The real
// scheme is 6 INT-A..F (index 0..5) + 7 USER-A..G (index 6..12, raw code
// 17..23) + 7 USER-AA..GG (index 13..19, raw code 24..30) = 20 banks total.
//
// ALL 20 PROGRAM BANK INDICES CONFIRMED (2026-08-11): the project owner
// checked position-0 of every single one of the 20 Program banks against
// real hardware at once (see PROGRAM_BANK_NAMES's own doc comment in
// frontend/pane.js and docs/content/format/index.md §5.2), which is what
// caught PROGRAM_BANK_NAMES's OWN copy of this same bug (it still had the
// old 8/11/13/14-style indices, separately from this table -- see
// kConfirmedTimbreBanks's "NO name FIELD" note below for the dedup fix
// that followed). One side effect: every remaining entry that used to sit
// in the now-removed kConfirmedTimbreBankNamesOnly table (INT-F/USER-B/C/
// CC/DD -- confirmed by raw code via a real Combi Timbre check, but
// without a confirmed index) now HAS a confirmed index too, since §5.2's
// full order is known -- promoted here. INT-F=5 was double-checked
// directly: Combi U-A 002 Timbre 2 (raw bank 5, raw number 71) had been
// showing no Program name at all (the exact same "confirmed name, no
// index" bug this promotion fixes) -- index 5/record 71 in
// setlist_test_2.PCG reads "Vokal Dancing", matching what the project
// owner found on the real unit ("Vocal Dancing").
//
// CORRECTED 2026-08-14, RETRACTING a 2026-08-11 misreading: this table
// briefly had `{10, 4}` (claiming raw code 4 = USER-E, "a genuine
// surprise" breaking every other single-letter USER bank's contiguous
// 17-23 block). That was wrong -- the project owner re-checked the exact
// same real Combi (I-A 000 "K-Lab: Katja's House" Timbre 7, raw bytes
// program=61/bank=4, byte-identical to before) and confirmed real hardware
// actually shows `INT-E`, not `USER-E`, for that reference. So there was
// no anomaly at all: `INT-A..F` are simply raw codes 0-5 in order (index
// == code for all six, the same coincidence as `INT-A..D`), exactly what
// the "obvious" extrapolation always said. `USER-E` (raw code 21) is
// confirmed separately, via a different real Combi (I-A 001 "Stradivarius
// Goes POP" Timbre 7, program=73/bank=21) -- and 21 turns out to be
// exactly the "obvious" gap in `USER-A..G`'s 17-23 block after all
// (A=17,B=18,C=19,D=20,E=21,F=22,G=23, fully contiguous, no anomaly there
// either). Left as a methodology note, not scrubbed from history: the
// original "genuine surprise" framing was itself the actual mistake here,
// caught only because the project owner re-verified a specific real
// hardware reading rather than trusting the first transcription -- exactly
// the kind of double-check this project's whole method depends on.
//
// USER-BB (raw code 25) and USER-EE (raw code 28) fit the expected `+11`-
// offset double-letter pattern exactly and were confirmed independently,
// via the same "K-Lab: Katja's House" Combi's Timbre 9 (program=29/bank=25)
// and Combi U-A 014 "KARMA Org 1'2'3  Piano 4" Timbre 7 (program=1/bank=28).
//
// ALL 20 PROGRAM BANK INDICES NOW HAVE A CONFIRMED RAW CODE (2026-08-14):
// USER-FF (index 18) was the last gap -- confirmed via Combi U-A 090 "Days
// like this" Timbre 1/2 (program=87/bank=29, program=85/bank=29 in
// setlist_test_2.PCG), fitting the expected `+11` offset exactly (this
// time actually correct, unlike the INT-E/USER-E episode above). This
// table is now complete: every Program bank has a known raw Combi Timbre
// code, and vice versa.
struct ConfirmedTimbreBank {
    int programBankIndex;
    int rawBankCode;
};
constexpr ConfirmedTimbreBank kConfirmedTimbreBanks[] = {
    {0, 0},   {1, 1},   {2, 2},   {3, 3},   {4, 4},
    {5, 5},   {6, 17},  {7, 18},  {8, 19},  {9, 20},
    {10, 21}, {11, 22}, {12, 23}, {13, 24}, {14, 25},
    {15, 26}, {16, 27}, {17, 28}, {18, 29}, {19, 30},
};

// Was a `name` field, DELIBERATELY REMOVED (2026-08-11): a bank's display
// name is a pure function of its `programBankIndex` --
// `frontend/pane.js`'s PROGRAM_BANK_NAMES array is this project's one and
// only source of truth for that (see its own doc comment, and PcgFile.h's
// note above datasetInternals()). This table used to also carry a `name`
// string per entry, redundant with PROGRAM_BANK_NAMES for every index that
// appears in both -- which is exactly how the two drifted out of sync the
// same day: this table's indices got corrected (USER-A/D/F/AA 8/11/13/14
// -> 6/9/11/13, see git history) without anyone noticing PROGRAM_BANK_NAMES
// still had the old wrong order, since nothing forced the two to agree.
// Removed the field instead of just re-syncing the strings, so there is
// now exactly one place that spells out "index 6 = USER-A" --
// `frontend/library.js`'s formatTimbreRef() looks up
// PROGRAM_BANK_NAMES[programBankIndex] for every entry in this table.
struct ConfirmedTimbreBankName {
    int rawBankCode;
    const char* name;
};
// REINTRODUCED 2026-08-12 -- removed on 2026-08-11 as permanently empty
// (every prior name-only entry had gained a confirmed index once §5.2's
// full order was known), with a note that a code needing this again was
// "unlikely but not structurally impossible." It happened: raw code 6 is
// `GM`, confirmed via a real Combi (U-A 030 "Bad Name" Timbre 2,
// program=91/bank=6 in setlist_test_2.PCG, matching the project owner's
// hardware report exactly). Unlike every previous name-only entry, GM is
// NOT "not yet confirmed" -- it's PERMANENTLY indexless: GM is fixed
// MIDI-spec content, not one of the 20 stored PBK1/MBK1 Program banks at
// all (§5.2/§5.4), so there is no PBK1 file-order index for it to ever
// gain, and it must never move to kConfirmedTimbreBanks above no matter
// how much more evidence accumulates. No Program NAME is shown for a GM
// reference either (formatTimbreRef() in library.js only looks up a name
// via the `programs` array, which has nothing for GM) -- showing one would
// need a hardcoded General MIDI instrument-name table, a real but separate
// feature decision, not implied by just labeling the bank.
//
// G(1)..G(4) (codes 7-10), confirmed 2026-08-12 the same way -- sit right
// after GM (6) as a contiguous block, consistent with the project owner's
// earlier real-hardware note that the Program bank browser shows "GM" then
// "g(d)" right after INT-F (§5.2) -- these are very likely that "g(d)"
// family, though this project doesn't know Korg's own official name/
// meaning for G(1)..G(4) specifically (four separate GM-variant/drum-kit
// banks? not guessing). Same permanently-indexless treatment as GM: no
// Program name, no jump button. The project owner also reported the
// specific Program names found there (program 122/"123": "Rain"/
// "Thunder"/"Wind"/"Stream" for G(1)/G(2)/G(3)/G(4) respectively) --
// useful as verification that these are real, distinct, content-bearing
// banks, but NOT stored anywhere in this codebase (no per-program name
// table exists for these -- same "separate feature decision" as GM's own
// instrument names above).
//
// g(5)/g(6)/g(7)/g(9) (codes 11/12/13/15), confirmed 2026-08-13 the same
// way -- extend the same contiguous block right past G(4), no gap (g(8),
// code 14, hasn't been checked yet -- not assumed just because the rest of
// the run fits). Lowercase here, matching exactly what the project owner
// reported this time (G(1)..G(4) were reported uppercase) -- kept
// verbatim rather than normalized, since neither this project nor the
// project owner has confirmed which casing (if either consistently) the
// real Kronos UI actually uses. The reported Program names ("Bubble"/
// "Seashore"/"Jetplane"/"Polyphonic Synth") continuing right after G(4)'s
// "Stream" in a nature/SFX theme is suggestive of a General MIDI 2 SFX
// Kit note sequence (Rain/Thunder/Wind/Stream/Bubbles/... is a real,
// externally documented GM2 order) -- worth noting, not asserted as
// confirmed without checking that specific external spec directly.
constexpr ConfirmedTimbreBankName kConfirmedTimbreBankNamesOnly[] = {
    {6, "GM"},      // confirmed 2026-08-12 against real hardware -- permanently indexless, see doc comment above
    {7, "G(1)"},    // confirmed 2026-08-12 against real hardware -- permanently indexless, see doc comment above
    {8, "G(2)"},    // confirmed 2026-08-12 against real hardware -- permanently indexless, see doc comment above
    {9, "G(3)"},    // confirmed 2026-08-12 against real hardware -- permanently indexless, see doc comment above
    {10, "G(4)"},   // confirmed 2026-08-12 against real hardware -- permanently indexless, see doc comment above
    {11, "g(5)"},   // confirmed 2026-08-13 against real hardware -- permanently indexless, see doc comment above
    {12, "g(6)"},   // confirmed 2026-08-13 against real hardware -- permanently indexless, see doc comment above
    {13, "g(7)"},   // confirmed 2026-08-13 against real hardware -- permanently indexless, see doc comment above
    {15, "g(9)"},   // confirmed 2026-08-13 against real hardware -- permanently indexless, see doc comment above
};

std::string timbreBankName(int rawBankCode) {
    for (const auto& b : kConfirmedTimbreBankNamesOnly) {
        if (b.rawBankCode == rawBankCode) return b.name;
    }
    return "";
}

// Internal linkage -- only this file translates a Program bank INTO a raw
// Timbre code (combiUsagesForProgram()/combiUsageCounts()/repointing below).
//
// The confirmed Timbre raw bank code for a PBK1 file-order Program bank
// index, or -1 if that bank isn't independently confirmed yet -- see
// kConfirmedTimbreBanks above.
static int confirmedTimbreCodeForProgramBank(int programBank) {
    for (const auto& b : kConfirmedTimbreBanks) {
        if (b.programBankIndex == programBank) return b.rawBankCode;
    }
    return -1;
}

// Reverse of the above -- declared in PcgFile.h, see its doc comment there.
int programBankForConfirmedTimbreCode(int rawBankCode) {
    for (const auto& b : kConfirmedTimbreBanks) {
        if (b.rawBankCode == rawBankCode) return b.programBankIndex;
    }
    return -1;
}

bool isConfirmedTimbreProgramBank(int programBank) { return confirmedTimbreCodeForProgramBank(programBank) >= 0; }

// Groups records (ProgramInfo/CombiInfo) sharing a contentHash -- the one
// implementation behind findDuplicatePrograms()/findDuplicateCombis().
// Groups of 2+ only, each sorted by (bank, number), and the groups
// themselves sorted by their first member: unordered_map iteration order
// isn't deterministic run-to-run, so callers (and tests) see a stable order.
// Entries `isEmptySlot` matches by name (an untouched or cleared "Init
// Program"/"Init Combi" slot) are left out: real backups hold hundreds of
// byte-identical empty slots, which only buried the real duplicates and
// gave nothing worth resolving (2026-10-11, per direct request).
namespace {
}  // namespace

template <class Info>
static std::vector<std::vector<Info>> groupByContentHash(const std::vector<Info>& items, bool (*isEmptySlot)(const std::string&)) {
    auto bySlot = [](const Info& a, const Info& b) { return a.bank != b.bank ? a.bank < b.bank : a.number < b.number; };
    std::unordered_map<uint64_t, std::vector<Info>> byHash;
    for (const auto& item : items) {
        if (!isEmptySlot(item.name)) byHash[item.contentHash].push_back(item);
    }

    std::vector<std::vector<Info>> groups;
    for (auto& [hash, group] : byHash) {
        if (group.size() < 2) continue;
        std::sort(group.begin(), group.end(), bySlot);
        groups.push_back(std::move(group));
    }
    std::sort(groups.begin(), groups.end(), [&](const auto& a, const auto& b) { return bySlot(a.front(), b.front()); });
    return groups;
}

// Replaces the cached entry at info's (bank, number), or appends it if that
// slot had none -- shared by refreshProgramInfo()/refreshCombiInfo().
template <class Info>
static void upsertAtSlot(std::vector<Info>& items, Info info) {
    auto it = std::find_if(items.begin(), items.end(),
                           [&](const Info& x) { return x.bank == info.bank && x.number == info.number; });
    if (it != items.end()) *it = std::move(info);
    else items.push_back(std::move(info));
}

bool PcgFile::load(const std::string& path, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "Could not open file: " + path;
        return false;
    }

    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return loadFromMemory(std::move(data), error);
}

bool PcgFile::save(const std::string& path, std::string& error) {
    if (data_.empty()) {
        error = "No file loaded";
        return false;
    }

    // The banks' checksums go stale with every record write; the Kronos
    // drops a bank whose checksum doesn't match. Unedited banks keep theirs.
    updateChunkChecksums(data_);

    std::ofstream file(path, std::ios::binary);
    if (!file) {
        error = "Could not open file for writing: " + path;
        return false;
    }

    file.write(reinterpret_cast<const char*>(data_.data()), static_cast<std::streamsize>(data_.size()));
    if (!file) {
        error = "Failed writing to file: " + path;
        return false;
    }

    dirty_ = false;  // now on disk -- see isDirty()
    return true;
}

bool PcgFile::loadFromMemory(std::vector<uint8_t> data, std::string& error) {
    setlists_.clear();
    sdbSongsStart_.clear();
    dirty_ = false;  // a freshly loaded file is never dirty -- see isDirty()
    ++editCount_;    // but every byte may have changed -- bumped, never reset, see editCount()

    if (data.size() < 16 || std::memcmp(data.data(), "KORG", 4) != 0) {
        error = "Not a KORG PCG/SNG file (missing 'KORG' magic)";
        return false;
    }

    // SDB1 is optional -- Set Lists are just one of several categories the
    // Kronos's own backup dialog lets you include/exclude, and third-party
    // sound-bank-only PCG distributions routinely omit them entirely.
    // Confirmed against two real donated files (HALEN-SPLIT.PCG, JMJ KRONOS
    // 2.PCG) with zero SLS1/SDB1/SBK1 anywhere in the hierarchy -- just
    // PRG1/CBK1 (one also has WSQ1/DPI1 Drum Sample data), no Set Lists at
    // all. Both failed to load entirely before this fix, since every other
    // real file this project had tested against so far happened to include
    // at least one Set List. No SDB1 chunk just means zero Set Lists to
    // show; the loop below already no-ops on an empty `sdbChunks`, so
    // nothing else needs to change to support this.
    std::vector<ChunkInfo> sdbChunks;
    collectChunks(data, 16, data.size(), "SDB1", sdbChunks, 0);

    // A single SDB1 chunk holds all of the unit's Set Lists (128 on a real
    // Kronos), not just one -- see README.md for how this was derived by
    // searching the file for known song/Set List names.
    for (const auto& sdb : sdbChunks) {
        if (sdb.contentStart + kBankHeaderSize > sdb.contentEnd) continue;

        uint32_t numSetlists = readU32BE(&data[sdb.contentStart]);
        uint32_t bytesPerSetlist = readU32BE(&data[sdb.contentStart + 4]);
        size_t setlistsStart = sdb.contentStart + kBankHeaderSize;

        constexpr uint32_t kSongsPerSetlist = 128;  // 1 name record + 128 song records per Set List
        if (bytesPerSetlist != (kSongsPerSetlist + 1) * kRecordSize) continue;  // doesn't match the known layout
        if (setlistsStart + static_cast<size_t>(bytesPerSetlist) * numSetlists > data.size()) continue;

        for (uint32_t s = 0; s < numSetlists; ++s) {
            size_t setlistOff = setlistsStart + static_cast<size_t>(s) * bytesPerSetlist;

            Setlist setlist;
            setlist.index = static_cast<int>(s);
            setlist.name = readRecordName(data.data(), setlistOff, data.size());

            size_t songsStart = setlistOff + kRecordSize;
            for (uint32_t k = 0; k < kSongsPerSetlist; ++k) {
                size_t songOff = songsStart + static_cast<size_t>(k) * kRecordSize;
                Song song;
                song.index = static_cast<int>(k);
                song.name = readRecordName(data.data(), songOff, data.size());
                setlist.songs.push_back(std::move(song));
            }

            setlists_.push_back(std::move(setlist));
            sdbSongsStart_.push_back(songsStart);
        }
    }

    // SBK1 (nested inside SLS1 > STL1) holds the real per-slot parameters --
    // Program/Combi/bank/number/Hold Time/Volume/Color. Optional: if it's
    // missing or doesn't match the known layout, Set List names from SDB1
    // above still work fine, just without these extra fields (params.found
    // stays false). See README.md for how this chunk was found and decoded.
    std::vector<ChunkInfo> sbkChunks;
    collectChunks(data, 16, data.size(), "SBK1", sbkChunks, 0);

    sbkSongsStart_.assign(setlists_.size(), static_cast<size_t>(-1));

    for (const auto& sbk : sbkChunks) {
        if (sbk.contentStart + kBankHeaderSize > sbk.contentEnd) continue;

        uint32_t numSetlists = readU32BE(&data[sbk.contentStart]);
        uint32_t bytesPerSetlist = readU32BE(&data[sbk.contentStart + 4]);
        size_t setlistsStart = sbk.contentStart + kBankHeaderSize;

        constexpr uint32_t kSongsPerSetlist = 128;
        if (bytesPerSetlist != kSbkSetlistNameSize + kSongsPerSetlist * kSbkRecordSize + kSbkTrailerSize) continue;
        if (setlistsStart + static_cast<size_t>(bytesPerSetlist) * numSetlists > data.size()) continue;

        for (uint32_t s = 0; s < numSetlists && s < setlists_.size(); ++s) {
            size_t setlistOff = setlistsStart + static_cast<size_t>(s) * bytesPerSetlist;
            size_t songsStart = setlistOff + kSbkSetlistNameSize;

            sbkSongsStart_[s] = songsStart;

            auto& songs = setlists_[s].songs;
            for (uint32_t k = 0; k < kSongsPerSetlist && k < songs.size(); ++k) {
                size_t songOff = songsStart + static_cast<size_t>(k) * kSbkRecordSize;
                songs[k].params = readSlotParams(data.data(), songOff, data.size());
                songs[k].comment = readComment(data.data(), songOff, data.size());
            }
        }
    }

    // CBK1 (Combi banks, nested CMB1 > CBK1) -- cross-referenced by each
    // slot's bank/number to show the instrument's real name. Confirmed
    // against known real names the project owner pointed out directly
    // (e.g. "Dont stop believin" as a Combi record matching its Set List
    // slot exactly). Optional, same as SBK1: missing/malformed just leaves
    // instrumentName empty rather than failing the whole load.
    //
    // Decoded via a standalone per-record decoder
    // (src/kronos/CombiDecoder.h), same pattern as Programs below --
    // combiBankLocations_ records each bank's location so decodeCombi()
    // can re-decode any single Combi on demand later, straight from the
    // retained raw bytes (data_, set at the end of this function).
    std::vector<ChunkInfo> cbkChunks;
    collectChunks(data, 16, data.size(), "CBK1", cbkChunks, 0);

    // A file can leave banks out anywhere, not just at the end (Narf's
    // "Ultimate Covers" pack: no USER-G between USER-F and USER-AA) -- each
    // chunk's bank number comes from DIV1, see bankNumbersOf().
    const auto bankMasks = readBankMasks(data);
    const auto combiBankNumbers = bankNumbersOf(
        bankMasks ? std::optional<uint32_t>(bankMasks->combis) : std::nullopt, kCombiBankCount, cbkChunks.size());

    combis_.clear();
    combiBankLocations_.clear();
    std::vector<std::vector<std::string>> combiBankNames;  // [bank][number]

    for (size_t chunkIdx = 0; chunkIdx < cbkChunks.size(); ++chunkIdx) {
        const auto& chunk = cbkChunks[chunkIdx];
        const int bank = combiBankNumbers[chunkIdx];
        if (chunk.contentStart + kBankHeaderSize > chunk.contentEnd) continue;

        uint32_t numRecords = readU32BE(&data[chunk.contentStart]);
        uint32_t bytesPerRecord = readU32BE(&data[chunk.contentStart + 4]);
        size_t recordsStart = chunk.contentStart + kBankHeaderSize;

        if (bytesPerRecord == 0) continue;
        if (recordsStart + static_cast<size_t>(bytesPerRecord) * numRecords > chunk.contentEnd) continue;

        if (bank >= static_cast<int>(combiBankLocations_.size())) combiBankLocations_.resize(bank + 1);
        combiBankLocations_[bank] = {recordsStart, numRecords, bytesPerRecord, /*present=*/true};

        for (uint32_t i = 0; i < numRecords; ++i) {
            size_t off = recordsStart + static_cast<size_t>(i) * bytesPerRecord;
            const uint8_t* record = &data[off];
            const CombiInfo& fields =
                combis_.emplace_back(decodeCombiInfo(record, bytesPerRecord, bank, static_cast<int>(i)));

            if (fields.bank >= static_cast<int>(combiBankNames.size())) combiBankNames.resize(fields.bank + 1);
            if (fields.number >= static_cast<int>(combiBankNames[fields.bank].size())) {
                combiBankNames[fields.bank].resize(fields.number + 1);
            }
            combiBankNames[fields.bank][fields.number] = fields.name;
        }
    }

    // Programs: the first field decoded via a standalone per-record
    // decoder (src/kronos/ProgramDecoder.h) instead of inline in a
    // generic bank-walking helper -- see STATE.md's "ARCHITECTURE:
    // DECODER/ENCODER REFACTOR". This single walk populates both
    // programs_ (the table/dedup view) and programBankNames (the
    // instrument-name cross-reference below) from the same decoded
    // fields, and also records each bank's location in
    // programBankLocations_ so decodeProgram() can re-decode any single
    // Program on demand later, straight from the retained raw bytes
    // (data_, set at the end of this function) -- not just once, here.
    std::vector<ChunkInfo> programBankChunks;
    collectChunks(
        data, 16, data.size(), [](const std::string& tag) { return tag == "MBK1" || tag == "PBK1"; },
        programBankChunks, 0);

    const auto programBankNumbers =
        bankNumbersOf(bankMasks ? std::optional<uint32_t>(bankMasks->programs) : std::nullopt, kProgramBankCount,
                      programBankChunks.size());

    programs_.clear();
    programBankLocations_.clear();
    std::vector<std::vector<std::string>> programBankNames;  // [bank][number]

    for (size_t chunkIdx = 0; chunkIdx < programBankChunks.size(); ++chunkIdx) {
        const auto& chunk = programBankChunks[chunkIdx];
        const int bank = programBankNumbers[chunkIdx];
        if (chunk.contentStart + kBankHeaderSize > chunk.contentEnd) continue;

        uint32_t numRecords = readU32BE(&data[chunk.contentStart]);
        uint32_t bytesPerRecord = readU32BE(&data[chunk.contentStart + 4]);
        size_t recordsStart = chunk.contentStart + kBankHeaderSize;

        if (bytesPerRecord == 0) continue;
        if (recordsStart + static_cast<size_t>(bytesPerRecord) * numRecords > chunk.contentEnd) continue;

        // See ProgramBankType's doc comment in PcgFile.h -- bank type is
        // read per-file from data already parsed here (the chunk's own tag,
        // cross-checked against its declared stride), not looked up in a
        // fixed table.
        ProgramBankType bankType = classifyProgramBankType(chunk.tag, bytesPerRecord).type;
        if (bank >= static_cast<int>(programBankLocations_.size())) programBankLocations_.resize(bank + 1);
        programBankLocations_[bank] = {{recordsStart, numRecords, bytesPerRecord, /*present=*/true}, bankType};

        for (uint32_t i = 0; i < numRecords; ++i) {
            size_t off = recordsStart + static_cast<size_t>(i) * bytesPerRecord;
            const uint8_t* record = &data[off];
            const ProgramInfo& fields =
                programs_.emplace_back(decodeProgramInfo(record, bytesPerRecord, bank, static_cast<int>(i), bankType));

            if (fields.bank >= static_cast<int>(programBankNames.size())) programBankNames.resize(fields.bank + 1);
            if (fields.number >= static_cast<int>(programBankNames[fields.bank].size())) {
                programBankNames[fields.bank].resize(fields.number + 1);
            }
            programBankNames[fields.bank][fields.number] = fields.name;
        }
    }

    for (auto& setlist : setlists_) {
        for (auto& song : setlist.songs) {
            if (!song.params.found) continue;
            const auto& banks = song.params.isProgram ? programBankNames : combiBankNames;
            int bank = song.params.bank;
            int number = song.params.number;
            if (bank < 0 || bank >= static_cast<int>(banks.size())) continue;
            if (number < 0 || number >= static_cast<int>(banks[bank].size())) continue;
            song.instrumentName = banks[bank][number];
        }
    }

    // Retained rather than discarded, now that decodeProgram() (and
    // future per-record decoders) can re-read from it on demand -- see
    // STATE.md's "ARCHITECTURE: DECODER/ENCODER REFACTOR". Moved, not
    // copied: nothing above this point needs the local `data` again.
    data_ = std::move(data);

    return true;
}

namespace {

std::vector<SetlistUsage> setlistUsagesFor(const std::vector<Setlist>& setlists, bool isProgram, int bank,
                                            int number) {
    std::vector<SetlistUsage> usages;
    for (const auto& setlist : setlists) {
        for (const auto& song : setlist.songs) {
            if (!song.params.found || song.params.isProgram != isProgram) continue;
            if (song.params.bank != bank || song.params.number != number) continue;
            usages.push_back({setlist.index, setlist.name, song.index});
        }
    }
    return usages;
}

}  // namespace

std::vector<SetlistUsage> PcgFile::programSetlistUsages(int bank, int number) const {
    return setlistUsagesFor(setlists_, true, bank, number);
}

std::vector<SetlistUsage> PcgFile::combiSetlistUsages(int bank, int number) const {
    return setlistUsagesFor(setlists_, false, bank, number);
}

std::vector<std::vector<int>> PcgFile::setlistUsageCounts(bool isProgram) const {
    std::vector<std::vector<int>> counts;
    for (const auto& setlist : setlists_) {
        for (const auto& song : setlist.songs) {
            if (!song.params.found || song.params.isProgram != isProgram) continue;
            int bank = song.params.bank;
            int number = song.params.number;
            if (bank < 0 || number < 0) continue;
            if (bank >= static_cast<int>(counts.size())) counts.resize(bank + 1);
            if (number >= static_cast<int>(counts[bank].size())) counts[bank].resize(number + 1, 0);
            counts[bank][number]++;
        }
    }
    return counts;
}

std::vector<CombiUsage> PcgFile::combiUsagesForProgram(int bank, int number) const {
    std::vector<CombiUsage> usages;
    // `bank` is a PBK1 file-order index; a Timbre's own rawBankCode uses a
    // different number space that only coincides with it for INT-A..D --
    // translate before comparing, see kConfirmedTimbreBanks's doc comment.
    const int rawCode = confirmedTimbreCodeForProgramBank(bank);
    if (rawCode < 0) return usages;

    for (const auto& combi : combis_) {
        bool referenced = false;
        bool active = false;
        for (const auto& t : combi.timbres) {
            if (t.isDefault || t.rawBankCode != rawCode || t.number != number) continue;
            referenced = true;
            if (t.status != TimbreStatus::Off) active = true;
        }
        if (referenced) usages.push_back({combi.bank, combi.number, combi.name, active});
    }
    return usages;
}

std::vector<std::vector<int>> PcgFile::combiUsageCounts() const {
    std::vector<std::vector<int>> counts;
    for (const auto& combi : combis_) {
        // Each Combi counts ONCE per Program it uses, however many of its
        // Timbres play it -- the same per-Combi meaning as
        // combiUsagesForProgram() above (2026-12-12; this used to count every
        // Timbre reference, so a layered Program showed more "Combis" than
        // its usage list had).
        std::set<std::pair<int, int>> usedHere;
        for (const auto& t : combi.timbres) {
            if (t.isDefault) continue;
            // Reverse direction from combiUsagesForProgram() above -- t.rawBankCode
            // is the Timbre's own number space, translate to this project's
            // PBK1 file-order index before indexing `counts` by it (callers,
            // e.g. EditorBridge::listPrograms(), index this table by
            // ProgramInfo::bank, a file-order index).
            const int bank = programBankForConfirmedTimbreCode(t.rawBankCode);
            if (bank < 0) continue;
            usedHere.insert({bank, t.number});
        }
        for (const auto& [bank, number] : usedHere) {
            if (bank >= static_cast<int>(counts.size())) counts.resize(bank + 1);
            if (number >= static_cast<int>(counts[bank].size())) counts[bank].resize(number + 1, 0);
            counts[bank][number]++;
        }
    }
    return counts;
}

std::vector<std::vector<ProgramInfo>> PcgFile::findDuplicatePrograms() const {
    return groupByContentHash(programs_, looksLikeEmptyProgramName);
}

std::vector<std::vector<CombiInfo>> PcgFile::findDuplicateCombis() const {
    return groupByContentHash(combis_, looksLikeEmptyCombiName);
}

void PcgFile::repointOneSetlistSlot(int setlistIndex, int songIndex, int toBank, int toNumber) {
    auto bytes = songRecordBytes(setlistIndex, songIndex);
    if (!bytes) return;  // shouldn't happen -- callers always have a live (setlistIndex, songIndex) in hand
    // `toBank` is a file-order index for a Program slot; the byte stores the
    // raw code (see readSlotParams()). Every Program bank index has one.
    const bool isProgram = setlists_[static_cast<size_t>(setlistIndex)].songs[static_cast<size_t>(songIndex)].params.isProgram;
    const int toCode = isProgram ? confirmedTimbreCodeForProgramBank(toBank) : toBank;
    if (toCode < 0) return;
    (*bytes)[kSbkBankOffset] = static_cast<uint8_t>(((*bytes)[kSbkBankOffset] & ~kSbkBankMask) | (toCode & kSbkBankMask));
    (*bytes)[kSbkNumberOffset] = static_cast<uint8_t>(toNumber);
    putSongRecordBytes(setlistIndex, songIndex, *bytes);
}

std::vector<std::pair<int, int>> PcgFile::findSetlistReferences(bool isProgram, int bank, int number) const {
    std::vector<std::pair<int, int>> hits;
    for (const auto& setlist : setlists_) {
        for (const auto& song : setlist.songs) {
            if (!song.params.found || song.params.isProgram != isProgram) continue;
            if (song.params.bank != bank || song.params.number != number) continue;
            hits.push_back({setlist.index, song.index});
        }
    }
    return hits;
}

int PcgFile::repointSetlistReferences(bool isProgram, int fromBank, int fromNumber, int toBank, int toNumber) {
    auto hits = findSetlistReferences(isProgram, fromBank, fromNumber);
    for (const auto& [setlistIndex, songIndex] : hits) repointOneSetlistSlot(setlistIndex, songIndex, toBank, toNumber);
    return static_cast<int>(hits.size());
}

// The Combi Timbre equivalent of repointOneSetlistSlot() above -- the one
// place that knows writeTimbreProgramRef()'s own byte shape, shared by
// repointCombiTimbreReferences() below and (like repointOneSetlistSlot())
// any future identity-based repoint that can't safely search-and-repoint at
// a single point in time.
void PcgFile::repointOneCombiTimbre(int combiBank, int combiNumber, int timbreIndex, int toNumber, int toRawCode) {
    auto bytes = combiRecordBytes(combiBank, combiNumber);
    if (!bytes) return;  // shouldn't happen -- callers always have a live (combiBank, combiNumber) in hand
    writeTimbreProgramRef(bytes->data(), bytes->size(), timbreIndex, toNumber, toRawCode);
    putCombiRecordBytes(combiBank, combiNumber, *bytes);
}

// Every Combi Timbre currently referencing Program (programBank,
// programNumber) -- a pure search, no write. Mirrors findSetlistReferences()'s
// own shape/reasoning: exposed separately from repointCombiTimbreReferences()
// below so a caller (moveProgramWithinBank()) can snapshot WHO references
// something before any writes happen, then apply the repoint later by
// identity. `programBank` must already have a confirmedTimbreCodeForProgramBank()
// -- callers check that themselves (same convention resolveDuplicates()/
// swapPrograms() already use) since a caller may need to distinguish
// "definitely no references" from "can't know" for its own skipped-count.
std::vector<PcgFile::TimbreReference> PcgFile::findCombiTimbreReferences(int programBank, int programNumber) const {
    std::vector<TimbreReference> hits;
    const int rawCode = confirmedTimbreCodeForProgramBank(programBank);
    if (rawCode < 0) return hits;
    for (const auto& combi : combis_) {
        for (int i = 0; i < static_cast<int>(combi.timbres.size()); ++i) {
            const auto& t = combi.timbres[static_cast<size_t>(i)];
            if (!t.isDefault && t.rawBankCode == rawCode && t.number == programNumber) {
                hits.push_back({combi.bank, combi.number, i});
            }
        }
    }
    return hits;
}

// Repoints every Combi Timbre currently referencing Program (fromBank,
// fromNumber) to (toBank, toNumber) instead -- findCombiTimbreReferences()
// + repointOneCombiTimbre() per hit. Skips (not written, not counted in the
// return value) any hit if `toBank` itself has no confirmedTimbreCodeForProgramBank()
// of its own -- structurally can't happen today (every Program bank is
// confirmed), same defensive reasoning resolveDuplicates()/swapPrograms()
// already document at their own now-inlined-no-longer versions of this.
// `skipped`, if non-null, receives that skipped count. ONE-DIRECTIONAL --
// safe wherever nothing else in the same operation will later search using
// fromNumber or toNumber as a key (see repointSetlistReferences()'s own doc
// comment for the general rule, and swapPrograms() for the one case here
// that still needs its own hand-written BIDIRECTIONAL single pass instead,
// for exactly that reason).
int PcgFile::repointCombiTimbreReferences(int fromBank, int fromNumber, int toBank, int toNumber, int* skipped) {
    auto hits = findCombiTimbreReferences(fromBank, fromNumber);
    if (hits.empty()) return 0;
    const int toRawCode = confirmedTimbreCodeForProgramBank(toBank);
    if (toRawCode < 0) {
        if (skipped) *skipped += static_cast<int>(hits.size());
        return 0;
    }
    for (const auto& hit : hits) repointOneCombiTimbre(hit.combiBank, hit.combiNumber, hit.timbreIndex, toNumber, toRawCode);
    return static_cast<int>(hits.size());
}

PcgFile::ResolveDuplicatesResult PcgFile::resolveDuplicates(int keepBank, int keepNumber,
                                                              const std::vector<std::pair<int, int>>& targets,
                                                              bool requireByteExactMatch,
                                                              const std::vector<uint8_t>& hd1InitBytes,
                                                              const std::vector<uint8_t>& exiInitBytes) {
    ResolveDuplicatesResult result;

    auto keepIt = std::find_if(programs_.begin(), programs_.end(), [&](const ProgramInfo& p) {
        return p.bank == keepBank && p.number == keepNumber;
    });
    if (keepIt == programs_.end()) {
        result.error = "No such Program to keep";
        return result;
    }
    const uint64_t keepHash = keepIt->contentHash;

    // Every named target must actually exist -- and, when
    // requireByteExactMatch, must ALSO be byte-identical to the kept copy
    // (the real trust boundary against the JS frontend -- see this
    // method's own doc comment in PcgFile.h). Resolved up front, all-or-
    // nothing, same as the template-size check just below.
    std::vector<ProgramInfo> duplicates;
    for (const auto& target : targets) {
        const int targetBank = target.first;
        const int targetNumber = target.second;
        if (targetBank == keepBank && targetNumber == keepNumber) continue;
        auto it = std::find_if(programs_.begin(), programs_.end(), [&](const ProgramInfo& p) {
            return p.bank == targetBank && p.number == targetNumber;
        });
        if (it == programs_.end()) {
            result.error =
                "No such Program to resolve: bank " + std::to_string(targetBank) + ", number " + std::to_string(targetNumber);
            return result;
        }
        if (requireByteExactMatch && it->contentHash != keepHash) {
            result.error = "Program at bank " + std::to_string(targetBank) + ", number " + std::to_string(targetNumber) +
                            " isn't byte-identical to the kept copy";
            return result;
        }
        duplicates.push_back(*it);
    }

    // Validate every distinct bank type's template size BEFORE writing
    // anything -- all-or-nothing, see this method's own doc comment. Only
    // relevant when actually clearing (requireByteExactMatch) -- the
    // "Same name, different content" flow never touches hd1InitBytes/
    // exiInitBytes at all, so a caller in that mode can pass empty vectors.
    if (requireByteExactMatch) {
        for (const auto& dup : duplicates) {
            const auto& loc = programBankLocations_[static_cast<size_t>(dup.bank)];
            const auto& templateBytes = loc.bankType == ProgramBankType::Hd1 ? hd1InitBytes : exiInitBytes;
            if (templateBytes.size() != loc.bytesPerRecord) {
                result.error = "Init Program template size (" + std::to_string(templateBytes.size()) +
                                " bytes) doesn't match bank " + std::to_string(dup.bank) + "'s own record size (" +
                                std::to_string(loc.bytesPerRecord) + " bytes)";
                return result;
            }
        }
    }

    for (const auto& dup : duplicates) {
        if (requireByteExactMatch) {
            const auto& loc = programBankLocations_[static_cast<size_t>(dup.bank)];
            const auto& templateBytes = loc.bankType == ProgramBankType::Hd1 ? hd1InitBytes : exiInitBytes;
            putProgramRecordBytes(dup.bank, dup.number, templateBytes);
            result.clearedPrograms++;
        }
        // requireByteExactMatch=false ("Same name, different content"):
        // this target's own bytes are deliberately left untouched -- its
        // content genuinely differs from the kept copy, so clearing it
        // would destroy real, non-recoverable data (no undo anywhere in
        // this app). Only its references move.

        result.setlistRefsRepointed += repointSetlistReferences(/*isProgram=*/true, dup.bank, dup.number, keepBank, keepNumber);

        // Combi Timbre side -- repointCombiTimbreReferences() itself no-ops
        // (0 repointed, 0 skipped) if dup.bank has no confirmed Timbre code
        // of its own, structurally impossible to know whether anything
        // references it at all (same reasoning as combiUsagesForProgram()'s
        // own early-return for an unconfirmed bank). Nothing here depends on
        // Set List repointing above having already run -- Combi Timbre
        // references are a completely separate byte range/record type.
        result.combiRefsRepointed +=
            repointCombiTimbreReferences(dup.bank, dup.number, keepBank, keepNumber, &result.combiRefsSkipped);
    }

    result.ok = true;
    return result;
}

PcgFile::ResetProgramResult PcgFile::resetProgram(int bank, int number,
                                                    const std::vector<uint8_t>& hd1InitBytes,
                                                    const std::vector<uint8_t>& exiInitBytes) {
    ResetProgramResult result;

    if (bankLocation(/*isProgram=*/true, bank) == nullptr) {
        result.error = "No such Program bank";
        return result;
    }

    const auto& loc = programBankLocations_[static_cast<size_t>(bank)];
    const auto& templateBytes = loc.bankType == ProgramBankType::Hd1 ? hd1InitBytes : exiInitBytes;
    if (templateBytes.size() != loc.bytesPerRecord) {
        result.error = "Init Program template size (" + std::to_string(templateBytes.size()) +
                        " bytes) doesn't match bank " + std::to_string(bank) + "'s own record size (" +
                        std::to_string(loc.bytesPerRecord) + " bytes)";
        return result;
    }

    if (!putProgramRecordBytes(bank, number, templateBytes)) {
        result.error = "No such Program slot";
        return result;
    }

    // putProgramRecordBytes() only refreshes programs_'s own cached entry --
    // a Set List slot's `instrumentName` is a SEPARATE cache on the Song
    // struct that's only re-derived when the slot's OWN record is rewritten
    // (see putSongRecordBytes()), not when the Program it points to
    // changes elsewhere. Found by testResetProgram() actually running: a
    // slot referencing this exact (bank, number) still showed the OLD name
    // after a reset. Fixed by "repointing" every such slot to the SAME
    // (bank, number) it already has -- a no-op for what's stored, but it
    // routes through repointOneSetlistSlot() -> putSongRecordBytes(), which
    // re-derives instrumentName fresh, reusing already-tested code instead
    // of a second bespoke refresh path.
    repointSetlistReferences(/*isProgram=*/true, bank, number, bank, number);

    result.ok = true;
    return result;
}

// Case-insensitive "does this Combi's name look like an empty/placeholder
// slot" check, used by copyCombi() below to decide whether a drop target is
// safe to copy into. A substring match (not exact-equals) so it also
// catches moveCombiToBank()'s own vacated-slot rename, "- Init Combi -", not
// just Korg's literal "Init Combi" -- both represent "nothing real lives
// here." Deliberately separate from moveCombiToBank()'s OWN filler search
// (an exact, case-sensitive match on "Init Combi"), which is answering a
// different question (find a byte-identical DONOR to vacate a slot into,
// not "is this slot safe to overwrite") and isn't touched by this helper.
// Public (PcgFile.h): the private library's import skips empty slots by
// this rule.
bool looksLikeEmptyCombiName(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower.find("init combi") != std::string::npos;
}

namespace {

// Overwrites a Combi record's 24-byte name field (offset 0 -- see
// docs/content/format/index.md §5) in place with "- Init Combi -", the
// marker this app puts on a slot it has deliberately vacated (a Combi moved
// out of it by moveCombiToBank(), or a slot reset by resetCombi()).
// Distinct from Korg's own plain "Init Combi" so a cleared slot is
// unmistakable; looksLikeEmptyCombiName() above matches both.
const char* const kVacatedCombiName = "- Init Combi -";

void patchCombiNameToVacated(std::vector<uint8_t>& recordBytes) {
    constexpr size_t kNameOffset = 0;
    constexpr size_t kNameLength = 24;
    static const std::string kVacatedName = kVacatedCombiName;
    for (size_t i = 0; i < kNameLength; ++i) {
        recordBytes[kNameOffset + i] =
            i < kVacatedName.size() ? static_cast<uint8_t>(kVacatedName[i]) : 0;
    }
}

// A blank Combi of `bank` to copy into a slot being vacated or reset --
// there's no shipped Init Combi template (see moveCombiToBank()'s doc
// comment), so it's sourced live: Korg's own "Init Combi" first, else a
// slot this app already vacated ("- Init Combi -" -- the same blank bytes,
// renamed by patchCombiNameToVacated()). Taking only Korg's ones (as both
// callers did until 2026-12-02) let a bulk "Reset all entries" use up its
// own donors: each reset renames its slot, so the last plain "Init Combi"
// of a bank could never be reset ("Can't reset -- no Init Combi slot").
// The slot being reset may be its own donor -- it's blank then anyway.
std::optional<int> findBlankCombiDonor(const std::vector<CombiInfo>& combis, int bank) {
    std::optional<int> vacated;
    for (const auto& combi : combis) {
        if (combi.bank != bank) continue;
        if (combi.name == "Init Combi") return combi.number;
        if (!vacated && combi.name == kVacatedCombiName) vacated = combi.number;
    }
    return vacated;
}

}  // namespace

// Case-insensitive "does this Program's name look like an untouched/empty
// slot" check -- CORRECTED 2026-08-15. Every "is this slot free" check
// below used to test `name.empty()` (a literal blank string), which is
// wrong for any file actually written by real Kronos hardware: a genuinely
// untouched Program slot's name field holds Korg's own real factory
// content, `"Init Program"` (HD-1) or `"Init EXi Program"` (EXi) --
// confirmed against two independent real backup files, see
// docs/content/format/index.md §5.5. `name.empty()` only ever matched this
// app's OWN synthetic test fixtures, never a real file -- reported
// directly: a real personal Kronos backup's cross-dataset Combi copy
// reported ZERO free destination banks anywhere, for a dataset that in
// fact had plenty of genuinely-unused slots. This app's own two "cleared
// slot" template names (resources/Init-Program-HD1.raw/-EXi.raw,
// customized 2026-08-14 to read as `"- Init Program (HD1) -"`/`"- Init
// Program (EXi) -"` so a cleared slot looks visibly different from Korg's
// own factory content) are matched too, via the substring check -- a slot
// THIS app cleared must keep reading as free. `name.empty()` is still
// accepted directly (never actually produced by real hardware per the
// above, but harmless to keep recognizing, and it's what this project's
// OWN synthetic test fixtures still use for a "free" slot). Public
// (PcgFile.h): the private library's import skips empty slots by this rule.
bool looksLikeEmptyProgramName(const std::string& name) {
    if (name.empty()) return true;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower == "init exi program" || lower.find("init program") != std::string::npos;
}

// A Set List slot, unlike a Program or Combi, genuinely has NO factory
// placeholder name to match against -- a real, never-touched slot's SDB1
// name record is a blank string, CONFIRMED end to end against a real
// 47.9MB backup (docs/content/format/index.md §3.2: "Unpopulated song
// slots are empty strings"). So this only needs the blank check plus this
// app's own "- Init Setlist -" reset marker (PcgFile::resetSong() is
// frontend-only today -- pane-setlist-editor.js's resetEntry() -- so
// nothing here writes that marker yet, only reads it back for this sort).
// Mirrors pane.js's own JS-side looksLikeEmptySetlistName().
// Public (PcgFile.h).
bool looksLikeEmptySetlistName(const std::string& name) {
    if (name.empty()) return true;
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return std::tolower(c); });
    return lower.find("init setlist") != std::string::npos;
}

namespace {

// Shared grouping logic for findProgramNameCollisions()/
// findCombiNameCollisions() below -- both need the exact same "group by
// (name, bankType), then by hash within each group, keep only groups with
// 2+ distinct hashes" mechanics; only which entries feed in (programs_ vs
// combis_) and which empty-name filter applies differs between the two, so
// that stays in each of their own thin wrappers rather than duplicated
// here too. `bankType` is always -1 for Combi entries (findCombiName-
// Collisions() below) -- see NameCollisionGroup's own doc comment in
// PcgFile.h for why grouping needs it at all for Programs.
struct NameHashEntry {
    std::string name;
    int bank;
    int number;
    uint64_t hash;
    int bankType;
};

std::vector<PcgFile::NameCollisionGroup> groupNameCollisions(const std::vector<NameHashEntry>& entries) {
    // std::map (not unordered_map) since std::pair<std::string, int> has no
    // default std::hash -- iteration order ends up irrelevant either way,
    // since the final groups list is explicitly re-sorted below regardless.
    std::map<std::pair<std::string, int>, std::vector<NameHashEntry>> byNameAndType;
    for (const auto& e : entries) byNameAndType[{e.name, e.bankType}].push_back(e);

    std::vector<PcgFile::NameCollisionGroup> groups;
    for (auto& [key, sameNameAndType] : byNameAndType) {
        std::unordered_map<uint64_t, std::vector<std::pair<int, int>>> byHash;
        for (const auto& e : sameNameAndType) byHash[e.hash].push_back({e.bank, e.number});
        if (byHash.size() < 2) continue;  // every entry byte-identical -- a plain duplicate, not a collision

        PcgFile::NameCollisionGroup group;
        group.name = key.first;
        group.bankType = key.second;
        for (auto& [hash, members] : byHash) {
            std::sort(members.begin(), members.end());
            group.variants.push_back({hash, std::move(members)});
        }
        // unordered_map iteration order isn't deterministic run-to-run --
        // sort variants (by their own first member) and groups themselves
        // (by their first variant's first member) so callers/tests see a
        // stable order, same reasoning as findDuplicatePrograms() above.
        std::sort(group.variants.begin(), group.variants.end(),
                  [](const auto& a, const auto& b) { return a.members.front() < b.members.front(); });
        groups.push_back(std::move(group));
    }
    std::sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) {
        return a.variants.front().members.front() < b.variants.front().members.front();
    });
    return groups;
}

}  // namespace

std::vector<PcgFile::NameCollisionGroup> PcgFile::findProgramNameCollisions() const {
    std::vector<NameHashEntry> entries;
    for (const auto& p : programs_) {
        if (looksLikeEmptyProgramName(p.name)) continue;
        entries.push_back({p.name, p.bank, p.number, p.contentHash, static_cast<int>(p.bankType)});
    }
    return groupNameCollisions(entries);
}

std::vector<PcgFile::NameCollisionGroup> PcgFile::findCombiNameCollisions() const {
    std::vector<NameHashEntry> entries;
    for (const auto& c : combis_) {
        if (looksLikeEmptyCombiName(c.name)) continue;
        entries.push_back({c.name, c.bank, c.number, c.contentHash, /*bankType=*/-1});
    }
    return groupNameCollisions(entries);
}

std::vector<PcgFile::CrossFileDuplicateGroup> PcgFile::findDuplicateProgramsAcrossFiles(
    const std::vector<const PcgFile*>& files, const std::vector<int>& bankFilter) {
    std::unordered_map<uint64_t, std::vector<CrossFileProgramMatch>> byHash;
    for (int fileIndex = 0; fileIndex < static_cast<int>(files.size()); ++fileIndex) {
        const PcgFile* file = files[static_cast<size_t>(fileIndex)];
        if (!file) continue;
        for (const auto& program : file->programs_) {
            if (looksLikeEmptyProgramName(program.name)) continue;
            if (!bankFilter.empty() &&
                std::find(bankFilter.begin(), bankFilter.end(), program.bank) == bankFilter.end()) {
                continue;
            }
            // Location-independent hash, NOT program.contentHash: the same
            // sound in another file/slot differs in the Drum Track Program
            // reference and, for HD-1, past byte 3706 (see
            // hashProgramRecordForComparison()).
            auto bytes = file->programRecordBytes(program.bank, program.number);
            if (!bytes) continue;
            byHash[hashProgramRecordForComparison(bytes->data(), bytes->size(), program.bankType, /*ignoreName=*/false)].push_back(
                {fileIndex, program.bank, program.number, program.name, program.bankType});
        }
    }

    std::vector<CrossFileDuplicateGroup> groups;
    // Not a structured-binding `for (auto& [hash, members] : byHash)` --
    // capturing a structured binding by reference in the lambda below is a
    // C++20 extension this project's toolchain warns on; `entry.first`/
    // `entry.second` sidesteps it while targeting C++17.
    for (auto& entry : byHash) {
        std::vector<CrossFileProgramMatch>& members = entry.second;
        std::sort(members.begin(), members.end(), [](const CrossFileProgramMatch& a, const CrossFileProgramMatch& b) {
            if (a.fileIndex != b.fileIndex) return a.fileIndex < b.fileIndex;
            return a.bank != b.bank ? a.bank < b.bank : a.number < b.number;
        });
        // Only a match spanning 2+ DISTINCT files is reported here -- a
        // same-file-only match is already covered by that file's own
        // findDuplicatePrograms() (see this method's own doc comment in
        // PcgFile.h).
        const bool spansMultipleFiles =
            std::any_of(members.begin(), members.end(),
                        [&](const CrossFileProgramMatch& m) { return m.fileIndex != members.front().fileIndex; });
        if (!spansMultipleFiles) continue;
        groups.push_back({entry.first, std::move(members)});
    }
    // unordered_map iteration order isn't deterministic run-to-run -- sort
    // groups themselves so callers (and tests) see a stable order, same
    // reasoning as findDuplicatePrograms()/findDuplicateCombis() above.
    std::sort(groups.begin(), groups.end(), [](const CrossFileDuplicateGroup& a, const CrossFileDuplicateGroup& b) {
        const auto& af = a.members.front();
        const auto& bf = b.members.front();
        if (af.fileIndex != bf.fileIndex) return af.fileIndex < bf.fileIndex;
        if (af.bank != bf.bank) return af.bank < bf.bank;
        return af.number < bf.number;
    });
    return groups;
}

std::vector<PcgFile::ProgramDivergence> PcgFile::findDivergentProgramsAcrossFiles(const PcgFile& fileA, const PcgFile& fileB,
                                                                                    const std::vector<int>& bankFilter) {
    // Index fileB's Programs by (bank, number) for an O(1) lookup per
    // fileA entry, rather than an O(n*m) nested scan -- same shape as
    // findDuplicateCombis()'s own hash-bucket approach elsewhere in this
    // file, just keyed by position instead of content here.
    std::unordered_map<uint64_t, const ProgramInfo*> byPositionB;
    auto positionKey = [](int bank, int number) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bank)) << 32) | static_cast<uint32_t>(number);
    };
    for (const auto& program : fileB.programs_) byPositionB[positionKey(program.bank, program.number)] = &program;

    std::vector<ProgramDivergence> result;
    for (const auto& a : fileA.programs_) {
        if (!bankFilter.empty() && std::find(bankFilter.begin(), bankFilter.end(), a.bank) == bankFilter.end()) continue;
        auto it = byPositionB.find(positionKey(a.bank, a.number));
        if (it == byPositionB.end()) continue;  // fileB has nothing at this exact slot -- not "both files have it"
        const ProgramInfo& b = *it->second;
        if (a.contentHash == b.contentHash) continue;  // identical -- not a divergence
        result.push_back({a.bank, a.number, a.name, b.name, a.bankType});
    }
    std::sort(result.begin(), result.end(), [](const ProgramDivergence& x, const ProgramDivergence& y) {
        return x.bank != y.bank ? x.bank < y.bank : x.number < y.number;
    });
    return result;
}

namespace {

struct DiffEntry {
    int bank = 0;
    int number = 0;
    std::string name;
    uint64_t exactHash = 0;
    uint64_t maskedHash = 0;
    ProgramBankType bankType = ProgramBankType::Hd1;
};

}  // namespace

std::vector<PcgFile::ProgramDifference> PcgFile::findProgramDifferencesAcrossFiles(const PcgFile& fileA, const PcgFile& fileB,
                                                                                     const std::vector<int>& bankFilter) {
    using Kind = ProgramDifference::Kind;
    auto positionKey = [](int bank, int number) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bank)) << 32) | static_cast<uint32_t>(number);
    };
    auto collect = [](const PcgFile& file) {
        std::vector<DiffEntry> entries;
        for (const auto& p : file.programs_) {
            if (looksLikeEmptyProgramName(p.name)) continue;
            auto bytes = file.programRecordBytes(p.bank, p.number);
            if (!bytes) continue;
            entries.push_back({p.bank, p.number, p.name,
                               hashProgramRecordForComparison(bytes->data(), bytes->size(), p.bankType, /*ignoreName=*/false),
                               hashProgramRecordForComparison(bytes->data(), bytes->size(), p.bankType, /*ignoreName=*/true), p.bankType});
        }
        std::sort(entries.begin(), entries.end(), [](const DiffEntry& x, const DiffEntry& y) {
            return x.bank != y.bank ? x.bank < y.bank : x.number < y.number;
        });
        return entries;
    };
    const std::vector<DiffEntry> entriesA = collect(fileA);
    const std::vector<DiffEntry> entriesB = collect(fileB);

    // Candidate lists per key, already in (bank, number) order.
    struct Index {
        std::unordered_map<uint64_t, std::vector<const DiffEntry*>> exact, masked;
        std::unordered_map<std::string, std::vector<const DiffEntry*>> byName;
    };
    auto buildIndex = [](const std::vector<DiffEntry>& entries) {
        Index index;
        for (const auto& e : entries) {
            index.exact[e.exactHash].push_back(&e);
            index.masked[e.maskedHash].push_back(&e);
            index.byName[e.name].push_back(&e);
        }
        return index;
    };
    const Index indexA = buildIndex(entriesA);
    const Index indexB = buildIndex(entriesB);

    // Same slot wins, else the lowest (candidates are sorted).
    auto pick = [&](const std::vector<const DiffEntry*>& candidates, const DiffEntry& self) -> const DiffEntry* {
        for (const DiffEntry* c : candidates)
            if (c->bank == self.bank && c->number == self.number) return c;
        return candidates.empty() ? nullptr : candidates.front();
    };

    std::vector<ProgramDifference> result;
    std::unordered_set<std::string> seenPairs;  // "aBank/aNumber/bBank/bNumber" -- a pair is reported once
    auto pairKey = [](const ProgramDifference& d) {
        return std::to_string(d.aBank) + "/" + std::to_string(d.aNumber) + "/" + std::to_string(d.bBank) + "/" +
               std::to_string(d.bNumber);
    };

    auto classify = [&](const std::vector<DiffEntry>& mine, const Index& other, bool mineIsA) {
        for (const DiffEntry& e : mine) {
            if (!bankFilter.empty() && std::find(bankFilter.begin(), bankFilter.end(), e.bank) == bankFilter.end()) continue;

            Kind kind = mineIsA ? Kind::OnlyInA : Kind::OnlyInB;
            const DiffEntry* partner = nullptr;
            if (auto it = other.exact.find(e.exactHash); it != other.exact.end()) {
                partner = pick(it->second, e);
                if (partner->bank == e.bank && partner->number == e.number) continue;  // identical, same slot
                kind = Kind::Moved;
            } else if (auto it2 = other.masked.find(e.maskedHash); it2 != other.masked.end()) {
                partner = pick(it2->second, e);
                kind = Kind::Renamed;
            } else if (auto it3 = other.byName.find(e.name); it3 != other.byName.end()) {
                partner = pick(it3->second, e);
                kind = Kind::ModifiedTwin;
            }

            ProgramDifference d;
            d.kind = kind;
            d.bankType = e.bankType;
            if (mineIsA) {
                d.aBank = e.bank; d.aNumber = e.number; d.aName = e.name;
                if (partner) { d.bBank = partner->bank; d.bNumber = partner->number; d.bName = partner->name; }
            } else if (partner) {
                d.aBank = partner->bank; d.aNumber = partner->number; d.aName = partner->name;
                d.bBank = e.bank; d.bNumber = e.number; d.bName = e.name;
            } else {
                d.bBank = e.bank; d.bNumber = e.number; d.bName = e.name;
            }
            if (partner && !seenPairs.insert(pairKey(d)).second) continue;  // already reported from A's side
            result.push_back(std::move(d));
        }
    };
    classify(entriesA, indexB, /*mineIsA=*/true);
    classify(entriesB, indexA, /*mineIsA=*/false);

    std::sort(result.begin(), result.end(), [](const ProgramDifference& x, const ProgramDifference& y) {
        if (x.kind != y.kind) return static_cast<int>(x.kind) < static_cast<int>(y.kind);
        int xb = x.aBank >= 0 ? x.aBank : x.bBank, yb = y.aBank >= 0 ? y.aBank : y.bBank;
        if (xb != yb) return xb < yb;
        int xn = x.aBank >= 0 ? x.aNumber : x.bNumber, yn = y.aBank >= 0 ? y.aNumber : y.bNumber;
        return xn < yn;
    });
    return result;
}

std::vector<PcgFile::CombiDivergence> PcgFile::findDivergentCombisAcrossFiles(const PcgFile& fileA, const PcgFile& fileB) {
    std::unordered_map<uint64_t, const CombiInfo*> byPositionB;
    auto positionKey = [](int bank, int number) {
        return (static_cast<uint64_t>(static_cast<uint32_t>(bank)) << 32) | static_cast<uint32_t>(number);
    };
    for (const auto& combi : fileB.combis_) byPositionB[positionKey(combi.bank, combi.number)] = &combi;

    std::vector<CombiDivergence> result;
    for (const auto& a : fileA.combis_) {
        auto it = byPositionB.find(positionKey(a.bank, a.number));
        if (it == byPositionB.end()) continue;
        const CombiInfo& b = *it->second;
        if (a.contentHash == b.contentHash) continue;

        // Raw bytes for describeCombiDivergence()'s own byte-range checks
        // (Master Volume, IFX/MFX/TFX/EQ) -- the Timbre-reference tier
        // doesn't need them (CombiInfo::timbres is already decoded), but
        // describeCombiDivergence() takes both records regardless. Missing
        // bytes (shouldn't happen for a real slot both files just matched
        // on) degrade to an empty `changes` list, not a crash.
        auto recordA = fileA.combiRecordBytes(a.bank, a.number);
        auto recordB = fileB.combiRecordBytes(b.bank, b.number);
        CombiDivergence divergence{a.bank, a.number, a.name, b.name, {}};
        if (recordA && recordB) {
            // Only the human-readable side of each CombiChange is kept here
            // -- this struct's own `changes` field is display-only (see its
            // doc comment). The byte RANGES describeCombiDivergence() also
            // returns are re-derived fresh, on demand, by
            // EditorBridge::resolveCombiDivergenceChange() (STATE.md entry
            // 94) when a specific change is actually being resolved, rather
            // than carried through this struct/serialized to JS.
            for (const auto& change : describeCombiDivergence(a, b, *recordA, *recordB)) divergence.changes.push_back(change.description);
        }
        result.push_back(std::move(divergence));
    }
    std::sort(result.begin(), result.end(), [](const CombiDivergence& x, const CombiDivergence& y) {
        return x.bank != y.bank ? x.bank < y.bank : x.number < y.number;
    });
    return result;
}

PcgFile::CombiRearrangeResult PcgFile::swapCombis(int bankA, int numberA, int bankB, int numberB) {
    CombiRearrangeResult result;

    if (bankA < 0 || bankA >= static_cast<int>(combiBankLocations_.size()) || numberA < 0 ||
        static_cast<uint32_t>(numberA) >= combiBankLocations_[static_cast<size_t>(bankA)].numRecords) {
        result.error = "No such Combi at the first position";
        return result;
    }
    if (bankB < 0 || bankB >= static_cast<int>(combiBankLocations_.size()) || numberB < 0 ||
        static_cast<uint32_t>(numberB) >= combiBankLocations_[static_cast<size_t>(bankB)].numRecords) {
        result.error = "No such Combi at the second position";
        return result;
    }

    if (bankA == bankB && numberA == numberB) {
        result.ok = true;  // no-op, same as reorderSong()'s own fromIndex==toIndex convention
        return result;
    }

    auto bytesA = combiRecordBytes(bankA, numberA);
    auto bytesB = combiRecordBytes(bankB, numberB);
    if (!bytesA || !bytesB) {
        result.error = "Couldn't read one of the two Combi records";
        return result;
    }

    putCombiRecordBytes(bankA, numberA, *bytesB);
    putCombiRecordBytes(bankB, numberB, *bytesA);

    // NOT two sequential repointSetlistReferences() calls -- A's referrers
    // are moved to B, then a second call searching for "whoever now
    // references B" would immediately re-catch the slots the FIRST call
    // just wrote (they now legitimately reference B) and swap them straight
    // back to A. A single pass checking each song against both original
    // positions avoids that entirely: since bankA/numberA != bankB/numberB,
    // no song can match both, so there's no ambiguity about which way a
    // given song moves.
    for (auto& setlist : setlists_) {
        for (auto& song : setlist.songs) {
            if (!song.params.found || song.params.isProgram) continue;
            int toBank, toNumber;
            if (song.params.bank == bankA && song.params.number == numberA) {
                toBank = bankB;
                toNumber = numberB;
            } else if (song.params.bank == bankB && song.params.number == numberB) {
                toBank = bankA;
                toNumber = numberA;
            } else {
                continue;
            }

            repointOneSetlistSlot(setlist.index, song.index, toBank, toNumber);
            result.setlistRefsRepointed++;
        }
    }

    result.ok = true;
    return result;
}

PcgFile::CombiRearrangeResult PcgFile::resolveDuplicateCombis(int keepBank, int keepNumber,
                                                                const std::vector<std::pair<int, int>>& targets,
                                                                bool requireByteExactMatch) {
    CombiRearrangeResult result;

    auto keepIt = std::find_if(combis_.begin(), combis_.end(), [&](const CombiInfo& c) {
        return c.bank == keepBank && c.number == keepNumber;
    });
    if (keepIt == combis_.end()) {
        result.error = "No such Combi to keep";
        return result;
    }
    const uint64_t keepHash = keepIt->contentHash;

    // Same all-or-nothing target validation as resolveDuplicates() (the
    // real trust boundary against the JS frontend) -- resolved up front so
    // a bad target never leaves some references repointed and others not.
    // The contentHash check only applies when requireByteExactMatch --
    // "Same name, different content" targets are expected to genuinely
    // differ, that's the whole point of that check (see this method's own
    // doc comment in PcgFile.h).
    std::vector<CombiInfo> duplicates;
    for (const auto& target : targets) {
        const int targetBank = target.first;
        const int targetNumber = target.second;
        if (targetBank == keepBank && targetNumber == keepNumber) continue;
        auto it = std::find_if(combis_.begin(), combis_.end(), [&](const CombiInfo& c) {
            return c.bank == targetBank && c.number == targetNumber;
        });
        if (it == combis_.end()) {
            result.error =
                "No such Combi to resolve: bank " + std::to_string(targetBank) + ", number " + std::to_string(targetNumber);
            return result;
        }
        if (requireByteExactMatch && it->contentHash != keepHash) {
            result.error = "Combi at bank " + std::to_string(targetBank) + ", number " + std::to_string(targetNumber) +
                            " isn't byte-identical to the kept copy";
            return result;
        }
        duplicates.push_back(*it);
    }

    for (const auto& dup : duplicates) {
        result.setlistRefsRepointed += repointSetlistReferences(/*isProgram=*/false, dup.bank, dup.number, keepBank, keepNumber);
        // Byte-exact mode only: the folded-in copy is now unreferenced and
        // identical to the kept one, so it's reset to a blank Init Combi
        // (resetCombi()) -- see this method's own doc comment in PcgFile.h.
        // A bank with no "Init Combi" donor can't be reset; counted, not
        // treated as a failure, since the repoint itself already happened.
        // An already-empty copy (looksLikeEmptyCombiName()) isn't reset at
        // all: real backups hold hundreds of byte-identical "Init Combi"
        // slots, and resetting them only turned them into new per-bank
        // "- Init Combi -" duplicate groups (K1_20260418.PCG: 4 groups -> 10).
        if (requireByteExactMatch && !looksLikeEmptyCombiName(dup.name)) {
            if (resetCombi(dup.bank, dup.number).ok) ++result.clearedCombis;
            else ++result.clearSkipped;
        }
    }

    result.ok = true;
    return result;
}

PcgFile::CombiRearrangeResult PcgFile::moveCombiWithinBank(int bank, int fromNumber, int toNumber) {
    ProgramSwapResult r = moveRecordWithinBank(/*isProgram=*/false, bank, fromNumber, toNumber);
    CombiRearrangeResult result;
    result.ok = r.ok;
    result.error = r.error;
    result.setlistRefsRepointed = r.setlistRefsRepointed;
    return result;
}

PcgFile::CombiRearrangeResult PcgFile::moveCombiToBank(int srcBank, int srcNumber, int dstBank, int dstNumber) {
    CombiRearrangeResult result;

    if (srcBank < 0 || srcBank >= static_cast<int>(combiBankLocations_.size()) || srcNumber < 0 ||
        static_cast<uint32_t>(srcNumber) >= combiBankLocations_[static_cast<size_t>(srcBank)].numRecords) {
        result.error = "No such source Combi";
        return result;
    }
    if (dstBank < 0 || dstBank >= static_cast<int>(combiBankLocations_.size()) || dstNumber < 0 ||
        static_cast<uint32_t>(dstNumber) >= combiBankLocations_[static_cast<size_t>(dstBank)].numRecords) {
        result.error = "No such destination Combi";
        return result;
    }
    if (srcBank == dstBank) {
        result.error = "Use moveCombiWithinBank() for a same-bank move";
        return result;
    }

    // Refuse rather than silently orphan/misdirect whoever referenced the
    // slot about to be overwritten -- see this method's own doc comment.
    for (const auto& setlist : setlists_) {
        for (const auto& song : setlist.songs) {
            if (song.params.found && !song.params.isProgram && song.params.bank == dstBank &&
                song.params.number == dstNumber) {
                result.error = "Can't overwrite -- the destination Combi is still referenced by at least one Set List slot";
                return result;
            }
        }
    }

    // Find a real "Init Combi" elsewhere in the SOURCE's own bank to fill
    // the vacated slot with -- see this method's own doc comment for why
    // this is sourced live rather than from a shipped template.
    const std::optional<int> fillerNumber = findBlankCombiDonor(combis_, srcBank);
    if (!fillerNumber.has_value()) {
        result.error = "Can't vacate -- no \"Init Combi\" slot exists in this bank to fill it with";
        return result;
    }

    auto srcBytes = combiRecordBytes(srcBank, srcNumber);
    auto fillerBytes = combiRecordBytes(srcBank, *fillerNumber);
    if (!srcBytes || !fillerBytes) {
        result.error = "Couldn't read the source or filler Combi record";
        return result;
    }

    putCombiRecordBytes(dstBank, dstNumber, *srcBytes);

    // Mark the vacated slot "- Init Combi -" (see patchCombiNameToVacated()).
    patchCombiNameToVacated(*fillerBytes);
    putCombiRecordBytes(srcBank, srcNumber, *fillerBytes);

    result.setlistRefsRepointed = repointSetlistReferences(false, srcBank, srcNumber, dstBank, dstNumber);
    result.ok = true;
    return result;
}

PcgFile::CombiRearrangeResult PcgFile::copyCombi(int srcBank, int srcNumber, int dstBank, int dstNumber) {
    CombiRearrangeResult result;

    if (srcBank < 0 || srcBank >= static_cast<int>(combiBankLocations_.size()) || srcNumber < 0 ||
        static_cast<uint32_t>(srcNumber) >= combiBankLocations_[static_cast<size_t>(srcBank)].numRecords) {
        result.error = "No such source Combi";
        return result;
    }
    if (dstBank < 0 || dstBank >= static_cast<int>(combiBankLocations_.size()) || dstNumber < 0 ||
        static_cast<uint32_t>(dstNumber) >= combiBankLocations_[static_cast<size_t>(dstBank)].numRecords) {
        result.error = "No such destination Combi";
        return result;
    }
    if (srcBank == dstBank && srcNumber == dstNumber) {
        result.error = "Source and destination are the same slot";
        return result;
    }

    // Find the destination's current name (from the already-decoded
    // combis_ cache, no need to re-decode) -- refuse unless it looks empty.
    // See looksLikeEmptyCombiName()'s own comment for why this is a
    // substring match, not exact-equals.
    const CombiInfo* dstCombi = nullptr;
    for (const auto& combi : combis_) {
        if (combi.bank == dstBank && combi.number == dstNumber) {
            dstCombi = &combi;
            break;
        }
    }
    if (!dstCombi || !looksLikeEmptyCombiName(dstCombi->name)) {
        result.error = "Can't copy here -- the destination isn't an empty (\"Init Combi\") slot. Drop directly onto a real Combi to swap instead.";
        return result;
    }

    // Same defensive reasoning as moveCombiToBank()'s own destination check
    // -- not expected to ever actually trigger for a genuinely empty slot,
    // but refuse rather than silently misdirect a real reference if it did.
    for (const auto& setlist : setlists_) {
        for (const auto& song : setlist.songs) {
            if (song.params.found && !song.params.isProgram && song.params.bank == dstBank &&
                song.params.number == dstNumber) {
                result.error = "Can't copy here -- the destination Combi is still referenced by at least one Set List slot";
                return result;
            }
        }
    }

    auto srcBytes = combiRecordBytes(srcBank, srcNumber);
    if (!srcBytes) {
        result.error = "Couldn't read the source Combi record";
        return result;
    }

    putCombiRecordBytes(dstBank, dstNumber, *srcBytes);

    // Source is deliberately left untouched -- see this method's own doc
    // comment. Nothing to repoint either: the source's own Set List
    // references still correctly point at it, and the destination had none
    // (it was empty) to carry over.
    result.ok = true;
    return result;
}

PcgFile::CombiRearrangeResult PcgFile::resetCombi(int bank, int number) {
    CombiRearrangeResult result;

    if (!recordOffset(/*isProgram=*/false, bank, number)) {
        result.error = "No such Combi";
        return result;
    }

    // Source a real "Init Combi" record from elsewhere in this SAME bank --
    // there is no shipped Init Combi template (real bytes differ 40+ bytes
    // across banks, so one file would be wrong for 13 of 14 -- see
    // moveCombiToBank()'s own doc comment and STATE.md entry 34), and this
    // project's "no guessing, ever" rule rules out fabricating one. Same
    // exact-match donor search moveCombiToBank() uses to vacate a slot.
    const std::optional<int> fillerNumber = findBlankCombiDonor(combis_, bank);
    if (!fillerNumber.has_value()) {
        result.error = "Can't reset -- no \"Init Combi\" slot exists in this bank to source a blank record from";
        return result;
    }

    auto fillerBytes = combiRecordBytes(bank, *fillerNumber);
    if (!fillerBytes) {
        result.error = "Couldn't read the filler Combi record";
        return result;
    }
    patchCombiNameToVacated(*fillerBytes);
    putCombiRecordBytes(bank, number, *fillerBytes);

    // Same instrumentName-cache refresh resetProgram() needs (and discards
    // the count from, same as here -- setlistRefsRepointed stays 0): a Set
    // List slot referencing this exact (bank, number) caches the Combi's
    // name on its OWN Song struct, only re-derived when the slot's record
    // is rewritten. Repointing each such slot to the SAME (bank, number) is
    // a no-op for what's stored but routes through putSongRecordBytes(),
    // which re-derives the name from the freshly-written Combi. Unlike a
    // move/swap this never actually redirects a reference -- the slot keeps
    // pointing where it did, now showing the reset content, so reporting it
    // as a "repoint" would be misleading.
    repointSetlistReferences(false, bank, number, bank, number);
    result.ok = true;
    return result;
}

// Shared by analyzeCombiCrossDatasetCopy()/applyCombiCrossDatasetCopy() below --
// the same "is (dstBank, dstNumber) a safe copy target" check copyCombi() already
// runs, just factored out so both the read-only analysis and the actual write
// enforce it identically rather than risking the two drifting apart.
namespace {
std::string checkCombiCopyDestination(const PcgFile& dest, int dstBank, int dstNumber) {
    // `combis()` is a flat list across every bank, not indexed by bank -- a
    // direct existence search (rather than a separate bank-count bound
    // check, which would compare a bank INDEX against a flat TOTAL combi
    // count and mean nothing) is both correct and sufficient here.
    const CombiInfo* dstCombi = nullptr;
    for (const auto& combi : dest.combis()) {
        if (combi.bank == dstBank && combi.number == dstNumber) {
            dstCombi = &combi;
            break;
        }
    }
    if (!dstCombi) return "No such destination Combi";
    if (!looksLikeEmptyCombiName(dstCombi->name)) {
        return "Can't copy here -- the destination isn't an empty (\"Init Combi\") slot. Drop directly onto a real Combi to swap instead.";
    }
    for (const auto& setlist : dest.setlists()) {
        for (const auto& song : setlist.songs) {
            if (song.params.found && !song.params.isProgram && song.params.bank == dstBank &&
                song.params.number == dstNumber) {
                return "Can't copy here -- the destination Combi is still referenced by at least one Set List slot";
            }
        }
    }
    return "";
}
}  // namespace

std::optional<PcgFile::CombiCopySource> PcgFile::combiCopySource(int bank, int number, std::string& error) const {
    if (bank < 0 || bank >= static_cast<int>(combiBankLocations_.size()) || number < 0 ||
        static_cast<uint32_t>(number) >= combiBankLocations_[static_cast<size_t>(bank)].numRecords) {
        error = "No such source Combi";
        return std::nullopt;
    }
    const CombiInfo* combi = nullptr;
    for (const auto& c : combis_) {
        if (c.bank == bank && c.number == number) {
            combi = &c;
            break;
        }
    }
    auto record = combiRecordBytes(bank, number);
    if (!combi || !record) {
        error = "Couldn't read the source Combi";
        return std::nullopt;
    }

    CombiCopySource source;
    source.combiRecord = std::move(*record);
    for (int i = 0; i < static_cast<int>(combi->timbres.size()); ++i) {
        const auto& t = combi->timbres[static_cast<size_t>(i)];
        if (t.isDefault) continue;
        // GM/G(n)/g(n) (permanently indexless, built into every unit) or a
        // genuinely unidentified raw code -- neither is file-specific data
        // to resolve; the apply step copies these Timbres' raw bytes
        // through unchanged. Only the latter (timbreBankName() has no name
        // for it either) is worth telling the caller about -- GM/G(n)/g(n)
        // are confirmed, universal, hardware-builtin content.
        const int programBank = programBankForConfirmedTimbreCode(t.rawBankCode);
        if (programBank < 0) {
            if (timbreBankName(t.rawBankCode).empty()) source.unmappableTimbres.push_back({i, t.rawBankCode, t.number});
            continue;
        }
        const ProgramInfo* program = findProgram(programBank, t.number);
        auto programRecord = programRecordBytes(programBank, t.number);
        if (!program || !programRecord) continue;  // a bank this file leaves out -- bytes pass through unchanged
        source.programs.push_back({i, program->bank, program->number, program->name, program->bankType, std::move(*programRecord)});
    }
    return source;
}

PcgFile::CombiCrossDatasetAnalysis PcgFile::analyzeCombiCrossDatasetCopy(const PcgFile& src, int srcBank,
                                                                          int srcNumber, int dstBank,
                                                                          int dstNumber) const {
    std::string error;
    const auto source = src.combiCopySource(srcBank, srcNumber, error);
    if (!source) {
        CombiCrossDatasetAnalysis result;
        result.error = error;
        return result;
    }
    return analyzeCombiCrossDatasetCopy(*source, dstBank, dstNumber);
}

PcgFile::CombiCrossDatasetAnalysis PcgFile::analyzeCombiCrossDatasetCopy(const CombiCopySource& src, int dstBank,
                                                                          int dstNumber) const {
    CombiCrossDatasetAnalysis result;
    result.error = checkCombiCopyDestination(*this, dstBank, dstNumber);
    if (!result.error.empty()) return result;
    result.unmappableTimbres = src.unmappableTimbres;

    // Several Timbres can reference the same Program; each gets its own
    // `dependencies` entry (so the UI can list every Timbre), but only ONE
    // `unresolved` entry per unique source Program.
    std::vector<const CombiCopySource::TimbreProgram*> seenUnresolvedPrograms;
    for (const auto& tp : src.programs) {
        TimbreProgramDependency dep;
        dep.timbreIndex = tp.timbreIndex;
        dep.srcBank = tp.srcBank;
        dep.srcNumber = tp.srcNumber;
        dep.name = tp.name;
        dep.bankType = tp.bankType;
        const uint64_t hash = hashProgramRecord(tp.record.data(), tp.record.size());
        for (const auto& p : programs_) {
            if (p.contentHash == hash) {
                dep.found = true;
                dep.foundBank = p.bank;
                dep.foundNumber = p.number;
                break;
            }
        }
        result.dependencies.push_back(dep);

        if (!dep.found && std::none_of(seenUnresolvedPrograms.begin(), seenUnresolvedPrograms.end(), [&](const auto* seen) {
                return seen->srcBank == tp.srcBank && seen->srcNumber == tp.srcNumber;
            })) {
            seenUnresolvedPrograms.push_back(&tp);
        }
    }

    for (const auto* tp : seenUnresolvedPrograms) {
        UnresolvedProgram unresolved;
        unresolved.srcBank = tp->srcBank;
        unresolved.srcNumber = tp->srcNumber;
        unresolved.name = tp->name;
        unresolved.bankType = tp->bankType;
        for (size_t bankIdx = 0; bankIdx < programBankLocations_.size(); ++bankIdx) {
            const auto& loc = programBankLocations_[bankIdx];
            if (!loc.present || loc.bankType != tp->bankType) continue;
            const bool hasFreeSlot = std::any_of(programs_.begin(), programs_.end(), [&](const ProgramInfo& p) {
                return p.bank == static_cast<int>(bankIdx) && looksLikeEmptyProgramName(p.name);
            });
            if (hasFreeSlot) unresolved.candidateBanks.push_back(static_cast<int>(bankIdx));
        }
        result.unresolved.push_back(std::move(unresolved));
    }

    result.ok = true;
    return result;
}

PcgFile::CombiRearrangeResult PcgFile::applyCombiCrossDatasetCopy(const PcgFile& src, int srcBank, int srcNumber,
                                                                    int dstBank, int dstNumber,
                                                                    const std::vector<ProgramPlacement>& placements) {
    std::string error;
    const auto source = src.combiCopySource(srcBank, srcNumber, error);
    if (!source) {
        CombiRearrangeResult result;
        result.error = error;
        return result;
    }
    return applyCombiCrossDatasetCopy(*source, dstBank, dstNumber, placements);
}

PcgFile::CombiRearrangeResult PcgFile::applyCombiCrossDatasetCopy(const CombiCopySource& src, int dstBank,
                                                                    int dstNumber,
                                                                    const std::vector<ProgramPlacement>& placements) {
    CombiRearrangeResult result;
    result.error = checkCombiCopyDestination(*this, dstBank, dstNumber);
    if (!result.error.empty()) return result;

    // Pass 1: resolve every real Program dependency WITHOUT writing anything
    // yet -- all-or-nothing, same discipline resolveDuplicates() uses for its
    // own template-size validation pass. Re-resolves "already exists" fresh
    // here rather than trusting an earlier analyzeCombiCrossDatasetCopy()
    // call, in case this file changed in the meantime (e.g. the opposite pane).
    struct Resolution {
        int timbreIndex;
        int dstProgramBank;
        int dstProgramNumber;
    };
    struct ResolvedProgram {
        const CombiCopySource::TimbreProgram* source;
        int dstBank, dstNumber;
        bool alreadyPresent;  // true = an existing match was reused, false = a fresh copy is needed in pass 2
    };
    std::vector<Resolution> resolutions;
    std::vector<ResolvedProgram> resolvedPrograms;

    for (const auto& tp : src.programs) {
        // Already resolved this exact source Program earlier in this same loop?
        auto already = std::find_if(resolvedPrograms.begin(), resolvedPrograms.end(), [&](const ResolvedProgram& r) {
            return r.source->srcBank == tp.srcBank && r.source->srcNumber == tp.srcNumber;
        });
        if (already != resolvedPrograms.end()) {
            resolutions.push_back({tp.timbreIndex, already->dstBank, already->dstNumber});
            continue;
        }

        const uint64_t hash = hashProgramRecord(tp.record.data(), tp.record.size());
        auto foundIt = std::find_if(programs_.begin(), programs_.end(), [&](const ProgramInfo& p) { return p.contentHash == hash; });
        if (foundIt != programs_.end()) {
            resolvedPrograms.push_back({&tp, foundIt->bank, foundIt->number, true});
            resolutions.push_back({tp.timbreIndex, foundIt->bank, foundIt->number});
            continue;
        }

        auto placementIt = std::find_if(placements.begin(), placements.end(), [&](const ProgramPlacement& pl) {
            return pl.srcBank == tp.srcBank && pl.srcNumber == tp.srcNumber;
        });
        if (placementIt == placements.end()) {
            result.error = "No destination chosen for \"" + tp.name + "\" (" + std::to_string(tp.srcBank) + "/" +
                           std::to_string(tp.srcNumber) + ")";
            return result;
        }

        int chosenNumber = -1;
        if (placementIt->dstNumber >= 0) {
            // An exact slot the user picked (e.g. from a per-bank dropdown of that
            // bank's own empty Program names) -- re-validated fresh here, not
            // trusted from whatever the UI last knew, in case it's been taken in
            // the meantime (e.g. by an earlier placement in this SAME apply() call
            // sharing the same bank, or a write from the opposite pane).
            const bool stillEmpty = std::any_of(programs_.begin(), programs_.end(), [&](const ProgramInfo& p) {
                return p.bank == placementIt->dstBank && p.number == placementIt->dstNumber && looksLikeEmptyProgramName(p.name);
            });
            if (!stillEmpty) {
                result.error = "The chosen destination slot for \"" + tp.name + "\" is no longer free -- pick another.";
                return result;
            }
            chosenNumber = placementIt->dstNumber;
        } else {
            for (const auto& p : programs_) {
                if (p.bank == placementIt->dstBank && looksLikeEmptyProgramName(p.name) && (chosenNumber < 0 || p.number < chosenNumber)) {
                    chosenNumber = p.number;
                }
            }
            if (chosenNumber < 0) {
                result.error = "No free slot left in the chosen bank for \"" + tp.name + "\"";
                return result;
            }
        }
        resolvedPrograms.push_back({&tp, placementIt->dstBank, chosenNumber, false});
        resolutions.push_back({tp.timbreIndex, placementIt->dstBank, chosenNumber});
    }

    // Pass 2: write each genuinely new Program (skip ones that reused an
    // existing match -- the destination already holds this exact content).
    for (const auto& rp : resolvedPrograms) {
        if (rp.alreadyPresent) continue;
        if (placeProgramRecord(rp.source->record, rp.source->bankType, rp.dstBank, rp.dstNumber).has_value()) {
            result.error = "Couldn't copy Program " + std::to_string(rp.source->srcBank) + "/" +
                           std::to_string(rp.source->srcNumber) + " into the destination";
            return result;
        }
    }

    // Rewrite a COPY of the source Combi's own bytes so every real Program-
    // referencing Timbre points at its resolved destination -- the source is
    // never touched. GM/unidentified/default Timbres' bytes pass through
    // unchanged (never in `resolutions`).
    auto combiBytes = src.combiRecord;
    for (const auto& res : resolutions) {
        const int rawCode = confirmedTimbreCodeForProgramBank(res.dstProgramBank);
        if (rawCode < 0) continue;  // shouldn't happen -- every dest bank here came from a confirmed source translation
        writeTimbreProgramRef(combiBytes.data(), combiBytes.size(), res.timbreIndex, res.dstProgramNumber, rawCode);
    }

    if (!putCombiRecordBytes(dstBank, dstNumber, combiBytes)) {
        result.error = "Couldn't write the Combi into its destination slot (record size mismatch)";
        return result;
    }

    result.ok = true;
    return result;
}

std::optional<std::pair<int, int>> PcgFile::findEquivalentCombi(const CombiCopySource& src) const {
    for (const auto& combi : combis_) {
        if (looksLikeEmptyCombiName(combi.name)) continue;
        const auto record = combiRecordBytes(combi.bank, combi.number);
        if (!record || record->size() != src.combiRecord.size()) continue;
        auto skip = [&](size_t i) {
            for (const auto& tp : src.programs) {
                const size_t off = timbreByteOffset(tp.timbreIndex);
                if (i == off || i == off + 1) return true;
            }
            return false;
        };
        bool same = true;
        for (size_t i = 0; same && i < record->size(); ++i)
            if ((*record)[i] != src.combiRecord[i] && !skip(i)) same = false;
        for (size_t k = 0; same && k < src.programs.size(); ++k) {
            const auto& tp = src.programs[k];
            const auto& ref = combi.timbres[static_cast<size_t>(tp.timbreIndex)];
            const int programBank = ref.isDefault ? -1 : programBankForConfirmedTimbreCode(ref.rawBankCode);
            const ProgramInfo* p = programBank < 0 ? nullptr : findProgram(programBank, ref.number);
            same = p && p->contentHash == hashProgramRecord(tp.record.data(), tp.record.size());
        }
        if (same) return std::make_pair(combi.bank, combi.number);
    }
    return std::nullopt;
}

namespace {

// The first empty Combi slot (looksLikeEmptyCombiName()), by bank then number.
std::optional<std::pair<int, int>> firstEmptyCombiSlot(const std::vector<CombiInfo>& combis) {
    std::optional<std::pair<int, int>> best;
    for (const auto& c : combis) {
        if (!looksLikeEmptyCombiName(c.name)) continue;
        if (!best || std::make_pair(c.bank, c.number) < *best) best = std::make_pair(c.bank, c.number);
    }
    return best;
}

}  // namespace

PcgFile::SetlistEntryAnalysis PcgFile::analyzeSetlistEntryCopy(const SetlistEntrySource& src, int setlistIndex,
                                                                int slot) const {
    SetlistEntryAnalysis result;
    result.isCombi = src.isCombi;
    auto& programs = result.programs;
    if (setlistIndex < 0 || setlistIndex >= static_cast<int>(setlists_.size()) || slot < 0 ||
        slot >= static_cast<int>(setlists_[static_cast<size_t>(setlistIndex)].songs.size())) {
        programs.error = "No such Set List slot";
        return result;
    }
    if (!looksLikeEmptySetlistName(setlists_[static_cast<size_t>(setlistIndex)].songs[static_cast<size_t>(slot)].name)) {
        programs.error = "That Set List slot is in use -- reset it first, or drop onto an empty slot.";
        return result;
    }
    if (src.slotRecord.size() != kSbkRecordSize) {
        programs.error = "Not a Set List slot record";
        return result;
    }

    if (src.isCombi) {
        if (const auto found = findEquivalentCombi(src.combi)) {
            result.combiFound = true;
            result.combiBank = found->first;
            result.combiNumber = found->second;
            programs.ok = true;
            return result;
        }
        const auto free = firstEmptyCombiSlot(combis_);
        if (!free) {
            programs.error = "No empty Combi slot in this file for \"" + src.combiName + "\".";
            return result;
        }
        result.combiBank = free->first;
        result.combiNumber = free->second;
        programs = analyzeCombiCrossDatasetCopy(src.combi, free->first, free->second);
        return result;
    }

    // A Program entry: its one Program, in the shape of a Combi copy's list.
    CombiCopySource single;
    single.programs.push_back(src.program);
    TimbreProgramDependency dep;
    dep.timbreIndex = -1;
    dep.srcBank = src.program.srcBank;
    dep.srcNumber = src.program.srcNumber;
    dep.name = src.program.name;
    dep.bankType = src.program.bankType;
    const uint64_t hash = hashProgramRecord(src.program.record.data(), src.program.record.size());
    for (const auto& p : programs_) {
        if (p.contentHash == hash) {
            dep.found = true;
            dep.foundBank = p.bank;
            dep.foundNumber = p.number;
            break;
        }
    }
    programs.dependencies.push_back(dep);
    if (!dep.found) {
        UnresolvedProgram unresolved;
        unresolved.srcBank = dep.srcBank;
        unresolved.srcNumber = dep.srcNumber;
        unresolved.name = dep.name;
        unresolved.bankType = dep.bankType;
        for (size_t bankIdx = 0; bankIdx < programBankLocations_.size(); ++bankIdx) {
            const auto& loc = programBankLocations_[bankIdx];
            if (!loc.present || loc.bankType != dep.bankType) continue;
            const bool hasFreeSlot = std::any_of(programs_.begin(), programs_.end(), [&](const ProgramInfo& p) {
                return p.bank == static_cast<int>(bankIdx) && looksLikeEmptyProgramName(p.name);
            });
            if (hasFreeSlot) unresolved.candidateBanks.push_back(static_cast<int>(bankIdx));
        }
        programs.unresolved.push_back(std::move(unresolved));
    }
    programs.ok = true;
    return result;
}

PcgFile::SetlistEntryCopyResult PcgFile::applySetlistEntryCopy(const SetlistEntrySource& src, int setlistIndex,
                                                                int slot,
                                                                const std::vector<ProgramPlacement>& placements) {
    SetlistEntryCopyResult result;
    result.isCombi = src.isCombi;
    const auto analysis = analyzeSetlistEntryCopy(src, setlistIndex, slot);
    if (!analysis.programs.ok) {
        result.error = analysis.programs.error;
        return result;
    }

    if (src.isCombi) {
        result.bank = analysis.combiBank;
        result.number = analysis.combiNumber;
        if (!analysis.combiFound) {
            const auto copied = applyCombiCrossDatasetCopy(src.combi, analysis.combiBank, analysis.combiNumber, placements);
            if (!copied.ok) {
                result.error = copied.error;
                return result;
            }
            result.combiAdded = true;
        }
    } else {
        const auto& dep = analysis.programs.dependencies.front();
        if (dep.found) {
            result.bank = dep.foundBank;
            result.number = dep.foundNumber;
        } else {
            auto placement = std::find_if(placements.begin(), placements.end(), [&](const ProgramPlacement& pl) {
                return pl.srcBank == dep.srcBank && pl.srcNumber == dep.srcNumber;
            });
            if (placement == placements.end()) {
                result.error = "No destination chosen for \"" + dep.name + "\"";
                return result;
            }
            int number = placement->dstNumber;
            if (number < 0) {
                for (const auto& p : programs_)
                    if (p.bank == placement->dstBank && looksLikeEmptyProgramName(p.name) && (number < 0 || p.number < number))
                        number = p.number;
            }
            if (number < 0 || placeProgramRecord(src.program.record, src.program.bankType, placement->dstBank, number)) {
                result.error = "The chosen destination slot for \"" + dep.name + "\" is no longer free -- pick another.";
                return result;
            }
            result.bank = placement->dstBank;
            result.number = number;
        }
    }

    // The slot itself: the source's bytes, pointing at the destination's copy.
    // A Program slot stores the raw bank code, a Combi slot the bank index
    // (readSlotParams()).
    auto bytes = src.slotRecord;
    const int code = src.isCombi ? result.bank : confirmedTimbreCodeForProgramBank(result.bank);
    if (code < 0) {
        result.error = "That Program bank can't be referenced from a Set List slot";
        return result;
    }
    bytes[kSbkBankOffset] = static_cast<uint8_t>((bytes[kSbkBankOffset] & ~kSbkBankMask) | (code & kSbkBankMask));
    bytes[kSbkNumberOffset] = static_cast<uint8_t>(result.number);
    std::vector<uint8_t> name(kRecordSize, 0);
    std::copy_n(bytes.begin(), kNameLength, name.begin());
    if (!putSongRecordBytes(setlistIndex, slot, bytes) || !putNameRecordBytes(setlistIndex, slot, name)) {
        result.error = "Couldn't write the Set List slot";
        return result;
    }
    result.ok = true;
    return result;
}

PcgFile::SetlistEntriesAnalysis PcgFile::analyzeSetlistEntriesCopy(const std::vector<SetlistEntrySource>& sources,
                                                                    int setlistIndex, int firstSlot) const {
    SetlistEntriesAnalysis result;
    auto& programs = result.programs;
    if (sources.empty()) {
        programs.error = "Nothing to copy";
        return result;
    }
    if (setlistIndex < 0 || setlistIndex >= static_cast<int>(setlists_.size())) {
        programs.error = "No such Set List";
        return result;
    }
    const auto& songs = setlists_[static_cast<size_t>(setlistIndex)].songs;
    const int count = static_cast<int>(sources.size());
    if (firstSlot < 0 || firstSlot + count > static_cast<int>(songs.size())) {
        programs.error = "Not enough slots: " + std::to_string(count) + " entries from slot " + std::to_string(firstSlot) +
                         " run past the Set List's end.";
        return result;
    }
    for (int i = 0; i < count; ++i) {
        if (!looksLikeEmptySetlistName(songs[static_cast<size_t>(firstSlot + i)].name)) {
            programs.error = std::to_string(count) + " entries need " + std::to_string(count) +
                             " empty slots in a row, but slot " + std::to_string(firstSlot + i) +
                             " is in use -- reset it, or drop further down.";
            return result;
        }
    }

    // Each entry on its own, then merged: every dependency, each source
    // Program once in `unresolved`, each distinct Combi to copy in once.
    std::vector<const CombiCopySource*> newCombis;
    auto sameCombi = [](const CombiCopySource& a, const CombiCopySource& b) {
        if (a.combiRecord != b.combiRecord || a.programs.size() != b.programs.size()) return false;
        for (size_t k = 0; k < a.programs.size(); ++k)
            if (a.programs[k].srcBank != b.programs[k].srcBank || a.programs[k].srcNumber != b.programs[k].srcNumber) return false;
        return true;
    };
    for (int i = 0; i < count; ++i) {
        const auto& src = sources[static_cast<size_t>(i)];
        const auto one = analyzeSetlistEntryCopy(src, setlistIndex, firstSlot + i);
        if (!one.programs.ok) {
            programs.error = one.programs.error;
            return result;
        }
        programs.dependencies.insert(programs.dependencies.end(), one.programs.dependencies.begin(),
                                     one.programs.dependencies.end());
        programs.unmappableTimbres.insert(programs.unmappableTimbres.end(), one.programs.unmappableTimbres.begin(),
                                          one.programs.unmappableTimbres.end());
        for (const auto& u : one.programs.unresolved) {
            const bool seen = std::any_of(programs.unresolved.begin(), programs.unresolved.end(), [&](const UnresolvedProgram& x) {
                return x.srcBank == u.srcBank && x.srcNumber == u.srcNumber;
            });
            if (!seen) programs.unresolved.push_back(u);
        }
        if (src.isCombi && !one.combiFound &&
            std::none_of(newCombis.begin(), newCombis.end(), [&](const CombiCopySource* c) { return sameCombi(*c, src.combi); }))
            newCombis.push_back(&src.combi);
    }

    // Capacity, up front.
    for (const auto& u : programs.unresolved) ++result.programsNeeded[u.bankType == ProgramBankType::Exi ? 1 : 0];
    for (const auto& p : programs_) {
        if (!looksLikeEmptyProgramName(p.name)) continue;
        const auto type = programBankTypeAt(p.bank);
        if (type) ++result.programSlotsFree[*type == ProgramBankType::Exi ? 1 : 0];
    }
    result.combisNeeded = static_cast<int>(newCombis.size());
    for (const auto& c : combis_)
        if (looksLikeEmptyCombiName(c.name)) ++result.combiSlotsFree;
    if (result.programsNeeded[0] > result.programSlotsFree[0] || result.programsNeeded[1] > result.programSlotsFree[1] ||
        result.combisNeeded > result.combiSlotsFree) {
        programs.error = "Doesn't fit: needs " + std::to_string(result.programsNeeded[0]) + " HD-1 + " +
                         std::to_string(result.programsNeeded[1]) + " EXi Program slots and " +
                         std::to_string(result.combisNeeded) + " Combi slots; this file has " +
                         std::to_string(result.programSlotsFree[0]) + " HD-1 + " + std::to_string(result.programSlotsFree[1]) +
                         " EXi and " + std::to_string(result.combiSlotsFree) + " Combi slots free.";
        return result;
    }
    programs.ok = true;
    return result;
}

PcgFile::SetlistEntriesCopyResult PcgFile::applySetlistEntriesCopy(const std::vector<SetlistEntrySource>& sources,
                                                                    int setlistIndex, int firstSlot,
                                                                    const std::vector<ProgramPlacement>& placements) {
    SetlistEntriesCopyResult result;
    const auto analysis = analyzeSetlistEntriesCopy(sources, setlistIndex, firstSlot);
    if (!analysis.programs.ok) {
        result.error = analysis.programs.error;
        return result;
    }
    for (size_t i = 0; i < sources.size(); ++i) {
        const auto one = applySetlistEntryCopy(sources[i], setlistIndex, firstSlot + static_cast<int>(i), placements);
        if (!one.ok) {
            result.error = "Stopped after " + std::to_string(result.copied) + " of " + std::to_string(sources.size()) +
                           " entries: " + one.error;
            return result;
        }
        ++result.copied;
        if (one.combiAdded) ++result.combisAdded;
    }
    result.ok = true;
    return result;
}

std::vector<PcgFile::ProgramBankTypeEntry> PcgFile::programBankTypes() const {
    std::vector<ProgramBankTypeEntry> result;
    result.reserve(programBankLocations_.size());
    for (size_t bank = 0; bank < programBankLocations_.size(); ++bank) {
        if (!programBankLocations_[bank].present) continue;
        result.push_back({static_cast<int>(bank), programBankLocations_[bank].bankType});
    }
    return result;
}

std::optional<ProgramBankType> PcgFile::programBankTypeAt(int bank) const {
    if (bankLocation(/*isProgram=*/true, bank) == nullptr) return std::nullopt;
    return programBankLocations_[static_cast<size_t>(bank)].bankType;
}

std::vector<std::string> PcgFile::topLevelChunkTags() const {
    std::vector<std::string> tags;
    if (data_.size() < 16) return tags;

    // Byte 16 is PCG1 itself (the whole-file root container, confirmed via
    // a real file: its own declared size exactly spans the rest of the
    // file), not its children -- DIV1/SLS1/PRG1/CMB1/etc. are one level
    // further in, at PCG1's own contentStart. "Top-level" here means
    // PCG1's direct children, which is what every other top-level tag in
    // this format (and the Internals pane) actually means.
    auto pcg1 = readChunk(data_, 16, data_.size());
    if (!pcg1) return tags;

    size_t pos = pcg1->contentStart;
    while (pos + 12 <= pcg1->contentEnd) {
        auto chunk = readChunk(data_, pos, pcg1->contentEnd);
        if (!chunk) break;
        tags.push_back(chunk->tag);
        pos = chunk->contentEnd + (chunk->contentEnd % 2);
    }
    return tags;
}

std::vector<PcgFile::ProgramBankInfo> PcgFile::programBankInfo() const {
    std::vector<ProgramBankInfo> result;
    result.reserve(programBankLocations_.size());
    for (size_t i = 0; i < programBankLocations_.size(); ++i) {
        const auto& loc = programBankLocations_[i];
        if (!loc.present) continue;
        result.push_back({static_cast<int>(i), loc.bankType, static_cast<int>(loc.numRecords),
                           static_cast<int>(loc.bytesPerRecord)});
    }
    return result;
}

std::vector<PcgFile::CombiBankInfo> PcgFile::combiBankInfo() const {
    std::vector<CombiBankInfo> result;
    result.reserve(combiBankLocations_.size());
    for (size_t i = 0; i < combiBankLocations_.size(); ++i) {
        const auto& loc = combiBankLocations_[i];
        if (!loc.present) continue;
        result.push_back({static_cast<int>(i), static_cast<int>(loc.numRecords), static_cast<int>(loc.bytesPerRecord)});
    }
    return result;
}

std::optional<ProgramInfo> PcgFile::decodeProgram(int bank, int number) const {
    auto off = recordOffset(/*isProgram=*/true, bank, number);
    if (!off) return std::nullopt;
    const auto& loc = programBankLocations_[static_cast<size_t>(bank)];
    return decodeProgramInfo(&data_[*off], loc.bytesPerRecord, bank, number, loc.bankType);
}

std::optional<PcgFile::ProgramCopyError> PcgFile::copyProgramFrom(const PcgFile& src, int srcBank, int srcNumber,
                                                                    int dstBank, int dstNumber) {
    // Bounds -- same pattern as decodeProgram()/decodeProgram(), just against
    // two different files' own bank tables.
    if (srcBank < 0 || srcBank >= static_cast<int>(src.programBankLocations_.size())) return ProgramCopyError::OutOfRange;
    const auto& srcLoc = src.programBankLocations_[static_cast<size_t>(srcBank)];
    if (srcNumber < 0 || static_cast<uint32_t>(srcNumber) >= srcLoc.numRecords) return ProgramCopyError::OutOfRange;

    const size_t srcOff = srcLoc.recordsStart + static_cast<size_t>(srcNumber) * srcLoc.bytesPerRecord;
    if (srcOff + srcLoc.bytesPerRecord > src.data_.size()) return ProgramCopyError::OutOfRange;
    // A copy, not a view into src.data_: src may be *this, and the write
    // below may not alias it.
    const std::vector<uint8_t> record(src.data_.begin() + static_cast<long>(srcOff),
                                      src.data_.begin() + static_cast<long>(srcOff + srcLoc.bytesPerRecord));
    return placeProgramRecord(record, srcLoc.bankType, dstBank, dstNumber);
}

std::optional<PcgFile::ProgramCopyError> PcgFile::placeProgramRecord(const std::vector<uint8_t>& record,
                                                                     ProgramBankType type, int dstBank,
                                                                     int dstNumber) {
    if (dstBank < 0 || dstBank >= static_cast<int>(programBankLocations_.size())) return ProgramCopyError::OutOfRange;
    const auto& dstLoc = programBankLocations_[static_cast<size_t>(dstBank)];
    if (dstNumber < 0 || static_cast<uint32_t>(dstNumber) >= dstLoc.numRecords) return ProgramCopyError::OutOfRange;

    if (type != dstLoc.bankType) return ProgramCopyError::BankTypeMismatch;
    if (record.size() != dstLoc.bytesPerRecord) return ProgramCopyError::RecordSizeMismatch;

    const size_t dstOff = dstLoc.recordsStart + static_cast<size_t>(dstNumber) * dstLoc.bytesPerRecord;
    if (dstOff + dstLoc.bytesPerRecord > data_.size()) return ProgramCopyError::OutOfRange;

    // Target slot already holds a *different* Program -- reject rather than
    // silently overwrite. A destination that's already byte-identical to
    // the source is still caught here too (its name is real, not an empty
    // "Init Program"/"Init EXi Program"), so this is the only occupancy
    // guard copyProgramFrom() needs -- there used to be a second one
    // (DuplicateExists) rejecting a byte-identical match anywhere ELSE in
    // the file even when the destination itself was a genuinely empty
    // slot; removed 2026-09-04, see this method's own doc comment in
    // PcgFile.h for why.
    if (const ProgramInfo* target = findProgram(dstBank, dstNumber); target && !looksLikeEmptyProgramName(target->name))
        return ProgramCopyError::TargetSlotOccupied;

    writeIntoData(dstOff, record.data(), dstLoc.bytesPerRecord);
    refreshProgramInfo(dstBank, dstNumber);

    return std::nullopt;
}

namespace {

void putU32BE(std::vector<uint8_t>& data, size_t offset, uint32_t value) {
    data[offset] = static_cast<uint8_t>(value >> 24);
    data[offset + 1] = static_cast<uint8_t>(value >> 16);
    data[offset + 2] = static_cast<uint8_t>(value >> 8);
    data[offset + 3] = static_cast<uint8_t>(value);
}

// A Program bank's ID in its bank header (format doc §2.2): INT-A..E 0-4,
// INT-F 0x8000, USER-A + k 0x20000 + k.
uint32_t programBankId(int bank) {
    if (bank < 5) return static_cast<uint32_t>(bank);
    if (bank == 5) return 0x8000;
    return 0x20000 + static_cast<uint32_t>(bank - 6);
}

// dwX in every Program bank chunk (PBK1 and MBK1 alike) of all 18 real PCGs
// at hand is 00 05 00 xx (format doc §1.3); xx, the low byte, is the checksum.
constexpr uint32_t kProgramBankDwX = 0x00050000;

constexpr uint32_t kRecordsPerProgramBank = 128;

}  // namespace

PcgFile::ResetProgramResult PcgFile::addProgramBank(int bank, ProgramBankType type,
                                                    const std::vector<uint8_t>& initRecord) {
    ResetProgramResult result;
    if (bank < 0 || bank >= kProgramBankCount) {
        result.error = "No such Program bank";
        return result;
    }
    if (bankLocation(/*isProgram=*/true, bank) != nullptr) {
        result.error = "This bank is already in the file";
        return result;
    }
    const char* tag = type == ProgramBankType::Exi ? "MBK1" : "PBK1";
    if (!classifyProgramBankType(tag, static_cast<uint32_t>(initRecord.size())).tagMatchesStride) {
        result.error = "The Init Program template (" + std::to_string(initRecord.size()) +
                       " bytes) isn't a " + (type == ProgramBankType::Exi ? "EXi" : "HD-1") + " Program record";
        return result;
    }

    std::vector<ChunkInfo> prg1;
    collectChunks(data_, 16, data_.size(), "PRG1", prg1, 0);
    std::vector<ChunkInfo> div1;
    collectChunks(data_, 16, data_.size(), "DIV1", div1, 0);
    const auto masks = readBankMasks(data_);
    if (prg1.empty()) {
        result.error = "This file has no Program section (PRG1) to add a bank to";
        return result;
    }
    if (div1.empty() || !masks) {
        result.error = "This file has no bank list (DIV1), so a new bank couldn't be numbered";
        return result;
    }

    // The bank chunks present, in file order -- the n-th is the n-th set bit
    // (bankNumbersOf()). A mask that doesn't count them means the banks were
    // numbered by file order; refuse rather than renumber them.
    std::vector<ChunkInfo> bankChunks;
    collectChunks(
        data_, prg1[0].contentStart, prg1[0].contentEnd,
        [](const std::string& t) { return t == "MBK1" || t == "PBK1"; }, bankChunks, 0);
    std::vector<int> maskBanks;
    for (int b = 0; b < kProgramBankCount; ++b) {
        if (masks->programs & (1u << b)) maskBanks.push_back(b);
    }
    if (maskBanks.size() != bankChunks.size()) {
        result.error = "This file's bank list (DIV1) doesn't match its Program banks, so a new bank couldn't be numbered";
        return result;
    }

    // Before the first bank with a higher number, else after the last bank
    // (or at the start of PRG1 when there's none).
    size_t insertAt = prg1[0].contentStart;
    for (size_t i = 0; i < bankChunks.size(); ++i) {
        if (maskBanks[i] > bank) {
            insertAt = bankChunks[i].contentStart - 12;
            break;
        }
        insertAt = bankChunks[i].contentEnd;
    }

    // The new chunk: header, bank header (format doc §2.2), 128 records.
    std::vector<uint8_t> chunk(12 + kBankHeaderSize + kRecordsPerProgramBank * initRecord.size());
    const uint32_t contentSize = static_cast<uint32_t>(chunk.size() - 12);
    std::memcpy(chunk.data(), tag, 4);
    putU32BE(chunk, 4, contentSize);
    putU32BE(chunk, 12, kRecordsPerProgramBank);
    putU32BE(chunk, 16, static_cast<uint32_t>(initRecord.size()));
    putU32BE(chunk, 20, programBankId(bank));
    for (uint32_t i = 0; i < kRecordsPerProgramBank; ++i) {
        std::copy(initRecord.begin(), initRecord.end(), chunk.begin() + static_cast<long>(24 + i * initRecord.size()));
    }
    uint32_t dwX = kProgramBankDwX;
    if (data_[kChecksumFlagOffset] == 1) {
        uint8_t sum = 0;
        for (size_t i = 12; i < chunk.size(); ++i) sum = static_cast<uint8_t>(sum + chunk[i]);
        dwX |= sum;
    }
    putU32BE(chunk, 8, dwX);

    std::vector<uint8_t> data = data_;
    // DIV1's mask bit (§2.1): banks 0-15 in the low word, 16-19 in the high.
    const size_t maskOffset = div1[0].contentStart + (bank < 16 ? kDiv1ProgramMaskLowOffset : kDiv1ProgramMaskHighOffset);
    const uint16_t mask = static_cast<uint16_t>(readU16BE(&data[maskOffset]) | (1u << (bank % 16)));
    data[maskOffset] = static_cast<uint8_t>(mask >> 8);
    data[maskOffset + 1] = static_cast<uint8_t>(mask);
    // The containers around it grow by the whole chunk: PRG1 and PCG1 (byte
    // 16, the root -- §2). Both sit before the insertion point, so their
    // offsets don't move.
    const size_t prg1Header = prg1[0].contentStart - 12;
    putU32BE(data, prg1Header + 4, readU32BE(&data[prg1Header + 4]) + static_cast<uint32_t>(chunk.size()));
    putU32BE(data, 16 + 4, readU32BE(&data[16 + 4]) + static_cast<uint32_t>(chunk.size()));
    data.insert(data.begin() + static_cast<long>(insertAt), chunk.begin(), chunk.end());

    std::string error;
    if (!loadFromMemory(std::move(data), error)) {
        // Can't happen for a file that loaded before; reported, not hidden.
        result.error = "The file didn't read back after adding the bank: " + error;
        return result;
    }
    dirty_ = true;  // loadFromMemory() counts a fresh file as clean
    result.ok = true;
    return result;
}

PcgFile::ProgramsCopyPlan PcgFile::planProgramsCopy(const PcgFile& src,
                                                    const std::vector<ProgramPlacement>& placements) const {
    ProgramsCopyPlan plan;
    plan.placements = placements;
    std::set<std::pair<int, int>> taken;
    auto fail = [&plan](size_t index, int dstNumber, std::string error) {
        plan.error = std::move(error);
        plan.failedIndex = static_cast<int>(index);
        plan.failedDstNumber = dstNumber;
        plan.placements.clear();
        return plan;
    };

    for (size_t i = 0; i < plan.placements.size(); ++i) {
        auto& pl = plan.placements[i];
        const BankLocation* srcLoc = src.bankLocation(/*isProgram=*/true, pl.srcBank);
        if (srcLoc == nullptr || pl.srcNumber < 0 || static_cast<uint32_t>(pl.srcNumber) >= srcLoc->numRecords)
            return fail(i, -1, "no such Program in the source");
        const auto& srcBankLoc = src.programBankLocations_[static_cast<size_t>(pl.srcBank)];
        const ProgramInfo* source = src.findProgram(pl.srcBank, pl.srcNumber);
        if (source == nullptr || looksLikeEmptyProgramName(source->name)) return fail(i, -1, "the source slot is empty");

        const BankLocation* dstLoc = bankLocation(/*isProgram=*/true, pl.dstBank);
        if (dstLoc == nullptr) return fail(i, -1, "the destination bank isn't in this file");
        const auto& dstBankLoc = programBankLocations_[static_cast<size_t>(pl.dstBank)];
        if (dstBankLoc.bankType != srcBankLoc.bankType)
            return fail(i, -1, "the destination bank is of the other engine type (HD-1/EXi)");
        if (dstBankLoc.bytesPerRecord != srcBankLoc.bytesPerRecord)
            return fail(i, -1, "source and destination banks don't share the same record size");

        auto isFree = [&](int number) {
            const ProgramInfo* target = findProgram(pl.dstBank, number);
            return target && looksLikeEmptyProgramName(target->name) && !taken.count({pl.dstBank, number});
        };
        if (pl.dstNumber < 0) {
            for (int n = 0; n < static_cast<int>(dstLoc->numRecords); ++n) {
                if (isFree(n)) {
                    pl.dstNumber = n;
                    break;
                }
            }
            if (pl.dstNumber < 0) return fail(i, -1, "no empty slot left in the destination bank");
        } else {
            if (static_cast<uint32_t>(pl.dstNumber) >= dstLoc->numRecords)
                return fail(i, pl.dstNumber, "no such slot in the destination bank");
            if (taken.count({pl.dstBank, pl.dstNumber}))
                return fail(i, pl.dstNumber, "two Programs would go into the same slot");
            if (!isFree(pl.dstNumber)) return fail(i, pl.dstNumber, "the destination slot already holds a Program");
        }
        taken.insert({pl.dstBank, pl.dstNumber});
    }
    plan.ok = true;
    return plan;
}

PcgFile::ProgramsCopyPlan PcgFile::copyPrograms(const PcgFile& src, const std::vector<ProgramPlacement>& placements) {
    auto plan = planProgramsCopy(src, placements);
    if (!plan.ok) return plan;
    // Every destination was checked empty and every source not, so no
    // destination is a source: a copy within one file reads nothing already
    // written.
    for (size_t i = 0; i < plan.placements.size(); ++i) {
        const auto& pl = plan.placements[i];
        if (auto error = copyProgramFrom(src, pl.srcBank, pl.srcNumber, pl.dstBank, pl.dstNumber)) {
            // The plan made every check copyProgramFrom() makes; reported
            // with how far it got rather than hidden.
            plan.ok = false;
            plan.error = "copy stopped after " + std::to_string(i) + " Programs";
            plan.failedIndex = static_cast<int>(i);
            plan.failedDstNumber = pl.dstNumber;
            return plan;
        }
    }
    return plan;
}

PcgFile::ProgramSwapResult PcgFile::swapPrograms(int bankA, int numberA, int bankB, int numberB) {
    ProgramSwapResult result;

    if (bankA < 0 || bankA >= static_cast<int>(programBankLocations_.size()) || numberA < 0 ||
        static_cast<uint32_t>(numberA) >= programBankLocations_[static_cast<size_t>(bankA)].numRecords) {
        result.error = "No such Program at the first position";
        return result;
    }
    if (bankB < 0 || bankB >= static_cast<int>(programBankLocations_.size()) || numberB < 0 ||
        static_cast<uint32_t>(numberB) >= programBankLocations_[static_cast<size_t>(bankB)].numRecords) {
        result.error = "No such Program at the second position";
        return result;
    }
    if (bankA == bankB && numberA == numberB) {
        result.ok = true;  // no-op, same as swapCombis()'s own convention
        return result;
    }

    const auto& locA = programBankLocations_[static_cast<size_t>(bankA)];
    const auto& locB = programBankLocations_[static_cast<size_t>(bankB)];
    if (locA.bankType != locB.bankType) {
        result.error = "Can't swap: the two banks are different engine types (HD-1/EXi) -- "
                        "a Program can only be loaded into a bank of the matching type.";
        return result;
    }
    if (locA.bytesPerRecord != locB.bytesPerRecord) {
        result.error = "Can't swap: the two banks don't share the same record size.";
        return result;
    }

    auto bytesA = programRecordBytes(bankA, numberA);
    auto bytesB = programRecordBytes(bankB, numberB);
    if (!bytesA || !bytesB) {
        result.error = "Couldn't read one of the two Program records";
        return result;
    }

    putProgramRecordBytes(bankA, numberA, *bytesB);
    putProgramRecordBytes(bankB, numberB, *bytesA);

    // Set List repoint -- a single pass checking each song against BOTH
    // original positions at once, same reasoning as swapCombis()'s own
    // identical loop: two SEQUENTIAL repointSetlistReferences() calls (A->B
    // then B->A) would have the second call immediately re-catch the slots
    // the first one just wrote (they now legitimately reference B) and
    // swap them straight back to A.
    for (auto& setlist : setlists_) {
        for (auto& song : setlist.songs) {
            if (!song.params.found || !song.params.isProgram) continue;
            int toBank, toNumber;
            if (song.params.bank == bankA && song.params.number == numberA) {
                toBank = bankB;
                toNumber = numberB;
            } else if (song.params.bank == bankB && song.params.number == numberB) {
                toBank = bankA;
                toNumber = numberA;
            } else {
                continue;
            }

            repointOneSetlistSlot(setlist.index, song.index, toBank, toNumber);
            result.setlistRefsRepointed++;
        }
    }

    // Combi Timbre repoint -- same single-pass-both-directions shape, per
    // Timbre instead of per Set List slot. Gated per-direction on the
    // DESTINATION bank having a confirmed raw Timbre code to repoint INTO
    // (mirrors resolveDuplicates()'s own combiRefsSkipped reasoning) --
    // structurally can't happen today since all 20 Program banks are
    // confirmed, kept for the same defensive reason.
    const int rawCodeA = confirmedTimbreCodeForProgramBank(bankA);
    const int rawCodeB = confirmedTimbreCodeForProgramBank(bankB);
    for (const auto& combi : combis_) {
        struct Repoint {
            int timbreIndex;
            int newNumber;
            int newRawCode;
        };
        std::vector<Repoint> repoints;
        int skipped = 0;
        for (int i = 0; i < static_cast<int>(combi.timbres.size()); ++i) {
            const auto& t = combi.timbres[static_cast<size_t>(i)];
            if (t.isDefault) continue;
            if (rawCodeA >= 0 && t.rawBankCode == rawCodeA && t.number == numberA) {
                if (rawCodeB < 0) {
                    ++skipped;
                    continue;
                }
                repoints.push_back({i, numberB, rawCodeB});
            } else if (rawCodeB >= 0 && t.rawBankCode == rawCodeB && t.number == numberB) {
                if (rawCodeA < 0) {
                    ++skipped;
                    continue;
                }
                repoints.push_back({i, numberA, rawCodeA});
            }
        }
        result.combiRefsSkipped += skipped;
        if (repoints.empty()) continue;

        auto bytes = combiRecordBytes(combi.bank, combi.number);
        if (!bytes) continue;  // shouldn't happen -- this combi was just read from combis_ itself
        for (const auto& r : repoints) {
            writeTimbreProgramRef(bytes->data(), bytes->size(), r.timbreIndex, r.newNumber, r.newRawCode);
            result.combiRefsRepointed++;
        }
        putCombiRecordBytes(combi.bank, combi.number, *bytes);
    }

    result.ok = true;
    return result;
}

PcgFile::ProgramSwapResult PcgFile::moveRecordWithinBank(bool isProgram, int bank, int fromNumber, int toNumber) {
    const char* kind = isProgram ? "Program" : "Combi";
    ProgramSwapResult result;

    const BankLocation* loc = bankLocation(isProgram, bank);
    if (loc == nullptr) {
        result.error = std::string("No such ") + kind + " bank";
        return result;
    }
    const uint32_t count = loc->numRecords;
    if (fromNumber < 0 || static_cast<uint32_t>(fromNumber) >= count || toNumber < 0 ||
        static_cast<uint32_t>(toNumber) >= count) {
        result.error = std::string(kind) + " index out of range";
        return result;
    }
    if (fromNumber == toNumber) {
        result.ok = true;
        return result;
    }

    auto movingBytes = recordBytes(isProgram, bank, fromNumber);
    if (!movingBytes) {
        result.error = std::string("Couldn't read the moving ") + kind + "'s record";
        return result;
    }

    // Snapshot BOTH reference kinds for the MOVING record's own original
    // position before any writes -- same identity-based reasoning
    // moveCombiWithinBank() documents (a search-then-write for this can't
    // be placed safely anywhere in the shift loop below, which reuses
    // fromNumber/toNumber as its own read/write keys throughout).
    auto movingSetlistReferrers = findSetlistReferences(isProgram, bank, fromNumber);
    // Only a Program can be a Combi Timbre's target.
    auto movingTimbreReferrers = isProgram ? findCombiTimbreReferences(bank, fromNumber) : std::vector<TimbreReference>{};

    // Same shift-the-intervening-range mechanic as moveCombiWithinBank(),
    // repointing BOTH reference kinds per shifted step.
    if (toNumber < fromNumber) {
        for (int i = fromNumber; i > toNumber; --i) {
            auto bytes = recordBytes(isProgram, bank, i - 1);
            if (!bytes) {
                result.error = std::string("Couldn't read a ") + kind + " record while shifting";
                return result;
            }
            putRecordBytes(isProgram, bank, i, *bytes);
            result.setlistRefsRepointed += repointSetlistReferences(isProgram, bank, i - 1, bank, i);
            if (isProgram) result.combiRefsRepointed += repointCombiTimbreReferences(bank, i - 1, bank, i, &result.combiRefsSkipped);
        }
    } else {
        for (int i = fromNumber; i < toNumber; ++i) {
            auto bytes = recordBytes(isProgram, bank, i + 1);
            if (!bytes) {
                result.error = std::string("Couldn't read a ") + kind + " record while shifting";
                return result;
            }
            putRecordBytes(isProgram, bank, i, *bytes);
            result.setlistRefsRepointed += repointSetlistReferences(isProgram, bank, i + 1, bank, i);
            if (isProgram) result.combiRefsRepointed += repointCombiTimbreReferences(bank, i + 1, bank, i, &result.combiRefsSkipped);
        }
    }

    putRecordBytes(isProgram, bank, toNumber, *movingBytes);

    // Apply the moving record's own repoints last, by the identities
    // captured up front -- see this function's own comment above for why.
    for (const auto& [setlistIndex, songIndex] : movingSetlistReferrers) {
        repointOneSetlistSlot(setlistIndex, songIndex, bank, toNumber);
        result.setlistRefsRepointed++;
    }
    // movingTimbreReferrers is only ever non-empty when `bank` itself has a
    // confirmed raw Timbre code (findCombiTimbreReferences() checked that to
    // find them in the first place), and toBank IS bank here (a same-bank
    // move) -- so confirmedTimbreCodeForProgramBank(bank) is guaranteed
    // non-negative whenever this loop actually runs.
    const int ownRawCode = confirmedTimbreCodeForProgramBank(bank);
    for (const auto& ref : movingTimbreReferrers) {
        repointOneCombiTimbre(ref.combiBank, ref.combiNumber, ref.timbreIndex, toNumber, ownRawCode);
        result.combiRefsRepointed++;
    }

    result.ok = true;
    return result;
}

PcgFile::ProgramSwapResult PcgFile::moveProgramWithinBank(int bank, int fromNumber, int toNumber) {
    return moveRecordWithinBank(/*isProgram=*/true, bank, fromNumber, toNumber);
}

PcgFile::CompactBankResult PcgFile::compactProgramBank(int bank) {
    CompactBankResult result;
    const BankLocation* loc = bankLocation(/*isProgram=*/true, bank);
    if (loc == nullptr) {
        result.error = "No such Program bank";
        return result;
    }
    const int count = static_cast<int>(loc->numRecords);

    // Read every record and classify it before anything is written.
    std::vector<std::vector<uint8_t>> records(static_cast<size_t>(count));
    std::vector<int> realSlots, emptySlots;
    for (int i = 0; i < count; ++i) {
        auto bytes = recordBytes(/*isProgram=*/true, bank, i);
        if (!bytes) {
            result.error = "Couldn't read a Program record";
            return result;
        }
        records[static_cast<size_t>(i)] = std::move(*bytes);
        auto info = std::find_if(programs_.begin(), programs_.end(),
                                 [&](const ProgramInfo& p) { return p.bank == bank && p.number == i; });
        const bool isEmpty = info == programs_.end() || looksLikeEmptyProgramName(info->name);
        (isEmpty ? emptySlots : realSlots).push_back(i);
    }

    // newSlot[old] -- real Programs first, then the empty slots, each in order.
    std::vector<int> newSlot(static_cast<size_t>(count));
    int next = 0;
    for (int old : realSlots) newSlot[static_cast<size_t>(old)] = next++;
    for (int old : emptySlots) newSlot[static_cast<size_t>(old)] = next++;

    // Snapshot who references each slot that moves, before any write.
    struct Moving {
        int from, to;
        std::vector<std::pair<int, int>> setlistRefs;
        std::vector<TimbreReference> timbreRefs;
    };
    std::vector<Moving> moving;
    for (int old = 0; old < count; ++old) {
        const int to = newSlot[static_cast<size_t>(old)];
        if (to == old) continue;
        moving.push_back({old, to, findSetlistReferences(/*isProgram=*/true, bank, old), findCombiTimbreReferences(bank, old)});
    }
    if (moving.empty()) {
        result.ok = true;  // already compact
        return result;
    }

    for (const auto& m : moving) putRecordBytes(/*isProgram=*/true, bank, m.to, records[static_cast<size_t>(m.from)]);

    // findCombiTimbreReferences() only finds anything for a bank with a
    // confirmed Timbre code, so rawCode is valid whenever timbreRefs is non-empty.
    const int rawCode = confirmedTimbreCodeForProgramBank(bank);
    for (const auto& m : moving) {
        for (const auto& [setlistIndex, songIndex] : m.setlistRefs) repointOneSetlistSlot(setlistIndex, songIndex, bank, m.to);
        for (const auto& t : m.timbreRefs) repointOneCombiTimbre(t.combiBank, t.combiNumber, t.timbreIndex, m.to, rawCode);
        result.setlistRefsRepointed += static_cast<int>(m.setlistRefs.size());
        result.combiRefsRepointed += static_cast<int>(m.timbreRefs.size());
    }
    for (int old : realSlots) {
        if (newSlot[static_cast<size_t>(old)] != old) ++result.moved;
    }
    result.ok = true;
    return result;
}

PcgFile::ProgramSwapResult PcgFile::moveProgramToBank(int srcBank, int srcNumber, int dstBank, int dstNumber,
                                                        const std::vector<uint8_t>& hd1InitBytes,
                                                        const std::vector<uint8_t>& exiInitBytes) {
    ProgramSwapResult result;

    if (srcBank < 0 || srcBank >= static_cast<int>(programBankLocations_.size()) || srcNumber < 0 ||
        static_cast<uint32_t>(srcNumber) >= programBankLocations_[static_cast<size_t>(srcBank)].numRecords) {
        result.error = "No such source Program";
        return result;
    }
    if (dstBank < 0 || dstBank >= static_cast<int>(programBankLocations_.size()) || dstNumber < 0 ||
        static_cast<uint32_t>(dstNumber) >= programBankLocations_[static_cast<size_t>(dstBank)].numRecords) {
        result.error = "No such destination Program";
        return result;
    }
    if (srcBank == dstBank) {
        result.error = "Use moveProgramWithinBank() for a same-bank move";
        return result;
    }

    const auto& srcLoc = programBankLocations_[static_cast<size_t>(srcBank)];
    const auto& dstLoc = programBankLocations_[static_cast<size_t>(dstBank)];
    if (srcLoc.bankType != dstLoc.bankType) {
        result.error = "Can't move: the two banks are different engine types (HD-1/EXi) -- "
                        "a Program can only be loaded into a bank of the matching type.";
        return result;
    }
    if (srcLoc.bytesPerRecord != dstLoc.bytesPerRecord) {
        result.error = "Can't move: the two banks don't share the same record size.";
        return result;
    }

    // Refuse rather than silently orphan/misdirect whoever referenced the
    // slot about to be overwritten -- same reasoning as moveCombiToBank()'s
    // own destination-referenced refusal, checked for BOTH reference kinds
    // a Program (unlike a Combi) can have.
    if (!findSetlistReferences(/*isProgram=*/true, dstBank, dstNumber).empty()) {
        result.error = "Can't overwrite -- the destination Program is still referenced by at least one Set List slot";
        return result;
    }
    if (!findCombiTimbreReferences(dstBank, dstNumber).empty()) {
        result.error = "Can't overwrite -- the destination Program is still referenced by at least one Combi Timbre";
        return result;
    }

    const auto& templateBytes = srcLoc.bankType == ProgramBankType::Hd1 ? hd1InitBytes : exiInitBytes;
    if (templateBytes.size() != srcLoc.bytesPerRecord) {
        result.error = "Init Program template size (" + std::to_string(templateBytes.size()) +
                        " bytes) doesn't match bank " + std::to_string(srcBank) + "'s own record size (" +
                        std::to_string(srcLoc.bytesPerRecord) + " bytes)";
        return result;
    }

    auto srcBytes = programRecordBytes(srcBank, srcNumber);
    if (!srcBytes) {
        result.error = "Couldn't read the source Program record";
        return result;
    }

    putProgramRecordBytes(dstBank, dstNumber, *srcBytes);
    // Vacated source refilled with the real factory template, same as
    // resetProgram() -- unlike moveCombiToBank(), no live-donor search
    // needed at all (see this method's own doc comment).
    putProgramRecordBytes(srcBank, srcNumber, templateBytes);

    result.setlistRefsRepointed = repointSetlistReferences(/*isProgram=*/true, srcBank, srcNumber, dstBank, dstNumber);
    result.combiRefsRepointed =
        repointCombiTimbreReferences(srcBank, srcNumber, dstBank, dstNumber, &result.combiRefsSkipped);

    result.ok = true;
    return result;
}

void PcgFile::refreshProgramInfo(int bank, int number) {
    if (auto info = decodeProgram(bank, number)) upsertAtSlot(programs_, std::move(*info));
}

void PcgFile::refreshCombiInfo(int bank, int number) {
    if (auto info = decodeCombi(bank, number)) upsertAtSlot(combis_, std::move(*info));
}

std::optional<CombiInfo> PcgFile::decodeCombi(int bank, int number) const {
    auto off = recordOffset(/*isProgram=*/false, bank, number);
    if (!off) return std::nullopt;
    return decodeCombiInfo(&data_[*off], combiBankLocations_[static_cast<size_t>(bank)].bytesPerRecord, bank, number);
}

std::optional<std::vector<uint8_t>> PcgFile::combiRecordBytes(int bank, int number) const {
    return recordBytes(/*isProgram=*/false, bank, number);
}

bool PcgFile::putCombiRecordBytes(int bank, int number, const std::vector<uint8_t>& bytes) {
    return putRecordBytes(/*isProgram=*/false, bank, number, bytes);
}

std::optional<std::vector<uint8_t>> PcgFile::programRecordBytes(int bank, int number) const {
    return recordBytes(/*isProgram=*/true, bank, number);
}

bool PcgFile::putProgramRecordBytes(int bank, int number, const std::vector<uint8_t>& bytes) {
    return putRecordBytes(/*isProgram=*/true, bank, number, bytes);
}

std::optional<std::vector<uint8_t>> PcgFile::songRecordBytes(int setlistIndex, int songIndex) const {
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= sbkSongsStart_.size()) return std::nullopt;
    if (songIndex < 0 || static_cast<size_t>(songIndex) >= setlists_[static_cast<size_t>(setlistIndex)].songs.size())
        return std::nullopt;

    size_t start = sbkSongsStart_[static_cast<size_t>(setlistIndex)];
    if (start == static_cast<size_t>(-1)) return std::nullopt;

    size_t songOff = start + static_cast<size_t>(songIndex) * kSbkRecordSize;
    if (songOff + kSbkRecordSize > data_.size()) return std::nullopt;

    return std::vector<uint8_t>(data_.begin() + static_cast<long>(songOff),
                                 data_.begin() + static_cast<long>(songOff + kSbkRecordSize));
}

bool PcgFile::putSongRecordBytes(int setlistIndex, int songIndex, const std::vector<uint8_t>& bytes) {
    if (bytes.size() != kSbkRecordSize) return false;
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= sbkSongsStart_.size()) return false;
    if (songIndex < 0 || static_cast<size_t>(songIndex) >= setlists_[static_cast<size_t>(setlistIndex)].songs.size())
        return false;

    size_t start = sbkSongsStart_[static_cast<size_t>(setlistIndex)];
    if (start == static_cast<size_t>(-1)) return false;

    size_t songOff = start + static_cast<size_t>(songIndex) * kSbkRecordSize;
    if (songOff + kSbkRecordSize > data_.size()) return false;

    writeIntoData(songOff, bytes.data(), bytes.size());

    Song& song = setlists_[static_cast<size_t>(setlistIndex)].songs[static_cast<size_t>(songIndex)];
    song.params = readSlotParams(data_.data(), songOff, data_.size());
    song.comment = readComment(data_.data(), songOff, data_.size());
    song.instrumentName = song.params.found
                               ? resolveInstrumentName(song.params.isProgram, song.params.bank, song.params.number)
                               : std::string();
    return true;
}

const PcgFile::BankLocation* PcgFile::bankLocation(bool isProgram, int bank) const {
    if (bank < 0) return nullptr;
    const auto b = static_cast<size_t>(bank);
    const BankLocation* loc = nullptr;
    if (isProgram) {
        if (b < programBankLocations_.size()) loc = &programBankLocations_[b];
    } else if (b < combiBankLocations_.size()) {
        loc = &combiBankLocations_[b];
    }
    return loc != nullptr && loc->present ? loc : nullptr;
}

std::optional<size_t> PcgFile::recordOffset(bool isProgram, int bank, int number) const {
    const BankLocation* loc = bankLocation(isProgram, bank);
    if (loc == nullptr || number < 0 || static_cast<uint32_t>(number) >= loc->numRecords) return std::nullopt;
    const size_t off = loc->recordsStart + static_cast<size_t>(number) * loc->bytesPerRecord;
    if (off + loc->bytesPerRecord > data_.size()) return std::nullopt;
    return off;
}

std::optional<std::vector<uint8_t>> PcgFile::recordBytes(bool isProgram, int bank, int number) const {
    auto off = recordOffset(isProgram, bank, number);
    if (!off) return std::nullopt;
    const size_t size = bankLocation(isProgram, bank)->bytesPerRecord;
    return std::vector<uint8_t>(data_.begin() + static_cast<long>(*off), data_.begin() + static_cast<long>(*off + size));
}

bool PcgFile::putRecordBytes(bool isProgram, int bank, int number, const std::vector<uint8_t>& bytes) {
    auto off = recordOffset(isProgram, bank, number);
    if (!off || bytes.size() != bankLocation(isProgram, bank)->bytesPerRecord) return false;
    writeIntoData(*off, bytes.data(), bytes.size());
    if (isProgram) refreshProgramInfo(bank, number);
    else refreshCombiInfo(bank, number);
    return true;
}

const ProgramInfo* PcgFile::findProgram(int bank, int number) const {
    for (const auto& p : programs_) {
        if (p.bank == bank && p.number == number) return &p;
    }
    return nullptr;
}

std::string PcgFile::resolveInstrumentName(bool isProgram, int bank, int number) const {
    if (isProgram) {
        if (const ProgramInfo* p = findProgram(bank, number)) return p->name;
    } else {
        for (const auto& c : combis_) {
            if (c.bank == bank && c.number == number) return c.name;
        }
    }
    return {};
}

std::optional<std::vector<uint8_t>> PcgFile::nameRecordBytes(int setlistIndex, int songIndex) const {
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= sdbSongsStart_.size()) return std::nullopt;
    if (songIndex < 0 || static_cast<size_t>(songIndex) >= setlists_[static_cast<size_t>(setlistIndex)].songs.size())
        return std::nullopt;

    size_t start = sdbSongsStart_[static_cast<size_t>(setlistIndex)];
    if (start == static_cast<size_t>(-1)) return std::nullopt;

    size_t nameOff = start + static_cast<size_t>(songIndex) * kRecordSize;
    if (nameOff + kRecordSize > data_.size()) return std::nullopt;

    return std::vector<uint8_t>(data_.begin() + static_cast<long>(nameOff),
                                 data_.begin() + static_cast<long>(nameOff + kRecordSize));
}

bool PcgFile::putNameRecordBytes(int setlistIndex, int songIndex, const std::vector<uint8_t>& bytes) {
    if (bytes.size() != kRecordSize) return false;
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= sdbSongsStart_.size()) return false;
    if (songIndex < 0 || static_cast<size_t>(songIndex) >= setlists_[static_cast<size_t>(setlistIndex)].songs.size())
        return false;

    size_t start = sdbSongsStart_[static_cast<size_t>(setlistIndex)];
    if (start == static_cast<size_t>(-1)) return false;

    size_t nameOff = start + static_cast<size_t>(songIndex) * kRecordSize;
    if (nameOff + kRecordSize > data_.size()) return false;

    // Only the 24-byte name is written; the trailer stays (`1e 02 00 00` on
    // every slot, see kRecordSize). Until 2026-12-09 records were read 4
    // bytes early (STATE.md #131), which made the Set List record's own
    // trailer `28 0f 01 00` look like a "slot 0 marker" that a whole-record
    // write would have moved -- the reason this never writes all 28 bytes.
    writeIntoData(nameOff, bytes.data(), kNameLength);
    // The SBK1 slot carries the same name (bytes 0-23, see kSbkRecordSize);
    // kept equal, as in every real file.
    if (static_cast<size_t>(setlistIndex) < sbkSongsStart_.size() &&
        sbkSongsStart_[static_cast<size_t>(setlistIndex)] != static_cast<size_t>(-1)) {
        const size_t slotOff = sbkSongsStart_[static_cast<size_t>(setlistIndex)] +
                               static_cast<size_t>(songIndex) * kSbkRecordSize;
        if (slotOff + kNameLength <= data_.size()) writeIntoData(slotOff, bytes.data(), kNameLength);
    }

    setlists_[static_cast<size_t>(setlistIndex)].songs[static_cast<size_t>(songIndex)].name =
        readRecordName(data_.data(), nameOff, data_.size());
    return true;
}

bool PcgFile::reorderSong(int setlistIndex, int fromIndex, int toIndex) {
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= setlists_.size()) return false;
    const int count = static_cast<int>(setlists_[static_cast<size_t>(setlistIndex)].songs.size());
    if (fromIndex < 0 || fromIndex >= count || toIndex < 0 || toIndex >= count) return false;
    if (fromIndex == toIndex) return true;

    auto movingName = nameRecordBytes(setlistIndex, fromIndex);
    auto movingParams = songRecordBytes(setlistIndex, fromIndex);
    if (!movingName || !movingParams) return false;

    // Shift the intervening range by one to fill the gap fromIndex leaves,
    // then drop the moving slot's own original content into the now-free
    // toIndex -- e.g. fromIndex=10,toIndex=3 shifts [3..9] to [4..10]
    // (moving backward through the range so each write's source hasn't
    // been overwritten yet); fromIndex=3,toIndex=10 shifts [4..10] to
    // [3..9] (moving forward, same reasoning).
    if (toIndex < fromIndex) {
        for (int i = fromIndex; i > toIndex; --i) {
            auto name = nameRecordBytes(setlistIndex, i - 1);
            auto params = songRecordBytes(setlistIndex, i - 1);
            if (!name || !params) return false;
            putNameRecordBytes(setlistIndex, i, *name);
            putSongRecordBytes(setlistIndex, i, *params);
        }
    } else {
        for (int i = fromIndex; i < toIndex; ++i) {
            auto name = nameRecordBytes(setlistIndex, i + 1);
            auto params = songRecordBytes(setlistIndex, i + 1);
            if (!name || !params) return false;
            putNameRecordBytes(setlistIndex, i, *name);
            putSongRecordBytes(setlistIndex, i, *params);
        }
    }

    putNameRecordBytes(setlistIndex, toIndex, *movingName);
    putSongRecordBytes(setlistIndex, toIndex, *movingParams);
    return true;
}

bool PcgFile::copySetlist(int srcSetlistIndex, int dstSetlistIndex, const std::vector<int>* slots) {
    if (srcSetlistIndex < 0 || static_cast<size_t>(srcSetlistIndex) >= setlists_.size()) return false;
    if (dstSetlistIndex < 0 || static_cast<size_t>(dstSetlistIndex) >= setlists_.size()) return false;
    if (srcSetlistIndex == dstSetlistIndex) return true;

    const int count = static_cast<int>(setlists_[static_cast<size_t>(srcSetlistIndex)].songs.size());
    std::vector<int> all;
    if (slots == nullptr) {
        for (int i = 0; i < count; ++i) all.push_back(i);
        slots = &all;
    }
    for (int i : *slots) {
        if (i < 0 || i >= count) return false;
    }
    for (int i : *slots) {
        auto name = nameRecordBytes(srcSetlistIndex, i);
        auto params = songRecordBytes(srcSetlistIndex, i);
        if (!name || !params) return false;
        if (!putNameRecordBytes(dstSetlistIndex, i, *name)) return false;
        if (!putSongRecordBytes(dstSetlistIndex, i, *params)) return false;
    }
    return true;
}

bool PcgFile::resetSetlistSlots(int setlistIndex, const std::vector<int>& slots, const std::string& name) {
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= setlists_.size()) return false;
    const int count = static_cast<int>(setlists_[static_cast<size_t>(setlistIndex)].songs.size());
    for (int i : slots) {
        if (i < 0 || i >= count) return false;
    }

    const std::vector<uint8_t> blankParams(kSbkRecordSize, 0);
    // putNameRecordBytes() only writes the 24-byte name, so the trailer
    // bytes here are never used -- each slot keeps its own.
    std::vector<uint8_t> nameRecord(kRecordSize, 0);
    std::copy_n(name.begin(), std::min(name.size(), kNameLength), nameRecord.begin());

    for (int i : slots) {
        if (!putSongRecordBytes(setlistIndex, i, blankParams)) return false;
        if (!putNameRecordBytes(setlistIndex, i, nameRecord)) return false;
    }
    return true;
}

int PcgFile::insertSetlistSlot(int setlistIndex, int at, const std::string& name) {
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= setlists_.size()) return -1;
    const auto& songs = setlists_[static_cast<size_t>(setlistIndex)].songs;
    const int count = static_cast<int>(songs.size());
    if (at < 0 || at >= count) return -1;

    int gap = at;
    while (gap < count && !looksLikeEmptySetlistName(songs[static_cast<size_t>(gap)].name)) ++gap;
    if (gap == count) return -2;

    // Moving the empty slot up to `at` shifts [at..gap-1] down by one.
    if (!reorderSong(setlistIndex, gap, at)) return -1;
    if (!resetSetlistSlots(setlistIndex, {at}, name)) return -1;
    return gap - at;
}

int PcgFile::compactSetlist(int setlistIndex) {
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= setlists_.size()) return -1;
    const auto& songs = setlists_[static_cast<size_t>(setlistIndex)].songs;
    const int count = static_cast<int>(songs.size());

    // Real songs first, then the empty ones, each in their current order.
    std::vector<int> order;
    for (int i = 0; i < count; ++i) {
        if (!looksLikeEmptySetlistName(songs[static_cast<size_t>(i)].name)) order.push_back(i);
    }
    int moved = 0;
    for (int i = 0; i < static_cast<int>(order.size()); ++i) {
        if (order[static_cast<size_t>(i)] != i) ++moved;
    }
    if (moved == 0) return 0;  // already compact, nothing written
    for (int i = 0; i < count; ++i) {
        if (looksLikeEmptySetlistName(songs[static_cast<size_t>(i)].name)) order.push_back(i);
    }
    return applySetlistOrder(setlistIndex, order) ? moved : -1;
}

bool PcgFile::sortSetlist(int setlistIndex, bool ascending) {
    if (setlistIndex < 0 || static_cast<size_t>(setlistIndex) >= setlists_.size()) return false;

    const auto& songs = setlists_[static_cast<size_t>(setlistIndex)].songs;
    const int count = static_cast<int>(songs.size());

    // looksLikeEmptySetlistName(), not a bare name.empty() check (FIXED
    // 2026-09-04, flagged when resetEntry()'s own "- Init Setlist -" marker
    // was introduced -- reported directly as still not fixed the same
    // round): a freshly-reset slot's name is that literal marker text, not
    // blank, so a plain .empty() check would have sorted it alphabetically
    // among real content (starting with "-", near the top under ascending)
    // instead of landing with the genuinely untouched slots at the end.
    std::vector<int> order(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) order[static_cast<size_t>(i)] = i;
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const bool aEmpty = looksLikeEmptySetlistName(songs[static_cast<size_t>(a)].name);
        const bool bEmpty = looksLikeEmptySetlistName(songs[static_cast<size_t>(b)].name);
        if (aEmpty != bEmpty) return !aEmpty;  // non-empty always sorts before empty
        if (aEmpty) return false;              // both empty -- keep their relative order
        return ascending ? songs[static_cast<size_t>(a)].name < songs[static_cast<size_t>(b)].name
                          : songs[static_cast<size_t>(a)].name > songs[static_cast<size_t>(b)].name;
    });
    return applySetlistOrder(setlistIndex, order);
}

// Shared by sortSetlist() and compactSetlist(): slot i receives the content
// of slot order[i]. Snapshots every slot's raw bytes before writing any of
// them back -- this touches all slots in a new, non-contiguous order (unlike
// reorderSong()'s single-range shift), so there's no safe direction to
// read-then-write in without a slot's own bytes getting overwritten before
// something else has read them.
bool PcgFile::applySetlistOrder(int setlistIndex, const std::vector<int>& order) {
    const int count = static_cast<int>(order.size());
    std::vector<std::vector<uint8_t>> names(static_cast<size_t>(count));
    std::vector<std::vector<uint8_t>> params(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        auto name = nameRecordBytes(setlistIndex, i);
        auto p = songRecordBytes(setlistIndex, i);
        if (!name || !p) return false;
        names[static_cast<size_t>(i)] = std::move(*name);
        params[static_cast<size_t>(i)] = std::move(*p);
    }
    for (int i = 0; i < count; ++i) {
        const size_t from = static_cast<size_t>(order[static_cast<size_t>(i)]);
        if (!putNameRecordBytes(setlistIndex, i, names[from])) return false;
        if (!putSongRecordBytes(setlistIndex, i, params[from])) return false;
    }
    return true;
}

}  // namespace kronos
