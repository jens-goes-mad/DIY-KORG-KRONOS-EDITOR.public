#include "ProgramDecoder.h"

#include "KarmaDecoder.h"

#include <algorithm>
#include <cstdio>

namespace kronos {

namespace {

// The name is the record's first 24 bytes, as in every other bank record
// type in this format (Combi, Set List names) -- space/NUL-padded, NOT NUL-terminated, so a full-length
// 24-character name has no terminator at all and trailing NUL/space must
// be trimmed rather than scanned-for. See docs/content/format/index.md §5.
constexpr size_t kNameOffset = 0;
constexpr size_t kNameLength = 24;

// See ProgramFields::exiAlgorithmType's own doc comment for the full
// derivation (Prog_EXi_Common.txt's SysEx offset 2857 = the record offset,
// verified against two real templates).
constexpr size_t kExiAlgorithmTypeOffset = 2857;

}  // namespace

ProgramFields decodeProgramFields(const uint8_t* record, size_t recordSize, int bank, int number) {
    ProgramFields fields;
    fields.bank = bank;
    fields.number = number;

    if (kExiAlgorithmTypeOffset < recordSize) fields.exiAlgorithmType = record[kExiAlgorithmTypeOffset];

    if (kNameOffset + kNameLength > recordSize) return fields;  // leaves name empty

    size_t len = kNameLength;
    while (len > 0) {
        uint8_t c = record[kNameOffset + len - 1];
        if (c != 0 && c != ' ') break;
        --len;
    }
    fields.name = std::string(reinterpret_cast<const char*>(record + kNameOffset), len);
    return fields;
}

// Standard FNV-1a 64-bit. Collisions between genuinely different records
// are astronomically unlikely at the ~2500-record scale these files run,
// so a hash match is trusted directly without a follow-up byte-compare.
uint64_t hashProgramRecord(const uint8_t* record, size_t recordSize) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < recordSize; ++i) {
        hash ^= record[i];
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

// Same FNV-1a as hashProgramRecord(), over the bytes that describe the
// sound -- see the header's doc comment:
//  - bytes 2688-2689, "Drum Track > Program Number/Bank" (Prog_HD-1.txt /
//    Prog_EXi_Common.txt), a REFERENCE to another Program slot, are left out.
//    Checked 2026-12-09 in the true record frame (STATE.md #131),
//    K1_20260418.PCG vs K3/INIT.PCG: of 1,713 same-name pairs at different
//    slots, 1,257 differ in exactly these two bytes and nothing else.
//  - an HD-1 Program is only its first 3706 bytes ("HD-1 Program Size: 3706
//    byte", Prog_HD-1.txt; the record is 4960 for both engines). Checked
//    2026-12-10 on a library of 1,993 HD-1 Programs from 9 real files: 1,145
//    carry non-zero bytes past 3706, and comparing only the 3706 merges 645
//    of them into 643 groups -- every group one name (STATE.md #136).
//  - the name's padding: trailing NULs and spaces read as the same name
//    (decodeProgramFields() trims both). Checked 2026-12-18, K1's
//    PRELOAD.PCG vs K3/INIT.PCG: "Cat On aMoJo V2" is byte-identical in both
//    but for space vs NUL padding, and was reported as renamed.
// `ignoreName` additionally leaves out the 24-byte name field (bytes 0..23).
namespace {
constexpr size_t kHd1ProgramSize = 3706;

// Length of the name without its trailing NUL/space padding.
size_t trimmedNameLength(const uint8_t* record, size_t recordSize) {
    size_t len = std::min(recordSize, kNameOffset + kNameLength) - kNameOffset;
    while (len > 0 && (record[kNameOffset + len - 1] == 0 || record[kNameOffset + len - 1] == ' ')) --len;
    return len;
}

// The byte as compared: name padding reads as 0.
uint8_t comparedByte(const uint8_t* record, size_t i, size_t nameLength) {
    return i >= kNameOffset + nameLength && i < kNameOffset + kNameLength ? 0 : record[i];
}

size_t comparedProgramSize(size_t recordSize, ProgramBankType type) {
    return type == ProgramBankType::Hd1 ? std::min(recordSize, kHd1ProgramSize) : recordSize;
}

bool isComparedProgramByte(size_t i, bool ignoreName) {
    constexpr size_t kDrumTrackRefOffset = 2688;  // 2 bytes: Program Number, Program Bank
    if (i == kDrumTrackRefOffset || i == kDrumTrackRefOffset + 1) return false;
    if (ignoreName && i >= kNameOffset && i < kNameOffset + kNameLength) return false;
    return true;
}
}  // namespace

uint64_t hashProgramRecordForComparison(const uint8_t* record, size_t recordSize, ProgramBankType type, bool ignoreName) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    const size_t size = comparedProgramSize(recordSize, type);
    const size_t nameLength = trimmedNameLength(record, recordSize);
    for (size_t i = 0; i < size; ++i) {
        if (!isComparedProgramByte(i, ignoreName)) continue;
        hash ^= comparedByte(record, i, nameLength);
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

bool programRecordsMatchForComparison(const uint8_t* a, const uint8_t* b, size_t recordSize, ProgramBankType type,
                                      bool ignoreName) {
    const size_t size = comparedProgramSize(recordSize, type);
    const size_t nameA = trimmedNameLength(a, recordSize), nameB = trimmedNameLength(b, recordSize);
    for (size_t i = 0; i < size; ++i)
        if (isComparedProgramByte(i, ignoreName) && comparedByte(a, i, nameA) != comparedByte(b, i, nameB)) return false;
    return true;
}

MultisampleBankKind classifyMultisampleBankUuid(const uint8_t* uuid16) {
    bool zeroPrefix = true;
    for (int i = 0; i < 15; ++i) zeroPrefix = zeroPrefix && uuid16[i] == 0;
    if (zeroPrefix && uuid16[15] <= 1) return MultisampleBankKind::Invalid;

    static const uint8_t kLegacyPrefix[15] = {'K', 'O', 'R', 'G', 0, 0, 0, 0, 0, 0, 0, 0, 'M', 'S', 0};
    for (int i = 0; i < 15; ++i)
        if (uuid16[i] != kLegacyPrefix[i]) return MultisampleBankKind::Generated;
    int legacyBank = uuid16[15] >> 1;  // bit 0 is the mono/stereo flag
    if (legacyBank == 0) return MultisampleBankKind::Rom;
    if (legacyBank == 1) return MultisampleBankKind::OldRam;
    return MultisampleBankKind::Exs;
}

// See the header's doc comment for where every offset/value comes from.
std::string formatSampleBankUuid(const uint8_t* u, bool asBankId) {
    char text[37];
    std::snprintf(text, sizeof text, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", u[0], u[1], u[2],
                  u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14],
                  asBankId ? (u[15] & 0xfe) : u[15]);
    return text;
}

Hd1Multisamples hd1PlayedMultisamples(const uint8_t* record, size_t recordSize) {
    constexpr size_t kOscillatorModeOffset = 2558;
    constexpr size_t kZoneOffsets[2] = {2774, 3240};  // OSC1, OSC2
    constexpr size_t kZoneStride = 22;
    constexpr int kZonesPerOscillator = 8;
    constexpr int kModeSingle = 0, kModeDouble = 1;
    constexpr int kMsTypeMultisample = 1;

    Hd1Multisamples result;
    if (kZoneOffsets[1] + kZonesPerOscillator * kZoneStride > recordSize) return result;
    result.oscillatorMode = record[kOscillatorModeOffset] & 0x07;
    int oscillators = result.oscillatorMode == kModeSingle ? 1 : result.oscillatorMode == kModeDouble ? 2 : 0;
    for (int osc = 0; osc < oscillators; ++osc) {
        for (int z = 0; z < kZonesPerOscillator; ++z) {
            const uint8_t* zone = record + kZoneOffsets[osc] + z * kZoneStride;
            if ((zone[0] & 0x03) != kMsTypeMultisample) continue;
            PlayedMultisample ms;
            ms.oscillator = osc;
            ms.zone = z;
            ms.kind = classifyMultisampleBankUuid(zone + 1);
            std::copy(zone + 1, zone + 17, ms.uuid);
            ms.stereo = (zone[16] & 0x01) != 0;
            if (ms.kind == MultisampleBankKind::Rom || ms.kind == MultisampleBankKind::OldRam ||
                ms.kind == MultisampleBankKind::Exs) {
                ms.legacyBank = zone[16] >> 1;
            }
            ms.msNumber = zone[18] | (zone[19] << 8);
            result.zones.push_back(ms);
        }
    }
    return result;
}

const std::vector<KnownKorgSampleBank>& knownKorgSampleBanks() {
    // "EXs272 KApro Showcase.KSC" (Korg, KRONOS 2 2015 extras):
    // `#>uuid:fb8e96d4-...`; Korg's PRELOAD_EXs272.KSC (also a name list,
    // only `#>` lines) has the same ID.
    static const std::vector<KnownKorgSampleBank> banks = {
        {"fb8e96d4-cef2-4d42-a1df-4c2537cf0cb6", 272, "KApro Showcase"},
    };
    return banks;
}

const KnownKorgSampleBank* findKnownKorgSampleBank(const uint8_t* uuid16) {
    const std::string id = formatSampleBankUuid(uuid16, /*asBankId=*/true);
    for (const auto& bank : knownKorgSampleBanks())
        if (id == bank.bankId) return &bank;
    return nullptr;
}

void SampleBankCollector::addHd1Program(const uint8_t* record, size_t size) {
    const std::string programName = decodeProgramFields(record, size, 0, 0).name;
    std::set<std::string> banksHere;
    bool userBankHere = false;
    for (const auto& ms : hd1PlayedMultisamples(record, size).zones) {
        if (ms.kind == MultisampleBankKind::Invalid) continue;
        const std::string id = formatSampleBankUuid(ms.uuid, /*asBankId=*/true);
        auto& bank = banks_[id];
        if (bank.bankId.empty()) {
            bank.bankId = id;
            bank.kind = ms.kind;
            bank.legacyBank = ms.legacyBank;
            if (ms.kind == MultisampleBankKind::Exs) bank.exs = ms.legacyBank - 1;  // legacy bank 2 = EXs1 (§5.8)
            if (const auto* known = ms.kind == MultisampleBankKind::Generated ? findKnownKorgSampleBank(ms.uuid) : nullptr) {
                bank.exs = known->exs;
                bank.name = known->name;
            }
        }
        auto& use = bank.uses[ms.msNumber];
        use.stereo = use.stereo || ms.stereo;
        use.programNames.insert(programName);
        if (banksHere.insert(id).second) ++bank.programs;
        userBankHere = userBankHere || bank.isUserBank();
    }
    if (userBankHere) ++userBankPrograms_;
}

std::vector<SampleBankUse> SampleBankCollector::banks() const {
    std::vector<SampleBankUse> result;
    for (const auto& [id, bank] : banks_) result.push_back(bank);
    // ROM, Old RAM, EXs by number, user banks by ID (the map's order).
    const auto rank = [](const SampleBankUse& b) {
        if (b.kind == MultisampleBankKind::Rom) return 0;
        if (b.kind == MultisampleBankKind::OldRam) return 1;
        return b.exs > 0 ? 2 : 3;
    };
    std::stable_sort(result.begin(), result.end(), [&](const SampleBankUse& a, const SampleBankUse& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        return rank(a) == 2 && a.exs < b.exs;
    });
    return result;
}

SampleBankCollector collectSampleBanks(const PcgFile& pcg) {
    SampleBankCollector collector;
    for (const auto& program : pcg.programs()) {
        if (program.bankType != ProgramBankType::Hd1 || looksLikeEmptyProgramName(program.name)) continue;
        if (const auto bytes = pcg.programRecordBytes(program.bank, program.number))
            collector.addHd1Program(bytes->data(), bytes->size());
    }
    return collector;
}

Hd1SampleSources hd1PlayedSampleSources(const uint8_t* record, size_t recordSize) {
    Hd1SampleSources sources;
    for (const auto& ms : hd1PlayedMultisamples(record, recordSize).zones) {
        switch (ms.kind) {
            case MultisampleBankKind::Generated:
                (findKnownKorgSampleBank(ms.uuid) ? sources.exs : sources.user) = true;
                break;
            case MultisampleBankKind::OldRam: sources.user = true; break;
            case MultisampleBankKind::Exs: sources.exs = true; break;
            default: break;
        }
    }
    return sources;
}

ProgramInfo decodeProgramInfo(const uint8_t* record, size_t recordSize, int bank, int number, ProgramBankType bankType) {
    ProgramFields fields = decodeProgramFields(record, recordSize, bank, number);
    ProgramInfo info;
    info.bank = fields.bank;
    info.number = fields.number;
    info.name = fields.name;
    info.contentHash = hashProgramRecord(record, recordSize);
    info.bankType = bankType;
    info.exiAlgorithmType = fields.exiAlgorithmType;
    if (bankType == ProgramBankType::Hd1) {
        const Hd1SampleSources sources = hd1PlayedSampleSources(record, recordSize);
        info.usesUserSamples = sources.user;
        info.usesExsSamples = sources.exs;
    }
    info.karmaGe = decodeKarmaGeNumber(record, recordSize, 0);
    return info;
}

// Expected per-record stride for each bank type. CORRECTED 2026-08-13
// (docs/content/format/index.md §5.5): this used to claim EXi records are
// 3706 bytes (docs/external/README.md's Synthify-Kronos-PCG-File-
// Structures.xlsx) -- that figure was never actually checked against real
// bytes. Confirmed directly against two independent real backup files
// (programBankInfo() over both): every one of the 20 PRG1 sub-banks, HD-1
// or EXi alike, uses 4960-byte records -- also exactly what Korg's own
// Prog_EXi_Common.txt independently states ("EXi Program Size: 4960
// byte"), a third, unrelated confirmation. Used only as a cross-check
// against the chunk tag, never as the primary signal -- this project's
// parser always reads the real per-bank value from the file (see
// PcgFile.cpp) rather than hardcoding either number as authoritative, so a
// genuine future stride difference would still be caught, not masked.
constexpr uint32_t kHd1ProgramRecordSize = 4960;
constexpr uint32_t kExiProgramRecordSize = 4960;

ProgramBankTypeResult classifyProgramBankType(const std::string& chunkTag, uint32_t bytesPerRecord) {
    ProgramBankTypeResult result;
    result.type = (chunkTag == "MBK1") ? ProgramBankType::Exi : ProgramBankType::Hd1;
    uint32_t expected = (result.type == ProgramBankType::Exi) ? kExiProgramRecordSize : kHd1ProgramRecordSize;
    result.tagMatchesStride = (bytesPerRecord == expected);
    return result;
}

}  // namespace kronos
