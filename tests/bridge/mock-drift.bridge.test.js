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

// Bound in the real bridge, not mocked (2026-12-12). The frontend CALLS the
// ones marked *, so in plain-browser mode those UI actions fail with "not a
// function"; the others are native-only (openFile: startup files/scenes) or
// unused by any frontend (getProgramRecordBytes/putProgramRecordBytes,
// insertSetlistEntry, saveFileAs). A new real function fails this test until
// it's mocked or listed here -- deliberately, either way.
const KNOWN_UNMOCKED = [
  "findDivergentCombisAcrossDatasets", // *
  "findDivergentProgramsAcrossDatasets", // *
  "findDuplicateProgramsAcrossDatasets", // *
  "findProgramDifferencesAcrossDatasets", // *
  "getProgramRecordBytes",
  "insertSetlistEntry",
  "moveProgramToBank", // *
  "moveProgramWithinBank", // *
  "openFile",
  "putProgramRecordBytes",
  "resetCombi", // *
  "resolveCombiDivergenceChange", // *
  "saveFileAs",
];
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
  const mock = { prompt: () => "Mock.PCG", open: () => null };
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
});
