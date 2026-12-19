// The Programs table's header "Copy visible entries to the other pane"
// (pane-program-editor.js, 2026-12-19): which of the visible rows get copied,
// where they can go in the other pane's file, and the placement list for the
// bridge (EditorBridge::copyPrograms(), all or nothing). Pure functions, no
// DOM and no bridge, so program-copy-plan.test.js runs them headless. Plain
// script like every frontend/*.js file; `isEmpty` is pane.js's
// looksLikeEmptyProgramName(), passed in so the test needs no pane.js.

// The visible rows worth copying: empty (Init) slots are left out -- copying
// one would only overwrite an empty slot with another.
function programsToCopy(rows, isEmpty) {
  const programs = rows.filter((p) => !isEmpty(p.name));
  return { programs, skipped: rows.length - programs.length };
}

// The destination banks the Programs can go to with "next free slots": the
// other file's banks of the Programs' engine type, each with its empty-slot
// count and whether all of them fit. Empty when the Programs mix HD-1 and
// EXi (no single bank takes both) or there are none. `dstPrograms` is the
// other file's listPrograms() result.
function copyBankChoices(programs, dstPrograms, isEmpty) {
  const types = new Set(programs.map((p) => p.bankType));
  if (types.size !== 1) return [];
  const [bankType] = types;
  const banks = new Map();
  for (const p of dstPrograms) {
    if (p.bankType !== bankType) continue;
    if (!banks.has(p.bank)) banks.set(p.bank, 0);
    if (isEmpty(p.name)) banks.set(p.bank, banks.get(p.bank) + 1);
  }
  return [...banks.entries()]
    .sort((a, b) => a[0] - b[0])
    .map(([bank, free]) => ({ bank, bankType, free, fits: free >= programs.length }));
}

// How many of the Programs can't keep their bank and number in the other
// file: the slot isn't there (bank left out), holds a Program, or its bank
// is of the other engine type -- the checks the bridge makes, so "same
// slots" can be greyed out before asking it.
function sameSlotConflicts(programs, dstPrograms, isEmpty) {
  const slots = new Map(dstPrograms.map((p) => [`${p.bank}-${p.number}`, p]));
  return programs.filter((p) => {
    const target = slots.get(`${p.bank}-${p.number}`);
    return !target || target.bankType !== p.bankType || !isEmpty(target.name);
  }).length;
}

// The placements for EditorBridge::copyPrograms(): "same" keeps each
// Program's bank and number; "free" sends them all to `dstBank`, whose next
// empty slots the bridge picks in order (no dstNumber).
function copyPlacements(programs, mode, dstBank) {
  return programs.map((p) =>
    mode === "same"
      ? { srcBank: p.bank, srcNumber: p.number, dstBank: p.bank, dstNumber: p.number }
      : { srcBank: p.bank, srcNumber: p.number, dstBank }
  );
}
