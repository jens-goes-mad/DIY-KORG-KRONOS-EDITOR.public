// A collapsible titled section -- a Bulma .box whose heading toggles the body
// open/closed on click (styles: section.css). Shared by every window: the
// main window's panes (pane.js's Program/Combi filter box) load it as a
// classic <script>, ES modules (private common/section.js -> the control
// library, the library view, the SGX-2 window) import it for its side
// effect. Either way it only sets the one global below. Moved here from the
// private module 2026-12-13 so the dataset panes can use the same box.
//
// createSection(doc, title, { collapsed?, storageKey? }) -> { box, head, body, setCollapsed, isCollapsed }
//   box   -- the outer <div class="box sgx2-sec"> to place in the DOM
//   head  -- the clickable heading (append extras after the title)
//   body  -- the <div class="sgx2-sec-body"> to fill with content
//   If storageKey is given, the open/closed state persists in localStorage.
// (The "sgx2-" class names predate the move; kept, every window styles them.)

(function () {
  function createSection(doc, title, opts = {}) {
    const box = doc.createElement("div");
    box.className = "box sgx2-sec";
    box.style.padding = "10px 12px";

    const head = doc.createElement("p");
    head.className = "heading sgx2-sec-head";
    head.setAttribute("role", "button");
    head.setAttribute("tabindex", "0");
    head.textContent = title;

    const body = doc.createElement("div");
    body.className = "sgx2-sec-body";

    box.append(head, body);

    const key = opts.storageKey ? "sgx2.sec." + opts.storageKey : null;
    let collapsed = !!opts.collapsed;
    if (key) {
      try {
        const s = doc.defaultView.localStorage.getItem(key);
        if (s === "0" || s === "1") collapsed = s === "1";
      } catch { /* storage unavailable -- use the default */ }
    }

    function apply() {
      box.classList.toggle("is-collapsed", collapsed);
      head.setAttribute("aria-expanded", collapsed ? "false" : "true");
    }
    function setCollapsed(v) {
      collapsed = !!v;
      apply();
      if (key) {
        try { doc.defaultView.localStorage.setItem(key, collapsed ? "1" : "0"); } catch { /* ignore */ }
      }
    }
    apply();

    head.addEventListener("click", () => setCollapsed(!collapsed));
    head.addEventListener("keydown", (e) => {
      if (e.key === "Enter" || e.key === " ") { e.preventDefault(); setCollapsed(!collapsed); }
    });

    return { box, head, body, setCollapsed, isCollapsed: () => collapsed };
  }

  globalThis.createSection = createSection;
})();
