// Headless checks for program-copy-plan.js. Plain scripts, concatenated like
// cross-dataset-results.test.js -- from frontend/:
//   cat program-copy-plan.js program-copy-plan.test.js | node
// In ctest, js_test_runner does the concatenation from this line:
// @jstest-prelude: program-copy-plan.js
// Rows have listPrograms()'s shape (bank, number, name, bankType: 0 HD-1,
// 1 EXi). Empty names follow pane.js's looksLikeEmptyProgramName(): blank
// or containing "init program".

var window = typeof window !== "undefined" ? window : globalThis;

(function () {
  let failed = 0;
  let passed = 0;
  function check(label, actual, expected) {
    if (JSON.stringify(actual) === JSON.stringify(expected)) passed++;
    else {
      failed++;
      console.log(`FAIL: ${label} -- got ${JSON.stringify(actual)}, expected ${JSON.stringify(expected)}`);
    }
  }
  const isEmpty = (name) => !name || /init (exi )?program/i.test(name);
  const row = (bank, number, name, bankType = 0) => ({ bank, number, name, bankType });

  // The visible rows: two real Programs, two empty slots between them.
  const visible = [
    row(17, 32, "Money For Nothing Gtr"),
    row(17, 33, "Init Program"),
    row(17, 34, "- Init Program (HD1) -"),
    row(17, 35, "Money For Nothing Bass"),
  ];
  const { programs, skipped } = programsToCopy(visible, isEmpty);
  check("empty slots are left out", programs.map((p) => p.number), [32, 35]);
  check("and counted", skipped, 2);

  // The other file: U-EE (17, HD-1) with 1 empty slot, U-FF (18, HD-1) with
  // 2, U-GG (19, EXi) with 3.
  const dst = [
    row(17, 0, "Pad"), row(17, 1, "Init Program"),
    row(18, 0, ""), row(18, 1, "Init Program"), row(18, 2, "Lead"),
    row(19, 0, "Init EXi Program", 1), row(19, 1, "Init EXi Program", 1), row(19, 2, "", 1),
  ];
  check("bank choices: HD-1 banks only, with free counts", copyBankChoices(programs, dst, isEmpty), [
    { bank: 17, bankType: 0, free: 1, fits: false },
    { bank: 18, bankType: 0, free: 2, fits: true },
  ]);
  check("EXi Programs: the EXi bank", copyBankChoices([row(3, 0, "Organ", 1)], dst, isEmpty), [
    { bank: 19, bankType: 1, free: 3, fits: true },
  ]);
  check("mixed engine types: no single bank", copyBankChoices([row(0, 0, "A"), row(1, 0, "B", 1)], dst, isEmpty), []);
  check("nothing to copy: no banks", copyBankChoices([], dst, isEmpty), []);

  check("same slots: U-EE 032 missing, 035 missing in the other file", sameSlotConflicts(programs, dst, isEmpty), 2);
  const roomy = [row(17, 32, "Init Program"), row(17, 35, ""), row(17, 36, "Init EXi Program", 1)];
  check("same slots: both empty and HD-1", sameSlotConflicts(programs, roomy, isEmpty), 0);
  check("same slots: taken", sameSlotConflicts(programs, [row(17, 32, "Pad"), row(17, 35, "")], isEmpty), 1);
  check("same slots: other engine type", sameSlotConflicts([row(17, 36, "Organ")], roomy, isEmpty), 1);

  check("same slots", copyPlacements(programs, "same"), [
    { srcBank: 17, srcNumber: 32, dstBank: 17, dstNumber: 32 },
    { srcBank: 17, srcNumber: 35, dstBank: 17, dstNumber: 35 },
  ]);
  check("next free slots of one bank (the bridge picks the numbers)", copyPlacements(programs, "free", 18), [
    { srcBank: 17, srcNumber: 32, dstBank: 18 },
    { srcBank: 17, srcNumber: 35, dstBank: 18 },
  ]);

  console.log(failed === 0 ? `PASS: program-copy-plan (${passed} checks)` : `FAIL: ${failed} of ${passed + failed} checks`);
})();
