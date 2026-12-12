// Shared by tests/bridge/*.bridge.test.js -- run by bridge_contract_runner
// (tests/bridge_contract_runner.cpp) against the real EditorBridge. Same
// check()/FAIL-line convention as every frontend *.test.js; finish() is the
// required process.exit() (the runner uses --require-exit, so a test whose
// await never settles fails instead of ending quietly).
//
// What the synthetic file holds (tests/SyntheticPcg.h, values re-checked
// against the real bridge output 2026-12-12) -- tests name these, not magic
// numbers:
export const SYNTH = {
  setlists: ["Test Setlist", "Gig Setlist"],
  songsPerSetlist: 128,
  songRecordSize: 542,
  nameRecordSize: 28,
  programRecordSize: 32,
  // Program bank 0 (PBK1, HD-1): a byte-identical "Test Program A" pair,
  // "Unique Program", 2 empty; bank 1 (MBK1, EXi): 2 Programs.
  programBanks: [
    { bank: 0, bankType: 0, names: ["Test Program A", "Test Program A", "Unique Program", "", ""] },
    { bank: 1, bankType: 1, names: ["Bank1 Program0", "Bank1 Program1"] },
  ],
  combis: ["Test Combi"],
};

let failures = 0;

export function check(label, actual, expected) {
  const pass = JSON.stringify(actual) === JSON.stringify(expected);
  if (!pass) {
    failures++;
    console.error(`FAIL -- ${label} (got ${JSON.stringify(actual)}, expected ${JSON.stringify(expected)})`);
  } else {
    console.log(`PASS -- ${label}`);
  }
}

// A behaviour the bridge has today but should not (RFC step 2, strict
// arguments): asserted as-is, so changing it is a deliberate edit of this
// line, never a silent drift. Prints "GAP", which is not a failure.
export function gap(label, actual, expected) {
  const pass = JSON.stringify(actual) === JSON.stringify(expected);
  if (!pass) {
    failures++;
    console.error(`FAIL -- GAP changed: ${label} (got ${JSON.stringify(actual)}, expected ${JSON.stringify(expected)}) -- if step 2 fixed it, turn this gap() into a check() for the refusal`);
  } else {
    console.log(`GAP  -- ${label}`);
  }
}

// Settles a bridge call: its value, or {rejected: true} -- the real WebView
// rejects with no reason, so there is nothing more to report.
export async function settle(promise) {
  try {
    return await promise;
  } catch (reason) {
    return { rejected: true, reason: reason === undefined ? null : String(reason) };
  }
}

// Every key and the JS type of its value -- a result's SHAPE, without the
// values, for "the frontend can rely on these fields" checks.
export function shapeOf(object) {
  return Object.fromEntries(Object.keys(object).sort().map((key) => [key, Array.isArray(object[key]) ? "array" : typeof object[key]]));
}

export function run(body) {
  body().then(
    () => {
      console.log(failures ? `\n${failures} check(s) FAILED` : "\nAll checks passed");
      process.exit(failures ? 1 : 0);
    },
    (error) => {
      console.error(`FAIL -- threw: ${error && error.stack ? error.stack : error}`);
      process.exit(1);
    },
  );
}
