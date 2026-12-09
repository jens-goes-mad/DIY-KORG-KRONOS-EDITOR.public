#include "ProgramDecoder.h"

#include "KarmaDecoder.h"

#include <algorithm>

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

// Same FNV-1a as hashProgramRecord(), skipping the bytes whose value depends
// on WHERE a Program sits rather than on the sound: bytes 2688-2689, "Drum
// Track > Program Number/Bank" (Prog_HD-1.txt / Prog_EXi_Common.txt), a
// REFERENCE to another Program slot, which differs whenever two instruments
// lay their Programs out differently. Checked 2026-12-09 in the true record
// frame (STATE.md #131), K1_20260418.PCG vs K3/INIT.PCG: of 1,713 same-name
// pairs at different slots, 1,257 differ in exactly these two bytes and
// nothing else. (Until then this also skipped "header bytes 0-3", which were
// the PREVIOUS record's last 4 bytes read 4 bytes early.)
// `ignoreName` additionally skips the 24-byte name field (bytes 0..23).
namespace {
bool isComparedProgramByte(size_t i, bool ignoreName) {
    constexpr size_t kDrumTrackRefOffset = 2688;  // 2 bytes: Program Number, Program Bank
    if (i == kDrumTrackRefOffset || i == kDrumTrackRefOffset + 1) return false;
    if (ignoreName && i >= kNameOffset && i < kNameOffset + kNameLength) return false;
    return true;
}
}  // namespace

uint64_t hashProgramRecordForComparison(const uint8_t* record, size_t recordSize, bool ignoreName) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < recordSize; ++i) {
        if (!isComparedProgramByte(i, ignoreName)) continue;
        hash ^= record[i];
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

bool programRecordsMatchForComparison(const uint8_t* a, const uint8_t* b, size_t recordSize, bool ignoreName) {
    for (size_t i = 0; i < recordSize; ++i)
        if (isComparedProgramByte(i, ignoreName) && a[i] != b[i]) return false;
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

Hd1SampleSources hd1PlayedSampleSources(const uint8_t* record, size_t recordSize) {
    Hd1SampleSources sources;
    for (const auto& ms : hd1PlayedMultisamples(record, recordSize).zones) {
        switch (ms.kind) {
            case MultisampleBankKind::Generated:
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
