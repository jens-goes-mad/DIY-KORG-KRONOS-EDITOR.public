// bridge_contract_runner -- runs tests/bridge/*.bridge.test.js against the
// REAL EditorBridge, from JS, the way the frontend calls it: every method
// bound by the same bindEditorBridgeFunctions() list main.cpp uses, through
// diy-shared desktop/jstest's WebViewBinder (QuickJS standing in for the
// WebView: same JSON round-trip, promises, message-less reject on a C++
// exception). No window, no WebView, no CHOC GUI.
//
// One process per test file, so every test starts with a fresh bridge (no
// datasets open, ids from #1). The test gets `fixtures`:
//   fixtures.syntheticPcg  a freshly written copy of tests/SyntheticPcg.h's file
//   fixtures.scratchDir    an empty directory for saveFileAs() targets
// both in a per-process temp directory removed afterwards.
//
// The three bindings that open UI (openFileDialog, saveFileDialog,
// openHtmlInBrowser) are replaced with stubs returning {ok:false} -- a
// headless test must never pop a dialog or launch a browser.

#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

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

int main(int argc, char** argv) {
    const fs::path workDir = fs::temp_directory_path() / ("kronos-bridge-contract-" + std::to_string(getpid()));
    std::error_code ignored;
    fs::remove_all(workDir, ignored);
    fs::create_directories(workDir / "scratch");

    const fs::path pcgPath = workDir / "Synthetic.PCG";
    {
        const auto bytes = synthetic_pcg::buildSyntheticPcgFile();
        std::ofstream out(pcgPath, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }

    EditorBridge bridge;
    const int exitCode = diy::jstest::runMain(argc, argv, [&](choc::javascript::Context& context) {
        diy::jstest::WebViewBinder binder(context);
        bindEditorBridgeFunctions(binder, bridge);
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
        fixtures.setMember("scratchDir", (workDir / "scratch").string());
        context.run("globalThis.fixtures = " + choc::json::toString(fixtures) + ";");
    });

    fs::remove_all(workDir, ignored);
    return exitCode;
}
