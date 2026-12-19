#pragma once

#include <exception>
#include <string>
#include <utility>

#include "EditorBridge.h"

namespace editor_bridge_detail {

// Wraps every binding so no exception ever leaves a bound method: a bad
// argument (EditorBridge::ArgumentError) and anything else thrown (e.g. a
// choc::value::Error from indexing a malformed object) become
// {ok:false, error: "<function>: ..."} -- instead of CHOC's message-less
// promise rejection, which the frontend can't explain to anyone.
template <typename Binder>
struct GuardedBinder {
    Binder& target;

    template <typename Fn>
    void bind(const std::string& name, Fn&& fn) {
        target.bind(name, [name, fn = std::forward<Fn>(fn)](const choc::value::ValueView& args) -> choc::value::Value {
            try {
                return fn(args);
            } catch (const EditorBridge::ArgumentError& e) {
                return EditorBridge::makeError(name + ": " + e.what());
            } catch (const std::exception& e) {
                return EditorBridge::makeError(name + " failed: " + e.what());
            }
        });
    }
};

}  // namespace editor_bridge_detail

// Every EditorBridge method the frontend can call, bound 1:1 by name --
// shared verbatim between every window this app opens (main.cpp's
// createEditorWindow()), all against the SAME EditorBridge instance,
// so any window can see/edit any dataset any other window opened. Pulled
// out of main() (2026-08-16, multi-window work -- see STATE.md) so a
// second window doesn't need its own copy of this list; every window gets
// the FULL bridge surface regardless of what its own frontend page actually
// uses, same "simplest thing that works" reasoning as giving every pane the
// same category tabs rather than a per-window whitelist.
//
// Templated over the binder so this list exists once: main.cpp passes each
// window's choc::ui::WebView; tests/bridge_contract_runner.cpp passes
// diy-shared desktop/jstest's WebViewBinder (same bind(name, fn(const
// ValueView&)) shape, QuickJS instead of a WebView). A bridge contract test
// therefore calls exactly what the frontend calls -- a method bound here but
// missing there (or the other way round) can't happen.
//
// Every binding goes through editor_bridge_detail::GuardedBinder above: a
// bound method never throws to the WebView, it returns {ok:false, error}.
template <typename Binder>
void bindEditorBridgeFunctions(Binder& binder, EditorBridge& bridge) {
    editor_bridge_detail::GuardedBinder<Binder> view{binder};
    view.bind("openFile", [&bridge](const choc::value::ValueView& args) { return bridge.openFile(args); });
    view.bind("openFileDialog",
               [&bridge](const choc::value::ValueView& args) { return bridge.openFileDialog(args); });
    view.bind("listDatasets",
               [&bridge](const choc::value::ValueView& args) { return bridge.listDatasets(args); });
    view.bind("closeDataset",
               [&bridge](const choc::value::ValueView& args) { return bridge.closeDataset(args); });
    view.bind("isDatasetDirty",
               [&bridge](const choc::value::ValueView& args) { return bridge.isDatasetDirty(args); });
    view.bind("listSetlists",
               [&bridge](const choc::value::ValueView& args) { return bridge.listSetlists(args); });
    view.bind("getEntries", [&bridge](const choc::value::ValueView& args) { return bridge.getEntries(args); });
    view.bind("copyEntry", [&bridge](const choc::value::ValueView& args) { return bridge.copyEntry(args); });
    view.bind("getSongRecordBytes",
               [&bridge](const choc::value::ValueView& args) { return bridge.getSongRecordBytes(args); });
    view.bind("putSongRecordBytes",
               [&bridge](const choc::value::ValueView& args) { return bridge.putSongRecordBytes(args); });
    view.bind("getNameRecordBytes",
               [&bridge](const choc::value::ValueView& args) { return bridge.getNameRecordBytes(args); });
    view.bind("putNameRecordBytes",
               [&bridge](const choc::value::ValueView& args) { return bridge.putNameRecordBytes(args); });
    view.bind("getProgramRecordBytes",
               [&bridge](const choc::value::ValueView& args) { return bridge.getProgramRecordBytes(args); });
    view.bind("putProgramRecordBytes",
               [&bridge](const choc::value::ValueView& args) { return bridge.putProgramRecordBytes(args); });
    view.bind("reorderSongEntry",
               [&bridge](const choc::value::ValueView& args) { return bridge.reorderSongEntry(args); });
    view.bind("copySetlistEntries",
               [&bridge](const choc::value::ValueView& args) { return bridge.copySetlistEntries(args); });
    view.bind("compactSetlistEntries",
               [&bridge](const choc::value::ValueView& args) { return bridge.compactSetlistEntries(args); });
    view.bind("resetSetlistEntries",
               [&bridge](const choc::value::ValueView& args) { return bridge.resetSetlistEntries(args); });
    view.bind("sortSetlistEntries",
               [&bridge](const choc::value::ValueView& args) { return bridge.sortSetlistEntries(args); });
    view.bind("saveFileAs", [&bridge](const choc::value::ValueView& args) { return bridge.saveFileAs(args); });
    view.bind("saveFileDialog",
               [&bridge](const choc::value::ValueView& args) { return bridge.saveFileDialog(args); });
    view.bind("openHtmlInBrowser",
               [&bridge](const choc::value::ValueView& args) { return bridge.openHtmlInBrowser(args); });
    view.bind("listPrograms",
               [&bridge](const choc::value::ValueView& args) { return bridge.listPrograms(args); });
    view.bind("listCombis", [&bridge](const choc::value::ValueView& args) { return bridge.listCombis(args); });
    view.bind("getProgramUsage",
               [&bridge](const choc::value::ValueView& args) { return bridge.getProgramUsage(args); });
    view.bind("findDuplicatePrograms",
               [&bridge](const choc::value::ValueView& args) { return bridge.findDuplicatePrograms(args); });
    view.bind("findProgramNameCollisions",
               [&bridge](const choc::value::ValueView& args) { return bridge.findProgramNameCollisions(args); });
    view.bind("findCombiNameCollisions",
               [&bridge](const choc::value::ValueView& args) { return bridge.findCombiNameCollisions(args); });
    view.bind("findDuplicateCombis",
               [&bridge](const choc::value::ValueView& args) { return bridge.findDuplicateCombis(args); });
    view.bind("findDuplicateProgramsAcrossDatasets", [&bridge](const choc::value::ValueView& args) {
        return bridge.findDuplicateProgramsAcrossDatasets(args);
    });
    view.bind("findDivergentProgramsAcrossDatasets", [&bridge](const choc::value::ValueView& args) {
        return bridge.findDivergentProgramsAcrossDatasets(args);
    });
    view.bind("findProgramDifferencesAcrossDatasets", [&bridge](const choc::value::ValueView& args) {
        return bridge.findProgramDifferencesAcrossDatasets(args);
    });
    view.bind("findDivergentCombisAcrossDatasets", [&bridge](const choc::value::ValueView& args) {
        return bridge.findDivergentCombisAcrossDatasets(args);
    });
    view.bind("resolveCombiDivergenceChange", [&bridge](const choc::value::ValueView& args) {
        return bridge.resolveCombiDivergenceChange(args);
    });
    view.bind("getProgramBankTypes",
               [&bridge](const choc::value::ValueView& args) { return bridge.getProgramBankTypes(args); });
    view.bind("copyProgram", [&bridge](const choc::value::ValueView& args) { return bridge.copyProgram(args); });
    view.bind("swapProgram", [&bridge](const choc::value::ValueView& args) { return bridge.swapProgram(args); });
    view.bind("moveProgramWithinBank",
               [&bridge](const choc::value::ValueView& args) { return bridge.moveProgramWithinBank(args); });
    view.bind("compactProgramBank",
               [&bridge](const choc::value::ValueView& args) { return bridge.compactProgramBank(args); });
    view.bind("moveProgramToBank",
               [&bridge](const choc::value::ValueView& args) { return bridge.moveProgramToBank(args); });
    view.bind("resolveDuplicateProgram", [&bridge](const choc::value::ValueView& args) {
        return bridge.resolveDuplicateProgram(args);
    });
    view.bind("resetProgram", [&bridge](const choc::value::ValueView& args) { return bridge.resetProgram(args); });
    view.bind("addProgramBank", [&bridge](const choc::value::ValueView& args) { return bridge.addProgramBank(args); });
    view.bind("copyPrograms", [&bridge](const choc::value::ValueView& args) { return bridge.copyPrograms(args); });
    view.bind("resolveDuplicateCombis", [&bridge](const choc::value::ValueView& args) {
        return bridge.resolveDuplicateCombis(args);
    });
    view.bind("swapCombis", [&bridge](const choc::value::ValueView& args) { return bridge.swapCombis(args); });
    view.bind("resetCombi", [&bridge](const choc::value::ValueView& args) { return bridge.resetCombi(args); });
    view.bind("moveCombiWithinBank",
               [&bridge](const choc::value::ValueView& args) { return bridge.moveCombiWithinBank(args); });
    view.bind("moveCombiToBank",
               [&bridge](const choc::value::ValueView& args) { return bridge.moveCombiToBank(args); });
    view.bind("copyCombi", [&bridge](const choc::value::ValueView& args) { return bridge.copyCombi(args); });
    view.bind("analyzeCombiCrossDatasetCopy", [&bridge](const choc::value::ValueView& args) {
        return bridge.analyzeCombiCrossDatasetCopy(args);
    });
    view.bind("applyCombiCrossDatasetCopy", [&bridge](const choc::value::ValueView& args) {
        return bridge.applyCombiCrossDatasetCopy(args);
    });
    view.bind("getDatasetInternals",
               [&bridge](const choc::value::ValueView& args) { return bridge.getDatasetInternals(args); });
}
