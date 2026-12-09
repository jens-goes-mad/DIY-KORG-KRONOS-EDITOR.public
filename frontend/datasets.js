// Shared registry of currently-open datasets (loaded .PCG files), decoupled
// from any pane -- see docs/content/components/index.md's dataset section
// and STATE.md's "ARCHITECTURE" notes. Plain script (no build step, no ES
// modules -- matches every other frontend/*.js file), loaded before pane.js
// and the category renderer files in index.html so its functions are
// available as globals.
//
// The native bridge (or mock_bridge.js) is the single source of truth for
// which datasets exist; this module just caches the last listDatasets()
// result and notifies subscribers (each pane, and the Library view) whenever
// it's refreshed, so a file opened from one pane immediately shows up as a
// selectable option everywhere else too.

let datasetsCache = [];
const listeners = [];

async function refreshDatasets() {
  datasetsCache = await window.listDatasets();
  for (const listener of listeners) listener(datasetsCache);
  return datasetsCache;
}

// Registers `listener(datasets)`, called immediately with whatever's already
// cached, and again every time refreshDatasets() resolves (from anywhere --
// any pane opening/closing a file, not just this listener's own owner).
function onDatasetsChanged(listener) {
  listeners.push(listener);
  listener(datasetsCache);
}

// Add-on views (extension point, nothing in this repo registers one): an
// optional add-on calls registerPaneView({ id, label, mount(container,
// { paneId }), unmount?(container) }) and every pane's dataset selector then
// offers `label` after the open files. Choosing it hands the pane's content
// area to mount() instead of a dataset's tabs (pane.js's showView()).
const paneViews = [];
const paneViewListeners = [];

function registerPaneView(view) {
  if (paneViews.some((v) => v.id === view.id)) return;
  paneViews.push(view);
  for (const listener of paneViewListeners) listener(paneViews);
}

function onPaneViewsChanged(listener) {
  paneViewListeners.push(listener);
}

// Repopulates a <select> from the current dataset list, plus the registered
// add-on views (value "view:<id>"), preserving `currentValue` (a datasetId
// as a string -- <select> values are always strings -- or "view:<id>") if
// it's still present, otherwise falling back to the placeholder.
// Called by pane.js's createPane() for its own dataset-select.
function populateDatasetSelect(selectEl, datasets, currentValue) {
  selectEl.innerHTML = "";
  const placeholder = document.createElement("option");
  placeholder.value = "";
  placeholder.textContent = datasets.length === 0 ? "No files open" : "(select a dataset)";
  selectEl.appendChild(placeholder);
  const values = [];
  for (const d of datasets) {
    const opt = document.createElement("option");
    opt.value = String(d.datasetId);
    // Full path/name plus the dataset id, not a truncated/basename-only
    // label -- makes it unambiguous which dataset is which when two panes
    // (or several open files) could otherwise look similar at a glance.
    opt.textContent = `#${d.datasetId} — ${d.displayName}`;
    selectEl.appendChild(opt);
    values.push(opt.value);
  }
  for (const view of paneViews) {
    const opt = document.createElement("option");
    opt.value = `view:${view.id}`;
    opt.textContent = view.label;
    selectEl.appendChild(opt);
    values.push(opt.value);
  }
  selectEl.value = values.includes(currentValue) ? currentValue : "";
  selectEl.disabled = values.length === 0;
}
