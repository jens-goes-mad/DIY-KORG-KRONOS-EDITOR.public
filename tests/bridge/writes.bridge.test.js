// Bridge contract: writes. A refused write must leave the dataset exactly as
// it was (bytes and dirty flag); an accepted one must read back, show in the
// decoded views, mark the dataset dirty, and survive Save As byte-for-byte.

import { SYNTH, check, run } from "./bridge-test-kit.js";

run(async () => {
  await openFile(fixtures.syntheticPcg);
  const original = (await getSongRecordBytes(1, 0, 0)).bytes;
  const editCountBefore = (await listDatasets())[0].editCount;

  // --- refused writes: nothing changes ---
  const refused = [
    ["record one byte short", () => putSongRecordBytes(1, 0, 0, original.slice(0, SYNTH.songRecordSize - 1))],
    ["record one byte long", () => putSongRecordBytes(1, 0, 0, original.concat([0]))],
    ["bytes not an array", () => putSongRecordBytes(1, 0, 0, "not bytes")],
    // JSON turns a typed array into {"0":..,"1":..}: callers must Array.from() it.
    ["a Uint8Array (arrives as an object)", () => putSongRecordBytes(1, 0, 0, new Uint8Array(original))],
    ["unknown dataset", () => putSongRecordBytes(7, 0, 0, original)],
    ["slot out of range", () => putSongRecordBytes(1, 0, 128, original)],
  ];
  for (const [label, write] of refused) {
    const result = await write();
    check(`refused (${label}): {ok:false, error}`, [result.ok, typeof result.error], [false, "string"]);
  }
  check("after refused writes: record byte-identical", (await getSongRecordBytes(1, 0, 0)).bytes, original);
  check("after refused writes: still clean", (await isDatasetDirty(1)).dirty, false);
  check("after refused writes: editCount unchanged", (await listDatasets())[0].editCount, editCountBefore);

  // --- an accepted write: the Comment's first letter, H -> J (offset 30) ---
  const edited = original.slice();
  check("fixture: Comment starts at byte 30 with 'H'", String.fromCharCode(edited[30]), "H");
  edited[30] = "J".charCodeAt(0);
  check("putSongRecordBytes: ok", await putSongRecordBytes(1, 0, 0, edited), { ok: true });
  check("reads back exactly what was written", (await getSongRecordBytes(1, 0, 0)).bytes, edited);
  check("decoded views follow the raw write", (await getEntries(1, 0))[0].comment, "Jello test");
  check("neighbouring slot untouched", (await getEntries(1, 0))[1].comment, "second");
  check("dataset now dirty", (await isDatasetDirty(1)).dirty, true);
  check("editCount went up", (await listDatasets())[0].editCount > editCountBefore, true);

  // --- Save As, then open the saved file as a second dataset ---
  const savedPath = fixtures.scratchDir + "/Saved.PCG";
  check("saveFileAs: ok", await saveFileAs(1, savedPath), { ok: true });
  check("saveFileAs clears the dirty flag", (await isDatasetDirty(1)).dirty, false);
  const reopened = await openFile(savedPath);
  check("saved file opens as a new dataset", [reopened.ok, reopened.datasetId, reopened.dirty], [true, 2, false]);
  check("saved file holds the edited record", (await getSongRecordBytes(2, 0, 0)).bytes, edited);
  check("saved file: everything else as before (Gig Setlist slot 0)",
    (await getSongRecordBytes(2, 1, 0)).bytes, (await getSongRecordBytes(1, 1, 0)).bytes);
  check("saved file: Programs as before", (await listPrograms(2)).map((p) => p.name), (await listPrograms(1)).map((p) => p.name));
});
