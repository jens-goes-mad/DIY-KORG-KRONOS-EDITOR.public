// Headless checks for multisample-names.js's sample-bank helpers (the
// Internals view's "Sample banks (UUID)" topic). Plain scripts, concatenated
// like program-copy-plan.test.js -- from frontend/:
//   cat multisample-names.js multisample-names.test.js | node
// In ctest, js_test_runner does the concatenation from this line:
// @jstest-prelude: multisample-names.js
// Banks have getDatasetInternals()'s `sampleBanks` shape; the IDs are the
// real ones (ROM, EXs1, Korg's EXs272, a real user bank).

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

  const ms = (...numbers) => numbers.map((n) => ({ msNumber: Math.abs(n), stereo: n < 0 || Object.is(n, -0) }));
  const rom = { bankId: "4b4f5247-0000-0000-0000-00004d530000", kind: "rom", legacyBank: 0, exs: 0, name: "", programs: 3, multisamples: ms(76) };
  const oldRam = { bankId: "4b4f5247-0000-0000-0000-00004d530002", kind: "oldRam", legacyBank: 1, exs: 0, name: "", programs: 1, multisamples: ms(0) };
  const exs1 = { bankId: "4b4f5247-0000-0000-0000-00004d530004", kind: "exs", legacyBank: 2, exs: 1, name: "", programs: 2, multisamples: ms(-0, 3) };
  const exs272 = { bankId: "fb8e96d4-cef2-4d42-a1df-4c2537cf0cb6", kind: "exs", legacyBank: -1, exs: 272, name: "KApro Showcase", programs: 1, multisamples: ms(-6) };
  const user = { bankId: "021cb7e1-822b-4b50-955f-4288f163f8a8", kind: "user", legacyBank: -1, exs: 0, name: "", programs: 22, multisamples: ms(44, 46) };

  check("labels", [rom, oldRam, exs1, exs272, user].map(sampleBankLabel),
    ["ROM", "Sampling RAM", "EXs1", "EXs272 KApro Showcase", "User bank"]);
  check("short labels drop the library name", sampleBankShortLabel(exs272), "EXs272");
  check("multisamples: count, numbers, stereo marked", sampleBankMultisamplesText(exs1).text, "2: 0 (stereo), 3");
  check("multisamples: short list is the full list", sampleBankMultisamplesText(user).full, sampleBankMultisamplesText(user).text);

  const many = { ...rom, multisamples: ms(...Array.from({ length: 45 }, (_, i) => i + 1)) };
  const long = sampleBankMultisamplesText(many, 40);
  check("multisamples: past the limit, '+N more'", long.text.endsWith("39, 40 ... +5 more"), true);
  check("multisamples: the tooltip keeps all", long.full.endsWith("44, 45"), true);

  check("summary: none", sampleBanksSummary([]), "None -- no HD-1 Program plays a multisample");
  check("summary: Korg banks by short label, user banks counted",
    sampleBanksSummary([rom, oldRam, exs1, exs272, user, { ...user, bankId: "x" }]),
    "6 banks: ROM, Sampling RAM, EXs1, EXs272, 2 user banks");
  check("summary: one bank, one user bank", sampleBanksSummary([user]), "1 bank: 1 user bank");

  // A Program row's zone (getProgramUsage()'s samples): EXs272 is Korg EXs,
  // not a user bank (2026-12-20); legacy EXs and user banks as before.
  const zone = (z) => ({ oscillator: 0, zone: 0, stereo: false, msNumber: 6, exs: 0, name: "", legacyBank: -1, ...z });
  const kapro = formatPlayedMultisample(zone({ kind: "exs", exs: 272, name: "KApro Showcase", stereo: true,
    uuid: "fb8e96d4-cef2-4d42-a1df-4c2537cf0cb7" }));
  check("zone: EXs272 labelled as Korg EXs", kapro.text, "EXs272 KApro Showcase 006 (stereo)");
  check("zone: EXs272 has no 'unreferenced' status", kapro.status, undefined);
  check("zone: EXs272 tooltip names the bank ID (stereo bit cleared)", kapro.title.includes("fb8e96d4-cef2-4d42-a1df-4c2537cf0cb6"), true);
  check("zone: legacy EXs unchanged", formatPlayedMultisample(zone({ kind: "exs", exs: 7, legacyBank: 8, msNumber: 7, stereo: true,
    uuid: "4b4f5247-0000-0000-0000-00004d530011" })).text, "EXs7 007 Piano2.jp main8 (stereo)");
  check("zone: user bank unchanged", formatPlayedMultisample(zone({ kind: "user", msNumber: 44,
    uuid: "021cb7e1-822b-4b50-955f-4288f163f8a8" })).text, "User bank 021cb7e1-822b-4b50-955f-4288f163f8a8 044");

  console.log(failed ? `FAIL: ${failed} of ${passed + failed} checks` : `PASS: ${passed} checks`);
})();
