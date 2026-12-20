// Fallback bridge for plain-browser mode (open index.html directly, no
// native app build). Fabricates fake data so the "Open..." button, the Set
// List picker, filter/search, and drag-and-drop swap/copy can all be
// exercised with real devtools -- but it CANNOT open real files: a plain
// browser page has no filesystem access at all (that's a web-platform
// restriction, not a Choc one -- Choc's native bridge is what gives the
// real app actual access to disk), so openFileDialog() below fakes a
// picker via window.prompt() instead of a real one.
//
// When running inside the native app, choc's addInitScript() injects the
// real window.openFileDialog/listDatasets/listSetlists/getEntries/
// copyEntry/reorderSongEntry *before* this script runs, so this file becomes
// a no-op there.
(function () {
  if (window.openFileDialog) return;

  console.warn(
    "[mock_bridge] No native bridge detected -- running in plain-browser mode with fabricated " +
      "Set List data. Dropped files are NOT actually parsed (browsers can't read arbitrary binary " +
      "formats meaningfully here anyway); see README.md."
  );

  const mockSongsByList = [
    ["Rolling in the Deep", "Sex on Fire", "Keep the Faith", "Separate Ways", "Call Me", "Weak"],
    ["Burning down the House", "Aint no Love in the City", "Smooth", "Fragile", "Gravity"],
    ["Marillion", "Marillion", "Marillion"],
    ["Pink Floyd"],
  ];

  // Real Comment text the project owner confirmed renders "nearly identical"
  // to an actual Kronos (pane.js's Font-size-driven wrap preview, see
  // STATE.md) -- planted on Setlist 000 / Song 000 below so the preview can
  // be exercised in mock/browser mode too, without the real native app.
  // Exact whitespace/line breaks preserved as given, not reformatted.
  const MOCK_WRAP_TEST_COMMENT =
    "Intro (1): [e-#f-h]  oben bolero h, #c, e  rechts Tonleiter\n" +
    "                 single note: a__   Ende: d__\n" +
    "Str (2): D   A/#c   bm7   bm7 | G   D/#f   em7\n" +
    "             #fm   G   D   A\n" +
    "Ref (3): D   A/#c   em7 | em7   G   A |:2\n" +
    "              D   A  em\n" +
    "Str (2): wie Str1 | 1/2 Str1 | A D A\n" +
    "Bridge (4): C+c, G+h, #A, F+a | C G dm A\n" +
    "8 * Ref (bm / D im Wechsel)";

  const datasets = {};  // datasetId -> { displayName, setlists: [{index, name}], songs: {setlistIndex: [{index, label}]}, programs, combis }
  let nextDatasetId = 1;

  const ok = (extra) => Promise.resolve(Object.assign({ ok: true }, extra));
  const fail = (error) => Promise.resolve({ ok: false, error });

  // looksLikeEmptyProgramName()/looksLikeEmptyCombiName() are shared
  // globals now (pane.js, 2026-08-15, loaded before this file) -- this
  // mock's own fake datasets (makeFakePrograms() etc.) only ever use blank
  // names for "free" anyway, so reusing the real check mostly just keeps
  // the fake in sync with the real backend's rule rather than fixing an
  // actual observable mock bug.

  // This mock's own fixed 2-bank world (bank 0 = HD-1, bank 1 = EXi,
  // mirroring makeFakePrograms()'s own layout) -- one place for the "which
  // type is this bank" rule instead of the same ternary written out
  // independently at each call site (previously 3 of them).
  function mockBankType(bank) {
    return bank === 0 ? 0 : 1;
  }

  // A bank's type in one dataset: one added by addProgramBank() below has
  // the type it was added with, the two built-in banks mockBankType()'s.
  function datasetBankType(dataset, bank) {
    const added = dataset.addedBankTypes && dataset.addedBankTypes[bank];
    return added != null ? added : mockBankType(bank);
  }

  function makeFakeSong(k, label) {
    return {
      index: k,
      label,
      paramsFound: label !== "",
      isProgram: k % 4 !== 0,
      bank: 0,
      rawBankCode: 0,  // INT-A: raw code = file-order index for INT-A..D (PcgFile.cpp's kConfirmedTimbreBanks)
      bankName: "",  // kronos::timbreBankName(): only name-only banks (e.g. GM) have one
      number: k,
      color: (k % 16) + 1,  // cycle through all 16 real colors (pane.js's SETLIST_COLOR_NAMES/_HEX) for visual testing
      holdTime: 5,
      volume: 127,
      fontSize: 0,  // kronos::FontSize::S -- baseline/default, matches SlotParams' own default (PcgFile.h)
      transpose: 0,  // not tracked in mock mode (see makeFakeSlotBytes()), always decodes as 0
      comment: "",
      instrumentName: "",
    };
  }

  // Mock mode has no real SBK1 bytes to hand back -- getSongRecordBytes()/
  // putSongRecordBytes() below need SOME 542-byte buffer that the real
  // frontend/components/kronos codecs can decode/encode against, so this
  // synthesizes one from a fake entry's own fields, close enough to the
  // real byte layout (docs/content/format/index.md §4.3, src/kronos/PcgFile.cpp's kSbk*
  // constants) for Color (byte+12 bits2-5)/Volume (byte+16)/Font size
  // (byte+12 bits6-7 + byte+17 bit4)/Comment (byte+18..) to round-trip
  // correctly. Transpose/isProgram's other bits aren't reconstructed (mock
  // entries don't track them), so they'll always decode as their zero/
  // default value here -- fine, no mock UI reads them.
  // Mirrors makeFakeSlotBytes() below, but for the separate SDB1 name
  // record (PcgFile::nameRecordBytes()'s real 28-byte shape: a 24-byte
  // ASCII name + a 4-byte trailer) -- mock entries only have one `label`
  // field standing in for both a real slot's name AND its params, so this
  // just projects that same label into the name-record shape.
  const NAME_RECORD_SIZE = 28;
  function makeFakeNameBytes(entry) {
    const bytes = new Uint8Array(NAME_RECORD_SIZE);
    const label = entry.label || "";
    for (let i = 0; i < label.length && i < 24; i++) {
      bytes[i] = label.charCodeAt(i) & 0xff;
    }
    return bytes;
  }

  const SBK_RECORD_SIZE = 542;
  function makeFakeSlotBytes(entry) {
    const bytes = new Uint8Array(SBK_RECORD_SIZE);
    const colorField = ((Math.max(1, Math.min(16, entry.color)) - 1) << 2) & 0x3c;
    // entry.fontSize is already the raw kronos::FontSize value (0-4) --
    // same bit-packing setlist-editor-comment-and-font.js's encodeSetlistComment() uses.
    const fontValue = entry.fontSize ?? 0;
    const fontLowBits = (fontValue & 2 ? 0x80 : 0) | (fontValue & 1 ? 0x40 : 0);
    // Korg SetList.txt slot layout: name 0-23, params 24-29, Comment 30.
    const label = entry.label || "";
    for (let i = 0; i < label.length && i < 24; i++) bytes[i] = label.charCodeAt(i) & 0xff;
    bytes[24] = colorField | fontLowBits | (entry.isProgram ? 0x01 : 0x00);
    bytes[25] = entry.bank & 0x1f;
    bytes[26] = entry.number & 0xff;
    bytes[27] = (entry.holdTime + 1) & 0xff;
    bytes[28] = Math.max(0, Math.min(127, entry.volume));
    bytes[29] = fontValue & 4 ? 0x10 : 0x00;
    const comment = entry.comment || "";
    for (let i = 0; i < comment.length && 30 + i < SBK_RECORD_SIZE; i++) {
      bytes[30 + i] = comment.charCodeAt(i) & 0xff;
    }
    return bytes;
  }

  // Mock-only Programs -- deliberately includes a repeated name ("Init
  // Program") on two different banks, standing in for a real byte-exact
  // duplicate (the real bridge hashes full record content; this fake data
  // has no such content to hash, so duplicates here are grouped by name
  // instead, purely for exercising the Duplicates tab's UI).
  function makeFakePrograms() {
    const names = ["Berlin Grand SW2 U.C.", "Rain Again", "Init Program", "Init Program", "Subdivisions"];
    const programs = [];
    for (let bank = 0; bank < 2; bank++) {
      names.forEach((name, number) =>
        // bank 0/1 are both within the confirmed INT-A..D range (see
        // kronos::isConfirmedTimbreProgramBank()), so mock mode marks
        // Combi refs available too, mirroring the real bridge. bankType
        // here is purely cosmetic (alternating HD-1/EXi by bank) -- mock
        // mode has no real bytes to classify, see PcgFile.h's
        // ProgramBankType doc comment for how the real bridge does this.
        programs.push({
          bank,
          number,
          name,
          bankType: mockBankType(bank),
          // Mirrors the real Init-Program-EXi.raw template's own factory
          // default (AL-1) for the mock's EXi bank, Off (0) for its HD-1
          // bank -- see pane.js's EXI_ALGORITHM_NAMES doc comment for the
          // confirmed enum/offset this stands in for. bank1/number0
          // ("Berlin Grand SW2 U.C.") is deliberately SGX-2 (8) instead --
          // gives the Programs table's SGX-2 open-editor button (2026-08-16)
          // a real row to exercise in mock/browser mode too, not just the
          // real app.
          exiAlgorithmType: mockBankType(bank) === 1 ? (bank === 1 && number === 0 ? 8 : 2) : 0,
          // One HD-1 row playing user samples (orange icon) and one playing
          // Korg EXs samples (gray icon), so both sample icons (pane.js's
          // sampleIcon()) have a row to show in mock mode -- stand-ins for
          // ProgramInfo::usesUserSamples/usesExsSamples.
          usesUserSamples: mockBankType(bank) === 0 && number === 1,
          usesExsSamples: mockBankType(bank) === 0 && number === 4,
          // ProgramInfo::karmaGe -- a preset GE, and on number 2 a User GE
          // (2048+), so both looks of karmaGeSpan() show in mock mode.
          karmaGe: number === 2 ? 2074 : 652,
          setlistReferenceCount: 0,
          combiReferenceCountAvailable: true,
          combiReferenceCount: 0,
        })
      );
      // One genuinely empty slot per bank (number 5) -- gives copyProgram()
      // below a real target to succeed into, not just reject; every other
      // slot above already has a name, so a same-type drop onto one of
      // those correctly exercises the "target slot occupied" rejection
      // instead.
      programs.push({
        bank,
        number: names.length,
        name: "",
        bankType: mockBankType(bank),
        exiAlgorithmType: mockBankType(bank) === 1 ? 2 : 0,
        usesUserSamples: false,
        usesExsSamples: false,
        setlistReferenceCount: 0,
        combiReferenceCountAvailable: true,
        combiReferenceCount: 0,
      });
    }
    return programs;
  }

  // Mock-only Timbre references -- three "active" slots followed by 13
  // defaults, standing in for the real bridge's per-Combi Timbre array
  // (see docs/content/format/index.md's "Combi Timbre references" section).
  // bankName is "" for all of these on purpose, matching the real bridge's
  // contract exactly (kronos::timbreBankName()'s own doc comment in
  // PcgFile.cpp, EditorBridge.cpp's combiToValue()): rawBankCode 0/1/20 all
  // have a confirmed PBK1 index, so the real backend leaves bankName blank
  // and expects the frontend to derive the name from
  // PROGRAM_BANK_NAMES[programBank] itself (pane-combi-editor.js's formatTimbreRef())
  // -- hardcoding "INT-B"/"USER-D" here would just be a second copy of that
  // same fact, exactly the kind of drift-prone duplication removed
  // elsewhere (2026-08-11).
  function makeFakeTimbres() {
    const timbres = [
      // number:0/rawBankCode:1 deliberately matches makeFakePrograms()'s own
      // bank1/number0 ("Berlin Grand SW2 U.C.") -- exercises the new name/
      // engine-type lookup in mock mode too, not just the real bridge.
      // status is the raw kronos::TimbreStatus value now (Off=0/Internal=1/
      // External=2/Ex2=3), matching EditorBridge's own contract -- see
      // pane-combi-editor.js's TIMBRE_STATUS_OFF.
      // midiChannel is raw (0-15 = Ch 1-16, 16 = Global) -- Timbres 1 and 2
      // share a channel, like real layered Combis do.
      { number: 0, rawBankCode: 1, bankName: "", status: 1, isDefault: false, volume: 127, midiChannel: 0 },
      // On but Volume 0 -- exercises the "(vol 0)" marker.
      { number: 15, rawBankCode: 20, bankName: "", status: 1, isDefault: false, volume: 0, midiChannel: 0 },
      // A real reference that's currently switched off -- hidden in the
      // Combi Timbre list, still counted as a Program usage.
      { number: 90, rawBankCode: 0, bankName: "", status: 0, isDefault: false, volume: 100, midiChannel: 2 },
      // GM (raw code 6, confirmed 2026-08-12) -- permanently indexless, so
      // bankName IS populated here (unlike the entries above) -- exercises
      // the "confirmed by name, no jump-to-Program button, no Program
      // name" display case in mock mode too.
      { number: 91, rawBankCode: 6, bankName: "GM", status: 1, isDefault: false, volume: 90, midiChannel: 16 },
      // On, pointing at INT-A 000 (Program 0/0 -- isDefault, but still
      // listed since only Off hides a Timbre now).
      { number: 0, rawBankCode: 0, bankName: "", status: 1, isDefault: true, volume: 118, midiChannel: 3 },
    ];
    for (let i = timbres.length; i < 16; i++) {
      timbres.push({ number: 0, rawBankCode: 0, bankName: "", status: 0, isDefault: true, volume: 127, midiChannel: i });
    }
    return timbres;
  }

  function makeFakeCombis() {
    const names = ["K-Lab: Katja's House", "Stradivarius Goes POP", "Rolling in the Deep"];
    const combis = [];
    for (let bank = 0; bank < 2; bank++) {
      names.forEach((name, number) => {
        // "Rolling in the Deep" gets a fabricated usage so the Set List
        // "badges" column has something real to render in mock mode too.
        const setlistUsages =
          name === "Rolling in the Deep"
            ? [{ setlistIndex: 1, setlistName: "Mock List 1", songIndex: 0 }]
            : [];
        combis.push({
          bank,
          number,
          name,
          setlistReferenceCount: setlistUsages.length,
          setlistUsages,
          timbres: makeFakeTimbres(),
          // CombiInfo::karmaModules -- A running a preset GE, B set but muted
          // (Run off), C/D at Korg's default.
          karmaModules: [
            { ge: 652, run: true },
            { ge: 2074, run: false },
            { ge: 0, run: false },
            { ge: 0, run: false },
          ],
        });
      });
      // One genuinely blank "Init Combi" per bank -- gives moveCombiToBank()
      // below a real same-bank filler to vacate a slot into, mirroring
      // makeFakePrograms()'s own "one empty slot per bank" pattern. Real
      // Init Combi records are abundant in real files (see STATE.md); mock
      // mode only needs one per bank to exercise the happy path.
      combis.push({
        bank,
        number: names.length,
        name: "Init Combi",
        setlistReferenceCount: 0,
        setlistUsages: [],
        timbres: makeFakeTimbres(),
      });
    }
    return combis;
  }

  function makeFakeFile(fileName) {
    const names = ["Mock Set List", ...mockSongsByList.map((_, i) => `Mock List ${i + 1}`)];
    const setlists = names.map((name, index) => ({ index, name: `${name} (${fileName})` }));
    const songs = {};
    setlists.forEach((s, i) => {
      const titles = mockSongsByList[i - 1] || [];
      songs[s.index] = Array.from({ length: 16 }, (_, k) => makeFakeSong(k, titles[k] || ""));
    });

    // Setlist 000's songs are otherwise all blank (index 0 has no entry in
    // mockSongsByList, deliberately -- see the `titles[i - 1]` offset
    // above), so Song 000 needs a real label of its own here to actually
    // have paramsFound=true and be clickable at all.
    if (songs[0] && songs[0][0]) {
      songs[0][0] = makeFakeSong(0, "Wrap Test");
      songs[0][0].comment = MOCK_WRAP_TEST_COMMENT;
    }

    return { displayName: fileName, setlists, songs, programs: makeFakePrograms(), combis: makeFakeCombis(), dirty: false, editCount: 1 };
  }

  // Every mock write goes through this -- mirrors PcgFile::writeIntoData()
  // setting isDirty() and bumping editCount() together.
  function markEdited(dataset) {
    dataset.dirty = true;
    dataset.editCount++;
  }

  // A plain browser tab can't show a real native file picker (or read an
  // arbitrary local path at all) -- window.prompt() stands in for it here
  // just so the "Open..." button has SOMETHING to do in mock mode.
  window.openFileDialog = () => {
    const displayName = window.prompt("Mock mode has no real file picker -- type a fake file name:", "mock-file.pcg");
    if (!displayName) return Promise.resolve({ ok: true, cancelled: true });
    // Mirrors the real bridge's dedup (EditorBridge::openFileAtPath): typing
    // the same fake name twice reuses the existing mock dataset instead of
    // creating a duplicate, so mock mode exercises the same "already open"
    // behavior the native dialog does.
    const existingId = Object.keys(datasets).find((id) => datasets[id].displayName === displayName);
    if (existingId) {
      const d = datasets[existingId];
      return ok({ datasetId: Number(existingId), displayName: d.displayName, setlistCount: d.setlists.length,
                  dirty: d.dirty, editCount: d.editCount, alreadyOpen: true });
    }
    const datasetId = nextDatasetId++;
    const d = (datasets[datasetId] = makeFakeFile(displayName));
    // Same fields as EditorBridge::datasetResultValue().
    return ok({ datasetId, displayName: d.displayName, setlistCount: d.setlists.length, dirty: d.dirty, editCount: d.editCount });
  };

  // Mirrors openFileDialog() above -- mock mode can't write a real file
  // either, so window.prompt() stands in for the native Save dialog just so
  // the "Save As..." button has something to do.
  window.saveFileDialog = (datasetId) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    const path = window.prompt("Mock mode can't write a real file -- type a fake save path:", dataset.displayName);
    if (!path) return Promise.resolve({ ok: true, cancelled: true });
    dataset.dirty = false;  // mirrors PcgFile::save() clearing isDirty() on success
    return ok({ path });
  };

  // EditorBridge::openHtmlInBrowser() writes a temp file and opens it in the
  // default browser; in mock mode we already ARE in a browser, so a new tab
  // on a blob: URL shows the same page.
  window.openHtmlInBrowser = (fileName, html) => {
    const url = URL.createObjectURL(new Blob([html], { type: "text/html" }));
    if (!window.open(url, "_blank")) return fail("The browser blocked the new tab (pop-up blocker?)");
    return ok({ path: fileName });
  };

  window.listDatasets = () =>
    Promise.resolve(
      Object.entries(datasets).map(([datasetId, d]) => ({
        datasetId: Number(datasetId),
        displayName: d.displayName,
        setlistCount: d.setlists.length,
        dirty: d.dirty,
        editCount: d.editCount,
      }))
    );

  window.closeDataset = (datasetId) => {
    delete datasets[datasetId];
    return ok();
  };

  // Mirrors EditorBridge::isDatasetDirty() -- a direct point query, not
  // routed through the cached/broadcast listDatasets() list (see
  // pane.js's unloadDatasetButton click handler for why that matters).
  window.isDatasetDirty = (datasetId) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    return ok({ dirty: dataset.dirty });
  };

  window.listSetlists = (datasetId) => Promise.resolve(datasets[datasetId] ? datasets[datasetId].setlists : []);

  window.getEntries = (datasetId, setlistIndex) => {
    const dataset = datasets[datasetId];
    if (!dataset || !dataset.songs[setlistIndex]) return Promise.resolve([]);
    // Mirrors EditorBridge::getEntries(): usesUserSamples/usesExsSamples are read off
    // the referenced Program itself, at request time.
    return Promise.resolve(
      dataset.songs[setlistIndex].map((song) => {
        const program =
          song.paramsFound && song.isProgram
            ? dataset.programs.find((p) => p.bank === song.bank && p.number === song.number)
            : null;
        return {
          ...song,
          usesUserSamples: !!(program && program.usesUserSamples),
          usesExsSamples: !!(program && program.usesExsSamples),
        };
      })
    );
  };

  // Mirrors PcgFile::reorderSong()'s semantics: `.index` is a slot's
  // POSITION in the Set List (always 0..N-1 by array order for mock data),
  // not content tied to a particular song -- moving an entry means
  // splicing its content to a new position and letting every slot between
  // the old and new position shift by one, exactly what Array.splice()
  // does here. Backs the Setlist drag-and-drop "insert before/after"
  // gesture (pane.js's dropZoneForEvent()/app.js's onDropEntry()).
  window.reorderSongEntry = (datasetId, setlistIndex, fromIndex, toIndex) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no such Set List loaded`);
    const fromIdx = list.findIndex((e) => e.index === fromIndex);
    const toIdx = list.findIndex((e) => e.index === toIndex);
    if (fromIdx < 0 || toIdx < 0) return fail("Entry index out of range");
    if (fromIdx === toIdx) return ok();
    const [moved] = list.splice(fromIdx, 1);
    list.splice(toIdx, 0, moved);
    list.forEach((e, i) => { e.index = i; });
    markEdited(datasets[datasetId]);
    return ok();
  };

  window.copyEntry = (srcDatasetId, srcSetlistIndex, srcIndex, dstDatasetId, dstSetlistIndex, dstIndex) => {
    const srcList = datasets[srcDatasetId] && datasets[srcDatasetId].songs[srcSetlistIndex];
    const dstList = datasets[dstDatasetId] && datasets[dstDatasetId].songs[dstSetlistIndex];
    if (!srcList || !dstList) return fail("Source or destination Set List not loaded");
    const srcIdx = srcList.findIndex((e) => e.index === srcIndex);
    const dstIdx = dstList.findIndex((e) => e.index === dstIndex);
    if (srcIdx < 0 || dstIdx < 0) return fail("Entry index out of range");
    const dstOriginalIndex = dstList[dstIdx].index;
    dstList[dstIdx] = Object.assign({}, srcList[srcIdx], { index: dstOriginalIndex });
    return ok();
  };

  // The Setlist header menu's copy items -- same dataset only, overwrites
  // dstSetlistIndex's slots with srcSetlistIndex's content (all of them, or
  // just `slots`, each to the same slot), keeping each dst slot's own
  // `.index` (position) -- mirrors PcgFile::copySetlist() only moving
  // content, never the destination Set List's own slot count/positions.
  window.copySetlistEntries = (datasetId, srcSetlistIndex, dstSetlistIndex, slots) => {
    const srcList = datasets[datasetId] && datasets[datasetId].songs[srcSetlistIndex];
    const dstList = datasets[datasetId] && datasets[datasetId].songs[dstSetlistIndex];
    if (!srcList || !dstList) return fail(`Dataset ${datasetId} has no such Set List loaded`);
    if (srcSetlistIndex === dstSetlistIndex) return ok();
    for (let i = 0; i < dstList.length; i++) {
      if (slots && !slots.includes(i)) continue;
      if (srcList[i]) dstList[i] = Object.assign({}, srcList[i], { index: dstList[i].index });
    }
    markEdited(datasets[datasetId]);
    return ok();
  };

  // A-Z/Z-A (pane.js's setlistRow sort buttons) -- a REAL, immediate
  // reorder now, not a display-only convenience (see PcgFile::
  // sortSetlist()'s own doc comment for why). Mirrors its empty-slots-
  // trail-last convention and reindexes `.index` 0..N-1 by new position,
  // same pattern as reorderSongEntry()'s mock above.
  // Mirrors PcgFile::compactSetlist(): real songs move up in order, empty
  // slots to the end.
  window.compactSetlistEntries = (datasetId, setlistIndex) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no such Set List loaded`);
    const real = list.filter((e) => !looksLikeEmptySetlistName(e.label));
    const moved = real.filter((e, i) => e.index !== i).length;
    if (moved === 0) return ok({ moved: 0 });
    const order = [...real, ...list.filter((e) => looksLikeEmptySetlistName(e.label))];
    order.forEach((e, i) => { list[i] = e; e.index = i; });
    markEdited(datasets[datasetId]);
    return ok({ moved });
  };

  // Mirrors PcgFile::resetSetlistSlots(): all-or-nothing on a bad index;
  // each slot gets `name` and the fields an all-zero params record decodes
  // to (same decoding as putSongRecordBytes() below: color 1, volume 0).
  window.resetSetlistEntries = (datasetId, setlistIndex, slots, name) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no such Set List loaded`);
    const targets = slots.map((i) => list.find((e) => e.index === i));
    if (targets.some((e) => !e)) return fail("Couldn't reset those Set List slots (index out of range)");
    for (const entry of targets) {
      Object.assign(entry, { label: String(name).slice(0, 24), isProgram: false, bank: 0, number: 0, color: 1,
                             volume: 0, fontSize: 0, transpose: 0, comment: "", instrumentName: "" });
    }
    markEdited(datasets[datasetId]);
    return ok({ reset: slots.length });
  };

  window.sortSetlistEntries = (datasetId, setlistIndex, ascending) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no such Set List loaded`);
    list.sort((a, b) => {
      if (!a.label !== !b.label) return a.label ? -1 : 1;
      if (!a.label) return 0;
      return ascending ? a.label.localeCompare(b.label) : b.label.localeCompare(a.label);
    });
    list.forEach((e, i) => { e.index = i; });
    markEdited(datasets[datasetId]);
    return ok();
  };

  // The Setlist Color/Volume/Comment row editors (frontend/pane.js) read/
  // write through these two -- see makeFakeSlotBytes()'s own comment for
  // how a mock 542-byte record is synthesized. (The older in-memory-only
  // setComment()/EditorBridge::setComment() -- unused by any real UI,
  // fully superseded by these two -- was removed 2026-08-15.)
  window.getSongRecordBytes = (datasetId, setlistIndex, songIndex) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no file loaded`);
    const entry = list.find((e) => e.index === songIndex);
    if (!entry) return fail("No SBK1 record for that Set List slot");
    return ok({ bytes: Array.from(makeFakeSlotBytes(entry)) });
  };

  window.putSongRecordBytes = (datasetId, setlistIndex, songIndex, bytes) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no file loaded`);
    const entry = list.find((e) => e.index === songIndex);
    if (!entry || !Array.isArray(bytes) || bytes.length !== SBK_RECORD_SIZE) {
      return fail("Couldn't write that Set List slot's record (wrong size, or index out of range)");
    }
    // Re-derive the mock entry's own fields from the written bytes, same
    // discipline as the real PcgFile::putSongRecordBytes() -- a cached
    // field must never go stale after a direct "raw bytes" write, even in
    // mock mode.
    entry.color = ((bytes[24] & 0x3c) >> 2) + 1;
    entry.volume = bytes[28];
    // entry.fontSize is the raw kronos::FontSize value now (0-4), matching
    // EditorBridge's own contract (songToValue()) -- this decoded bit-
    // pattern IS that value directly, no name lookup needed.
    entry.fontSize = (bytes[29] & 0x10 ? 4 : 0) | (bytes[24] & 0x80 ? 2 : 0) | (bytes[24] & 0x40 ? 1 : 0);
    let end = 30;
    while (end < bytes.length && bytes[end] !== 0) end++;
    entry.comment = bytes.slice(30, end).map((b) => String.fromCharCode(b)).join("");
    markEdited(datasets[datasetId]);
    return ok();
  };

  // The Setlist drag-and-drop "copy over" gesture (app.js's onDropEntry())
  // reads/writes a slot's name through these two, separately from its
  // params above -- see makeFakeNameBytes()'s own comment for why mock
  // mode needs a second synthesized buffer rather than reusing
  // makeFakeSlotBytes().
  window.getNameRecordBytes = (datasetId, setlistIndex, songIndex) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no file loaded`);
    const entry = list.find((e) => e.index === songIndex);
    if (!entry) return fail("No SDB1 name record for that Set List slot");
    return ok({ bytes: Array.from(makeFakeNameBytes(entry)) });
  };

  window.putNameRecordBytes = (datasetId, setlistIndex, songIndex, bytes) => {
    const list = datasets[datasetId] && datasets[datasetId].songs[setlistIndex];
    if (!list) return fail(`Dataset ${datasetId} has no file loaded`);
    const entry = list.find((e) => e.index === songIndex);
    if (!entry || !Array.isArray(bytes) || bytes.length !== NAME_RECORD_SIZE) {
      return fail("Couldn't write that Set List slot's name record (wrong size, or index out of range)");
    }
    let end = 0;
    while (end < 24 && bytes[end] !== 0) end++;
    entry.label = bytes.slice(0, end).map((b) => String.fromCharCode(b)).join("");
    markEdited(datasets[datasetId]);
    return ok();
  };

  window.listPrograms = (datasetId) => Promise.resolve(datasets[datasetId] ? datasets[datasetId].programs : []);

  // Mirrors EditorBridge::combiToValue(): each Timbre carries the Program
  // bank its raw code refers to (-1 if unconfirmed), computed at request
  // time so swaps/moves that rewrite rawBankCode stay consistent.
  const combiWithProgramBanks = (c) => ({
    ...c,
    timbres: c.timbres.map((t) => {
      const programBank = mockProgramBankForTimbreCode(t.rawBankCode);
      return { ...t, programBank: programBank == null ? -1 : programBank };
    }),
  });
  window.listCombis = (datasetId) =>
    Promise.resolve(datasets[datasetId] ? datasets[datasetId].combis.map(combiWithProgramBanks) : []);

  // Mirrors makeFakePrograms()'s own bank 0 = HD-1 / bank 1 = EXi convention,
  // independent of which programs actually exist in a bank -- same as the
  // real bridge's getProgramBankTypes(), which is a per-bank listing, not
  // derived from any specific Program row.
  window.getProgramBankTypes = (datasetId) => {
    const dataset = datasets[datasetId];
    if (!dataset) return Promise.resolve([]);
    const banks = [...new Set(dataset.programs.map((p) => p.bank))].sort((a, b) => a - b);
    return Promise.resolve(banks.map((bank) => ({ bank, bankType: datasetBankType(dataset, bank) })));
  };

  // Mirrors makeFakePrograms()/makeFakeCombis()' own record counts (6 per
  // Program bank -- 5 named + 1 empty filler slot; 3 per Combi bank, no
  // filler) -- for exercising internals.js in mock mode. Only 2 of the 20
  // expected Program banks and 2 of 14 expected Combi banks "exist" here,
  // deliberately, so the pane's own "N of 20/14 found" shortfall messaging
  // has something real to show in mock mode too, not just when a real
  // backup is actually missing banks. Same reasoning for topLevelChunks --
  // a plausible but incomplete subset (no DKT1/WSQ1/GLB1/DPI1), consistent
  // with what this project has never actually parsed for any real file.
  window.getDatasetInternals = (datasetId) => {
    if (!datasets[datasetId]) return fail(`Dataset ${datasetId} has no file loaded`);
    return ok({
      topLevelChunks: ["DIV1", "SLS1", "PRG1", "CMB1"],
      programBanks: [
        { index: 0, bankType: mockBankType(0), numRecords: 6, bytesPerRecord: 4960 },
        // Real data (two independent backup files, checked 2026-08-13):
        // EXi banks are ALSO 4960 bytes, not the 3706 this mock used to
        // show -- see PcgFile.h's programRecordBytes()/copyProgramFrom()
        // doc comments and STATE.md entry 31 for the correction.
        { index: 1, bankType: mockBankType(1), numRecords: 6, bytesPerRecord: 4960 },
      ],
      combiBanks: [
        { index: 0, numRecords: 3, bytesPerRecord: 4048 },
        { index: 1, numRecords: 3, bytesPerRecord: 4048 },
      ],
      // kronos::collectSampleBanks() over getProgramUsage()'s mock zones below
      // (ROM 76, stereo EXs3 0, the real SGC SAMPLES bank 44), plus Korg's
      // EXs272 by its generated ID; program counts invented.
      sampleBanks: [
        { bankId: "4b4f5247-0000-0000-0000-00004d530000", kind: "rom", legacyBank: 0, exs: 0, name: "", programs: 4,
          multisamples: [{ msNumber: 76, stereo: false }] },
        { bankId: "4b4f5247-0000-0000-0000-00004d530008", kind: "exs", legacyBank: 4, exs: 3, name: "", programs: 4,
          multisamples: [{ msNumber: 0, stereo: true }] },
        { bankId: "fb8e96d4-cef2-4d42-a1df-4c2537cf0cb6", kind: "exs", legacyBank: -1, exs: 272, name: "KApro Showcase", programs: 1,
          multisamples: [{ msNumber: 6, stereo: true }] },
        { bankId: "021cb7e1-822b-4b50-955f-4288f163f8a8", kind: "user", legacyBank: -1, exs: 0, name: "", programs: 4,
          multisamples: [{ msNumber: 44, stereo: false }] },
      ],
    });
  };

  window.getProgramUsage = (datasetId, bank, number) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);

    const setlistUsages = [];
    for (const setlist of dataset.setlists) {
      const list = dataset.songs[setlist.index] || [];
      for (const song of list) {
        if (song.isProgram && song.bank === bank && song.number === number) {
          setlistUsages.push({ setlistIndex: setlist.index, setlistName: setlist.name, songIndex: song.index });
        }
      }
    }
    const combiUsagesAvailable = bank >= 0 && bank <= 3;
    const combiUsages = combiUsagesAvailable
      ? dataset.combis
          .filter((c) => c.timbres.some((t) => !t.isDefault && t.rawBankCode === bank && t.number === number))
          .map((c) => ({
            bank: c.bank,
            number: c.number,
            name: c.name,
            active: c.timbres.some(
              (t) => !t.isDefault && t.rawBankCode === bank && t.number === number && t.status !== 0  // kronos::TimbreStatus::Off
            ),
          }))
      : [];
    // EditorBridge::programSamplesToValue(): a ROM, a stereo EXs, a stereo
    // EXs272 (generated ID) and a user-bank zone (the real SGC SAMPLES UUID)
    // on HD-1 Programs; EXi -> mode -1.
    const samples =
      mockBankType(bank) === 0
        ? {
            oscillatorMode: 1,
            zones: [
              { oscillator: 0, zone: 0, kind: "rom", legacyBank: 0, exs: 0, name: "", uuid: "4b4f5247-0000-0000-0000-00004d530000", stereo: false, msNumber: 76 },
              { oscillator: 0, zone: 1, kind: "exs", legacyBank: 4, exs: 3, name: "", uuid: "4b4f5247-0000-0000-0000-00004d530009", stereo: true, msNumber: 0 },
              { oscillator: 0, zone: 2, kind: "exs", legacyBank: -1, exs: 272, name: "KApro Showcase", uuid: "fb8e96d4-cef2-4d42-a1df-4c2537cf0cb7", stereo: true, msNumber: 6 },
              { oscillator: 1, zone: 0, kind: "user", legacyBank: -1, exs: 0, name: "", uuid: "021cb7e1-822b-4b50-955f-4288f163f8a8", stereo: false, msNumber: 44 },
            ],
          }
        : { oscillatorMode: -1, zones: [] };
    return ok({ setlistUsages, combiUsagesAvailable, combiUsages, samples });
  };

  // Mirrors EditorBridge::copyProgram()'s three rejection guards (see
  // PcgFile::copyProgramFrom()'s doc comment for the real thing) using
  // `name` as mock mode's stand-in for real byte content, same convention
  // findDuplicatePrograms() above already uses -- mock data has no actual
  // bytes to hash.
  window.copyProgram = (srcDatasetId, srcBank, srcNumber, dstDatasetId, dstBank, dstNumber) => {
    const srcDataset = datasets[srcDatasetId];
    const dstDataset = datasets[dstDatasetId];
    if (!srcDataset) return fail("Source dataset is no longer open.");
    if (!dstDataset) return fail("Destination dataset is no longer open.");

    const srcProgram = srcDataset.programs.find((p) => p.bank === srcBank && p.number === srcNumber);
    if (!srcProgram) return fail("Can't copy: source or destination bank/number is out of range.");

    const dstBankType = datasetBankType(dstDataset, dstBank);
    if (srcProgram.bankType !== dstBankType) {
      return fail(
        "Can't copy: source and destination banks are different engine types (HD-1/EXi) -- " +
          "a Program can only be loaded into a bank of the matching type."
      );
    }

    const existingAtTarget = dstDataset.programs.find((p) => p.bank === dstBank && p.number === dstNumber);
    if (existingAtTarget && !looksLikeEmptyProgramName(existingAtTarget.name)) {
      return fail("Can't copy: the destination slot already holds a different Program.");
    }

    const duplicate = dstDataset.programs.find(
      (p) => p.name && p.name === srcProgram.name && !(srcDatasetId === dstDatasetId && p.bank === srcBank && p.number === srcNumber)
    );
    if (duplicate) {
      return fail("Can't copy: a byte-identical Program already exists in the destination dataset.");
    }

    if (existingAtTarget) {
      existingAtTarget.name = srcProgram.name;
      existingAtTarget.bankType = dstBankType;
      existingAtTarget.exiAlgorithmType = srcProgram.exiAlgorithmType;
      existingAtTarget.usesUserSamples = srcProgram.usesUserSamples;
      existingAtTarget.usesExsSamples = srcProgram.usesExsSamples;
    } else {
      dstDataset.programs.push({
        bank: dstBank,
        number: dstNumber,
        name: srcProgram.name,
        bankType: dstBankType,
        exiAlgorithmType: srcProgram.exiAlgorithmType,
        usesUserSamples: srcProgram.usesUserSamples,
        usesExsSamples: srcProgram.usesExsSamples,
        setlistReferenceCount: 0,
        combiReferenceCountAvailable: true,
        combiReferenceCount: 0,
      });
    }
    markEdited(dstDataset);
    return ok();
  };

  // Mirrors PcgFile::swapPrograms() -- see its own doc comment in
  // PcgFile.h. Same-dataset only (unlike copyProgram() above). Both
  // directions go to repointProgramReferences() in ONE call, which collects
  // every referrer before rewriting any -- two sequential repoint passes
  // would immediately undo each other (same reasoning as swapCombis()).
  window.swapProgram = (datasetId, bankA, numberA, bankB, numberB) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);

    const a = dataset.programs.find((p) => p.bank === bankA && p.number === numberA);
    if (!a) return fail("No such Program at the first position");
    const b = dataset.programs.find((p) => p.bank === bankB && p.number === numberB);
    if (!b) return fail("No such Program at the second position");
    if (bankA === bankB && numberA === numberB) return ok({ setlistRefsRepointed: 0, combiRefsRepointed: 0, combiRefsSkipped: 0 });
    if (a.bankType !== b.bankType) {
      return fail(
        "Can't swap: the two banks are different engine types (HD-1/EXi) -- " +
          "a Program can only be loaded into a bank of the matching type."
      );
    }

    const aContent = {
      name: a.name,
      exiAlgorithmType: a.exiAlgorithmType,
      usesUserSamples: a.usesUserSamples,
      usesExsSamples: a.usesExsSamples,
      setlistReferenceCount: a.setlistReferenceCount,
      combiReferenceCount: a.combiReferenceCount,
    };
    const bContent = {
      name: b.name,
      exiAlgorithmType: b.exiAlgorithmType,
      usesUserSamples: b.usesUserSamples,
      usesExsSamples: b.usesExsSamples,
      setlistReferenceCount: b.setlistReferenceCount,
      combiReferenceCount: b.combiReferenceCount,
    };
    Object.assign(a, bContent);
    Object.assign(b, aContent);

    const refs = repointProgramReferences(dataset, [
      { bank: bankA, number: numberA, toBank: bankB, toNumber: numberB },
      { bank: bankB, number: numberB, toBank: bankA, toNumber: numberA },
    ]);

    markEdited(dataset);
    return ok({ setlistRefsRepointed: refs.setlist, combiRefsRepointed: refs.combi, combiRefsSkipped: 0 });
  };

  // Mirrors PcgFile::resolveDuplicates() -- see its own doc comment in
  // PcgFile.h for the real behavior this reproduces in mock terms. Same
  // mock simplifications as elsewhere in this file: `name` stands in for
  // real byte-identical content (findDuplicatePrograms() below/
  // copyProgram() above), and a Combi Timbre's rawBankCode is treated as
  // directly equal to a Program's own `bank` (getProgramUsage()'s
  // combiUsages computation above already makes this same simplification --
  // mock mode has no real kConfirmedTimbreBanks translation table to
  // replicate, so combiRefsSkipped is always 0 here).
  //
  // `targets` (2026-08-25, replaces an earlier "clear every same-name
  // entry" version): a real array of {bank, number} objects -- exactly
  // which duplicates the Duplicates panel's resolve-picker sidebar had
  // checked, same explicit-subset model the real backend now uses.
  //
  // `requireByteExactMatch` (defaults true, 2026-08-25) -- same meaning as
  // PcgFile::resolveDuplicates()'s own parameter: true validates every
  // target's name matches the kept copy's (this mock's own "hash" stand-in,
  // see this function's own top comment) before clearing it to Init
  // Program; false skips that check entirely AND never clears anything --
  // the "Same name, different content" consolidate flow, where targets are
  // expected to genuinely differ, so their real content must never be
  // destroyed (see PcgFile.h's own doc comment for the full reasoning).
  window.resolveDuplicateProgram = (datasetId, bank, number, targets, requireByteExactMatch = true) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);

    const keep = dataset.programs.find((p) => p.bank === bank && p.number === number);
    if (!keep) return fail("No such Program to keep");

    const duplicates = [];
    for (const t of targets || []) {
      if (t.bank === bank && t.number === number) continue;
      const dup = dataset.programs.find((p) => p.bank === t.bank && p.number === t.number);
      if (!dup) return fail(`No such Program to resolve: bank ${t.bank}, number ${t.number}`);
      if (requireByteExactMatch && (!dup.name || dup.name !== keep.name)) {
        return fail(`Program at bank ${t.bank}, number ${t.number} isn't byte-identical to the kept copy`);
      }
      duplicates.push(dup);
    }

    let clearedPrograms = 0;
    if (requireByteExactMatch) {
      for (const dup of duplicates) {
        dup.name = dup.bankType === 0 ? "Init Program" : "Init EXi Program";  // kronos::ProgramBankType::Hd1 = 0
        clearedPrograms++;
      }
    }
    // requireByteExactMatch=false: each dup's own content is deliberately
    // left exactly as-is -- see this function's own doc comment above.
    const refs = repointProgramReferences(
      dataset, duplicates.map((dup) => ({ bank: dup.bank, number: dup.number, toBank: bank, toNumber: number })));

    // Was `clearedPrograms > 0` only -- missed marking the dataset dirty
    // when requireByteExactMatch=false clears nothing but still repoints
    // real references (found while adding that mode, 2026-08-25).
    if (clearedPrograms > 0 || refs.setlist > 0 || refs.combi > 0) markEdited(dataset);
    return ok({ clearedPrograms, setlistRefsRepointed: refs.setlist, combiRefsRepointed: refs.combi, combiRefsSkipped: 0 });
  };

  // Mirrors PcgFile::resolveDuplicateCombis() -- same explicit `targets`
  // model and `requireByteExactMatch` meaning/default as
  // resolveDuplicateProgram() above. With requireByteExactMatch, each
  // folded-in Combi is reset to a blank Init Combi (the real backend copies
  // one from the same bank via resetCombi(); here just the vacated-slot name,
  // which is all the mock's duplicate detection looks at).
  window.resolveDuplicateCombis = (datasetId, bank, number, targets, requireByteExactMatch = true) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);

    const keep = dataset.combis.find((c) => c.bank === bank && c.number === number);
    if (!keep) return fail("No such Combi to keep");

    const duplicates = [];
    for (const t of targets || []) {
      if (t.bank === bank && t.number === number) continue;
      const dup = dataset.combis.find((c) => c.bank === t.bank && c.number === t.number);
      if (!dup) return fail(`No such Combi to resolve: bank ${t.bank}, number ${t.number}`);
      if (requireByteExactMatch && (!dup.name || dup.name !== keep.name)) {
        return fail(`Combi at bank ${t.bank}, number ${t.number} isn't byte-identical to the kept copy`);
      }
      duplicates.push(dup);
    }

    let setlistRefsRepointed = 0;
    let clearedCombis = 0;
    for (const dup of duplicates) {
      for (const setlistIndex of Object.keys(dataset.songs)) {
        for (const song of dataset.songs[setlistIndex]) {
          if (song.isProgram || song.bank !== dup.bank || song.number !== dup.number) continue;
          song.bank = bank;
          song.number = number;
          setlistRefsRepointed++;
        }
      }
      if (requireByteExactMatch) {
        dup.name = "- Init Combi -";
        clearedCombis++;
      }
    }

    if (setlistRefsRepointed > 0 || clearedCombis > 0) markEdited(dataset);
    return ok({ setlistRefsRepointed, clearedCombis, clearSkipped: 0 });
  };

  // Mirrors PcgFile::resetProgram() -- the single-slot "reset entry" half of
  // resolveDuplicateProgram() above, with no repointing: anything already
  // referencing (bank, number) keeps pointing at it and will just show the
  // reset Init Program content now, same as the real backend.
  // Mirrors PcgFile::compactProgramBank(): real Programs of `bank` move up in
  // order, empty ones to the end; Set List and Combi Timbre references follow.
  window.compactProgramBank = (datasetId, bank) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    const inBank = dataset.programs.filter((p) => p.bank === bank).sort((a, b) => a.number - b.number);
    if (inBank.length === 0) return fail("No such Program bank");
    const order = [...inBank.filter((p) => !looksLikeEmptyProgramName(p.name)), ...inBank.filter((p) => looksLikeEmptyProgramName(p.name))];
    const newNumber = new Map(order.map((p, i) => [p.number, i]));
    const shifting = inBank.filter((p) => newNumber.get(p.number) !== p.number);
    const moved = shifting.filter((p) => !looksLikeEmptyProgramName(p.name)).length;
    // Only references to Programs that actually shift -- the earlier
    // hand-written loop also rewrote references to numbers this bank doesn't
    // hold (newNumber.get() -> undefined), breaking them (2026-12-12).
    const refs = repointProgramReferences(
      dataset, shifting.map((p) => ({ bank, number: p.number, toBank: bank, toNumber: newNumber.get(p.number) })));
    for (const p of shifting) p.number = newNumber.get(p.number);
    if (moved > 0) markEdited(dataset);
    return ok({ moved, setlistRefsRepointed: refs.setlist, combiRefsRepointed: refs.combi });
  };

  // A mock Program's "content" -- everything the mock knows about the sound
  // itself, i.e. every field except its slot and its reference counts.
  // Stands in for the real record bytes wherever the real bridge moves or
  // compares content (moves below, the cross-dataset comparisons further down).
  const PROGRAM_SLOT_FIELDS = ["bank", "number", "setlistReferenceCount", "combiReferenceCountAvailable", "combiReferenceCount"];
  function programContent(program) {
    return Object.fromEntries(Object.entries(program).filter(([key]) => !PROGRAM_SLOT_FIELDS.includes(key)));
  }
  function setProgramContent(program, content) {
    for (const key of Object.keys(program)) if (!PROGRAM_SLOT_FIELDS.includes(key)) delete program[key];
    Object.assign(program, content);
  }
  // The bank-matching Init Program -- what the real bridge writes from
  // resources/Init-Program-*.raw; same values as makeFakePrograms()' own
  // empty filler slot (EXi defaults to AL-1 = 2).
  function initProgramContent(bankType) {
    return {
      name: bankType === 0 ? "Init Program" : "Init EXi Program",  // kronos::ProgramBankType::Hd1 = 0
      bankType,
      exiAlgorithmType: bankType === 1 ? 2 : 0,
      usesUserSamples: false,
      usesExsSamples: false,
    };
  }

  // THE one place that repoints Program references in mock mode (swap,
  // resolve, compact, moves): every Set List slot and Combi Timbre referencing
  // a Program (rawBankCode standing in for the Program bank) follows it.
  // `moves` = [{bank, number, toBank, toNumber}]; all referrers are collected
  // BEFORE any is rewritten -- so a swap's two directions or a shifted range
  // never re-catch what was just moved -- and each referrer moves at most once.
  function repointProgramReferences(dataset, moves) {
    const pending = [];
    const seen = new Set();
    const add = (ref, kind, move) => {
      if (seen.has(ref)) return;
      seen.add(ref);
      pending.push({ ref, kind, move });
    };
    for (const move of moves) {
      for (const setlistIndex of Object.keys(dataset.songs)) {
        for (const song of dataset.songs[setlistIndex]) {
          if (song.isProgram && song.bank === move.bank && song.number === move.number) add(song, "setlist", move);
        }
      }
      for (const combi of dataset.combis) {
        for (const t of combi.timbres) {
          if (!t.isDefault && t.rawBankCode === move.bank && t.number === move.number) add(t, "combi", move);
        }
      }
    }
    const counts = { setlist: 0, combi: 0 };
    for (const { ref, kind, move } of pending) {
      if (kind === "setlist") ref.bank = move.toBank;
      else ref.rawBankCode = move.toBank;
      ref.number = move.toNumber;
      counts[kind]++;
    }
    return counts;
  }

  // Mirrors PcgFile::moveProgramWithinBank(): the Program moves to toNumber,
  // everything between shifts by one, and every shifted record's Set List and
  // Combi Timbre referrers follow it. Sparse like moveCombiWithinBank() above:
  // only Programs that exist in mock data shift.
  window.moveProgramWithinBank = (datasetId, bank, fromNumber, toNumber) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    const moving = dataset.programs.find((p) => p.bank === bank && p.number === fromNumber);
    if (!moving || toNumber < 0 || toNumber > 127) return fail("No such Program bank, or an index is out of range");
    if (fromNumber === toNumber) return ok({ setlistRefsRepointed: 0, combiRefsRepointed: 0, combiRefsSkipped: 0 });

    const step = toNumber < fromNumber ? 1 : -1;
    const shifted = dataset.programs.filter((p) =>
      p.bank === bank && p !== moving &&
      (step === 1 ? p.number >= toNumber && p.number < fromNumber : p.number > fromNumber && p.number <= toNumber));
    const moves = [{ program: moving, to: toNumber }, ...shifted.map((p) => ({ program: p, to: p.number + step }))];
    const refs = repointProgramReferences(
      dataset, moves.map((m) => ({ bank, number: m.program.number, toBank: bank, toNumber: m.to })));
    for (const m of moves) m.program.number = m.to;

    markEdited(dataset);
    return ok({ setlistRefsRepointed: refs.setlist, combiRefsRepointed: refs.combi, combiRefsSkipped: 0 });
  };

  // Mirrors PcgFile::moveProgramToBank(): the Program overwrites a slot in
  // ANOTHER bank of the same engine type, the vacated source becomes the
  // bank's Init Program, and the source's referrers follow it. Refuses if the
  // destination is still referenced by a Set List slot or Combi Timbre.
  window.moveProgramToBank = (datasetId, srcBank, srcNumber, dstBank, dstNumber) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    if (srcBank === dstBank) return fail("Use moveProgramWithinBank() for a same-bank move");
    const src = dataset.programs.find((p) => p.bank === srcBank && p.number === srcNumber);
    if (!src) return fail("No such source Program");
    const dst = dataset.programs.find((p) => p.bank === dstBank && p.number === dstNumber);
    if (!dst) return fail("No such destination Program");
    if (src.bankType !== dst.bankType) {
      return fail(
        "Can't move: the two banks are different engine types (HD-1/EXi) -- " +
          "a Program can only be loaded into a bank of the matching type."
      );
    }
    const dstReferenced =
      Object.values(dataset.songs).some((list) => list.some((s) => s.isProgram && s.bank === dstBank && s.number === dstNumber)) ||
      dataset.combis.some((c) => c.timbres.some((t) => !t.isDefault && t.rawBankCode === dstBank && t.number === dstNumber));
    if (dstReferenced) {
      return fail("Can't overwrite -- the destination Program is still referenced by a Set List slot or Combi Timbre");
    }

    setProgramContent(dst, programContent(src));
    setProgramContent(src, initProgramContent(src.bankType));
    const refs = repointProgramReferences(dataset, [{ bank: srcBank, number: srcNumber, toBank: dstBank, toNumber: dstNumber }]);
    markEdited(dataset);
    return ok({ setlistRefsRepointed: refs.setlist, combiRefsRepointed: refs.combi, combiRefsSkipped: 0 });
  };

  // Mirrors EditorBridge::addProgramBank(): a bank the dataset leaves out,
  // filled with 128 Init Programs named like resources/Init-Program-*.raw.
  window.addProgramBank = (datasetId, bank, bankType) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    if (bankType !== 0 && bankType !== 1) return fail(`Unknown bank type ${bankType} (0 = HD-1, 1 = EXi)`);
    if (!(bank >= 0 && bank < 20)) return fail("No such Program bank");
    if (dataset.programs.some((p) => p.bank === bank)) return fail("This bank is already in the file");
    dataset.addedBankTypes = { ...dataset.addedBankTypes, [bank]: bankType };
    for (let number = 0; number < 128; number++) {
      dataset.programs.push({
        bank,
        number,
        name: bankType === 0 ? "- Init Program (HD1) -" : "- Init Program (EXi) -",
        bankType,
        exiAlgorithmType: bankType === 1 ? 2 : 0,
        usesUserSamples: false,
        usesExsSamples: false,
        karmaGe: 0,
        setlistReferenceCount: 0,
        combiReferenceCountAvailable: true,
        combiReferenceCount: 0,
      });
    }
    dataset.programs.sort((a, b) => a.bank - b.bank || a.number - b.number);
    markEdited(dataset);
    return ok();
  };

  // Mirrors EditorBridge::copyPrograms() / PcgFile::planProgramsCopy():
  // every placement checked first (source not empty, destination bank of
  // the same type, destination slot empty and not taken twice; dstNumber
  // -1 or left out = the bank's next empty slot), then all written.
  window.copyPrograms = (srcDatasetId, dstDatasetId, placements) => {
    const src = datasets[srcDatasetId];
    const dst = datasets[dstDatasetId];
    if (!src) return fail("Source dataset is no longer open.");
    if (!dst) return fail("Destination dataset is no longer open.");
    if (!Array.isArray(placements) || placements.length === 0) return fail("Nothing to copy.");
    const refuse = (index, dstNumber, error) =>
      Promise.resolve({ ok: false, error, failedIndex: index, failedDstNumber: dstNumber });
    const taken = new Set();
    const planned = [];
    for (let i = 0; i < placements.length; i++) {
      const { srcBank, srcNumber, dstBank } = placements[i];
      let dstNumber = placements[i].dstNumber == null ? -1 : placements[i].dstNumber;
      const source = src.programs.find((p) => p.bank === srcBank && p.number === srcNumber);
      if (!source) return refuse(i, -1, "no such Program in the source");
      if (looksLikeEmptyProgramName(source.name)) return refuse(i, -1, "the source slot is empty");
      const bankSlots = dst.programs.filter((p) => p.bank === dstBank);
      if (bankSlots.length === 0) return refuse(i, -1, "the destination bank isn't in this file");
      if (datasetBankType(dst, dstBank) !== source.bankType) {
        return refuse(i, -1, "the destination bank is of the other engine type (HD-1/EXi)");
      }
      const isFree = (p) => p && looksLikeEmptyProgramName(p.name) && !taken.has(`${dstBank}-${p.number}`);
      if (dstNumber < 0) {
        const free = bankSlots.find(isFree);
        if (!free) return refuse(i, -1, "no empty slot left in the destination bank");
        dstNumber = free.number;
      } else {
        const target = bankSlots.find((p) => p.number === dstNumber);
        if (!target) return refuse(i, dstNumber, "no such slot in the destination bank");
        if (taken.has(`${dstBank}-${dstNumber}`)) return refuse(i, dstNumber, "two Programs would go into the same slot");
        if (!isFree(target)) return refuse(i, dstNumber, "the destination slot already holds a Program");
      }
      taken.add(`${dstBank}-${dstNumber}`);
      planned.push({ source, dstBank, dstNumber });
    }
    for (const { source, dstBank, dstNumber } of planned) {
      const target = dst.programs.find((p) => p.bank === dstBank && p.number === dstNumber);
      Object.assign(target, {
        name: source.name,
        exiAlgorithmType: source.exiAlgorithmType,
        usesUserSamples: source.usesUserSamples,
        usesExsSamples: source.usesExsSamples,
      });
    }
    markEdited(dst);
    return ok({ copied: planned.map(({ dstBank, dstNumber }) => ({ dstBank, dstNumber })) });
  };

  window.resetProgram = (datasetId, bank, number) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);

    const program = dataset.programs.find((p) => p.bank === bank && p.number === number);
    if (!program) return fail("No such Program slot");

    program.name = program.bankType === 0 ? "Init Program" : "Init EXi Program";  // kronos::ProgramBankType::Hd1 = 0
    markEdited(dataset);
    return ok({});
  };

  // Mirrors PcgFile::swapCombis() -- see its own doc comment in PcgFile.h.
  // Single pass over dataset.songs checking both original positions at
  // once (not two sequential repoints), same reasoning as the real
  // backend: a second pass searching for "whoever now references B" would
  // re-catch what the first pass just wrote.
  window.swapCombis = (datasetId, bankA, numberA, bankB, numberB) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);

    const a = dataset.combis.find((c) => c.bank === bankA && c.number === numberA);
    if (!a) return fail("No such Combi at the first position");
    const b = dataset.combis.find((c) => c.bank === bankB && c.number === numberB);
    if (!b) return fail("No such Combi at the second position");
    if (bankA === bankB && numberA === numberB) return ok({ setlistRefsRepointed: 0 });

    const aContent = { name: a.name, setlistReferenceCount: a.setlistReferenceCount, setlistUsages: a.setlistUsages, timbres: a.timbres };
    const bContent = { name: b.name, setlistReferenceCount: b.setlistReferenceCount, setlistUsages: b.setlistUsages, timbres: b.timbres };
    Object.assign(a, bContent);
    Object.assign(b, aContent);

    let setlistRefsRepointed = 0;
    for (const setlistIndex of Object.keys(dataset.songs)) {
      for (const song of dataset.songs[setlistIndex]) {
        if (song.isProgram) continue;
        if (song.bank === bankA && song.number === numberA) {
          song.bank = bankB;
          song.number = numberB;
          setlistRefsRepointed++;
        } else if (song.bank === bankB && song.number === numberB) {
          song.bank = bankA;
          song.number = numberA;
          setlistRefsRepointed++;
        }
      }
    }
    markEdited(dataset);
    return ok({ setlistRefsRepointed });
  };

  // A mock Combi's "content": everything except its slot and its Set List
  // references -- same role as programContent() above.
  const COMBI_SLOT_FIELDS = ["bank", "number", "setlistReferenceCount", "setlistUsages"];
  function combiContent(combi) {
    return JSON.parse(JSON.stringify(Object.fromEntries(Object.entries(combi).filter(([key]) => !COMBI_SLOT_FIELDS.includes(key)))));
  }
  function setCombiContent(combi, content) {
    for (const key of Object.keys(combi)) if (!COMBI_SLOT_FIELDS.includes(key)) delete combi[key];
    Object.assign(combi, combiContent(content));
  }

  // Mirrors PcgFile::resetCombi(): the slot gets a blank record copied from
  // an "Init Combi" in the same bank (a blank slot may donate to itself, as
  // in the real findBlankCombiDonor()), renamed "- Init Combi -". Nothing is
  // repointed -- Set List slots keep pointing here and show the blank.
  window.resetCombi = (datasetId, bank, number) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    const combi = dataset.combis.find((c) => c.bank === bank && c.number === number);
    if (!combi) return fail("No such Combi slot");
    const donor = dataset.combis.find((c) => c.bank === bank && looksLikeEmptyCombiName(c.name));
    if (!donor) return fail('Can\'t reset -- no "Init Combi" slot exists in this bank to copy from');
    setCombiContent(combi, { ...combiContent(donor), name: "- Init Combi -" });
    markEdited(dataset);
    return ok();
  };

  // Mirrors PcgFile::moveCombiWithinBank() -- see its own doc comment.
  // Mock simplification: shifts only the OTHER Combis that already exist
  // in mock data within the [fromNumber..toNumber] range, rather than a
  // full 128-slot shift -- mock fixtures are sparse (a handful of named
  // Combis per bank, see makeFakeCombis()), so there's nothing real to
  // shift in any gap between them anyway.
  window.moveCombiWithinBank = (datasetId, bank, fromNumber, toNumber) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    if (fromNumber === toNumber) return ok({ setlistRefsRepointed: 0 });

    const moving = dataset.combis.find((c) => c.bank === bank && c.number === fromNumber);
    if (!moving) return fail("No such Combi to move");

    const inRange = dataset.combis.filter((c) => {
      if (c.bank !== bank || c.number === fromNumber) return false;
      return toNumber < fromNumber
        ? c.number >= toNumber && c.number < fromNumber
        : c.number > fromNumber && c.number <= toNumber;
    });

    let setlistRefsRepointed = 0;
    const repoint = (fromNum, toNum) => {
      for (const setlistIndex of Object.keys(dataset.songs)) {
        for (const song of dataset.songs[setlistIndex]) {
          if (song.isProgram || song.bank !== bank || song.number !== fromNum) continue;
          song.number = toNum;
          setlistRefsRepointed++;
        }
      }
    };

    for (const c of inRange) {
      const oldNumber = c.number;
      c.number = toNumber < fromNumber ? oldNumber + 1 : oldNumber - 1;
      repoint(oldNumber, c.number);
    }
    moving.number = toNumber;
    repoint(fromNumber, toNumber);

    markEdited(dataset);
    return ok({ setlistRefsRepointed });
  };

  // Mirrors PcgFile::moveCombiToBank() -- see its own doc comment,
  // including why the vacated source is filled from a same-bank "Init
  // Combi" (makeFakeCombis() adds one per bank) rather than a shipped
  // template.
  window.moveCombiToBank = (datasetId, srcBank, srcNumber, dstBank, dstNumber) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    if (srcBank === dstBank) return fail("Use moveCombiWithinBank() for a same-bank move");

    const src = dataset.combis.find((c) => c.bank === srcBank && c.number === srcNumber);
    if (!src) return fail("No such source Combi");
    const dst = dataset.combis.find((c) => c.bank === dstBank && c.number === dstNumber);
    if (!dst) return fail("No such destination Combi");

    const dstReferenced = Object.keys(dataset.songs).some((setlistIndex) =>
      dataset.songs[setlistIndex].some((song) => !song.isProgram && song.bank === dstBank && song.number === dstNumber)
    );
    if (dstReferenced) {
      return fail("Can't overwrite -- the destination Combi is still referenced by at least one Set List slot");
    }

    const filler = dataset.combis.find((c) => c.bank === srcBank && c.number !== srcNumber && c.name === "Init Combi");
    if (!filler) return fail('Can\'t vacate -- no other "Init Combi" slot exists in this bank to fill it with');

    Object.assign(dst, {
      name: src.name,
      setlistReferenceCount: src.setlistReferenceCount,
      setlistUsages: src.setlistUsages,
      timbres: src.timbres,
    });
    Object.assign(src, {
      name: "- Init Combi -",
      setlistReferenceCount: filler.setlistReferenceCount,
      setlistUsages: filler.setlistUsages,
      timbres: filler.timbres,
    });

    let setlistRefsRepointed = 0;
    for (const setlistIndex of Object.keys(dataset.songs)) {
      for (const song of dataset.songs[setlistIndex]) {
        if (song.isProgram || song.bank !== srcBank || song.number !== srcNumber) continue;
        song.bank = dstBank;
        song.number = dstNumber;
        setlistRefsRepointed++;
      }
    }

    markEdited(dataset);
    return ok({ setlistRefsRepointed });
  };

  // Mirrors PcgFile::copyCombi() -- see its own doc comment. Source is left
  // completely untouched; the destination must look empty (case-insensitive
  // "init combi" substring, same check as the real backend's
  // looksLikeEmptyCombiName()) or this refuses.
  window.copyCombi = (datasetId, srcBank, srcNumber, dstBank, dstNumber) => {
    const dataset = datasets[datasetId];
    if (!dataset) return fail(`Dataset ${datasetId} has no file loaded`);
    if (srcBank === dstBank && srcNumber === dstNumber) return fail("Source and destination are the same slot");

    const src = dataset.combis.find((c) => c.bank === srcBank && c.number === srcNumber);
    if (!src) return fail("No such source Combi");
    const dst = dataset.combis.find((c) => c.bank === dstBank && c.number === dstNumber);
    if (!dst) return fail("No such destination Combi");

    if (!looksLikeEmptyCombiName(dst.name)) {
      return fail('Can\'t copy here -- the destination isn\'t an empty ("Init Combi") slot. Drop directly onto a real Combi to swap instead.');
    }

    const dstReferenced = Object.keys(dataset.songs).some((setlistIndex) =>
      dataset.songs[setlistIndex].some((song) => !song.isProgram && song.bank === dstBank && song.number === dstNumber)
    );
    if (dstReferenced) {
      return fail("Can't copy here -- the destination Combi is still referenced by at least one Set List slot");
    }

    Object.assign(dst, {
      name: src.name,
      setlistReferenceCount: src.setlistReferenceCount,
      setlistUsages: src.setlistUsages,
      timbres: src.timbres,
    });

    markEdited(dataset);
    return ok({ setlistRefsRepointed: 0 });
  };

  // Mock stand-in for kronos::programBankForConfirmedTimbreCode() -- only
  // the raw codes makeFakeTimbres() actually uses (0/1/20/6), not the full
  // 20-bank table (no mock scenario needs the rest). The mock's ONE copy of
  // this mapping: listCombis() sends it per Timbre (like the real
  // combiToValue()), and the cross-dataset copy mocks below use it too.
  // 20 (USER-D) is confirmed but has no Programs in mock data -- shown as
  // "not in this backup", skipped by the copy analysis, same as the real
  // backend; 6 (GM) is indexless -> null.
  function mockProgramBankForTimbreCode(rawBankCode) {
    if (rawBankCode === 0) return 0;
    if (rawBankCode === 1) return 1;
    if (rawBankCode === 20) return 9;  // USER-D -- confirmed, but mock has no Programs there
    return null;
  }

  // Mirrors PcgFile::analyzeCombiCrossDatasetCopy() -- see its own doc
  // comment. Uses NAME equality as the mock stand-in for the real backend's
  // contentHash comparison (mock Programs have no real bytes to hash), same
  // convention window.findDuplicatePrograms() below already uses for
  // same-file dedup.
  //
  // Known mock-testing limitation, not silently glossed over: every mock
  // dataset is built by the same makeFakePrograms()/makeFakeCombis()
  // generator, so any two mock datasets' Programs are always name-identical
  // -- a cross-dataset copy between two freshly-opened mock files will
  // always resolve every dependency as "found" and never exercise the
  // sliding panel's bank-picker path. That path is covered by
  // tests/pcg_file_test.cpp's real two-file fixture and a real-file smoke
  // probe instead, not by mock/manual testing.
  window.analyzeCombiCrossDatasetCopy = (srcDatasetId, srcBank, srcNumber, dstDatasetId, dstBank, dstNumber) => {
    const srcDataset = datasets[srcDatasetId];
    const dstDataset = datasets[dstDatasetId];
    if (!srcDataset) return fail(`Dataset ${srcDatasetId} has no file loaded`);
    if (!dstDataset) return fail(`Dataset ${dstDatasetId} has no file loaded`);

    const dstCombi = dstDataset.combis.find((c) => c.bank === dstBank && c.number === dstNumber);
    if (!dstCombi) return fail("No such destination Combi");
    if (!looksLikeEmptyCombiName(dstCombi.name)) {
      return fail('Can\'t copy here -- the destination isn\'t an empty ("Init Combi") slot. Drop directly onto a real Combi to swap instead.');
    }
    const dstReferenced = Object.keys(dstDataset.songs).some((setlistIndex) =>
      dstDataset.songs[setlistIndex].some((song) => !song.isProgram && song.bank === dstBank && song.number === dstNumber)
    );
    if (dstReferenced) {
      return fail("Can't copy here -- the destination Combi is still referenced by at least one Set List slot");
    }

    const srcCombi = srcDataset.combis.find((c) => c.bank === srcBank && c.number === srcNumber);
    if (!srcCombi) return fail("No such source Combi");

    const dependencies = [];
    const seenUnresolved = [];
    // Mirrors PcgFile.cpp's `unmappableTimbres` -- a Timbre whose raw bank
    // code has no resolvable Program bank AND no confirmed name either (a
    // populated `bankName`, e.g. "GM", means permanently-indexless
    // hardware-builtin content, not something to warn about -- see
    // makeFakeTimbres()'s own raw-code-20 vs. raw-code-6 comment for the
    // mock's own stand-in for this exact distinction).
    const unmappableTimbres = [];
    srcCombi.timbres.forEach((t, i) => {
      if (t.isDefault) return;
      const programBank = mockProgramBankForTimbreCode(t.rawBankCode);
      if (programBank == null) {
        if (!t.bankName) unmappableTimbres.push({ timbreIndex: i, rawBankCode: t.rawBankCode, rawNumber: t.number });
        return;
      }
      const srcProgram = srcDataset.programs.find((p) => p.bank === programBank && p.number === t.number);
      if (!srcProgram || !srcProgram.name) return;

      const match = dstDataset.programs.find((p) => p.name && p.name === srcProgram.name);
      const dep = {
        timbreIndex: i,
        srcBank: srcProgram.bank,
        srcNumber: srcProgram.number,
        name: srcProgram.name,
        bankType: srcProgram.bankType,
        found: !!match,
        foundBank: match ? match.bank : 0,
        foundNumber: match ? match.number : 0,
      };
      dependencies.push(dep);
      if (!dep.found && !seenUnresolved.some((u) => u.srcBank === dep.srcBank && u.srcNumber === dep.srcNumber)) {
        seenUnresolved.push({ srcBank: dep.srcBank, srcNumber: dep.srcNumber, name: dep.name, bankType: dep.bankType });
      }
    });

    const dstBanks = [...new Set(dstDataset.programs.map((p) => p.bank))];
    const unresolved = seenUnresolved.map((u) => {
      const candidateBanks = dstBanks
        .filter((bank) => dstDataset.programs.find((p) => p.bank === bank)?.bankType === u.bankType)
        .filter((bank) => dstDataset.programs.some((p) => p.bank === bank && looksLikeEmptyProgramName(p.name)))
        .sort((a, b) => a - b);
      return Object.assign({ candidateBanks }, u);
    });

    return ok({ dependencies, unresolved, unmappableTimbres });
  };

  // Mirrors PcgFile::applyCombiCrossDatasetCopy() -- see its own doc
  // comment. Re-resolves fresh (name-equality, same mock stand-in as
  // analyzeCombiCrossDatasetCopy() above) rather than trusting a prior
  // analyze() call, same "don't trust stale analysis" discipline as the
  // real backend.
  window.applyCombiCrossDatasetCopy = (srcDatasetId, srcBank, srcNumber, dstDatasetId, dstBank, dstNumber, placements) => {
    const srcDataset = datasets[srcDatasetId];
    const dstDataset = datasets[dstDatasetId];
    if (!srcDataset) return fail(`Dataset ${srcDatasetId} has no file loaded`);
    if (!dstDataset) return fail(`Dataset ${dstDatasetId} has no file loaded`);

    const dstCombi = dstDataset.combis.find((c) => c.bank === dstBank && c.number === dstNumber);
    if (!dstCombi) return fail("No such destination Combi");
    if (!looksLikeEmptyCombiName(dstCombi.name)) {
      return fail('Can\'t copy here -- the destination isn\'t an empty ("Init Combi") slot. Drop directly onto a real Combi to swap instead.');
    }
    const dstReferenced = Object.keys(dstDataset.songs).some((setlistIndex) =>
      dstDataset.songs[setlistIndex].some((song) => !song.isProgram && song.bank === dstBank && song.number === dstNumber)
    );
    if (dstReferenced) {
      return fail("Can't copy here -- the destination Combi is still referenced by at least one Set List slot");
    }

    const srcCombi = srcDataset.combis.find((c) => c.bank === srcBank && c.number === srcNumber);
    if (!srcCombi) return fail("No such source Combi");

    const resolvedTimbres = [];  // {timbreIndex, dstBank, dstNumber}
    const resolvedPrograms = [];  // {srcBank, srcNumber, dstBank, dstNumber, alreadyPresent}
    for (let i = 0; i < srcCombi.timbres.length; i++) {
      const t = srcCombi.timbres[i];
      if (t.isDefault) continue;
      const programBank = mockProgramBankForTimbreCode(t.rawBankCode);
      if (programBank == null) continue;
      const srcProgram = srcDataset.programs.find((p) => p.bank === programBank && p.number === t.number);
      if (!srcProgram || !srcProgram.name) continue;

      const already = resolvedPrograms.find((r) => r.srcBank === srcProgram.bank && r.srcNumber === srcProgram.number);
      if (already) {
        resolvedTimbres.push({ timbreIndex: i, dstBank: already.dstBank, dstNumber: already.dstNumber });
        continue;
      }

      const match = dstDataset.programs.find((p) => p.name && p.name === srcProgram.name);
      if (match) {
        resolvedPrograms.push({ srcBank: srcProgram.bank, srcNumber: srcProgram.number, dstBank: match.bank, dstNumber: match.number, alreadyPresent: true });
        resolvedTimbres.push({ timbreIndex: i, dstBank: match.bank, dstNumber: match.number });
        continue;
      }

      const placement = (placements || []).find((pl) => pl.srcBank === srcProgram.bank && pl.srcNumber === srcProgram.number);
      if (!placement) return fail(`No destination chosen for "${srcProgram.name}" (${srcProgram.bank}/${srcProgram.number})`);
      // Mirrors PcgFile.cpp's own dstNumber >= 0 branch: an exact slot the
      // user picked (a per-bank dropdown of that bank's own empty Program
      // names) is re-validated fresh here rather than trusted, same as the
      // real backend -- falls back to "first free slot in the bank" when
      // omitted (dstNumber == -1, the ProgramPlacement default).
      let free;
      if (placement.dstNumber != null && placement.dstNumber >= 0) {
        const exact = dstDataset.programs.find((p) => p.bank === placement.dstBank && p.number === placement.dstNumber);
        if (!exact || !looksLikeEmptyProgramName(exact.name)) {
          return fail(`The chosen destination slot for "${srcProgram.name}" is no longer free -- pick another.`);
        }
        free = exact;
      } else {
        free = dstDataset.programs
          .filter((p) => p.bank === placement.dstBank && looksLikeEmptyProgramName(p.name))
          .sort((a, b) => a.number - b.number)[0];
        if (!free) return fail(`No free slot left in the chosen bank for "${srcProgram.name}"`);
      }

      resolvedPrograms.push({ srcBank: srcProgram.bank, srcNumber: srcProgram.number, dstBank: free.bank, dstNumber: free.number, alreadyPresent: false });
      resolvedTimbres.push({ timbreIndex: i, dstBank: free.bank, dstNumber: free.number });
    }

    for (const rp of resolvedPrograms) {
      if (rp.alreadyPresent) continue;
      const slot = dstDataset.programs.find((p) => p.bank === rp.dstBank && p.number === rp.dstNumber);
      const srcProgram = srcDataset.programs.find((p) => p.bank === rp.srcBank && p.number === rp.srcNumber);
      Object.assign(slot, {
        name: srcProgram.name,
        bankType: srcProgram.bankType,
        setlistReferenceCount: 0,
        combiReferenceCountAvailable: true,
        combiReferenceCount: 0,
      });
    }

    const newTimbres = srcCombi.timbres.map((t, i) => {
      const resolved = resolvedTimbres.find((r) => r.timbreIndex === i);
      if (!resolved) return t;
      // Mock has no rawBankCode<->bank translation to invert (see
      // mockProgramBankForTimbreCode()'s own comment on why it's partial) --
      // number is enough for mock's own find-by-(bank,number) lookups
      // elsewhere to keep working; rawBankCode is left as-is, matching
      // whichever bank this Timbre already pointed at.
      return Object.assign({}, t, { number: resolved.dstNumber });
    });
    Object.assign(dstCombi, {
      name: srcCombi.name,
      setlistReferenceCount: 0,
      setlistUsages: [],
      timbres: newTimbres,
    });

    markEdited(dstDataset);  // destination only -- src is never touched by a copy
    return ok({ setlistRefsRepointed: 0 });
  };

  window.findDuplicatePrograms = (datasetId) => {
    const dataset = datasets[datasetId];
    if (!dataset) return Promise.resolve([]);

    const byName = {};
    for (const p of dataset.programs) {
      // Empty/Init slots aren't "duplicates" of each other -- same rule as
      // PcgFile::findDuplicatePrograms() (pane.js's looksLikeEmptyProgramName()).
      if (looksLikeEmptyProgramName(p.name)) continue;
      (byName[p.name] = byName[p.name] || []).push(p);
    }
    const groups = Object.values(byName)
      .filter((g) => g.length >= 2)
      // Members carry the same fields as listPrograms() rows, reference
      // counters included -- same as the real bridge.
      .map((g) => g.map((p) => ({ ...p })));
    return Promise.resolve(groups);
  };

  // Combi counterpart of findDuplicatePrograms() above, for symmetry (see
  // STATE.md). Mock has no real bytes to hash, so -- same simplification
  // resolveDuplicateProgram() above already uses -- `name` stands in for
  // real byte-identical content. dataset.combis entries already carry their
  // own setlistReferenceCount/setlistUsages (listCombis() above returns them
  // as-is), so no extra Object.assign() overlay is needed here.
  window.findDuplicateCombis = (datasetId) => {
    const dataset = datasets[datasetId];
    if (!dataset) return Promise.resolve([]);

    const byName = {};
    for (const c of dataset.combis) {
      if (!c.name || looksLikeEmptyCombiName(c.name)) continue;  // same rule as PcgFile::findDuplicateCombis()
      (byName[c.name] = byName[c.name] || []).push(c);
    }
    const groups = Object.values(byName).filter((g) => g.length >= 2);
    return Promise.resolve(groups);
  };

  // The inverse question from findDuplicatePrograms() above -- entries
  // sharing a NAME but not actually the same (fake) content. Mock data has
  // no real bytes to hash, so `bank` stands in as the "different content"
  // signal one level further than findDuplicatePrograms() already goes:
  // two same-named entries in the SAME bank are presumed identical fakes
  // (one variant), different banks presumed different (separate variants)
  // -- makeFakePrograms()/makeFakeCombis() both reuse the exact same name
  // list per bank, so real bank0-vs-bank1 collisions already exist in the
  // fixture data with no changes needed here.
  //
  // Grouped by (name, bankType) now, not name alone (2026-08-25, real bug
  // fix mirrored from findProgramNameCollisions()'s own doc comment in
  // PcgFile.h): makeFakePrograms()'s bank 0 = HD-1 / bank 1 = EXi convention
  // means a fake "Bass 1" living in both banks used to register as a
  // spurious 2-variant collision, even though two different synth engines
  // sharing a name is coincidence, not a real "these are probably the same
  // sound" signal. `e.bankType ?? -1` makes this a no-op for Combi entries
  // (no such field at all) -- every Combi entry ends up keyed under the
  // same -1, so they keep grouping by name alone exactly as before.
  function findNameCollisions(entries, looksEmpty) {
    const byNameAndType = {};
    for (const e of entries) {
      if (looksEmpty(e.name)) continue;
      const key = `${e.name}\u0000${e.bankType ?? -1}`;
      (byNameAndType[key] = byNameAndType[key] || []).push(e);
    }
    const groups = [];
    for (const sameNameAndType of Object.values(byNameAndType)) {
      const byBank = {};
      for (const e of sameNameAndType) (byBank[e.bank] = byBank[e.bank] || []).push(e);
      const variants = Object.values(byBank);
      if (variants.length < 2) continue;
      groups.push({
        name: sameNameAndType[0].name,
        bankType: sameNameAndType[0].bankType ?? -1,
        variants: variants.map((members) => ({ members })),
      });
    }
    return groups;
  }

  window.findProgramNameCollisions = (datasetId) => {
    const dataset = datasets[datasetId];
    if (!dataset) return Promise.resolve([]);
    return Promise.resolve(findNameCollisions(dataset.programs, looksLikeEmptyProgramName));
  };

  window.findCombiNameCollisions = (datasetId) => {
    const dataset = datasets[datasetId];
    if (!dataset) return Promise.resolve([]);
    return Promise.resolve(findNameCollisions(dataset.combis, looksLikeEmptyCombiName));
  };

  // --- Cross-dataset comparisons (the sidebar's Find, Compare, Resolve) ---
  //
  // Ports of PcgFile's findDuplicateProgramsAcrossFiles()/
  // findDivergentProgramsAcrossFiles()/findProgramDifferencesAcrossFiles()/
  // findDivergentCombisAcrossFiles() -- same rules, same order -- with
  // programContent()/combiContent() standing in for the record hashes. Two
  // mock files start identical; any edit (reset, move, copy) makes them differ.

  const contentKey = (content) => JSON.stringify(Object.keys(content).sort().map((key) => [key, content[key]]));
  const programKey = (p) => contentKey(programContent(p));
  const programKeyIgnoringName = (p) => contentKey({ ...programContent(p), name: undefined });
  const inBankFilter = (bankFilter, bank) => !bankFilter || bankFilter.length === 0 || bankFilter.includes(bank);
  const bySlot = (x, y) => (x.bank !== y.bank ? x.bank - y.bank : x.number - y.number);
  const basename = (path) => String(path).split(/[\\/]/).pop();

  window.findDuplicateProgramsAcrossDatasets = (datasetIds, bankFilter) => {
    const ids = (datasetIds || []).filter((id) => datasets[id]);  // an id no longer open is skipped
    const byKey = new Map();
    ids.forEach((datasetId, fileIndex) => {
      for (const p of datasets[datasetId].programs) {
        if (looksLikeEmptyProgramName(p.name) || !inBankFilter(bankFilter, p.bank)) continue;
        const key = programKey(p);
        if (!byKey.has(key)) byKey.set(key, []);
        byKey.get(key).push({ fileIndex, p });
      }
    });
    const groups = [];
    for (const members of byKey.values()) {
      members.sort((x, y) => x.fileIndex - y.fileIndex || bySlot(x.p, y.p));
      if (!members.some((m) => m.fileIndex !== members[0].fileIndex)) continue;  // one file only: its own Duplicates tab
      groups.push(members);
    }
    groups.sort((x, y) => x[0].fileIndex - y[0].fileIndex || bySlot(x[0].p, y[0].p));
    return Promise.resolve(groups.map((members) => ({
      members: members.map(({ fileIndex, p }) => ({
        datasetId: ids[fileIndex],
        filename: basename(datasets[ids[fileIndex]].displayName),
        bank: p.bank,
        number: p.number,
        name: p.name,
        bankType: p.bankType,
      })),
    })));
  };

  window.findDivergentProgramsAcrossDatasets = (datasetIdA, datasetIdB, bankFilter) => {
    const a = datasets[datasetIdA];
    const b = datasets[datasetIdB];
    if (!a || !b) return Promise.resolve([]);
    const rows = [];
    for (const pa of a.programs) {
      if (!inBankFilter(bankFilter, pa.bank)) continue;
      const pb = b.programs.find((p) => p.bank === pa.bank && p.number === pa.number);
      if (!pb || programKey(pa) === programKey(pb)) continue;  // not in both, or identical
      rows.push({ bank: pa.bank, number: pa.number, nameA: pa.name, nameB: pb.name, bankType: pa.bankType });
    }
    return Promise.resolve(rows.sort(bySlot));
  };

  const DIFFERENCE_KIND_ORDER = ["onlyInA", "onlyInB", "renamed", "modifiedTwin", "moved"];
  window.findProgramDifferencesAcrossDatasets = (datasetIdA, datasetIdB, bankFilter) => {
    const a = datasets[datasetIdA];
    const b = datasets[datasetIdB];
    if (!a || !b) return Promise.resolve([]);
    const entries = (dataset) => dataset.programs.filter((p) => !looksLikeEmptyProgramName(p.name)).sort(bySlot);
    const entriesA = entries(a);
    const entriesB = entries(b);
    // Same slot wins, else the lowest (candidates are in slot order).
    const pick = (candidates, self) => candidates.find((c) => c.bank === self.bank && c.number === self.number) || candidates[0] || null;

    const rows = [];
    const seenPairs = new Set();
    const classify = (mine, other, mineIsA) => {
      for (const e of mine) {
        if (!inBankFilter(bankFilter, e.bank)) continue;
        let kind = mineIsA ? "onlyInA" : "onlyInB";
        let partner = null;
        const exact = other.filter((o) => programKey(o) === programKey(e));
        const masked = other.filter((o) => programKeyIgnoringName(o) === programKeyIgnoringName(e));
        const sameName = other.filter((o) => o.name === e.name);
        if (exact.length) {
          partner = pick(exact, e);
          if (partner.bank === e.bank && partner.number === e.number) continue;  // identical, same slot
          kind = "moved";
        } else if (masked.length) {
          partner = pick(masked, e);
          kind = "renamed";
        } else if (sameName.length) {
          partner = pick(sameName, e);
          kind = "modifiedTwin";
        }
        const [pa, pb] = mineIsA ? [e, partner] : [partner, e];
        const row = {
          kind,
          aBank: pa ? pa.bank : -1, aNumber: pa ? pa.number : -1, aName: pa ? pa.name : "",
          bBank: pb ? pb.bank : -1, bNumber: pb ? pb.number : -1, bName: pb ? pb.name : "",
          bankType: e.bankType,
        };
        const pairKey = `${row.aBank}/${row.aNumber}/${row.bBank}/${row.bNumber}`;
        if (partner && seenPairs.has(pairKey)) continue;  // already reported from A's side
        if (partner) seenPairs.add(pairKey);
        rows.push(row);
      }
    };
    classify(entriesA, entriesB, true);
    classify(entriesB, entriesA, false);
    const slotOf = (r) => (r.aBank >= 0 ? [r.aBank, r.aNumber] : [r.bBank, r.bNumber]);
    rows.sort((x, y) => {
      const kx = DIFFERENCE_KIND_ORDER.indexOf(x.kind), ky = DIFFERENCE_KIND_ORDER.indexOf(y.kind);
      if (kx !== ky) return kx - ky;
      const [xb, xn] = slotOf(x), [yb, yn] = slotOf(y);
      return xb !== yb ? xb - yb : xn - yn;
    });
    return Promise.resolve(rows);
  };

  // Mirrors kronos::describeCombiDivergence() for what the mock's Combis
  // carry -- each Timbre's reference, status and Volume as named lines with
  // values, in the real wording (describeTimbreRef(): "(empty)", else the bank
  // name or "code <raw>", then the number), and the catch-all "Other section
  // differs" when only something else (name, MIDI channel, KARMA) differs.
  // Each change knows how to copy itself from one Combi to the other, for
  // resolveCombiDivergenceChange(). Descriptions are directional: (a, b).
  const TIMBRE_STATUS_NAMES = ["Off", "Internal", "External", "Ex2"];
  const timbreStatusName = (status) => TIMBRE_STATUS_NAMES[status] || "Unknown";
  const describeTimbreRef = (t) => (t.isDefault ? "(empty)" : `${t.bankName || `code ${t.rawBankCode}`} ${t.number}`);
  function describeMockCombiDivergence(a, b) {
    const changes = [];
    a.timbres.forEach((ta, i) => {
      const tb = b.timbres[i];
      if (!tb) return;
      if (ta.isDefault !== tb.isDefault || ta.number !== tb.number || ta.rawBankCode !== tb.rawBankCode) {
        changes.push({
          description: `Timbre ${i + 1}: ${describeTimbreRef(ta)} -> ${describeTimbreRef(tb)}`,
          apply: (target, source) => {
            const [t, s] = [target.timbres[i], source.timbres[i]];
            Object.assign(t, { isDefault: s.isDefault, number: s.number, rawBankCode: s.rawBankCode, bankName: s.bankName });
          },
        });
      }
      if (ta.status !== tb.status) {
        changes.push({
          description: `Timbre ${i + 1} status: ${timbreStatusName(ta.status)} -> ${timbreStatusName(tb.status)}`,
          apply: (target, source) => { target.timbres[i].status = source.timbres[i].status; },
        });
      }
      if (ta.volume !== tb.volume) {
        changes.push({
          description: `Timbre ${i + 1} Volume ${ta.volume} -> ${tb.volume}`,
          apply: (target, source) => { target.timbres[i].volume = source.timbres[i].volume; },
        });
      }
    });
    if (changes.length === 0 && contentKey(combiContent(a)) !== contentKey(combiContent(b))) {
      changes.push({ description: "Other section differs", apply: (target, source) => setCombiContent(target, source) });
    }
    return changes;
  }

  window.findDivergentCombisAcrossDatasets = (datasetIdA, datasetIdB) => {
    const a = datasets[datasetIdA];
    const b = datasets[datasetIdB];
    if (!a || !b) return Promise.resolve([]);
    const rows = [];
    for (const ca of a.combis) {
      const cb = b.combis.find((c) => c.bank === ca.bank && c.number === ca.number);
      if (!cb || contentKey(combiContent(ca)) === contentKey(combiContent(cb))) continue;
      rows.push({
        bank: ca.bank, number: ca.number, nameA: ca.name, nameB: cb.name,
        changes: describeMockCombiDivergence(ca, cb).map((c) => c.description),
      });
    }
    return Promise.resolve(rows.sort(bySlot));
  };

  // Mirrors EditorBridge::resolveCombiDivergenceChange(): recomputes the
  // changes in (A, B) order, finds the exact description, copies just that
  // part in `direction`, and reports which dataset was written.
  window.resolveCombiDivergenceChange = (datasetIdA, datasetIdB, bank, number, description, direction) => {
    if (direction !== "a-to-b" && direction !== "b-to-a") return fail("Unknown resolve direction");
    const a = datasets[datasetIdA];
    const b = datasets[datasetIdB];
    if (!a || !b) return fail("One or both datasets are no longer open");
    const ca = a.combis.find((c) => c.bank === bank && c.number === number);
    const cb = b.combis.find((c) => c.bank === bank && c.number === number);
    if (!ca || !cb) return fail("No such Combi in one or both datasets");
    const match = describeMockCombiDivergence(ca, cb).find((c) => c.description === description);
    if (!match) return fail("This change no longer exists -- it may already be resolved, or the data changed");
    const aToB = direction === "a-to-b";
    match.apply(aToB ? cb : ca, aToB ? ca : cb);
    markEdited(aToB ? b : a);
    return ok({ resolvedDatasetId: aToB ? datasetIdB : datasetIdA });
  };

  // Experimental multi-window scaffolding (see STATE.md) -- the real
  // window.openSgx2EditorWindow(datasetId, bank, number, label) (bound
  // per-window in main.cpp) opens a genuinely separate native window for
  // that exact Program, or brings an already-open one for the same
  // (datasetId, bank, number) to front instead of duplicating it;
  // plain-browser/mock mode has no CHOC and no concept of a second native
  // window at all, so this just tells the user why nothing happened
  // instead of throwing a ReferenceError. Reachable from the Programs
  // table's SGX-2 Type-button (pane-program-editor.js's openSgx2Editor()).
  window.openSgx2EditorWindow = (datasetId, bank, number, label) => {
    console.warn(
      `[mock_bridge] openSgx2EditorWindow(${datasetId}, ${bank}, ${number}, "${label}") is native-app-only -- ` +
        "no second window in plain-browser mode."
    );
    return Promise.resolve({ ok: false, error: "Multi-window is only available in the real native app, not plain-browser mode." });
  };
})();
