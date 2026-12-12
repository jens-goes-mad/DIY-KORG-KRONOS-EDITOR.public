// bridge_contract_runner -- runs tests/bridge/*.bridge.test.js against the
// REAL EditorBridge, from JS, the way the frontend calls it: every method
// bound by the same bindEditorBridgeFunctions() list main.cpp uses, through
// diy-shared desktop/jstest's WebViewBinder (QuickJS standing in for the
// WebView: same JSON round-trip, promises, message-less reject on a C++
// exception). No window, no WebView, no CHOC GUI.
//
// One process per test file, so every test starts with a fresh bridge (no
// datasets open, ids from #1). The test gets `fixtures`:
//   fixtures.syntheticPcg      a freshly written copy of tests/SyntheticPcg.h's file
//   fixtures.syntheticPcgVariant  the same file, "Test Combi" Timbre 1 -> Program 6
//                              (not 5) -- a second dataset that diverges
//   fixtures.scratchDir        an empty directory for saveFileAs() targets
//   fixtures.boundFunctions    every name bindEditorBridgeFunctions() binds, in order
//   fixtures.mockBridgeSource  frontend/mock_bridge.js's text, for the drift
//                              check (mock-drift.bridge.test.js)
// the two paths in a per-process temp directory removed afterwards.
//
// The three bindings that open UI (openFileDialog, saveFileDialog,
// openHtmlInBrowser) are replaced with stubs returning {ok:false} -- a
// headless test must never pop a dialog or launch a browser.

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "JsTestHost.h"
#include "SyntheticPcg.h"
#include "bridge/EditorBridge.h"
#include "bridge/EditorBridgeBindings.h"

#if defined(_WIN32)
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

// Passes every binding through to the real binder and notes its name.
struct RecordingBinder {
    diy::jstest::WebViewBinder& target;
    std::vector<std::string>& names;

    template <typename Fn>
    void bind(const std::string& name, Fn&& fn) {
        names.push_back(name);
        target.bind(name, std::forward<Fn>(fn));
    }
};

std::string readText(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

}  // namespace

int main(int argc, char** argv) {
    const fs::path workDir = fs::temp_directory_path() / ("kronos-bridge-contract-" + std::to_string(getpid()));
    std::error_code ignored;
    fs::remove_all(workDir, ignored);
    fs::create_directories(workDir / "scratch");

    const auto writeFile = [](const fs::path& path, const std::vector<uint8_t>& bytes) {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    const fs::path pcgPath = workDir / "Synthetic.PCG";
    const auto syntheticBytes = synthetic_pcg::buildSyntheticPcgFile();
    writeFile(pcgPath, syntheticBytes);

    // The same file with one Combi change, for cross-dataset comparisons: the
    // bridge has no way to write Combi bytes, and the synthetic file has no
    // Init Combi donor for resetCombi(). "Test Combi"'s Timbre 1 points at
    // Program number 6 instead of 5 (SyntheticPcg.cpp's makeCbkCombiRecord()).
    const fs::path variantPath = workDir / "Synthetic-Variant.PCG";
    {
        auto bytes = syntheticBytes;
        const std::string name = "Test Combi";
        const auto at = std::search(bytes.begin(), bytes.end(), name.begin(), name.end());
        if (at == bytes.end()) throw std::runtime_error("synthetic file has no \"Test Combi\"");
        uint8_t& timbre1Number = *(at + static_cast<std::ptrdiff_t>(synthetic_pcg::kTimbreBaseOffset));
        if (timbre1Number != 5) throw std::runtime_error("\"Test Combi\" Timbre 1 isn't Program 5 any more");
        timbre1Number = 6;
        writeFile(variantPath, bytes);
    }

    EditorBridge bridge;
    const int exitCode = diy::jstest::runMain(argc, argv, [&](choc::javascript::Context& context) {
        diy::jstest::WebViewBinder binder(context);
        std::vector<std::string> boundNames;
        RecordingBinder recorder{binder, boundNames};
        bindEditorBridgeFunctions(recorder, bridge);
        for (const char* interactive : {"openFileDialog", "saveFileDialog", "openHtmlInBrowser"}) {
            const std::string name = interactive;
            binder.bind(name, [name](const choc::value::ValueView&) {
                auto result = choc::value::createObject("");
                result.setMember("ok", false);
                result.setMember("error", name + " opens UI -- not available in a headless bridge test");
                return choc::value::Value(result);
            });
        }
        auto fixtures = choc::value::createObject("");
        fixtures.setMember("syntheticPcg", pcgPath.string());
        fixtures.setMember("syntheticPcgVariant", variantPath.string());
        fixtures.setMember("scratchDir", (workDir / "scratch").string());
        auto names = choc::value::createEmptyArray();
        for (const auto& name : boundNames) names.addArrayElement(name);
        fixtures.setMember("boundFunctions", names);
        fixtures.setMember("mockBridgeSource", readText(fs::path(EDITOR_FRONTEND_DIR) / "mock_bridge.js"));
        context.run("globalThis.fixtures = " + choc::json::toString(fixtures) + ";");
    });

    fs::remove_all(workDir, ignored);
    return exitCode;
}
