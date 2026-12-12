// The one modal dialog frame in this app (2026-12-12, replacing three
// hand-written copies: confirm-dialog.js, the private library's sample-bank
// dialog and the private SGX-2 editor's common/modal.js). Bulma's own
// `.modal` / `.modal-card` markup (vendor/bulma.min.css), plain DOM -- no
// lit-html, so any window and any add-on can use it.
//
// An ES module: `import { openModalCard } from "/modal-card.js"` (a classic
// script: `await import("./modal-card.js")`, as confirm-dialog.js does). The
// private module's windows get it too -- main.cpp falls back to this folder
// for a file their own frontend doesn't have.
//
//   const dialog = openModalCard({
//     title: "Confirm",
//     className: "confirm-dialog-modal",   // extra class on the .modal
//     body: "Text" | Node | (bodyEl) => {}, // filled into .modal-card-body
//     buttons: [{ label, kind: "is-link" | "is-danger" | "", onClick(dialog) }],
//     onEnter(dialog),                      // Enter key (optional)
//     onClose(),                            // once, however it closes
//     mount,                                // container (default document.body)
//   });
//   dialog.body / dialog.setTitle(text) / dialog.close()
//
// Escape, the X and the backdrop close it. Every frame carries `app-modal`
// (style.css: dark card colors, z-index).

export function openModalCard({
  title = "",
  className = "",
  body = "",
  buttons = [],
  onEnter = null,
  onClose = null,
  mount = null,
} = {}) {
  const doc = mount ? mount.ownerDocument : document;
  const root = doc.createElement("div");
  root.className = `modal is-active app-modal ${className}`.trim();
  root.innerHTML = `
    <div class="modal-background"></div>
    <div class="modal-card">
      <header class="modal-card-head">
        <p class="modal-card-title"></p>
        <button class="delete" aria-label="close" type="button"></button>
      </header>
      <section class="modal-card-body"></section>
    </div>`;
  const titleEl = root.querySelector(".modal-card-title");
  const bodyEl = root.querySelector(".modal-card-body");
  let closed = false;

  const dialog = {
    root,
    body: bodyEl,
    setTitle(text) {
      titleEl.textContent = text;
    },
    close() {
      if (closed) return;
      closed = true;
      doc.removeEventListener("keydown", onKey);
      root.remove();
      if (onClose) onClose();
    },
  };

  function onKey(ev) {
    if (ev.key === "Escape") dialog.close();
    else if (ev.key === "Enter" && onEnter) onEnter(dialog);
  }

  dialog.setTitle(title);
  if (typeof body === "function") body(bodyEl);
  else if (body instanceof doc.defaultView.Node) bodyEl.append(body);
  else bodyEl.textContent = String(body);

  if (buttons.length) {
    const foot = doc.createElement("footer");
    foot.className = "modal-card-foot";
    for (const { label, kind = "", onClick } of buttons) {
      const button = doc.createElement("button");
      button.type = "button";
      button.className = `button is-small ${kind}`.trim();
      button.textContent = label;
      button.addEventListener("click", () => (onClick ? onClick(dialog) : dialog.close()));
      foot.append(button);
    }
    root.querySelector(".modal-card").append(foot);
  }

  root.querySelector(".modal-background").addEventListener("click", () => dialog.close());
  root.querySelector(".delete").addEventListener("click", () => dialog.close());
  doc.addEventListener("keydown", onKey);
  (mount || doc.body).append(root);
  return dialog;
}
