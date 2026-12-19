// Drift check: frontend/mock_bridge.js (the plain-browser stand-in for the
// native bridge) against the REAL EditorBridge. Same calls on both, results
// compared by SHAPE -- every key and its JS type, recursively (an array by
// its first element) -- not by value: the mock's data is invented.
//
// The mock runs from its own source with a FAKE `window` (its IIFE only ever
// talks to `window`), so the real bindings stay untouched. It also calls three
// pane.js globals at call time; pane.js needs a DOM, so they are stand-ins
// here -- which names count as "empty" never changes a result's shape.
//
// Where one side returns an empty list there's nothing to compare: that path
// is reported as SKIP (the synthetic file has e.g. no duplicate Combis), not
// counted as a pass.

import { check, run } from "./bridge-test-kit.js";

// Bound in the real bridge, not mocked -- none of them called by the UI in
// plain-browser mode: openFile is native-only (startup files, scenes), the
// others are unused by any frontend (2026-12-12; the 8 the UI does call were
// mocked the same day, the unused insertSetlistEntry binding removed). A new
// real function fails this test until it's mocked or listed here --
// deliberately, either way.
const KNOWN_UNMOCKED = ["getProgramRecordBytes", "openFile", "putProgramRecordBytes", "saveFileAs"];
// Mocked though not bound here: the private module's own binding.
const KNOWN_MOCK_ONLY = ["openSgx2EditorWindow"];

function shape(value) {
  if (value === null || value === undefined) return String(value);
  if (Array.isArray(value)) return value.length ? [shape(value[0])] : [];
  if (typeof value === "object") return Object.fromEntries(Object.keys(value).sort().map((k) => [k, shape(value[k])]));
  return typeof value;
}

// Differences between two shapes; empty arrays go to `skipped`.
function compare(real, mock, path, out = { differences: [], skipped: [] }) {
  const isObject = (x) => x !== null && typeof x === "object" && !Array.isArray(x);
  if (Array.isArray(real) && Array.isArray(mock)) {
    if (!real.length || !mock.length) {
      out.skipped.push(`${path}[] (${!real.length && !mock.length ? "both" : real.length ? "mock" : "real"} empty)`);
      return out;
    }
    return compare(real[0], mock[0], `${path}[]`, out);
  }
  if (isObject(real) && isObject(mock)) {
    for (const key of [...new Set([...Object.keys(real), ...Object.keys(mock)])].sort()) {
      if (!(key in mock)) out.differences.push(`${path}.${key} only in the real bridge`);
      else if (!(key in real)) out.differences.push(`${path}.${key} only in the mock`);
      else compare(real[key], mock[key], `${path}.${key}`, out);
    }
    return out;
  }
  if (JSON.stringify(real) !== JSON.stringify(mock)) {
    out.differences.push(`${path}: real ${JSON.stringify(real)}, mock ${JSON.stringify(mock)}`);
  }
  return out;
}

run(async () => {
  // The mock's Open dialog is window.prompt(): these are the "file names" typed.
  const typedNames = ["Mock.PCG", "Mock.PCG", "Mock B.PCG"];
  const mock = { prompt: () => typedNames.shift() || "Mock.PCG", open: () => null };
  const isEmptyName = (name) => !name || /init/i.test(name);
  new Function("window", "looksLikeEmptyProgramName", "looksLikeEmptyCombiName", "looksLikeEmptySetlistName",
    fixtures.mockBridgeSource)(mock, isEmptyName, isEmptyName, isEmptyName);
  const real = globalThis;

  // --- which functions exist ---
  const realNames = fixtures.boundFunctions;
  const mockNames = Object.keys(mock).filter((k) => typeof mock[k] === "function" && k !== "prompt" && k !== "open");
  check("real functions without a mock: exactly the known list",
    realNames.filter((n) => !mockNames.includes(n)).sort(), KNOWN_UNMOCKED);
  check("mock functions without a real binding: exactly the known list",
    mockNames.filter((n) => !realNames.includes(n)).sort(), KNOWN_MOCK_ONLY);

  // --- result shapes ---
  const same = (label, realResult, mockResult) => {
    const { differences, skipped } = compare(shape(realResult), shape(mockResult), label);
    for (const path of skipped) console.log(`SKIP -- ${path}: nothing to compare`);
    check(`${label}: same shape`, differences, []);
  };
  const both = async (name, ...args) => same(`${name}(${args.map((a) => JSON.stringify(a)).join(", ")})`,
    await real[name](...args), await mock[name](...args));

  // The mock has no openFile (no file access): its Open path is openFileDialog,
  // which the real bridge answers with the same fields as openFile.
  same("open a dataset (real openFile, mock openFileDialog)", await real.openFile(fixtures.syntheticPcg), await mock.openFileDialog());
  same("open it again (alreadyOpen)", await real.openFile(fixtures.syntheticPcg), await mock.openFileDialog());
  await both("listDatasets");
  await both("isDatasetDirty", 1);
  await both("isDatasetDirty", 99);
  await both("listSetlists", 1);
  await both("getEntries", 1, 0);
  await both("getSongRecordBytes", 1, 0, 0);
  await both("getNameRecordBytes", 1, 0, 0);
  await both("getProgramBankTypes", 1);
  await both("listPrograms", 1);
  await both("listCombis", 1);
  await both("getDatasetInternals", 1);
  const firstReal = (await real.listPrograms(1))[0];
  const firstMock = (await mock.listPrograms(1))[0];
  same("getProgramUsage(first Program)", await real.getProgramUsage(1, firstReal.bank, firstReal.number),
    await mock.getProgramUsage(1, firstMock.bank, firstMock.number));
  await both("findDuplicatePrograms", 1);
  await both("findDuplicateCombis", 1);
  await both("findProgramNameCollisions", 1);
  await both("findCombiNameCollisions", 1);

  // --- write results (each side writes its own record back unchanged) ---
  same("putSongRecordBytes",
    await real.putSongRecordBytes(1, 0, 0, (await real.getSongRecordBytes(1, 0, 0)).bytes),
    await mock.putSongRecordBytes(1, 0, 0, (await mock.getSongRecordBytes(1, 0, 0)).bytes));
  same("putNameRecordBytes",
    await real.putNameRecordBytes(1, 0, 0, (await real.getNameRecordBytes(1, 0, 0)).bytes),
    await mock.putNameRecordBytes(1, 0, 0, (await mock.getNameRecordBytes(1, 0, 0)).bytes));
  await both("compactSetlistEntries", 1, 1);
  await both("sortSetlistEntries", 1, 1, true);
  await both("resetSetlistEntries", 1, 1, [5], "Reset");

  // --- cross-dataset: a second dataset that really differs, on both sides ---
  // Real #2: fixtures.syntheticPcgVariant ("Test Combi" Timbre 1 -> Program 6
  // instead of 5), plus Program 0/2 renamed through the bridge. Mock #2: a
  // second fake file with Combi 0/0 and Program 0/1 reset.
  check("real: variant opens as #2", (await real.openFile(fixtures.syntheticPcgVariant)).datasetId, 2);
  check("mock: second file opens as #2", (await mock.openFileDialog()).datasetId, 2);
  const renamed = (await real.getProgramRecordBytes(2, 0, 2)).bytes;
  renamed[0] = "X".charCodeAt(0);  // "Unique Program" -> "Xnique Program", nothing else
  check("real: rename Program 0/2 in #2", (await real.putProgramRecordBytes(2, 0, 2, renamed)).ok, true);
  check("mock: reset Combi 0/0 in #2", await mock.resetCombi(2, 0, 0), { ok: true });
  check("mock: reset Program 0/1 in #2", (await mock.resetProgram(2, 0, 1)).ok, true);
  // The synthetic file has no "Init Combi" to copy a blank from, so the real
  // resetCombi() can only refuse here -- the refusal is what's compared.
  same("resetCombi refused", await real.resetCombi(1, 0, 0), await mock.resetCombi(1, 9, 9));

  await both("findDuplicateProgramsAcrossDatasets", [1, 2], []);
  await both("findDivergentProgramsAcrossDatasets", 1, 2, []);
  await both("findProgramDifferencesAcrossDatasets", 1, 2, []);
  const realCombiDiffs = await real.findDivergentCombisAcrossDatasets(1, 2);
  const mockCombiDiffs = (await mock.findDivergentCombisAcrossDatasets(1, 2)).filter((d) => d.bank === 0 && d.number === 0);
  same("findDivergentCombisAcrossDatasets(1, 2)", realCombiDiffs, mockCombiDiffs);
  check("real: the renamed Program is a 'renamed' difference",
    (await real.findProgramDifferencesAcrossDatasets(1, 2, [])).map((d) => [d.kind, d.aName, d.bName]),
    [["renamed", "Unique Program", "Xnique Program"]]);
  // Mock names repeat per bank: bank 1's "Rain Again" (EXi, so different
  // content) is the same-name partner -- a modified twin, per the real rules.
  check("mock: the reset Program's twin in the other bank is a 'modifiedTwin'",
    (await mock.findProgramDifferencesAcrossDatasets(1, 2, [])).map((d) => [d.kind, d.aBank, d.aNumber, d.bBank, d.bNumber]),
    [["modifiedTwin", 0, 1, 1, 1]]);
  check("real: the Combi change is named with its values",
    realCombiDiffs.map((d) => d.changes), [["Timbre 1: code 1 5 -> code 1 6"]]);
  check("mock: its reset Combi (only the name changed) falls to the catch-all",
    mockCombiDiffs.map((d) => d.changes), [["Other section differs"]]);

  same("resolveCombiDivergenceChange(a-to-b)",
    await real.resolveCombiDivergenceChange(1, 2, 0, 0, "Timbre 1: code 1 5 -> code 1 6", "a-to-b"),
    await mock.resolveCombiDivergenceChange(1, 2, 0, 0, "Other section differs", "a-to-b"));
  check("both: resolved -> the divergence is gone",
    [(await real.findDivergentCombisAcrossDatasets(1, 2)).length,
      (await mock.findDivergentCombisAcrossDatasets(1, 2)).filter((d) => d.bank === 0 && d.number === 0).length],
    [0, 0]);
  same("resolving a change that no longer exists",
    await real.resolveCombiDivergenceChange(1, 2, 0, 0, "Timbre 1: code 1 5 -> code 1 6", "a-to-b"),
    await mock.resolveCombiDivergenceChange(1, 2, 0, 0, "Other section differs", "a-to-b"));

  // --- Program moves ---
  // Real: Bank1 Program0 (both Test Setlist songs) moves to #1, so Program1
  // shifts to #0 and its one Gig Setlist song follows too: 3 repointed.
  // Mock: bank 0 #1 (referenced by mock songs) moves to #3.
  const realMove = await real.moveProgramWithinBank(1, 1, 0, 1);
  const mockMove = await mock.moveProgramWithinBank(1, 0, 1, 3);
  same("moveProgramWithinBank", realMove, mockMove);
  check("real: every Set List reference of both shifted Programs followed", [realMove.setlistRefsRepointed, (await real.getEntries(1, 0))[0].number], [3, 1]);
  check("mock: its Set List references followed the move", mockMove.setlistRefsRepointed > 0, true);
  // Both fixtures have one HD-1 and one EXi bank only, so a cross-bank move
  // can only be refused -- the refusal is what's compared.
  same("moveProgramToBank across engine types (refused)",
    await real.moveProgramToBank(1, 0, 2, 1, 1), await mock.moveProgramToBank(1, 0, 2, 1, 1));

  // --- the other rearranges sharing the mock's repointProgramReferences() ---
  same("swapProgram", await real.swapProgram(1, 0, 0, 0, 2), await mock.swapProgram(1, 0, 1, 0, 2));
  same("compactProgramBank", await real.compactProgramBank(1, 0), await mock.compactProgramBank(1, 0));
  same("resolveDuplicateProgram (consolidate, nothing cleared)",
    await real.resolveDuplicateProgram(1, 0, 0, [{ bank: 0, number: 1 }], false),
    await mock.resolveDuplicateProgram(1, 0, 2, [{ bank: 0, number: 3 }], false));
  // Every mock Program reference still names a real number after all the
  // moves above -- the old compactProgramBank() set references to numbers its
  // bank doesn't hold to `undefined` (48 of 92 broke; fixed 2026-12-12).
  const mockRefs = [];
  for (const s of await mock.listSetlists(1)) {
    for (const e of await mock.getEntries(1, s.index)) if (e.isProgram) mockRefs.push(e.number);
  }
  for (const c of await mock.listCombis(1)) for (const t of c.timbres) if (!t.isDefault) mockRefs.push(t.number);
  check("mock: every Program reference still has an integer number",
    mockRefs.filter((n) => !Number.isInteger(n)).length, 0);

  // addProgramBank: the real synthetic file can only refuse (empty DIV1);
  // the mock refuses a bank it already has -- the refusals are compared.
  same("addProgramBank refused", await real.addProgramBank(2, 5, 0), await mock.addProgramBank(2, 0, 0));
  // copyPrograms within #2: a refusal (slot 0 is taken on both sides), then
  // one copy into the bank's next empty slot.
  // Sources differ: the mock's 0/2 is an "Init Program" (empty), its 0/4 not.
  same("copyPrograms refused",
    await real.copyPrograms(2, 2, [{ srcBank: 0, srcNumber: 2, dstBank: 0, dstNumber: 0 }]),
    await mock.copyPrograms(2, 2, [{ srcBank: 0, srcNumber: 4, dstBank: 0, dstNumber: 0 }]));
  same("copyPrograms",
    await real.copyPrograms(2, 2, [{ srcBank: 0, srcNumber: 2, dstBank: 0 }]),
    await mock.copyPrograms(2, 2, [{ srcBank: 0, srcNumber: 4, dstBank: 0 }]));
});
