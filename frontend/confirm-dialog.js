// Generic Yes/No confirmation dialog -- replaces window.confirm(), which
// silently does nothing in this app's CHOC/WKWebView shell. Reported
// directly, 2026-08-15: Unload's "unsaved changes" warning never appeared
// for a dirty dataset, no dialog, no error -- the click just did nothing.
// Root cause: on macOS, WKWebView only shows a native JS confirm()/alert()
// dialog if its UIDelegate implements
// `runJavaScriptConfirmPanelWithMessage:initiatedByFrame:completionHandler:`
// -- CHOC's WebView (third_party/choc/choc/gui/choc_WebView.h) registers a
// UIDelegate for the open-file panel
// (`runOpenPanelWithParameters:initiatedByFrame:completionHandler:`) but
// never implements that method, so WKWebView just drops the call: confirm()
// resolves immediately to undefined (falsy), and pane.js's
// `if (!confirmed) return;` silently no-opped every single time, with
// nothing visibly wrong. Fixed by never relying on a native dialog anywhere
// in this app -- an in-page modal instead.
//
// The frame is the shared openModalCard() (modal-card.js, 2026-12-12 -- it
// was rendered here with lit-html before, a copy of the same Bulma markup
// other dialogs had too). Mounted at the app level (`#confirmDialogRoot` in
// index.html), same reasoning as toastContainer/combiCrossDatasetPanelRoot --
// a confirm can be triggered from either pane, so it isn't owned by either
// pane's own DOM.
//
// Wrapped in an IIFE (2026-08-21) -- classic <script> tags share one global
// scope; only showConfirmDialog() is public (window.showConfirmDialog).
(function () {

const confirmDialogRoot = document.getElementById("confirmDialogRoot");

// Resolves true (confirmed) or false (cancelled/dismissed). `isDanger`
// switches the confirm button to Bulma's red "is-danger" color, for
// destructive confirmations (e.g. Unload with unsaved changes). Enter
// confirms, Escape cancels.
async function showConfirmDialog(message, { confirmLabel = "OK", cancelLabel = "Cancel", isDanger = false } = {}) {
  const { openModalCard } = await import("./modal-card.js");
  return new Promise((resolve) => {
    let result = false;
    const settle = (dialog, value) => {
      result = value;
      dialog.close();
    };
    openModalCard({
      title: "Confirm",
      className: "confirm-dialog-modal",
      body: message,
      buttons: [
        { label: confirmLabel, kind: isDanger ? "is-danger" : "is-link", onClick: (d) => settle(d, true) },
        { label: cancelLabel, onClick: (d) => settle(d, false) },
      ],
      onEnter: (d) => settle(d, true),
      onClose: () => resolve(result),
      mount: confirmDialogRoot,
    });
  });
}

window.showConfirmDialog = showConfirmDialog;

})();
