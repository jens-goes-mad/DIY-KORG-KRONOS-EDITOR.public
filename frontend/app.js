function setStatus(message) {
  document.getElementById("statusBar").textContent = message;
}

// A transient, auto-dismissing popup -- distinct from setStatus() above,
// which writes to the persistent bottom status bar (easy to miss, and
// overwritten by the next status message before a user necessarily reads
// it). Used for things that genuinely need to interrupt/get noticed in the
// moment, e.g. "another pane already has this open" -- see pane.js's
// toggleEditor(). `toastContainer` is one shared element (index.html) so
// toasts from either pane stack in the same place rather than each pane
// needing its own.
//
// Deliberately hand-rolled (~15 lines, no queueing/stacking-limit/action-
// button support) rather than pulling in a ready-made toast library --
// matches this project's no-extra-dependencies-until-actually-needed
// convention (see CLAUDE.md), and the one real use case so far doesn't
// need more than this. Worth revisiting if toast usage grows beyond simple
// single-line messages -- there are mature, small, generic JS toast libs
// (e.g. Notyf, Toastify) that would be a reasonable swap-in at that point
// rather than growing this by hand.
const toastContainer = document.getElementById("toastContainer");

// `isError` (2026-08-15) switches the toast to Bulma's semantic "danger"
// color instead of the default "warning" one (style.css's .toast-error),
// same "reuse Bulma's real color system" reasoning the default color
// already used -- reported directly that every toast, success or failure,
// looked identical, and that errors in general were easy to miss entirely
// when they only went to the persistent status bar (setStatus() above,
// whose own doc comment already admits this). No existing call site passed
// a second positional arg (grepped first to confirm), so this is a safe,
// non-breaking signature change from a bare `durationMs` number to an
// options object.
function showToast(message, { isError = false, durationMs = 3500 } = {}) {
  const toast = document.createElement("div");
  toast.className = isError ? "toast toast-error" : "toast";
  toast.textContent = message;
  toastContainer.appendChild(toast);

  // Added in a separate frame so the fade-in transition (style.css) actually
  // animates from the "not visible" state instead of starting already at
  // its end state (both classes present on the same frame == no visible
  // transition at all).
  requestAnimationFrame(() => toast.classList.add("toast-visible"));

  setTimeout(() => {
    toast.classList.remove("toast-visible");
    toast.addEventListener("transitionend", () => toast.remove(), { once: true });
  }, durationMs);
}

// The native app (choc_DesktopWindow.h) has no menu bar at all, so there's
// no OS-level Cmd+R/Ctrl+R reload the way a real browser tab gets for free
// -- without this, the only way to pick up a frontend/ change while testing
// (even a live-off-disk debug build, see main.cpp's loadFrontendResource())
// is fully quitting and relaunching the whole process, which is easy to
// forget and looks exactly like "my CSS/JS change isn't taking effect."
window.addEventListener("keydown", (ev) => {
  if ((ev.metaKey || ev.ctrlKey) && ev.key.toLowerCase() === "r") {
    ev.preventDefault();
    location.reload();
  }
});

const panes = {};

// Dropping within the same Set List (same dataset) swaps the two slots'
// contents (a reorder). Dropping onto a different Set List in the SAME
// dataset copies the source slot's content onto the destination slot,
// leaving the destination's slot positions untouched -- the Norton-
// Commander-style "copy between lists" interaction. Comparing dataset
// identity (not pane identity) is what makes two panes pointed at the same
// dataset behave like one shared document: dragging between them still
// resolves to the one underlying PcgFile. Neither writes anything back to
// disk yet (see STATE.md).
//
// Copying ACROSS two different datasets is deliberately blocked: a Song
// slot's bank/number is a physical-location reference into its OWN
// dataset's Program/Combi tables, not portable content -- copying it
// as-is into a different dataset could silently point at the wrong
// Program/Combi there (or nothing at all), since bank/number positions
// aren't guaranteed to mean the same thing across two different backups.
// This is the CMB/PRG physical-bank-position problem from the
// explore/sqlite-patch-datastore branch (see STATE.md's "EXPLORATION"
// section) -- revisit once that's solved, not before.
// `target.zone` (drag-and-drop.js's dropZoneForEvent()) is one of "on" (dropped
// mid-row -- copy over), "before"/"after" (dropped near a row's top/bottom
// edge -- insert, shifting the intervening range). Copy-over is a direct
// 1:1 slot overwrite -- safe by construction whether source and target are
// the same Set List or two different ones in the same dataset, so it's
// always a real byte-level write. Insert is Same-Set-List only: relocating
// an entry there is a pure rearrangement of the same 128 slots, safe by
// construction (nothing added or removed, see STATE.md's RFC). Cross-Set-
// List insert stays on the older copyEntry() path -- inserting into a
// *different*, already-full 128-slot Set List would have to evict
// something at its far end to make room, a real data-loss question
// deliberately not tackled yet.
async function onDropEntry(source, target) {
  // A Set List entry from an add-on (drag-and-drop.js's makeExternalDragSource()),
  // onto an empty slot only: its registered handler brings what the entry
  // plays and writes the slot (typically via startCombiCrossDatasetCopy()
  // with its own analyze/apply); every pane on that dataset refreshes after.
  if (source.external) {
    if (target.zone !== "on" || !looksLikeEmptySetlistName(target.label)) return;
    const handler = externalDropHandlers.get(source.external);
    if (!handler) {
      showToast(`Nothing handles a drop from "${source.external}".`, { isError: true });
      return;
    }
    await handler(source, {
      ...target,
      targetLabel: `slot ${kronosNumber(target.index)}`,
      dstPaneEl: target.paneEl,
      onApplied: async () => {
        for (const pane of Object.values(panes)) {
          if (pane.getCurrentDatasetId() !== target.datasetId) continue;
          await pane.refreshEntries();
          await pane.refreshLibrary();
        }
      },
    });
    return;
  }
  if (source.datasetId !== target.datasetId) {
    showToast(
      "Can't copy Set List slots between different datasets yet -- they reference physical Program/Combi " +
        "bank positions that aren't portable across datasets. See STATE.md's EXPLORATION section.",
      { isError: true }
    );
    return;
  }

  const sameList = source.setlistIndex === target.setlistIndex;
  let result;

  if (target.zone === "on") {
    // Copy over: target becomes an exact copy of source (name + params);
    // source stays unchanged. Real byte-level writes (getSongRecordBytes/
    // getNameRecordBytes/putSongRecordBytes/putNameRecordBytes) -- both
    // halves of a slot's data, since they live in separate SBK1/SDB1
    // records, see PcgFile.h's own doc comment on nameRecordBytes().
    if (sameList && source.index === target.index) return;
    // Refuse to overwrite a slot that's actually in use -- reported
    // directly (2026-09-04), same reasoning Combi's/Programs' own
    // onto-occupied refusal already has (TargetSlotOccupied/
    // looksLikeEmptyCombiName): a copy-over is silent and total (name +
    // every param, comment included), so landing on a used slot by
    // accident would destroy it with no undo anywhere in this app. `target.label`
    // is the row's own already-known display name (pane-setlist-editor.js's
    // `entry.label`) -- no extra bridge round-trip needed just to check this.
    // Reset the slot first (its own "⋯" menu) to make it a valid target again.
    if (!looksLikeEmptySetlistName(target.label)) {
      showToast(
        `Can't copy onto slot ${kronosNumber(target.index)} -- it's already in use. Reset it first, or drop onto an empty slot.`,
        { isError: true }
      );
      return;
    }
    const [srcParams, srcName] = await Promise.all([
      window.getSongRecordBytes(source.datasetId, source.setlistIndex, source.index),
      window.getNameRecordBytes(source.datasetId, source.setlistIndex, source.index),
    ]);
    if (!srcParams.ok || !srcName.ok) {
      showToast(`Copy failed: ${srcParams.ok ? srcName.error : srcParams.error}`, { isError: true });
      return;
    }
    const [putParams, putName] = await Promise.all([
      window.putSongRecordBytes(target.datasetId, target.setlistIndex, target.index, srcParams.bytes),
      window.putNameRecordBytes(target.datasetId, target.setlistIndex, target.index, srcName.bytes),
    ]);
    if (!putParams.ok || !putName.ok) {
      showToast(`Copy failed: ${putParams.ok ? putName.error : putParams.error}`, { isError: true });
      return;
    }
    // showToast, not setStatus -- same visibility fix already applied to
    // onDropProgram()'s own copy message (setStatus's own doc comment
    // admits it's easy to miss).
    showToast(`Copied slot ${kronosNumber(source.index)} -> slot ${kronosNumber(target.index)}.`);
  } else if (sameList) {
    // Insert: relocate source to just before/after target, shifting the
    // intervening range -- one native call (EditorBridge::reorderSongEntry),
    // not one bridge round-trip per shifted slot. reorderSongEntry() takes
    // the slot's FINAL resting index -- drag-and-drop.js's shared
    // finalIndexForInsert() converts the drop zone + target position into
    // that (see its own doc comment for why the raw target position isn't
    // enough on its own).
    let toIndex = finalIndexForInsert(target.zone, target.index, source.index);
    toIndex = Math.max(0, Math.min(toIndex, SETLIST_SONG_COUNT - 1));
    if (toIndex === source.index) return;  // no real move
    result = await window.reorderSongEntry(target.datasetId, target.setlistIndex, source.index, toIndex);
    if (!result.ok) {
      showToast(`Move failed: ${result.error}`, { isError: true });
      return;
    }
    setStatus(`Moved slot ${kronosNumber(source.index)} to position ${kronosNumber(toIndex)}.`);
  } else {
    result = await window.copyEntry(
      source.datasetId, source.setlistIndex, source.index,
      target.datasetId, target.setlistIndex, target.index
    );
    if (!result.ok) {
      showToast(`Copy failed: ${result.error}`, { isError: true });
      return;
    }
    setStatus(`Copied slot ${kronosNumber(source.index)} -> slot ${kronosNumber(target.index)}.`);
  }

  // Refresh every pane currently showing either affected dataset -- could be
  // 0, 1, or both panes (e.g. both pointed at the same dataset, exactly the
  // "shared gig Set List" case this refactor exists for).
  const affected = new Set([source.datasetId, target.datasetId]);
  for (const pane of Object.values(panes)) {
    if (affected.has(pane.getCurrentDatasetId())) await pane.refreshEntries();
  }
}

// Dragging a Program row onto another Program row COPIES its raw bytes into
// that slot -- same dataset or across two panes' different datasets both
// work (unlike Setlist's onDropEntry above, cross-dataset is fine here: a
// Program's bank/number isn't referenced by anything OUTSIDE its own
// dataset the way a Setlist slot or Combi Timbre is, so there's no dangling-
// reference risk to solve first -- see STATE.md's EXPLORATION section for
// why that distinction matters). The source is never touched -- only the
// destination's bridge call (EditorBridge::copyProgram(), which enforces
// matching engine type and an empty target slot -- see its own doc comment)
// can reject the whole thing. A byte-identical Program existing elsewhere in
// the destination dataset is NOT a rejection reason (2026-09-04, was one
// until reported directly as an unexplained restriction -- see
// PcgFile::copyProgramFrom()'s own doc comment).
async function onDropProgram(source, target) {
  if (source.external) {
    await onDropExternalProgram(source, target);
    return;
  }
  if (source.datasetId === target.datasetId && source.bank === target.bank && source.number === target.number) return;

  const result = await window.copyProgram(
    source.datasetId, source.bank, source.number,
    target.datasetId, target.bank, target.number
  );
  if (!result.ok) {
    showToast(`Copy failed: ${result.error}`, { isError: true });
    return;
  }
  // showToast, not setStatus -- reported directly (2026-09-04) that a
  // Program copy's own success message was easy to miss compared to
  // Combi's (pane-combi-editor.js's onDrop already uses showToast for
  // every one of its own outcomes). setStatus's own doc comment already
  // admits the same thing about itself.
  showToast(
    `Copied ${formatBankNumber({ isProgram: true, bank: source.bank, number: source.number })} -> ` +
      `${formatBankNumber({ isProgram: true, bank: target.bank, number: target.number })}.`
  );

  // Only the destination dataset's Programs table(s) can have changed -- a
  // copy never touches the source. Could be 0, 1, or both panes (e.g. both
  // pointed at the same destination dataset).
  for (const pane of Object.values(panes)) {
    if (pane.getCurrentDatasetId() === target.datasetId) await pane.refreshLibrary();
  }
}

// A Program dragged in from an add-on (drag-and-drop.js's
// makeExternalDragSource()): its registered handler does the write and
// reports back; the destination's tables refresh like after a plain copy.
async function onDropExternalProgram(source, target) {
  const handler = externalDropHandlers.get(source.external);
  if (!handler) {
    showToast(`Nothing handles a drop from "${source.external}".`, { isError: true });
    return;
  }
  const result = await handler(source, target);
  if (!result.ok) {
    showToast(result.error, { isError: true });
    return;
  }
  showToast(result.message);
  for (const pane of Object.values(panes)) {
    if (pane.getCurrentDatasetId() === target.datasetId) await pane.refreshLibrary();
  }
}

// Shift+drag a Program row onto another SWAPS their entire content instead
// of copying (pane-program-editor.js's own dragover/drop handlers pick
// this vs. onDropProgram above based on ev.shiftKey at drop time, with a
// "move" vs. "copy" cursor hint during the drag itself). Originally built
// per direct request because copyProgram()'s own DuplicateExists guard made
// a plain copy meaningless between two slots that were BOTH genuinely empty
// ("Init Program" -- every one is byte-identical to every other one, so
// copying one onto another always tripped it) -- that guard is gone now
// (2026-09-04, see PcgFile::copyProgramFrom()'s own doc comment), so a swap
// stays the only way to handle the case it's STILL needed for: exchanging
// two occupied slots holding genuinely DIFFERENT content without losing
// either one's own position -- see EditorBridge::swapProgram()'s own doc
// comment. Same-dataset only (unlike onDropProgram's copy, which
// works across datasets too) -- PcgFile::swapPrograms() itself refuses a
// cross-dataset call, checked here first for a clearer message than
// letting the bridge round-trip just to reject it.
async function onSwapProgram(source, target) {
  if (source.datasetId !== target.datasetId) {
    showToast("Can't swap Programs between different datasets -- drag without Shift to copy instead.", { isError: true });
    return;
  }
  if (source.bank === target.bank && source.number === target.number) return;

  const result = await window.swapProgram(source.datasetId, source.bank, source.number, target.bank, target.number);
  if (!result.ok) {
    showToast(`Swap failed: ${result.error}`, { isError: true });
    return;
  }
  showToast(
    `Swapped ${formatBankNumber({ isProgram: true, bank: source.bank, number: source.number })} <-> ` +
      `${formatBankNumber({ isProgram: true, bank: target.bank, number: target.number })} -- ` +
      `repointed ${result.setlistRefsRepointed} Set List slot(s), ${result.combiRefsRepointed} Combi Timbre(s)` +
      (result.combiRefsSkipped ? `, skipped ${result.combiRefsSkipped} Combi Timbre(s) (unconfirmed bank)` : "")
  );

  // Both positions are in the SAME dataset (checked above). A swap can
  // repoint Set List slots too (unlike a copy), so the Setlist tab needs
  // refreshing as well when that happened, not just the Library tables.
  await refreshPanesAfterProgramRearrange(target.datasetId, result.setlistRefsRepointed);
}

// Refreshes every pane currently showing `datasetId` after a Program
// swap/move/compact -- same "which panes need refreshing" pattern
// onDropProgram/onCopySetlist already use. The Setlist tab only when Set
// List slots were actually repointed.
async function refreshPanesAfterProgramRearrange(datasetId, setlistRefsRepointed) {
  for (const pane of Object.values(panes)) {
    if (pane.getCurrentDatasetId() === datasetId) {
      await pane.refreshLibrary();
      if (setlistRefsRepointed > 0) await pane.refreshEntries();
    }
  }
}

// "Compact bank" (a Program row's menu, pane-program-editor.js -- which
// asks for confirmation first): every real Program in `bank` moves up, all
// empty slots end up at the end (PcgFile::compactProgramBank()).
async function onCompactProgramBank(datasetId, bank) {
  const result = await window.compactProgramBank(datasetId, bank);
  const bankName = PROGRAM_BANK_NAMES[bank];
  if (!result.ok) {
    showToast(`Compact failed: ${result.error}`, { isError: true });
    return;
  }
  if (result.moved === 0) {
    showToast(`${bankName} is already compact.`);
    return;
  }
  showToast(
    `Compacted ${bankName} -- moved ${result.moved} Program(s), repointed ${result.setlistRefsRepointed} Set List ` +
      `slot(s), ${result.combiRefsRepointed} Combi Timbre(s)`
  );
  await refreshPanesAfterProgramRearrange(datasetId, result.setlistRefsRepointed);
}

// A greyed-out Program bank button's "Init bank as HD-1/EXi"
// (pane-program-editor.js, which confirms first): adds the bank with 128
// Init Programs (EditorBridge::addProgramBank()). The whole file was re-read,
// so every pane showing it reads it again.
async function onAddProgramBank(datasetId, bank, bankType) {
  const result = await window.addProgramBank(datasetId, bank, bankType);
  if (!result.ok) {
    showToast(`Couldn't add ${PROGRAM_BANK_NAMES[bank]}: ${result.error}`, { isError: true });
    return;
  }
  showToast(`Added ${PROGRAM_BANK_NAMES[bank]} as an ${programBankTypeName(bankType)} bank with 128 Init Programs.`);
  for (const pane of Object.values(panes)) {
    if (pane.getCurrentDatasetId() === datasetId) await pane.refreshAfterBankAdded();
  }
}

// The Programs header menu's "Copy visible entries to the other pane"
// (pane-program-editor.js, which asks where): all of them in one call, all
// or nothing (EditorBridge::copyPrograms()). `programs` are the rows copied,
// in placement order, for naming a refused one.
async function onCopyPrograms(srcDatasetId, dstDatasetId, programs, placements) {
  const result = await window.copyPrograms(srcDatasetId, dstDatasetId, placements);
  if (!result.ok) {
    const failed = programs[result.failedIndex];
    const where = failed
      ? ` at ${formatBankNumber({ isProgram: true, bank: failed.bank, number: failed.number })} "${failed.name}"` +
        (result.failedDstNumber >= 0
          ? ` -> ${formatBankNumber({ isProgram: true, bank: placements[result.failedIndex].dstBank, number: result.failedDstNumber })}`
          : "")
      : "";
    showToast(`Nothing copied -- refused${where}: ${result.error}`, { isError: true });
    return;
  }
  const first = result.copied[0];
  const last = result.copied[result.copied.length - 1];
  const label = (c) => formatBankNumber({ isProgram: true, bank: c.dstBank, number: c.dstNumber });
  showToast(`Copied ${result.copied.length} Program(s) to the other pane's file` +
    (result.copied.length === 1 ? ` (${label(first)}).` : ` (${label(first)} .. ${label(last)}).`));
  for (const pane of Object.values(panes)) {
    if (pane.getCurrentDatasetId() === dstDatasetId) await pane.refreshLibrary();
  }
}

// Drop a Program row BEFORE/AFTER another one (pane-program-editor.js's own
// makeRowDraggable() classify() rejects this gesture outright for a
// cross-dataset or engine-type-mismatched drag, so `target` is always the
// same dataset and engine type as `source` by the time this runs) -- same
// bank shifts the intervening range (PcgFile::moveProgramWithinBank()), a
// different bank overwrites the target and refills the vacated source with
// the shipped Init Program template (PcgFile::moveProgramToBank()) --
// there's no "shift" concept spanning two independent banks' arrays, so
// before/after collapses to the same as landing directly on the target once
// a bank boundary is crossed, same reasoning Combi's own move-to-bank uses
// (pane-combi-editor.js). `target.zone`/`target.number` come straight from
// makeRowDraggable()'s own onDrop() callback.
async function onMoveProgram(source, target) {
  const sourceLabel = formatBankNumber({ isProgram: true, bank: source.bank, number: source.number });
  let result, description;

  if (source.bank === target.bank) {
    const toNumber = finalIndexForInsert(target.zone, target.number, source.number);
    if (toNumber === source.number) return;  // adjacent drop -- no real move
    result = await window.moveProgramWithinBank(target.datasetId, target.bank, source.number, toNumber);
    description = `Moved ${sourceLabel} to position ${kronosNumber(toNumber)}`;
  } else {
    const targetLabel = formatBankNumber({ isProgram: true, bank: target.bank, number: target.number });
    result = await window.moveProgramToBank(target.datasetId, source.bank, source.number, target.bank, target.number);
    description = `Moved ${sourceLabel} -> ${targetLabel}, overwriting it`;
  }

  if (!result.ok) {
    showToast(`Move failed: ${result.error}`, { isError: true });
    return;
  }
  showToast(
    `${description} -- repointed ${result.setlistRefsRepointed} Set List slot(s), ${result.combiRefsRepointed} Combi Timbre(s)` +
      (result.combiRefsSkipped ? `, skipped ${result.combiRefsSkipped} Combi Timbre(s) (unconfirmed bank)` : "")
  );

  // A move can repoint Set List slots too, same as a swap.
  await refreshPanesAfterProgramRearrange(target.datasetId, result.setlistRefsRepointed);
}

// The Setlist header menu's "Copy entire Setlist"/"Copy entries" to the
// opposite pane (pane-setlist-editor.js, which confirms first): overwrites
// the opposite pane's Set List slots with this pane's, in one native call
// (EditorBridge::copySetlistEntries -> PcgFile::copySetlist()). `slots` is
// null for all of them, else the slot indices to copy, each to the same
// slot. Only offered when both panes show the same dataset with two
// different Set Lists (oppositeCopyTarget()), so unlike onDropEntry above
// there's no cross-dataset case to reject here.
async function onCopySetlist(source, target, slots = null) {
  const result = slots
    ? await window.copySetlistEntries(source.datasetId, source.setlistIndex, target.setlistIndex, slots)
    : await window.copySetlistEntries(source.datasetId, source.setlistIndex, target.setlistIndex);
  if (!result.ok) {
    showToast(`Copy Set List failed: ${result.error}`, { isError: true });
    return;
  }
  const what = slots ? `${slots.length} entries` : "all slots";
  showToast(`Copied ${what} of Set List ${kronosNumber(source.setlistIndex)} to Set List ${kronosNumber(target.setlistIndex)}.`);

  // Only the destination Set List's content changed -- a pane showing it
  // reloads with its slot editors closed (they'd hold the old bytes); any
  // other pane on the same dataset just re-reads its entries.
  for (const pane of Object.values(panes)) {
    if (pane.getCurrentDatasetId() !== target.datasetId) continue;
    if (pane.getCurrentSetlistIndex() === target.setlistIndex) await pane.reloadSetlistAfterBulkWrite();
    else await pane.refreshEntries();
  }
}

document.querySelectorAll(".pane").forEach((root) => {
  const paneId = root.dataset.pane;
  panes[paneId] = createPane(paneId, root, {
    onDropEntry,
    onDropProgram,
    onSwapProgram,
    onMoveProgram,
    onCompactProgramBank,
    onAddProgramBank,
    onCopyPrograms,
    onCopySetlist,
    // Lazy on purpose -- at THIS point in the forEach loop, the opposite
    // pane may not exist in `panes` yet (both panes are created in the same
    // loop). Evaluated only when actually called (pane.js's
    // updateCopyButtonState()/copySetlistButton click), by which point both
    // panes are always present.
    getOpposite: () => panes[paneId === "A" ? "B" : "A"],
    log: setStatus,
    showToast,
  });
});

// "Swap panes" (topbar) -- purely a DOM reorder: physically swaps the two
// <section class="pane"> elements' positions in .panes, which is all Bulma's
// flex-based .columns grid needs to visually flip which side shows what.
// Deliberately NOT a data/state swap -- each pane's `paneId` ("A"/"B") stays
// attached to the same element and is only ever used as a label (status log
// prefixes, the cross-pane slot-edit lock in pane.js), never to decide
// left/right, so moving the element is enough and there's no hidden state
// anywhere else that would need to follow along.
function swapPanes() {
  const panesEl = document.querySelector(".panes");
  const sections = panesEl.querySelectorAll(".pane");
  if (sections.length !== 2) return;
  panesEl.insertBefore(sections[1], sections[0]);
}

document.querySelector(".swap-panes-button").addEventListener("click", swapPanes);

// Left-only/Both/Right-only pane visibility (topbar-adjacent toolbar,
// index.html) -- purely a display toggle via a class on .panes (see
// style.css's structural :first-of-type/:last-of-type rules, which key off
// visual position, not paneId, so this stays correct across swapPanes()
// either order). "both" is the default/no-class state. Single-select, same
// is-link-active-button convention as the bank-filter buttons
// (pane.js's renderBankFilterRow()) -- just three fixed buttons here,
// not data-driven, so no need for that helper's full generality.
const panesEl = document.querySelector(".panes");
const visibilityButtons = document.querySelectorAll(".pane-visibility-button");
function setPaneVisibility(visibility) {
  panesEl.classList.toggle("show-only-left", visibility === "left");
  panesEl.classList.toggle("show-only-right", visibility === "right");
  visibilityButtons.forEach((btn) => btn.classList.toggle("is-link", btn.dataset.visibility === visibility));
}
visibilityButtons.forEach((btn) => btn.addEventListener("click", () => setPaneVisibility(btn.dataset.visibility)));

refreshDatasets();  // so every pane's selectors have data as soon as the bridge is ready

// A single, global Open button (topbar) rather than one per pane -- opening
// a file isn't inherently "for" any particular pane (a dataset is decoupled
// from panes, see EditorBridge.h), so one control is enough. Once opened, it
// lands in the first empty pane (A checked before B) purely for convenience;
// if both panes already show something, the dataset still becomes available
// in either pane's selector via refreshDatasets() below, just not auto-shown.
const openFileButton = document.querySelector(".open-file-button");
const topbarLoading = document.querySelector(".topbar-loading");
const topbarLoadingText = document.querySelector(".topbar-loading-text");

// Shows a freshly opened dataset (`result` = an open-file bridge result with ok:true):
// the first empty pane takes it (A before B); otherwise it is only available from the
// panes' dataset selectors. Shared by the Open button and the command-line files.
async function showOpenedDataset(result) {
  if (result.alreadyOpen) setStatus(`${result.displayName} is already open -- showing the existing dataset.`);
  await refreshDatasets();  // every pane's selector learns about the (possibly new) dataset first
  const targetPane = Object.values(panes).find((pane) => pane.isEmpty());
  if (targetPane) {
    await targetPane.loadDataset(result.datasetId, result.displayName);
  } else if (!result.alreadyOpen) {
    setStatus(`Opened ${result.displayName} -- pick it from a pane's dataset selector to view it (both panes already show something).`);
  }
}

openFileButton.addEventListener("click", async () => {
  // Genuinely blocking today -- showOpenFileDialog()'s runModal() is
  // native-modal (expected, normal dialog behavior), and once a path comes
  // back the read itself is still the same synchronous PcgFile::load() as
  // openFile() -- no chunking/progress reporting yet (see STATE.md's
  // EXPLORATION section's Phase 2 for that). So this spinner is mostly
  // cosmetic for now: the bridge call blocks the whole native side,
  // including the JS engine, so there's no guarantee the browser gets to
  // paint it before that block starts -- a real fix needs Phase 2's
  // backgrounded read.
  topbarLoadingText.textContent = "Loading...";
  topbarLoading.hidden = false;
  try {
    const result = await window.openFileDialog();
    if (result.cancelled) return;  // user closed the dialog -- not an error, nothing to log
    if (!result.ok) {
      showToast(result.error, { isError: true });
      return;
    }
    await showOpenedDataset(result);
  } catch (err) {
    showToast(String(err), { isError: true });
  } finally {
    topbarLoading.hidden = true;
  }
});

// Files given on the command line (`./build/kronos_editor a.PCG b.PCG ...`, see
// src/main.cpp): opened one after another as soon as the app is up, so the first two
// fill the left and right pane without going through the Open dialog. The native side
// only binds getStartupFiles() in the real app -- plain-browser dev (mock_bridge.js)
// has none, and simply opens nothing.
//
// A pending screenshot scene (`--scene`, see scene-runner.js) takes over startup
// instead: it decides itself which datasets are open where.
//
// Once startup is done, an "editor-ready" event on window hands extensions
// (an optional private module's scripts) `openDataset(path)` -- the same way
// in as a startup file: opened, shown in a pane, a toast if it fails;
// resolves to whether it opened. The same detail stays in window.editorReady
// for a script that arrives after the event.
async function openDatasetFromPath(path) {
  topbarLoadingText.textContent = `Loading ${path.split(/[\\/]/).pop()}...`;
  topbarLoading.hidden = false;
  try {
    const result = await window.openFile(path);
    if (!result.ok) {
      showToast(`${path}: ${result.error}`, { isError: true });
      return false;
    }
    await showOpenedDataset(result);
    return true;
  } catch (err) {
    showToast(String(err), { isError: true });
    return false;
  } finally {
    topbarLoading.hidden = true;
  }
}

(async () => {
  if (typeof window.getPendingScene === "function") {
    const pending = await window.getPendingScene();
    if (pending) {
      await runScene(pending, { panes, refreshDatasets, setPaneVisibility, swapPanes });
      return;
    }
  }
  if (typeof window.getStartupFiles === "function") {
    let files = [];
    try {
      files = await window.getStartupFiles();
    } catch (err) {
      files = [];
    }
    for (const path of files) await openDatasetFromPath(path);
  }
  window.editorReady = { openDataset: openDatasetFromPath };
  window.dispatchEvent(new CustomEvent("editor-ready", { detail: window.editorReady }));
})();

// Called from native code (src/main.cpp's own closeRequested handler, via
// evaluateJavascript()) the instant the user tries to close THIS window
// specifically -- the title-bar button, or Cmd+W -- AND at least one open
// dataset has unsaved changes -- native code already checked that part
// (EditorBridge::anyDatasetDirty(), across every dataset in every pane of
// every window, not just this one) before ever calling this, so this
// function's only job is showing the dialog and acting on the answer.
// window.confirmQuitAndClose() (bound per-window in main.cpp) is what
// actually lets the close through for real -- native code otherwise
// vetoes EVERY close attempt outright while closeRequested is set, so
// doing nothing here (the Cancel/dismiss path) correctly leaves the
// window exactly as it was, nothing lost.
//
// Deliberately NOT what fires for Cmd+Q / the app's own Quit menu item /
// an AppleScript `quit` Apple Event -- confirmed the hard way (2026-08-26,
// see STATE.md) that those go through a COMPLETELY SEPARATE native gate
// (-[NSApplication terminate:], macOS-only), which calls
// window.confirmAppQuitRequested() below instead.
//
// window.showConfirmDialog() (confirm-dialog.js), NOT window.confirm() --
// same reason pane.js's own Unload button uses it: WKWebView silently
// drops native JS confirm() dialogs under CHOC's WebView here.
window.confirmQuitRequested = async () => {
  const confirmed = await window.showConfirmDialog("You have unsaved changes. Quit without saving?", {
    confirmLabel: "Quit Without Saving",
    isDanger: true,
  });
  if (!confirmed) return;
  await window.confirmQuitAndClose();
};

// The app-level counterpart of confirmQuitRequested() above -- called from
// native code's own applicationShouldTerminate: delegate (main.cpp,
// macOS-only) for Cmd+Q / the Quit menu item / Dock "Quit" / an AppleScript
// `quit` Apple Event, once it's already established something is unsaved.
// Same dialog, same wording -- from the user's perspective this is the
// exact same question confirmQuitRequested() asks, just reached from a
// different native gesture. The two native-side replies are NOT
// symmetric, though: confirmAppQuitAndTerminate() ends the whole app (all
// windows, not just one), and the Cancel/dismiss path here MUST explicitly
// reply "don't terminate" (cancelAppQuitReply()) -- unlike
// confirmQuitRequested() above, where doing nothing is enough (nothing
// native is left waiting on an answer over there), a rejected
// applicationShouldTerminate: leaves Cocoa BLOCKED expecting exactly one
// reply, and never sending one would leave the app stuck looking like
// it's still quitting.
window.confirmAppQuitRequested = async () => {
  const confirmed = await window.showConfirmDialog("You have unsaved changes. Quit without saving?", {
    confirmLabel: "Quit Without Saving",
    isDanger: true,
  });
  if (confirmed) {
    await window.confirmAppQuitAndTerminate();
  } else {
    await window.cancelAppQuitReply();
  }
};

// The Settings (gear) button (index.html's topbar) -- only ever shown when
// the optional private companion module is actually linked into this
// build. `window.hasPrivateModule` is bound per-window by the private
// module's own registerPrivateEditorExtensions() (Sgx2Editor.cpp) --
// existing at all (not its return value) IS the "is this a private build"
// signal, same "does this binding exist" pattern pane-program-editor.js's
// openSgx2Editor() already uses for window.openSgx2EditorWindow, just
// gating a whole button's visibility here instead of one click's outcome.
// A public build never gets this binding, so the button stays hidden
// (index.html's own default) and nothing here ever runs. Toggles the MIDI
// Settings sidebar (midi-settings-panel.js) -- a plain, synchronous open/
// close, not a window.openXyz()-style async native call, since (2026-08-28,
// per direct feedback) this no longer opens a second native window at all.
if (typeof window.hasPrivateModule === "function") {
  const settingsButton = document.querySelector(".settings-button");
  settingsButton.hidden = false;
  settingsButton.addEventListener("click", () => window.toggleMidiSettingsPanel());
}

// The "i" Usage Guide button (index.html's topbar, 2026-09-05) -- always
// visible, no private-module gate (unlike Settings above): opens
// frontend/help.html in its own top-level window (main.cpp's
// createEditorWindow(), bound as window.openUsageGuideWindow), a real native
// window rather than a modal so it can sit on a second screen while working.
// main.cpp's own binding brings the existing window to front on a repeat
// click rather than opening a second one. The typeof guard (same pattern
// pane-program-editor.js's openSgx2Editor() uses) only ever matters in
// plain-browser/mock_bridge.js mode -- a bare page has no way to open a
// second real native window at all, so this shows a clear toast there
// instead of throwing.
document.querySelector(".usage-guide-button").addEventListener("click", () => {
  if (typeof window.openUsageGuideWindow !== "function") {
    showToast("Usage Guide: not available in plain-browser mode -- run the native app.", { isError: true });
    return;
  }
  window.openUsageGuideWindow();
});

// Cross-dataset Program duplicate finder (cross-dataset-duplicates-panel.js,
// STATE.md entry 89) -- always visible, no private-module gate, same
// "plain, synchronous open/close" toggle as the MIDI Settings button above
// rather than a window.openXyz()-style async native call.
document.querySelector(".cross-dataset-duplicates-button").addEventListener("click", () => {
  window.toggleCrossDatasetDuplicatesPanel();
});
