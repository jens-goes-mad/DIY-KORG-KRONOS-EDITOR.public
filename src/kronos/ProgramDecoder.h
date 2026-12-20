#pragma once

#include <cstdint>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "PcgFile.h"

namespace kronos {

// First of what's meant to become several small, focused, independently
// testable per-record decoders -- see docs/content/components/index.md
// for the rationale (mirrors the frontend's codec/component split) and
// STATE.md's "ARCHITECTURE: DECODER/ENCODER REFACTOR" for the plan.
// Deliberately extracts only what PcgFile's Program table/dedup views
// currently need (name, and a content hash) -- not a "decode everything
// this record might contain" pass. No encoder yet: every current use of
// Program data is read-only (see PcgFile::decodeProgram() and
// findDuplicatePrograms()).

// Raw Kronos fields for one Program record -- read directly off the
// bytes, nothing derived or computed. bank/number are the record's own
// position among its siblings, not something stored in the record's
// bytes (see docs/content/format/index.md §5's shared record-shape note) -- passed in
// by the caller, not decoded here.
struct ProgramFields {
    int bank = 0;
    int number = 0;
    std::string name;
    // Raw "EXi1 Common > Algorithm Type" byte (0-9: 0=Off, 1=HD-1, 2=AL-1,
    // 3=CX-3, 4=STR-1, 5=MS-20EX, 6=PolysixEX, 7=MOD-7, 8=SGX-2, 9=EP-1 --
    // Korg's own explicit legend, docs/external/KORG/Prog_EXi.txt's opening
    // lines). Byte offset CONFIRMED 2026-08-16: Prog_EXi_Common.txt lists it
    // at SysEx offset 2857 within a documented 4960-byte "EXi Program" --
    // exactly this project's own independently-confirmed real Program
    // record size (docs/content/format/index.md §5.5); SysEx offset = record
    // offset (records framed right since 2026-12-09, STATE.md #131). Verified
    // directly against the two real, byte-extracted templates already
    // checked into resources/: Init-Program-HD1.raw reads Off (0) at
    // offset 2857 (as expected -- no EXi engine active on an HD-1 Program),
    // Init-Program-EXi.raw reads AL-1 (2) there (Korg's own factory default
    // engine for a blank EXi Program) with the very next byte (Transpose,
    // a plain signed range centered at raw 0) reading a plausible 0 --
    // three consistent data points, not a single coincidental match.
    // Meaningful only when this Program's own bank is EXi-typed
    // (ProgramInfo::bankType) -- decoded unconditionally either way since
    // it's a fixed offset and always well-defined (reads Off/0 on a real
    // HD-1 record, confirmed above), same "C++ decodes raw data, the
    // caller decides what to show" split as every other field here. A
    // second "EXi2 Common > Algorithm Type" byte exists too (SysEx offset
    // 3909, confirmed reading Off (0) in
    // both templates above) -- a real Program can apparently layer two
    // independent EXi engines, but only EXi1 is decoded here; EXi2 is
    // noted, not wired in, until something actually needs it.
    int exiAlgorithmType = 0;
};

// `record` must point to exactly `recordSize` bytes -- one MBK1/PBK1
// record slice (see docs/content/format/index.md §5). Never throws or fails: a
// malformed/truncated slice just yields an empty name, matching this
// project's usual "degrade gracefully" convention for optional data.
ProgramFields decodeProgramFields(const uint8_t* record, size_t recordSize, int bank, int number);

// FNV-1a 64-bit hash of the record's raw bytes, for byte-exact duplicate
// detection (PcgFile::findDuplicatePrograms()). Deliberately a separate
// function from decodeProgramFields(): this is this project's own
// application-level bookkeeping, not a Kronos format field -- see
// ProgramInfo::contentHash's doc comment in PcgFile.h.
uint64_t hashProgramRecord(const uint8_t* record, size_t recordSize);

// Location-independent comparison hash for CROSS-FILE Program comparisons
// (PcgFile::findDuplicateProgramsAcrossFiles(), findProgramDifferencesAcrossFiles(),
// the private library's de-duplication): like hashProgramRecord() but over
// what describes the sound only -- the Drum Track Program Number/Bank
// reference (bytes 2688-2689, changes with the Program's slot / the saving
// instrument) is left out, and an HD-1 Program counts only its first 3706
// bytes (Korg's HD-1 Program size; the 4960-byte record's rest holds
// leftovers that differ between copies of the same sound). So the same
// sound at a different slot or in another instrument's backup hashes
// identically. The name's padding (NULs or spaces after it) doesn't count
// either: Korg's files use both. `type` is the Program's engine (its bank's). `ignoreName`
// also leaves out the name field (same sound, different name). Not a
// replacement for hashProgramRecord(): in-file features keep using
// ProgramInfo::contentHash (byte-exact).
uint64_t hashProgramRecordForComparison(const uint8_t* record, size_t recordSize, ProgramBankType type, bool ignoreName);

// The byte-exact check behind a hashProgramRecordForComparison() match: true
// when two same-sized records agree on every byte that hash looks at (the
// same bytes left out). Confirms a 64-bit hash match before treating two
// records as one (the private library's import).
bool programRecordsMatchForComparison(const uint8_t* a, const uint8_t* b, size_t recordSize, ProgramBankType type,
                                      bool ignoreName);

// What a 16-byte multisample bank UUID refers to, per Korg's own
// KRONOS_MIDI_SysEx.txt ("Stereo flag in UUID", "Reserved invalid IDs",
// "Legacy IDs"): byte 15 bit 0 is only a mono/stereo flag; the all-zero UUID
// and ...0001 are reserved invalid; ROM, "Smp: Old RAM" and EXs1-126 use the
// fixed "legacy" form 4b4f5247-0000-0000-0000-00004d5300nn ('K','O','R','G',
// 0 x8,'M','S',0,nn), legacy bank number in nn's bits 1-7 (0=ROM, 1=Old RAM,
// 2=EXs1 ...). Every other UUID is Generated -- per the same doc that's
// "EXs127 and above and all user banks", which the UUID alone cannot tell
// apart. Confirmed against real data 2026-09-28: every Generated UUID used by
// a sample-based Program in "Narf Ultimate Covers K2.PCG" but one (a Wave
// Sequence zone, see hd1PlayedSampleSources()) is exactly "SGC
// SAMPLES.KSC"'s own manifest UUID, and its zones' MS Numbers resolve to
// matching multisample names in that manifest (11 checked by hand).
enum class MultisampleBankKind { Invalid, Rom, OldRam, Exs, Generated };

MultisampleBankKind classifyMultisampleBankUuid(const uint8_t* uuid16);

// Korg EXs libraries with a Generated bank ID (EXs127 and above): the UUID
// alone can't tell them from user banks (see above), so they are listed by
// the ID their own Korg .KSC writes (`#>uuid:`, stereo bit cleared -- i.e.
// formatSampleBankUuid(uuid, true)). Only libraries whose .KSC is at hand
// are listed (owner's decision 2026-12-10); every other Generated ID still
// counts as a user bank. Moved here from the private library module
// 2026-12-13 so the sample icon and the library's sample needs share it.
struct KnownKorgSampleBank {
    const char* bankId;
    int exs;           // the EXs number
    const char* name;  // the library's name
};
const std::vector<KnownKorgSampleBank>& knownKorgSampleBanks();
// The listed Korg library a zone's bank UUID belongs to (either stereo
// flag), nullptr when it isn't one.
const KnownKorgSampleBank* findKnownKorgSampleBank(const uint8_t* uuid16);

// Which kinds of sample bank an HD-1-layout Program record actually plays
// (classifyMultisampleBankUuid() above, over every zone that sounds):
// `user` = a Generated bank that isn't a listed Korg library (in practice a
// user / third-party sample bank loaded from a .KSC) or "Smp: Old RAM" (the
// instrument's own Sampling-mode memory -- user-sampled content, not a Korg
// library); `exs` = a Korg EXs1-126 library or a listed EXs127+ one
// (knownKorgSampleBanks()). ROM-only -> both false. Both can be true. Only meaningful for a Program in an
// HD-1 bank: the EXi layout holds unrelated data at these offsets (Prog_EXi_
// Common.txt has Step Sequence values there), so callers must check
// ProgramInfo::bankType first. Offsets from Prog_HD-1.txt (private repo's
// docs/external/KORG/) -- SysEx offset = record offset:
//  - Oscillator Mode, SysEx 2558 bits 2-0. Raw 0=Single,
//    1=Double (Korg's legend); 2=Drums, 5=Double Drums read off real data
//    (every raw-2 Program in the Narf file is a single "... Kit", every raw-5
//    one a two-kit "Dry/Amb" pair) -- the guide lists the 4 names but not
//    their raw codes. Drums modes play Drum Kits, not zone multisamples, so
//    they never count here (Drum Kit sample references are a separate record,
//    DrumKit.txt, not decoded).
//  - OSC1 zones at SysEx 2774 -> file 2778, OSC2 zones at SysEx 3240 -> file
//    3244, identically shaped: 8 zones x 22 bytes, each [+0 bits 1-0] MS Type
//    (0=Off, 1=Multisample, 2=Wave Sequence), [+1..16] MS Bank UUID, [+18..19]
//    MS Number (little-endian -- the byte order that makes the 11 name
//    matches above line up). OSC2 counts only in Double mode: real Single
//    Programs keep stale OSC2 zone data (303 non-Off OSC2 zones on Single
//    Programs in the Narf file). Wave Sequence zones are skipped -- what their
//    UUID field means is not documented or verified.
struct Hd1SampleSources {
    bool user = false;
    bool exs = false;
};
Hd1SampleSources hd1PlayedSampleSources(const uint8_t* record, size_t recordSize);

// The zones behind hd1PlayedSampleSources(), one entry per zone that plays a
// multisample (same rules: HD-1 layout, OSC1 + OSC2 only in Double mode, MS
// Type = Multisample) -- what the Program's expanded row lists as "ID and
// name" information. `uuid` is the zone's raw bank UUID (byte 15 bit 0 =
// stereo, see above); `legacyBank` is the legacy bank number (0 ROM, 1 Old
// RAM, 2 = EXs1 ...) for a legacy UUID, -1 otherwise; `msNumber` names the
// multisample within that bank (a stereo one by its -L number).
struct PlayedMultisample {
    int oscillator = 0;  // 0 = OSC1, 1 = OSC2
    int zone = 0;        // 0-7
    MultisampleBankKind kind = MultisampleBankKind::Invalid;
    int legacyBank = -1;
    uint8_t uuid[16] = {};
    bool stereo = false;
    int msNumber = 0;
};
struct Hd1Multisamples {
    int oscillatorMode = -1;  // raw: 0 Single, 1 Double, 2 Drums, 5 Double Drums; -1 if unreadable
    std::vector<PlayedMultisample> zones;
};
Hd1Multisamples hd1PlayedMultisamples(const uint8_t* record, size_t recordSize);

// A zone's bank UUID as text, "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" (lower
// case). `asBankId`: byte 15 bit 0 (the stereo flag, see above) cleared --
// the ID as the bank's .KSC writes it (`#uuid:`).
std::string formatSampleBankUuid(const uint8_t* uuid16, bool asBankId);

// Every sample bank a set of HD-1 Programs plays (hd1PlayedMultisamples()
// over each record, same rules), one entry per bank -- the "which banks
// must the Kronos have" list: the Internals view shows it, the private
// library's sample needs are built on it. Multisamples played only through
// Wave Sequences or Drum Kits are not seen (not decoded, §5.10).
struct MultisampleUse {
    bool stereo = false;                  // any zone plays it with the stereo flag (§5.8)
    std::set<std::string> programNames;   // the Programs playing it
};
struct SampleBankUse {
    std::string bankId;  // formatSampleBankUuid(uuid, asBankId = true): the ID as its .KSC writes it
    MultisampleBankKind kind = MultisampleBankKind::Invalid;
    int legacyBank = -1;  // 0 ROM, 1 Old RAM, 2 = EXs1 ... for a legacy ID; -1 otherwise
    int exs = 0;          // EXs number: legacy EXs1-126 or a listed EXs127+ library; 0 otherwise
    std::string name;     // the listed EXs127+ library's name; empty otherwise
    std::map<int, MultisampleUse> uses;  // by MS Number
    int programs = 0;     // Programs playing this bank, each counted once
    bool isUserBank() const { return kind == MultisampleBankKind::Generated && exs == 0; }
};
class SampleBankCollector {
public:
    // One Program's record (HD-1 layout; an EXi record must not be passed).
    void addHd1Program(const uint8_t* record, size_t size);
    // ROM, Old RAM, EXs by number, then user banks by ID.
    std::vector<SampleBankUse> banks() const;
    // Programs playing any user bank, each counted once.
    int userBankPrograms() const { return userBankPrograms_; }

private:
    std::map<std::string, SampleBankUse> banks_;
    int userBankPrograms_ = 0;
};
// The banks a whole file's non-empty HD-1 Programs play (empty slots by
// looksLikeEmptyProgramName(), as the Init filter and the library count them).
SampleBankCollector collectSampleBanks(const PcgFile& pcg);

// The one place a ProgramInfo (PcgFile.h) is built from a record's bytes --
// decodeProgramFields() + hashProgramRecord() + hd1PlayedSampleSources()
// (HD-1 banks only, see its doc comment). Used by PcgFile's load pass,
// decodeProgram() and refreshProgramInfo() alike, so a new ProgramInfo field
// only ever gets wired in here.
ProgramInfo decodeProgramInfo(const uint8_t* record, size_t recordSize, int bank, int number, ProgramBankType bankType);

// Result of classifying one Program bank's type -- see ProgramBankType's
// doc comment in PcgFile.h for why this must be read per-file rather than
// looked up in a fixed table.
struct ProgramBankTypeResult {
    ProgramBankType type = ProgramBankType::Hd1;
    // False if the bank's declared per-record byte stride doesn't match
    // what's expected for `type` (4960 for HD-1, 3706 for EXi -- see
    // docs/external/README.md for where these numbers came from). `type`
    // itself is still derived from the chunk tag either way (treated as
    // the more authoritative of the two signals, since it's an explicit
    // structural marker rather than an inferred size) -- this flag exists
    // so a genuine disagreement between the two signals gets surfaced as
    // an anomaly worth investigating with real data, not silently ignored,
    // per this project's "no guessing" convention.
    bool tagMatchesStride = true;
};

// Classifies a Program bank as HD-1 or EXi from two independent signals
// already parsed at load time from the same file -- `chunkTag` (the bank's
// own MBK1/PBK1 tag: MBK1=EXi, PBK1=HD-1, confirmed via
// docs/references/PCG-Structure-Kronos-DaBlick.txt) and `bytesPerRecord`
// (the bank's declared per-record stride, cross-checked against the
// expected HD-1/EXi record sizes, confirmed via
// docs/external/Synthify-Kronos-PCG-File-Structures.xlsx). Deliberately not
// a hardcoded per-bank-index lookup table -- see ProgramBankType's doc
// comment in PcgFile.h.
ProgramBankTypeResult classifyProgramBankType(const std::string& chunkTag, uint32_t bytesPerRecord);

}  // namespace kronos
