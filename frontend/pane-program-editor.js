// The Programs and Duplicates categories' own renderers -- both operate
// purely on Program bytes/references (Duplicates never touches a Combi
// directly, even though resolving a duplicate can repoint a Combi Timbre
// reference as a side effect -- see PcgFile::resolveDuplicates()'s own doc
// comment), so both live here together rather than splitting Duplicates into
// its own file. pane.js's createLibraryPanels() (the shared Programs/Combis/
// Duplicates tab coordinator -- filter input, load()/onDatasetChanged()
// orchestration, tab switching) instantiates createProgramsPanel()/
// createDuplicatesPanel() below and wires them together with pane-combi-
// editor.js's createCombisPanel(), the same way createPane() composes
// createSetlistPanel() (pane-setlist-editor.js) and createLibraryPanels()
// (pane.js) themselves. Split out of what was then library.js (2026-08-14),
// continuing the same file-per-editor direction pane-setlist-editor.js
// started -- pane-combi-editor.js (renamed from library.js the same day,
// once nothing Program-related was left in it) completes the split.

// One usage list in an expanded row (a Program's "Set List usage" / "Combi
// usage"): a heading, then one jump button per item -- or `emptyText`.
// items: [{ label, title, inactive, onJump(ev) }] (stopPropagation is done
// here, so the jump doesn't also toggle the row). Shared by this file's
// Programs table and any other Program list (an add-on's, e.g. the private
// library's view), so both look and behave the same.
function buildUsageList(heading, emptyText, items) {
  const wrap = document.createElement("div");
  const head = document.createElement("div");
  head.className = "usage-heading";
  head.textContent = heading;
  wrap.appendChild(head);
  if (items.length === 0) {
    const none = document.createElement("div");
    none.className = "usage-empty";
    none.textContent = emptyText;
    wrap.appendChild(none);
    return wrap;
  }
  const list = document.createElement("ul");
  list.className = "usage-list";
  for (const item of items) {
    const li = document.createElement("li");
    const btn = document.createElement("button");
    btn.type = "button";
    btn.className = "button is-small bank-jump-button usage-jump-button";
    if (item.inactive) btn.classList.add("timbre-inactive-ref");
    btn.textContent = item.label;
    btn.title = item.title || "";
    btn.addEventListener("click", (ev) => {
      ev.stopPropagation();
      item.onJump(ev);
    });
    li.appendChild(btn);
    list.appendChild(li);
  }
  wrap.appendChild(list);
  return wrap;
}

// The multisamples an HD-1 Program's zones play, as information (format
// doc §5.8; names from multisample-names.js). Nothing for an EXi Program
// (oscillatorMode -1: its record holds other data there); Drums modes play
// Drum Kits, which aren't decoded. Shared like buildUsageList() above
// (the private library's Program row shows its stored records' samples).
const OSCILLATOR_MODE_NAMES = { 0: "Single", 1: "Double", 2: "Drums", 5: "Double Drums" };
function buildSampleList(samples) {
  const wrap = document.createElement("div");
  if (samples.oscillatorMode < 0) return wrap;
  const mode = OSCILLATOR_MODE_NAMES[samples.oscillatorMode] || `mode ${samples.oscillatorMode}`;
  const heading = document.createElement("div");
  heading.className = "usage-heading";
  wrap.appendChild(heading);
  if (samples.zones.length === 0) {
    heading.textContent =
      samples.oscillatorMode === 2 || samples.oscillatorMode === 5
        ? `Samples (${mode}): plays Drum Kits -- not decoded yet`
        : `Samples (${mode}): none`;
    return wrap;
  }
  heading.textContent = `Samples (${mode}):`;
  const list = document.createElement("ul");
  list.className = "usage-list timbre-list";
  for (const z of samples.zones) {
    const li = document.createElement("li");
    const label = document.createElement("span");
    label.className = "timbre-label sample-zone-label";
    label.textContent = `OSC${z.oscillator + 1} Zone ${z.zone + 1}:`;
    const { text, title, status } = formatPlayedMultisample(z);
    const ref = document.createElement("span");
    ref.textContent = text;
    if (title) ref.title = title;
    li.append(label, ref);
    if (status) {
      const mark = document.createElement("span");
      mark.className = `sample-bank-status is-${status}`;
      mark.textContent = status;
      mark.title = SAMPLE_BANK_STATUS_TITLES[status];
      li.append(mark);
    }
    list.appendChild(li);
  }
  wrap.appendChild(list);
  return wrap;
}

// Programs table: filter/search + per-bank filter buttons (elements.
// bankFilterRow/selectControlRow -- the shared coordinator in pane.js owns
// their surrounding DOM/show-hide, this just renders INTO them), one row per
// Program with an expandable Set List/Combi usage row, and Program-to-
// Program drag-and-drop (copy raw bytes into another slot, same dataset or a
// different pane's -- see onDropProgram in app.js and PcgFile::
// copyProgramFrom()'s own doc comment for the validation guards).
//
// `elements` are DOM containers the coordinator already created and
// positions/shows-hides; this function only ever renders INTO them, never
// creates or toggles their visibility itself -- mirrors how
// createSetlistPanel() is handed its own `container` to fill.
// `callbacks.getFilterText()` reads the ONE filter input shared across
// Programs/Combis/Duplicates (typing there keeps filtering whichever tab is
// currently showing) -- owned by the coordinator, not this panel, so it's a
// getter rather than this panel's own state. `callbacks.getSlotFilter()` is
// the same idea for the coordinator's "Cross Dataset" dropdown: a Set of slot
// keys to keep, or null.
function createProgramsPanel(
  { panelTable, bankFilterRow, selectControlRow },
  { getDatasetId, getFilterText, getSlotFilter, getProgramBankType, onDropProgram, onSwapProgram, onMoveProgram, onCompactProgramBank, onAddProgramBank, getOppositeDatasetId, onCopyPrograms, onJumpToSetlist, onJumpToInstrument, log, showToast }
) {
  let programs = [];
  let expandedProgramKey = null;  // `${bank}-${number}` of the one expanded usage row, if any
  // Bank-filter state -- `present` is which bank indices actually have
  // entries in the current dataset (recomputed on every fetch), `filter` is
  // which of those are currently "pressed" (shown), independently user-
  // toggleable. Only reset to match `present` (show everything) on a
  // genuinely new dataset (onDatasetChanged()) -- a same-dataset refresh
  // (refresh()) keeps whatever the user had filtered to instead.
  let programPresentBanks = new Set();
  let programBankFilter = new Set();
  // "Filter Init Programs" (beside None/All/Invert, 2026-12-19): hides the
  // empty slots. By name, looksLikeEmptyProgramName() -- the Kronos's "Init
  // Program"/"Init EXi Program" and this app's "- Init Program (HD1/EXi) -"
  // alike. Not by content: Init records differ between files (of 377 Init
  // slots in one real backup only 170 match the known Init bytes, Korg's
  // Kronos 2 PRELOAD 0 of 192), and one real backup has an unchanged Init
  // record named "6882489" -- named, so it's a Program to its owner. Kept
  // across dataset changes, like the name filter.
  let hideInitPrograms = false;

  // Experimental (see STATE.md's multi-window entry) -- opens a separate
  // native window (main.cpp's createEditorWindow(), triggered via
  // window.openSgx2EditorWindow()) for exactly this Program's SGX-2 data.
  // `label` (no bankType passed to formatBankNumber -- see its own doc
  // comment for the ", (EXi)" suffix that would otherwise duplicate what
  // the Type button itself already says) becomes the window's title,
  // between "Editor" and "(experimental)", so several open SGX-2 windows
  // stay distinguishable from each other. The bridge itself (main.cpp) is
  // what actually prevents two windows opening for the SAME Program --
  // this just passes the (datasetId, bank, number) key through; if a
  // window for it is already open, the bridge brings that one to front
  // instead of creating a duplicate. window.openSgx2EditorWindow only
  // exists at all when the private companion submodule (private/diy-korg-
  // kronos-editor) was actually compiled in -- main.cpp binds it inside an
  // `#ifdef EDITOR_HAS_SGX2_MODULE` guard, itself set only when that
  // submodule's own CMakeLists.txt was found (see the root CMakeLists.txt
  // and STATE.md's repo-split entry). Every public build (no access to the
  // private repo) never binds it, so it's simply undefined here rather
  // than present-but-broken -- checked directly, per direct request, so a
  // click shows a clear toast instead of throwing or silently doing
  // nothing.
  async function openSgx2Editor(p) {
    if (typeof window.openSgx2EditorWindow !== "function") {
      showToast("SGX-2 editor: feature not available in this build.", { isError: true });
      return;
    }
    const label = formatBankNumber({ isProgram: true, bank: p.bank, number: p.number });
    const result = await window.openSgx2EditorWindow(getDatasetId(), p.bank, p.number, label);
    if (result && result.ok === false) showToast(result.error, { isError: true });
  }

  // A Program row's "more actions" menu -- currently just "Reset entry",
  // reachable via the row's own menuCell() button (below) or a right-click
  // anywhere on the row. Chosen over a per-bank-header button (2026-08-20
  // discussion): the bank filter buttons already make it unclear which
  // banks are even showing, and a bank-level action would only make that
  // worse, whereas a per-row menu sits on the exact slot it affects
  // regardless of filter state. Both the menu's scaffolding
  // (pane.js's showRowContextMenu()) and the button/column that opens it
  // (pane.js's menuCell()) are shared with pane-combi-editor.js's own
  // "Reset entry" -- see the row loop below for where the item list itself
  // (just `resetEntry` today) is built once and handed to both.

  // Writes this slot's bank-matching Init Program template over it (see
  // EditorBridge::resetProgram()'s own doc comment) -- unlike Duplicates'
  // "resolve" action, nothing else in the file is repointed: anything
  // already referencing this slot keeps pointing at it, now showing the
  // reset content. Confirmed first (isDanger: true) since it can't be
  // undone -- no undo/rollback exists anywhere else in this app either.
  async function resetEntry(p) {
    const label = formatBankNumber({ isProgram: true, bank: p.bank, number: p.number });
    const confirmed = await window.showConfirmDialog(
      `Reset ${label} ("${p.name || "(empty)"}") to its bank's factory Init Program? This can't be undone.`,
      { confirmLabel: "Reset", isDanger: true }
    );
    if (!confirmed) return;
    const result = await window.resetProgram(getDatasetId(), p.bank, p.number);
    if (!result.ok) {
      showToast(`Reset failed: ${result.error}`, { isError: true });
      return;
    }
    log(`[Library:Programs] Reset ${label} to its bank's Init Program.`);
    await refresh();
  }

  // Header row's "Reset all entries" -- the visible rows only, see pane.js's
  // resetVisibleEntries().
  async function resetAllEntries(rows) {
    const done = await resetVisibleEntries(rows, {
      labelOf: (p) => formatBankNumber({ isProgram: true, bank: p.bank, number: p.number }),
      resetOne: (p) => window.resetProgram(getDatasetId(), p.bank, p.number),
      showToast,
    });
    if (done === 0) return;
    log(`[Library:Programs] Reset ${done} of ${rows.length} Programs to their bank's Init Program.`);
    await refresh();
  }

  // Row menu's "Compact bank" -- confirms with this bank's counts (from the
  // full list, not just the filtered rows: a compact always moves the whole
  // bank), then app.js's onCompactProgramBank() does the write + refresh.
  async function compactBank(bank) {
    const inBank = programs.filter((p) => p.bank === bank);
    const empty = inBank.filter((p) => looksLikeEmptyProgramName(p.name)).length;
    const bankName = PROGRAM_BANK_NAMES[bank];
    const confirmed = await window.showConfirmDialog(
      `Compact ${bankName}? Its ${inBank.length - empty} Programs move up in their current order, so its ${empty} ` +
        "empty slots end up at the end of the bank. Set List and Combi references follow their Programs. " +
        "This can't be undone.",
      { confirmLabel: "Compact", isDanger: true }
    );
    if (!confirmed) return;
    log(`[Library:Programs] Compacting ${bankName}.`);
    await onCompactProgramBank(getDatasetId(), bank);
  }

  // A greyed-out bank button (a bank this file leaves out, 2026-12-19):
  // offers to add it as an empty bank of either engine type.
  function showAddBankMenu(ev, bank) {
    showRowContextMenu(ev, [
      { label: "Init bank as HD-1…", onSelect: () => addBank(bank, 0) },
      { label: "Init bank as EXi…", onSelect: () => addBank(bank, 1) },
    ]);
  }

  // Adds the bank (EditorBridge::addProgramBank(): 128 Init Programs) and
  // shows it -- its filter button pressed, so the new rows are visible.
  async function addBank(bank, bankType) {
    const bankName = PROGRAM_BANK_NAMES[bank];
    const typeName = programBankTypeName(bankType);
    const confirmed = await window.showConfirmDialog(
      `Add ${bankName} to this file as an ${typeName} bank with 128 empty Init Programs? ` +
        `Only ${typeName} Programs can be copied into it. When this file is loaded into the Kronos, ` +
        `it then also replaces ${bankName} there (a file without the bank leaves it alone).`,
      { confirmLabel: "Add bank" }
    );
    if (!confirmed) return;
    programBankFilter.add(bank);
    await onAddProgramBank(getDatasetId(), bank, bankType);
  }

  function refreshBankButtons() {
    renderBankFilterRow(bankFilterRow, PROGRAM_BANK_NAMES, programPresentBanks, programBankFilter, () => render(), getProgramBankType,
      getDatasetId() == null ? undefined : showAddBankMenu);
  }

  // Header menu's "Copy visible entries to the other pane" (2026-12-19):
  // the visible rows, empty slots left out, into the other pane's file --
  // each to the same bank and number, or all to one bank's next empty
  // slots. All or nothing (EditorBridge::copyPrograms()); the plan's pure
  // parts are in program-copy-plan.js.
  async function copyVisibleToOpposite(rows) {
    const dstDatasetId = getOppositeDatasetId();
    if (dstDatasetId == null) return;
    const { programs: toCopy, skipped } = programsToCopy(rows, looksLikeEmptyProgramName);
    if (toCopy.length === 0) {
      showToast("Nothing to copy: the visible rows are all empty slots.", { isError: true });
      return;
    }
    const dstPrograms = await window.listPrograms(dstDatasetId);
    const choice = await showCopyProgramsDialog({
      count: toCopy.length,
      skipped,
      sameDataset: dstDatasetId === getDatasetId(),
      conflicts: sameSlotConflicts(toCopy, dstPrograms, looksLikeEmptyProgramName),
      banks: copyBankChoices(toCopy, dstPrograms, looksLikeEmptyProgramName),
    });
    if (!choice) return;
    await onCopyPrograms(getDatasetId(), dstDatasetId, toCopy, copyPlacements(toCopy, choice.mode, choice.dstBank));
  }

  // The copy's one question: same slots, or one bank's next free slots.
  // Resolves { mode: "same" | "free", dstBank } or null (cancelled). A choice
  // that can't work is shown but greyed out, with the reason.
  async function showCopyProgramsDialog({ count, skipped, sameDataset, conflicts, banks }) {
    const { openModalCard } = await import("./modal-card.js");
    return new Promise((resolve) => {
      let result = null;
      const body = document.createElement("div");
      body.className = "copy-programs-dialog";
      const intro = document.createElement("p");
      intro.textContent =
        `Copy ${count} Program${count === 1 ? "" : "s"} to the other pane's file` +
        (skipped ? ` (${skipped} empty slot${skipped === 1 ? "" : "s"} left out)` : "") + ":";
      body.append(intro);

      const option = (value, text, reason) => {
        const label = document.createElement("label");
        label.className = "radio copy-programs-option";
        const radio = document.createElement("input");
        radio.type = "radio";
        radio.name = "copy-programs-mode";
        radio.value = value;
        radio.disabled = !!reason;
        label.append(radio, ` ${text}`);
        if (reason) {
          const why = document.createElement("span");
          why.className = "copy-programs-reason";
          why.textContent = ` -- ${reason}`;
          label.append(why);
        }
        body.append(label);
        return radio;
      };

      const sameReason = sameDataset
        ? "both panes show this file"
        : conflicts
          ? `${conflicts} of these slots ${conflicts === 1 ? "is" : "are"} taken, missing or of the other engine type there`
          : "";
      const sameRadio = option("same", "Same bank and number", sameReason);

      const fitting = banks.filter((b) => b.fits);
      const freeReason = banks.length === 0
        ? "no bank of their engine type there (or they mix HD-1 and EXi)"
        : fitting.length === 0 ? "no bank there has that many empty slots" : "";
      const freeRadio = option("free", "Next empty slots in bank", freeReason);
      const select = document.createElement("select");
      for (const b of banks) {
        const opt = document.createElement("option");
        opt.value = String(b.bank);
        opt.textContent = `${PROGRAM_BANK_NAMES[b.bank]} (${programBankTypeName(b.bankType)}) -- ${b.free} empty`;
        opt.disabled = !b.fits;
        select.append(opt);
      }
      if (fitting.length) select.value = String(fitting[0].bank);
      select.disabled = !!freeReason;
      const selectWrap = document.createElement("div");
      selectWrap.className = "select is-small copy-programs-bank";
      selectWrap.append(select);
      freeRadio.parentElement.append(" ", selectWrap);
      select.addEventListener("change", () => (freeRadio.checked = true));

      if (!sameReason) sameRadio.checked = true;
      else if (!freeReason) freeRadio.checked = true;

      const accept = (dialog) => {
        if (sameRadio.checked) result = { mode: "same" };
        else if (freeRadio.checked) result = { mode: "free", dstBank: Number(select.value) };
        else return;  // nothing possible: only Cancel does anything
        dialog.close();
      };
      openModalCard({
        title: "Copy visible entries",
        className: "copy-programs-modal",
        body,
        buttons: [
          { label: "Copy", kind: "is-link", onClick: accept },
          { label: "Cancel", onClick: (d) => d.close() },
        ],
        onEnter: accept,
        onClose: () => resolve(result),
        mount: document.getElementById("confirmDialogRoot"),
      });
    });
  }

  // Wired up once (not re-created per fetch/render) -- see
  // createSelectControlRow()'s own comment for why getters instead of
  // captured Set values.
  createSelectControlRow(selectControlRow, {
    getPresent: () => programPresentBanks,
    getFilterSet: () => programBankFilter,
    onChange: () => {
      refreshBankButtons();
      render();
    },
  });

  const hideInitLabel = document.createElement("label");
  hideInitLabel.className = "checkbox hide-init-programs";
  hideInitLabel.title = 'Hide empty slots: "Init Program", "Init EXi Program", "- Init Program (HD1/EXi) -"';
  const hideInitBox = document.createElement("input");
  hideInitBox.type = "checkbox";
  hideInitBox.addEventListener("change", () => {
    hideInitPrograms = hideInitBox.checked;
    render();
  });
  hideInitLabel.append(hideInitBox, " filter Init Programs");
  selectControlRow.appendChild(hideInitLabel);

  // Each Set List/Combi usage entry below renders as its own bank-jump-style
  // button (reusing .bank-jump-button's look, same as the Combi Timbre bank
  // reference button -- see pane-combi-editor.js's buildTimbreRow()) rather than plain
  // text: a Program can be referenced from many places, so unlike the
  // single-target Combi-Timbre-to-Program jump, this is one jump target per
  // list item. Set List jumps go through onJumpToSetlist (switches this pane
  // to its Setlist category, selects that Set List, opens+scrolls to that
  // slot); Combi jumps reuse the existing onJumpToInstrument (isProgram: false).

  function buildUsageRow(program) {
    const tr = document.createElement("tr");
    tr.className = "editor-row";  // reuses the shared expand-row look from pane.js/style.css
    const td = document.createElement("td");
    td.colSpan = 6;  // Bank, Name, Type, #STL, #CMB, menu -- a real <table> again

    const box = document.createElement("div");
    box.textContent = "Loading usage...";
    td.appendChild(box);
    tr.appendChild(td);

    (async () => {
      const usage = await window.getProgramUsage(getDatasetId(), program.bank, program.number);
      box.innerHTML = "";
      if (!usage.ok) {
        box.textContent = `Error: ${usage.error}`;
        return;
      }

      box.appendChild(
        buildUsageList(
          `Set List usage (${usage.setlistUsages.length}):`,
          "No Set List slot directly references this Program.",
          usage.setlistUsages.map((u) => ({
            label: `${u.setlistName} -- slot ${kronosNumber(u.songIndex)}`,
            title:
              "Show this in the Setlist view (Shift+click: show in the opposite pane instead, switching its " +
              "dataset to match this one; Shift+Cmd+click: same, but keep whatever dataset the opposite pane " +
              "already has open)",
            onJump: (ev) =>
              onJumpToSetlist({
                setlistIndex: u.setlistIndex,
                songIndex: u.songIndex,
                from: { kind: "instrument", isProgram: true, bank: program.bank, number: program.number },
                toOpposite: ev.shiftKey,
                keepOppositeDataset: ev.metaKey,
              }),
          }))
        )
      );

      if (!usage.combiUsagesAvailable) {
        const note = document.createElement("div");
        note.className = "usage-note";
        note.textContent =
          "Combi usage: not available for this bank yet -- only confirmed for 8 individually-verified " +
          "banks so far (INT-A..D, USER-A/D/F/AA). See docs/content/format/index.md's Combi Timbre references section.";
        box.appendChild(note);
      } else {
        box.appendChild(
          buildUsageList(
            `Combi usage (${usage.combiUsages.length}):`,
            "No Combi's Timbres reference this Program.",
            usage.combiUsages.map((c) => ({
              label:
                `${formatBankNumber({ isProgram: false, bank: c.bank, number: c.number })} "${c.name || "(empty)"}"` +
                (c.active ? "" : " (via an Off Timbre only)"),
              inactive: !c.active,
              title:
                "Show this Combi in this pane's Combis view (Shift+click: show in the opposite pane instead, " +
                "switching its dataset to match this one; Shift+Cmd+click: same, but keep whatever dataset the " +
                "opposite pane already has open)",
              onJump: (ev) =>
                onJumpToInstrument({
                  isProgram: false,
                  bank: c.bank,
                  number: c.number,
                  from: { kind: "instrument", isProgram: true, bank: program.bank, number: program.number },
                  toOpposite: ev.shiftKey,
                  keepOppositeDataset: ev.metaKey,
                }),
            }))
          )
        );
      }

      // Information below the usages: the Program's KARMA GE (format doc
      // §6.4) -- not whether KARMA is switched on for it, which isn't
      // decoded -- and the multisamples its zones play (§5.8).
      if (formatKarmaGe(program.karmaGe)) {
        const karma = document.createElement("div");
        karma.className = "usage-heading";
        karma.append("KARMA GE: ", karmaGeSpan(program.karmaGe));
        box.appendChild(karma);
      }

      if (usage.samples) box.appendChild(buildSampleList(usage.samples));
    })();

    return tr;
  }

  function render() {
    const needle = getFilterText().trim().toLowerCase();
    const rows = filterBySlots(filterByName(programs, needle), getSlotFilter()).filter(
      (p) => programBankFilter.has(p.bank) && !(hideInitPrograms && looksLikeEmptyProgramName(p.name))
    );

    panelTable.innerHTML = "";
    const table = document.createElement("table");
    table.className = "table is-fullwidth is-hoverable is-narrow programs-table";
    table.innerHTML =
      // Bank narrowed 30% (2.6 -> 1.82) and Type widened 50% (1.3 -> 1.95),
      // per direct request 2026-08-16 -- Type now sometimes holds a button
      // (the SGX-2 open-editor case below), which needs more room than the
      // bank column, whose "I-A 042"-style labels never do.
      colgroupHtml([1.82, null, 1.95, 1.3, 1.3, 0.8]) +
      "<thead><tr><th>Bank</th><th>Name</th><th " +
      "title=\"HD-1 or EXi -- not yet cross-checked against a real backup, see docs/external/README.md\">Type</th>" +
      "<th title=\"Set List references\">#STL</th>" +
      "<th title=\"Combis using this Program (a Combi playing it in several Timbres counts once)\">#CMB</th></tr></thead><tbody></tbody>";
    appendTableHeaderMenu(table, rows.length, () => {
      const noOpposite = getOppositeDatasetId() == null;
      return [
        resetAllHeaderItem(() => resetAllEntries(rows)),
        {
          label: "Copy visible entries to the other pane…",
          onSelect: () => copyVisibleToOpposite(rows),
          disabled: noOpposite,
          title: noOpposite ? "Open a file in the other pane first." : "",
        },
      ];
    });
    const tbody = table.querySelector("tbody");

    for (const p of rows) {
      const tr = document.createElement("tr");
      const nameTd = document.createElement("td");
      nameTd.textContent = p.name || "(empty)";
      const typeTd = document.createElement("td");
      // Exi = 1 (kronos::ProgramBankType::Exi) -- exiAlgorithmType is only
      // meaningful for an EXi-bank Program (see ProgramInfo::
      // exiAlgorithmType's doc comment); an HD-1 row just shows "HD-1".
      // SGX-2 = 8 (EXI_ALGORITHM_NAMES' own index, pane.js) is a special
      // case, per direct request 2026-08-16: rather than plain text, the
      // Type cell becomes a real button opening the (experimental) SGX-2
      // editor window for THIS exact Program -- the only engine with a
      // real (if placeholder) window to open at all so far.
      const isSgx2 = p.bankType === 1 && p.exiAlgorithmType === 8;
      if (isSgx2) {
        const typeBtn = document.createElement("button");
        typeBtn.type = "button";
        typeBtn.className = "button is-small is-link is-light sgx2-open-button";
        typeBtn.textContent = programTypeLabel(p);
        typeBtn.title = "Open the SGX-2 editor for this Program (experimental)";
        // Row click (below) toggles the Set List/Combi usage expansion --
        // this button does something else entirely, so it must not also
        // trigger that.
        typeBtn.addEventListener("click", (ev) => {
          ev.stopPropagation();
          openSgx2Editor(p);
        });
        typeTd.appendChild(typeBtn);
      } else {
        setLabelWithSampleIcon(typeTd, programTypeLabel(p), programSampleKind(p));
      }
      // Row's own "more actions" menu (currently just Reset entry) -- a
      // real, always-visible column at the far right (2026-09-04, moved out
      // of the Name cell per direct request), not right-click-only.
      // Right-click/Ctrl+click still opens the same menu (below) for anyone
      // used to that, but reported directly that a button-less right-click
      // wasn't discoverable ("no hamburger") and, separately, that
      // Ctrl+click specifically opened SOMETHING but selecting an item did
      // nothing -- plausibly WKWebView's own native context menu rather
      // than this app's, since a genuine `contextmenu` DOM event isn't
      // guaranteed to fire for every input method that traditionally means
      // "right-click." A real button sidesteps that uncertainty entirely.
      // pane.js's menuCell() is the ONE place this button/column exists --
      // pane-combi-editor.js's identical column calls the exact same
      // function, not a second hand-rolled copy.
      const rowMenuItems = [
        { label: "Reset entry…", onSelect: () => resetEntry(p) },
        { label: `Compact bank ${PROGRAM_BANK_NAMES[p.bank]}…`, onSelect: () => compactBank(p.bank) },
      ];
      tr.append(
        bankCell(true, p.bank, p.number),
        nameTd,
        typeTd,
        refCell(String(p.setlistReferenceCount), false),
        p.combiReferenceCountAvailable
          ? refCell(String(p.combiReferenceCount), false)
          : refCell("n/a", true),
        menuCell(rowMenuItems)
      );

      const key = `${p.bank}-${p.number}`;
      tr.dataset.entryKey = key;  // lets jumpToEntry() find this exact row after a re-render
      // Bulma's own `tr.is-selected` highlight, not a hand-rolled class.
      if (key === expandedProgramKey) tr.classList.add("is-selected");
      tr.addEventListener("click", () => {
        expandedProgramKey = expandedProgramKey === key ? null : key;
        render();
      });
      tr.addEventListener("contextmenu", (ev) => showRowContextMenu(ev, rowMenuItems));

      // Same drag-and-drop engine and 3-zone drop (drag-and-drop.js's shared
      // makeRowDraggable()/dropZoneForEvent()) the Setlist and Combi tables
      // use -- only what happens in classify()/onDrop() differs per table:
      //  - Drop ONTO another Program row (same pane or a different pane's
      //    dataset) to COPY its raw bytes into that slot -- see
      //    onDropProgram in app.js. Hold Shift BEFORE starting the drag to
      //    SWAP the two Programs' content instead (same dataset only; Shift
      //    is tracked from keydown, not the drag event -- WKWebView never
      //    carries it on a drag event, see drag-and-drop.js's shiftHeld())
      //    -- see onSwapProgram in app.js for why this still matters even
      //    though a plain copy no longer refuses a byte-identical match
      //    elsewhere in the file: it's still the only non-destructive way
      //    to exchange two occupied slots holding genuinely DIFFERENT
      //    content).
      //  - Drop BEFORE/AFTER a row in the SAME bank -> move within bank
      //    (shift the intervening range, PcgFile::moveProgramWithinBank()),
      //    same mechanic as Combi's own moveCombiWithinBank() -- see
      //    onMoveProgram in app.js.
      //  - Drop BEFORE/AFTER a row in a DIFFERENT bank -> move to that
      //    bank, overwriting the target (PcgFile::moveProgramToBank()) --
      //    same "no shift concept spans two banks" reasoning as Combi's own
      //    moveCombiToBank(), so before/after collapses to the same as
      //    onto once a bank boundary is crossed.
      // classify() rejects a drop whose engine type doesn't match this
      // row's bank in EVERY zone (EditorBridge::copyProgram()/
      // swapProgram()/moveProgramToBank() all enforce that regardless, this
      // is just immediate hover feedback), and rejects the before/after
      // move and the Shift swap outright for a cross-dataset drag -- unlike
      // the plain copy, neither has a cross-dataset meaning (a bank/number
      // reference isn't portable across two files' bank layouts, same
      // reasoning as Setlist slots and Combi's own move/swap). Plain
      // (non-Shift) copy onto an already-occupied row is ALSO rejected here
      // (reported directly, 2026-09-04, preferring Setlist's "never lights
      // up as a target" over a post-drop failure toast) -- previously this
      // only surfaced as a "Copy failed" toast from copyProgramFrom()'s own
      // TargetSlotOccupied guard (PcgFile.cpp) AFTER a green, seemingly-valid
      // drop; now the row simply never shows as a copy target, same as
      // Setlist's looksLikeEmptySetlistName() check. Shift+onto-occupied
      // (swap) is unaffected -- swapping two occupied slots is exactly what
      // that gesture is for.
      makeRowDraggable(tr, {
        zones: true,
        getPayload: () => ({ kind: "program", datasetId: getDatasetId(), bank: p.bank, number: p.number, bankType: p.bankType }),
        classify: ({ dragged, zone, shiftKey }) => {
          if (dragged.kind !== "program" || dragged.bankType !== p.bankType) return null;
          const sameDataset = dragged.datasetId === getDatasetId();
          if (zone === "on") {
            if (shiftKey && !sameDataset) return null;  // swap is same-dataset only
            if (!shiftKey && !looksLikeEmptyProgramName(p.name)) return null;  // plain copy needs an empty target
            return { effect: shiftKey ? "move" : "copy" };
          }
          if (!sameDataset) return null;  // before/after move is same-dataset only
          return { effect: "move" };
        },
        onDrop: ({ source, zone, shiftKey }) => {
          const target = { datasetId: getDatasetId(), bank: p.bank, number: p.number };
          if (zone === "on") {
            if (shiftKey) onSwapProgram(source, target);
            else onDropProgram(source, target);
            return;
          }
          onMoveProgram(source, { ...target, zone });
        },
      });

      tbody.appendChild(tr);

      if (key === expandedProgramKey) tbody.appendChild(buildUsageRow(p));
    }

    panelTable.appendChild(table);
  }

  async function fetchPrograms() {
    const datasetId = getDatasetId();
    programs = datasetId == null ? [] : await window.listPrograms(datasetId);
    if (datasetId != null) log(`[Library:Programs] Loaded dataset ${datasetId}: ${programs.length} Programs.`);
    programPresentBanks = new Set(programs.map((p) => p.bank));
    // Every write that can move a Program ends in this re-fetch, so this is
    // where a Cross Dataset result whose file was just edited gets dropped.
    await revalidateCrossDatasetResults();
  }

  // Called by the coordinator (pane.js's createLibraryPanels()) whenever the
  // shared dataset selection changes to a genuinely NEW dataset -- previous
  // filter selections belong to a different file's banks and mean nothing
  // here, so reset to "show everything."
  async function onDatasetChanged() {
    expandedProgramKey = null;
    await fetchPrograms();
    programBankFilter = new Set(programPresentBanks);
    refreshBankButtons();
    render();
  }

  // Called by the coordinator for every OTHER reload (e.g. after a Program
  // copy lands, or a duplicate gets resolved) -- the SAME dataset just
  // changed underneath this view, so re-fetch but keep whatever the user had
  // filtered to. Only drops a filter entry for a bank that no longer has any
  // rows at all, so a stale entry doesn't just silently do nothing forever.
  async function refresh() {
    await fetchPrograms();
    programBankFilter = new Set([...programBankFilter].filter((b) => programPresentBanks.has(b)));
    refreshBankButtons();
    render();
  }

  // Called by the coordinator (via its own jumpToEntry()) after already
  // switching to the "programs" tab -- expands this exact entry's usage row
  // and scrolls it into view, same as clicking the row directly. Makes sure
  // the target bank's filter button is "pressed" first, so it can't hide the
  // entry being jumped to.
  function jumpToEntry(bank, number) {
    const key = `${bank}-${number}`;
    expandedProgramKey = key;
    programBankFilter.add(bank);
    refreshBankButtons();
    render();
    const row = panelTable.querySelector(`[data-entry-key="${key}"]`);
    if (row) scrollRowBelowHeader(row);
  }

  // Combis' formatTimbreRef() (pane-combi-editor.js) needs read access to a Program's
  // name for a confirmed Timbre bank reference -- this is that one read
  // path, handed to createCombisPanel() as a callback rather than Combis
  // reaching into this closure's `programs` array directly.
  function findProgram(bank, number) {
    return programs.find((p) => p.bank === bank && p.number === number);
  }

  // getProgramCount exposed so pane.js's own updateCategoryTabAvailability()
  // can disable the Programs tab for a dataset with none at all.
  return { onDatasetChanged, refresh, render, jumpToEntry, findProgram, getProgramCount: () => programs.length };
}

// Duplicates: read-only, no bank filter of its own (unlike Programs/
// Combis). Two vertical sub-tabs (Programs / Combi, style.css's
// .duplicates-subtabs -- rotated 90 degrees, per direct request, since the
// pane is already tight on horizontal width and a normal tab row would
// compete with the table for it). Each sub-tab covers two DIFFERENT
// questions about the same underlying idea, "library hygiene":
// - "Same content, different position" (Programs only -- the original
//   Duplicates feature) -- byte-exact copies, safely auto-resolvable
//   (resolveDuplicateProgram() below).
// - "Same name, different content" (Programs AND Combi, added later per
//   direct request) -- entries that coincidentally share a name but are
//   NOT the same thing, e.g. two Programs both called "Bass 1" that
//   diverged over time. Read-only: unlike a byte-exact duplicate, there's
//   no safe automatic resolution here (the content really does differ,
//   only a person can decide what that means), so this is a discovery
//   tool, not a write action -- see PcgFile::NameCollisionGroup's own doc
//   comment (PcgFile.h) for the exact grouping rule.
// Scoped to a single selected dataset -- no cross-dataset comparison here,
// that's a real future idea, not this pass.
function createDuplicatesPanel(
  { panel },
  {
    getDatasetId,
    getFilterText,
    onJumpToInstrument,
    log,
    onRefreshOppositeLibrary,
    onNeedsFullReload,
    onSetlistRefsRepointed,
  }
) {
  let duplicateGroups = [];
  let combiDuplicateGroups = [];
  let programNameCollisions = [];
  let combiNameCollisions = [];
  let activeSubTab = "programs";  // "programs" | "combi"
  // Which of the two views (per sub-tab) is showing right now -- a dropdown
  // (render() below) replaces what used to be two always-stacked sections,
  // per explicit request once BOTH sub-tabs had two real views to switch
  // between (Combi's own byte-exact duplicate detection is new, see
  // PcgFile::findDuplicateCombis()).
  let activeView = { programs: "content", combi: "content" };  // "content" | "name"
  // Joined `${bank}-${number}` lists identifying which duplicate groups are
  // expanded -- a Set, several can be open at once, same multi-open model as
  // pane-combi-editor.js's expandedCombiKeys (the Internals pane's expandedTopics, a
  // Setlist row's own accordion sections, follow the same idea).
  const expandedDuplicateKeys = new Set();
  // Same idea, keyed `${p or c}:${name}` (name collisions are grouped by
  // name, not by a set of bank/number members) -- one shared Set for both
  // sub-tabs since the prefix already keeps Program/Combi keys from
  // colliding with each other.
  const expandedCollisionKeys = new Set();

  // The resolve-picker sidebar's own state -- null when closed. `group` is
  // a flat array of full Program/Combi info entries (a live reference into
  // duplicateGroups/combiDuplicateGroups OR the flattened variants of a
  // programNameCollisions/combiNameCollisions entry -- see
  // requireByteExactMatch below); `src` is the chosen "keep" entry's
  // `${bank}-${number}` key (or null, nothing chosen yet); `dupl` is the
  // Set of `${bank}-${number}` keys checked to fold INTO src. Single shared
  // instance (not one per sub-tab) -- only one group's picker is ever open
  // at a time, per explicit request ("sidebar stays open" refers to
  // surviving a resolve, not to multiple pickers coexisting).
  //
  // `requireByteExactMatch` picks which of the Duplicates panel's two
  // checks this picker instance is servicing, same meaning as the
  // PcgFile-level parameter of the same name (2026-08-25, per direct
  // request/decision -- "Same name, different content" entries can be
  // consolidated too, same picker UI, but MUST NEVER be required to be
  // byte-identical, and MUST NEVER have their own bytes cleared, since
  // they're expected to genuinely differ -- destroying that real,
  // non-recoverable content wasn't acceptable): true opens from the "Same
  // content, different location" table (byte-exact groups, clears folded-in
  // Program bytes to Init Program); false opens from the "Same name,
  // different content" table (name-collision groups, flattened across ALL
  // their variants -- never clears anything, only repoints references).
  // `nameGroupKey` (only set when requireByteExactMatch is false) is
  // `{name, bankType}`, used to re-find this same NameCollisionGroup after
  // a resolve -- unlike a byte-exact group, a name-collision group's OWN
  // members never disappear from it just because their references moved
  // (nothing about their content -- or hash -- changed), so re-syncing by
  // name/bankType is what applyResolvePicker() below needs instead of the
  // byte-exact path's own bank/number lookup.
  let resolvePicker = null;
  // Owns none of the sliding-panel SHELL itself (2026-08-28, per direct
  // request -- "make the sidebar generic and usable for all kinds of
  // content... avoid tightly coupling between the different components")
  // -- createSidebarPanel() (sidebar-panel.js) handles the backdrop/
  // open-close-state/two-step-reveal every sidebar in this app needs; this
  // closure only ever builds its OWN content (buildResolvePickerBody()
  // below) and calls resolveSidebar.update()/.open() when this picker's
  // own state changes. One instance per pane (created eagerly here, same
  // "once per createDuplicatesPanel() call" lifetime the old hand-rolled
  // version already had) -- its own root <div> is created fresh and
  // appended to document.body, since (unlike the app-level singletons in
  // index.html, e.g. #midiSettingsPanelRoot) there's one of these per pane,
  // not one for the whole app.
  const resolveSidebarRoot = document.createElement("div");
  document.body.appendChild(resolveSidebarRoot);
  const resolveSidebar = window.createSidebarPanel(resolveSidebarRoot, { edge: "right" });

  // "Resolve" (byte-exact -- these copies really are identical) vs
  // "Consolidate" (name-collision -- these entries genuinely differ, the
  // user is choosing to treat them as close enough on purpose) -- two
  // different words for two different levels of consequence, per
  // resolvePicker's own requireByteExactMatch doc comment above.
  function resolvePickerTitle() {
    const { group, isProgram, requireByteExactMatch, nameGroupKey } = resolvePicker;
    return requireByteExactMatch
      ? `Resolve duplicates -- ${group[0] ? group[0].name || "(empty)" : ""}`
      : `Consolidate variants -- ${nameCollisionGroupLabel(nameGroupKey, isProgram)}`;
  }

  // Slides in from whichever screen edge is nearest THIS pane -- same idea
  // combi-cross-dataset-panel.js's own slideDirectionFor() uses for its
  // destination pane, just inlined here (this panel only ever cares about
  // its OWN pane, never a second one).
  function resolvePanelSlideDirection() {
    const paneEl = panel.closest(".pane");
    return paneEl && paneEl.matches(".pane:last-of-type") ? "right" : "left";
  }

  function openResolvePicker(group, isProgram, requireByteExactMatch, nameGroupKey) {
    resolvePicker = { isProgram, group, requireByteExactMatch, nameGroupKey: nameGroupKey || null, src: null, dupl: new Set() };
    resolveSidebar.open({
      title: resolvePickerTitle(),
      edge: resolvePanelSlideDirection(),
      build: buildResolvePickerBody,
    });
  }

  function closeResolvePicker() {
    resolvePicker = null;
    resolveSidebar.close();
  }

  function buildResolvePickerBody(bodyEl, footerEl) {
    const { group, isProgram, requireByteExactMatch } = resolvePicker;

    if (group.length < 2) {
      const done = document.createElement("div");
      done.className = "usage-empty";
      done.textContent = requireByteExactMatch
        ? "Every duplicate in this group has already been resolved."
        : "Nothing left to consolidate in this group.";
      bodyEl.appendChild(done);
    } else {
      const table = document.createElement("table");
      table.className = "table is-fullwidth is-narrow duplicate-resolve-table";
      table.innerHTML = "<thead><tr><th>Src</th><th>Dupl</th><th>Slot</th></tr></thead><tbody></tbody>";
      const tbody = table.querySelector("tbody");

      for (const entry of group) {
        const entryKey = `${entry.bank}-${entry.number}`;
        const isSrc = resolvePicker.src === entryKey;
        const label = formatBankNumber({ isProgram, bank: entry.bank, number: entry.number }, entry.bankType);

        const tr = document.createElement("tr");

        const srcTd = document.createElement("td");
        const srcRadio = document.createElement("input");
        srcRadio.type = "radio";
        srcRadio.name = "duplicate-resolve-src";
        srcRadio.checked = isSrc;
        srcRadio.title = `Keep ${label} -- the copy every checked "Dupl" below gets folded into.`;
        // Picking a new Src auto-checks every OTHER entry as Dupl (2026-08-26,
        // per direct request) -- the common case is folding in everything
        // except the one being kept, so this makes that the one-click
        // default; the user un-checks any specific entry they want to leave
        // alone instead of having to check each one by hand. Re-picking a
        // DIFFERENT Src resets the whole selection to "everyone else" again,
        // rather than trying to preserve a prior partial selection that no
        // longer has a clear meaning against the new Src.
        srcRadio.addEventListener("change", () => {
          resolvePicker.src = entryKey;
          resolvePicker.dupl = new Set(group.map((e) => `${e.bank}-${e.number}`).filter((key) => key !== entryKey));
          resolveSidebar.update();
        });
        srcTd.appendChild(srcRadio);

        const duplTd = document.createElement("td");
        const duplCheckbox = document.createElement("input");
        duplCheckbox.type = "checkbox";
        duplCheckbox.checked = resolvePicker.dupl.has(entryKey);
        duplCheckbox.disabled = isSrc;
        duplCheckbox.title = !requireByteExactMatch
          ? `Fold ${label} into Src -- repoints its ${isProgram ? "Combi/Set List" : "Set List"} references to Src. ` +
            "Its own content is left exactly as-is -- it genuinely differs from Src, so nothing is cleared or overwritten."
          : isProgram
            ? `Fold ${label} into Src -- clears its own bytes to its bank's Init Program, repoints its Combi/Set List references to Src.`
            : `Fold ${label} into Src -- repoints its Set List references to Src and resets it to a blank Init Combi.`;
        duplCheckbox.addEventListener("change", () => {
          if (duplCheckbox.checked) resolvePicker.dupl.add(entryKey);
          else resolvePicker.dupl.delete(entryKey);
          resolveSidebar.update();
        });
        duplTd.appendChild(duplCheckbox);

        const slotTd = document.createElement("td");
        setLabelWithSampleIcon(slotTd, label, isProgram ? programSampleKind(entry) : null);

        tr.append(srcTd, duplTd, slotTd);
        tbody.appendChild(tr);
      }
      bodyEl.appendChild(table);
    }

    // Only appears once BOTH a src and at least one dupl are chosen, per
    // explicit request -- there's nothing coherent to resolve otherwise.
    if (resolvePicker.src != null && resolvePicker.dupl.size > 0) {
      const resolveBtn = document.createElement("button");
      resolveBtn.type = "button";
      // .accent-button, not Bulma's `.is-link` (2026-08-26, per direct
      // request -- overrides an earlier deliberate call to leave this one
      // blue) -- style.css gives it --editor-accent, matching the rest of
      // this picker's now-fully-orange look (sub-tab strip, Src/Dupl
      // inputs). Generic class, shared with midi-settings-panel.js's own
      // "Dump Request" button (2026-08-28) -- see style.css's own comment.
      resolveBtn.className = "button is-small accent-button";
      resolveBtn.textContent = requireByteExactMatch
        ? `Resolve ${resolvePicker.dupl.size} into Src`
        : `Consolidate ${resolvePicker.dupl.size} into Src`;
      resolveBtn.addEventListener("click", () => applyResolvePicker());
      footerEl.appendChild(resolveBtn);
    }
  }

  // Runs one resolve per job ({src: {bank, number}, targets: [{bank, number}]}
  // -- fold `targets` into `src`) through the bridge, then ONE summary toast
  // and ONE reload of everything that can show the change. Stops at the first
  // failure (still reloading, since earlier jobs did write). Returns whether
  // every job worked. Shared by the resolve picker (applyResolvePicker()), a
  // copy button in an expanded group (keepCopy()) and the bank-pair bulk
  // resolve (resolveBankPair()).
  async function resolveJobs(isProgram, jobs, requireByteExactMatch) {
    const total = { targets: 0, cleared: 0, clearSkipped: 0, setlist: 0, combi: 0, combiSkipped: 0 };
    let failure = null;
    let done = 0;
    for (const { src, targets } of jobs) {
      const result = isProgram
        ? await window.resolveDuplicateProgram(getDatasetId(), src.bank, src.number, targets, requireByteExactMatch)
        : await window.resolveDuplicateCombis(getDatasetId(), src.bank, src.number, targets, requireByteExactMatch);
      if (!result.ok) {
        failure = result.error;
        break;
      }
      done++;
      total.targets += targets.length;
      total.cleared += (isProgram ? result.clearedPrograms : result.clearedCombis) || 0;
      total.clearSkipped += result.clearSkipped || 0;
      total.setlist += result.setlistRefsRepointed || 0;
      total.combi += result.combiRefsRepointed || 0;
      total.combiSkipped += result.combiRefsSkipped || 0;
    }

    if (failure) {
      showToast(jobs.length > 1 ? `${failure} (stopped after ${done} of ${jobs.length} groups)` : failure, { isError: true });
    }
    if (done > 0) {
      // requireByteExactMatch=false never clears anything (clearedPrograms
      // is always 0 there -- see PcgFile::resolveDuplicates()'s own doc
      // comment), so that toast line is worded around "consolidated"/
      // repointing only, never "cleared".
      const groups = jobs.length > 1 ? ` in ${done} group(s)` : "";
      const combiPart =
        `${total.combi} Combi Timbre(s)` +
        (total.combiSkipped ? `, skipped ${total.combiSkipped} Combi Timbre(s) (unconfirmed bank)` : "");
      if (!failure) {
        showToast(
          requireByteExactMatch
            ? isProgram
              ? `Resolved ${total.targets} duplicate(s)${groups} -- cleared ${total.cleared}, repointed ${total.setlist} Set List slot(s), ${combiPart}`
              : `Resolved ${total.targets} duplicate(s)${groups} -- reset ${total.cleared} to Init Combi, ` +
                `repointed ${total.setlist} Set List slot(s)` +
                (total.clearSkipped
                  ? `; ${total.clearSkipped} kept their content (no "Init Combi" in their bank to reset from).`
                  : ".")
            : isProgram
              ? `Consolidated ${total.targets} variant(s)${groups} -- repointed ${total.setlist} Set List slot(s), ${combiPart}`
              : `Consolidated ${total.targets} variant(s)${groups} -- repointed ${total.setlist} Set List slot(s).`
        );
      }
      // Same reload chain the old per-copy "Keep only this" button used --
      // see its own comments (now removed) for why each step is needed.
      await onNeedsFullReload();
      await onRefreshOppositeLibrary(getDatasetId());
      if (total.setlist > 0) await onSetlistRefsRepointed(getDatasetId());
    }
    return !failure;
  }

  // A copy button in an expanded "Same content, different location" group
  // (buildDuplicateGroupRow()): keep THIS copy and fold every other copy of
  // the group into it -- the one-click version of the resolve picker with
  // Src = this copy and every other copy checked. Stays on the Duplicates
  // tab (reported 2026-10-11: these buttons used to jump to the slot, which
  // switched tabs when the user expected to pick the keeper); the reload in
  // resolveJobs() drops the solved group from the list. Confirmed first --
  // for Programs the folded-in copies are reset to their Init Program.
  async function keepCopy(group, keep, isProgram) {
    const others = group.filter((e) => e.bank !== keep.bank || e.number !== keep.number);
    if (others.length === 0) return;
    const label = formatBankNumber({ isProgram, bank: keep.bank, number: keep.number }, keep.bankType);
    const confirmed = await window.showConfirmDialog(
      isProgram
        ? `Keep ${label} and resolve its ${others.length} duplicate(s)? Their Combi/Set List references move to ` +
            `${label}, and their own slots are reset to their bank's Init Program. This can't be undone.`
        : `Keep ${label} and resolve its ${others.length} duplicate(s)? Their Set List references move to ` +
            `${label}, and their own slots are reset to a blank Init Combi. This can't be undone.`,
      { confirmLabel: "Keep", isDanger: true }
    );
    if (!confirmed) return;
    // An open picker would hold this group's pre-resolve entries.
    if (resolvePicker) closeResolvePicker();
    await resolveJobs(isProgram, [{ src: keep, targets: others.map((e) => ({ bank: e.bank, number: e.number })) }], /*requireByteExactMatch=*/true);
  }

  // "Same content, bank pairs" view (renderBankPairsTable()): every bank pair
  // that shares at least one byte-exact duplicate group, e.g. U-C + U-CC.
  // Built from the groups currently visible (name filter applied). Each pair
  // keeps the groups that have copies in BOTH banks; a group spanning three
  // banks shows up under each of its pairs.
  function buildBankPairs(groups) {
    const pairs = new Map();  // "a-b" (a < b) -> { a, b, groups }
    for (const group of groups) {
      const banks = [...new Set(group.map((e) => e.bank))].sort((x, y) => x - y);
      for (let i = 0; i < banks.length; i++) {
        for (let j = i + 1; j < banks.length; j++) {
          const key = `${banks[i]}-${banks[j]}`;
          if (!pairs.has(key)) pairs.set(key, { a: banks[i], b: banks[j], groups: [] });
          pairs.get(key).groups.push(group);
        }
      }
    }
    return [...pairs.values()].sort((p, q) => q.groups.length - p.groups.length || p.a - q.a || p.b - q.b);
  }

  // Bulk resolve for one bank pair (RFC 2026-10-11): in every group of the
  // pair, keep the copy in `keepBank` (its lowest-numbered one, if it has
  // several) and fold every copy in `foldBank` into it. Copies in any other
  // bank, and extra copies within `keepBank` itself, are left alone -- those
  // groups stay listed. Same per-group resolve as keepCopy(), one confirm
  // and one reload for the whole batch.
  async function resolveBankPair(pair, keepBank, isProgram) {
    const foldBank = keepBank === pair.a ? pair.b : pair.a;
    const bankNames = isProgram ? PROGRAM_BANK_NAMES : COMBI_BANK_NAMES;
    const jobs = pair.groups.map((group) => {
      const keep = group.filter((e) => e.bank === keepBank).sort((x, y) => x.number - y.number)[0];
      const targets = group.filter((e) => e.bank === foldBank).map((e) => ({ bank: e.bank, number: e.number }));
      return { src: { bank: keep.bank, number: keep.number }, targets };
    });
    const copies = jobs.reduce((sum, job) => sum + job.targets.length, 0);
    const confirmed = await window.showConfirmDialog(
      `Keep ${bankNames[keepBank]} and resolve ${copies} duplicate(s) in ${bankNames[foldBank]} ` +
        `(${jobs.length} group(s))? ` +
        (isProgram
          ? `Their Combi/Set List references move to the ${bankNames[keepBank]} copies, and the ${bankNames[foldBank]} ` +
            "slots are reset to their bank's Init Program."
          : `Their Set List references move to the ${bankNames[keepBank]} copies, and the ${bankNames[foldBank]} ` +
            "slots are reset to a blank Init Combi.") +
        " This can't be undone.",
      { confirmLabel: "Resolve", isDanger: true }
    );
    if (!confirmed) return;
    if (resolvePicker) closeResolvePicker();  // could hold pre-resolve entries
    await resolveJobs(isProgram, jobs, /*requireByteExactMatch=*/true);
  }

  async function applyResolvePicker() {
    if (!resolvePicker || resolvePicker.src == null || resolvePicker.dupl.size === 0) return;
    const { isProgram, requireByteExactMatch } = resolvePicker;
    const [srcBank, srcNumber] = resolvePicker.src.split("-").map(Number);
    const targets = [...resolvePicker.dupl].map((key) => {
      const [bank, number] = key.split("-").map(Number);
      return { bank, number };
    });
    if (!(await resolveJobs(isProgram, [{ src: { bank: srcBank, number: srcNumber }, targets }], requireByteExactMatch))) return;

    // "Sidebar stays open" (explicit request) -- re-sync it to whatever the
    // FRESH data says post-reload (onNeedsFullReload() re-fetches
    // everything from scratch, see fetchDuplicates() below), not just a
    // locally-filtered guess, in case something else changed the group
    // shape concurrently.
    if (requireByteExactMatch) {
      // Byte-exact groups genuinely shrink as members get cleared -- find
      // the fresh group still containing src, or close the picker if src no
      // longer shows up as a duplicate of anything at all (every remaining
      // member just got folded in).
      const freshGroups = isProgram ? duplicateGroups : combiDuplicateGroups;
      const freshGroup = freshGroups.find((g) => g.some((e) => `${e.bank}-${e.number}` === resolvePicker.src));
      if (freshGroup) {
        resolvePicker.group = freshGroup;
        resolvePicker.dupl.clear();
      } else {
        resolvePicker = null;
      }
    } else {
      // Name-collision groups never shrink from a consolidate -- resolving
      // only repoints references, it never changes any entry's own content
      // (or contentHash), so the SAME variants/members are still there
      // afterward. Re-find by name/bankType (nameGroupKey, set when this
      // picker was opened) rather than by src's own bank/number, since
      // that's the actual identity of a name-collision group.
      const freshNameGroups = isProgram ? programNameCollisions : combiNameCollisions;
      const freshNameGroup = freshNameGroups.find(
        (g) => g.name === resolvePicker.nameGroupKey.name && g.bankType === resolvePicker.nameGroupKey.bankType
      );
      if (freshNameGroup) {
        resolvePicker.group = freshNameGroup.variants.flatMap((v) => v.members);
        resolvePicker.dupl.clear();
      } else {
        resolvePicker = null;
      }
    }
    if (resolvePicker) {
      resolveSidebar.update({ title: resolvePickerTitle() });
    } else {
      resolveSidebar.close();
    }
  }

  // One duplicate group's expanded detail -- every copy in the group gets a
  // "keep this one" button (keepCopy(): fold every other copy into it, stay
  // on Duplicates). Back again since 2026-10-11, per direct request: these
  // were plain jump-to-slot buttons from 2026-08-25 on, and clicking one to
  // pick the keeper switched tabs instead. The group title row's "..." menu
  // (renderExactDuplicatesTable() below) still opens the picker sidebar for
  // folding in only SPECIFIC copies. `isProgram` only affects the informational text shown:
  // Programs show a Combi-usage count (n/a for unconfirmed banks -- see
  // refCell's own comment in pane.js), Combis don't (a Combi isn't
  // referenced BY other Combis).
  function buildDuplicateGroupRow(group, isProgram) {
    const tr = document.createElement("tr");
    tr.className = "editor-row";
    const td = document.createElement("td");
    td.colSpan = 2;

    const wrap = document.createElement("div");
    wrap.className = "duplicate-copies";
    const row = document.createElement("div");
    row.className = "bank-filter-row";
    for (const entry of group) {
      const label = formatBankNumber({ isProgram, bank: entry.bank, number: entry.number }, entry.bankType);

      const navBtn = document.createElement("button");
      navBtn.type = "button";
      navBtn.className = "button is-small bank-filter-button";
      setLabelWithSampleIcon(
        navBtn,
        label,
        isProgram ? programSampleKind(entry) : null,
        isProgram
          ? ` (Combi ${entry.combiReferenceCountAvailable ? `#${entry.combiReferenceCount}` : "n/a"} / Set List #${entry.setlistReferenceCount})`
          : ` (Set List #${entry.setlistReferenceCount})`
      );
      navBtn.title =
        `Keep ${label} and resolve the other ${group.length - 1} cop${group.length > 2 ? "ies" : "y"} into it (asks first). ` +
        "Shift+click: show it in the opposite pane instead. Shift+Cmd+click: same, keep the opposite pane's own dataset.";
      navBtn.addEventListener("click", (ev) => {
        ev.stopPropagation();  // don't also collapse the group row
        if (ev.shiftKey) {
          onJumpToInstrument({ isProgram, bank: entry.bank, number: entry.number, from: null, toOpposite: true, keepOppositeDataset: ev.metaKey });
          return;
        }
        keepCopy(group, entry, isProgram);
      });
      row.appendChild(navBtn);
    }
    wrap.appendChild(row);
    td.appendChild(wrap);
    tr.appendChild(td);
    return tr;
  }

  // "Same content, different position" -- one table shape shared by both
  // sub-tabs now that Combi duplicate detection is real too (2026-08-25;
  // `groups`/`isProgram`/`emptyMessage` let the same function serve either).
  // Returns a DOM node (a table, or an empty-state message) rather than
  // appending itself, matching renderNameCollisionTable() below so render()
  // can place either kind of section the same way.
  // Byte-exact groups the shared name filter keeps -- used by both
  // renderExactDuplicatesTable() and renderBankPairsTable().
  function visibleExactGroups(groups) {
    const needle = getFilterText().trim().toLowerCase();
    return groups.filter((group) => {
      const groupName = group[0].name || "(empty)";
      return !needle || groupName.toLowerCase().includes(needle);
    });
  }

  // "Same content, bank pairs" view: one row per bank pair sharing byte-exact
  // duplicates (buildBankPairs()), showing both banks as buttons plus the
  // group count. Clicking a bank keeps that bank's copies and resolves the
  // other bank's copies into them (resolveBankPair(), asks first).
  function renderBankPairsTable(groups, isProgram, emptyMessage) {
    const pairs = buildBankPairs(visibleExactGroups(groups));
    if (pairs.length === 0) {
      const empty = document.createElement("div");
      empty.className = "usage-empty";
      empty.textContent = emptyMessage;
      return empty;
    }

    const bankNames = isProgram ? PROGRAM_BANK_NAMES : COMBI_BANK_NAMES;
    const table = document.createElement("table");
    table.className = "table is-fullwidth is-hoverable is-narrow";
    table.innerHTML =
      colgroupHtml([8, 4]) +
      "<thead><tr><th title=\"Click the bank whose copies you want to keep\">Keep bank</th><th>Groups</th></tr></thead><tbody></tbody>";
    const tbody = table.querySelector("tbody");

    for (const pair of pairs) {
      const tr = document.createElement("tr");
      const banksTd = document.createElement("td");
      const row = document.createElement("div");
      row.className = "bank-filter-row";
      for (const [keepBank, foldBank] of [
        [pair.a, pair.b],
        [pair.b, pair.a],
      ]) {
        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "button is-small bank-filter-button";
        btn.textContent = bankNames[keepBank];
        btn.title =
          `Keep the ${bankNames[keepBank]} copies and resolve the ${bankNames[foldBank]} copies into them ` +
          `(${pair.groups.length} group(s), asks first).`;
        btn.addEventListener("click", () => resolveBankPair(pair, keepBank, isProgram));
        row.appendChild(btn);
      }
      banksTd.appendChild(row);
      const countTd = document.createElement("td");
      countTd.textContent = String(pair.groups.length);
      tr.append(banksTd, countTd);
      tbody.appendChild(tr);
    }
    return table;
  }

  function renderExactDuplicatesTable(groups, isProgram, emptyMessage) {
    const visibleGroups = visibleExactGroups(groups);

    if (visibleGroups.length === 0) {
      const empty = document.createElement("div");
      empty.className = "usage-empty";
      empty.textContent = emptyMessage;
      return empty;
    }

    // Same Entry-row + `.editor-row` expand/collapse shape as the Programs/
    // Combis usage rows (buildUsageRow()/pane-combi-editor.js's buildTimbreRow()) --
    // one row per duplicate group, click to reveal its copies.
    const table = document.createElement("table");
    table.className = "table is-fullwidth is-hoverable is-narrow";
    table.innerHTML = colgroupHtml([8, 4]) + "<thead><tr><th>Name</th><th>Copies</th></tr></thead><tbody></tbody>";
    const tbody = table.querySelector("tbody");

    // Prefixed by kind so a Program group and a Combi group that happen to
    // cover the exact same bank/number set (unlikely, but not impossible)
    // don't collide in the shared expandedDuplicateKeys Set -- same idea
    // expandedCollisionKeys below already uses for name-collision groups.
    const keyPrefix = isProgram ? "p:" : "c:";
    for (const group of visibleGroups) {
      const groupName = group[0].name || "(empty)";
      const key = keyPrefix + group.map((e) => `${e.bank}-${e.number}`).join(",");
      const isOpen = expandedDuplicateKeys.has(key);

      const tr = document.createElement("tr");
      const nameTd = document.createElement("td");
      nameTd.textContent = groupName;
      const countTd = document.createElement("td");
      countTd.className = "duplicate-group-count-cell";
      const countLabel = document.createElement("span");
      countLabel.textContent = `${group.length} identical copies`;
      // "..." opens the resolve picker (buildResolvePickerBody() below) for
      // exactly this group -- visible whether the row is expanded or not,
      // per explicit request, so opening the picker doesn't need expanding
      // first. Own click handler, not the row's -- stopPropagation() so it
      // doesn't ALSO toggle expand/collapse.
      const menuBtn = document.createElement("button");
      menuBtn.type = "button";
      menuBtn.className = "button is-small duplicate-resolve-menu-button";
      menuBtn.title = "Resolve duplicates in this group";
      menuBtn.textContent = "⋯";  // horizontal ellipsis -- a compact "more actions" affordance
      menuBtn.addEventListener("click", (ev) => {
        ev.stopPropagation();
        openResolvePicker(group, isProgram, /*requireByteExactMatch=*/true);
      });
      countTd.append(countLabel, menuBtn);
      tr.append(nameTd, countTd);

      tr.dataset.entryKey = key;
      if (isOpen) tr.classList.add("is-selected");
      tr.addEventListener("click", () => {
        if (expandedDuplicateKeys.has(key)) expandedDuplicateKeys.delete(key);
        else expandedDuplicateKeys.add(key);
        render();
      });
      tbody.appendChild(tr);

      if (isOpen) tbody.appendChild(buildDuplicateGroupRow(group, isProgram));
    }

    return table;
  }

  // Programs now get a bank-type suffix ("Bass 1 (HD-1)") -- an HD-1 and an
  // EXi Program sharing a name are two INDEPENDENT groups now
  // (findProgramNameCollisions()'s own doc comment in PcgFile.h), so two
  // groups can legitimately show the exact same bare name; the suffix is
  // what tells them apart at a glance. Combis have no such distinction
  // (group.bankType is always -1 there), so this is a no-op for them.
  function nameCollisionGroupLabel(group, isProgram) {
    const name = group.name || "(empty)";
    if (!isProgram) return name;
    const bankTypeName = PROGRAM_BANK_TYPE_NAMES[group.bankType];
    return bankTypeName ? `${name} (${bankTypeName})` : name;
  }

  // One "Same name, different content" group's expanded detail -- one
  // visually separated cluster of buttons per variant (style.css's
  // .name-collision-variant + a rule between them), so entries that ARE
  // byte-identical to each other read as one cluster and entries that
  // genuinely differ read as separate ones -- the whole point of this
  // check. The group's own title row (renderNameCollisionTable() below) has
  // its own "..." resolve-picker menu now (2026-08-25 -- consolidating
  // variants across this whole group, not just within one), but each
  // individual badge here stays a plain navigation button, same click/
  // Shift-click/Shift+Cmd-click convention as everywhere else -- there's
  // still no per-badge write action, only the group-level picker.
  function buildNameCollisionGroupRow(group, isProgram) {
    const tr = document.createElement("tr");
    tr.className = "editor-row";
    const td = document.createElement("td");
    td.colSpan = 2;

    const wrap = document.createElement("div");
    wrap.className = "duplicate-copies";
    group.variants.forEach((variant, i) => {
      const cluster = document.createElement("div");
      cluster.className = "bank-filter-row name-collision-variant";
      for (const m of variant.members) {
        const label = formatBankNumber({ isProgram, bank: m.bank, number: m.number }, m.bankType);
        const badge = document.createElement("button");
        badge.type = "button";
        badge.className = "button is-small bank-filter-button";
        setLabelWithSampleIcon(badge, label, isProgram ? programSampleKind(m) : null);
        badge.title =
          `${label} -- variant ${i + 1} of ${group.variants.length} sharing the name "${group.name}". ` +
          (variant.members.length > 1
            ? `Byte-identical to the ${variant.members.length - 1} other entr${variant.members.length > 2 ? "ies" : "y"} in this same cluster. `
            : "Its content differs from every other entry sharing this name. ") +
          "Click to jump there. Shift+click: opposite pane. Shift+Cmd+click: opposite pane, same coordinate, keep its own dataset.";
        badge.addEventListener("click", (ev) => {
          ev.stopPropagation();
          onJumpToInstrument({
            isProgram,
            bank: m.bank,
            number: m.number,
            from: null,
            toOpposite: ev.shiftKey,
            keepOppositeDataset: ev.metaKey,
          });
        });
        cluster.appendChild(badge);
      }
      wrap.appendChild(cluster);
    });
    td.appendChild(wrap);
    tr.appendChild(td);
    return tr;
  }

  function renderNameCollisionTable(groups, isProgram, emptyMessage) {
    const needle = getFilterText().trim().toLowerCase();
    const visibleGroups = groups.filter((g) => !needle || g.name.toLowerCase().includes(needle));

    if (visibleGroups.length === 0) {
      const empty = document.createElement("div");
      empty.className = "usage-empty";
      empty.textContent = emptyMessage;
      return empty;
    }

    const table = document.createElement("table");
    table.className = "table is-fullwidth is-hoverable is-narrow";
    table.innerHTML = colgroupHtml([8, 4]) + "<thead><tr><th>Name</th><th>Variants</th></tr></thead><tbody></tbody>";
    const tbody = table.querySelector("tbody");

    for (const group of visibleGroups) {
      const totalMembers = group.variants.reduce((sum, v) => sum + v.members.length, 0);
      // Includes bankType now (2026-08-25) -- an HD-1 "Bass 1" and an EXi
      // "Bass 1" are two INDEPENDENT groups now that grouping itself splits
      // on bank type (findProgramNameCollisions()'s own doc comment in
      // PcgFile.h), so the plain name alone is no longer a unique key here.
      // Always -1 for Combi groups, so this is a no-op there.
      const key = `${isProgram ? "p" : "c"}:${group.bankType}:${group.name}`;
      const isOpen = expandedCollisionKeys.has(key);

      const tr = document.createElement("tr");
      const nameTd = document.createElement("td");
      nameTd.textContent = nameCollisionGroupLabel(group, isProgram);
      const countTd = document.createElement("td");
      countTd.className = "duplicate-group-count-cell";
      const countLabel = document.createElement("span");
      countLabel.textContent = `${group.variants.length} variants, ${totalMembers} entries`;
      // "..." opens the SAME resolve-picker sidebar the byte-exact table's
      // own trigger uses (2026-08-25, per direct request: "Same name,
      // different content" entries often really are minor modifications of
      // the same sound, worth being able to consolidate the same way) --
      // flattened across ALL this group's variants (not just one), since
      // consolidating across variants is the whole point here.
      // requireByteExactMatch=false: the picker must never require these
      // entries to be byte-identical (they're expected to differ) and must
      // never clear a folded-in entry's own bytes (it's genuinely
      // different, non-recoverable content -- see resolvePicker's own doc
      // comment above for the full reasoning).
      const menuBtn = document.createElement("button");
      menuBtn.type = "button";
      menuBtn.className = "button is-small duplicate-resolve-menu-button";
      menuBtn.title = "Consolidate variants in this group";
      menuBtn.textContent = "⋯";
      menuBtn.addEventListener("click", (ev) => {
        ev.stopPropagation();
        openResolvePicker(
          group.variants.flatMap((v) => v.members),
          isProgram,
          /*requireByteExactMatch=*/false,
          { name: group.name, bankType: group.bankType }
        );
      });
      countTd.append(countLabel, menuBtn);
      tr.append(nameTd, countTd);

      if (isOpen) tr.classList.add("is-selected");
      tr.addEventListener("click", () => {
        if (expandedCollisionKeys.has(key)) expandedCollisionKeys.delete(key);
        else expandedCollisionKeys.add(key);
        render();
      });
      tbody.appendChild(tr);

      if (isOpen) tbody.appendChild(buildNameCollisionGroupRow(group, isProgram));
    }

    return table;
  }

  // The views available on EITHER sub-tab, chosen via the dropdown
  // render() builds below -- kept as one lookup table rather than inlined
  // per-branch logic so both sub-tabs (Programs/Combi) share exactly the
  // same option list/order. "banks" is the bank-pair bulk resolve view
  // (renderBankPairsTable(), 2026-10-11) over the same byte-exact groups
  // as "content".
  const DUPLICATE_VIEWS = [
    ["content", "Same content, different location"],
    ["banks", "Same content, by bank pair (bulk resolve)"],
    ["name", "Same name, different content"],
  ];

  function render() {
    panel.innerHTML = "";

    const body = document.createElement("div");
    body.className = "duplicates-body";

    // Vertical (rotated 90 degrees, see style.css) sub-tab strip -- Bulma's
    // own .is-link "pressed" look, remapped to this app's own --editor-
    // accent (darkorange) rather than Bulma's default blue, per explicit
    // request -- see style.css's shared .is-link override comment (also
    // used by bank-filter/pane-visibility buttons).
    const subtabs = document.createElement("div");
    subtabs.className = "duplicates-subtabs";
    for (const [key, label] of [
      ["programs", "Programs"],
      ["combi", "Combi"],
    ]) {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "button is-small duplicates-subtab-button" + (activeSubTab === key ? " is-link" : "");
      btn.textContent = label;
      btn.addEventListener("click", () => {
        if (activeSubTab === key) return;
        activeSubTab = key;
        render();
      });
      subtabs.appendChild(btn);
    }

    const content = document.createElement("div");
    content.className = "duplicates-content";

    // Replaces what used to be two always-stacked sections (2026-08-25, per
    // explicit request) -- a dropdown per sub-tab picks which one view
    // shows, the same "Same content, different location" / "Same name,
    // different content" wording the old section headings used, now as
    // <option> labels doing double duty as the section's own heading.
    const viewSelect = document.createElement("select");
    viewSelect.className = "duplicates-view-select";
    for (const [value, label] of DUPLICATE_VIEWS) {
      const opt = document.createElement("option");
      opt.value = value;
      opt.textContent = label;
      viewSelect.appendChild(opt);
    }
    viewSelect.value = activeView[activeSubTab];
    viewSelect.addEventListener("change", () => {
      activeView[activeSubTab] = viewSelect.value;
      render();
    });
    const viewSelectWrap = document.createElement("div");
    viewSelectWrap.className = "select is-small is-fullwidth duplicates-view-select-wrap";
    viewSelectWrap.appendChild(viewSelect);
    content.appendChild(viewSelectWrap);

    // Its own scrolling region, separate from `content` itself (2026-08-27,
    // reported directly: the sub-tab strip AND the view dropdown were both
    // scrolling away along with the table, instead of staying put like the
    // sub-tabs already visually suggest they should -- `content` holds
    // BOTH the dropdown above and this wrapper below, but only THIS one
    // scrolls; see style.css's own .duplicates-table-scroll comment for
    // the matching height/overflow chain fix this pairs with.
    const tableScroll = document.createElement("div");
    tableScroll.className = "duplicates-table-scroll";
    content.appendChild(tableScroll);

    const isProgram = activeSubTab === "programs";
    const exactGroups = isProgram ? duplicateGroups : combiDuplicateGroups;
    const noExactMessage = isProgram ? "No byte-exact duplicate Programs found." : "No byte-exact duplicate Combis found.";
    const view = activeView[activeSubTab];
    const table =
      view === "content"
        ? renderExactDuplicatesTable(exactGroups, isProgram, noExactMessage)
        : view === "banks"
          ? renderBankPairsTable(exactGroups, isProgram, noExactMessage)
          : renderNameCollisionTable(
            isProgram ? programNameCollisions : combiNameCollisions,
            isProgram,
            isProgram
              ? "No Programs share a name with different content."
              : "No Combis share a name with different content."
          );
    tableScroll.appendChild(table);

    body.append(subtabs, content);
    panel.appendChild(body);
  }

  // Calls window[fnName](...args), never throwing/rejecting -- treats a
  // missing binding (an older native build without it yet) or a genuine
  // failure the same way, as "nothing found." Reported directly: pane.js's
  // loadDataset() awaits setlistPanel.onDatasetChanged() then
  // libraryPanels.onDatasetChanged() (which reaches fetchDuplicates()
  // below) BEFORE its own updateCategoryTabAvailability() call -- the one
  // thing that actually enables ANY category tab. An uncaught rejection
  // here used to abort that whole chain, leaving Setlist/Programs/Combis
  // ALL stuck disabled, not just Duplicates -- confirmed by tracing
  // loadDataset()'s own sequential awaits, not guessed. One still-
  // experimental fetch failing must never be able to take down totally
  // unrelated tabs.
  async function safeFetch(fnName, ...args) {
    try {
      const fn = window[fnName];
      if (typeof fn !== "function") {
        log(`[Library:Duplicates] window.${fnName} isn't available (older build?) -- treating as empty.`);
        return [];
      }
      return await fn(...args);
    } catch (err) {
      log(`[Library:Duplicates] ${fnName} failed: ${err}`);
      return [];
    }
  }

  async function fetchDuplicates() {
    const datasetId = getDatasetId();
    if (datasetId == null) {
      duplicateGroups = [];
      combiDuplicateGroups = [];
      programNameCollisions = [];
      combiNameCollisions = [];
      return;
    }
    [duplicateGroups, combiDuplicateGroups, programNameCollisions, combiNameCollisions] = await Promise.all([
      safeFetch("findDuplicatePrograms", datasetId),
      safeFetch("findDuplicateCombis", datasetId),
      safeFetch("findProgramNameCollisions", datasetId),
      safeFetch("findCombiNameCollisions", datasetId),
    ]);
    log(
      `[Library:Duplicates] Loaded dataset ${datasetId}: ${duplicateGroups.length} Program duplicate group(s), ` +
        `${combiDuplicateGroups.length} Combi duplicate group(s), ${programNameCollisions.length} Program name ` +
        `clash(es), ${combiNameCollisions.length} Combi name clash(es).`
    );
  }

  // Wraps a synchronous DOM-building call the same way safeFetch() above
  // wraps a bridge call -- closes a real gap that reproduced the exact
  // incident safeFetch() was originally built for (2026-08-25, reported
  // directly: "setlist is again deactivated" after this session's Duplicates
  // rework): safeFetch() only ever protected the FETCH, never the render()
  // that immediately follows using that same still-new, still-evolving
  // data. A synchronous throw inside render() (or closeResolvePicker(),
  // which itself renders) propagates out of onDatasetChanged()/refresh()
  // below exactly the way a rejected fetch used to -- straight back into
  // pane.js's loadDataset() chain, BEFORE its own
  // updateCategoryTabAvailability() call, which is what actually disables
  // EVERY category tab (Setlist included), not just this one. Logs the
  // real error (not just "something failed") so a future occurrence is
  // actually diagnosable from the app's own log panel instead of only
  // showing up as "Setlist won't enable" with no further clue.
  function safeRender(fn, label) {
    try {
      fn();
    } catch (err) {
      log(`[Library:Duplicates] ${label} failed: ${err && err.stack ? err.stack : err}`);
    }
  }

  async function onDatasetChanged() {
    expandedDuplicateKeys.clear();
    expandedCollisionKeys.clear();
    // A genuinely NEW dataset (unlike refresh() below, called after e.g. a
    // resolve on the SAME dataset -- see pane.js's load()'s own doc
    // comment) -- any open resolve picker's `group` is a stale reference
    // into the OLD dataset's now-irrelevant data, so close it rather than
    // leave it showing meaningless entries.
    safeRender(closeResolvePicker, "closeResolvePicker()");
    await fetchDuplicates();
    safeRender(render, "render()");
  }

  async function refresh() {
    await fetchDuplicates();
    safeRender(render, "render()");
  }

  // getGroupCount exposed so pane.js's own updateCategoryTabAvailability()
  // can disable the Duplicates tab for a dataset with nothing to show on
  // EITHER sub-tab at all -- the common case for most real files, unlike
  // Setlist/Programs/Combis actually being genuinely empty.
  return {
    onDatasetChanged,
    refresh,
    render,
    getGroupCount: () =>
      duplicateGroups.length + combiDuplicateGroups.length + programNameCollisions.length + combiNameCollisions.length,
  };
}
