// Synthetic .PCG builder shared by the C++ tests (pcg_file_test) and the
// bridge contract tests (bridge_contract_runner) -- moved out of
// pcg_file_test.cpp unchanged, 2026-12-12. See SyntheticPcg.h.

#include "SyntheticPcg.h"

namespace synthetic_pcg {

// --- Synthetic .PCG byte-builder helpers ------------------------------

void pushU32BE(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(static_cast<uint8_t>((x >> 24) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 16) & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(x & 0xFF));
}

void pushZeros(std::vector<uint8_t>& v, size_t n) { v.insert(v.end(), n, uint8_t{0}); }

// A 4-byte-prefix + 24-byte space/NUL-padded name field, the shape shared by
// Set List/Song records (SDB1) and bank records (PBK1/CBK1) -- see
// docs/content/format/index.md. `prefix` is arbitrary/unused data before the name.
void pushNameRecord(std::vector<uint8_t>& v, const std::string& name, size_t totalSize) {
    size_t start = v.size();
    pushZeros(v, totalSize);
    for (size_t i = 0; i < name.size() && i < totalSize; ++i) v[start + i] = static_cast<uint8_t>(name[i]);
}

// One CBK1 Combi record: name at offset 0 (same shape as PBK1), plus a
// couple of Timbre-to-Program references at the confirmed fixed stride
// (docs/content/format/index.md's "Combi Timbre references" section) -- byte0=number,
// byte1=rawBankCode, byte2's top 3 bits=status. Timbres 0 and 1 are set
// here; every other Timbre (2..15) stays all-zero, matching a genuinely
// unassigned Timbre (isDefault=true).
// (kTimbreBaseOffset / kTimbreStride: SyntheticPcg.h)

std::vector<uint8_t> makeCbkCombiRecord(const std::string& name, size_t totalSize) {
    std::vector<uint8_t> rec(totalSize, 0);
    for (size_t i = 0; i < name.size() && i < totalSize; ++i) rec[i] = static_cast<uint8_t>(name[i]);
    rec[kTimbreBaseOffset] = 5;                                   // Timbre 0 -> Program number 5
    rec[kTimbreBaseOffset + 1] = 1;                               // Timbre 0 -> raw bank code 1 (INT-B)
    rec[kTimbreBaseOffset + 2] = static_cast<uint8_t>(1 << 5);     // status Internal
    // Timbre 1 -> raw bank code 20 (USER-D, PBK1 file-order index 9 --
    // see kConfirmedTimbreBanks in PcgFile.cpp) -- exercises the raw-code
    // <-> file-order-index translation for a bank where the two numbers
    // differ, not just the INT-A..D range where they happen to coincide.
    rec[kTimbreBaseOffset + kTimbreStride] = 7;                                // Timbre 1 -> Program number 7
    rec[kTimbreBaseOffset + kTimbreStride + 1] = 20;                           // Timbre 1 -> raw bank code 20 (USER-D)
    rec[kTimbreBaseOffset + kTimbreStride + 2] = static_cast<uint8_t>(1 << 5);  // status Internal
    return rec;
}

// Real chunk header shape (confirmed via
// docs/external/Synthify-Kronos-PCG-File-Structures.xlsx, see PcgFile.cpp's
// readChunk()): [4-char tag][u32be size][4-byte unknown "dwX"][content].
// `dwX` itself is arbitrary/unused data here -- nothing in the parser reads
// it, only skips past it -- but it must be PRESENT (12-byte header, not the
// old 8-byte tag+size-only shape) for this fixture to actually exercise the
// real on-disk layout.
void appendChunk(std::vector<uint8_t>& out, const char* tag, const std::vector<uint8_t>& content) {
    out.insert(out.end(), tag, tag + 4);
    pushU32BE(out, static_cast<uint32_t>(content.size()));
    pushU32BE(out, 0);  // dwX -- unknown, unused by the parser
    out.insert(out.end(), content.begin(), content.end());
}

// One 542-byte SBK1 song record with the given Program bank/number and
// Comment, plus Font size/Transpose encoded via the confirmed bit-packing
// (docs/content/format/index.md §4.4): Font size's low 2 bits and Type+Color share byte
// +12, Font size's high bit and Transpose's low 3 bits share byte +17,
// Transpose's high 3 bits share byte +13 with Bank. `colorField1based` and
// `garbageLow4` deliberately poke bits Font size/Transpose/Bank/Color do
// NOT own, to prove decoding only reads the bits it actually owns (mirrors
// setlist-editor-comment-and-font.test.js's bit-preservation check, but for the C++
// decoder instead of the JS encoder). Byte +12 has no spare bit left to
// poke this way anymore -- Type is confirmed 2 bits wide (bits0-1, not
// just bit0), so combined with Color (bits2-5) and Font size (bits6-7)
// every bit in this byte is now owned by something real.
std::vector<uint8_t> makeSbkSongRecord(bool isProgram, int bank, int number, int colorField1based, int holdTime,
                                        int volume, int fontSizeValue, int transpose, int garbageLow4,
                                        const std::string& comment) {
    std::vector<uint8_t> rec(542, 0);

    int unsigned6 = transpose >= 0 ? transpose : transpose + 64;
    int bankHigh3 = (unsigned6 >> 3) & 0x07;
    int fontLow3 = unsigned6 & 0x07;

    uint8_t typeColor = 0;
    typeColor |= isProgram ? 0x01 : 0x00;  // Type: bits0-1, 0=Combi/1=Program/2=Song -- see kSbkTypeMask in PcgFile.cpp
    typeColor |= static_cast<uint8_t>(((colorField1based - 1) & 0x0F) << 2);
    typeColor |= static_cast<uint8_t>((fontSizeValue & 0x02) ? 0x80 : 0x00);
    typeColor |= static_cast<uint8_t>((fontSizeValue & 0x01) ? 0x40 : 0x00);

    uint8_t bankByte = static_cast<uint8_t>((bank & 0x1F) | (bankHigh3 << 5));
    uint8_t fontTransposeByte =
        static_cast<uint8_t>((garbageLow4 & 0x0F) | ((fontSizeValue & 0x04) ? 0x10 : 0x00) | (fontLow3 << 5));

    rec[24] = typeColor;  // Korg SetList.txt slot offsets (the slot name is 0-23)
    rec[25] = bankByte;
    rec[26] = static_cast<uint8_t>(number);
    rec[27] = static_cast<uint8_t>(holdTime + 1);
    rec[28] = static_cast<uint8_t>(volume);
    rec[29] = fontTransposeByte;

    for (size_t i = 0; i < comment.size() && 30 + i < rec.size() - 1; ++i) {
        rec[30 + i] = static_cast<uint8_t>(comment[i]);
    }
    return rec;
}

// Builds a whole synthetic KORG file: one Set List (SDB1), its slot params
// (SBK1), and two PBK1 Program banks -- bank 0 has an intentional byte-exact
// duplicate pair (records 0 and 1), bank 1 has two distinct records, one of
// which (bank 1, number 0) is what both crafted song slots reference, so
// programSetlistUsages() has something real to count.
std::vector<uint8_t> buildSyntheticPcgFile() {
    constexpr uint32_t kSongsPerSetlist = 128;
    constexpr size_t kRecordSize = 28;      // SDB1 name-record stride
    constexpr size_t kSbkSetlistNameSize = 24;  // Korg SetList.txt: name, 128 slots, 16-byte trailer
    constexpr size_t kSbkTrailerSize = 16;
    constexpr size_t kSbkRecordSize = 542;
    constexpr size_t kBankRecordSize = 32;  // PBK1 record stride for this test (real files use ~4960)

    // SDB1: two Set Lists. Setlist 0 ("Test Setlist") has song 0/1 named --
    // the original fixture content, still exercised by every test below
    // that references setlists()[0]. Setlist 1 ("Gig Setlist") exists
    // purely for copySetlist()'s own test: one pre-existing song ("Old
    // Song") that a copy from setlist 0 must overwrite, proving the
    // operation actually writes into the destination rather than just
    // reading the source. Header is 2 u32be fields (numSetlists,
    // bytesPerSetlist) -- NOT 3; there is no separate leading "count"
    // field, see PcgFile.cpp's own note on this (confirmed against a real
    // 36MB backup, 2026-08-08).
    std::vector<uint8_t> sdb1;
    pushU32BE(sdb1, 2);                                     // numSetlists
    pushU32BE(sdb1, (kSongsPerSetlist + 1) * kRecordSize);  // bytesPerSetlist
    pushU32BE(sdb1, 0);  // bank ID (format doc §2.2)
    pushNameRecord(sdb1, "Test Setlist", kRecordSize);
    pushNameRecord(sdb1, "Song Zero", kRecordSize);
    pushNameRecord(sdb1, "Song One", kRecordSize);
    for (uint32_t k = 2; k < kSongsPerSetlist; ++k) pushZeros(sdb1, kRecordSize);
    pushNameRecord(sdb1, "Gig Setlist", kRecordSize);
    pushNameRecord(sdb1, "Old Song", kRecordSize);
    for (uint32_t k = 1; k < kSongsPerSetlist; ++k) pushZeros(sdb1, kRecordSize);

    // SBK1: same two Set Lists' slot params. Setlist 0, song 0 -> Program
    // bank1/number0, Font size L (3), transpose -5. Song 1 -> same Program
    // (bank1/number0, to exercise a 2-usage count), Font size XS (1),
    // transpose +20. Setlist 1, song 0 -> a different Program
    // (bank1/number1), distinct Comment -- copySetlist()'s test overwrites
    // this with setlist 0's song 0 and confirms the old content is gone.
    std::vector<uint8_t> sbk1;
    pushU32BE(sbk1, 2);  // numSetlists
    pushU32BE(sbk1, static_cast<uint32_t>(kSbkSetlistNameSize + kSongsPerSetlist * kSbkRecordSize + kSbkTrailerSize));  // bytesPerSetlist
    pushU32BE(sbk1, 0);  // bank ID (format doc §2.2)
    pushZeros(sbk1, kSbkSetlistNameSize);
    auto song0 = makeSbkSongRecord(/*isProgram=*/true, /*bank=*/1, /*number=*/0, /*color=*/1, /*holdTime=*/4,
                                    /*volume=*/100, /*fontSizeValue=*/3, /*transpose=*/-5,
                                    /*garbageLow4=*/0x0B, "Hello test");
    auto song1 = makeSbkSongRecord(/*isProgram=*/true, /*bank=*/1, /*number=*/0, /*color=*/5, /*holdTime=*/9,
                                    /*volume=*/80, /*fontSizeValue=*/1, /*transpose=*/20,
                                    /*garbageLow4=*/0x05, "second");
    sbk1.insert(sbk1.end(), song0.begin(), song0.end());
    sbk1.insert(sbk1.end(), song1.begin(), song1.end());
    for (uint32_t k = 2; k < kSongsPerSetlist; ++k) pushZeros(sbk1, kSbkRecordSize);
    pushZeros(sbk1, kSbkTrailerSize);
    pushZeros(sbk1, kSbkSetlistNameSize);
    auto gigSong0 = makeSbkSongRecord(/*isProgram=*/true, /*bank=*/1, /*number=*/1, /*color=*/2, /*holdTime=*/2,
                                       /*volume=*/60, /*fontSizeValue=*/0, /*transpose=*/0,
                                       /*garbageLow4=*/0x00, "should be overwritten");
    sbk1.insert(sbk1.end(), gigSong0.begin(), gigSong0.end());
    for (uint32_t k = 1; k < kSongsPerSetlist; ++k) pushZeros(sbk1, kSbkRecordSize);
    pushZeros(sbk1, kSbkTrailerSize);

    // PBK1 bank 0: records 0 and 1 byte-identical (a duplicate pair), record
    // 2 unique -- exercises findDuplicatePrograms(). Records 3 and 4 are
    // left empty (all-zero -- an unassigned slot, same convention as an
    // unused Set List song slot) so testCopyProgramFrom() has genuinely
    // empty same-type targets to copy into.
    std::vector<uint8_t> pbk1BankA;
    pushU32BE(pbk1BankA, 5);  // numRecords
    pushU32BE(pbk1BankA, static_cast<uint32_t>(kBankRecordSize));  // bytesPerRecord
    pushU32BE(pbk1BankA, 0);  // bank ID (format doc §2.2)
    pushNameRecord(pbk1BankA, "Test Program A", kBankRecordSize);
    pushNameRecord(pbk1BankA, "Test Program A", kBankRecordSize);  // byte-exact duplicate of the record above
    pushNameRecord(pbk1BankA, "Unique Program", kBankRecordSize);
    pushZeros(pbk1BankA, kBankRecordSize);  // record 3 -- empty
    size_t record4Start = pbk1BankA.size();
    pushZeros(pbk1BankA, kBankRecordSize);  // record 4 -- empty
    // Differ from record 3 in a byte outside the name field (the record's
    // last byte; the name is 0..23) -- both still decode to an empty name, but two
    // byte-IDENTICAL empty records would otherwise register as a spurious
    // second duplicate pair, breaking the "exactly one duplicate group"
    // check below.
    pbk1BankA[record4Start + kBankRecordSize - 1] = 0xFF;

    // PBK1 bank 1: two distinct records -- number 0 is what both song slots
    // above reference.
    std::vector<uint8_t> pbk1BankB;
    pushU32BE(pbk1BankB, 2);  // numRecords
    pushU32BE(pbk1BankB, static_cast<uint32_t>(kBankRecordSize));  // bytesPerRecord
    pushU32BE(pbk1BankB, 0);  // bank ID (format doc §2.2)
    pushNameRecord(pbk1BankB, "Bank1 Program0", kBankRecordSize);
    pushNameRecord(pbk1BankB, "Bank1 Program1", kBankRecordSize);

    // CBK1 bank 0: one Combi record with a real Timbre 0 (Program bank1/
    // number5, status Internal) and 15 default/unassigned Timbres.
    const size_t kCombiRecordSize = kTimbreBaseOffset + kTimbreStride * 16;
    std::vector<uint8_t> cbk1BankA;
    pushU32BE(cbk1BankA, 1);  // numRecords
    pushU32BE(cbk1BankA, static_cast<uint32_t>(kCombiRecordSize));  // bytesPerRecord
    pushU32BE(cbk1BankA, 0);  // bank ID (format doc §2.2)
    auto combi0 = makeCbkCombiRecord("Test Combi", kCombiRecordSize);
    cbk1BankA.insert(cbk1BankA.end(), combi0.begin(), combi0.end());

    // Real hierarchy (docs/content/format/index.md §2), not a flat sibling list: SDB1/SBK1
    // nest inside SLS1, PBK1/MBK1 inside PRG1, CBK1 inside CMB1 -- each
    // wrapping chunk's own declared `size` is exactly the sum of its
    // children's full sizes (header + content each), the invariant
    // readChunk()'s recursive walk depends on. A DIV1 sibling (content
    // deliberately empty -- this project doesn't decode it) sits before
    // SLS1, matching real file order and exercising a zero-size chunk.
    // Nesting this way is what actually exercises readChunk()'s 12-byte
    // header fix end-to-end -- a flat sibling list (the previous shape of
    // this fixture) still passed even with the old, wrong 8-byte-header
    // math, because nothing was nested deeply enough to drift out of sync.
    std::vector<uint8_t> sls1Content;
    appendChunk(sls1Content, "SDB1", sdb1);
    appendChunk(sls1Content, "SBK1", sbk1);

    std::vector<uint8_t> prg1Content;
    appendChunk(prg1Content, "PBK1", pbk1BankA);
    // Tagged MBK1 (EXi), not PBK1, so the synthetic fixture exercises both
    // classifyProgramBankType() paths end-to-end through loadFromMemory(),
    // not just the standalone unit test below. The toy kBankRecordSize (32)
    // deliberately doesn't match either real HD-1/EXi stride (4960/3706) --
    // that's fine, tagMatchesStride is expected to be false for both banks
    // in this synthetic fixture; only `type` (derived from the tag) matters
    // for the end-to-end assertions.
    appendChunk(prg1Content, "MBK1", pbk1BankB);

    std::vector<uint8_t> cmb1Content;
    appendChunk(cmb1Content, "CBK1", cbk1BankA);

    // PCG1 itself is a real chunk starting at byte 16 (confirmed against a
    // real 36MB backup, 2026-08-08: its own declared size exactly spans
    // the rest of the file) -- DIV1/SLS1/PRG1/CMB1 are its children, one
    // level in, not siblings alongside some 16-byte "file header" that
    // already consumes PCG1's own tag+size+dwX.
    std::vector<uint8_t> pcg1Content;
    appendChunk(pcg1Content, "DIV1", {});
    appendChunk(pcg1Content, "SLS1", sls1Content);
    appendChunk(pcg1Content, "PRG1", prg1Content);
    appendChunk(pcg1Content, "CMB1", cmb1Content);

    std::vector<uint8_t> data;
    data.insert(data.end(), {'K', 'O', 'R', 'G'});
    pushZeros(data, 12);  // pad to the 16-byte offset every chunk walk starts from
    appendChunk(data, "PCG1", pcg1Content);
    return data;
}

}  // namespace synthetic_pcg
