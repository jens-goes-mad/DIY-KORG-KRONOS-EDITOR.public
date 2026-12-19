#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace kronos {

// Confirmed by diffing purpose-built test files (setlist_test.PCG, and
// later test_1.PCG for Font size/Transpose specifically) where each
// parameter was varied in isolation across known slots -- see
// docs/content/format/index.md's "SBK1" section (§4.3-4.4) for the byte-level
// derivation, including the bit-packing note: Font size and Transpose
// each share a byte with Color/Bank respectively, so reading (or
// writing) any of these four fields must mask to the bits it actually
// owns -- see PcgFile.cpp's readSlotParams() for the exact masks.
//
// 0=S (the true baseline -- zero extra bits set), 1=XS, 2=M, 3=L, 4=XL --
// not alphabetical/size order, that's just what the confirmed bit
// encoding produces (see docs/content/format/index.md §4.4).
enum class FontSize { S, XS, M, L, XL };

struct SlotParams {
    bool isProgram = true;  // true = Program, false = Combi
    // The stored byte (masked to its own 5 bits -- see docs/content/format/index.md
    // §4.3) is a raw bank CODE, the same number space as a Combi Timbre's
    // (§6.2: USER-A = 17, USER-AA = 24, ...), not a PBK1 file-order index.
    // `bank` is translated for Programs (programBankForConfirmedTimbreCode(),
    // -1 for an indexless code such as GM) so every Program-side caller can
    // keep comparing it against ProgramInfo::bank; Combis use it as-is.
    int rawBankCode = 0;
    int bank = 0;
    int number = 0;         // program/combi number within that bank (0-127)
    int color = 1;          // 1-based color index (1..16 -- masked to this field's own bits, see §4.3)
    int holdTime = 0;       // Hold Time value
    int volume = 127;       // 0-127, MIDI-style
    FontSize fontSize = FontSize::S;
    int transpose = 0;      // semitones, signed (confirmed range -24..+24; encoding supports -32..+31)
    bool found = false;     // false if this slot had no SBK1 record at all (e.g. SBK1 missing/malformed)
};

// One song/program slot within a Set List.
struct Song {
    int index = 0;       // 0-based slot position within its Set List (0..127)
    std::string name;     // may be empty -- an unused slot
    SlotParams params;    // from SBK1; params.found is false if SBK1 wasn't parseable
    std::string comment;  // free-text comment, may contain \r\n line breaks; may be empty
    // The actual Combi's own name, looked up from the CMB1/CBK1 instrument
    // bank by params.bank/params.number -- only populated when
    // params.isProgram is false. Program-side lookup (PRG1/PBK1/MBK1) is
    // not implemented yet -- its bank layout is more complex, see
    // README.md. Empty if not applicable/not found.
    std::string instrumentName;
};

// One of the Kronos's 128 Set Lists.
struct Setlist {
    int index = 0;                 // 0-based Set List number (0..127)
    std::string name;              // e.g. "Preload Set List", or "Set List 005" if never renamed
    std::vector<Song> songs;       // always 128 entries (a real Kronos Set List has exactly 128 slots)
};

// A Program bank's underlying storage/engine family. NOT fixed per bank
// index -- Kronos OS 3.0+ lets a user reassign INT Program Banks between
// HD-1 and EXi, so this is read per-file from data already parsed at load
// time (the bank's own chunk tag, cross-checked against its declared
// per-record byte stride), never a hardcoded per-bank-index table -- see
// src/kronos/ProgramDecoder.h's classifyProgramBankType() and
// docs/external/README.md for the sources this came from. Practically:
// a Program can only be loaded into a bank of the matching type, and a
// Combi's Timbre references only mean anything if the physical bank/number
// they point at actually holds a Program (of the right type) -- relevant
// to any future cross-dataset "move/merge patches" feature, not to
// anything built yet.
//
// NOT YET independently verified against a real Kronos backup by this
// project's own "no guessing" standard -- see docs/external/README.md's
// caveat before trusting this for anything beyond its own unit test.
//
// One thing IS confirmed directly (real hardware behavior, 2026-08-07,
// see docs/content/format/index.md §5.2): engine assignment is a global, per-BANK
// setting on the unit -- Programs within one bank can never mix engines,
// and a bank's storage is all-or-nothing (always exactly 128 slots, never
// partially saved). That's exactly why this type is tracked once per bank
// here, never per record -- confirmed behavior, even though the specific
// MBK1=EXi/PBK1=HD-1 tag mapping itself remains externally sourced only.
enum class ProgramBankType { Hd1, Exi };

// One Program's table row: `bank`/`name`/`number` are raw Kronos fields,
// read directly off PRG1's MBK1/PBK1 banks (see docs/content/format/index.md §5.2) by
// src/kronos/ProgramDecoder.h. `contentHash` is deliberately NOT a Kronos
// format field -- it's this project's own application-level bookkeeping
// (an FNV-1a hash of the record's raw bytes, for byte-exact duplicate
// detection), computed once and cached here rather than recomputed on
// every use. See docs/content/components/index.md for why this
// raw-field/derived-data split is kept explicit rather than blurred.
// `bankType` is likewise derived bookkeeping, not a per-record Kronos field
// -- see ProgramBankType's own doc comment above.
struct ProgramInfo {
    int bank = 0;
    int number = 0;
    std::string name;
    uint64_t contentHash = 0;
    ProgramBankType bankType = ProgramBankType::Hd1;
    // Raw "EXi1 Common > Algorithm Type" byte (0-9) -- see
    // ProgramFields::exiAlgorithmType's doc comment (ProgramDecoder.h) for
    // the confirmed enum/offset. Only meaningful when bankType == Exi.
    int exiAlgorithmType = 0;
    // HD-1 Programs only (always false for EXi): the kinds of sample bank
    // this Program actually plays -- user samples (a .KSC user bank, or the
    // Sampling-mode "Old RAM") and/or Korg EXs libraries. See
    // hd1PlayedSampleSources()'s doc comment (ProgramDecoder.h). Drives the
    // frontend's orange / light-gray sample icon.
    bool usesUserSamples = false;
    bool usesExsSamples = false;
    // The Program's KARMA module's GE Number (KarmaDecoder.h, format doc
    // §6.4): 0-2047 a Korg preset GE, 2048+ a User GE; -1 if unreadable.
    int karmaGe = -1;
};

// Whether a Program's name marks an empty slot: Korg's "Init Program" /
// "Init EXi Program", or this app's own cleared-slot template names. The one
// rule every "is this slot free" check uses (see the definition's comment).
bool looksLikeEmptyProgramName(const std::string& name);

// The same for Combis: Korg's "Init Combi" and this app's "- Init Combi -".
bool looksLikeEmptyCombiName(const std::string& name);

// The same for Set List slots: a blank name, or this app's "- Init Setlist -".
bool looksLikeEmptySetlistName(const std::string& name);

// A Timbre's on/off + source-engine status, read from the byte immediately
// after its [number][bank] pair (byte offset +2 within the Timbre block):
// the top 3 bits ((byte >> 5) & 0x07) give this status, confirmed against
// an independent external reference (DaBlick/PCG-Tools' "PCG Structure
// Kronos.txt", see docs/content/format/index.md) and cross-checked against this project's
// own real Combi samples. `Off` is what every genuinely-unassigned Timbre
// slot shows; the lower 5 bits of the same byte are NOT part of this --
// they hold the Timbre's MIDI channel (TimbreRef::midiChannel below).
enum class TimbreStatus { Off, Internal, External, Ex2, Unknown };

// One Combi Timbre's Program reference, read directly from the Combi's raw
// record bytes at a fixed stride (see docs/content/format/index.md's "Combi Timbre
// references" section for how this was derived from real Combi samples the
// project owner provided directly, and independently cross-checked against
// DaBlick/PCG-Tools' reference doc). Encoding: byte 0 = Program number, byte
// 1 = a raw bank code -- confirmed NOT to be the same index space
// ProgramInfo::bank/SlotParams::bank use (those are PBK1 file order; this
// is some other, absolute Kronos-internal numbering). Only a handful of
// codes are confirmed to a named bank so far (see kronos::timbreBankName);
// every other code is real but not yet identified.
struct TimbreRef {
    int number = 0;
    int rawBankCode = 0;
    TimbreStatus status = TimbreStatus::Off;
    // true when number==0 && rawBankCode==0 -- this Timbre slot has no real
    // Program reference stored at all (as opposed to having one that's
    // just currently switched off -- see `status`). Deliberately NOT tied
    // to status: a Timbre can hold a genuine, non-zero bank/number while
    // status is Off (e.g. temporarily disabled without clearing its
    // assignment), and that should still count as "this Combi references
    // that Program" for anything safety-related (e.g. deciding whether a
    // Program is safe to delete) -- only isDefault means "nothing here."
    bool isDefault = true;
    // The Timbre's own "Volume" (0-127) -- see decodeCombiTimbreVolume() in
    // CombiDecoder.h for where it's read and how it was confirmed. -1 when
    // the record is too short to hold it.
    int volume = -1;
    // Raw "MIDI Channel" -- the status byte's lower 5 bits (docs/external/
    // KORG/CombiAndSongTimbreSet.txt: "Timbre1 > MIDI Channel", SysEx 4804
    // bits 4~0, `00~10` -> `1~Global`). Earlier misread as the Timbre's own
    // 0-based index (it often counts up across unused slots); disproven
    // 2026-10-11 against K1_20260418.PCG, Combi U-A 001 "Separate Ways",
    // whose Timbres 1 and 2 share one channel on the real unit and both
    // store 1 here. 0-15 = channel 1-16, 16 = Global per Korg's table (the
    // +1 display mapping itself isn't hardware-checked yet). -1 when the
    // record is too short to hold it.
    int midiChannel = -1;
};

// Returns the confirmed bank name for a raw Combi Timbre bank code (e.g.
// "USER-D"), or an empty string if this code hasn't been identified yet.
// NOT the same lookup as the Program/Combi bank arrays used elsewhere --
// see TimbreRef's comment.
std::string timbreBankName(int rawBankCode);

// Whether `programBank` (this project's PBK1 file-order Program bank
// index, see ProgramInfo::bank) has an independently-confirmed Combi
// Timbre raw bank code (TimbreRef::rawBankCode) -- true for the 8 banks in
// PcgFile.cpp's kConfirmedTimbreBanks table (INT-A..D, USER-A/D/F/AA, see
// docs/content/format/index.md §6.2). The two numbering schemes coincide for INT-A..D
// (both use 0..3) but diverge for the other 4 (e.g. USER-D is file-order
// index 11 but Timbre code 20) -- combiUsagesForProgram()/
// combiUsageCounts() translate between the two via that same table rather
// than assuming they're numerically equal, so Combi usage counting is
// correct for all 8, not just the range where the numbers happen to
// match. Every other Program bank has no confirmed Timbre code at all yet
// -- counting Combi usage for those would be a guess, so it's not
// attempted.
bool isConfirmedTimbreProgramBank(int programBank);

// The PBK1 file-order Program bank index (ProgramInfo::bank) a Timbre's raw
// bank code (TimbreRef::rawBankCode) refers to, or -1 if that code has no
// confirmed index (unidentified, or indexless like GM). The ONE copy of this
// translation (kConfirmedTimbreBanks) -- the frontend reads the result per
// Timbre from EditorBridge::combiToValue()'s "programBank" instead of keeping
// its own table (it used to, and that copy drifted twice, see STATE.md).
int programBankForConfirmedTimbreCode(int rawBankCode);

// One KARMA module of a Combi (KarmaDecoder.h, format doc §6.4): its GE
// Number (-1 if unreadable) and "Run GE" (off = the module is muted).
struct KarmaModule {
    int ge = -1;
    bool run = false;
};

// One Combi, from CMB1's CBK1 banks (see docs/content/format/index.md §5.1). No
// contentHash -- duplicate detection was only requested for Programs.
struct CombiInfo {
    int bank = 0;
    int number = 0;
    std::string name;
    std::vector<TimbreRef> timbres;  // always 16 entries, Timbre 1..16 in order
    uint64_t contentHash = 0;        // see CombiDecoder.h's hashCombiRecord()
    std::vector<KarmaModule> karmaModules;  // always 4 entries, KARMA Module A..D
};

// One Set List slot that directly references a given Program (as opposed
// to referencing it indirectly through a Combi -- Combi-internal
// references aren't parsed yet, see docs/content/format/index.md's Phase 2 roadmap).
struct SetlistUsage {
    int setlistIndex = 0;
    std::string setlistName;
    int songIndex = 0;
};

// One Combi whose Timbres reference a given Program. `active` is true if
// *any* matching Timbre's status isn't Off -- a Combi can reference a
// Program only through an Off Timbre (e.g. a stale/disabled assignment),
// which still counts as a reference (see TimbreRef::isDefault's comment)
// but is worth distinguishing in the UI.
struct CombiUsage {
    int bank = 0;
    int number = 0;
    std::string name;
    bool active = false;
};

// Parses a Korg Kronos .PCG/.SNG backup file and extracts all 128 Set Lists
// from its SDB1 ("Set List database") chunk. Loads the whole file into
// memory -- fine for desktop use at the ~50-70MB sizes these files run.
//
// Chunk format and the SDB1 record layout are documented in README.md.
class PcgFile {
public:
    // Returns false and fills `error` on failure (bad magic, missing chunk,
    // truncated/malformed data). Does not throw.
    bool load(const std::string& path, std::string& error);

    // Same as load(), but from bytes already in memory (e.g. a file dropped
    // onto the UI and read via the browser's File API, which has no
    // filesystem path to give us -- see README.md's "Open File" section).
    bool loadFromMemory(std::vector<uint8_t> data, std::string& error);

    // Writes the retained raw bytes (data_) straight to `path`, verbatim --
    // no re-serialization, no re-deriving anything except the bank chunks'
    // checksums (format doc §1.3; refreshed in data_ first -- without them
    // the Kronos drops every edited bank). This is deliberately
    // simple: every edit this app makes (copyProgramFrom(), putSongRecordBytes())
    // already writes directly into data_ the moment it happens (see
    // STATE.md's "ARCHITECTURE" section), so by the time save() is called
    // data_ already IS the fully up-to-date file -- there is no separate
    // in-memory model to serialize. Returns false and fills `error` if the
    // path can't be opened for writing, or if no file is loaded (data_
    // empty). Does not throw. Not const: clears the dirty flag (see
    // isDirty()) on a successful write -- every real call site already only
    // ever calls this on a non-const PcgFile.
    bool save(const std::string& path, std::string& error);

    // True if any raw byte of data_ has been written since load (or since
    // the last successful save()) -- see writeIntoData()'s own doc comment
    // for exactly what does/doesn't count. Backs the app's "Unload a
    // dataset" confirmation (EditorBridge::listDatasets()) -- there is no
    // broader dirty-tracking/undo system yet, this is purpose-built for
    // that one question ("would Unload lose anything?").
    bool isDirty() const { return dirty_; }

    // A content version number -- bumped by every writeIntoData() call and
    // every (re)load, never reset (unlike isDirty(), a save() doesn't change
    // any content, so it doesn't change this either). Lets a caller
    // that cached something derived from this file's bytes (the Cross
    // Dataset results, frontend/cross-dataset-results.js) tell whether ANY
    // edit happened since -- isDirty() alone can't: it stays true across
    // every edit after the first one.
    uint64_t editCount() const { return editCount_; }

    const std::vector<Setlist>& setlists() const { return setlists_; }
    std::vector<Setlist>& setlists() { return setlists_; }

    const std::vector<ProgramInfo>& programs() const { return programs_; }
    const std::vector<CombiInfo>& combis() const { return combis_; }

    // One entry per Program bank actually present in this file, giving its
    // classified engine type without needing that bank's ~128 individual
    // Program records (programs(), which every ProgramInfo already carries
    // bankType on) -- for UI that wants to label a *bank*, not a specific
    // Program row (bank-filter buttons, a Set List slot's Bank-jump button,
    // neither of which has a specific Program row in hand). See
    // ProgramBankType's own doc comment: derived per-file, never a
    // hardcoded table.
    struct ProgramBankTypeEntry {
        int bank = 0;
        ProgramBankType bankType = ProgramBankType::Hd1;
    };
    std::vector<ProgramBankTypeEntry> programBankTypes() const;

    // Single-bank lookup version of programBankTypes(), for a caller that
    // already knows the one bank it cares about. nullopt if `bank` is out of
    // range for this file.
    std::optional<ProgramBankType> programBankTypeAt(int bank) const;

    // Every top-level chunk tag actually found directly under PCG1 (DIV1,
    // SLS1, PRG1, CMB1, DKT1, WSQ1, GLB1, DPI1 are the ones this format is
    // known to use -- see docs/content/format/index.md), in file order, duplicates
    // included if a tag genuinely appears more than once. For "Internals"-
    // style diagnostics: a real backup can apparently be saved with only a
    // subset of this data included (the project owner's own observation),
    // so this is how a caller can tell "was there ever a DKT1/WSQ1/GLB1
    // chunk in this file at all" -- something the rest of this class never
    // needed to ask before now, since it only ever looked for chunks it
    // already knew how to parse.
    std::vector<std::string> topLevelChunkTags() const;

    // One entry per Program/Combi bank actually present in this file --
    // richer than programBankTypes()/ProgramBankTypeEntry (adds record
    // count/stride), for an "Internals" view that wants to show what's
    // actually in a bank, not just its engine type.
    //
    // `index` is the bank's real number (§5.1/§5.2's index), read from
    // DIV1's bank masks -- see PcgFile.cpp's bankNumbersOf(). Until
    // 2026-11-15 it was the chunk's file-order position, which mislabelled
    // every bank after a gap: Narf's "Ultimate Covers" pack leaves out
    // USER-G, so its USER-AA..FF showed as USER-G..EE and its Combis'
    // USER-FF references found nothing. A bank the file leaves out isn't
    // listed (same for programBankTypes()/combiBankInfo()).
    struct ProgramBankInfo {
        int index = 0;
        ProgramBankType bankType = ProgramBankType::Hd1;
        int numRecords = 0;
        int bytesPerRecord = 0;
    };
    std::vector<ProgramBankInfo> programBankInfo() const;

    // Same `index` meaning as ProgramBankInfo -- see its own doc comment.
    struct CombiBankInfo {
        int index = 0;
        int numRecords = 0;
        int bytesPerRecord = 0;
    };
    std::vector<CombiBankInfo> combiBankInfo() const;

    // Why a copy can be rejected -- see copyProgramFrom()'s own doc comment.
    // Kept as a plain enum (not an exception) so EditorBridge can map each
    // reason to a specific user-facing message without a try/catch.
    //
    // Used to also have DuplicateExists (a byte-identical Program already
    // existing anywhere in the file) -- removed 2026-09-04, reported
    // directly as an unwanted, unexplained restriction: nothing in the file
    // format requires Program content to be unique (a real Kronos backup
    // routinely has many byte-identical "Init Program" slots straight from
    // the factory), this was purely an app-level opinion with no format
    // constraint behind it, and it made copying a Program onto another
    // already-identical one (the common "duplicate this Program a few
    // times" case) fail for a reason no one could explain. See
    // swapPrograms()'s own doc comment for why Shift+drag-swap still exists
    // even though this specific motivation for it is gone.
    enum class ProgramCopyError { BankTypeMismatch, RecordSizeMismatch, OutOfRange, TargetSlotOccupied };

    // Copies one Program record's raw bytes from `src` (pass *this for a
    // same-dataset copy -- src and dst never alias, since distinct
    // (bank, number) pairs always map to distinct byte ranges) at
    // (srcBank, srcNumber) into THIS file's (dstBank, dstNumber) slot, then
    // re-decodes this file's programs() entry for that slot from the
    // freshly-written bytes -- a cached field (name/contentHash/bankType)
    // must never go stale after a direct data_ write. This is this
    // project's first operation that writes directly into the retained raw
    // buffer rather than only mutating in-memory bookkeeping (setlists()'s
    // Songs) -- see STATE.md.
    //
    // Returns nullopt on success. Rejects (writes nothing) on:
    //  - OutOfRange: either bank/number pair doesn't exist in its file.
    //  - BankTypeMismatch: source and destination banks are different
    //    engine types (HD-1 vs EXi) -- see ProgramBankType's own doc
    //    comment for why a Program can only be loaded into a matching bank.
    //  - RecordSizeMismatch: defensive second check on top of the above --
    //    should already be implied by matching bank type. CORRECTED
    //    2026-08-13: this comment used to claim HD-1=4960 bytes, EXi=3706 --
    //    that EXi figure was never actually confirmed against real bytes.
    //    Checked directly against two independent real backup files
    //    (programBankInfo() over both): every one of the 20 PRG1 sub-banks,
    //    HD-1 or EXi alike, uses 4960-byte records (ProgramDecoder.cpp's
    //    kExiProgramRecordSize corrected to match 2026-08-16). Kept as a
    //    belt-and-suspenders check regardless, since a third file could yet
    //    show a real EXi/HD-1 stride difference this hasn't hit.
    //  - TargetSlotOccupied: the destination's *current* name doesn't look
    //    like an empty/untouched slot (looksLikeEmptyProgramName() in
    //    PcgFile.cpp -- CORRECTED 2026-08-15, see its own doc comment: a
    //    real untouched slot's name is Korg's own factory
    //    "Init Program"/"Init EXi Program", not a blank string) -- a
    //    different real Program already lives there. Re-dropping the exact
    //    same Program already at that slot is fine (a byte-for-byte no-op
    //    write) -- see this method's own doc comment on why a duplicate
    //    content match is no longer rejected at all, here or anywhere else.
    std::optional<ProgramCopyError> copyProgramFrom(const PcgFile& src, int srcBank, int srcNumber,
                                                      int dstBank, int dstNumber);

    // The write half of copyProgramFrom(), for a record that doesn't come
    // from an open file (e.g. an optional add-on's own store): `record` is
    // one whole Program record of engine `type`. Same rules and same errors
    // as copyProgramFrom() -- the destination must exist, be an empty slot
    // (looksLikeEmptyProgramName()) of the same engine type, and take records
    // of exactly record.size() bytes. Nothing is written on an error.
    std::optional<ProgramCopyError> placeProgramRecord(const std::vector<uint8_t>& record, ProgramBankType type,
                                                       int dstBank, int dstNumber);

    struct ProgramSwapResult {
        bool ok = false;
        std::string error;             // only set when !ok
        int setlistRefsRepointed = 0;  // Set List Program slots repointed to follow their content
        int combiRefsRepointed = 0;    // Combi Timbre references repointed
        int combiRefsSkipped = 0;      // Combi Timbre references left alone -- see own doc comment below
    };

    // Swaps two Programs' entire raw content (same dataset only -- see
    // swapCombis()'s own doc comment for why cross-dataset stays out of
    // scope for a swap specifically) and repoints every Set List slot AND
    // Combi Timbre reference pointing at EITHER one so it follows its
    // content to the new position. Originally built (2026-08-15) because
    // copyProgramFrom() used to reject any byte-identical match anywhere in
    // the file (DuplicateExists), which made a plain drag-and-drop copy
    // meaningless between two Init Program slots specifically -- that
    // restriction is gone now (2026-09-04, see copyProgramFrom()'s own doc
    // comment), so swapping is no longer the only way to handle THAT one
    // case. Still the only NON-destructive way to exchange two occupied
    // slots holding genuinely DIFFERENT content, though: copyProgramFrom()
    // still refuses to overwrite a slot that already holds a different real
    // Program (TargetSlotOccupied), and moveProgramToBank() below
    // overwrites its destination rather than exchanging with it -- a swap
    // is still the one operation where nothing at either position is ever
    // lost.
    //
    // Rejects (ok=false, nothing written) if either position doesn't
    // exist, or the two banks are different engine types (HD-1/EXi) or
    // record sizes -- same two guards copyProgramFrom() already has for
    // the same reason. A no-op (ok=true, nothing written) if both
    // positions are identical.
    //
    // combiRefsSkipped mirrors resolveDuplicates()'s own field: a Timbre
    // referencing one of the two positions is left alone (not repointed,
    // not silently guessed at) only if THAT position's own bank has no
    // confirmed raw Timbre code translation (confirmedTimbreCodeForProgramBank(),
    // PcgFile.cpp) -- structurally can't happen today (all 20 Program banks
    // are confirmed as of STATE.md's most recent Combi-Timbre entries), kept
    // for the same defensive reason resolveDuplicates() keeps it.
    ProgramSwapResult swapPrograms(int bankA, int numberA, int bankB, int numberB);

    // Moves a Program to a new position within its OWN bank, shifting the
    // intervening range by one to make room -- same mechanic as
    // moveCombiWithinBank(), extended to repoint BOTH reference kinds a
    // Program (unlike a Combi) can have: Set List slots via
    // repointSetlistReferences() AND Combi Timbres via
    // repointCombiTimbreReferences(). Every record that SHIFTS (not just
    // the one dragged) gets both kinds of its own referrers repointed to
    // follow it to its own new position. Returns ok=false with `error` set
    // if the bank or either index is out of range.
    ProgramSwapResult moveProgramWithinBank(int bank, int fromNumber, int toNumber);

    // "Compact bank" (Programs table row menu, 2026-10-11): moves every real
    // Program in `bank` up, in its current order, so all empty slots
    // (looksLikeEmptyProgramName() -- Korg's "Init Program" and this app's
    // own reset template) end up at the end of the bank, also in their
    // current order. The same outcome as a series of moveProgramWithinBank()
    // calls, done as ONE permutation: every record is read first, every Set
    // List slot and Combi Timbre referencing a slot that moves is snapshotted,
    // then the records are written to their new slots and each snapshotted
    // reference is repointed by identity -- a search-and-repoint per step
    // would chain (slot 5 -> 4, then the same reference 4 -> 3, ...).
    // Not repointed (same as moveProgramWithinBank()): a Program's own Drum
    // Track Program reference (format doc §5.7) and Timbres stored as Program
    // 0/0 (TimbreRef::isDefault). Whole records move, as in every other move. `moved` = how many real Programs
    // changed slot (0 = bank already compact, nothing written). Returns
    // ok=false with `error` set if the bank doesn't exist.
    struct CompactBankResult {
        bool ok = false;
        std::string error;
        int moved = 0;
        int setlistRefsRepointed = 0;
        int combiRefsRepointed = 0;
    };
    CompactBankResult compactProgramBank(int bank);

    // Moves a Program into a specific slot in a DIFFERENT bank, overwriting
    // whatever was there, and repoints every Set List slot and Combi Timbre
    // that referenced the source to follow it to its new position.
    //
    // Refuses (ok=false, nothing written) if the two banks are different
    // engine types (HD-1/EXi) or record sizes -- same guards swapPrograms()
    // already has, since a Program's own raw bytes are engine-specific. Also
    // refuses if the destination currently has ANY reference of either kind
    // -- same reasoning as moveCombiToBank()'s own destination-referenced
    // refusal, checked for both Set List slots and Combi Timbres here since
    // a Program (unlike a Combi) can be referenced by both.
    //
    // The vacated source slot is filled with the bank-matching Init Program
    // template (`hd1InitBytes`/`exiInitBytes`, the same two files
    // resetProgram()/resolveDuplicates() already read) -- unlike Combi
    // (moveCombiToBank()'s own doc comment explains why), a real shipped
    // factory template exists for Programs, so this needs no live-donor
    // search at all.
    ProgramSwapResult moveProgramToBank(int srcBank, int srcNumber, int dstBank, int dstNumber,
                                         const std::vector<uint8_t>& hd1InitBytes,
                                         const std::vector<uint8_t>& exiInitBytes);

    // Every Program-type Set List slot that directly references this
    // bank/number. Does NOT include usage from inside a Combi's Timbres --
    // that part of the format isn't parsed yet (see docs/content/format/index.md).
    //
    // Caveat: bank 0 / number 0 is also the all-zero byte value, so it
    // over-counts -- a slot that was never actually assigned a Program
    // still reads as "bank 0, number 0" (confirmed: this returns 16000+
    // "usages" for 0/0 on a real backup, vs. a handful for any other
    // bank/number). There's no known flag distinguishing "really assigned
    // to bank 0/number 0" from "never touched" -- treat 0/0 usage counts
    // with that in mind; every other bank/number has been spot-checked as
    // accurate.
    std::vector<SetlistUsage> programSetlistUsages(int bank, int number) const;

    // Every Combi-type Set List slot that directly references this
    // bank/number. Same bank-0/number-0 caveat as programSetlistUsages()
    // applies here too.
    std::vector<SetlistUsage> combiSetlistUsages(int bank, int number) const;

    // Set-List-slot reference counts for every (bank, number) at once,
    // indexed `[bank][number]` -- built in one pass over all Set Lists
    // rather than calling programSetlistUsages()/combiSetlistUsages() once
    // per Program/Combi (which would be O(programs x songs) instead of
    // O(songs)). Used to attach a reference count to every row of a
    // Programs/Combis listing without it being slow at ~2500/~1800 rows.
    std::vector<std::vector<int>> setlistUsageCounts(bool isProgram) const;

    // Every Combi whose Timbres reference this bank/number, regardless of
    // on/off status (see CombiUsage::active). Only meaningful when
    // isConfirmedTimbreProgramBank(bank) is true -- returns an empty list
    // otherwise, same as if there were genuinely no usages, since this
    // project can't yet tell the difference for unconfirmed banks.
    std::vector<CombiUsage> combiUsagesForProgram(int bank, int number) const;

    // Combi-usage counts for every (bank, number) at once, indexed
    // `[bank][number]` -- same one-pass-instead-of-per-row idea as
    // setlistUsageCounts(). A count is the number of COMBIS using that
    // Program (a Combi playing it in several Timbres counts once), i.e.
    // always combiUsagesForProgram(bank, number).size(). Only populated for banks where
    // isConfirmedTimbreProgramBank() is true; every other bank has no
    // entry at all (callers must check isConfirmedTimbreProgramBank()
    // themselves to tell "zero real usages" apart from "not computed").
    std::vector<std::vector<int>> combiUsageCounts() const;

    // Groups of 2+ Programs sharing an identical contentHash (byte-exact
    // duplicates). Programs with a unique hash are omitted entirely.
    std::vector<std::vector<ProgramInfo>> findDuplicatePrograms() const;

    // The inverse question from findDuplicatePrograms()/findDuplicateCombis()
    // above: entries that share the same NAME but are NOT byte-identical --
    // e.g. two Programs both called "Bass 1" that are actually two different
    // sounds someone lost track of, not real duplicates. One `variant` per
    // distinct contentHash found under that name; a name with only one
    // variant (every entry sharing that name is ALSO byte-identical) is a
    // plain duplicate already covered by findDuplicatePrograms(), not a
    // collision, so it's omitted here -- only names with 2+ variants (real
    // content disagreement under one name) are returned. Entries whose name
    // looks like an empty/placeholder slot (looksLikeEmptyProgramName()/
    // looksLikeEmptyCombiName(), internal to PcgFile.cpp) are excluded
    // entirely first -- every untouched slot shares the same generic
    // "Init Program"/"Init Combi" name by construction, which would
    // otherwise drown out every genuine collision in one giant, useless
    // group.
    //
    // For Programs, a name match ACROSS bank types (HD-1 vs EXi) is never
    // grouped together (2026-08-25, per direct request): two entirely
    // different synth engines sharing a name is coincidence, not "these are
    // probably the same sound gone astray" -- the whole point of this
    // check. `bankType` (a raw kronos::ProgramBankType value) is part of
    // the grouping key itself for Programs, so an HD-1 "Bass 1" and an EXi
    // "Bass 1" become two independent groups (each still needs its OWN 2+
    // distinct hashes to be reported at all). Always -1 for a Combi group --
    // Combis have no bank-type distinction, so they keep grouping by name
    // alone, unchanged.
    struct NameCollisionVariant {
        uint64_t contentHash = 0;
        std::vector<std::pair<int, int>> members;  // (bank, number), sorted
    };
    struct NameCollisionGroup {
        std::string name;
        int bankType = -1;  // kronos::ProgramBankType, or -1 for a Combi group (no such distinction)
        std::vector<NameCollisionVariant> variants;  // always 2+
    };
    std::vector<NameCollisionGroup> findProgramNameCollisions() const;
    std::vector<NameCollisionGroup> findCombiNameCollisions() const;

    // Same idea as findDuplicatePrograms() above, for Combis -- groups of
    // 2+ Combis sharing an identical contentHash. Added later than the
    // Program version (per direct request, for symmetry with the Combi
    // sub-tab's own "same name, different content" check above), so it
    // exists now even though CombiInfo::contentHash itself was originally
    // added only for that name-collision check. resolveDuplicateCombis()
    // (the write side) is declared further down, alongside
    // CombiRearrangeResult and the other Combi-rearrange methods it shares
    // that result shape with.
    std::vector<std::vector<CombiInfo>> findDuplicateCombis() const;

    // One Program match within a cross-file duplicate group -- see
    // findDuplicateProgramsAcrossFiles() below. `fileIndex` is simply the
    // position of the owning file within the `files` vector that call was
    // given; it carries no meaning of its own outside that one call (the
    // caller -- EditorBridge, which owns the real per-dataset ids -- maps it
    // back to a real datasetId/filename).
    struct CrossFileProgramMatch {
        int fileIndex = 0;
        int bank = 0;
        int number = 0;
        std::string name;
        ProgramBankType bankType = ProgramBankType::Hd1;
    };
    struct CrossFileDuplicateGroup {
        uint64_t contentHash = 0;
        std::vector<CrossFileProgramMatch> members;  // 2+ files represented, sorted by (fileIndex, bank, number)
    };

    // The cross-FILE sibling of findDuplicatePrograms() above -- a STATIC
    // method (not an instance method) because it inherently looks across
    // several already-loaded files at once, none of which "owns" the
    // operation the way a single PcgFile owns its own findDuplicatePrograms().
    // `files` may contain null entries (skipped); `bankFilter` restricts
    // which Program banks participate (an empty vector means no restriction
    // at all -- every bank matches), matching the caller's own selected-bank
    // checkboxes rather than this function guessing a default. Empty/unused
    // slots are dropped via the same looksLikeEmptyProgramName() check
    // findDuplicatePrograms()'s name-collision sibling already uses --
    // without it, every "Init Program" slot across every open file would
    // collapse into one useless giant group. A group is only returned if its
    // members span 2+ DISTINCT files -- a match confined to one file alone
    // is already covered by that file's OWN findDuplicatePrograms(), so it's
    // filtered out here to keep this specifically to genuinely cross-file
    // matches. See STATE.md entry 89 for the feature this was built for.
    static std::vector<CrossFileDuplicateGroup> findDuplicateProgramsAcrossFiles(
        const std::vector<const PcgFile*>& files, const std::vector<int>& bankFilter);

    // One Program slot that BOTH files actually have at the exact same
    // (bank, number) position, but whose content has DIFFERENT contentHash
    // -- the inverse question from findDuplicateProgramsAcrossFiles() above,
    // which finds the SAME content in different places; this finds the
    // SAME place holding different content, i.e. two backups of what's
    // presumably the same rig that have since drifted apart. `nameA`/
    // `nameB` are that slot's own name in each file, for a two-column
    // display -- no other fields, since resolving/reconciling a divergence
    // isn't in scope (see findDivergentProgramsAcrossFiles()'s own doc
    // comment for why).
    struct ProgramDivergence {
        int bank = 0;
        int number = 0;
        std::string nameA;
        std::string nameB;
        ProgramBankType bankType = ProgramBankType::Hd1;
    };
    // `changes` -- human-readable descriptions of WHAT diverged, e.g.
    // "Master Volume 127 -> 124", "Timbre 3: U-A 042 -> U-A 108", "IFX2
    // differs" -- see CombiDecoder.h's describeCombiDivergence() for
    // exactly what's decoded with values vs. named-only vs. the catch-all
    // "Other section differs". Built directly (STATE.md entry 92, per
    // direct RFC): before this, a Combi divergence only said THAT two
    // slots differ, never WHY, making it "impossible to resolve conflicts"
    // (the reported problem this was built to fix). No equivalent exists
    // for ProgramDivergence above -- Programs have no confirmed internal
    // field layout in this repo at all yet (only name + EXi Algorithm
    // Type), unlike Combis, which have a full offset reference
    // (docs/external/KORG/CombiAndSongTimbreSet.txt) already sitting
    // unused before this entry.
    struct CombiDivergence {
        int bank = 0;
        int number = 0;
        std::string nameA;
        std::string nameB;
        std::vector<std::string> changes;
    };

    // Compares exactly two files (not N, unlike findDuplicateProgramsAcrossFiles()
    // above -- "diverged from EACH OTHER" only means something for a pair,
    // there's no N-way generalization the way "duplicate somewhere" has).
    // A slot only appears in the result if BOTH files have a Program at
    // that exact (bank, number) -- a slot only one file has isn't a
    // "divergence" in the sense this is built for (comparing two snapshots
    // of what's meant to be the same setup), it's just "one file doesn't
    // have this slot at all," which findDuplicateProgramsAcrossFiles()'s
    // own dataset-level bank differences already cover conceptually.
    // Deliberately NOT filtered by looksLikeEmptyProgramName() the way
    // findDuplicateProgramsAcrossFiles() is -- an Init-Program slot in one
    // file that's been filled with a real sound in the other IS a genuine,
    // useful divergence signal here, not noise to hide (unlike the
    // duplicate finder, where every untouched slot sharing the same
    // template content would otherwise collapse into one useless group --
    // that failure mode doesn't apply to a position-matched, pairwise
    // comparison). `bankFilter` (empty = no restriction) matches the same
    // meaning as findDuplicateProgramsAcrossFiles()'s own parameter.
    // Read-only: no resolution/write action, matching STATE.md's own
    // "cross-file Program identity has no well-defined write target" note
    // for the duplicate finder above -- reconciling a divergence would mean
    // picking a "winning" side and copying bytes across files, a real
    // decision this doesn't make for the user.
    static std::vector<ProgramDivergence> findDivergentProgramsAcrossFiles(const PcgFile& fileA, const PcgFile& fileB,
                                                                             const std::vector<int>& bankFilter);

    // Same idea as findDivergentProgramsAcrossFiles() above, for Combis --
    // no bankFilter (Combis have no bank-type distinction to filter by, see
    // ProgramBankType's own doc comment), otherwise identical reasoning.
    static std::vector<CombiDivergence> findDivergentCombisAcrossFiles(const PcgFile& fileA, const PcgFile& fileB);

    // The third cross-file Program comparison (STATE.md, 2026-09-25 RFC): a
    // content-keyed SET DIFFERENCE regardless of slot, for two backups of
    // "mostly the same rig" whose Programs have moved around and drifted.
    // Complements findDuplicateProgramsAcrossFiles() (only what matches) and
    // findDivergentProgramsAcrossFiles() (strictly same-slot). Each non-empty
    // Program is classified against the OTHER file, strongest match first:
    //   same content at the same (bank, number)          -> identical, NOT listed
    //   same content, different slot only               -> Moved
    //   same content ignoring the name field            -> Renamed
    //   same name, different content                    -> ModifiedTwin
    //   nothing                                          -> OnlyInA / OnlyInB
    // Presence-based (set semantics): duplicate copies within one file do not
    // count as differences. When several partners match, the same slot wins,
    // else the lowest (bank, number). A pair is reported once (from A's
    // side); B's side only adds pairs A's side didn't already cover, plus
    // OnlyInB. Empty/Init slots are skipped (looksLikeEmptyProgramName).
    // "Same content" means hashProgramRecordForComparison() (ProgramDecoder.h):
    // location-independent -- the Drum Track Program reference is ignored, so the same sound in another instrument's backup
    // or slot layout matches. findDuplicateProgramsAcrossFiles() uses the same
    // hash (name included).
    // `bankFilter` (empty = none) restricts which banks are LISTED, on
    // whichever side is being iterated; partners are searched in the whole
    // other file. Read-only.
    struct ProgramDifference {
        enum class Kind { OnlyInA, OnlyInB, Renamed, ModifiedTwin, Moved };
        Kind kind = Kind::OnlyInA;
        // -1 on the side that has no partner (Only* rows).
        int aBank = -1, aNumber = -1;
        int bBank = -1, bNumber = -1;
        std::string aName, bName;
        ProgramBankType bankType = ProgramBankType::Hd1;
    };
    static std::vector<ProgramDifference> findProgramDifferencesAcrossFiles(const PcgFile& fileA, const PcgFile& fileB,
                                                                            const std::vector<int>& bankFilter);

    // Re-decodes one Program directly from the retained raw file bytes,
    // independently of programs() (which was built once during load) --
    // proof that the decoder is a real, reusable, on-demand operation
    // rather than something only ever run once. Returns nullopt if
    // bank/number is out of range, or no file is loaded.
    //
    // This is the first piece of the architecture direction described in
    // docs/content/components/index.md and STATE.md's "ARCHITECTURE:
    // DECODER/ENCODER REFACTOR" section: raw bytes are retained as the
    // one canonical copy (see data_ below) instead of being discarded
    // after an eager parse, and small per-record decoders
    // (src/kronos/ProgramDecoder.h so far) compute structure from them on
    // demand. Combi and Set List slot decoders are the planned next steps
    // once this is proven out -- programs_/combis_/setlists_ below still
    // reflect the older eager-parse shape for everything else.
    std::optional<ProgramInfo> decodeProgram(int bank, int number) const;

    // The Program at (bank, number) -- PBK1/MBK1 file-order bank index, see
    // ProgramInfo::bank -- or nullptr if there is none. The one lookup every
    // Program REFERENCE goes through (a Set List slot's instrument, a Combi
    // Timbre, a copy's source/target), so per-Program facts like
    // ProgramInfo::usesUserSamples are read off the referenced
    // Program itself rather than re-derived per referrer. Linear scan over
    // ~2,560 Programs -- cheap even for a whole Set List's 128 slots.
    const ProgramInfo* findProgram(int bank, int number) const;


    // Same as decodeProgram(), for Combis -- see src/kronos/CombiDecoder.h,
    // the second per-record decoder built this way.
    std::optional<CombiInfo> decodeCombi(int bank, int number) const;

    // One Program's raw PBK1/MBK1 record, straight from the retained file
    // bytes -- same offset math as copyProgramFrom()'s source-side lookup,
    // exposed as its own read so a caller doesn't need a whole second
    // PcgFile just to pull one record's bytes out. First use: extracting a
    // real "Init Program"/"Init EXi Program" slot's bytes as this app's own
    // known-good template for clearing a Program slot, rather than
    // guessing what an empty/init record's bytes should be (see
    // resources/Init-Program-HD1.raw / Init-Program-EXi.raw, and STATE.md).
    //
    // RESOLVED 2026-08-13: while extracting those two templates, bytes
    // 2632-2633 turned out to differ consistently across banks between
    // "Init Program" copies (e.g. bank 12 vs bank 17, both HD-1) --
    // suspected at first as a per-bank identity tag baked into the record.
    // Checked against Korg's own official parameter reference
    // (docs/external/KORG/Prog_HD-1.txt and Prog_EXi_Common.txt, identical
    // entry in both): it's "Tone Adjust" / "Switch8 On Value", a real
    // Program parameter, not anything bank- or identity-related. Still an
    // open practical question for a future cross-bank template write (the
    // Duplicates-resolution feature this was built for -- see STATE.md): a
    // factory Init Program's Tone Adjust value isn't identical across
    // every bank, so writing one bank's template into a different bank
    // would carry over whichever value that SOURCE bank's Init Program
    // happened to have -- not yet checked whether that reads as harmless
    // (an inactive/default switch state regardless of its exact bits) on
    // real hardware.
    // Returns nullopt if the (bank, number) pair is out of range.
    std::optional<std::vector<uint8_t>> programRecordBytes(int bank, int number) const;

    // Writes `bytes` straight into this file's retained data_ for one
    // Program slot, then re-decodes programs()'s entry for that slot from
    // the freshly-written bytes (refreshProgramInfo(), shared with
    // copyProgramFrom()) -- same discipline as putSongRecordBytes(): a
    // cached decoded field must never go stale after a direct data_ write.
    // Returns false (writes nothing) if the (bank, number) pair is out of
    // range, or `bytes.size()` doesn't match that bank's own record size.
    bool putProgramRecordBytes(int bank, int number, const std::vector<uint8_t>& bytes);

    // Same idea as programRecordBytes()/putProgramRecordBytes(), for one
    // Combi's raw CBK1 record -- CombiDecoder.h's own doc comment used to
    // note "no encoder yet, every current use of Combi data is read-only";
    // this is the first one, needed to repoint a Combi Timbre's Program
    // reference (see resolveDuplicates() below) without guessing at the
    // Timbre byte layout a second time -- see CombiDecoder.h's
    // writeTimbreProgramRef(), the actual byte-level writer these two
    // read/write raw bytes for. Returns nullopt/false (write) if the
    // (bank, number) pair is out of range, or (write only) `bytes.size()`
    // doesn't match that bank's own record size.
    std::optional<std::vector<uint8_t>> combiRecordBytes(int bank, int number) const;
    bool putCombiRecordBytes(int bank, int number, const std::vector<uint8_t>& bytes);

    // Why a duplicate-resolution attempt can be rejected -- see
    // resolveDuplicates()'s own doc comment. Kept as a plain result struct
    // (not an exception/optional-with-outparam) so EditorBridge can surface
    // both the error and, on success, the three counts in one return.
    struct ResolveDuplicatesResult {
        bool ok = false;
        std::string error;               // only set when !ok
        int clearedPrograms = 0;         // OTHER duplicate slots overwritten with an Init Program template
        int setlistRefsRepointed = 0;    // Set List Program slots repointed to (keepBank, keepNumber)
        int combiRefsRepointed = 0;      // Combi Timbre references repointed
        int combiRefsSkipped = 0;        // Combi Timbre references left alone -- see own doc comment below
    };

    // Makes (keepBank, keepNumber) "the" copy for exactly the duplicates
    // named in `targets` (each a {bank, number} pair -- 2026-08-25, replaces
    // an earlier all-or-nothing-across-the-WHOLE-group version per direct
    // request: the Duplicates panel's resolve picker lets the user choose
    // which specific copies to fold in, leaving any others in the same
    // group untouched on purpose). Every Set List slot / Combi Timbre that
    // referenced any target gets repointed to (keepBank, keepNumber).
    //
    // `requireByteExactMatch` picks which of the Duplicates panel's two
    // checks this call is servicing, and controls TWO behaviors together
    // (2026-08-25, per direct request/decision -- these two are meant to
    // travel together, not independently toggleable):
    //   - true ("Same content, different location"): every target's
    //     contentHash must actually match (keepBank, keepNumber)'s own --
    //     the caller is expected to only ever offer targets drawn from
    //     findDuplicatePrograms()'s own grouping, but this is the real
    //     trust boundary between the JS frontend and this backend, so it's
    //     verified here independently rather than trusted blindly
    //     (CLAUDE.md's own "validate at system boundaries" rule). Each
    //     target's raw record is THEN overwritten with `hd1InitBytes`/
    //     `exiInitBytes` (whichever matches THAT target's own bank type,
    //     not the kept slot's -- see resources/Init-Program-HD1.raw/
    //     Init-Program-EXi.raw and programRecordBytes()'s own doc comment
    //     for where these come from and the still-open Tone Adjust
    //     caveat) -- safe because the content is PROVEN identical first.
    //   - false ("Same name, different content"): no contentHash check at
    //     all -- these targets are expected to genuinely differ, that's
    //     the whole point of this check. Nothing is cleared either --
    //     `hd1InitBytes`/`exiInitBytes` are ignored, `clearedPrograms`
    //     stays 0 -- a target's real, differing content stays exactly
    //     where it is, just no longer referenced by anything. Only ever
    //     discards data when `requireByteExactMatch` is true, where
    //     "discarded" data is provably a byte-for-byte copy of what's kept.
    //
    // All-or-nothing regardless of mode: EVERY target is validated to
    // actually exist (and, in byte-exact mode, every target's own bank's
    // record size is checked against the matching template) BEFORE any
    // write happens. A single bad target fails the WHOLE call (ok=false,
    // nothing written), never a partial clear. This app has no undo/
    // rollback machinery anywhere else either, so "don't start a write
    // that might not finish" is the only safety available.
    //
    // Combi Timbre repointing needs to translate a PBK1 file-order bank
    // index to its raw Timbre bank code (see kConfirmedTimbreBanks in
    // PcgFile.cpp) -- if a target's own bank, or keepBank itself, has no
    // confirmed code, those specific Combi Timbre references are left
    // untouched (counted in combiRefsSkipped) rather than writing a
    // guessed code. The Set List repointing for that same target still
    // happens regardless -- only the Combi side depends on the translation
    // being confirmed.
    //
    // Returns ok=false with `error` set if (keepBank, keepNumber) doesn't
    // exist in this file, or on any of the target validation above.
    ResolveDuplicatesResult resolveDuplicates(int keepBank, int keepNumber,
                                               const std::vector<std::pair<int, int>>& targets,
                                               bool requireByteExactMatch,
                                               const std::vector<uint8_t>& hd1InitBytes,
                                               const std::vector<uint8_t>& exiInitBytes);

    // Single-slot version of the "clear to Init Program" half of
    // resolveDuplicates() above, with none of its multi-duplicate/repointing
    // machinery -- a plain "put this one slot back to its bank's factory
    // Init Program", nothing else in the file is touched. Anything that
    // already referenced (bank, number) (a Set List slot, a Combi Timbre)
    // keeps pointing at it -- it'll just show/use the Init Program content
    // now, which is the point (this is "reset this slot", not "delete this
    // Program and preserve its references elsewhere" the way
    // resolveDuplicates() is). Still re-derives any Set List slot's own
    // cached `instrumentName` for this (bank, number) -- that field only
    // updates when the SLOT's own record is rewritten, not when the
    // Program it points to changes elsewhere, so it would otherwise go
    // stale (found by this method's own test actually running).
    struct ResetProgramResult {
        bool ok = false;
        std::string error;  // only set when !ok
    };

    // Picks `hd1InitBytes`/`exiInitBytes` by (bank, number)'s own bank type
    // (see ProgramBankType) and writes it via putProgramRecordBytes().
    // Returns ok=false with `error` set if (bank, number) doesn't exist in
    // this file, or the matching template's size doesn't equal that bank's
    // own record size (see resources/Init-Program-HD1.raw/
    // Init-Program-EXi.raw and resolveDuplicates()'s own doc comment for
    // where these come from and the still-open Tone Adjust caveat).
    ResetProgramResult resetProgram(int bank, int number,
                                     const std::vector<uint8_t>& hd1InitBytes,
                                     const std::vector<uint8_t>& exiInitBytes);

    // Adds Program bank `bank` (0-19), which this file leaves out, as a bank
    // of `type` holding 128 copies of `initRecord` (the Programs table's
    // "Init bank as HD-1/EXi" on a greyed-out bank button). Builds what a
    // full backup has for that bank (format doc §2.1-2.2, §1.3): a PBK1
    // (HD-1) or MBK1 (EXi) chunk -- count 128, record size, bank ID, the
    // records; dwX 0x0005 + checksum -- inserted into PRG1 in bank order,
    // the bank's bit set in DIV1, and PRG1's and PCG1's sizes grown to match.
    // Then re-reads the whole file (every chunk after the new one moved);
    // the file counts as edited (isDirty()). Refused (nothing changed) if
    // the bank is already there, `initRecord` isn't the type's record size,
    // or the file has no PRG1, no DIV1, or a DIV1 mask that doesn't count
    // its Program banks (bank numbers then come from file order, and a new
    // bit would mislabel them).
    ResetProgramResult addProgramBank(int bank, ProgramBankType type, const std::vector<uint8_t>& initRecord);

    // Same shape as ResolveDuplicatesResult, for the three Combi rearrange
    // methods below -- a Combi is only ever referenced by Set List slots
    // (never by anything else -- Combi Timbres reference Programs, never
    // other Combis), so there's no Combi-Timbre-repointing dimension here
    // the way resolveDuplicates() has.
    struct CombiRearrangeResult {
        bool ok = false;
        std::string error;
        int setlistRefsRepointed = 0;
        // resolveDuplicateCombis() with requireByteExactMatch only: folded-in
        // copies reset to a blank Init Combi, and those that couldn't be
        // (their bank has no "Init Combi" donor, see resetCombi()).
        int clearedCombis = 0;
        int clearSkipped = 0;
    };

    // Swaps two Combis' entire raw content (same or different bank) and
    // repoints every Set List slot referencing EITHER one so it follows its
    // content to the new position. Never destroys anything -- both slots'
    // old content survives, just at each other's position, so there's no
    // destination-occupied restriction. A no-op (ok=true, nothing written)
    // if both refer to the same slot. Returns ok=false with `error` set if
    // either (bank, number) doesn't exist in this file.
    CombiRearrangeResult swapCombis(int bankA, int numberA, int bankB, int numberB);

    // Combi equivalent of resolveDuplicates() above: repoints exactly the
    // targets' (each a {bank, number} pair, same "explicit subset, not the
    // whole group" model as resolveDuplicates() -- see its own doc comment)
    // Set List references to (keepBank, keepNumber). Combis are only ever
    // referenced by Set List slots (Combi Timbres reference Programs, never
    // other Combis), so there's no Timbre-repointing dimension here.
    //
    // `requireByteExactMatch` picks which of the Duplicates panel's two
    // checks this call is servicing, same meaning as resolveDuplicates()'s
    // own parameter:
    //  - true ("Same content, different location"): validates every
    //    target's contentHash matches (keepBank, keepNumber)'s own before
    //    repointing (the real trust boundary against the JS frontend), then
    //    resets each target to a blank Init Combi via resetCombi()
    //    (2026-10-11, per direct request -- before that the copies were left
    //    in place, so a resolved group never left the Duplicates list).
    //    There's still no shipped Init Combi template; resetCombi() copies a
    //    real "Init Combi" from the target's own bank. A target whose bank
    //    has none keeps its content and is counted in `clearSkipped` (the
    //    repoint still counts as done), the rest in `clearedCombis`. A target
    //    that's already empty (name contains "init combi") isn't reset or
    //    counted at all -- resetting empty slots only made new duplicate
    //    groups out of them.
    //  - false ("Same name, different content"): no hash check and never
    //    clears anything -- these targets genuinely differ, and their content
    //    isn't recoverable.
    //
    // Returns ok=false with `error` set if (keepBank, keepNumber) doesn't
    // exist in this file, or on any target validation failure.
    CombiRearrangeResult resolveDuplicateCombis(int keepBank, int keepNumber,
                                                 const std::vector<std::pair<int, int>>& targets,
                                                 bool requireByteExactMatch);

    // Moves a Combi to a new position within its OWN bank, shifting the
    // intervening range by one to make room -- same mechanic as
    // reorderSong() (Set List slots), ported to Combis. Every record that
    // SHIFTS (not just the one that was dragged) gets its own Set List
    // referrers repointed to follow it to its own new position. Returns
    // ok=false with `error` set if the bank or either index is out of
    // range.
    CombiRearrangeResult moveCombiWithinBank(int bank, int fromNumber, int toNumber);

    // Moves a Combi into a specific slot in a DIFFERENT bank, overwriting
    // whatever was there, and repoints every Set List slot that referenced
    // the source to follow it to its new position.
    //
    // Refuses (ok=false, nothing written) if the destination currently has
    // ANY Set List reference -- rather than silently leaving those slots
    // pointing at the source's unrelated new content, or silently blanking
    // them, both considered and rejected in favor of just not allowing the
    // move (confirmed directly, not assumed).
    //
    // The vacated source slot is filled with a real "Init Combi" record
    // found elsewhere in the SOURCE's own bank (name field patched to
    // "- Init Combi -" for visibility, same convention as the Duplicates
    // panel's Init Program templates), sourced live rather than from a
    // shipped resource file -- real "Init Combi" bytes differ across banks
    // in ways not understood yet (unlike Program's Init Program/Init EXi
    // Program split, this isn't just a 2-way HD-1/EXi difference), so using
    // the target bank's OWN copy sidesteps needing to solve that. Refuses
    // (ok=false, nothing written) if the source bank has no OTHER Combi
    // currently named "Init Combi" to copy from, rather than fabricating
    // blank bytes with no ground truth.
    CombiRearrangeResult moveCombiToBank(int srcBank, int srcNumber, int dstBank, int dstNumber);

    // Copies a Combi's entire raw content into a DIFFERENT slot, leaving
    // the source completely untouched -- unlike the three methods above,
    // this never moves or repoints anything at the source (its own Set
    // List references keep pointing at it, unchanged); `setlistRefsRepointed`
    // is always 0 in the result. The real motivating case: two independent
    // physical setups (e.g. two different bands) sharing most of a Combi's
    // patch but needing a few Timbre levels adjusted differently -- keeping
    // both means never editing the original in place.
    //
    // Refuses (ok=false, nothing written) unless the DESTINATION is
    // currently an empty slot -- its name case-insensitively contains
    // "init combi" (matches Korg's own literal "Init Combi" AND this app's
    // own vacated-slot rename from moveCombiToBank(), "- Init Combi -" --
    // see that method's own doc comment for why the exact bytes differ per
    // bank and can't be identified any more precisely than by name). This
    // mirrors copyProgramFrom()'s own TargetSlotOccupied guard (Programs
    // also only ever copy into an empty slot, never overwrite a real one)
    // -- a swap (swapCombis() above) is the deliberate way to land on an
    // OCCUPIED Combi instead. Also refuses if the destination currently has
    // ANY Set List reference, same defensive reasoning as
    // moveCombiToBank() even though a genuinely empty "Init Combi" slot
    // being referenced by a real Set List slot is not expected in practice.
    CombiRearrangeResult copyCombi(int srcBank, int srcNumber, int dstBank, int dstNumber);

    // Clears one Combi slot back to a blank "Init Combi" record -- the
    // Combi equivalent of resetProgram(), reached from the Combi table's
    // own right-click "Reset entry" menu. Like resetProgram() it does NOT
    // repoint anything: a Set List slot referencing this (bank, number)
    // keeps pointing at it and simply shows the reset content afterwards
    // (an internal cache refresh only -- `setlistRefsRepointed` in the
    // result stays 0, same as resetProgram() discards its own). The blank
    // record's bytes are sourced live from
    // another slot in the SAME bank currently named exactly "Init Combi"
    // (same donor search as moveCombiToBank()'s vacate step -- there is no
    // shipped Init Combi template, real bytes differ per bank; see that
    // method's doc comment), with the name field patched to "- Init Combi -"
    // so a deliberately-cleared slot is visually distinct. Refuses
    // (ok=false, nothing written) if (bank, number) doesn't exist or that
    // bank has no OTHER "Init Combi" slot to copy from.
    CombiRearrangeResult resetCombi(int bank, int number);

    // One active (non-default), resolvable Timbre of a Combi being analyzed for a
    // cross-dataset copy -- "resolvable" means its rawBankCode translates to a
    // confirmed PBK1 file-order bank index (see programBankForConfirmedTimbreCode()
    // in PcgFile.cpp); a GM/G(n)/g(n) reference or a genuinely unidentified raw
    // code isn't file-specific data to resolve at all, so neither produces an
    // entry here (the apply step below copies those Timbres' raw bytes through
    // unchanged instead) -- a genuinely unidentified one lands in
    // `unmappableTimbres` below instead, so the caller can at least warn about it.
    struct TimbreProgramDependency {
        int timbreIndex = 0;  // 0-15
        int srcBank = 0;
        int srcNumber = 0;
        std::string name;
        ProgramBankType bankType = ProgramBankType::Hd1;
        bool found = false;   // true if a byte-identical (contentHash) Program already exists in the destination
        int foundBank = 0;    // valid only if found
        int foundNumber = 0;  // valid only if found
    };

    // One UNIQUE source Program (several Timbres can share one) that has no
    // byte-identical match in the destination yet, and needs a destination bank
    // chosen for it before a cross-dataset copy can proceed.
    struct UnresolvedProgram {
        int srcBank = 0;
        int srcNumber = 0;
        std::string name;
        ProgramBankType bankType = ProgramBankType::Hd1;
        // Destination bank indices of the matching engine type with at least one
        // empty Program slot (looksLikeEmptyProgramName() in PcgFile.cpp) -- may
        // be empty, meaning nowhere in the destination currently has room for
        // this Program.
        std::vector<int> candidateBanks;
    };

    // One active (non-default) Timbre whose raw bank code is neither a
    // confirmed PBK1 Program bank (programBankForConfirmedTimbreCode()) NOR
    // one of the confirmed permanently-indexless hardware codes (GM/G(1..4)/
    // g(5..7)/g(9) -- kronos::timbreBankName() has a name for those, and
    // they're universal/hardware-builtin so copying them through unchanged
    // is always correct, no warning needed). Everything landing here is a
    // raw code this project hasn't identified at all yet -- apply() still
    // copies its raw bytes through unchanged (same as GM), but the caller
    // should tell the user this Timbre's reference couldn't be verified
    // rather than silently saying nothing about it at all. Reported
    // directly, 2026-08-15: a cross-dataset Combi copy involving one of
    // these just silently carried the reference over with no indication
    // anything was uncertain.
    struct UnmappableTimbre {
        int timbreIndex = 0;  // 0-15
        int rawBankCode = 0;
        int rawNumber = 0;
    };

    struct CombiCrossDatasetAnalysis {
        bool ok = false;
        std::string error;  // set only when !ok, e.g. the destination Combi slot isn't empty
        std::vector<TimbreProgramDependency> dependencies;
        std::vector<UnresolvedProgram> unresolved;
        std::vector<UnmappableTimbre> unmappableTimbres;
    };

    // Read-only first step of a cross-dataset Combi copy: given `src`'s Combi at
    // (srcBank, srcNumber), determines for each of its real Program-referencing
    // Timbres whether an identical copy already exists in THIS (destination) file,
    // and if not, which of this file's banks (matching engine type, at least one
    // empty slot) could receive it. Validates THIS file's (dstBank, dstNumber) slot
    // up front (same empty-slot check copyCombi() uses) so a caller never builds a
    // placement UI only to have it rejected at apply time. Called on the
    // DESTINATION file: `dest.analyzeCombiCrossDatasetCopy(srcFile, ...)`.
    CombiCrossDatasetAnalysis analyzeCombiCrossDatasetCopy(const PcgFile& src, int srcBank, int srcNumber,
                                                            int dstBank, int dstNumber) const;

    // Everything a cross-dataset Combi copy needs from its source, whatever
    // the source is: the Combi's record, and for every Timbre that references
    // a real Program, that Program's record. combiCopySource() builds one from
    // an open file; an optional add-on (a Program store) builds its own. Each
    // source Program is identified by (srcBank, srcNumber) -- the same pair on
    // every Timbre that shares it, and what a ProgramPlacement refers to; an
    // add-on may use its own scheme there (e.g. bank -1 + its own id).
    struct CombiCopySource {
        std::vector<uint8_t> combiRecord;
        struct TimbreProgram {
            int timbreIndex = 0;  // 0-15
            int srcBank = 0;
            int srcNumber = 0;
            std::string name;
            ProgramBankType bankType = ProgramBankType::Hd1;
            std::vector<uint8_t> record;
        };
        std::vector<TimbreProgram> programs;  // in Timbre order
        std::vector<UnmappableTimbre> unmappableTimbres;
    };
    std::optional<CombiCopySource> combiCopySource(int bank, int number, std::string& error) const;

    // The analysis above for any source (the file-based call builds a
    // CombiCopySource and calls this).
    CombiCrossDatasetAnalysis analyzeCombiCrossDatasetCopy(const CombiCopySource& src, int dstBank, int dstNumber) const;

    // One decision from analyzeCombiCrossDatasetCopy()'s `unresolved` list: which
    // destination bank (and, optionally, exact slot) to place `srcBank`/
    // `srcNumber`'s Program into. `dstNumber` defaults to -1 ("let apply choose --
    // the first empty slot found in `dstBank` at apply time, not pinned down by
    // the analysis step"); a caller that lets the user pick an exact free slot
    // (e.g. from a per-bank dropdown of that bank's own empty Program names) sets
    // it explicitly instead -- applyCombiCrossDatasetCopy() re-validates it's
    // still actually empty at apply time either way, never trusts it blindly.
    struct ProgramPlacement {
        int srcBank = 0;
        int srcNumber = 0;
        int dstBank = 0;
        int dstNumber = -1;
    };

    // Applies a cross-dataset Combi copy: for each of `src`'s Combi's real Program
    // dependencies, re-resolves fresh against THIS file (doesn't just trust an
    // earlier analyzeCombiCrossDatasetCopy() call, in case this file changed in the
    // meantime, e.g. via the opposite pane) -- reuses an existing byte-identical
    // Program if one exists now, otherwise consults `placements` for that Program's
    // chosen destination bank and copies it there via copyProgramFrom(), at the
    // placement's own `dstNumber` if one was given (re-validated fresh -- refused if
    // that exact slot is no longer empty), otherwise the first empty slot found in
    // that bank. Refuses (ok=false, nothing written) if any
    // dependency still has neither an existing match nor a placement, or if THIS
    // file's (dstBank, dstNumber) Combi slot is no longer empty. On success,
    // rewrites the COPY of the source Combi's raw bytes (writeTimbreProgramRef(),
    // the same helper resolveDuplicates() already uses) so every real Program-
    // referencing Timbre points at its resolved destination, leaves every GM/
    // unknown-code/default Timbre's bytes untouched, and writes the result into
    // (dstBank, dstNumber) -- `src`'s own Combi is never touched, same "source
    // stays untouched" contract copyCombi() already has. `setlistRefsRepointed` is
    // always 0 (nothing existing is repointed by a copy). Called on the
    // DESTINATION file: `dest.applyCombiCrossDatasetCopy(srcFile, ...)`.
    CombiRearrangeResult applyCombiCrossDatasetCopy(const PcgFile& src, int srcBank, int srcNumber, int dstBank,
                                                     int dstNumber, const std::vector<ProgramPlacement>& placements);
    // The same for any source; new Programs are written with
    // placeProgramRecord().
    CombiRearrangeResult applyCombiCrossDatasetCopy(const CombiCopySource& src, int dstBank, int dstNumber,
                                                     const std::vector<ProgramPlacement>& placements);

    // Several Programs copied from `src` (may be *this) into this file at
    // once -- the Programs table's "Copy visible entries to the other
    // pane". A placement with dstNumber -1 takes the next empty slot of
    // dstBank, in slot order, after any taken earlier in the same batch.
    // planProgramsCopy() checks everything first and fills in every
    // dstNumber: the source exists and isn't empty, the destination bank exists and has the
    // source's engine type and record size, the destination slot is empty
    // (looksLikeEmptyProgramName()) and no two placements share it.
    // copyPrograms() re-plans, then writes them all with copyProgramFrom();
    // nothing is written when any placement fails. `failedIndex` names the
    // placement that failed (-1 when none), `failedDstNumber` its slot when
    // known (-1 otherwise).
    struct ProgramsCopyPlan {
        bool ok = false;
        std::string error;
        int failedIndex = -1;
        int failedDstNumber = -1;
        std::vector<ProgramPlacement> placements;  // every dstNumber filled in when ok
    };
    ProgramsCopyPlan planProgramsCopy(const PcgFile& src, const std::vector<ProgramPlacement>& placements) const;
    ProgramsCopyPlan copyPrograms(const PcgFile& src, const std::vector<ProgramPlacement>& placements);

    // A Combi in THIS file equivalent to `src`: the same record apart from
    // the bank/number bytes of the Timbres in src.programs, and each of those
    // Timbres playing a Program byte-identical (contentHash) to the one src
    // brings. nullopt if there's none. (A Combi copied in earlier by the
    // cross-dataset copy is found again this way.)
    std::optional<std::pair<int, int>> findEquivalentCombi(const CombiCopySource& src) const;

    // A Set List entry to copy into this file from outside it (an optional
    // add-on's store): its whole 542-byte SBK1 slot (name in bytes 0-23,
    // params, Comment) and what it plays -- a Program (timbreIndex unused,
    // -1) or a Combi with its Programs. A Song slot isn't supported.
    struct SetlistEntrySource {
        std::vector<uint8_t> slotRecord;
        bool isCombi = false;
        CombiCopySource::TimbreProgram program;  // when !isCombi
        CombiCopySource combi;                    // when isCombi
        std::string combiName;
    };

    // What copying a SetlistEntrySource into (setlistIndex, slot) needs. The
    // Program list (dependencies/unresolved/unmappableTimbres) has the shape
    // of a Combi copy's, so the same placement UI serves both: for a Program
    // entry its one Program, for a Combi entry that isn't here yet the
    // Combi's Programs. `combiFound` = an equivalent Combi exists here
    // (findEquivalentCombi()) and is reused; otherwise the Combi goes to
    // (combiBank, combiNumber), the first empty Combi slot.
    struct SetlistEntryAnalysis {
        CombiCrossDatasetAnalysis programs;
        bool isCombi = false;
        bool combiFound = false;
        int combiBank = -1;
        int combiNumber = -1;
    };
    SetlistEntryAnalysis analyzeSetlistEntryCopy(const SetlistEntrySource& src, int setlistIndex, int slot) const;

    struct SetlistEntryCopyResult {
        bool ok = false;
        std::string error;
        bool isCombi = false;
        bool combiAdded = false;   // the Combi was copied in (not found)
        int bank = -1;             // what the slot now plays
        int number = -1;
    };
    // Writes the entry into (setlistIndex, slot) -- which must be empty
    // (looksLikeEmptySetlistName()) -- after bringing what it plays: a
    // Program found here (contentHash) or placed per `placements`; a Combi
    // found here or copied into the first empty Combi slot with
    // applyCombiCrossDatasetCopy(). The slot's bank/number are rewritten to
    // the destination's; name, params and Comment are kept. All-or-nothing
    // for the Program/Combi checks; nothing is written on an error.
    SetlistEntryCopyResult applySetlistEntryCopy(const SetlistEntrySource& src, int setlistIndex, int slot,
                                                 const std::vector<ProgramPlacement>& placements);

    // Several entries into consecutive slots (firstSlot, firstSlot + 1, ...),
    // all of which must be empty. One Program list for all of them (each
    // source Program once), and a capacity check up front: the missing
    // Programs per engine against this file's empty Program slots of that
    // engine, the Combis to copy in against its empty Combi slots -- `ok` is
    // false with a message saying both when it doesn't fit.
    struct SetlistEntriesAnalysis {
        CombiCrossDatasetAnalysis programs;
        int programsNeeded[2] = {0, 0};  // [HD-1, EXi]
        int programSlotsFree[2] = {0, 0};
        int combisNeeded = 0;
        int combiSlotsFree = 0;
    };
    SetlistEntriesAnalysis analyzeSetlistEntriesCopy(const std::vector<SetlistEntrySource>& sources, int setlistIndex,
                                                     int firstSlot) const;

    struct SetlistEntriesCopyResult {
        bool ok = false;
        std::string error;
        int copied = 0;       // entries written (all of them when ok)
        int combisAdded = 0;
    };
    // Re-checks the analysis (refused, nothing written, if it doesn't fit),
    // then writes the entries in order with applySetlistEntryCopy() -- a
    // Program or Combi brought for one entry is found again for the next.
    // Should one fail anyway, the ones before it stay written and `error`
    // says how far it got.
    SetlistEntriesCopyResult applySetlistEntriesCopy(const std::vector<SetlistEntrySource>& sources, int setlistIndex,
                                                     int firstSlot, const std::vector<ProgramPlacement>& placements);

    // Raw 542-byte SBK1 record for one Set List slot, straight from the
    // retained file bytes -- the same two-tier data-flow idea as
    // decodeProgram()/decodeCombi(), applied to Set List slots: a detail
    // editor (Color/Volume/Comment row) requests exactly this chunk,
    // decodes/encodes it entirely in JS via frontend/components/kronos/
    // setlist-editor-comment-and-font.js, setlist-editor-color.js, and
    // setlist-editor-volume.js, and writes it back via
    // putSongRecordBytes() -- see STATE.md. Returns nullopt if the indices
    // are out of range or this file's SBK1 data wasn't parseable at load.
    std::optional<std::vector<uint8_t>> songRecordBytes(int setlistIndex, int songIndex) const;

    // Writes `bytes` (must be exactly 542 bytes) straight into this file's
    // retained data_ for the given slot, then re-derives setlists()[setlistIndex]
    // .songs[songIndex]'s params/comment/instrumentName from the freshly-
    // written bytes via the same readSlotParams()/readComment() the initial
    // load used -- a cached decoded field must never go stale after a
    // direct data_ write, same discipline as copyProgramFrom(). instrumentName
    // re-resolution was ADDED 2026-08-13 (RESOLVED a real bug): this doc
    // comment used to say "does NOT re-resolve instrumentName -- out of
    // scope, since every editor using this path so far (Color/Volume/
    // Comment) never touches bank/number" -- true until
    // PcgFile::resolveDuplicates() became the first caller that DOES
    // repoint bank/number through this same method, at which point the
    // gap was a real, reproducible stale-name bug, not a hypothetical one.
    // Returns false (writes nothing) if `bytes` isn't exactly 542 bytes, or
    // the indices are out of range.
    bool putSongRecordBytes(int setlistIndex, int songIndex, const std::vector<uint8_t>& bytes);

    // A Set List slot's raw 28-byte NAME record (4-byte marker + 24-byte
    // ASCII name) from SDB1 -- a completely separate chunk, at a different
    // byte offset and stride, from this same slot's SBK1 params
    // (songRecordBytes() above). A slot's displayed name and its
    // bank/number/comment/etc. are NOT stored together, so any operation
    // that relocates or duplicates a slot (see reorderSong() below, and
    // the drag-and-drop "copy over" gesture) must move/copy both records
    // together or the result mismatches a slot's name against its actual
    // content. Returns nullopt if the indices are out of range or this
    // file's SDB1 data wasn't parseable at load.
    std::optional<std::vector<uint8_t>> nameRecordBytes(int setlistIndex, int songIndex) const;

    // Writes `bytes` (must be exactly 28 bytes) straight into data_ for the
    // given slot's SDB1 name record, then re-derives
    // setlists()[setlistIndex].songs[songIndex].name from it -- same
    // "never leave a cached field stale after a direct data_ write"
    // discipline as putSongRecordBytes(). Returns false (writes nothing)
    // if `bytes` isn't exactly 28 bytes, or the indices are out of range.
    bool putNameRecordBytes(int setlistIndex, int songIndex, const std::vector<uint8_t>& bytes);

    // Relocates the song at `fromIndex` to `toIndex` within one Set List --
    // both its SDB1 name record and its SBK1 params record -- shifting the
    // intervening range by one position to fill the gap left behind (e.g.
    // fromIndex=10,toIndex=3 shifts slots [3..9] to [4..10], then places
    // slot 10's original content at 3). A pure rearrangement of the same
    // 128 slots -- nothing added or removed -- done as a single call so a
    // caller never has to issue one bridge round-trip per shifted slot.
    // Returns false (writes nothing) if either index is out of range or
    // this Set List has no SBK1/SDB1 data; a no-op (returns true, writes
    // nothing) if fromIndex == toIndex.
    bool reorderSong(int setlistIndex, int fromIndex, int toIndex);

    // Overwrites every song slot (0..127, both its SDB1 name record and its
    // SBK1 params record) in `dstSetlistIndex` with the corresponding slot's
    // content from `srcSetlistIndex` -- the Setlist header menu's "Copy
    // entire Setlist to opposite" (pane-setlist-editor.js), for copying a whole prepared Set List into a gig's slot and
    // then tweaking a few entries in place, rather than rebuilding it from
    // scratch. Same file only (both indices are within this one PcgFile) --
    // the two-panes-must-share-one-dataset requirement is enforced by the
    // caller (EditorBridge::copySetlistEntries()), not here. Does NOT touch
    // either Set List's own name (Setlist::name, e.g. "Preload Set List") --
    // only the 128 song slots. One native call rather than 128 bridge round-
    // trips, same reasoning as reorderSong() above. Returns false (writes
    // nothing) if either index is out of range; a no-op (returns true) if
    // srcSetlistIndex == dstSetlistIndex. `slots`, if given, limits the copy
    // to those slot indices, each to the SAME index in the destination (the
    // Setlist header menu's "Copy entries", 2026-10-11); an out-of-range
    // index writes nothing.
    bool copySetlist(int srcSetlistIndex, int dstSetlistIndex, const std::vector<int>* slots = nullptr);

    // "Compact Setlist" (Setlist header menu, 2026-10-11): real songs move up
    // in their current order, empty slots (looksLikeEmptySetlistName() --
    // blank or "- Init Setlist -") go to the end -- sortSetlist() below
    // without the name sort. Nothing else references a Set List slot, so
    // nothing is repointed. Returns how many real songs changed slot (0 =
    // already compact, nothing written), -1 on a bad index.
    int compactSetlist(int setlistIndex);

    // "Reset entry" / "Reset entries" (Setlist row and header menus): every
    // slot in `slots` becomes a blank slot named `name` -- an all-zero SBK1
    // params record (the confirmed real "unpopulated" pattern: no Program/
    // Combi reference, comment, color, volume, font size or transpose) and
    // `name` (truncated to 24 chars, NUL-padded) in the SDB1 name field.
    // `name` is "- Init Setlist -", or a marker-slot name (frontend/
    // components/kronos/setlist-markers.js). One native call for any number
    // of slots, same reasoning as copySetlist() -- the per-slot bridge
    // round-trips plus a table re-render per slot made resetting a whole
    // Set List take ages. Returns false (writes nothing) if the Set List or
    // any slot index is out of range.
    bool resetSetlistSlots(int setlistIndex, const std::vector<int>& slots, const std::string& name);

    // Built for an "Insert SET BREAK/GIG before…" Setlist row-menu action that
    // was never wired up (its unused JS binding, insertSetlistEntry, was
    // removed 2026-12-12); kept for the planned Library drop-insert (private
    // module's Library RFC). No caller yet.
    // Makes room at slot `at` by moving the songs from `at` down to the next
    // empty slot (looksLikeEmptySetlistName()) one position down -- that
    // empty slot is used up, every slot after it keeps its number -- then
    // resets `at` to a blank slot named `name` (resetSetlistSlots()). A Set
    // List always has exactly 128 slots, so without an empty slot at or
    // below `at` nothing is written: no song is ever pushed out. Returns
    // how many songs moved down (0 = `at` was already empty), -1 on a bad
    // index, -2 if there's no empty slot at or below `at`.
    int insertSetlistSlot(int setlistIndex, int at, const std::string& name);

    // Physically reorders every one of a Set List's 128 slots (name AND
    // params together) into alphabetical-by-name order -- `ascending` true
    // for A-Z, false for Z-A. Empty slots (no name) always sort to the end
    // regardless of direction, matching frontend/pane.js's own sort
    // convention -- there's no real name to compare, and a byte-order
    // comparison would otherwise put every unused slot before any named
    // song. This is a REAL, immediate, whole-Set-List rewrite -- there is
    // no separate "display order" a Kronos can show independent of a
    // slot's actual record position (confirmed against
    // docs/external/KORG/SetList.txt, see docs/content/format/index.md §3.2), so
    // "sorted" only ever means "physically rearranged." Every slot's raw
    // bytes are snapshotted up front before any write, so reading a slot
    // that's about to be overwritten never races its own move (unlike
    // reorderSong()'s shift, this touches every slot at once, not a
    // contiguous range, so there's no safe "direction" to iterate in
    // without snapshotting first). Comparison is a plain byte-wise
    // std::string comparison, not locale-aware -- ASCII-range Kronos names
    // sort the same way either way in practice, but see std::string::
    // operator< if two names ever meaningfully disagree on this. Returns
    // false (writes nothing) if setlistIndex is out of range or this Set
    // List has no SBK1/SDB1 data.
    bool sortSetlist(int setlistIndex, bool ascending);

private:
    // Re-decodes programs_'s/combis_'s entry for one slot from data_ as it
    // stands right now -- the shared tail end of copyProgramFrom() and
    // putProgramRecordBytes() (Program side) / putCombiRecordBytes() (Combi
    // side), factored out so a cached decoded field being re-derived after
    // a raw write is written in exactly one place, not copy-pasted per
    // caller. Assumes the (bank, number) pair is already known in range --
    // callers check bounds themselves before writing, same as everywhere
    // else in this file.
    void refreshProgramInfo(int bank, int number);
    void refreshCombiInfo(int bank, int number);

    // Patches ONE already-identified Set List slot's bank/number bytes to
    // (toBank, toNumber) -- the one place that knows the kSbkBankOffset/
    // kSbkBankMask/kSbkNumberOffset shape, shared by the search-based
    // repointSetlistReferences() below and moveCombiWithinBank()'s own
    // identity-based repoint (see its doc comment for why that one can't
    // just search-and-repoint at a single point in time without risking a
    // collision with the shift it's part of).
    void repointOneSetlistSlot(int setlistIndex, int songIndex, int toBank, int toNumber);

    // Every (setlistIndex, songIndex) of a Set List slot currently
    // referencing (bank, number) as a Program or Combi (isProgram
    // distinguishes which) -- a pure search, no write. Exposed separately
    // from repointSetlistReferences() below so a caller can snapshot WHO
    // references something before any writes happen, then apply the
    // repoint later by identity rather than by re-searching (immune to an
    // intervening write changing what the search would find).
    std::vector<std::pair<int, int>> findSetlistReferences(bool isProgram, int bank, int number) const;

    // Repoints every Set List slot currently referencing (fromBank,
    // fromNumber) as a Program or Combi (isProgram distinguishes which) to
    // (toBank, toNumber) instead -- findSetlistReferences() + a
    // repointOneSetlistSlot() call per hit. Shared by this project's
    // various "something moved, follow the references" write paths
    // (resolveDuplicates(), swapCombis(), the per-step shifts inside
    // moveCombiWithinBank(), moveCombiToBank()) wherever a single search-
    // then-write at one point in time is safe (i.e. nothing else in the
    // same operation will later search using fromNumber or toNumber as a
    // key) -- see moveCombiWithinBank()'s own doc comment for the one case
    // in this file where it ISN'T safe and the two pieces are used
    // separately instead. Returns how many slots were repointed.
    int repointSetlistReferences(bool isProgram, int fromBank, int fromNumber, int toBank, int toNumber);

    // Identifies one Combi Timbre slot -- the Combi Timbre equivalent of the
    // (setlistIndex, songIndex) pair findSetlistReferences() returns below,
    // for the same snapshot-then-repoint-by-identity reasoning.
    struct TimbreReference {
        int combiBank;
        int combiNumber;
        int timbreIndex;
    };

    // Patches ONE already-identified Combi Timbre to reference (toNumber,
    // toRawCode) instead -- the Combi-Timbre equivalent of
    // repointOneSetlistSlot() above.
    void repointOneCombiTimbre(int combiBank, int combiNumber, int timbreIndex, int toNumber, int toRawCode);

    // Every Combi Timbre currently referencing Program (programBank,
    // programNumber) -- a pure search, no write. Mirrors
    // findSetlistReferences()'s own shape/reasoning.
    std::vector<TimbreReference> findCombiTimbreReferences(int programBank, int programNumber) const;

    // Repoints every Combi Timbre currently referencing Program (fromBank,
    // fromNumber) to (toBank, toNumber) instead -- the Combi-Timbre
    // equivalent of repointSetlistReferences() above, extracted
    // (2026-09-04) from what used to be resolveDuplicates()'s own inlined
    // copy of this exact loop -- swapPrograms() keeps its own hand-written
    // BIDIRECTIONAL single pass instead (see repointSetlistReferences()'s
    // own doc comment for why a swap can't just call this twice). Skips
    // (not written, not counted in the return value) any hit if `toBank`
    // has no confirmedTimbreCodeForProgramBank() of its own; `skipped`, if
    // non-null, receives that skipped count. Returns how many Timbres were
    // repointed.
    int repointCombiTimbreReferences(int fromBank, int fromNumber, int toBank, int toNumber, int* skipped = nullptr);

    // The Set List instrument-name cross-reference (§5 in docs/content/
    // format/index.md), resolved on demand from programs_/combis_ rather
    // than the load-time-only lookup table loadFromMemory() builds and
    // discards -- used by putSongRecordBytes() to keep Song::instrumentName
    // from going stale after a bank/number change. A linear scan, not a
    // table lookup: only ever called for one slot at a time (an occasional
    // single write, never the whole-file bulk load), so this is never
    // hot. Returns "" if no Program/Combi exists at (bank, number), same
    // as the load-time lookup's own out-of-range behavior.
    std::string resolveInstrumentName(bool isProgram, int bank, int number) const;


    // Where one PRG1 sub-bank's (MBK1 or PBK1) records live within data_
    // -- retained so decodeProgram() can locate and re-decode a specific
    // record on demand, without re-scanning the whole file's chunk
    // hierarchy every time.
    // Same shape for a CBK1 (Combi) sub-bank, minus bankType.
    // The vectors below are indexed by bank number (DIV1, see PcgFile.cpp's
    // bankNumbersOf()); a bank the file leaves out is a `present == false`
    // entry with no records.
    struct BankLocation {
        size_t recordsStart = 0;
        uint32_t numRecords = 0;
        uint32_t bytesPerRecord = 0;
        bool present = false;
    };
    struct ProgramBankLocation : BankLocation {
        ProgramBankType bankType = ProgramBankType::Hd1;  // classified once at load, see ProgramBankType's doc comment
    };

    // One record of either kind -- `isProgram` picks programBankLocations_
    // or combiBankLocations_ (same flag convention as
    // findSetlistReferences()). The single implementation of the bank/record
    // bounds check + offset math that every Program/Combi record accessor
    // (programRecordBytes()/combiRecordBytes(), put*RecordBytes(),
    // decodeProgram()/decodeCombi(), ...) goes through.
    const BankLocation* bankLocation(bool isProgram, int bank) const;          // nullptr if no such bank
    std::optional<size_t> recordOffset(bool isProgram, int bank, int number) const;  // into data_, nullopt if out of range
    std::optional<std::vector<uint8_t>> recordBytes(bool isProgram, int bank, int number) const;
    // Writes and re-derives the cached ProgramInfo/CombiInfo; false (writes
    // nothing) if out of range or `bytes` isn't exactly one record long.
    bool putRecordBytes(bool isProgram, int bank, int number, const std::vector<uint8_t>& bytes);
    // Shared body of moveProgramWithinBank()/moveCombiWithinBank() -- see
    // their doc comments; combiRefs* stay 0 for a Combi (nothing references
    // a Combi from a Timbre).
    ProgramSwapResult moveRecordWithinBank(bool isProgram, int bank, int fromNumber, int toNumber);

    // Shared body of sortSetlist()/compactSetlist(): slot i gets the content
    // of slot order[i] (`order` is a permutation of every slot index).
    bool applySetlistOrder(int setlistIndex, const std::vector<int>& order);

    std::vector<Setlist> setlists_;
    std::vector<ProgramInfo> programs_;
    std::vector<CombiInfo> combis_;
    std::vector<uint8_t> data_;                          // the whole file's raw bytes, retained after load
    bool dirty_ = false;                                 // see isDirty()/writeIntoData()
    uint64_t editCount_ = 0;                             // see editCount()/writeIntoData()

    // The ONLY place any byte of data_ is ever overwritten (grepped the
    // whole class to confirm, 2026-08-15) -- every write method
    // (copyProgramFrom(), putCombiRecordBytes(), putProgramRecordBytes(),
    // putSongRecordBytes(), putNameRecordBytes()) routes its actual
    // std::copy(...) through this instead of writing data_ directly, so
    // dirty-tracking (isDirty()) is automatic for all of them without
    // needing a mark-dirty call at every one of those call sites, or at
    // every future one. Deliberately NOT a public/generic "put raw bytes
    // at an offset" API -- offsets stay private to PcgFile, computed the
    // same way they always were (sbkSongsStart_/sdbSongsStart_ + a known
    // stride, or a bank's own BankLocation);
    // callers still go through the named, validated public put*() methods.
    // A caller-facing generic put is a separate, bigger idea (offset
    // round-tripped from a prior get*() call) -- discussed and deliberately
    // deferred, see STATE.md.
    void writeIntoData(size_t offset, const uint8_t* src, size_t length) {
        std::copy(src, src + length, data_.begin() + static_cast<long>(offset));
        dirty_ = true;
        ++editCount_;
    }

    std::vector<ProgramBankLocation> programBankLocations_;  // [bank number] -> where its records are in data_
    std::vector<BankLocation> combiBankLocations_;           // [bank number] -> where its records are in data_

    // data_ offset of setlists_[i]'s first song record (i.e. right after
    // that Set List's own 24-byte SBK1 name) -- one entry per setlists_
    // index, the exact same value loadFromMemory() already computes as
    // `songsStart` while populating songs[k].params/comment, kept around so
    // songRecordBytes()/putSongRecordBytes() can locate a slot's raw bytes
    // without re-scanning the file's chunk hierarchy. SIZE_MAX means "no
    // SBK1 data for this Set List" (SBK1 missing/malformed, or a
    // non-matching chunk among multiple SBK1 chunks -- see loadFromMemory()).
    std::vector<size_t> sbkSongsStart_;

    // data_ offset of setlists_[i]'s first song NAME record within SDB1
    // (i.e. right after that Set List's own name record, record 0) -- the
    // same idea as sbkSongsStart_ above, but for the separate SDB1 chunk;
    // see nameRecordBytes()/putNameRecordBytes()'s own doc comments.
    // SIZE_MAX means "no SDB1 data for this Set List".
    std::vector<size_t> sdbSongsStart_;
};

}  // namespace kronos
