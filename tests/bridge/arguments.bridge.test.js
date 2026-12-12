// Bridge contract: arguments the frontend should never send, through the
// same JSON path the WebView uses (undefined/NaN/Infinity arrive as null).
//
// Strict arguments (RFC step 2, 2026-12-12; EditorBridge::ArgumentError):
// a missing argument or null is "not given" and takes the method's own
// fallback, as always; a PRESENT value of the wrong type or range is
// refused with {ok:false, error: "<function>: argument N: expected ..., got
// ..."} and nothing is touched. Until step 2 these were silently coerced
// ("1" -> 1, 1.9 -> 1, byte 300 -> 44, a slots list "x" -> ALL slots) and
// could act on real slots -- every case below was measured doing that.

import { check, run } from "./bridge-test-kit.js";

run(async () => {
  await openFile(fixtures.syntheticPcg);
  const song = (await getSongRecordBytes(1, 0, 0)).bytes;
  const program = (await getProgramRecordBytes(1, 0, 2)).bytes;
  const gigSlot0 = (await getSongRecordBytes(1, 1, 0)).bytes;

  // {ok:false} with an error matching `pattern` -- the message names the
  // function, the argument and what it got.
  const refused = async (label, call, pattern) => {
    const result = await call();
    check(`${label}: refused`, result.ok, false);
    check(`${label}: error says why`, pattern.test(String(result.error)), true);
    if (!pattern.test(String(result.error))) console.error(`       error was: ${result.error}`);
  };

  // --- not given: the method's own fallback, unchanged ---
  check("getEntries(undefined, 0): null = not given -> empty list", await getEntries(undefined, 0), []);
  check("getEntries(1, NaN): null = not given -> empty list", await getEntries(1, NaN), []);

  // --- index arguments: integers only ---
  await refused("getEntries('1', '0')", () => getEntries("1", "0"),
    /^getEntries: argument 1: expected an integer, got "1"$/);
  await refused("getEntries(1.9, 0)", () => getEntries(1.9, 0), /^getEntries: argument 1: expected an integer, got 1\.9$/);
  await refused("getEntries(true, 0)", () => getEntries(true, 0), /^getEntries: argument 1: expected an integer, got true$/);
  await refused("getEntries(1, -0.5)", () => getEntries(1, -0.5), /^getEntries: argument 2: expected an integer/);
  await refused("getEntries(1, 2**32) (was undefined behaviour)", () => getEntries(1, 2 ** 32),
    /^getEntries: argument 2: expected an integer, got 4294967296$/);
  await refused("getProgramRecordBytes(1, '0', '2')", () => getProgramRecordBytes(1, "0", "2"),
    /^getProgramRecordBytes: argument 2: expected an integer/);
  await refused("openFile(42)", () => openFile(42), /^openFile: argument 1: expected a string, got 42$/);
  await refused("sortSetlistEntries(1, 0, 1): a flag must be true/false", () => sortSetlistEntries(1, 0, 1),
    /^sortSetlistEntries: argument 3: expected true\/false, got 1$/);

  // --- record bytes: integers 0..255, a real array ---
  const withByte = (value) => song.map((b, i) => (i === 40 ? value : b));
  await refused("byte 300 (was stored as 44)", () => putSongRecordBytes(1, 0, 0, withByte(300)),
    /^putSongRecordBytes: argument 4, byte 40: expected an integer 0\.\.255, got 300$/);
  await refused("byte -1 (was stored as 255)", () => putSongRecordBytes(1, 0, 0, withByte(-1)), /byte 40: expected an integer 0\.\.255, got -1$/);
  await refused("byte '7'", () => putSongRecordBytes(1, 0, 0, withByte("7")), /byte 40: expected an integer 0\.\.255, got "7"$/);
  await refused("byte 12.7", () => putSongRecordBytes(1, 0, 0, withByte(12.7)), /byte 40: expected an integer 0\.\.255, got 12\.7$/);
  await refused("byte null (undefined/NaN in JS; was stored as 0)", () => putSongRecordBytes(1, 0, 0, withByte(null)),
    /byte 40: expected an integer 0\.\.255, got null$/);
  await refused("a Uint8Array (arrives as an object)", () => putSongRecordBytes(1, 0, 0, new Uint8Array(song)),
    /^putSongRecordBytes: argument 4: expected an array of bytes/);

  // --- lists of objects / integers ---
  await refused("copySetlistEntries slots 'x' (was: copy ALL slots)", () => copySetlistEntries(1, 0, 1, "x"),
    /^copySetlistEntries: argument 4: expected an array of integers, got "x"$/);
  await refused("resolveDuplicateProgram target 5 (not an object)", () => resolveDuplicateProgram(1, 0, 0, [5], true),
    /^resolveDuplicateProgram: argument 4\[0\]: expected an object, got 5$/);
  await refused("resolveDuplicateProgram target without number (was: number 0)",
    () => resolveDuplicateProgram(1, 0, 0, [{ bank: 0 }], true), /^resolveDuplicateProgram: argument 4\[0\]\.number: missing$/);
  await refused("applyCombiCrossDatasetCopy placement without srcNumber (was: 0)",
    () => applyCombiCrossDatasetCopy(1, 0, 0, 1, 0, 0, [{ srcBank: 1 }]),
    /^applyCombiCrossDatasetCopy: argument 7\[0\]\.srcNumber: missing$/);

  // --- writes addressed with strings no longer reach real slots ---
  await refused("putProgramRecordBytes(1, '0', '2', ...)", () => putProgramRecordBytes(1, "0", "2", program),
    /^putProgramRecordBytes: argument 2: expected an integer/);
  await refused("resetProgram(1, '0', '3')", () => resetProgram(1, "0", "3"), /^resetProgram: argument 2: expected an integer/);
  check("resetProgram(1) with bank/number not given: refused", (await resetProgram(1)).ok, false);

  // --- and nothing was touched ---
  check("Set List 0 slot 0 unchanged", (await getSongRecordBytes(1, 0, 0)).bytes, song);
  check("Gig Setlist slot 0 unchanged (the refused copy)", (await getSongRecordBytes(1, 1, 0)).bytes, gigSlot0);
  check("Program bank 0 #2 unchanged", (await getProgramRecordBytes(1, 0, 2)).bytes, program);
  check("dataset still clean", (await isDatasetDirty(1)).dirty, false);
});
