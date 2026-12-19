// The Combis category's own renderer -- pane.js's createLibraryPanels() (the
// shared Programs/Combis/Duplicates tab coordinator) instantiates
// createCombisPanel() below the same way it instantiates
// createProgramsPanel()/createDuplicatesPanel() (pane-program-editor.js).
// Combis rows are draggable (swap / move within a bank / move to a
// different bank -- see buildCombisRow's own comment, STATE.md's Combi
// rearrangement entry for the full design and why a Combi's own vacated
// slot is always safe to fill: unlike Programs, a Combi is only ever
// referenced by Set List slots, never by anything else).
//
// This file used to be library.js, the original everything-in-one-file
// Programs/Combis/Duplicates renderer -- Programs/Duplicates moved out to
// pane-program-editor.js and the shared tab-switching coordinator moved to
// pane.js on 2026-08-14 (neither is Combi-specific), leaving this file with
// nothing but Combis code; renamed the same day once nothing else was left
// to split out, completing the same file-per-editor direction pane-setlist-
// editor.js/pane-program-editor.js already established.

// Mirrors kronos::TimbreStatus's Off value (PcgFile.h: `enum class
// TimbreStatus { Off, Internal, External, Ex2, Unknown }`, Off = 0) -- the
// bridge sends this as a raw int now (EditorBridge stopped formatting it to
// a string 2026-08-15, see STATE.md), and "Off" is the only status this
// file ever actually branches on (Internal/External/Ex2 are never shown as
// text anywhere in this app today), so a single named constant is enough --
// no need for a full name-lookup table here the way FontSize/ProgramBankType
// (pane-setlist-editor.js/pane.js) need one for real display strings.
const TIMBRE_STATUS_OFF = 0;

// Switched on but Volume 0 -- assigned yet silent. `volume` is -1 when the
// record was too short to read it (EditorBridge::combiToValue()), so only an
// actual 0 counts.
function isTimbreVolumeZero(t) {
  return t.status !== TIMBRE_STATUS_OFF && t.volume === 0;
}

// A Timbre's raw MIDI channel (TimbreRef::midiChannel in PcgFile.h: 0-15 =
// channel 1-16, 16 = Global, per Korg's own table) as display text. Anything
// else (-1 unreadable, or a value outside Korg's range) shows as "Ch ?".
function formatTimbreChannel(raw) {
  if (raw === 16) return "Gbl";
  if (raw >= 0 && raw <= 15) return `Ch ${raw + 1}`;
  return "Ch ?";
}

// KARMA Modules A-D, as information (format doc §6.4): each module that
// runs or has a GE other than 0 (Korg's default), one per line like the
// Timbres below. A module whose Run is off is muted -- shown dimmed.
function buildKarmaModules(combi) {
  const wrap = document.createElement("div");
  const modules = (combi.karmaModules || [])
    .map((m, i) => ({ ...m, letter: "ABCD"[i] }))
    .filter((m) => m.run || m.ge > 0);
  const heading = document.createElement("div");
  heading.className = "usage-heading";
  heading.textContent = modules.length ? "KARMA modules:" : "KARMA modules: none set";
  wrap.appendChild(heading);
  if (!modules.length) return wrap;
  const list = document.createElement("ul");
  list.className = "usage-list timbre-list";
  for (const m of modules) {
    const li = document.createElement("li");
    li.className = m.run ? "" : "timbre-inactive-ref";
    const label = document.createElement("span");
    label.className = "timbre-label";
    label.textContent = `Module ${m.letter}:`;
    li.append(label, karmaGeSpan(m.ge));
    if (!m.run) li.append(" (not running)");
    list.appendChild(li);
  }
  wrap.appendChild(list);
  return wrap;
}


// The expandable detail row under a Combi: its KARMA modules and its switched-
// on Timbres, one per line -- shared by this file's Combis table and any other
// Combi list (an add-on's, e.g. the private library's view), so both look and
// behave the same. `colSpan` = the table's column count. `describeTimbre(t)`
// returns how one Timbre's Program reads there:
//   { ref, refSuffix, name, sampleKind, onJump(ev) | null, jumpTitle }
// -- with `onJump`, the reference is a jump button (stopPropagation is done
// here), otherwise plain text. `combi.timbres` entries need status, volume,
// midiChannel; `combi.karmaModules` [{ge, run}] (EditorBridge::combiToValue()).
function buildCombiDetailRow(combi, colSpan, describeTimbre) {
  const tr = document.createElement("tr");
  tr.className = "editor-row";  // reuses the shared expand-row look from pane.js/style.css
  const td = document.createElement("td");
  td.colSpan = colSpan;

  td.appendChild(buildKarmaModules(combi));

  const heading = document.createElement("div");
  heading.className = "usage-heading";
  heading.textContent = "Timbre Program references:";
  td.appendChild(heading);

  // Off Timbres are omitted entirely rather than listed dimmed -- a
  // 16-Timbre Combi that only really uses 2 or 3 doesn't need 13 lines to
  // scroll past. Filtered on status only, NOT isDefault (2026-10-11, per
  // direct request): isDefault means "Program reference is 0/0", which is
  // also a real INT-A 000 reference -- e.g. K1_20260418.PCG's U-A 000
  // Timbre 4 is on at Volume 118 pointing there, and used to be hidden.
  // One Timbre per line so a long Program reference has the row's full width
  // to wrap into. `i` stays the Timbre's own ORIGINAL 1-16 slot number even
  // with entries skipped.
  const activeTimbres = combi.timbres.filter((t) => t.status !== TIMBRE_STATUS_OFF);
  if (activeTimbres.length === 0) {
    const none = document.createElement("div");
    none.className = "usage-empty";
    none.textContent = "All 16 Timbres are switched off.";
    td.appendChild(none);
  } else {
    const list = document.createElement("ul");
    list.className = "usage-list timbre-list";
    combi.timbres.forEach((t, i) => {
      if (t.status === TIMBRE_STATUS_OFF) return;
      const li = document.createElement("li");
      // Dimmed when it's on at Volume 0 -- assigned but silent.
      li.className = isTimbreVolumeZero(t) ? "timbre-inactive-ref" : "";
      const label = document.createElement("span");
      label.className = "timbre-label";
      label.textContent = `Timbre ${i + 1}:`;
      const channel = document.createElement("span");
      channel.className = "timbre-channel";
      channel.textContent = formatTimbreChannel(t.midiChannel);
      channel.title = "MIDI channel";
      const d = describeTimbre(t);
      // A jump button looks/behaves like the Setlist table's own Bank button
      // (pane-setlist-editor.js); plain text when there's nowhere to jump.
      let refSpan;
      if (d.onJump) {
        refSpan = document.createElement("button");
        refSpan.type = "button";
        refSpan.className = "button is-small bank-jump-button timbre-ref";
        refSpan.title = d.jumpTitle || "";
        refSpan.addEventListener("click", (ev) => {
          ev.stopPropagation();
          d.onJump(ev);
        });
      } else {
        refSpan = document.createElement("span");
        refSpan.className = "timbre-ref";
      }
      setLabelWithSampleIcon(refSpan, d.ref, d.sampleKind || null, d.refSuffix || "");
      const nameSpan = document.createElement("span");
      nameSpan.className = "timbre-name";
      nameSpan.textContent = d.name || "";
      li.append(label, channel, refSpan, nameSpan);
      list.appendChild(li);
    });
    td.appendChild(list);
  }

  tr.appendChild(td);
  return tr;
}

// Combis table: filter/search + per-bank filter buttons + a Combis-only Set
// List filter dropdown (elements.bankFilterRow/selectControlRow -- the
// shared coordinator in pane.js owns their surrounding DOM/show-hide, this
// just renders INTO them), one row per Combi with an expandable Timbre-
// references row, and the three Combi rearrange drag gestures.
//
// `callbacks.findProgram(bank, number)` is pane-program-editor.js's
// createProgramsPanel().findProgram -- formatTimbreRef() below needs read
// access to a Program's name for a confirmed Timbre bank reference, handed
// down as a callback rather than reaching into that other file's closure
// directly. `callbacks.getSlotFilter()` is the coordinator's "Cross Dataset"
// dropdown pick (a Set of slot keys, or null), same as createProgramsPanel()'s.
function createCombisPanel(
  { panelTable, bankFilterRow, selectControlRow },
  {
    getDatasetId,
    getFilterText,
    getSlotFilter,
    getProgramBankType,
    findProgram,
    onJumpToSetlist,
    onJumpToInstrument,
    log,
    onRefreshOppositeLibrary,
    onNeedsFullReload,
    onSetlistRefsRepointed,
  }
) {
  let combis = [];
  // `${bank}-${number}` keys of every expanded Timbre row -- several can be
  // open at once. Safe to allow here in a way Setlist rows can't: every
  // Combi row is read-only, so there's no in-flight-edit data-corruption
  // risk multi-open needs to guard against (see pane-setlist-editor.js's
  // openPanels/openSlotEditors for that guard, which only matters once a
  // row can actually be written to).
  const expandedCombiKeys = new Set();
  // Bank-filter state -- `present` is which bank indices actually have
  // entries in the current dataset (recomputed on every fetch), `filter` is
  // which of those are currently "pressed" (shown), independently user-
  // toggleable. Only reset to match `present` (show everything) on a
  // genuinely new dataset (onDatasetChanged()) -- a same-dataset refresh
  // (refresh()) keeps whatever the user had filtered to instead.
  let combiPresentBanks = new Set();
  let combiBankFilter = new Set();

  // Set List filter for this panel only -- which Set List (if any) a shown
  // Combi must be referenced by, via the same `c.setlistUsages` array
  // already loaded for the "Set Lists"/"#STL" columns (EditorBridge::
  // listCombis() computes this once per dataset load from
  // PcgFile::setlistUsageCounts(), see its own doc comment in PcgFile.h --
  // no new backend work needed, this filter just re-slices data already in
  // memory). -1 means "no filter, show every Combi" (all bank-filtered rows
  // still apply). Reset to -1 only on a genuinely new dataset, same as the
  // bank filter above.
  let allSetlists = [];
  let selectedSetlistIndex = -1;

  function refreshBankButtons() {
    renderBankFilterRow(bankFilterRow, COMBI_BANK_NAMES, combiPresentBanks, combiBankFilter, () => render());
  }

  // Wired up once (not re-created per fetch/render) -- see
  // createSelectControlRow()'s own comment for why getters instead of
  // captured Set values.
  createSelectControlRow(selectControlRow, {
    getPresent: () => combiPresentBanks,
    getFilterSet: () => combiBankFilter,
    onChange: () => {
      refreshBankButtons();
      render();
    },
  });

  // This panel's own Set List filter dropdown, sitting right beside the
  // None/All/Invert buttons in the same row (appended into the same
  // container, not a separate one -- per explicit request). Options
  // repopulated on every fetch (populateSetlistFilterSelect() below) since
  // the Set List list is per-dataset, same lifecycle as
  // combiPresentBanks/combiBankFilter above.
  const setlistFilterSelect = document.createElement("select");
  setlistFilterSelect.className = "setlist-filter-select";
  {
    const wrap = document.createElement("div");
    wrap.className = "select is-small setlist-filter-select-wrap";
    wrap.appendChild(setlistFilterSelect);
    selectControlRow.appendChild(wrap);
    setlistFilterSelect.addEventListener("change", () => {
      selectedSetlistIndex = Number(setlistFilterSelect.value);
      render();
    });
  }

  // Rebuilds the dropdown's <option>s from `allSetlists` (refreshed on every
  // fetch) -- a fixed "All Set Lists" option (value -1, the default/no-
  // filter state) followed by one option per real Set List, same
  // `kronosNumber(index) + name` label pane-setlist-editor.js's own Set List
  // selector uses (populateSetlistSelect()) for a consistent look across
  // panes. Re-applies `selectedSetlistIndex` afterwards so a jumpToEntry()
  // or in-place refresh() doesn't silently reset an already-chosen filter.
  function populateSetlistFilterSelect() {
    setlistFilterSelect.innerHTML = "";
    const allOpt = document.createElement("option");
    allOpt.value = "-1";
    allOpt.textContent = "All Set Lists";
    setlistFilterSelect.appendChild(allOpt);
    for (const s of allSetlists) {
      const opt = document.createElement("option");
      opt.value = String(s.index);
      opt.textContent = `${kronosNumber(s.index)}  ${s.name}`;
      setlistFilterSelect.appendChild(opt);
    }
    setlistFilterSelect.value = String(selectedSetlistIndex);
  }

  // Small pill per Set List reference (name + slot number) -- only shown
  // when there are few enough (<=10) to stay readable; above that, the
  // "#STL" count column still shows the total, just without the
  // per-reference breakdown. Bulma's own `.tags`/`.tag` (a real pill/chip
  // component), not a hand-rolled one -- each pill is a `<button class=
  // "tag">` (Bulma styles `.tag` the same regardless of element) so it can
  // jump to that Set List slot, same as the Program usage row's own Set
  // List references (pane-program-editor.js's buildUsageRow()).
  function badgesCell(setlistUsages, combi) {
    const td = document.createElement("td");
    if (setlistUsages && setlistUsages.length > 0 && setlistUsages.length <= 10) {
      const wrap = document.createElement("div");
      wrap.className = "tags";
      for (const u of setlistUsages) {
        const badge = document.createElement("button");
        badge.type = "button";
        badge.className = "tag setlist-usage-badge";
        badge.textContent = `${u.setlistName} (${kronosNumber(u.songIndex)})`;
        badge.title =
          "Show this in the Setlist view (Shift+click: show in the opposite pane instead, switching its " +
          "dataset to match this one; Shift+Cmd+click: same, but keep whatever dataset the opposite pane " +
          "already has open)";
        badge.addEventListener("click", (ev) => {
          ev.stopPropagation();  // don't also toggle this Combi row's Timbre list open/closed
          onJumpToSetlist({
            setlistIndex: u.setlistIndex,
            songIndex: u.songIndex,
            from: { kind: "instrument", isProgram: false, bank: combi.bank, number: combi.number },
            toOpposite: ev.shiftKey,
            keepOppositeDataset: ev.metaKey,
          });
        });
        wrap.appendChild(badge);
      }
      td.appendChild(wrap);
    }
    return td;
  }

  // Formats one Timbre's Program reference for display: the confirmed bank
  // name when known, otherwise the raw numeric code so it's still honest
  // about what was found (see docs/content/format/index.md's "Combi Timbre references"
  // section -- only some bank codes have been identified so far). For a
  // confirmed bank, also shows the engine type (getProgramBankType(), same
  // per-bank map the Programs panel's own bank-filter buttons use) and the
  // actual Program name via findProgram() (pane-program-editor.js's
  // createProgramsPanel().findProgram, handed down as a callback). Only
  // ever called for a Timbre that's switched on -- buildTimbreRow() below
  // skips Off ones entirely before calling this.
  // Returns `{ref, name}` rather than one combined string -- buildTimbreRow()
  // renders them as two separately-aligned columns, so the Program name
  // isn't a plain divider/quote suffix hanging off a variable-length ref.
  //
  // Bank label source, deliberately not duplicated (2026-08-11): when
  // `programBank` is confirmed, the name comes from PROGRAM_BANK_NAMES
  // (pane.js's single source of truth for Program bank display names) --
  // NOT from `t.bankName`, which the backend sends as "" for exactly that
  // case (kronos::timbreBankName(), see its own doc comment in PcgFile.cpp).
  // `t.bankName` IS populated for a raw code confirmed by name but with no
  // PBK1 index at all -- GM (raw code 6, confirmed 2026-08-12) is the real
  // case this was built for: permanently indexless (not one of the 20
  // stored Program banks), so `programBank` stays null and this ref falls
  // through to the `t.bankName` branch below, showing "GM" with no Program
  // name (there's nothing to look one up from without a confirmed bank).
  function formatTimbreRef(t) {
    // The backend's own translation (EditorBridge::combiToValue(), kronos::
    // programBankForConfirmedTimbreCode()) -- the frontend used to keep a
    // hand-synced copy of that table here, which drifted twice (STATE.md).
    const programBank = t.programBank >= 0 ? t.programBank : null;
    const bank =
      programBank !== null
        ? PROGRAM_BANK_NAMES[programBank]
        : t.bankName
          ? abbreviateBankName(t.bankName)
          : `code ${t.rawBankCode}`;
    let ref = `${bank} ${kronosNumber(t.number)}`;
    let name = "";
    // Whether this confirmed bank actually has any data in the CURRENT
    // dataset -- `getProgramBankType()`'s map is built from
    // `PcgFile::programBankTypes()`, which only ever lists banks a PBK1/
    // MBK1 chunk was actually found for (see PcgFile.h's ProgramBankInfo
    // doc comment), so a `undefined` here reliably means "not in this
    // file", never "type unknown for some other reason". Confirmed real
    // 2026-09-21 (Narf Ultimate Covers K2.PCG): 224 Timbres across 90+
    // Combis reference USER-FF (raw code 29) even though that file's own
    // PRG1 container only holds 18 of the 20 banks -- a partial backup
    // export, not a numbering bug (see STATE.md). Without this check the
    // ref rendered as a normal "U-FF" jump button that led nowhere (the
    // Programs bank filter for it is correctly disabled, since there's
    // genuinely no data there) with no indication why.
    let bankPresent = false;
    let sampleKind = null;  // the referenced Program's own sample icon, see programSampleKind()
    if (programBank !== null) {
      const bankType = getProgramBankType(programBank);
      bankPresent = bankType != null;
      if (bankPresent) {
        ref += ` (${programBankTypeName(bankType)})`;
        const program = findProgram(programBank, t.number);
        if (program && program.name) name = program.name;
        sampleKind = programSampleKind(program);
      } else {
        ref += " (not in this backup)";
      }
    }
    // Kept apart from `ref` so the sample icon can sit right after the
    // engine type, before "(vol 0)" (setLabelWithSampleIcon()'s suffix):
    // switched on but Volume 0 -- assigned yet silent.
    const refSuffix = isTimbreVolumeZero(t) ? " (vol 0)" : "";
    // `programBank`/`bankPresent` (not just `ref`) are returned too --
    // buildTimbreRow() below needs both to know WHETHER a jump target
    // exists (only for a confirmed bank that's actually present in this
    // dataset -- an unidentified "code N" reference, or a confirmed bank
    // this backup simply doesn't include, has no real destination to jump
    // to) and, if so, which bank to jump to (this is a Timbre's own
    // rawBankCode-derived index, see kronos::
    // programBankForConfirmedTimbreCode()'s doc comment in PcgFile.h).
    return { ref, refSuffix, name, programBank, bankPresent, sampleKind };
  }

  // This pane's Timbre references: bank/number, engine and Program name from
  // this dataset (formatTimbreRef()), a jump to the Program when its bank is
  // in this file. The row itself is the shared buildCombiDetailRow().
  function buildTimbreRow(combi) {
    return buildCombiDetailRow(combi, 5, (t) => {  // Bank, Name, Set Lists, #STL, menu
      const { ref, refSuffix, name, programBank, bankPresent, sampleKind } = formatTimbreRef(t);
      const canJump = programBank !== null && bankPresent;
      return {
        ref,
        refSuffix,
        name,
        sampleKind,
        jumpTitle:
          `Show Program ${ref} in this pane's Programs view (Shift+click: show in the opposite pane ` +
          "instead, switching its dataset to match this one; Shift+Cmd+click: same, but keep whatever " +
          "dataset the opposite pane already has open -- e.g. jump to this same bank/number in your own " +
          "reference dataset, useful when this Timbre's Program is unremarkable/default and there's " +
          "nothing distinctive to match by content)",
        onJump: canJump
          ? (ev) =>
              onJumpToInstrument({
                isProgram: true,
                bank: programBank,
                number: t.number,
                from: { kind: "instrument", isProgram: false, bank: combi.bank, number: combi.number },
                toOpposite: ev.shiftKey,
                keepOppositeDataset: ev.metaKey,
              })
          : null,
      };
    });
  }

  // Combi table's own "Reset entry" -- clears the slot back to a blank
  // "- Init Combi -" record (EditorBridge::resetCombi()'s own doc comment
  // covers how the blank bytes are sourced live from the same bank, and why
  // it can refuse for a fully-populated bank). Confirmed first
  // (isDanger: true) since it can't be undone, same as Programs' own
  // resetEntry() (pane-program-editor.js). Unlike the drag gestures above,
  // a reset never repoints anything -- a Set List slot referencing this
  // (bank, number) keeps pointing at it, just showing different content
  // afterwards -- so this refreshes the Setlist tab too (both this pane and
  // the opposite one, if it shows the same dataset), not just the Combis
  // table: the Setlist panel keeps its own JS-side cache of each slot's
  // displayed name, which a reset wouldn't otherwise invalidate.
  async function resetEntry(c) {
    const label = formatBankNumber({ isProgram: false, bank: c.bank, number: c.number });
    const confirmed = await window.showConfirmDialog(
      `Reset ${label} ("${c.name || "(empty)"}") to a blank Init Combi? This can't be undone.`,
      { confirmLabel: "Reset", isDanger: true }
    );
    if (!confirmed) return;
    const result = await window.resetCombi(getDatasetId(), c.bank, c.number);
    if (!result.ok) {
      showToast(`Reset failed: ${result.error}`, { isError: true });
      return;
    }
    log(`[Library:Combis] Reset ${label} to a blank Init Combi.`);
    await onNeedsFullReload();
    await onRefreshOppositeLibrary(getDatasetId());
    await onSetlistRefsRepointed(getDatasetId());
  }

  // Header row's "Reset all entries" -- the visible rows only, see pane.js's
  // resetVisibleEntries(). Same reload chain as resetEntry() above, run once
  // after the whole batch.
  async function resetAllEntries(rows) {
    const done = await resetVisibleEntries(rows, {
      labelOf: (c) => formatBankNumber({ isProgram: false, bank: c.bank, number: c.number }),
      resetOne: (c) => window.resetCombi(getDatasetId(), c.bank, c.number),
      showToast,
    });
    if (done === 0) return;
    log(`[Library:Combis] Reset ${done} of ${rows.length} Combis to a blank Init Combi.`);
    await onNeedsFullReload();
    await onRefreshOppositeLibrary(getDatasetId());
    await onSetlistRefsRepointed(getDatasetId());
  }

  function render() {
    const needle = getFilterText().trim().toLowerCase();
    const rows = filterBySlots(filterByName(combis, needle), getSlotFilter())
      .filter((c) => combiBankFilter.has(c.bank))
      .filter(
        (c) => selectedSetlistIndex < 0 || (c.setlistUsages || []).some((u) => u.setlistIndex === selectedSetlistIndex)
      );

    panelTable.innerHTML = "";
    const table = document.createElement("table");
    table.className = "table is-fullwidth is-hoverable is-narrow combis-table";
    table.innerHTML =
      colgroupHtml([1.6, 3, null, 0.9, 0.8]) +
      "<thead><tr><th>Bank</th><th>Name</th><th>Set Lists</th>" +
      "<th title=\"Set List references\">#STL</th></tr></thead><tbody></tbody>";
    appendTableHeaderMenu(table, rows.length, [resetAllHeaderItem(() => resetAllEntries(rows))]);
    const tbody = table.querySelector("tbody");

    for (const c of rows) {
      const tr = document.createElement("tr");
      const nameTd = document.createElement("td");
      nameTd.textContent = c.name || "(empty)";
      // Row's own "more actions" menu (currently just Reset entry) -- a
      // real, always-visible **column** at the far right (2026-09-04, moved
      // out of the Name cell per direct request), not right-click-only.
      // Right-click/Ctrl+click still opens the same menu (below) for anyone
      // used to that, but reported directly that a button-less right-click
      // wasn't discoverable ("no hamburger") and, separately, that
      // Ctrl+click specifically opened SOMETHING but selecting an item did
      // nothing -- plausibly WKWebView's own native context menu rather
      // than this app's, since a genuine `contextmenu` DOM event isn't
      // guaranteed to fire for every input method that traditionally means
      // "right-click." A real button sidesteps that uncertainty entirely.
      // pane.js's menuCell() is the ONE place this button/column exists --
      // pane-program-editor.js's identical column calls the exact same
      // function, not a second hand-rolled copy.
      const rowMenuItems = [{ label: "Reset entry…", onSelect: () => resetEntry(c) }];
      tr.append(
        bankCell(false, c.bank, c.number),
        nameTd,
        badgesCell(c.setlistUsages, c),
        refCell(String(c.setlistReferenceCount), false),
        menuCell(rowMenuItems)
      );

      const key = `${c.bank}-${c.number}`;
      tr.dataset.entryKey = key;  // lets jumpToEntry() find this exact row after a re-render
      if (expandedCombiKeys.has(key)) tr.classList.add("is-selected");
      tr.addEventListener("click", () => {
        if (expandedCombiKeys.has(key)) expandedCombiKeys.delete(key);
        else expandedCombiKeys.add(key);
        render();
      });
      // Right-click local menu -- same shared scaffolding
      // (pane.js's showRowContextMenu()) and same item list the menu column
      // above uses. See resetEntry() below.
      tr.addEventListener("contextmenu", (ev) => {
        showRowContextMenu(ev, rowMenuItems);
      });

      // Same-dataset gestures, on the 3-zone drop (drag-and-drop.js's shared
      // makeRowDraggable()/dropZoneForEvent()) the Setlist table also uses:
      //  - Drop ONTO an EMPTY Combi row (its name case-insensitively
      //    contains "init combi" -- Korg's own literal "Init Combi", or this
      //    app's own vacated-slot rename, "- Init Combi -") -> COPY it there
      //    (PcgFile::copyCombi(), source untouched) -- the way to keep two
      //    variations of one patch, e.g. one tuned for a band with a brass
      //    section and one without. Deliberately NOT modifier-gated (Shift
      //    briefly was, 2026-09-04, reported not registering at all --
      //    confirmed even "held before starting the drag", so this app no
      //    longer trusts ANY modifier key during a drag on this platform;
      //    see drag-and-drop.js's shiftHeld() for what's still Shift-gated
      //    and its own now-updated doc comment). To MOVE a used Combi INTO
      //    an empty slot instead, drag the EMPTY slot ONTO the used one --
      //    the swap case right below already produces exactly that (the
      //    used Combi lands where the empty one was, an Init Combi is left
      //    behind at the used Combi's old spot), no modifier needed.
      //  - Drop ONTO any other (occupied) Combi row -> swap (same or
      //    different bank -- always safe, nothing is destroyed).
      //  - Drop BEFORE/AFTER a row in the SAME bank -> move within bank
      //    (shift the intervening range, PcgFile::moveCombiWithinBank()).
      //  - Drop BEFORE/AFTER a row in a DIFFERENT bank -> move to that bank,
      //    overwriting the target (PcgFile::moveCombiToBank()) -- there's no
      //    "shift" concept spanning two independent banks' 128-slot arrays,
      //    so before/after collapses to the same as onto once a bank
      //    boundary is crossed.
      // All of those are same-dataset only (a bank/number reference isn't
      // portable across two files' bank layouts, same reasoning as Setlist
      // slots) -- a cross-dataset drag isn't even shown as a valid target
      // for them. The one exception (2026-08-14): dropping onto an empty
      // slot in a DIFFERENT dataset copies (never moves -- cross-dataset
      // move isn't supported), via startCombiCrossDatasetCopy()
      // (frontend/combi-cross-dataset-panel.js) rather than window.copyCombi()
      // directly, since the Combi's Timbres can reference Programs that don't
      // exist in the destination yet and need resolving first.
      makeRowDraggable(tr, {
        zones: true,
        getPayload: () => ({ kind: "combi", datasetId: getDatasetId(), bank: c.bank, number: c.number }),
        classify: ({ dragged, zone }) => {
          // Only Combis -- a Program or Set List row from the other pane used
          // to light up here too and start a Combi copy of whatever Combi sat
          // at its bank/number (found 2026-12-10).
          if (dragged.kind !== "combi") return null;
          const sameDataset = dragged.datasetId === getDatasetId();
          const emptyTarget = looksLikeEmptyCombiName(c.name);
          // Cross-dataset: the ONE allowed gesture is copy-into-empty (the
          // source is never touched, so the destination's Set Lists can't
          // end up dangling) -- forced to the "on" zone regardless of where
          // in the row the cursor is.
          if (!sameDataset) return emptyTarget ? { effect: "copy", zone: "on" } : null;
          // Same dataset: onto empty = copy, onto occupied = swap,
          // before/after = move (within-bank shift, or overwrite the target
          // bank once a bank boundary is crossed).
          if (zone === "on") return { effect: emptyTarget ? "copy" : "move" };
          return { effect: "move" };
        },
        onDrop: async ({ source, zone }) => {
          if (source.datasetId === getDatasetId() && source.bank === c.bank && source.number === c.number) return;  // dropped on itself

          // A Combi from an add-on (drag-and-drop.js's makeExternalDragSource()):
          // its registered handler runs the copy, typically through
          // startCombiCrossDatasetCopy() with its own analyze/apply.
          if (source.external) {
            if (!looksLikeEmptyCombiName(c.name)) return;
            const handler = externalDropHandlers.get(source.external);
            if (!handler) {
              showToast(`Nothing handles a drop from "${source.external}".`, { isError: true });
              return;
            }
            await handler(source, {
              isProgram: false,
              datasetId: getDatasetId(),
              bank: c.bank,
              number: c.number,
              dstPaneEl: panelTable.closest(".pane"),
              targetLabel: formatBankNumber({ isProgram: false, bank: c.bank, number: c.number }),
              onApplied: async () => {
                await onNeedsFullReload();
                await onRefreshOppositeLibrary(getDatasetId());
              },
            });
            return;
          }

          const sourceLabel = formatBankNumber({ isProgram: false, bank: source.bank, number: source.number });
          const targetLabel = formatBankNumber({ isProgram: false, bank: c.bank, number: c.number });
          const targetLooksEmpty = looksLikeEmptyCombiName(c.name);

          if (source.datasetId !== getDatasetId()) {
            // Only the empty-slot COPY gesture goes cross-dataset -- classify
            // already coerced zone to "on" and rejected a non-empty target,
            // but re-check the target since a stale render is possible.
            if (!targetLooksEmpty) return;
            await startCombiCrossDatasetCopy({
              srcDatasetId: source.datasetId,
              srcBank: source.bank,
              srcNumber: source.number,
              dstDatasetId: getDatasetId(),
              dstBank: c.bank,
              dstNumber: c.number,
              dstPaneEl: panelTable.closest(".pane"),
              sourceLabel,
              targetLabel,
              onApplied: async () => {
                await onNeedsFullReload();
                await onRefreshOppositeLibrary(getDatasetId());
              },
            });
            return;
          }

          // Every non-copy branch appends its own "-- repointed N Set List
          // slot(s)" suffix; the copy branch deliberately doesn't -- a copy
          // NEVER repoints anything (setlistRefsRepointed is always 0 for
          // it, see copyCombi()'s own doc comment), so reporting it there
          // would only ever read "repointed 0", confusing noise rather than
          // information. Reported directly (2026-09-04): it used to be
          // appended unconditionally, after this whole if-chain.
          let result, description;
          if (zone === "on" && targetLooksEmpty) {
            result = await window.copyCombi(getDatasetId(), source.bank, source.number, c.bank, c.number);
            description = `Copied ${sourceLabel} -> ${targetLabel}.`;
          } else if (zone === "on") {
            result = await window.swapCombis(getDatasetId(), source.bank, source.number, c.bank, c.number);
            description = `Swapped ${sourceLabel} <-> ${targetLabel}`;
            if (result.ok) description += ` -- repointed ${result.setlistRefsRepointed} Set List slot(s).`;
          } else if (source.bank === c.bank) {
            // window.moveCombiWithinBank() takes the moving Combi's FINAL
            // resting slot (PcgFile::moveCombiWithinBank() shifts the whole
            // intervening range, then drops the record at exactly
            // `toNumber`) -- drag-and-drop.js's shared finalIndexForInsert()
            // converts the drop zone + target position into that.
            const toNumber = finalIndexForInsert(zone, c.number, source.number);
            if (toNumber === source.number) return;  // adjacent drop -- no real move
            result = await window.moveCombiWithinBank(getDatasetId(), c.bank, source.number, toNumber);
            description = `Moved ${sourceLabel} to position ${kronosNumber(toNumber)}`;
            if (result.ok) description += ` -- repointed ${result.setlistRefsRepointed} Set List slot(s).`;
          } else {
            result = await window.moveCombiToBank(getDatasetId(), source.bank, source.number, c.bank, c.number);
            description = `Moved ${sourceLabel} -> ${targetLabel}, overwriting it`;
            if (result.ok) description += ` -- repointed ${result.setlistRefsRepointed} Set List slot(s).`;
          }

          if (!result.ok) {
            showToast(result.error, { isError: true });
            return;
          }
          showToast(description);
          await onNeedsFullReload();
          await onRefreshOppositeLibrary(getDatasetId());
          // A swap/move-within-bank/move-to-bank can repoint real Set List
          // references (a copy never does -- setlistRefsRepointed is always 0
          // for it, see copyCombi()'s own doc comment) -- the Setlist tab's
          // own cached entries need refreshing too, in both this pane and the
          // opposite one, or they'd keep showing the pre-repoint bank/number.
          if (result.setlistRefsRepointed > 0) await onSetlistRefsRepointed(getDatasetId());
        },
      });

      tbody.appendChild(tr);

      if (expandedCombiKeys.has(key) && c.timbres) tbody.appendChild(buildTimbreRow(c));
    }

    panelTable.appendChild(table);
  }

  async function fetchCombis() {
    const datasetId = getDatasetId();
    if (datasetId == null) {
      combis = [];
      allSetlists = [];
    } else {
      combis = await window.listCombis(datasetId);
      allSetlists = await window.listSetlists(datasetId);
      log(`[Library:Combis] Loaded dataset ${datasetId}: ${combis.length} Combis.`);
    }
    combiPresentBanks = new Set(combis.map((c) => c.bank));
    // Same as fetchPrograms() (pane-program-editor.js): every Combi write ends
    // in this re-fetch -- drop a Cross Dataset result whose file was edited.
    await revalidateCrossDatasetResults();
  }

  // Called by the coordinator (pane.js's createLibraryPanels()) whenever the
  // shared dataset selection changes to a genuinely NEW dataset -- previous
  // filter selections belong to a different file's banks and mean nothing
  // here, so reset to "show everything."
  async function onDatasetChanged() {
    expandedCombiKeys.clear();
    await fetchCombis();
    combiBankFilter = new Set(combiPresentBanks);
    selectedSetlistIndex = -1;
    refreshBankButtons();
    populateSetlistFilterSelect();
    render();
  }

  // Called by the coordinator for every OTHER reload (e.g. after a Combi
  // rearrange, or a duplicate Program gets resolved -- which can repoint a
  // Combi Timbre reference) -- the SAME dataset just changed underneath this
  // view, so re-fetch but keep whatever the user had filtered to.
  async function refresh() {
    await fetchCombis();
    combiBankFilter = new Set([...combiBankFilter].filter((b) => combiPresentBanks.has(b)));
    refreshBankButtons();
    populateSetlistFilterSelect();
    render();
  }

  // Called by the coordinator (via its own jumpToEntry()) after already
  // switching to the "combis" tab -- expands this exact entry's Timbre row
  // and scrolls it into view, same as clicking the row directly. Makes sure
  // the target bank's filter button is "pressed" first, and resets the Set
  // List filter to "All Set Lists" so a filter chosen for browsing doesn't
  // silently hide the exact entry someone just clicked through to from a
  // Setlist row or a Combi Timbre reference.
  function jumpToEntry(bank, number) {
    const key = `${bank}-${number}`;
    expandedCombiKeys.add(key);
    combiBankFilter.add(bank);
    refreshBankButtons();
    selectedSetlistIndex = -1;
    populateSetlistFilterSelect();
    render();
    const row = panelTable.querySelector(`[data-entry-key="${key}"]`);
    if (row) scrollRowBelowHeader(row);
  }

  // getCombiCount exposed so pane.js's own updateCategoryTabAvailability()
  // can disable the Combis tab for a dataset with none at all.
  return { onDatasetChanged, refresh, render, jumpToEntry, getCombiCount: () => combis.length };
}
