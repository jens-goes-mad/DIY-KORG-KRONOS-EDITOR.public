// Bridge contract: opening datasets and the read-only calls the frontend
// builds its views from -- result shapes and real values, through the real
// EditorBridge (bridge_contract_runner).

import { SYNTH, check, run, settle, shapeOf } from "./bridge-test-kit.js";

run(async () => {
  // --- open / reopen / missing file ---
  const opened = await openFile(fixtures.syntheticPcg);
  check("openFile: shape", shapeOf(opened),
    { datasetId: "number", dirty: "boolean", displayName: "string", editCount: "number", ok: "boolean", setlistCount: "number" });
  check("openFile: first dataset is #1, clean, 2 Set Lists",
    [opened.ok, opened.datasetId, opened.dirty, opened.setlistCount], [true, 1, false, SYNTH.setlists.length]);
  check("openFile: displayName is the path it was opened from", opened.displayName, fixtures.syntheticPcg);

  const again = await openFile(fixtures.syntheticPcg);
  check("openFile twice: same dataset, flagged alreadyOpen", [again.datasetId, again.alreadyOpen], [1, true]);

  const missing = await openFile(fixtures.scratchDir + "/no-such-file.PCG");
  check("openFile on a missing file: {ok:false, error}", [missing.ok, typeof missing.error], [false, "string"]);

  const datasets = await listDatasets();
  check("listDatasets: exactly the one open dataset", datasets.map((d) => d.datasetId), [1]);
  check("listDatasets: entry shape", shapeOf(datasets[0]),
    { datasetId: "number", dirty: "boolean", displayName: "string", editCount: "number", setlistCount: "number" });

  // --- Set Lists and their entries ---
  const setlists = await listSetlists(1);
  check("listSetlists: names in file order", setlists.map((s) => s.name), SYNTH.setlists);
  check("listSetlists: index matches position", setlists.map((s) => s.index), [0, 1]);

  const entries = await getEntries(1, 0);
  check("getEntries: one row per slot", entries.length, SYNTH.songsPerSetlist);
  const song0 = entries[0];
  check("getEntries: slot 0 decoded params",
    [song0.label, song0.isProgram, song0.bank, song0.number, song0.fontSize, song0.transpose, song0.comment, song0.instrumentName],
    ["Song Zero", true, 1, 0, 3, -5, "Hello test", "Bank1 Program0"]);
  check("getEntries: slot 1 shares slot 0's Program", [entries[1].label, entries[1].bank, entries[1].number], ["Song One", 1, 0]);
  check("getEntries: unknown dataset -> empty list (not an error object)", await getEntries(42, 0), []);

  // --- raw record reads (the detail editors' input) ---
  const songBytes = await getSongRecordBytes(1, 0, 0);
  check("getSongRecordBytes: ok + full record", [songBytes.ok, songBytes.bytes.length], [true, SYNTH.songRecordSize]);
  check("getSongRecordBytes: every element a byte",
    songBytes.bytes.every((b) => Number.isInteger(b) && b >= 0 && b <= 255), true);
  const nameBytes = await getNameRecordBytes(1, 0, 0);
  check("getNameRecordBytes: 28 bytes starting with the slot name",
    [nameBytes.bytes.length, String.fromCharCode(...nameBytes.bytes.slice(0, 9))], [SYNTH.nameRecordSize, "Song Zero"]);
  const programBytes = await getProgramRecordBytes(1, 0, 2);
  check("getProgramRecordBytes: record of bank 0 #2 starts with its name",
    [programBytes.bytes.length, String.fromCharCode(...programBytes.bytes.slice(0, 14))], [SYNTH.programRecordSize, "Unique Program"]);
  const outOfRange = await getSongRecordBytes(1, 0, 500);
  check("getSongRecordBytes out of range: {ok:false, error}", [outOfRange.ok, typeof outOfRange.error], [false, "string"]);

  // --- library views ---
  const programs = await listPrograms(1);
  const byBank = (bank) => programs.filter((p) => p.bank === bank).map((p) => p.name);
  for (const { bank, names } of SYNTH.programBanks) check(`listPrograms: bank ${bank} names`, byBank(bank), names);
  check("getProgramBankTypes: HD-1 then EXi", await getProgramBankTypes(1),
    SYNTH.programBanks.map(({ bank, bankType }) => ({ bank, bankType })));
  check("listCombis: names", (await listCombis(1)).map((c) => c.name), SYNTH.combis);
  const duplicates = await findDuplicatePrograms(1);
  check("findDuplicatePrograms: the one byte-identical pair",
    duplicates.map((group) => group.map((p) => [p.bank, p.number])), [[[0, 0], [0, 1]]]);
  // One counter shape and meaning for every Program listing (2026-12-12):
  // a duplicate-group member carries exactly its listPrograms() row's counters.
  const counters = (p) => [p.setlistReferenceCount, p.combiReferenceCountAvailable, p.combiReferenceCount];
  check("findDuplicatePrograms: members carry the same reference counters as listPrograms()",
    duplicates[0].map(counters),
    duplicates[0].map((d) => counters(programs.find((p) => p.bank === d.bank && p.number === d.number))));

  const internals = await getDatasetInternals(1);
  check("getDatasetInternals: top-level chunks", internals.topLevelChunks, ["DIV1", "SLS1", "PRG1", "CMB1"]);
  // 32-byte synthetic records are too short to hold zones (kronos::
  // collectSampleBanks() reads nothing); the entry shape is covered by the
  // mock-drift test's mock side and pcg_file_test's collector checks.
  check("getDatasetInternals: no sample banks in 32-byte records", internals.sampleBanks, []);

  // --- errors the frontend has to handle ---
  check("isDatasetDirty on an unknown dataset: {ok:false, error}",
    shapeOf(await isDatasetDirty(99)), { error: "string", ok: "boolean" });
  for (const name of ["openFileDialog", "saveFileDialog", "openHtmlInBrowser"]) {
    check(`${name}: stubbed headless (never opens UI)`, (await settle(window[name]())).ok, false);
  }
  check("reading never marked the dataset dirty", (await isDatasetDirty(1)).dirty, false);
});
