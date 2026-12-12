// Bridge contract: arguments the frontend should never send, through the
// same JSON path the WebView uses (undefined/NaN/Infinity arrive as null).
//
// gap() lines pin what the bridge does TODAY but shouldn't -- silent
// coercion in EditorBridge.cpp's intArg()/byte readers (RFC step 2, "strict
// bridge arguments", STATE.md). Measured 2026-12-12 through this runner.
// When step 2 lands, each gap() fails on purpose: turn it into a check()
// that the call is refused with {ok:false, error} and the data unchanged.

import { check, gap, run } from "./bridge-test-kit.js";

run(async () => {
  await openFile(fixtures.syntheticPcg);
  const song = (await getSongRecordBytes(1, 0, 0)).bytes;
  const rows = async (...args) => (await getEntries(...args)).length;

  // --- index arguments ---
  check("getEntries(undefined, 0): null -> refused (empty list)", await rows(undefined, 0), 0);
  check("getEntries(1, NaN): null -> refused (empty list)", await rows(1, NaN), 0);
  // Refused today only by accident: 2**32 -> int is undefined behaviour in
  // intArg() (static_cast of an out-of-range double); step 2 makes it a range check.
  check("getEntries(1, 2**32): refused (empty list)", await rows(1, 2 ** 32), 0);
  gap("getEntries('1', '0'): strings accepted as numbers", await rows("1", "0"), 128);
  gap("getEntries(1.9, 0.9): fractions truncated (dataset 1, Set List 0)", await rows(1.9, 0.9), 128);
  gap("getEntries(true, false): booleans accepted as 1/0", await rows(true, false), 128);
  gap("getEntries(1, -0.5): -0.5 truncated to Set List 0", await rows(1, -0.5), 128);
  gap("getProgramRecordBytes(1, '0', '2'): string bank/number read a real record",
    (await getProgramRecordBytes(1, "0", "2")).ok, true);

  // --- record bytes: each case written over the original, then restored ---
  const writeByte = async (offset, value) => {
    const bytes = song.slice();
    bytes[offset] = value;
    const result = await putSongRecordBytes(1, 0, 0, bytes);
    const stored = (await getSongRecordBytes(1, 0, 0)).bytes[offset];
    await putSongRecordBytes(1, 0, 0, song);
    return [result.ok, stored];
  };
  gap("byte 300 accepted, stored as 44 (wraps mod 256)", await writeByte(40, 300), [true, 44]);
  gap("byte -1 accepted, stored as 255 (UB cast)", await writeByte(40, -1), [true, 255]);
  gap("byte '7' accepted, stored as 7", await writeByte(40, "7"), [true, 7]);
  gap("byte 12.7 accepted, stored as 12", await writeByte(40, 12.7), [true, 12]);
  gap("byte null (undefined/NaN in JS) accepted, stored as 0", await writeByte(40, null), [true, 0]);
  check("record restored after the byte cases", (await getSongRecordBytes(1, 0, 0)).bytes, song);

  // --- writes addressed with coerced indices reach real slots ---
  const program = (await getProgramRecordBytes(1, 0, 2)).bytes;
  gap("putProgramRecordBytes(1, '0', '2', ...): strings address a real slot",
    (await putProgramRecordBytes(1, "0", "2", program)).ok, true);
  // Bank "0" really resolved to bank 0: the call got as far as comparing the
  // Init template with that bank's record size (synthetic 32 vs real 4960).
  const reset = await resetProgram(1, "0", "3");
  gap("resetProgram(1, '0', '3'): string bank reaches bank 0's own size check",
    [reset.ok, String(reset.error).includes("bank 0's own record size")], [false, true]);
  check("resetProgram(1) with bank/number missing: refused",
    [(await resetProgram(1)).ok], [false]);
});
