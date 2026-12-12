#pragma once

// A small synthetic .PCG, byte-for-byte in the confirmed chunk/record layout
// (docs/content/format/index.md), plus the helpers that build it -- real
// .PCG files are large and .gitignore'd, so tests build their own. Used by
// pcg_file_test (C++ PcgFile tests) and bridge_contract_runner (the same
// file, opened through the real EditorBridge from JS). Each function's own
// comment in SyntheticPcg.cpp says exactly what it writes.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace synthetic_pcg {

// Combi Timbre references: first Timbre's offset in a CBK1 record, and the
// stride between Timbres (docs/content/format/index.md).
constexpr size_t kTimbreBaseOffset = 4802;
constexpr size_t kTimbreStride = 188;

void pushU32BE(std::vector<uint8_t>& v, uint32_t x);
void pushZeros(std::vector<uint8_t>& v, size_t n);
void pushNameRecord(std::vector<uint8_t>& v, const std::string& name, size_t totalSize);
std::vector<uint8_t> makeCbkCombiRecord(const std::string& name, size_t totalSize);
void appendChunk(std::vector<uint8_t>& out, const char* tag, const std::vector<uint8_t>& content);
std::vector<uint8_t> makeSbkSongRecord(bool isProgram, int bank, int number, int colorField1based, int holdTime,
                                       int volume, int fontSizeValue, int transpose, int garbageLow4,
                                       const std::string& comment);

// The whole file: Set Lists "Test Setlist" (songs "Song Zero", "Song One")
// and "Gig Setlist" ("Old Song"); Program banks 0 (PBK1, 5 records: a
// byte-identical "Test Program A" pair, "Unique Program", 2 empty) and 1
// (MBK1, "Bank1 Program0"/"Bank1 Program1"); one Combi "Test Combi".
std::vector<uint8_t> buildSyntheticPcgFile();

}  // namespace synthetic_pcg
