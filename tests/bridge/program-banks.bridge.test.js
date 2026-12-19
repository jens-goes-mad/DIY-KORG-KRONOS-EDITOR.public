// Bridge contract: addProgramBank() and copyPrograms() (2026-12-19). The
// synthetic file's DIV1 is empty, so adding a bank can only be refused there
// (the add itself is covered by pcg_file_test's
// testAddProgramBankAndCopyPrograms()); copyPrograms() runs for real on its
// 32-byte banks. A refusal leaves the dataset clean and unchanged.

import { SYNTH, check, run } from "./bridge-test-kit.js";

run(async () => {
  await openFile(fixtures.syntheticPcg);
  // #2: the same Programs (only a Combi Timbre differs).
  check("variant opens as #2", (await openFile(fixtures.syntheticPcgVariant)).datasetId, 2);
  const names = async (id) => (await listPrograms(id)).filter((p) => p.bank === 0).map((p) => p.name);
  const before = await names(2);
  check("fixture: bank 0 as described", before, SYNTH.programBanks[0].names);

  // --- addProgramBank: refusals ---
  const refusedAdd = await addProgramBank(1, 5, 0);
  check("addProgramBank without a DIV1 bank list: refused", [refusedAdd.ok, /bank list \(DIV1\)/.test(refusedAdd.error)], [false, true]);
  check("addProgramBank of a present bank: refused", (await addProgramBank(1, 0, 0)).ok, false);
  check("addProgramBank with an unknown type: refused", (await addProgramBank(1, 5, 2)).ok, false);
  check("addProgramBank on an unknown dataset: refused", (await addProgramBank(9, 5, 0)).ok, false);
  const badArg = await addProgramBank(1, "5", 0);
  check("addProgramBank('5'): argument refused", [badArg.ok, /argument 2: expected an integer/.test(badArg.error)], [false, true]);
  check("after refused adds: dataset 1 clean", (await isDatasetDirty(1)).dirty, false);

  // --- copyPrograms: all or nothing ---
  const occupied = await copyPrograms(1, 2, [
    { srcBank: 0, srcNumber: 2, dstBank: 0, dstNumber: 3 },
    { srcBank: 0, srcNumber: 0, dstBank: 0, dstNumber: 2 },  // holds "Unique Program"
  ]);
  check("copyPrograms onto an occupied slot: refused, names the placement",
    [occupied.ok, occupied.failedIndex, occupied.failedDstNumber], [false, 1, 2]);
  const wrongType = await copyPrograms(1, 2, [{ srcBank: 0, srcNumber: 2, dstBank: 1 }]);
  check("copyPrograms into the other engine's bank: refused", [wrongType.ok, wrongType.failedIndex], [false, 0]);
  check("copyPrograms with nothing to copy: refused", (await copyPrograms(1, 2, [])).ok, false);
  const badPlacement = await copyPrograms(1, 2, [{ srcBank: 0, dstBank: 0 }]);
  check("copyPrograms with srcNumber missing: argument refused", [badPlacement.ok, /srcNumber: missing/.test(badPlacement.error)], [false, true]);
  check("after refused copies: dataset 2 unchanged", await names(2), before);
  check("after refused copies: dataset 2 clean", (await isDatasetDirty(2)).dirty, false);

  // Next free slots (3, 4) for two Programs, from dataset 1 into dataset 2.
  const copied = await copyPrograms(1, 2, [
    { srcBank: 0, srcNumber: 2, dstBank: 0 },
    { srcBank: 0, srcNumber: 0, dstBank: 0, dstNumber: -1 },
  ]);
  check("copyPrograms: ok, with the slots it used", copied, {
    ok: true,
    copied: [{ dstBank: 0, dstNumber: 3 }, { dstBank: 0, dstNumber: 4 }],
  });
  check("copied Programs read back", await names(2),
    ["Test Program A", "Test Program A", "Unique Program", "Unique Program", "Test Program A"]);
  check("copied bytes are the source's",
    (await getProgramRecordBytes(2, 0, 3)).bytes, (await getProgramRecordBytes(1, 0, 2)).bytes);
  check("destination now dirty, source still clean",
    [(await isDatasetDirty(2)).dirty, (await isDatasetDirty(1)).dirty], [true, false]);
  const full = await copyPrograms(1, 2, [{ srcBank: 0, srcNumber: 2, dstBank: 0 }]);
  check("no empty slot left: refused", [full.ok, /no empty slot/.test(full.error)], [false, true]);
});
