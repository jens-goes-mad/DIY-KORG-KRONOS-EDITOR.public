#include "EditorBridge.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "choc/text/choc_JSON.h"

#include "kronos/CombiDecoder.h"
#include "kronos/ProgramDecoder.h"
#include "platform/NativeFileDialog.h"
#include "platform/OpenInBrowser.h"

#ifdef EDITOR_EMBED_RESOURCES
#include "generated/EmbeddedResources.h"
#endif

namespace {

// Reads a small resource file straight into memory -- same read-the-whole-
// file-at-once shape as PcgFile::load(), just for the couple-KB Init
// Program templates rather than a whole .PCG. Returns an empty vector if
// the file can't be found; callers distinguish "empty" from "a real empty
// file" by checking size against the destination bank's own record size
// anyway (see PcgFile::resolveDuplicates()'s validation), so no separate
// ok/error signal is needed here.
//
// Release build: served from the binary's own embedded table (see
// EDITOR_EMBED_RESOURCES in CMakeLists.txt) -- EDITOR_RESOURCES_DIR is a
// compile-time absolute path into wherever the source checkout was BUILT,
// meaningless once the binary is handed to someone else. Debug build: read
// live off disk instead, same reasoning as loadFrontendResource() in
// main.cpp.
std::vector<uint8_t> readResourceFile(const std::string& relativePath) {
#ifdef EDITOR_EMBED_RESOURCES
    const std::string embeddedPath = "/" + relativePath;
    for (const auto& file : editor_embedded_resources::getEmbeddedFiles()) {
        if (embeddedPath == file.path) return std::vector<uint8_t>(file.data, file.data + file.size);
    }
    return {};
#else
    std::ifstream file(std::string(EDITOR_RESOURCES_DIR) + "/" + relativePath, std::ios::binary);
    if (!file) return {};
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
#endif
}

// --- Strict argument readers (EditorBridge::ArgumentError's doc comment) ---
//
// A missing argument or null ("not given": JS undefined/NaN/Infinity arrive
// as null) yields the reader's fallback, exactly as before 2026-12-12. A
// PRESENT value must have the right type and range, or the reader throws
// ArgumentError naming the argument and what it got -- nothing is coerced.
using ArgumentError = EditorBridge::ArgumentError;

// At most ~60 characters of the offending value's JSON, for error messages.
std::string shortJson(const choc::value::ValueView& value) {
    auto text = choc::json::toString(value);
    if (text.size() > 60) text = text.substr(0, 57) + "...";
    return text;
}

std::string argumentName(size_t index) { return "argument " + std::to_string(index + 1); }

bool isGiven(const choc::value::ValueView& value) { return !value.isVoid(); }

bool hasArg(const choc::value::ValueView& args, size_t index) {
    return args.isArray() && args.size() > index && isGiven(args[static_cast<uint32_t>(index)]);
}

// An integral JS number within [min, max]; anything else throws.
int integerValue(const choc::value::ValueView& value, const std::string& what, double min = INT_MIN,
                 double max = INT_MAX) {
    if (value.isInt32() || value.isInt64() || value.isFloat32() || value.isFloat64()) {
        const double d = value.getWithDefault<double>(0);
        if (std::isfinite(d) && d == std::trunc(d) && d >= min && d <= max) return static_cast<int>(d);
    }
    const bool intRange = min == INT_MIN && max == INT_MAX;
    throw ArgumentError(what + ": expected an integer" +
                        (intRange ? std::string() : " " + std::to_string(static_cast<long long>(min)) + ".." +
                                                        std::to_string(static_cast<long long>(max))) +
                        ", got " + shortJson(value));
}

std::string stringArg(const choc::value::ValueView& args, size_t index) {
    if (!hasArg(args, index)) return {};
    const auto value = args[static_cast<uint32_t>(index)];
    if (!value.isString()) throw ArgumentError(argumentName(index) + ": expected a string, got " + shortJson(value));
    return std::string(value.getString());
}

int intArg(const choc::value::ValueView& args, size_t index, int fallback = -1) {
    if (!hasArg(args, index)) return fallback;
    return integerValue(args[static_cast<uint32_t>(index)], argumentName(index));
}

bool boolArg(const choc::value::ValueView& args, size_t index, bool fallback = false) {
    if (!hasArg(args, index)) return fallback;
    const auto value = args[static_cast<uint32_t>(index)];
    if (!value.isBool()) throw ArgumentError(argumentName(index) + ": expected true/false, got " + shortJson(value));
    return value.getBool();
}

// A JS array (the argument itself must be one when given); empty if not given.
choc::value::ValueView arrayArg(const choc::value::ValueView& args, size_t index, const char* expected) {
    if (!hasArg(args, index)) return {};
    const auto value = args[static_cast<uint32_t>(index)];
    if (!value.isArray()) throw ArgumentError(argumentName(index) + ": expected " + expected + ", got " + shortJson(value));
    return value;
}

// Reads args[index] as a JS array of bytes (e.g. a raw record) into a
// std::vector<uint8_t>: every element an integer 0..255. Empty if not
// given -- callers (putSongRecordBytes/...) treat an unexpected size as a
// validation failure, same as any other bad input. A typed array arrives
// as a JSON object, not an array, and is refused: callers Array.from() it.
std::vector<uint8_t> bytesArg(const choc::value::ValueView& args, size_t index) {
    std::vector<uint8_t> result;
    const auto arr = arrayArg(args, index, "an array of bytes");
    if (!arr.isArray()) return result;
    result.reserve(arr.size());
    for (uint32_t i = 0; i < arr.size(); ++i) {
        result.push_back(static_cast<uint8_t>(
            integerValue(arr[i], argumentName(index) + ", byte " + std::to_string(i), 0, 255)));
    }
    return result;
}

// A required integer member of one object inside an array argument.
int memberInt(const choc::value::ValueView& element, const char* member, const std::string& where) {
    if (!element.isObject()) throw ArgumentError(where + ": expected an object, got " + shortJson(element));
    const auto value = element[member];
    if (!isGiven(value)) throw ArgumentError(where + "." + member + ": missing");
    return integerValue(value, where + "." + member);
}

// Reads args[index] as a JS array of {srcBank, srcNumber, dstBank, dstNumber?}
// objects (the user's chosen destination bank -- and, optionally, exact free
// slot -- per unresolved Program, gathered by the cross-dataset Combi copy
// panel) into std::vector<kronos::PcgFile::ProgramPlacement>. `dstNumber`
// defaults to -1 (ProgramPlacement's own "let apply() pick the first free
// slot" sentinel) when omitted, so older-shaped placement objects (bank
// only) still work unchanged. Empty if the argument is missing or isn't an
// array.
// A JS array of {srcBank, srcNumber, dstBank, dstNumber}. srcBank/srcNumber/
// dstBank are required (they used to default to 0 -- a placement missing its
// bank silently meant bank 0); `what` names the argument in errors. Not
// given (void) = no placements.
std::vector<kronos::PcgFile::ProgramPlacement> placementsFromArray(const choc::value::ValueView& arr,
                                                                   const std::string& what = "placements") {
    std::vector<kronos::PcgFile::ProgramPlacement> result;
    if (!isGiven(arr)) return result;
    if (!arr.isArray()) throw ArgumentError(what + ": expected an array, got " + shortJson(arr));
    result.reserve(arr.size());
    for (uint32_t i = 0; i < arr.size(); ++i) {
        const auto element = arr[i];
        const std::string where = what + "[" + std::to_string(i) + "]";
        kronos::PcgFile::ProgramPlacement placement;
        placement.srcBank = memberInt(element, "srcBank", where);
        placement.srcNumber = memberInt(element, "srcNumber", where);
        placement.dstBank = memberInt(element, "dstBank", where);
        const auto dstNumber = element["dstNumber"];
        placement.dstNumber = isGiven(dstNumber) ? integerValue(dstNumber, where + ".dstNumber") : -1;
        result.push_back(placement);
    }
    return result;
}

std::vector<kronos::PcgFile::ProgramPlacement> placementsArg(const choc::value::ValueView& args, size_t index) {
    if (!hasArg(args, index)) return {};
    return placementsFromArray(args[static_cast<uint32_t>(index)], argumentName(index));
}

// Reads args[index] as a JS array of {bank, number} objects (the Duplicates
// panel's own resolve-picker sidebar, one entry per duplicate the user
// checked to fold into the kept copy -- see PcgFile::resolveDuplicates()'s
// own doc comment for why this became an explicit list rather than "every
// same-hash entry in the file", 2026-08-25) into
// std::vector<std::pair<int, int>>. Empty if the argument is missing or
// isn't an array -- PcgFile::resolveDuplicates()/resolveDuplicateCombis()
// then simply have nothing to do, not a crash.
std::vector<std::pair<int, int>> targetsArg(const choc::value::ValueView& args, size_t index) {
    std::vector<std::pair<int, int>> result;
    const auto arr = arrayArg(args, index, "an array of {bank, number}");
    if (!arr.isArray()) return result;
    result.reserve(arr.size());
    for (uint32_t i = 0; i < arr.size(); ++i) {
        const std::string where = argumentName(index) + "[" + std::to_string(i) + "]";
        result.emplace_back(memberInt(arr[i], "bank", where), memberInt(arr[i], "number", where));
    }
    return result;
}

// Reads args[index] as a JS array of plain numbers into std::vector<int> --
// same shape as bytesArg() above, just without the uint8_t clamp (dataset
// ids and bank indices both run well past 255). Empty if the argument is
// missing or isn't an array.
std::vector<int> intArrayArg(const choc::value::ValueView& args, size_t index) {
    std::vector<int> result;
    const auto arr = arrayArg(args, index, "an array of integers");
    if (!arr.isArray()) return result;
    result.reserve(arr.size());
    for (uint32_t i = 0; i < arr.size(); ++i) {
        result.push_back(integerValue(arr[i], argumentName(index) + "[" + std::to_string(i) + "]"));
    }
    return result;
}

// The last path component of `path`, tolerating either separator -- this
// app otherwise shows/stores a dataset's full path everywhere (see
// datasets.js's own comment on why), but findDuplicateProgramsAcrossDatasets()
// below needs a short per-row label distinguishing WHICH open file a cross-
// dataset match lives in, where a full path would be needless noise.
std::string basenameOf(const std::string& path) {
    const size_t pos = path.find_last_of("/\\");
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

// Bounds-checked lookup into the `[bank][number]` counts PcgFile::setlistUsageCounts()
// returns -- a bank/number beyond what any slot referenced simply has no entry, i.e. 0 uses.
int countAt(const std::vector<std::vector<int>>& counts, int bank, int number) {
    if (bank < 0 || bank >= static_cast<int>(counts.size())) return 0;
    if (number < 0 || number >= static_cast<int>(counts[bank].size())) return 0;
    return counts[bank][number];
}

// The reference counters every Program listing carries (listPrograms(),
// findDuplicatePrograms()) -- one shape, one meaning (2026-12-12; the
// duplicates used to call them setlistUsageCount/combiUsageCount*):
//   setlistReferenceCount         Set List slots playing this Program
//   combiReferenceCountAvailable  false for a bank without a confirmed Timbre code
//   combiReferenceCount           COMBIS using it (each once, see
//                                 PcgFile::combiUsageCounts()); 0 if unavailable
// `setlistCounts`/`combiCounts` are the whole-file tables, built once per call.
void setProgramReferenceCounts(choc::value::Value& v, const kronos::ProgramInfo& program,
                               const std::vector<std::vector<int>>& setlistCounts,
                               const std::vector<std::vector<int>>& combiCounts) {
    v.setMember("setlistReferenceCount", countAt(setlistCounts, program.bank, program.number));
    const bool available = kronos::isConfirmedTimbreProgramBank(program.bank);
    v.setMember("combiReferenceCountAvailable", available);
    v.setMember("combiReferenceCount", available ? countAt(combiCounts, program.bank, program.number) : 0);
}

// Deliberately no fontSizeName()/timbreStatusName()/programBankTypeName()
// here anymore (removed 2026-08-15) -- this bridge sends raw enum values
// (static_cast<int>) for FontSize/TimbreStatus/ProgramBankType now, not
// formatted display strings. Per-project convention: C++ only handles raw
// data and bulk/native-speed operations; naming/formatting for display is
// an encoder/decoder-layer (JS) responsibility. This also removed a real,
// confirmed duplicate -- fontSizeName()'s exact mapping already existed
// independently in frontend/components/kronos/setlist-editor-comment-and-
// font.js (FONT_SIZE_BY_VALUE), used for the real byte-level editable path; this
// bridge's copy was only ever feeding a REAL-ONLY summary label.
// PROGRAM_BANK_TYPE_NAMES (frontend/pane.js) and a local FONT_SIZE_NAMES
// (frontend/pane-setlist-editor.js) are the new JS-side homes for the
// other two.

choc::value::Value setlistUsagesToValue(const std::vector<kronos::SetlistUsage>& usages) {
    auto result = choc::value::createEmptyArray();
    for (const auto& usage : usages) {
        auto v = choc::value::createObject("SetlistUsage");
        v.setMember("setlistIndex", usage.setlistIndex);
        v.setMember("setlistName", usage.setlistName);
        v.setMember("songIndex", usage.songIndex);
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value combiUsagesToValue(const std::vector<kronos::CombiUsage>& usages) {
    auto result = choc::value::createEmptyArray();
    for (const auto& usage : usages) {
        auto v = choc::value::createObject("CombiUsage");
        v.setMember("bank", usage.bank);
        v.setMember("number", usage.number);
        v.setMember("name", usage.name);
        v.setMember("active", usage.active);
        result.addArrayElement(v);
    }
    return result;
}

}  // namespace

choc::value::Value EditorBridge::makeOk() {
    auto v = choc::value::createObject("Result");
    v.setMember("ok", true);
    return v;
}

choc::value::Value EditorBridge::makeError(const std::string& error) {
    auto v = choc::value::createObject("Result");
    v.setMember("ok", false);
    v.setMember("error", error);
    return v;
}

// The user closing the dialog without picking a file is expected, everyday
// behavior, not an error -- callers (openFileDialog()) shouldn't log or
// display it as one. `datasetId` stays absent so the frontend's existing
// `if (!result.ok)` error-handling path is never triggered by it.
choc::value::Value EditorBridge::makeCancelled() {
    auto v = choc::value::createObject("Result");
    v.setMember("ok", true);
    v.setMember("cancelled", true);
    return v;
}

choc::value::Value EditorBridge::songToValue(const kronos::Song& song) {
    auto v = choc::value::createObject("SongEntry");
    v.setMember("index", song.index);
    v.setMember("label", song.name);
    // From SBK1 -- see docs/content/format/index.md §4.3-4.4 for how these were decoded.
    v.setMember("paramsFound", song.params.found);
    v.setMember("isProgram", song.params.isProgram);
    v.setMember("bank", song.params.bank);  // -1 for an indexless Program bank code (e.g. GM) -- see SlotParams
    v.setMember("rawBankCode", song.params.rawBankCode);
    v.setMember("bankName", kronos::timbreBankName(song.params.rawBankCode));
    v.setMember("number", song.params.number);
    v.setMember("color", song.params.color);
    v.setMember("holdTime", song.params.holdTime);
    v.setMember("volume", song.params.volume);
    v.setMember("fontSize", static_cast<int>(song.params.fontSize));
    v.setMember("transpose", song.params.transpose);
    v.setMember("comment", song.comment);
    // The actual Combi's own name (cross-referenced from CMB1/CBK1) --
    // empty for Programs (not implemented yet) or if not found.
    v.setMember("instrumentName", song.instrumentName);
    return v;
}

choc::value::Value EditorBridge::programToValue(const kronos::ProgramInfo& program) {
    auto v = choc::value::createObject("ProgramInfo");
    v.setMember("bank", program.bank);
    v.setMember("number", program.number);
    v.setMember("name", program.name);
    // "HD-1"/"EXi" -- see ProgramBankType's doc comment in PcgFile.h. Not
    // yet cross-checked against a real backup's actual bytes, see
    // docs/external/README.md's caveat before trusting this in the UI.
    v.setMember("bankType", static_cast<int>(program.bankType));
    // Raw 0-9 value only -- see ProgramInfo::exiAlgorithmType's doc comment.
    // Only meaningful when bankType is Exi; the JS layer decides the actual
    // engine name and whether to show it at all, same "C++ decodes, JS
    // presents" split as every other formatted field in this bridge.
    v.setMember("exiAlgorithmType", program.exiAlgorithmType);
    // See ProgramInfo::usesUserSamples/usesExsSamples -- drive the
    // frontend's sample (waveform) icon.
    v.setMember("usesUserSamples", program.usesUserSamples);
    v.setMember("usesExsSamples", program.usesExsSamples);
    // GE Number only -- pane.js's formatKarmaGe() names it.
    v.setMember("karmaGe", program.karmaGe);
    return v;
}

choc::value::Value EditorBridge::bytesToValue(const std::vector<uint8_t>& bytes) {
    return choc::value::createArray(static_cast<uint32_t>(bytes.size()),
                                     [&](uint32_t i) { return static_cast<int32_t>(bytes[i]); });
}

choc::value::Value EditorBridge::combiToValue(const kronos::CombiInfo& combi) {
    auto v = choc::value::createObject("CombiInfo");
    v.setMember("bank", combi.bank);
    v.setMember("number", combi.number);
    v.setMember("name", combi.name);
    // Each Timbre's raw Program reference (see docs/content/format/index.md's "Combi
    // Timbre references" section) -- bankName is "" when this raw code
    // hasn't been identified yet, non-empty for a raw code confirmed by
    // name but with NO PBK1 file-order index (kronos::timbreBankName()'s
    // own doc comment -- e.g. GM, permanently indexless), and "" again for
    // a code that DOES have a confirmed index: for that last case,
    // pane-combi-editor.js's formatTimbreRef() derives the name from
    // programBank (below)/PROGRAM_BANK_NAMES itself rather than reading it
    // from here, so there's exactly one place that name is spelled out. "" from
    // the first case falls back to showing the numeric code honestly
    // instead of a guessed name.
    auto timbres = choc::value::createEmptyArray();
    for (const auto& t : combi.timbres) {
        auto tv = choc::value::createObject("TimbreRef");
        tv.setMember("number", t.number);
        tv.setMember("rawBankCode", t.rawBankCode);
        tv.setMember("bankName", kronos::timbreBankName(t.rawBankCode));
        // PBK1 Program bank index this Timbre refers to, -1 if unconfirmed --
        // see kronos::programBankForConfirmedTimbreCode().
        tv.setMember("programBank", kronos::programBankForConfirmedTimbreCode(t.rawBankCode));
        tv.setMember("isDefault", t.isDefault);
        // Off does NOT imply isDefault -- a Timbre can hold a real,
        // non-zero Program reference while switched off (see TimbreRef's
        // doc comment in PcgFile.h). Exposed separately so the UI can show
        // "referenced but inactive" rather than conflating the two.
        tv.setMember("status", static_cast<int>(t.status));
        // 0-127, -1 if unreadable -- with status, drives the Combi table's
        // "(vol 0)" marker (pane-combi-editor.js's isTimbreVolumeZero()).
        tv.setMember("volume", t.volume);
        // Raw 0-16 (16 = Global), -1 if unreadable -- the JS side formats it
        // (pane-combi-editor.js's formatTimbreChannel()).
        tv.setMember("midiChannel", t.midiChannel);
        timbres.addArrayElement(tv);
    }
    v.setMember("timbres", timbres);
    // KARMA Modules A-D: GE Number + Run -- pane.js's formatKarmaGe() names it.
    auto karmaModules = choc::value::createEmptyArray();
    for (const auto& m : combi.karmaModules) {
        auto mv = choc::value::createObject("KarmaModule");
        mv.setMember("ge", m.ge);
        mv.setMember("run", m.run);
        karmaModules.addArrayElement(mv);
    }
    v.setMember("karmaModules", karmaModules);
    return v;
}

kronos::Setlist* EditorBridge::setlistOf(int datasetId, int setlistIndex) {
    auto it = m_datasets.find(datasetId);
    if (it == m_datasets.end()) return nullptr;
    auto& setlists = it->second.file.setlists();
    if (setlistIndex < 0 || setlistIndex >= static_cast<int>(setlists.size())) return nullptr;
    return &setlists[static_cast<size_t>(setlistIndex)];
}

kronos::PcgFile* EditorBridge::fileOf(int datasetId) {
    auto it = m_datasets.find(datasetId);
    if (it == m_datasets.end()) return nullptr;
    return &it->second.file;
}

choc::value::Value EditorBridge::datasetResultValue(int datasetId, const Dataset& dataset) {
    auto result = makeOk();
    result.setMember("datasetId", datasetId);
    result.setMember("displayName", dataset.displayName);
    result.setMember("setlistCount", static_cast<int>(dataset.file.setlists().size()));
    result.setMember("dirty", dataset.file.isDirty());
    result.setMember("editCount", static_cast<int64_t>(dataset.file.editCount()));
    return result;
}

choc::value::Value EditorBridge::finishOpen(Dataset dataset) {
    const int datasetId = m_nextDatasetId++;
    auto result = datasetResultValue(datasetId, dataset);  // read before the move below
    m_datasets[datasetId] = std::move(dataset);
    notifyDatasetsChanged();
    return result;
}

choc::value::Value EditorBridge::openFileAtPath(const std::string& path) {
    // Don't load the same file twice -- if a dataset opened from this exact
    // path is already loaded, just return its existing info (with
    // alreadyOpen:true) so the frontend shows/selects it instead of
    // duplicating it in memory. Only meaningful now that every open path
    // goes through a real filesystem path (openFileDialog()); drag-and-drop
    // never had one to compare.
    for (const auto& [datasetId, dataset] : m_datasets) {
        if (dataset.displayName == path) {
            auto result = datasetResultValue(datasetId, dataset);
            result.setMember("alreadyOpen", true);
            return result;
        }
    }

    Dataset dataset;
    dataset.displayName = path;
    std::string error;
    if (!dataset.file.load(path, error)) return makeError(error);

    return finishOpen(std::move(dataset));
}

choc::value::Value EditorBridge::openFile(const choc::value::ValueView& args) {
    const std::string path = stringArg(args, 0);
    if (path.empty()) return makeError("openFile requires a file path");
    return openFileAtPath(path);
}

choc::value::Value EditorBridge::openFileDialog(const choc::value::ValueView&) {
    if (!kronos::isNativeFileDialogSupported()) {
        return makeError("Native file dialogs aren't supported on this platform yet.");
    }
    auto path = kronos::showOpenFileDialog("Open a Korg Kronos .PCG/.SNG backup");
    if (!path) return makeCancelled();
    return openFileAtPath(*path);
}

choc::value::Value EditorBridge::listDatasets(const choc::value::ValueView&) {
    auto result = choc::value::createEmptyArray();
    for (const auto& [datasetId, dataset] : m_datasets) {
        auto v = choc::value::createObject("Dataset");
        v.setMember("datasetId", datasetId);
        v.setMember("displayName", dataset.displayName);
        v.setMember("setlistCount", static_cast<int>(dataset.file.setlists().size()));
        v.setMember("dirty", dataset.file.isDirty());
        v.setMember("editCount", static_cast<int64_t>(dataset.file.editCount()));  // see PcgFile::editCount()
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::closeDataset(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    if (m_datasets.erase(datasetId) > 0) notifyDatasetsChanged();
    return makeOk();
}

void EditorBridge::closeAllDatasets() {
    m_datasets.clear();
    m_nextDatasetId = 1;
}

void EditorBridge::addDatasetsChangedListener(const void* key, DatasetsChangedListener listener) {
    m_datasetsChangedListeners.push_back({key, std::move(listener)});
}

// See this method's own doc comment in EditorBridge.h -- fixes a real crash
// (a closed window's listener, still registered, dereferencing its own
// now-destroyed WebView* on the next dataset change).
void EditorBridge::removeDatasetsChangedListener(const void* key) {
    m_datasetsChangedListeners.erase(
        std::remove_if(m_datasetsChangedListeners.begin(), m_datasetsChangedListeners.end(),
                        [key](const auto& entry) { return entry.first == key; }),
        m_datasetsChangedListeners.end());
}

void EditorBridge::notifyDatasetsChanged() {
    // Copy first -- a listener could plausibly close its own window (and so
    // call removeDatasetsChangedListener()) while being invoked; iterating a
    // snapshot rather than the live vector keeps that safe.
    auto listeners = m_datasetsChangedListeners;
    for (const auto& [key, listener] : listeners) listener();
}

choc::value::Value EditorBridge::isDatasetDirty(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto it = m_datasets.find(datasetId);
    if (it == m_datasets.end()) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = makeOk();
    result.setMember("dirty", it->second.file.isDirty());
    return result;
}

bool EditorBridge::anyDatasetDirty() const {
    for (const auto& [id, dataset] : m_datasets) {
        if (dataset.file.isDirty()) return true;
    }
    return false;
}

choc::value::Value EditorBridge::listSetlists(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto it = m_datasets.find(datasetId);
    if (it == m_datasets.end()) return choc::value::createEmptyArray();

    auto result = choc::value::createEmptyArray();
    for (const auto& setlist : it->second.file.setlists()) {
        auto v = choc::value::createObject("Setlist");
        v.setMember("index", setlist.index);
        v.setMember("name", setlist.name.empty() ? "(unnamed)" : setlist.name);
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::getEntries(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);

    const auto* setlist = setlistOf(datasetId, setlistIndex);
    const auto* file = fileOf(datasetId);
    if (setlist == nullptr || file == nullptr) return choc::value::createEmptyArray();

    auto result = choc::value::createEmptyArray();
    for (const auto& song : setlist->songs) {
        auto v = songToValue(song);
        // Read off the referenced Program itself (PcgFile::findProgram()),
        // at request time, so it always reflects that slot's current
        // content -- see ProgramInfo::usesUserSamples/usesExsSamples.
        const kronos::ProgramInfo* program =
            song.params.found && song.params.isProgram ? file->findProgram(song.params.bank, song.params.number) : nullptr;
        v.setMember("usesUserSamples", program != nullptr && program->usesUserSamples);
        v.setMember("usesExsSamples", program != nullptr && program->usesExsSamples);
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::copyEntry(const choc::value::ValueView& args) {
    const int srcDatasetId = intArg(args, 0);
    const int srcSetlistIndex = intArg(args, 1);
    const int srcIndex = intArg(args, 2);
    const int dstDatasetId = intArg(args, 3);
    const int dstSetlistIndex = intArg(args, 4);
    const int dstIndex = intArg(args, 5);

    auto* srcSetlist = setlistOf(srcDatasetId, srcSetlistIndex);
    auto* dstSetlist = setlistOf(dstDatasetId, dstSetlistIndex);
    if (srcSetlist == nullptr || dstSetlist == nullptr) {
        return makeError("Source or destination Set List not loaded");
    }

    const int srcCount = static_cast<int>(srcSetlist->songs.size());
    const int dstCount = static_cast<int>(dstSetlist->songs.size());
    if (srcIndex < 0 || srcIndex >= srcCount || dstIndex < 0 || dstIndex >= dstCount) {
        return makeError("Entry index out of range");
    }

    const int dstOriginalIndex = dstSetlist->songs[dstIndex].index;
    kronos::Song copied = srcSetlist->songs[srcIndex];
    copied.index = dstOriginalIndex;  // keep destination slot's position, only its content changes
    dstSetlist->songs[dstIndex] = std::move(copied);
    return makeOk();
}

choc::value::Value EditorBridge::getSongRecordBytes(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);
    const int songIndex = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto bytes = file->songRecordBytes(setlistIndex, songIndex);
    if (!bytes.has_value()) return makeError("No SBK1 record for that Set List slot");

    auto result = makeOk();
    result.setMember("bytes", bytesToValue(*bytes));
    return result;
}

choc::value::Value EditorBridge::putSongRecordBytes(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);
    const int songIndex = intArg(args, 2);
    const std::vector<uint8_t> bytes = bytesArg(args, 3);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (!file->putSongRecordBytes(setlistIndex, songIndex, bytes)) {
        return makeError("Couldn't write that Set List slot's record (wrong size, or index out of range)");
    }
    return makeOk();
}

choc::value::Value EditorBridge::getNameRecordBytes(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);
    const int songIndex = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto bytes = file->nameRecordBytes(setlistIndex, songIndex);
    if (!bytes.has_value()) return makeError("No SDB1 record for that Set List slot");

    auto result = makeOk();
    result.setMember("bytes", bytesToValue(*bytes));
    return result;
}

choc::value::Value EditorBridge::putNameRecordBytes(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);
    const int songIndex = intArg(args, 2);
    const std::vector<uint8_t> bytes = bytesArg(args, 3);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (!file->putNameRecordBytes(setlistIndex, songIndex, bytes)) {
        return makeError("Couldn't write that Set List slot's name record (wrong size, or index out of range)");
    }
    return makeOk();
}

choc::value::Value EditorBridge::getProgramRecordBytes(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int number = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto bytes = file->programRecordBytes(bank, number);
    if (!bytes.has_value()) return makeError("No Program record at that bank/number");

    auto result = makeOk();
    result.setMember("bytes", bytesToValue(*bytes));
    return result;
}

choc::value::Value EditorBridge::putProgramRecordBytes(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int number = intArg(args, 2);
    const std::vector<uint8_t> bytes = bytesArg(args, 3);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (!file->putProgramRecordBytes(bank, number, bytes)) {
        return makeError("Couldn't write that Program record (wrong size, or bank/number out of range)");
    }
    return makeOk();
}

void EditorBridge::lockProgramRecord(int datasetId, int bank, int number) {
    m_lockedProgramRecords.insert({datasetId, bank, number});
}

void EditorBridge::unlockProgramRecord(int datasetId, int bank, int number) {
    m_lockedProgramRecords.erase({datasetId, bank, number});
}

bool EditorBridge::isProgramRecordLocked(int datasetId, int bank, int number) const {
    return m_lockedProgramRecords.count({datasetId, bank, number}) > 0;
}

std::optional<std::vector<uint8_t>> EditorBridge::getProgramRecordBytesRaw(int datasetId, int bank, int number) {
    auto* file = fileOf(datasetId);
    if (file == nullptr) return std::nullopt;
    return file->programRecordBytes(bank, number);
}

bool EditorBridge::putProgramRecordBytesRaw(int datasetId, int bank, int number, const std::vector<uint8_t>& bytes) {
    auto* file = fileOf(datasetId);
    if (file == nullptr) return false;
    return file->putProgramRecordBytes(bank, number, bytes);
}

choc::value::Value EditorBridge::reorderSongEntry(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);
    const int fromIndex = intArg(args, 2);
    const int toIndex = intArg(args, 3);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (!file->reorderSong(setlistIndex, fromIndex, toIndex)) {
        return makeError("Couldn't reorder that Set List slot (index out of range, or no SBK1/SDB1 data)");
    }
    return makeOk();
}

choc::value::Value EditorBridge::copySetlistEntries(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int srcSetlistIndex = intArg(args, 1);
    const int dstSetlistIndex = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    // Optional 4th argument: only these slot indices (each to the same index).
    const bool someSlots = args.isArray() && args.size() > 3 && args[3].isArray();
    const auto slots = intArrayArg(args, 3);
    if (!file->copySetlist(srcSetlistIndex, dstSetlistIndex, someSlots ? &slots : nullptr)) {
        return makeError("Couldn't copy that Set List (index out of range)");
    }
    return makeOk();
}

choc::value::Value EditorBridge::compactSetlistEntries(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    const int moved = file->compactSetlist(setlistIndex);
    if (moved < 0) return makeError("Couldn't compact that Set List (index out of range)");
    auto value = makeOk();
    value.setMember("moved", moved);
    return value;
}

choc::value::Value EditorBridge::resetSetlistEntries(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);
    const auto slots = intArrayArg(args, 2);
    const std::string name = stringArg(args, 3);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (!file->resetSetlistSlots(setlistIndex, slots, name)) {
        return makeError("Couldn't reset those Set List slots (index out of range)");
    }
    auto value = makeOk();
    value.setMember("reset", static_cast<int>(slots.size()));
    return value;
}

choc::value::Value EditorBridge::sortSetlistEntries(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int setlistIndex = intArg(args, 1);
    const bool ascending = boolArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (!file->sortSetlist(setlistIndex, ascending)) {
        return makeError("Couldn't sort that Set List (index out of range, or no SBK1/SDB1 data)");
    }
    return makeOk();
}

choc::value::Value EditorBridge::saveFileAs(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const std::string path = stringArg(args, 1);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    std::string error;
    if (!file->save(path, error)) return makeError(error);
    return makeOk();
}

choc::value::Value EditorBridge::saveFileDialog(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (!kronos::isNativeFileDialogSupported()) {
        return makeError("Native file dialogs aren't supported on this platform yet.");
    }

    // Pre-fill the dialog with the dataset's own filename (not its full
    // path -- the dialog's own starting directory covers that part), so
    // "Save As..." defaults to overwriting the file this dataset was
    // opened from unless the user picks somewhere else.
    std::string suggestedName;
    auto it = m_datasets.find(datasetId);
    if (it != m_datasets.end()) {
        const std::string& displayName = it->second.displayName;
        auto slash = displayName.find_last_of("/\\");
        suggestedName = slash == std::string::npos ? displayName : displayName.substr(slash + 1);
    }

    auto path = kronos::showSaveFileDialog("Save Korg Kronos .PCG/.SNG backup as", suggestedName);
    if (!path) return makeCancelled();

    std::string error;
    if (!file->save(*path, error)) return makeError(error);

    auto result = makeOk();
    result.setMember("path", *path);
    return result;
}

choc::value::Value EditorBridge::openHtmlInBrowser(const choc::value::ValueView& args) {
    if (!kronos::isOpenInBrowserSupported()) {
        return makeError("Opening the export in a browser isn't supported on this platform yet.");
    }

    std::string fileName;
    for (char c : stringArg(args, 0)) {
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                          c == '_' || c == '.';
        fileName += safe ? c : '_';
    }
    while (!fileName.empty() && fileName.front() == '.') fileName.erase(0, 1);  // no ".." or hidden files
    if (fileName.empty()) fileName = "export";
    if (fileName.size() < 5 || fileName.compare(fileName.size() - 5, 5, ".html") != 0) fileName += ".html";

    std::error_code ec;
    const auto dir = std::filesystem::temp_directory_path(ec) / "kronos-editor-print";
    if (ec) return makeError("No temporary folder available: " + ec.message());
    std::filesystem::create_directories(dir, ec);
    if (ec) return makeError("Couldn't create " + dir.string() + ": " + ec.message());

    const auto path = dir / fileName;
    {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        const std::string html = stringArg(args, 1);
        out.write(html.data(), static_cast<std::streamsize>(html.size()));
        if (!out) return makeError("Couldn't write " + path.string());
    }

    if (!kronos::openInDefaultBrowser(path.string())) return makeError("The system couldn't open " + path.string());

    auto result = makeOk();
    result.setMember("path", path.string());
    return result;
}

choc::value::Value EditorBridge::listPrograms(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto* file = fileOf(datasetId);
    if (file == nullptr) return choc::value::createEmptyArray();

    // Computed once here rather than per-row (programSetlistUsages() per
    // Program would be O(programs x songs) instead of O(songs)) -- see
    // PcgFile::setlistUsageCounts()'s doc comment.
    auto setlistCounts = file->setlistUsageCounts(/*isProgram=*/true);
    auto combiCounts = file->combiUsageCounts();

    auto result = choc::value::createEmptyArray();
    for (const auto& program : file->programs()) {
        auto v = programToValue(program);
        // Only banks where isConfirmedTimbreProgramBank() is true have a real
        // Combi count -- see PcgFile::combiUsageCounts()'s doc comment.
        setProgramReferenceCounts(v, program, setlistCounts, combiCounts);
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::listCombis(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto* file = fileOf(datasetId);
    if (file == nullptr) return choc::value::createEmptyArray();

    auto setlistCounts = file->setlistUsageCounts(/*isProgram=*/false);

    auto result = choc::value::createEmptyArray();
    for (const auto& combi : file->combis()) {
        auto v = combiToValue(combi);
        const int count = countAt(setlistCounts, combi.bank, combi.number);
        v.setMember("setlistReferenceCount", count);
        // Full usage list too (not just the count) so the UI can show Set
        // List name "badges" for combis with few enough references --
        // skip the per-row query entirely when the bulk count says zero.
        v.setMember("setlistUsages", count > 0
                                          ? setlistUsagesToValue(file->combiSetlistUsages(combi.bank, combi.number))
                                          : choc::value::createEmptyArray());
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::getProgramUsage(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int number = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = makeOk();
    result.setMember("setlistUsages", setlistUsagesToValue(file->programSetlistUsages(bank, number)));
    // Only true for banks where isConfirmedTimbreProgramBank() holds --
    // this flag is what lets the UI say "not available for this bank"
    // honestly instead of implying "zero Combi usages found".
    const bool combiAvailable = kronos::isConfirmedTimbreProgramBank(bank);
    result.setMember("combiUsagesAvailable", combiAvailable);
    result.setMember("combiUsages", combiAvailable ? combiUsagesToValue(file->combiUsagesForProgram(bank, number))
                                                    : choc::value::createEmptyArray());
    result.setMember("samples", programSamplesToValue(*file, bank, number));
    return result;
}

namespace {

// A sample bank's kind as the frontend names it (format doc §5.8).
std::string sampleBankKindName(kronos::MultisampleBankKind kind) {
    switch (kind) {
        case kronos::MultisampleBankKind::Rom: return "rom";
        case kronos::MultisampleBankKind::OldRam: return "oldRam";
        case kronos::MultisampleBankKind::Exs: return "exs";
        case kronos::MultisampleBankKind::Generated: return "user";
        case kronos::MultisampleBankKind::Invalid: break;
    }
    return "invalid";
}

}  // namespace

// The multisamples an HD-1 Program's zones play (kronos::hd1PlayedMultisamples(),
// format doc §5.8): {oscillatorMode, zones:[{oscillator, zone, kind, legacyBank,
// exs, name, uuid, stereo, msNumber}]}, kind "rom"/"oldRam"/"exs"/"user"/"invalid";
// "exs" also for a listed EXs127+ library (exs 272, name "KApro Showcase",
// legacyBank -1); exs 0 when not EXs. IDs only --
// pane-program-editor.js names ROM/EXs multisamples itself. oscillatorMode -1 (no
// zones) for an EXi Program, whose record holds other data there.
choc::value::Value EditorBridge::programSamplesToValue(const kronos::PcgFile& file, int bank, int number) {
    const auto bytes = file.programRecordBytes(bank, number);
    const auto bankType = file.programBankTypeAt(bank);
    return programSamplesToValue(bytes && bankType ? &*bytes : nullptr, bankType.value_or(kronos::ProgramBankType::Hd1));
}

choc::value::Value EditorBridge::programSamplesToValue(const std::vector<uint8_t>* bytes, kronos::ProgramBankType bankType) {
    auto v = choc::value::createObject("ProgramSamples");
    kronos::Hd1Multisamples played;
    if (bankType == kronos::ProgramBankType::Hd1 && bytes) played = kronos::hd1PlayedMultisamples(bytes->data(), bytes->size());
    v.setMember("oscillatorMode", played.oscillatorMode);
    auto zones = choc::value::createEmptyArray();
    for (const auto& ms : played.zones) {
        auto z = choc::value::createObject("PlayedMultisample");
        z.setMember("oscillator", ms.oscillator);
        z.setMember("zone", ms.zone);
        // A listed EXs127+ library (generated ID, e.g. EXs272) is Korg EXs,
        // not a user bank -- the same rule as the icon and the Internals list.
        const auto* known = ms.kind == kronos::MultisampleBankKind::Generated ? kronos::findKnownKorgSampleBank(ms.uuid) : nullptr;
        z.setMember("kind", known ? std::string("exs") : sampleBankKindName(ms.kind));
        z.setMember("exs", known ? known->exs : ms.kind == kronos::MultisampleBankKind::Exs ? ms.legacyBank - 1 : 0);
        z.setMember("name", std::string(known ? known->name : ""));
        z.setMember("legacyBank", ms.legacyBank);
        z.setMember("uuid", kronos::formatSampleBankUuid(ms.uuid, /*asBankId=*/false));
        z.setMember("stereo", ms.stereo);
        z.setMember("msNumber", ms.msNumber);
        zones.addArrayElement(z);
    }
    v.setMember("zones", zones);
    return v;
}

choc::value::Value EditorBridge::findDuplicatePrograms(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto* file = fileOf(datasetId);
    if (file == nullptr) return choc::value::createEmptyArray();

    // Same counters, names and whole-file tables as listPrograms().
    const auto setlistCounts = file->setlistUsageCounts(/*isProgram=*/true);
    const auto combiCounts = file->combiUsageCounts();

    auto result = choc::value::createEmptyArray();
    for (const auto& group : file->findDuplicatePrograms()) {
        auto groupValue = choc::value::createEmptyArray();
        for (const auto& program : group) {
            auto v = programToValue(program);
            setProgramReferenceCounts(v, program, setlistCounts, combiCounts);
            groupValue.addArrayElement(v);
        }
        result.addArrayElement(groupValue);
    }
    return result;
}

choc::value::Value EditorBridge::findDuplicateCombis(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto* file = fileOf(datasetId);
    if (file == nullptr) return choc::value::createEmptyArray();

    auto setlistCounts = file->setlistUsageCounts(/*isProgram=*/false);

    auto result = choc::value::createEmptyArray();
    for (const auto& group : file->findDuplicateCombis()) {
        auto groupValue = choc::value::createEmptyArray();
        for (const auto& combi : group) {
            auto v = combiToValue(combi);
            const int count = countAt(setlistCounts, combi.bank, combi.number);
            v.setMember("setlistReferenceCount", count);
            v.setMember("setlistUsages", count > 0
                                              ? setlistUsagesToValue(file->combiSetlistUsages(combi.bank, combi.number))
                                              : choc::value::createEmptyArray());
            groupValue.addArrayElement(v);
        }
        result.addArrayElement(groupValue);
    }
    return result;
}

choc::value::Value EditorBridge::findDuplicateProgramsAcrossDatasets(const choc::value::ValueView& args) {
    const std::vector<int> datasetIds = intArrayArg(args, 0);
    const std::vector<int> bankFilter = intArrayArg(args, 1);

    // Resolve each requested id to a live file, silently dropping any that's
    // no longer open (e.g. closed between the sidebar's dataset list being
    // built and "Find" being clicked) -- `resolvedDatasetIds` stays parallel
    // to `files`, so a CrossFileDuplicateGroup member's fileIndex (an index
    // into `files`) maps straight back to the real datasetId at the same
    // position.
    std::vector<const kronos::PcgFile*> files;
    std::vector<int> resolvedDatasetIds;
    files.reserve(datasetIds.size());
    resolvedDatasetIds.reserve(datasetIds.size());
    for (int datasetId : datasetIds) {
        auto it = m_datasets.find(datasetId);
        if (it == m_datasets.end()) continue;
        files.push_back(&it->second.file);
        resolvedDatasetIds.push_back(datasetId);
    }

    auto result = choc::value::createEmptyArray();
    for (const auto& group : kronos::PcgFile::findDuplicateProgramsAcrossFiles(files, bankFilter)) {
        // contentHash itself is never sent to JS -- same convention as
        // programToValue()/combiToValue() elsewhere in this file, which
        // never serialize it either: it's this project's own internal
        // bookkeeping (PcgFile.h's own doc comment on ProgramInfo), not a
        // Kronos field, and the frontend never needs to compare hashes
        // itself -- only to render the groups this method already grouped.
        auto groupValue = choc::value::createObject("CrossDatasetDuplicateGroup");

        auto members = choc::value::createEmptyArray();
        for (const auto& member : group.members) {
            const int datasetId = resolvedDatasetIds[static_cast<size_t>(member.fileIndex)];
            const auto it = m_datasets.find(datasetId);
            const std::string filename = it != m_datasets.end() ? basenameOf(it->second.displayName) : "";

            auto memberValue = choc::value::createObject("CrossDatasetProgramMatch");
            memberValue.setMember("datasetId", datasetId);
            memberValue.setMember("filename", filename);
            memberValue.setMember("bank", member.bank);
            memberValue.setMember("number", member.number);
            memberValue.setMember("name", member.name);
            // Same raw-int convention as programToValue()'s own "bankType"
            // member -- "C++ decodes, JS presents" (see that function's own
            // comment).
            memberValue.setMember("bankType", static_cast<int>(member.bankType));
            members.addArrayElement(memberValue);
        }
        groupValue.setMember("members", members);
        result.addArrayElement(groupValue);
    }
    return result;
}

choc::value::Value EditorBridge::findDivergentProgramsAcrossDatasets(const choc::value::ValueView& args) {
    auto* fileA = fileOf(intArg(args, 0));
    auto* fileB = fileOf(intArg(args, 1));
    if (fileA == nullptr || fileB == nullptr) return choc::value::createEmptyArray();
    const std::vector<int> bankFilter = intArrayArg(args, 2);

    auto result = choc::value::createEmptyArray();
    for (const auto& d : kronos::PcgFile::findDivergentProgramsAcrossFiles(*fileA, *fileB, bankFilter)) {
        auto v = choc::value::createObject("ProgramDivergence");
        v.setMember("bank", d.bank);
        v.setMember("number", d.number);
        v.setMember("nameA", d.nameA);
        v.setMember("nameB", d.nameB);
        v.setMember("bankType", static_cast<int>(d.bankType));
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::findProgramDifferencesAcrossDatasets(const choc::value::ValueView& args) {
    using Kind = kronos::PcgFile::ProgramDifference::Kind;
    auto* fileA = fileOf(intArg(args, 0));
    auto* fileB = fileOf(intArg(args, 1));
    if (fileA == nullptr || fileB == nullptr) return choc::value::createEmptyArray();
    const std::vector<int> bankFilter = intArrayArg(args, 2);

    auto result = choc::value::createEmptyArray();
    for (const auto& d : kronos::PcgFile::findProgramDifferencesAcrossFiles(*fileA, *fileB, bankFilter)) {
        const char* kind = "onlyInA";
        switch (d.kind) {
            case Kind::OnlyInA: kind = "onlyInA"; break;
            case Kind::OnlyInB: kind = "onlyInB"; break;
            case Kind::Renamed: kind = "renamed"; break;
            case Kind::ModifiedTwin: kind = "modifiedTwin"; break;
            case Kind::Moved: kind = "moved"; break;
        }
        auto v = choc::value::createObject("ProgramDifference");
        v.setMember("kind", kind);
        v.setMember("aBank", d.aBank);
        v.setMember("aNumber", d.aNumber);
        v.setMember("aName", d.aName);
        v.setMember("bBank", d.bBank);
        v.setMember("bNumber", d.bNumber);
        v.setMember("bName", d.bName);
        v.setMember("bankType", static_cast<int>(d.bankType));
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::findDivergentCombisAcrossDatasets(const choc::value::ValueView& args) {
    auto* fileA = fileOf(intArg(args, 0));
    auto* fileB = fileOf(intArg(args, 1));
    if (fileA == nullptr || fileB == nullptr) return choc::value::createEmptyArray();

    auto result = choc::value::createEmptyArray();
    for (const auto& d : kronos::PcgFile::findDivergentCombisAcrossFiles(*fileA, *fileB)) {
        auto v = choc::value::createObject("CombiDivergence");
        v.setMember("bank", d.bank);
        v.setMember("number", d.number);
        v.setMember("nameA", d.nameA);
        v.setMember("nameB", d.nameB);
        // Readable per-category change descriptions (STATE.md entry 92) --
        // see PcgFile::CombiDivergence's own doc comment in PcgFile.h and
        // CombiDecoder.h's describeCombiDivergence() for exactly what's
        // named-with-values vs. named-only vs. the catch-all.
        auto changes = choc::value::createEmptyArray();
        for (const auto& change : d.changes) changes.addArrayElement(choc::value::Value(change));
        v.setMember("changes", changes);
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::resolveCombiDivergenceChange(const choc::value::ValueView& args) {
    const int datasetIdA = intArg(args, 0);
    const int datasetIdB = intArg(args, 1);
    const int bank = intArg(args, 2);
    const int number = intArg(args, 3);
    const std::string description = stringArg(args, 4);
    const std::string direction = stringArg(args, 5);

    if (direction != "a-to-b" && direction != "b-to-a") return makeError("Unknown resolve direction");

    auto* fileA = fileOf(datasetIdA);
    auto* fileB = fileOf(datasetIdB);
    if (fileA == nullptr || fileB == nullptr) return makeError("One or both datasets are no longer open");

    auto infoA = fileA->decodeCombi(bank, number);
    auto infoB = fileB->decodeCombi(bank, number);
    auto recordA = fileA->combiRecordBytes(bank, number);
    auto recordB = fileB->combiRecordBytes(bank, number);
    if (!infoA || !infoB || !recordA || !recordB) return makeError("No such Combi in one or both datasets");

    // ALWAYS recomputed in (A, B) order -- see resolveCombiDivergenceChange()'s
    // own doc comment in EditorBridge.h for why: descriptions are
    // directional, and must match exactly what the frontend fetched
    // earlier in this same order, regardless of which direction the copy
    // itself then runs.
    const auto changes = kronos::describeCombiDivergence(*infoA, *infoB, *recordA, *recordB);
    const kronos::CombiChange* match = nullptr;
    for (const auto& change : changes) {
        if (change.description == description) {
            match = &change;
            break;
        }
    }
    if (match == nullptr) {
        return makeError("This change no longer exists -- it may already be resolved, or the data changed");
    }

    const bool aToB = direction == "a-to-b";
    const std::vector<uint8_t>& source = aToB ? *recordA : *recordB;
    std::vector<uint8_t> target = aToB ? *recordB : *recordA;
    for (const auto& range : match->ranges) {
        for (size_t i = 0; i < range.length; ++i) {
            const size_t offset = range.offset + i;
            if (offset < source.size() && offset < target.size()) target[offset] = source[offset];
        }
    }

    kronos::PcgFile* targetFile = aToB ? fileB : fileA;
    if (!targetFile->putCombiRecordBytes(bank, number, target)) {
        return makeError("Failed to write the resolved Combi record");
    }

    auto result = makeOk();
    result.setMember("resolvedDatasetId", aToB ? datasetIdB : datasetIdA);
    return result;
}

// Shared body of findProgramNameCollisions()/findCombiNameCollisions():
// every member is decoded fresh from the file and serialized by
// `memberToValue(bank, number)` (an empty optional skips it). bankType is
// the group's kronos::ProgramBankType, always -1 for a Combi group (see
// NameCollisionGroup's own doc comment in PcgFile.h).
template <class MemberToValue>
static choc::value::Value nameCollisionGroupsToValue(const std::vector<kronos::PcgFile::NameCollisionGroup>& groups,
                                                     MemberToValue memberToValue) {
    auto result = choc::value::createEmptyArray();
    for (const auto& group : groups) {
        auto groupValue = choc::value::createObject("NameCollisionGroup");
        groupValue.setMember("name", group.name);
        groupValue.setMember("bankType", group.bankType);
        auto variantsValue = choc::value::createEmptyArray();
        for (const auto& variant : group.variants) {
            auto membersValue = choc::value::createEmptyArray();
            for (const auto& [bank, number] : variant.members) {
                if (auto member = memberToValue(bank, number)) membersValue.addArrayElement(*member);
            }
            auto variantValue = choc::value::createObject("NameCollisionVariant");
            variantValue.setMember("members", membersValue);
            variantsValue.addArrayElement(variantValue);
        }
        groupValue.setMember("variants", variantsValue);
        result.addArrayElement(groupValue);
    }
    return result;
}

choc::value::Value EditorBridge::findProgramNameCollisions(const choc::value::ValueView& args) {
    auto* file = fileOf(intArg(args, 0));
    if (file == nullptr) return choc::value::createEmptyArray();
    return nameCollisionGroupsToValue(file->findProgramNameCollisions(), [&](int bank, int number) {
        auto program = file->decodeProgram(bank, number);
        return program ? std::optional(programToValue(*program)) : std::nullopt;
    });
}

choc::value::Value EditorBridge::findCombiNameCollisions(const choc::value::ValueView& args) {
    auto* file = fileOf(intArg(args, 0));
    if (file == nullptr) return choc::value::createEmptyArray();
    return nameCollisionGroupsToValue(file->findCombiNameCollisions(), [&](int bank, int number) {
        auto combi = file->decodeCombi(bank, number);
        return combi ? std::optional(combiToValue(*combi)) : std::nullopt;
    });
}

choc::value::Value EditorBridge::getProgramBankTypes(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto* file = fileOf(datasetId);
    if (file == nullptr) return choc::value::createEmptyArray();

    auto result = choc::value::createEmptyArray();
    for (const auto& entry : file->programBankTypes()) {
        auto v = choc::value::createObject("ProgramBankTypeEntry");
        v.setMember("bank", entry.bank);
        v.setMember("bankType", static_cast<int>(entry.bankType));
        result.addArrayElement(v);
    }
    return result;
}

choc::value::Value EditorBridge::getDatasetInternals(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = makeOk();

    auto topLevelChunks = choc::value::createEmptyArray();
    for (const auto& tag : file->topLevelChunkTags()) topLevelChunks.addArrayElement(choc::value::Value(tag));
    result.setMember("topLevelChunks", topLevelChunks);

    auto programBanks = choc::value::createEmptyArray();
    for (const auto& b : file->programBankInfo()) {
        auto v = choc::value::createObject("ProgramBankInfo");
        v.setMember("index", b.index);
        v.setMember("bankType", static_cast<int>(b.bankType));
        v.setMember("numRecords", b.numRecords);
        v.setMember("bytesPerRecord", b.bytesPerRecord);
        programBanks.addArrayElement(v);
    }
    result.setMember("programBanks", programBanks);

    auto combiBanks = choc::value::createEmptyArray();
    for (const auto& b : file->combiBankInfo()) {
        auto v = choc::value::createObject("CombiBankInfo");
        v.setMember("index", b.index);
        v.setMember("numRecords", b.numRecords);
        v.setMember("bytesPerRecord", b.bytesPerRecord);
        combiBanks.addArrayElement(v);
    }
    result.setMember("combiBanks", combiBanks);

    // Every sample bank the file's non-empty HD-1 Programs play
    // (kronos::collectSampleBanks()): kind "exs" also for a listed EXs127+
    // library, whose ID is generated.
    auto sampleBanks = choc::value::createEmptyArray();
    for (const auto& bank : kronos::collectSampleBanks(*file).banks()) {
        auto v = choc::value::createObject("SampleBankUse");
        v.setMember("bankId", bank.bankId);
        v.setMember("kind", bank.exs > 0 ? std::string("exs") : sampleBankKindName(bank.kind));
        v.setMember("legacyBank", bank.legacyBank);
        v.setMember("exs", bank.exs);
        v.setMember("name", bank.name);
        v.setMember("programs", bank.programs);
        auto multisamples = choc::value::createEmptyArray();
        for (const auto& [msNumber, use] : bank.uses) {
            auto m = choc::value::createObject("MultisampleUse");
            m.setMember("msNumber", msNumber);
            m.setMember("stereo", use.stereo);
            multisamples.addArrayElement(m);
        }
        v.setMember("multisamples", multisamples);
        sampleBanks.addArrayElement(v);
    }
    result.setMember("sampleBanks", sampleBanks);

    return result;
}

namespace {

std::string programCopyErrorMessage(kronos::PcgFile::ProgramCopyError error) {
    switch (error) {
        case kronos::PcgFile::ProgramCopyError::BankTypeMismatch:
            return "Can't copy: source and destination banks are different engine types (HD-1/EXi) -- "
                   "a Program can only be loaded into a bank of the matching type.";
        case kronos::PcgFile::ProgramCopyError::RecordSizeMismatch:
            return "Can't copy: source and destination banks don't share the same record size.";
        case kronos::PcgFile::ProgramCopyError::OutOfRange:
            return "Can't copy: source or destination bank/number is out of range.";
        case kronos::PcgFile::ProgramCopyError::TargetSlotOccupied:
            return "Can't copy: the destination slot already holds a different Program.";
        default:
            return "Can't copy: unknown error.";
    }
}

}  // namespace

choc::value::Value EditorBridge::copyProgram(const choc::value::ValueView& args) {
    const int srcDatasetId = intArg(args, 0);
    const int srcBank = intArg(args, 1);
    const int srcNumber = intArg(args, 2);
    const int dstDatasetId = intArg(args, 3);
    const int dstBank = intArg(args, 4);
    const int dstNumber = intArg(args, 5);

    auto* srcFile = fileOf(srcDatasetId);
    if (srcFile == nullptr) return makeError("Source dataset is no longer open.");
    auto* dstFile = fileOf(dstDatasetId);
    if (dstFile == nullptr) return makeError("Destination dataset is no longer open.");

    // Refuse if EITHER side is open in an external editor (e.g. a private-
    // module EXi parameter editor window, see lockProgramRecord()'s own
    // doc comment) -- copying FROM a locked source risks grabbing a stale
    // snapshot the editor hasn't written back yet; copying ONTO a locked
    // destination would silently get overwritten the moment that editor's
    // own (already-open, already-fetched) bytes get written back. Checked
    // before either file is touched.
    if (isProgramRecordLocked(srcDatasetId, srcBank, srcNumber)) {
        return makeError("Can't copy: the source Program is open in an editor.");
    }
    if (isProgramRecordLocked(dstDatasetId, dstBank, dstNumber)) {
        return makeError("Can't copy: the destination Program is open in an editor.");
    }

    auto error = dstFile->copyProgramFrom(*srcFile, srcBank, srcNumber, dstBank, dstNumber);
    if (error.has_value()) return makeError(programCopyErrorMessage(*error));
    return makeOk();
}

std::string EditorBridge::placeProgramRecordRaw(int datasetId, int bank, int number, const std::vector<uint8_t>& record,
                                                kronos::ProgramBankType type) {
    auto* file = fileOf(datasetId);
    if (file == nullptr) return "Destination dataset is no longer open.";
    if (isProgramRecordLocked(datasetId, bank, number)) return "Can't copy: the destination Program is open in an editor.";
    auto error = file->placeProgramRecord(record, type, bank, number);
    return error.has_value() ? programCopyErrorMessage(*error) : std::string();
}

choc::value::Value EditorBridge::swapProgram(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bankA = intArg(args, 1);
    const int numberA = intArg(args, 2);
    const int bankB = intArg(args, 3);
    const int numberB = intArg(args, 4);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    // Same reasoning as copyProgram() above -- a swap mutates BOTH slots'
    // bytes out from under either one's own open editor, if either has one.
    if (isProgramRecordLocked(datasetId, bankA, numberA) || isProgramRecordLocked(datasetId, bankB, numberB)) {
        return makeError("Can't swap: one of these Programs is open in an editor.");
    }

    auto result = file->swapPrograms(bankA, numberA, bankB, numberB);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    value.setMember("combiRefsRepointed", result.combiRefsRepointed);
    value.setMember("combiRefsSkipped", result.combiRefsSkipped);
    return value;
}

choc::value::Value EditorBridge::moveProgramWithinBank(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int fromNumber = intArg(args, 2);
    const int toNumber = intArg(args, 3);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    // Same reasoning as swapProgram() above -- every record in the shifted
    // range gets its bytes rewritten, not just the one dragged.
    if (isProgramRecordLocked(datasetId, bank, fromNumber) || isProgramRecordLocked(datasetId, bank, toNumber)) {
        return makeError("Can't move: one of these Programs is open in an editor.");
    }

    auto result = file->moveProgramWithinBank(bank, fromNumber, toNumber);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    value.setMember("combiRefsRepointed", result.combiRefsRepointed);
    value.setMember("combiRefsSkipped", result.combiRefsSkipped);
    return value;
}

choc::value::Value EditorBridge::compactProgramBank(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    // Same reasoning as moveProgramWithinBank() above, for the whole bank --
    // any of its records may be rewritten.
    for (const auto& [lockedDataset, lockedBank, lockedNumber] : m_lockedProgramRecords) {
        if (lockedDataset == datasetId && lockedBank == bank) {
            return makeError("Can't compact: a Program in this bank is open in an editor.");
        }
    }

    auto result = file->compactProgramBank(bank);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("moved", result.moved);
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    value.setMember("combiRefsRepointed", result.combiRefsRepointed);
    return value;
}

choc::value::Value EditorBridge::moveProgramToBank(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int srcBank = intArg(args, 1);
    const int srcNumber = intArg(args, 2);
    const int dstBank = intArg(args, 3);
    const int dstNumber = intArg(args, 4);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    if (isProgramRecordLocked(datasetId, srcBank, srcNumber) || isProgramRecordLocked(datasetId, dstBank, dstNumber)) {
        return makeError("Can't move: one of these Programs is open in an editor.");
    }

    const auto hd1Bytes = readResourceFile("Init-Program-HD1.raw");
    const auto exiBytes = readResourceFile("Init-Program-EXi.raw");
    if (hd1Bytes.empty() || exiBytes.empty()) {
        return makeError("Couldn't read the Init Program template files from " + std::string(EDITOR_RESOURCES_DIR));
    }

    auto result = file->moveProgramToBank(srcBank, srcNumber, dstBank, dstNumber, hd1Bytes, exiBytes);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    value.setMember("combiRefsRepointed", result.combiRefsRepointed);
    value.setMember("combiRefsSkipped", result.combiRefsSkipped);
    return value;
}

choc::value::Value EditorBridge::resolveDuplicateProgram(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int number = intArg(args, 2);
    const auto targets = targetsArg(args, 3);
    // Defaults true (the original "Same content, different location"
    // behavior) so any older-shaped call (3 args, no 5th) still resolves
    // byte-exact duplicates exactly as before. See PcgFile::
    // resolveDuplicates()'s own doc comment for what this actually gates.
    const bool requireByteExactMatch = boolArg(args, 4, true);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    // Only needed in byte-exact mode -- the "Same name, different content"
    // consolidate flow never clears a target's bytes, so it never touches
    // these templates at all (an empty resources/ dir must never block
    // that flow).
    std::vector<uint8_t> hd1Bytes;
    std::vector<uint8_t> exiBytes;
    if (requireByteExactMatch) {
        hd1Bytes = readResourceFile("Init-Program-HD1.raw");
        exiBytes = readResourceFile("Init-Program-EXi.raw");
        if (hd1Bytes.empty() || exiBytes.empty()) {
            return makeError("Couldn't read the Init Program template files from " + std::string(EDITOR_RESOURCES_DIR));
        }
    }

    auto result = file->resolveDuplicates(bank, number, targets, requireByteExactMatch, hd1Bytes, exiBytes);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("clearedPrograms", result.clearedPrograms);
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    value.setMember("combiRefsRepointed", result.combiRefsRepointed);
    value.setMember("combiRefsSkipped", result.combiRefsSkipped);
    return value;
}

choc::value::Value EditorBridge::resolveDuplicateCombis(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int number = intArg(args, 2);
    const auto targets = targetsArg(args, 3);
    // Same default/meaning as resolveDuplicateProgram() above.
    const bool requireByteExactMatch = boolArg(args, 4, true);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = file->resolveDuplicateCombis(bank, number, targets, requireByteExactMatch);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    value.setMember("clearedCombis", result.clearedCombis);
    value.setMember("clearSkipped", result.clearSkipped);
    return value;
}

choc::value::Value EditorBridge::resetProgram(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int number = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    const auto hd1Bytes = readResourceFile("Init-Program-HD1.raw");
    const auto exiBytes = readResourceFile("Init-Program-EXi.raw");
    if (hd1Bytes.empty() || exiBytes.empty()) {
        return makeError("Couldn't read the Init Program template files from " + std::string(EDITOR_RESOURCES_DIR));
    }

    auto result = file->resetProgram(bank, number, hd1Bytes, exiBytes);
    if (!result.ok) return makeError(result.error);

    return makeOk();
}

choc::value::Value EditorBridge::addProgramBank(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int bankType = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");
    if (bankType != static_cast<int>(kronos::ProgramBankType::Hd1) &&
        bankType != static_cast<int>(kronos::ProgramBankType::Exi)) {
        return makeError("Unknown bank type " + std::to_string(bankType) + " (0 = HD-1, 1 = EXi)");
    }
    const auto type = static_cast<kronos::ProgramBankType>(bankType);

    const auto initBytes = readResourceFile(type == kronos::ProgramBankType::Exi ? "Init-Program-EXi.raw"
                                                                                 : "Init-Program-HD1.raw");
    if (initBytes.empty()) {
        return makeError("Couldn't read the Init Program template files from " + std::string(EDITOR_RESOURCES_DIR));
    }

    auto result = file->addProgramBank(bank, type, initBytes);
    if (!result.ok) return makeError(result.error);
    return makeOk();
}

choc::value::Value EditorBridge::copyPrograms(const choc::value::ValueView& args) {
    const int srcDatasetId = intArg(args, 0);
    const int dstDatasetId = intArg(args, 1);
    const auto placements = placementsArg(args, 2);

    auto* srcFile = fileOf(srcDatasetId);
    if (srcFile == nullptr) return makeError("Source dataset is no longer open.");
    auto* dstFile = fileOf(dstDatasetId);
    if (dstFile == nullptr) return makeError("Destination dataset is no longer open.");
    if (placements.empty()) return makeError("Nothing to copy.");

    auto failed = [](const kronos::PcgFile::ProgramsCopyPlan& plan) {
        auto value = makeError(plan.error);
        value.setMember("failedIndex", plan.failedIndex);
        value.setMember("failedDstNumber", plan.failedDstNumber);
        return value;
    };

    // The editor locks (see copyProgram()) need the planned destinations.
    const auto plan = dstFile->planProgramsCopy(*srcFile, placements);
    if (!plan.ok) return failed(plan);
    for (size_t i = 0; i < plan.placements.size(); ++i) {
        const auto& pl = plan.placements[i];
        const bool srcLocked = isProgramRecordLocked(srcDatasetId, pl.srcBank, pl.srcNumber);
        if (srcLocked || isProgramRecordLocked(dstDatasetId, pl.dstBank, pl.dstNumber)) {
            kronos::PcgFile::ProgramsCopyPlan locked;
            locked.error = srcLocked ? "the source Program is open in an editor" : "the destination Program is open in an editor";
            locked.failedIndex = static_cast<int>(i);
            locked.failedDstNumber = pl.dstNumber;
            return failed(locked);
        }
    }

    const auto result = dstFile->copyPrograms(*srcFile, placements);
    if (!result.ok) return failed(result);

    auto copied = choc::value::createEmptyArray();
    for (const auto& pl : result.placements) {
        auto v = choc::value::createObject("ProgramCopyDestination");
        v.setMember("dstBank", pl.dstBank);
        v.setMember("dstNumber", pl.dstNumber);
        copied.addArrayElement(v);
    }
    auto value = makeOk();
    value.setMember("copied", copied);
    return value;
}

choc::value::Value EditorBridge::resetCombi(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int number = intArg(args, 2);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = file->resetCombi(bank, number);
    if (!result.ok) return makeError(result.error);

    return makeOk();
}

choc::value::Value EditorBridge::swapCombis(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bankA = intArg(args, 1);
    const int numberA = intArg(args, 2);
    const int bankB = intArg(args, 3);
    const int numberB = intArg(args, 4);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = file->swapCombis(bankA, numberA, bankB, numberB);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    return value;
}

choc::value::Value EditorBridge::moveCombiWithinBank(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int bank = intArg(args, 1);
    const int fromNumber = intArg(args, 2);
    const int toNumber = intArg(args, 3);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = file->moveCombiWithinBank(bank, fromNumber, toNumber);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    return value;
}

choc::value::Value EditorBridge::moveCombiToBank(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int srcBank = intArg(args, 1);
    const int srcNumber = intArg(args, 2);
    const int dstBank = intArg(args, 3);
    const int dstNumber = intArg(args, 4);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = file->moveCombiToBank(srcBank, srcNumber, dstBank, dstNumber);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    return value;
}

choc::value::Value EditorBridge::copyCombi(const choc::value::ValueView& args) {
    const int datasetId = intArg(args, 0);
    const int srcBank = intArg(args, 1);
    const int srcNumber = intArg(args, 2);
    const int dstBank = intArg(args, 3);
    const int dstNumber = intArg(args, 4);

    auto* file = fileOf(datasetId);
    if (file == nullptr) return makeError("Dataset " + std::to_string(datasetId) + " has no file loaded");

    auto result = file->copyCombi(srcBank, srcNumber, dstBank, dstNumber);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    return value;
}

choc::value::Value EditorBridge::analyzeCombiCrossDatasetCopy(const choc::value::ValueView& args) {
    const int srcDatasetId = intArg(args, 0);
    const int srcBank = intArg(args, 1);
    const int srcNumber = intArg(args, 2);
    const int dstDatasetId = intArg(args, 3);
    const int dstBank = intArg(args, 4);
    const int dstNumber = intArg(args, 5);

    auto* srcFile = fileOf(srcDatasetId);
    auto* dstFile = fileOf(dstDatasetId);
    if (srcFile == nullptr) return makeError("Dataset " + std::to_string(srcDatasetId) + " has no file loaded");
    if (dstFile == nullptr) return makeError("Dataset " + std::to_string(dstDatasetId) + " has no file loaded");

    return combiCopyAnalysisValue(dstFile->analyzeCombiCrossDatasetCopy(*srcFile, srcBank, srcNumber, dstBank, dstNumber));
}

choc::value::Value EditorBridge::analyzeCombiCopyRaw(int dstDatasetId, const kronos::PcgFile::CombiCopySource& src,
                                                     int dstBank, int dstNumber) {
    auto* dstFile = fileOf(dstDatasetId);
    if (dstFile == nullptr) return makeError("Dataset " + std::to_string(dstDatasetId) + " has no file loaded");
    return combiCopyAnalysisValue(dstFile->analyzeCombiCrossDatasetCopy(src, dstBank, dstNumber));
}

choc::value::Value EditorBridge::applyCombiCopyRaw(int dstDatasetId, const kronos::PcgFile::CombiCopySource& src,
                                                   int dstBank, int dstNumber, const choc::value::ValueView& placements) {
    auto* dstFile = fileOf(dstDatasetId);
    if (dstFile == nullptr) return makeError("Dataset " + std::to_string(dstDatasetId) + " has no file loaded");
    // Called from a private module's own binding, not bindEditorBridgeFunctions()'s
    // guard -- so a bad placement becomes {ok:false, error} right here.
    std::vector<kronos::PcgFile::ProgramPlacement> parsedPlacements;
    try {
        parsedPlacements = placementsFromArray(placements);
    } catch (const ArgumentError& e) {
        return makeError(e.what());
    }
    auto result = dstFile->applyCombiCrossDatasetCopy(src, dstBank, dstNumber, parsedPlacements);
    if (!result.ok) return makeError(result.error);
    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    return value;
}

choc::value::Value EditorBridge::analyzeSetlistEntriesCopyRaw(
    int dstDatasetId, const std::vector<kronos::PcgFile::SetlistEntrySource>& sources, int setlistIndex, int firstSlot) {
    auto* dstFile = fileOf(dstDatasetId);
    if (dstFile == nullptr) return makeError("Dataset " + std::to_string(dstDatasetId) + " has no file loaded");
    const auto analysis = dstFile->analyzeSetlistEntriesCopy(sources, setlistIndex, firstSlot);
    auto value = combiCopyAnalysisValue(analysis.programs);
    if (!analysis.programs.ok) return value;
    value.setMember("programsNeeded", choc::value::createArray(2, [&](uint32_t i) { return analysis.programsNeeded[i]; }));
    value.setMember("programSlotsFree", choc::value::createArray(2, [&](uint32_t i) { return analysis.programSlotsFree[i]; }));
    value.setMember("combisNeeded", analysis.combisNeeded);
    value.setMember("combiSlotsFree", analysis.combiSlotsFree);
    return value;
}

choc::value::Value EditorBridge::applySetlistEntriesCopyRaw(int dstDatasetId,
                                                            const std::vector<kronos::PcgFile::SetlistEntrySource>& sources,
                                                            int setlistIndex, int firstSlot,
                                                            const choc::value::ValueView& placements) {
    auto* dstFile = fileOf(dstDatasetId);
    if (dstFile == nullptr) return makeError("Dataset " + std::to_string(dstDatasetId) + " has no file loaded");
    // Private-module caller, outside the binding guard: see applyCombiCopyRaw().
    std::vector<kronos::PcgFile::ProgramPlacement> parsedPlacements;
    try {
        parsedPlacements = placementsFromArray(placements);
    } catch (const ArgumentError& e) {
        return makeError(e.what());
    }
    const auto result = dstFile->applySetlistEntriesCopy(sources, setlistIndex, firstSlot, parsedPlacements);
    if (!result.ok) return makeError(result.error);
    auto value = makeOk();
    value.setMember("copied", result.copied);
    value.setMember("combisAdded", result.combisAdded);
    return value;
}

choc::value::Value EditorBridge::combiCopyAnalysisValue(const kronos::PcgFile::CombiCrossDatasetAnalysis& analysis) {
    if (!analysis.ok) return makeError(analysis.error);

    auto value = makeOk();
    auto dependencies = choc::value::createEmptyArray();
    for (const auto& dep : analysis.dependencies) {
        auto dv = choc::value::createObject("TimbreProgramDependency");
        dv.setMember("timbreIndex", dep.timbreIndex);
        dv.setMember("srcBank", dep.srcBank);
        dv.setMember("srcNumber", dep.srcNumber);
        dv.setMember("name", dep.name);
        dv.setMember("bankType", static_cast<int>(dep.bankType));
        dv.setMember("found", dep.found);
        dv.setMember("foundBank", dep.foundBank);
        dv.setMember("foundNumber", dep.foundNumber);
        dependencies.addArrayElement(dv);
    }
    value.setMember("dependencies", dependencies);

    auto unresolved = choc::value::createEmptyArray();
    for (const auto& u : analysis.unresolved) {
        auto uv = choc::value::createObject("UnresolvedProgram");
        uv.setMember("srcBank", u.srcBank);
        uv.setMember("srcNumber", u.srcNumber);
        uv.setMember("name", u.name);
        uv.setMember("bankType", static_cast<int>(u.bankType));
        auto candidateBanks = choc::value::createArray(static_cast<uint32_t>(u.candidateBanks.size()),
                                                          [&](uint32_t i) { return u.candidateBanks[i]; });
        uv.setMember("candidateBanks", candidateBanks);
        unresolved.addArrayElement(uv);
    }
    value.setMember("unresolved", unresolved);

    auto unmappable = choc::value::createEmptyArray();
    for (const auto& u : analysis.unmappableTimbres) {
        auto uv = choc::value::createObject("UnmappableTimbre");
        uv.setMember("timbreIndex", u.timbreIndex);
        uv.setMember("rawBankCode", u.rawBankCode);
        uv.setMember("rawNumber", u.rawNumber);
        unmappable.addArrayElement(uv);
    }
    value.setMember("unmappableTimbres", unmappable);
    return value;
}

choc::value::Value EditorBridge::applyCombiCrossDatasetCopy(const choc::value::ValueView& args) {
    const int srcDatasetId = intArg(args, 0);
    const int srcBank = intArg(args, 1);
    const int srcNumber = intArg(args, 2);
    const int dstDatasetId = intArg(args, 3);
    const int dstBank = intArg(args, 4);
    const int dstNumber = intArg(args, 5);
    const auto placements = placementsArg(args, 6);

    auto* srcFile = fileOf(srcDatasetId);
    auto* dstFile = fileOf(dstDatasetId);
    if (srcFile == nullptr) return makeError("Dataset " + std::to_string(srcDatasetId) + " has no file loaded");
    if (dstFile == nullptr) return makeError("Dataset " + std::to_string(dstDatasetId) + " has no file loaded");

    auto result = dstFile->applyCombiCrossDatasetCopy(*srcFile, srcBank, srcNumber, dstBank, dstNumber, placements);
    if (!result.ok) return makeError(result.error);

    auto value = makeOk();
    value.setMember("setlistRefsRepointed", result.setlistRefsRepointed);
    return value;
}
