=== STATE BLOCK — GOALS, ACHIEVEMENTS, BLIND SPOTS ===
Date: 2026-09-30 (status paragraph below first written 2026-08-08, extended since)
Status: Working prototype, git repo (github.com/jens-goes-mad/
        DIY-KORG-KRONOS-EDITOR, `main` branch) with a public Hugo/GitHub
        Pages docs site (jens-goes-mad.github.io/DIY-KORG-KRONOS-EDITOR)
        and CI building all 4 platform targets on every relevant push.
        Core file format (Set List names + params + instrument-name
        cross-reference, now including Font size/Transpose/Combi Timbre
        references) is reverse-engineered and wired into a real CHOC app
        with drag-and-drop open and two independent panes, each with its
        own dataset selector and a Setlist/Programs/Combis/Duplicates/
        Internals category navbar (Internals: read-only bank/chunk
        diagnostics -- which Program/Combi banks and top-level chunks a
        loaded dataset actually has, since a real backup can apparently be
        saved with only a subset of data included; surfaced a significant
        pre-existing gap while being built -- see Format Blind Spot #9)
        -- browse/filter Set Lists with drag-and-drop copy-over/insert-with-
        shift reordering (real byte-level writes to both a slot's SBK1
        params and its separate SDB1 name record, same-Set-List only for
        now; ctrl/cmd+click marks rows for a future bulk action, no action
        wired up yet -- see "Setlist reorder/copy-over + multi-select
        groundwork" under "ARCHITECTURE" below), editable
        Comment/Color/Volume fields (all three writing straight into a
        loaded file's own raw bytes, independently open per row, safely
        blocked from being opened on the same slot in both panes at once
        with a toast popup explaining why -- see "Setlist Color/Volume/
        Comment row editors" and "Setlist editor UI polish + cross-pane
        edit lock + toasts" under "ARCHITECTURE" below), and a read-only
        Program/Combi library with byte-exact duplicate detection -- see
        "PROGRAM/COMBI LIBRARY EDITOR" below. A save-to-disk building block
        now exists too (`PcgFile::save()`/`saveFileAs()`, no UI yet), and
        real-hardware validation of it is actively underway -- see "First
        real save-to-disk piece, plus real-hardware validation tooling"
        under "ARCHITECTURE" below, and App/UI Blind Spot #9. The Comment editor's Font
        size now drives a live wrap-preview (real per-size character-width ratios,
        confirmed 2026-08-07 to render "nearly identical" to a real Kronos at a
        ~600px textarea width) -- see "Comment editor: live Font-size wrap preview"
        under "ARCHITECTURE" below. A
        componentized frontend pattern (small, standalone, byte-level-
        tested UI pieces) and a matching backend decoder/encoder
        architecture are now the deliberate direction -- see "ARCHITECTURE:
        DECODER/ENCODER REFACTOR" below, currently the
        active thread of work.
        **Cross Dataset analysis sidebar (topbar ⧉ button) is FROZEN as of
        2026-09-26** -- behavior agreed with the project owner ("looks
        perfect"): two dataset dropdowns + Find + inline collapsible results
        (only the result area scrolls); modes Duplicates | Differences |
        Compare PROG | Compare COMBI; content matching ignores the
        slot-dependent Program bytes (format doc section 5.7). Its tables are
        Tabulator (sort + per-column filters, entry 106). Change it only on
        explicit request -- see entries 99-108.
        **2026-09-28/30**: Programs that play a user sample bank (KSC) get a
        small waveform icon (orange; light gray for Korg EXs samples) in the
        Programs/Duplicates/Set List/Combi views,
        decoded from verified HD-1 zone data (format doc §5.8, entry 110);
        a duplication cleanup followed (entry 111, now a standing rule:
        avoid code duplication). "BLIND SPOTS" below was compacted to what is
        genuinely open -- all finished entries moved verbatim, same numbers,
        to STATE-ARCHIVE.md.

--- GOAL ---

A cross-platform, cross-architecture editor for Korg Kronos `.PCG`/`.SNG`
backup files, built on CHOC (HTML/JS/CSS UI + native C++ bridge) -- same
stack choice as the sibling DIY-MIDI-METRONOME/EDITOR project, reused
rather than reinvented (same CMakeLists.txt structure, vendored
third_party/choc, fetchResource/bind wiring in main.cpp). Preferred
implementation language: C++.

First iteration scope, as originally given:
  1. Open a file, extract its Set List(s) to memory.
  2. Show all entries of the selected Set List; filter/search, copy/swap
     entries via drag and drop.
  3. A Norton-Commander-style dual pane to move/copy entries between
     Set Lists.

A sibling reference project (a running CHOC-based app + CI pipeline) was
mentioned early on as something the project owner would link in later for
conventions; not linked yet -- see Blind Spots.

--- THE FILE FORMAT (reverse-engineered; full byte-level detail in README.md) ---

The `.PCG`/`.SNG` container is chunked (RIFF/IFF-like, but big-endian, and
every chunk header is preceded by one still-unexplained 4-byte field).
`PCG1` (the whole file) has these top-level children:

  DIV1  -- small fixed table, not decoded
  SLS1  -- Set Lists (see below)
  PRG1  -- Programs: 20 sub-banks (MBK1/PBK1 tags, interleaved)
  CMB1  -- Combis: 14 sub-banks (CBK1 tags)
  DKT1  -- Drum Kits -- NOT explored
  WSQ1  -- Wave Sequences -- NOT explored
  GLB1  -- Global settings -- NOT explored
  DPI1  -- unidentified -- NOT explored

Set List names (`SLS1 > SLD1 > SDB1`): one `SDB1` chunk holds all 128 of
the unit's Set Lists. Header (count/numSetlists=128/bytesPerSetlist=3612)
followed by 128 blocks of 129 28-byte records each (1 name + 128 songs).
Record = `[4-byte marker][24-byte ASCII name]`. A marker value of
`28 0f 01 00` on the record right after a name flags "this is where the
128 songs start" -- names and markers otherwise look identical, so this is
the only way to find a Set List's boundary. Verified end to end: all 128
Set Lists extract correctly, including 5 real user-named ones with real
song titles.

Per-slot parameters (`SLS1 > STL1 > SBK1`, a sibling of SLD1 found only by
a *generic* chunk-tag scan, not a targeted SDB1-only search): same header
shape, 128 Set List blocks of a 40-byte header + 128 song records on a
542-byte stride. Confirmed record layout (all field offsets relative to
record start):

  +12  `4*(color-1) + type` (bits0-5 only!) -- type bit0 (1=Program, 0=Combi),
       color 1-based; bits6-7 of this SAME byte are Font size's low 2 bits
  +13  bank index (bits0-4 only!); bits5-7 of this SAME byte are
       Transpose's high 3 bits
  +14  program/combi number within that bank
  +15  Hold Time + 1
  +16  Volume, 0-127, no transform
  +17  Font size's high bit (bit4) + Transpose's low 3 bits (bits5-7);
       bit3 and bits0-2 still unexplained
  +18  Comment (free ASCII text, can contain literal \r\n, NUL-terminated)

  CONFIRMED (2026-08-01, via a properly isolated test file, test_1.PCG):
  Font size = 3 bits (0=S the true baseline, 1=XS, 2=M, 3=L, 4=XL) and
  Transpose = a 6-bit two's-complement value (-32..+31), each packed a
  few bits at a time across the two bytes noted above -- full derivation
  in docs/README.md §4.4. This was a real, actionable bug fix: Bank and
  Color were being read as the FULL byte (unmasked) until this was found,
  silently corrupted on any real slot that also had a non-default Font
  size/Transpose set -- fixed in PcgFile.cpp, masks now applied to all
  four fields.

Instrument-name cross-reference (`CMB1 > CBK1` for Combi, `PRG1 > MBK1`/
`PBK1` for Program): both use one shared record shape -- the same 12-byte
header again, then fixed-size records each starting with a 24-byte name
field 4 bytes in (space/NUL-padded, NOT NUL-terminated -- a full 24-char
name has no terminator at all). A slot's bank/number index directly into
`[bank][number]` of whichever list matches its type. Verified against
three independent ground-truth anchors the project owner gave directly
(not guessed): "Rolling in the Deep" (Combi, bank 7 = USER-A / record 9),
"Berlin Grand SW2 U.C." and "Rain Again" (Program, bank 0, records 0 and
127) -- all three matched exactly. **CORRECTED 2026-10-31 (#120)**: for a
Program slot the bank byte is a raw bank code (format doc §6.2, USER-A = 17,
USER-AA = 24), not the file-order index -- the anchors above were all INT-A
(code == index), so they couldn't tell the two apart; the "out-of-range =
GM" reading below was largely USER banks. Original text kept: Bank values outside the stored range
(>=20 for Program, >=14 for Combi) are real gaps, not bugs -- near-certainly
GM/GM2 references (fixed MIDI-spec content, not stored per-file); a
one-off bank-231/192 reference each looks like genuine data corruption in
that one slot rather than a parsing issue. Across a full real-ish test
file, 143/152 assigned slots resolved to a name; all 9 misses were
out-of-range, zero were in-range failures.

Deliberately NOT solved (see Blind Spots): the `used`/count header
field's meaning, SBK1 +17's bit3/bits0-2, the 4-byte chunk-header prefix
field, and exactly which of the 20 PRG1 banks maps to which *display
label* (the name lookup mechanism itself is confirmed; the specific
letter shown per bank index is a positional assumption modeled on the
project owner's given naming order, not independently verified the way
Combi's order was).

--- WHAT'S BUILT AND WORKING ---

  - `src/kronos/PcgFile.{h,cpp}`: parses SDB1 (names), SBK1 (Program/Combi/
    bank/number/Color/Hold Time/Volume/Comment per song), and CBK1/MBK1/
    PBK1 (real instrument names, cross-referenced into `Song::instrumentName`)
    per the layout above. `load(path)` and `loadFromMemory(bytes)` share
    one parsing path. Every optional chunk degrades gracefully (a file
    missing/mismatching SBK1 or the instrument banks still gets Set List
    names fine, just with emptier fields) rather than failing the whole load.
  - `src/bridge/EditorBridge.{h,cpp}`: holds loaded files keyed by a "pane"
    id ("A"/"B"). Exposes `openFile`(path, unused by the UI but kept for
    CLI/debug)/`openFileBytes`(base64, what the UI actually uses)/
    `listSetlists`/`getEntries`/`moveEntry`(swap within a Set List)/
    `copyEntry`(across panes/Set Lists, whole Song incl. all params)/
    `setComment`. Nothing is ever written back to disk -- everything is
    in-memory rearrangement only.
  - `frontend/`: two side-by-side panes (`pane.js`, one instance per side).
    Each pane is a drag-and-drop target (drop a `.PCG` file -> read via the
    browser's File API -> base64 -> `openFileBytes`; confirmed working by
    the project owner in the real app) with a Set List picker, filter/
    search, and a table of that Set List's 128 song slots showing Kronos's
    own 000-127 numbering, Type/Bank/Vol/Hold/Color columns, and the real
    instrument name as a subtitle under the slot's own label (shown
    always, even when identical to the label -- confirms the lookup found
    something). Dragging a row within a pane swaps two songs (all fields);
    dragging to a different pane/Set List copies the whole song across.
    Clicking a row's Song/Type cell expands an inline multiline Comment
    editor (monospace, grows to fit content past 10 rows); clicking # opens
    a 16-button Color editor (real Kronos colors); clicking Vol opens a
    0-127 slider. All three route through the SAME shared raw-bytes cache
    per row and can be open together on one row at once (see "Setlist
    Color/Volume/Comment row editors" under ARCHITECTURE below for why that
    matters). Color/Volume commit immediately (color on click, volume on
    slider release); Comment keeps its Apply button. If two panes point at
    the same dataset AND the same Set List, opening an editor on a slot
    already open in the other pane is blocked outright (a toast explains
    why) rather than risking one pane's write silently overwriting the
    other's -- see "Setlist editor UI polish + cross-pane edit lock +
    toasts" under ARCHITECTURE below. No typed-path/Open-button UI (removed
    per explicit request -- drag-and-drop is the only way in, though the
    bridge's path-based `openFile` still exists underneath).
  - `frontend/mock_bridge.js`: fake in-memory backend (mirrors the real
    API) so the UI can be exercised in a plain browser with no native
    build -- cannot exercise real file parsing (browsers have no
    filesystem access at all, which is the whole reason Choc's native
    bridge exists).
  - `frontend/components/kronos/setlist-comment.{js,css,test.html}` and its
    sibling `setlist-slot-params.{js,test.html}` (Color/Volume): the
    componentized codec pieces (see "ARCHITECTURE" below) -- built,
    self-tested standalone, AND wired into `pane.js` via a dynamic
    `import()` (see "Setlist Color/Volume/Comment row editors" below).
  - `docs/`: a public Hugo/GitHub Pages site
    (jens-goes-mad.github.io/DIY-KORG-KRONOS-EDITOR) alongside the format
    reference doc (`docs/README.md`, mirrored -- keep in sync by hand --
    into `docs/content/format/`). Also has an Overview page, a Building-
    the-app page, and an App Architecture & Components page.
  - Why drag-and-drop is the *only* open mechanism: a plain
    `<input type="file">` does trigger a real native NSOpenPanel inside the
    Choc-wrapped WKWebView, but the resulting sheet renders behind the app
    window instead of in front (a choc/WKWebView z-order quirk, root cause
    not isolated). Drag-and-drop sidesteps it entirely and is arguably the
    better design regardless -- it works identically on every platform,
    whereas recovering an absolute path from a WebView's file picker is
    inconsistent-to-impossible across WebKit/GTK-WebKit/WebView2. Tradeoff:
    base64-encoding a 50-70MB file in JS and shipping it through the
    bridge as one JSON string isn't fast -- fine for occasional loads, not
    a "reload on every drop" workflow.
  - Build: CMake, C++17, Debug (frontend/ read live off disk) vs Release
    (embedded via tools/embed_resources.py) split, mirroring
    DIY-MIDI-METRONOME/EDITOR's setup exactly. No MIDI/audio deps (no
    rtmidi) -- this tool only reads local files, no device I/O.

--- PROGRAM/COMBI LIBRARY EDITOR (planned, Phase 1 built) ---

Goal beyond just Set Lists: browse every Program/Combi directly, see where
each Program is actually used, find byte-exact duplicate Programs, and
eventually delete the unused ones and repoint Combis at a single kept
copy. That last part means writing to a real Kronos backup for the first
time ever in this project, based on a part of the format that isn't
reverse-engineered at all yet -- so the work was explicitly split into
three phases, only the first of which is built:

  - **Phase 1 (DONE)**: read-only. `PcgFile` gained `ProgramInfo`/
    `CombiInfo` (flat `[[{bank, number, name}]]` lists, populated from the
    same PRG1/CMB1 chunks the instrument-name cross-reference already
    walked) plus `programSetlistUsages(bank, number)` (every Program-type
    Set List slot referencing it) and `findDuplicatePrograms()` (groups of
    2+ Programs whose full ~4960-byte record hashes to the same FNV-1a
    value -- computed during parsing since the raw file bytes aren't kept
    around afterward). `EditorBridge` exposes `listPrograms`/`listCombis`/
    `getProgramUsage`/`findDuplicatePrograms`. `frontend/library.js` is a
    new top-level "Library" tab (alongside "Set Lists") with Programs/
    Combis/Duplicates sub-tabs, a Pane A/B source selector, filter/search,
    and click-to-expand usage info per Program -- read-only, no drag-and-
    drop, no delete/consolidate buttons (nothing to wire them to yet).
    Verified against the real 47.9MB sample: 2560 Programs / 1792 Combis
    (matches 20x128 / 14x128 exactly), the known "Berlin Grand SW2 U.C."
    anchor round-trips correctly, and 62 duplicate groups covering 500 of
    2560 Programs were found -- including real repeated content like
    "Snappy Clav" and "Kompton Clav" turning up twice each in different
    banks, a good sanity check.
  - Caveat found during Phase 1: **bank 0 / number 0 is also the all-zero
    byte value**, so `programSetlistUsages(0, 0)` massively over-counts --
    16,000+ "usages" on the real sample, because a Set List slot that was
    never actually assigned a Program still reads as bank 0/number 0.
    Every other bank/number spot-checked (e.g. bank 2/number 8, bank
    19/number 0) returns a small, correct-looking count. There's no known
    flag distinguishing "really assigned to 0/0" from "never touched" --
    documented in `PcgFile.h`, not fixed (no known fix without a new
    reverse-engineering lead, same as the other format blind spots below).
  - **Phase 2 (structure CONFIRMED, not wired into usage-counting yet)**:
    each Combi's 16 Timbres sit at a fixed 188-byte stride starting 4806
    bytes into the record; the first 3 bytes are Program number, a raw
    bank code, and a status byte (Off/Internal/External/Ex2 -- top 3
    bits). Confirmed via real Combi samples the project owner provided,
    cross-checked against an independent external reference
    (`DaBlick/PCG-Tools`, see `docs/references/`) -- see `docs/README.md`
    §6 for the full derivation, including a Combi that initially looked
    like a model gap but turned out to be the project owner's
    recollection of that Combi not matching what was actually saved.
    `PcgFile`'s `TimbreRef`/`CombiInfo::timbres` and `timbreBankName()`
    are built and smoke-tested; still TODO: wire this into real
    Combi-usage counting (today's `getProgramUsage` still explicitly
    flags `combiUsagesAvailable: false` rather than silently implying
    zero) -- deliberately not done yet since only 8 of the ~34 possible
    bank codes are confirmed, and a real "Combi refs" count would need
    every bank a user's file actually uses to resolve correctly.
  - **Phase 3 (not started, depends on Phase 2)**: actual deletion of
    unused duplicate Programs and repointing Combis at a kept copy -- the
    first real write-back to a `.PCG` file this project would ever do.
    Needs a dry-run/preview step and a strong recommendation to keep an
    untouched backup, since there's no way to run Korg's own file
    validator from here to confirm nothing broke.

--- ARCHITECTURE: DECODER/ENCODER REFACTOR (decided 2026-08-01, in progress) ---

A deliberate architectural direction, agreed with the project owner, for both the
frontend and backend, growing out of building `frontend/components/kronos/
setlist-comment.js` (Comment + Font size, see docs/content/components/index.md for the
full rationale):

  - **Frontend**: small, standalone UI pieces under `frontend/components/{kronos,
    generic}/`, each split into a pure codec (`decode(bytes) -> state` / `encode(bytes,
    state) -> newBytes`, no DOM), a component (owns the actual UI, operates only on
    `state`), and a standalone `.test.html` harness with real committed self-checks --
    no CHOC, no native build, just a static file server. `setlist-comment.js` is the
    first and so far only one built this way; a generic reusable envelope/ADSR editor
    (shared across every Kronos synth engine's envelope curves) was discussed as a strong
    future candidate given how much of the Kronos reuses the same ADSR-shaped UI.
  - **Backend (Program decoder BUILT 2026-08-01, verified zero-regression against the
    real 47.9MB file)**: `PcgFile` no longer discards the raw file bytes after parsing
    (`data_`, retained). `src/kronos/ProgramDecoder.{h,cpp}` is the first small,
    per-record decoder (mirrors the frontend pattern): `decodeProgramFields()` (raw
    Kronos fields) and `hashProgramRecord()` (our own derived bookkeeping) as separate
    functions, plus `PcgFile::decodeProgram(bank, number)` proving a record can be
    re-decoded on demand from the retained bytes, not just once at load. This also
    happens to be the cleanest fix for a staleness class of bug the project owner
    flagged before it was ever written: if a component/decoder holds a byte snapshot
    captured once and something else changes the underlying record in the meantime, a
    later write silently reverts that other change. With raw bytes as the *one* retained
    copy (not a byte snapshot plus a separate structured shadow copy), every decode
    always reads the current state -- there's nothing to go stale.
  - **Backend (Combi decoder BUILT 2026-08-01, same day, covered by
    `pcg_file_test`)**: `src/kronos/CombiDecoder.{h,cpp}` is the second per-record
    decoder, same shape as ProgramDecoder -- `decodeCombiFields()` returns raw Kronos
    fields (name) plus each Combi's 16 Timbre-to-Program references (`TimbreRef`, moved
    out of `PcgFile.cpp`'s old inline `collectCombiRecords()`/`readCombiTimbres()`/
    `decodeTimbreStatus()`, now dead code and removed). No `hash()` -- byte-exact
    duplicate detection was only ever requested for Programs. `PcgFile::decodeCombi(bank,
    number)` mirrors `decodeProgram()`, backed by a new `combiBankLocations_` (mirrors
    `programBankLocations_`). `tests/pcg_file_test.cpp`'s synthetic fixture grew a CBK1
    bank to cover this: a direct `decodeCombiFields()` unit test (name-padding trim,
    truncated-record degrade), plus end-to-end `combis()`/`decodeCombi()` assertions
    through `PcgFile::loadFromMemory()`. `timbreBankName()`/`isConfirmedTimbreProgramBank()`
    stayed in `PcgFile.cpp` rather than moving, since `PcgFile.cpp` itself calls them (in
    `combiUsagesForProgram()`/`combiUsageCounts()`), not just the decoder.
  - **Sequencing (explicit, small-iterations-first)**: Program decoder done, test
    infrastructure landed (Blind Spot #14), Combi decoder done, Set List slot raw-byte
    read/write done (2026-08-05, see "Setlist Color/Volume/Comment row editors" below) --
    unlike Program/Combi, this didn't need a new standalone `SetlistDecoder.{h,cpp}`:
    every SBK1 song record's byte offset is one deterministic formula off a single
    retained anchor (`sbkSongsStart_`), not a per-bank location table, so
    `PcgFile::songRecordBytes()`/`putSongRecordBytes()` just reuse the *existing*
    `readSlotParams()`/`readComment()` functions already living in `PcgFile.cpp`.
  - **Datasets: decoupling "loaded file" from "pane" (BUILT 2026-08-01, human-verified
    in the real app -- "works like a charm")**: the two-pane UI used to conflate two
    different things a user wants to do -- (1) rearrange entries between Set Lists
    *within the same backup* to build a new gig Set List, which needs both panes
    looking at the *same* loaded file so an edit in one is visible in the other, vs.
    (2) compare/merge two *different* backups side by side, which needs two genuinely
    independent files. The old model (`EditorBridge`'s `m_panes`, keyed by the
    frontend's own `paneId` string, one `PcgFile` per pane, 1:1) did neither correctly:
    dropping the same file onto both panes silently forked it into two unrelated
    in-memory copies. We agreed the fix: promote **dataset** (one loaded file) to a
    first-class concept, identified by an id `EditorBridge` mints itself on open
    (`m_datasets`, keyed by `int datasetId`, never a caller-supplied string), fully
    decoupled from which pane displays it.
    - `openFile`/`openFileBytes` no longer take a paneId -- they mint a new dataset
      every call and return `{datasetId, displayName, setlistCount}`. New
      `listDatasets()` (every open dataset, for any selector to populate itself) and
      `closeDataset(datasetId)` (frees one, a harmless no-op if already gone). Every
      other method (`getEntries`, `moveEntry`, `copyEntry`, `setComment`,
      `listPrograms`, `listCombis`, `getProgramUsage`, `findDuplicatePrograms`) renamed
      its paneId arg(s) to datasetId -- `copyEntry` needed **no logic change at all**,
      since it already had no same-id special case; pointing both panes at one dataset
      and dragging between them "just works" purely from this rename.
    - `datasetId` is a plain `int` (not a string) specifically to avoid a real footgun:
      `std::map<std::string, ...>` sorts "10" before "2" lexicographically, which would
      silently scramble selector option order past the ninth open dataset. Matches how
      `setlistIndex`/`songIndex` were already round-tripped as numbers through
      `<select>` values elsewhere in this codebase.
    - New `frontend/datasets.js` (no build step, plain script like every other
      `frontend/*.js` file): `refreshDatasets()`/`onDatasetsChanged(listener)` (a small
      pub/sub -- a listener fires immediately with whatever's cached, and again on
      every future refresh from *any* pane or Library, so a file dropped anywhere shows
      up as a selectable option everywhere) plus a shared `populateDatasetSelect()` DOM
      helper used identically by `pane.js` and `library.js` so neither duplicates it.
    - Both Set List panes and the Library view each got their own dataset-select
      dropdown (Library's replaced its old hardcoded "Pane A"/"Pane B" `<option>`s --
      the closest existing analog, but never actually generated from a registry).
      Dropping a file always creates a *new* dataset (never silently overwrites); a
      pane's own selector lets it switch to *any* already-open dataset, including one
      another pane opened. `app.js`'s `onDropEntry` now compares dataset identity (not
      pane identity) to decide reorder-vs-copy, and refreshes every pane whose
      `getCurrentDatasetId()` matches either side of the move/copy -- this is the
      concrete mechanism that makes "both panes on the same dataset" behave like one
      shared document.
    - `frontend/mock_bridge.js` mirrors the new shape (`datasets = {}` keyed by a local
      counter) so the no-native-build frontend dev path stays usable.
    - Verified: full app + `pcg_file_test` build clean, `ctest` passes (this refactor
      doesn't touch `PcgFile`/decoders at all), all JS syntax-checked, `datasets.js`'s
      actual pub/sub + selector-population logic passed a headless Node smoke test, and
      a live click-through in the real app confirmed multi-dataset open, switching, and
      shared-dataset drag/drop end to end -- "works like a charm."
    - Two issues surfaced during that click-through, deliberately left unfixed for now
      (see Blind Spots #17/#18) -- neither blocks using the feature.
  - **Per-pane category navbar (BUILT 2026-08-03)**: the top-level "Set Lists" vs
    "Library" split is gone -- each pane is now a shell with its own single dataset
    selector plus a category navbar (Setlist / Programs / Combis / Duplicates; Global
    later, once `GLB1` is ever parsed -- not added as a placeholder tab, since there's
    nothing behind it yet). Motivation: the old split meant you couldn't put a Setlist
    view and a Programs view side by side, or compare two datasets' Program banks
    directly -- exactly the kind of comparison the `explore/sqlite-patch-datastore`
    branch's physical-bank-placement work would want. Built by splitting both existing
    factories into peer content renderers plus a thin shell:
    - `frontend/pane.js`'s `createSetlistPanel()` -- the old `createPane()` body
      (table/filter/comment-editor/drag-drop), now reading which dataset to show via a
      `getDatasetId()` accessor instead of owning a dataset-select itself.
    - `frontend/library.js`'s `createLibraryPanels()` (renamed from `createLibrary()`)
      -- same idea: dropped its own dataset-select *and* its own internal
      Programs/Combis/Duplicates tab bar (that nav is now the shell's, so all four
      categories are true peers) -- exposes `showPanel(name)` for the shell to call
      instead of handling its own tab clicks.
    - `createPane()` (same entry point `app.js` already called) is now the shell:
      owns the one dataset-select + category nav, notifies both renderers via
      `onDatasetChanged()` on any dataset change (regardless of which category is
      currently visible, so switching back to a hidden one later still shows fresh
      data), and still returns `{ refreshEntries, getCurrentDatasetId }` unchanged --
      `app.js`'s `onDropEntry` needed zero changes.
    - **Deliberately deferred, per explicit agreement**: no drag-and-drop for
      Programs/Combis rows (the hard physical-bank-placement problem from the
      exploration branch -- Setlist row drag/copy is unaffected); Duplicates stays
      scoped to the pane's single selected dataset, no cross-dataset dedup yet.
    - No backend/bridge changes at all -- purely a frontend reorganization reusing
      already-tested render logic; `pcg_file_test`/`ctest` untouched and still passing.
  - **Chunk-based data flow for components (designed 2026-08-01, first real feature BUILT
    2026-08-05 for Setlist slots -- see below)**: two deliberately different tiers, not
    one architecture for everything --
    - *Bulk/list views* (Programs table, dedup, etc.) stay served by native decoders
      walking the whole retained buffer -- real efficiency win here (e.g.
      `findDuplicatePrograms()` hashes ~12.7MB across ~2560 records; genuinely faster
      native than doing the same in a WebView's JS engine, and avoids repeatedly
      shipping large data across the JS/native bridge for something already sitting in
      native memory).
    - *Detail/edit views* (Comment+Font-size today, more later) request the *specific
      raw byte chunk* they need (one record's bytes) via the bridge, and do their own
      decode/encode entirely in JS -- exactly `setlist-comment.js`'s existing pattern,
      generalized. Preserves the "test without building the native app" property
      specifically where it matters most: interactive UI a human iterates on.
    - **Why not a deferred edit overlay**: originally considered keeping the retained
      buffer strictly immutable and layering pending edits on top as a `{position ->
      new bytes}` overlay (for undo/redo, and to avoid touching canonical state).
      Rejected: overlay keys are position-based (bank/number), and any *reorder*
      operation (moving/swapping Programs, Combis, Set List entries -- already a core
      feature) would leave a stale overlay entry silently applying to whatever record
      now occupies that position instead of the one it was meant for. **Decided
      instead**: `encode()` writes back *immediately* into `data_` via a new bridge
      method, `putRecordBytes()` -- baking the edit directly into the bytes that any
      later reorder would move, rather than tracking it separately. Safe specifically
      because this app is single-threaded JS with exactly one user editing at a time --
      no concurrent-writer conflicts to resolve. Undo/redo stays achievable this way too
      (each `putRecordBytes()` call is a discrete, reversible operation -- keep old
      bytes alongside new in a history stack), just not built yet.
    - **`putRecordBytes()` must keep the structured cache in sync**: `Song.comment`/
      `Song.params.fontSize` etc. are cached fields, parsed once out of `data_` into
      `setlists_` at load time. A raw-byte-only write would leave them stale (Set List
      table keeps showing the old comment). Required behavior once built: (1) overwrite
      bytes in `data_`, (2) re-run the *existing* SBK1 decode on just the newly-written
      bytes, (3) update the corresponding `Song` in `setlists_` from that fresh decode --
      so the structured cache is always derived from canonical bytes right after a
      write, never hand-maintained separately. **Realized 2026-08-05** as
      `PcgFile::putSongRecordBytes()` -- see below, same three-step discipline, just for
      Setlist song records instead of Programs.
    - **Cross-pane refresh gap -- RESOLVED (2026-08-01), superseded by the Datasets
      refactor below**: the plan on this line used to be a narrow fix (a
      `getCurrentSetlistIndex()` pane accessor, `app.js` checking "is the other pane on
      the same Set List"). What actually got built is more general and solves the
      problem at its root instead: "loaded file" became its own first-class concept
      (a *dataset*) decoupled from "which pane shows it" -- see the Datasets subsection
      below. `onDropEntry` now refreshes every pane whose `getCurrentDatasetId()` matches
      either side of a move/copy, which handles "both panes on the same Set List" as one
      case of the more general "both panes on the same dataset."
  - **Streaming/mmap for raw bytes -- considered, not applicable to the current data
    path**: retaining the whole file in `data_` isn't a preference for "native heap over
    streaming" -- it's a consequence of how bytes actually arrive. The app's only wired
    file-opening mechanism (drag-and-drop) means the whole file is already fully
    materialized in memory multiple times (browser `File.arrayBuffer()`, a base64
    string shipped across the bridge, then decoded back to bytes) *before*
    `PcgFile::loadFromMemory` ever sees it -- there's no live socket/handle left to
    stream from by that point. `PcgFile::load(path)` (a plain `ifstream` read, not wired
    to any UI control -- dropped in favor of drag-and-drop specifically because of the
    NSOpenPanel-behind-the-window bug, see Blind Spots) is the one place a real
    seek/mmap-based reader would genuinely help. Worth revisiting *if* path-based
    opening ever becomes primary again (e.g. if that native-dialog bug gets fixed).
  - **No encoder yet beyond `setlist-comment.js`, deliberately**: every current
    Program/Combi use case (table population, dedup) is read-only. An encoder gets
    built once there's an actual write feature driving its real shape, same "don't
    build for hypothetical future needs" principle already applied elsewhere in this
    project. **Renaming Programs/Combis/Set Lists** was explicitly named as a likely
    upcoming feature that would need one -- not started.
  - **Open/Save dialog**: real write-back (`putRecordBytes()`, and eventually saving to
    disk) will need either a working native Save dialog (the NSOpenPanel-behind-the-
    window bug, unresolved, see Blind Spots) or some other path-recovery mechanism --
    drag-and-drop is input-only, it can't hand back a path to save *to*. Explicitly
    deferred: this project is still in read-only territory (Phase 1/2 of the Library
    Editor, no Program/Combi/Set-List encoder exists yet either), so fixing this now
    would be solving a problem too early.
  - **Setlist Color/Volume/Comment row editors (BUILT 2026-08-05)**: per-column click
    routing on a Set List row (# -> Color, Vol -> Volume, Song/Type -> Comment, same
    fallback as before), all three independently toggleable so several can be open on
    the SAME row at once (explicit request) -- this is what turned "Comment still writes
    via the old struct-only path" from a style inconsistency into a real data-loss bug:
    with Color/Volume writing raw bytes and Comment only mutating `Setlist::songs[i]
    .comment` in memory, whichever committed second would silently discard the other
    (a raw-byte write re-derives every decoded field, including comment, from the bytes
    it just wrote). Fix: Comment was retrofitted onto the same raw-byte path, so all
    three editors on a row share one raw-bytes cache and one write path.
    - Backend: `PcgFile` retains one anchor per Set List (`sbkSongsStart_`, set during
      the existing SBK1 parse loop, no new scan) plus `songRecordBytes(setlistIndex,
      songIndex)` / `putSongRecordBytes(...)` -- the latter writes into `data_`, then
      re-derives `Song::params`/`comment` via the *existing* `readSlotParams()`/
      `readComment()`, same "cached field must never go stale after a direct write"
      discipline as `copyProgramFrom()`. Does NOT re-resolve `instrumentName` -- none of
      these three editors touch bank/number, so it stays valid; would need revisiting if
      a future editor ever did.
    - Bridge: `getSongRecordBytes`/`putSongRecordBytes` (array-of-numbers over the
      bridge, same `choc::value::createArray`/`addArrayElement` pattern every other
      array-returning method already uses -- 542 bytes needs no base64). `setComment` is
      unused by the new UI now but left in place in case anything else still calls it.
    - Frontend: new sibling codec `frontend/components/kronos/setlist-slot-params.js`
      (`decodeSlotColor`/`encodeSlotColor`/`decodeSlotVolume`/`encodeSlotVolume`) next to
      `setlist-comment.js`, same masked-read-modify-write discipline (Color shares byte
      +12 with isProgram/Font size, masked to bits2-5 only; Volume is a clean unpacked
      byte at +16, no masking needed) -- own `.test.html`/`.test.js`, reusing
      `test-fixtures.js`'s real "Rolling in the Deep" record (byte+12=`0xc0` confirms
      Color=1/Standard, byte+16=`0x7f` confirms Volume=127 on that real record).
      `pane.js` loads both codecs via a cached dynamic `import()` expression -- works
      from inside a plain (non-`type="module"`) script without converting `index.html`'s
      scripts to ES modules.
    - `pane.js`'s expand-state grew from `Set<songIndex>` to `Map<songIndex,
      Set<"comment"|"color"|"volume">>`, plus a `Map<songIndex, Uint8Array>` raw-bytes
      cache shared by every editor open on that row (`getSlotBytes()` fetches once,
      `commitSlotBytes()` is the one write path all three editors call through). Color
      commits on click, Volume commits on the slider's `change` event specifically (not
      `input`) so it writes once on release/blur, not once per pixel of drag.
    - `frontend/mock_bridge.js` gained fake `getSongRecordBytes`/`putSongRecordBytes`,
      synthesizing a 542-byte buffer from a mock entry's own fields (`makeFakeSlotBytes()`)
      so mock/no-native-build mode can exercise the whole feature.
    - Verified: `pcg_file_test`/`ctest` extended (round-trip, byte-boundary/neighbor-
      record isolation, wrong-size/out-of-range rejection), deliberately broken then
      restored per this project's standard practice; full app + test target both build
      clean; every touched JS file `node --check`ed; the new codec's headless
      `.test.js` passes (22 checks) against the real fixture bytes. Initially NOT
      visually click-tested in a real browser (no browser-automation tool available in
      the environment this was built in -- a static-file-server mock-mode smoke test,
      asset/import-path resolution only, stood in instead) -- since then click-tested
      live by the project owner in the real app across several follow-up rounds (see
      below), with real bugs found and fixed that the static smoke test couldn't have
      caught.
  - **Setlist editor UI polish + cross-pane edit lock + toasts (BUILT 2026-08-05, same
    day, driven by live click-through feedback)**: several rounds of real-app testing
    against the row editors above surfaced concrete issues -- fixed in order:
    - **Row order**: editor rows now append in a fixed Color/Comment/Volume order,
      matching the columns' own left-to-right order (#, Song/Type, Vol) instead of the
      original Comment/Color/Volume order.
    - **Volume editor**: gained a "Volume" text label in front of the slider.
    - **Editor-row visual treatment**: a generic `.editor-row` class (added alongside
      each row's specific `comment-editor-row`/`color-editor-row`/`volume-editor-row`
      class, kept as unused-for-now per-type hooks) carries a shared 10px left padding
      and a `darkorange` 1px left border, so an open editor reads as a distinct
      "you're now editing" section instead of just another table row. Took two passes
      to land correctly: the left padding was initially silently overridden by Bulma's
      own `.table.is-narrow td{padding:.25em .5em}` rule, which -- having two classes
      plus an element in its selector -- out-specifies a plain `.editor-row td` (one
      class plus an element) regardless of stylesheet order; fixed by matching Bulma's
      own `.table.is-narrow` prefix in the override selector.
    - **`tr.is-selected` row highlight** (marks "this row has an editor open") recolored
      from Bulma's default green/teal to the same `darkorange`. Same specificity lesson
      hit twice: Bulma sets the `--bulma-table-row-active-background-color` custom
      property it reads on `.table` itself, not `:root` -- a `:root`-level override
      loses because a rule that directly matches an element always wins over an
      inherited value, regardless of source order or specificity. Landed on a simpler
      fix that sidesteps the whole custom-property indirection: a plain
      `background`/`color` declaration on `.table tr.is-selected` (two classes + a
      type selector) beats Bulma's own `.is-selected` (one class) outright.
    - **`.instrument-name` contrast**: the Combi/Program name shown under a Setlist
      row's label sets its own dim-gray `color` directly, which -- being a directly-set
      property -- doesn't inherit the selected row's white text regardless of the row's
      own color; needed its own `.table tr.is-selected .instrument-name{color:#000}`
      override to stay readable against the orange highlight.
    - **Slot color palette brightened** (`SETLIST_COLOR_HEX`, `pane.js`) -- the initial
      pass read as too dark/muted; all 16 values bumped ~28% brighter (Black/White
      handled separately so they stay sane), keeping the demo palette in
      `setlist-slot-params.test.html` in sync.
    - **Cross-pane edit-lock (the one genuinely severe bug this round)**: two panes can
      legitimately point at the SAME dataset AND the same Set List at once (a real,
      already-supported setup -- see the Datasets subsection above) -- if both opened an
      editor on the SAME slot, each pane's raw-bytes cache is its own independent copy,
      so whichever pane committed second would silently overwrite whatever the other
      had just written, unnoticed. Fixed with a module-level `openSlotEditors` map
      (`pane.js`, shared across both pane instances, keyed `datasetId:setlistIndex:
      songIndex` -> owning paneId): `toggleEditor()` now refuses to open a slot another
      pane already holds, and a `releaseAllSlotLocks()` helper drops every lock a pane
      owns whenever its `expandedTypes` gets cleared wholesale (Set List switch, dataset
      switch/close) so a lock never outlives the editor state it was protecting.
    - **Toast notifications** (`app.js`'s new `showToast()`): the cross-pane block above
      needed to actually be noticed -- the persistent bottom status bar is easy to miss
      or get overwritten before being read. A small (~15-line) hand-rolled transient
      popup, deliberately not a pulled-in library (see its own doc comment -- worth
      revisiting with something like Notyf/Toastify if toast usage ever grows beyond
      simple single-line messages), styled with Bulma's own semantic `--bulma-warning`/
      `-invert` color pair (the same background/text combination `.notification.
      is-warning` uses internally) rather than a one-off hand-picked color. One shared
      `#toastContainer` (`index.html`, fixed to the viewport) so toasts from either pane
      stack in the same place.
    - Verified: every touched JS file `node --check`ed, CSS brace-balance checked,
      backend build/`ctest` re-confirmed green (none of this round touches the backend).
      UI changes confirmed against real click-through by the project owner (this is what
      surfaced the padding-specificity and cross-pane-race issues above in the first
      place) rather than only the earlier static smoke test.
  - **Setlist editor panel: real accordion + Close button (BUILT 2026-08-06)**: the
    "several editor rows stacked under one slot" shape from the round above still read
    as three unrelated table rows (no title/chevron affordance) with no single way to
    close all of them -- re-clicking the same far-off column to collapse a section was
    exactly the same "counterintuitive" complaint the previous round was meant to fix,
    just moved one level down. Redesigned into a real accordion: ONE `<tr class=
    "editor-row">` per slot (`pane.js`'s `buildEditorRow()`), containing all three
    Color/Comment/Volume sections as collapsible items (chevron + title, title suffixed
    with a live value summary when collapsed -- "Color — Blue", "Volume — 100") plus one
    dedicated Close button (`closePanel()`) that's the only way to fully dismiss the
    panel. Column clicks and clicking a section's own header now both go through the
    same `openSection(entry, type)` -- ensure the panel is open (fetching bytes/codecs
    and the cross-pane lock on first open only), then toggle that one section, never
    closing the whole panel.
    - State split in two: `openPanels` (which slots show a panel at all) vs.
      `expandedSections` (which of an open panel's three items are individually
      expanded) -- collapsing every section no longer auto-closes the panel; only the
      Close button does, matching what was actually being asked for.
    - The Font size button bar (XS/S/M/L/XL) -- present in the original standalone
      `setlist-comment.js` component but never carried over when Comment editing moved
      into this accordion section -- was brought back inside the Comment section,
      above the textarea. Deliberately NOT immediate-apply like Color: Font size and
      Comment text are encoded together by the same `encodeSetlistComment()` call, and
      an immediate commit would trigger `commitSlotBytes()`'s `renderRows()`, which
      rebuilds the section from the just-written bytes -- silently discarding an
      unapplied Comment draft. Font size clicks instead update local pending state
      (exactly like the textarea's own draft) until Apply commits both together.
      `entry.fontSize` (already returned by the bridge, just never round-tripped
      through an edit before) is now kept in sync by `commitSlotBytes()`, and
      `mock_bridge.js`'s synthetic SBK1 bytes gained the matching bit-packing (byte+12
      bits6-7 / byte+17 bit4) so Font size survives a close/reopen in mock mode too.
    - Color's swatch grid also needed a fix here: `auto-fill`/`minmax(3.5em, ...)` was
      sized for the old full-width panel, and came up short once Color's content sat
      indented under an accordion header -- switched to a fixed 8-column grid (2 clean
      rows of 8, buttons just shrink to fit) instead of trying to re-tune the minmax.
    - Verified: every touched JS file `node --check`ed, CSS brace-balance checked,
      backend build/`ctest` re-confirmed green (frontend-only round).
  - **"Select: None/All/Invert" bank-filter control (BUILT 2026-08-06)**: a small
    reusable component, `library.js`'s `createSelectControlRow()`, sitting between the
    Filter input and the bank-filter buttons on both Programs and Combis (explicitly
    requested to work on both, not just one) -- bulk-mutates that category's bank-filter
    `Set` instead of requiring one click per bank. Takes getter functions
    (`getPresent`/`getFilterSet`), not the `Set`s directly: `load()` reassigns
    `programBankFilter`/`combiBankFilter` to a brand-new `Set` on every dataset load
    rather than mutating in place, so a plain captured reference taken once at setup
    time would silently go stale after the very first load. Wired up once per category
    (unlike the bank buttons themselves, these three have no per-bank state of their
    own to redraw). Invert only touches *present* banks -- absent ones have no button
    and nothing to toggle.
  - **First real save-to-disk piece, plus real-hardware validation tooling (BUILT
    2026-08-06)**: the "no save-back-to-file at all" blind spot (below) starts getting
    closed, driven by a concrete, immediate need -- checking every Setlist edit this
    project has built (Comment/Color/Volume/Font size) against an actual Kronos, not
    just this app's own reader. Deliberately minimal, matching this project's "build
    for a concrete need, not speculatively" rule:
    - `PcgFile::save(path, error)` -- writes the retained `data_` buffer straight to
      `path`, verbatim, no serialization step of its own. This is trivial specifically
      *because* every edit already lands directly in `data_` the moment it happens
      (`copyProgramFrom()`, `putSongRecordBytes()`) -- there's no separate in-memory
      model that would need re-flattening into file bytes first.
    - `EditorBridge::saveFileAs(datasetId, path)` -- the bridge counterpart, bound in
      `main.cpp`. No Save dialog UI yet (no native Save panel, no dirty-tracking, no
      keyboard shortcut) -- explicitly deferred until the write path is actually proven
      against real hardware; building a polished Save button before knowing whether the
      bytes it produces are even acceptable to a real Kronos would be solving the wrong
      problem first.
    - `tests/pcg_file_test.cpp` gained `testSaveRoundTrip()` -- save() then load() the
      result, confirm Set List count/name/Comment and Program count all match the
      pre-save state. Verified via this project's usual deliberate-break-then-restore
      (temporarily require one extra Set List post-round-trip, confirmed the check
      actually fails, restored).
    - **Two ways to drive a batch of test edits, both explicitly built to exercise the
      REAL production write path, not a parallel reimplementation** -- the whole point
      of this exercise is validating that PcgFile/EditorBridge/the JS codecs are
      correct, which a from-scratch script would only prove about itself:
      - `tools/generate_setlist_test_matrix.js` -- a devtools-console script (pasted
        into the real running app's WebView inspector, `enableDebugMode` already on in
        `main.cpp`) that drives `getSongRecordBytes`/`putSongRecordBytes`/`saveFileAs`
        plus the real `setlist-comment.js`/`setlist-slot-params.js` codecs via a cached
        dynamic `import()`, same technique `pane.js` already uses.
      - `tools/generate_setlist_test_matrix.cpp` -- a second, standalone CLI executable
        (new CMake target, same minimal dependency set as `pcg_file_test`: only
        `PcgFile.cpp`/`ProgramDecoder.cpp`/`CombiDecoder.cpp`, no CHOC/WebView) that
        takes one argument (an input file path) and writes `<name>-test<ext>` next to
        it -- faster to actually run (no need to launch the GUI app first). Its
        Comment/Font-size/Volume ENCODING is necessarily a third expression of the same
        confirmed byte layout (`PcgFile.cpp`'s masks are private to that translation
        unit by design, and this tool has no WebView to run the JS codecs in) -- kept
        deliberately byte-for-byte mirroring the JS codecs, with an explicit comment
        flagging that if the confirmed encoding for these fields ever changes, this
        needs to change with it.
    - Both generate the same fixed matrix into one Set List's slots 010-029 (source
      entry at slot 000 -- these constants are edit-in-place if a different setlist/slot
      layout is ever needed): slots 10-14 vary Font size only (XS/S/M/L/XL, ascending),
      15-19 vary Volume only (0/1/10/100/127), 20-24 vary both together (the same 5
      pairings combined) -- each slot's Comment states exactly which value(s) it's
      testing, so the result is legible directly on the Kronos's own screen without
      cross-referencing anything.
    - **Group 4 (slots 25-29, ADDED 2026-08-06)**: a word-wrap probe, prompted directly
      by `frontend/readme-screen.txt` -- an untracked file with specific, confident-
      sounding claims about the Kronos's screen resolution (800x600) and rendering font
      (Helvetica-family), with zero citation for either and a resolution that doesn't
      match what's commonly documented for the Kronos's actual TouchView display
      (800x480). Treated as exactly what this project's whole methodology exists to
      reject -- a plausible-looking guess -- and answered the same way every other
      confirmed byte offset in this project has been: check it for real, don't debate
      it. All 5 slots carry the SAME Comment (`"01 02 03 ... 80"`, sequential 2-digit
      tokens, only Font size varies) -- unambiguous to read off the hardware screen and
      report back exactly where each size wraps ("line 1 ends at 09, line 2 at 19"),
      and directly comparable across sizes since the text itself never changes.
    - Verified end to end (not just "it compiles"): ran the CLI tool against a real
      minimal KORG-magic file, then independently re-decoded the output with a fresh
      Python script (not reusing any of this project's own code) -- confirmed all 20
      test slots' Font size/Volume/Comment bytes exactly match what was requested, and
      that the source slot and every other untouched slot in the file were unaffected.
    - **CONFIRMED on real hardware, 2026-08-06**: the generated file loaded onto a real
      Kronos with no issues at all -- meaningful beyond just this test, since it's the
      first real evidence that `PcgFile::save()`'s naive verbatim `data_` dump is
      actually accepted by the hardware, not just by this app's own reader. (Only
      tested so far against a minimal SDB1/SBK1-only file, not a full real backup with
      its original PRG1/CMB1/etc. content intact -- worth confirming that case too
      before trusting this broadly, see App/UI Blind Spot #9.) Every slot 010-024 read back
      exactly as written. Group 4's wrap points, read directly off the screen (each
      line's last token number, project owner's own report, one typo corrected in a
      follow-up): every Font size wraps at a perfectly constant tokens-per-line count,
      no exceptions across any line --
        XS=40, S=35, M=30, L=19, XL=8 (tokens of the probe's `"NN "` shape, 3 chars
        each, per line).
      Notably non-linear in a structured way: XS->S->M step by exactly -5 each time,
      then M->L->XL step by exactly -11 each time -- consistent with real integer
      pixel-width quantization (line pixel width / per-character pixel width, floored)
      rather than a simple linear formula, which is exactly the kind of texture real
      hardware measurements produce and a fabricated guess (see `readme-screen.txt`
      above) would not. This single-token-shape result doesn't by itself prove general
      proportional-font behavior (a real sentence's varying word lengths could still
      wrap differently) or reveal the actual screen resolution/font -- both remain
      unconfirmed; a longer single unbreakable "word" per size would be the natural next
      probe if that's ever needed for an in-app wrap-preview feature.
  - **Color names/hex CORRECTED against real hardware, 2026-08-06** -- both the
    biggest and most useful result from this whole test-matrix exercise so far. Added
    Group 5 (slots 030-045, `tools/generate_setlist_test_matrix.{js,cpp}`) writing one
    real Kronos color per slot 1-16, Comment stating which. Real-hardware result: the
    byte encoding itself was already correct (color N reliably showed as the Nth entry
    in the Kronos's own color list), but this project's working name list --
    `"Standard/Blue/Ivy/Gold/Rose/Azure/Red/Orange/Yellow/Green/Cyan/Purple/Magenta/
    Brown/Black/White"`, an unconfirmed guess -- was substantially wrong, in both name
    AND order. The real palette is Korg's own curated, muted set, not generic named
    colors at all (no Red/Green/Blue/Black/White exist as such):
      1=Default, 2=Charcoal, 3=Brick, 4=Burgundy, 5=Ivy, 6=Olive, 7=Gold, 8=Cacao,
      9=Indigo, 10=Navy, 11=Rose, 12=Lavender, 13=Azure, 14=Denim, 15=Silver, 16=Slate
    -- with hex values the project owner read directly off the device (`#494c55`,
    `#282b31`, `#af4350`, `#661b27`, `#929a33`, `#233519`, `#aa8c3e`, `#723d3f`,
    `#3759bf`, `#0410ab`, `#9478c7`, `#745ad2`, `#5588c2`, `#385f9c`, `#546180`,
    `#2a3149`, respectively) -- not pixel-sampled, but close enough to use directly per
    explicit instruction ("treat as proposal," not substituted for a "usual" hex for a
    similarly-named CSS color, since the whole point is showing what THIS hardware
    actually renders). Full table now in `docs/README.md`/`docs/content/format/
    index.md` §4.5, the canonical confirmed-format record.
    - **Open question, explicitly flagged by the project owner, not yet investigated**:
      whether this palette (names and/or hex) is identical across every Kronos
      hardware variant/revision, or whether it differs by model (e.g. an original unit
      vs. a limited/"silver edition" unit) -- confirmed so far only on the one unit
      this project has access to. No way to resolve this without testing a second,
      different unit (or finding it in Korg's own documentation) -- noted rather than
      guessed at either way.
    - `frontend/pane.js`'s `SETLIST_COLOR_NAMES`/`SETLIST_COLOR_HEX` updated to the
      confirmed real values (replacing the guess), kept as the literal hardware value
      -- unmodified, not re-brightened -- so it stays a trustworthy reference. A new
      `brightenHex()` helper applies a purely cosmetic ~1.3x per-channel brightening
      at the one point these values actually get rendered (`setlistColorHex()`, used
      by the "#" cell background and the Color editor's 16 buttons) -- per explicit
      request for more on-screen legibility, without letting that cosmetic choice
      contaminate the confirmed-value record itself. `setlist-slot-params.test.html`'s
      demo palette and both test-matrix tools' color-name labels updated to match.
    - Verified: full rebuild + `ctest` green; re-ran the CLI tool against a fresh
      minimal file and independently re-decoded the output (same Python cross-check
      approach as every other group) -- all 16 Group 5 slots' Color bytes and Comment
      labels match exactly, source slot and neighboring groups' slots unaffected.
  - **Comment editor: live Font-size wrap preview, CONFIRMED against real hardware
    2026-08-07** -- puts the Group 4 word-wrap data (tokens/line per Font size) to
    direct use in the UI, not just as a recorded fact. `pane.js`'s Comment textarea
    now scales its own `font-size` to match whichever Font size is selected (live,
    before Apply, same as the pending-state pattern the rest of that section already
    uses), so what the textarea shows approximates what the real device would show.
    - `commentEditorFontSizePx(fontSize, containerWidthPx)`: the confirmed tokens/line
      ratios (XS=40, S=35, M=30, L=19, XL=8) expressed as a font-size scale factor
      relative to S (13px, the byte encoding's own true baseline) -- a RATIO, not an
      absolute pixels-per-line target, since this pane's width is user-resizable
      (unlike the Kronos's fixed physical screen) and no single "characters per line"
      could be correct at every window size. The ratio itself stays correct at any
      width; CSS text reflow handles the actual wrap for whatever width is currently
      available.
    - Width-responsive on top of that: the 13px-at-S baseline was specifically
      confirmed correct at a ~600px textarea width (`COMMENT_EDITOR_REFERENCE_WIDTH_PX`),
      so `commentEditorFontSizePx()` also scales by `currentWidth / 600` -- resizing
      the main window keeps the preview calibrated instead of freezing at whatever
      width happened to be current when a slot's editor was opened. Recomputed via a
      `ResizeObserver` -- deliberately watching the row's flex CONTAINER, not the
      textarea itself, since observing the textarea directly would create a feedback
      loop (changing its own font-size changes its own height, which would
      immediately re-trigger the same observer).
    - Font changed from the previous monospace stack to `Helvetica, Arial, sans-serif`
      -- a monospace preview would wrap real prose at visually wrong positions
      relative to the real device even with the right font-SIZE ratio applied, since
      every character would take equal width here but the Kronos's own rendering
      (like most real UIs) is proportional-width. Still an unconfirmed guess at the
      exact real font (see `frontend/readme-screen.txt`'s own unverified claims), just
      a more realistic approximation than fixed-width.
    - Incidental bug fix while in here: `autoSizeCommentEditor()`'s "never shrink
      below 10 rows" floor used to be measured ONCE (via a `requestAnimationFrame`
      callback) and cached in `textarea.minHeightPx` -- correct at the time Font size
      was still fixed, but stale the moment Font size became switchable (10 rows at
      XL is much taller than 10 rows at XS, and the cached floor wouldn't know that).
      Fixed by re-deriving the floor fresh on every call instead: resetting
      `style.height` to `"auto"` first falls back to the `<textarea rows=10>`
      attribute's own intrinsic sizing, which already correctly reflects whatever
      font-size is currently applied -- no cached value needed at all, and the old
      `requestAnimationFrame`/`minHeightPx` machinery was removed entirely.
    - `frontend/mock_bridge.js` gained a real test paragraph (`MOCK_WRAP_TEST_COMMENT`,
      the project owner's own real Set List comment text) planted on Setlist 000 /
      Song 000 -- that slot was otherwise blank in every mock dataset (index 0 has no
      entry in `mockSongsByList`, deliberately, so it doubles as an always-empty
      example elsewhere) -- so the live preview can be exercised in mock/browser mode
      without the real native app.
    - **CONFIRMED against real hardware**: at a Comment textarea width of ~600px, the
      project owner reported the preview renders "nearly identical" to the same text
      on a real Kronos. First real validation that a UI feature built directly from
      this project's own confirmed hardware measurements (not a fabricated guess like
      `readme-screen.txt`) actually looks right side by side with the real device.
    - **Dev-environment note, not a code bug**: mock-mode testing hit stale-cache
      confusion in Chrome twice this session (a change appearing to not apply at all)
      -- both times resolved by testing in Firefox or an incognito window instead.
      Python's `http.server` (used for the no-native-build dev loop) sends no
      `Cache-Control` headers at all, so a plain reload isn't reliable; worth
      defaulting to a private/incognito window (guaranteed empty cache) when a
      frontend-only change seems to not be taking effect, before assuming it's a
      real bug.
  - **"Internals" pane -- read-only bank/chunk diagnostics, BUILT 2026-08-07**: a
    5th per-pane category (alongside Setlist/Programs/Combis/Duplicates),
    prompted by a real concern -- the project owner can apparently choose which
    data gets included when saving a backup from a real Kronos, so a loaded
    dataset might genuinely be missing whole banks, with nothing in the existing
    UI to reveal that (the Programs/Combis tables would just look thinner, with
    no way to tell "fewer patches exist" from "a whole bank is gone"). Phase 1
    only -- explicitly scoped down from also letting a user INITIALIZE a missing
    bank/patch with default data, which needs its own dedicated work first (see
    "Deferred" below).
    - **A significant finding surfaced while building this, not before**: bank
      "index" throughout this ENTIRE codebase turns out to be nothing more than
      file-order position among however many PRG1/CBK1 sub-bank chunks were
      found -- not a confirmed bank identity. See Format Blind Spot #9 for the
      full explanation; this is a real gap in EVERY feature that labels a bank
      (Programs/Combis tables, Timbre cross-referencing, Program copy), not
      something specific to this new pane -- the Internals pane is just the
      first place that had to be honest about it in the UI itself, rather than
      silently assuming position-equals-identity like everything before it.
    - Backend: `PcgFile::topLevelChunkTags()` (a new, simple non-recursive walk
      of PCG1's immediate children, reusing the existing `readChunk()` helper --
      this project never previously needed to ask "which top-level chunks exist
      at all," only "where's the ONE I already know how to parse"),
      `programBankInfo()`/`combiBankInfo()` (richer siblings of
      `programBankTypes()`, adding record count/stride, derived from the same
      already-retained `programBankLocations_`/`combiBankLocations_` -- no new
      parsing). All three carry doc comments spelling out the file-order-vs-
      identity caveat directly, not just in STATE.md.
    - Bridge: `EditorBridge::getDatasetInternals(datasetId)` bundles all three
      into one response, bound in `main.cpp`.
    - Frontend: new `frontend/internals.js` (`createInternalsPanel()`), a peer
      content renderer to `library.js`/`pane.js`'s `createSetlistPanel()` --
      same "read datasetId via a getter, own no dataset-select" contract as
      both. Loaded AFTER `pane.js` in `index.html` specifically so it can
      reference `PROGRAM_BANK_NAMES`/`COMBI_BANK_NAMES`/`NO_DATASET_MESSAGE`
      directly (classic `<script>` tags share one top-level `let`/`const`
      scope -- the same thing `app.js` already relies on to call `pane.js`'s
      `kronosNumber()`/`formatBankNumber()` with no import). First built as a
      flat pair of static tables; reshaped the same day after the project
      owner pointed out it wasn't following this project's own component-
      reuse architecture (Setlist/library.js already establish an Entry-row +
      `.editor-row` expand/collapse shape). Now: one Entry row per Topic
      ("Top-level chunks" / "Program banks (PRG1)" / "Combi banks (CMB1)"),
      each with a one-line summary ("N of M found"); clicking a topic toggles
      an `.editor-row` directly below it (several topics can be open at
      once, the same "independently toggleable" model a Setlist row's own
      Color/Comment/Volume sections use) holding that topic's detail --
      chunk badges (struck-through if missing), or (Program/Combi banks,
      reshaped again the same day, see below) a bank button grid. Each
      topic's detail is wrapped the same way a multi-section accordion
      would be, so a second section (e.g. an "Initialize bank" action once
      Phase 1.5 has real ground truth) can be added to a topic later
      without restructuring. The file-order caveat is still shown directly
      in the pane, and the "N of 20/14 expected banks found" summary still
      deliberately stops short of naming which specific bank(s) are
      missing (see the finding above).
    - **Bank detail reshaped a second time, same day**: from a table (name/
      Present-or-Missing/type/record-count columns) to the exact same
      bank-filter-button grid Programs/Combis already use
      (`library.js`'s `renderBankFilterRow()`: `.bank-filter-row` CSS
      grid, `.button.is-small.bank-filter-button`, "Bank (Engine)" caption
      when an engine type is known) -- reusing that look wholesale rather
      than a bespoke table, per direct request. Semantics differ from the
      real filter buttons on purpose, since this isn't a filter: **Present
      = deactivated** (`disabled`, plain -- nothing to do, the bank
      already has data) vs **Missing = enabled** (`is-warning`, a real
      clickable button) as a preview of a future "click to initialize this
      bank" action -- NOT YET implemented (Phase 1.5, still blocked on
      real Init-Program bytes), so today's click just calls the app's
      existing `showToast()` ("Initializing ... isn't built yet -- see
      STATE.md") rather than doing nothing silently or pretending to work.
      Buttons are grouped into 4 rows via `internals.js`'s new
      `bankNameRows()` (a small regex split, not new bridge/backend data):
      I-* (INT letter banks), the lone G(d) bank, U-* (single-letter USER
      banks), U-** (double-letter USER banks) -- a row that's empty for a
      given category (Combis have no G(d), no double-letter USER banks,
      see `docs/README.md` §5.1/§5.2) is dropped rather than shown blank.
      Record counts/columns dropped entirely as part of the cleanup --
      the caption already carries what mattered (name + engine). Removed
      the now-dead `.internals-status-present`/`.internals-status-missing`
      CSS this replaced; no other new CSS needed beyond one thin
      `.internals-bank-groups` spacing rule, everything else reuses
      `.bank-filter-row`/`.bank-filter-button`/Bulma's `.is-warning` as-is.
    - `frontend/mock_bridge.js` gained a fake `getDatasetInternals` returning
      only 2 of 20 Program banks / 2 of 14 Combi banks and a partial
      top-level-chunk list on purpose, so the "N of M found" shortfall
      messaging has something real to exercise in mock mode too.
    - Verified: `pcg_file_test.cpp` extended (`topLevelChunkTags()`'s exact file
      order, `programBankInfo()`/`combiBankInfo()`'s record counts per the
      synthetic fixture), deliberately broken then restored per this project's
      standard practice; full app + test target build clean; every touched JS
      file `node --check`ed. Both same-day reshapes (Entry-row, then the
      bank-button-grid) re-verified all of the above (backend untouched by
      either) plus a CSS brace-balance check and a `curl` confirmation
      against the running static dev server that it was actually serving
      the new `internals.js`/`style.css`.
    - **Deferred, explicitly out of scope this round** (per direct agreement):
      initializing a missing bank/patch with default data. Writing a default
      patch into an EXISTING bank's already-present-but-unused slot is a
      same-class operation to `copyProgramFrom()` (a fixed-size in-place
      overwrite) and could follow once real "Init Program" byte data is pulled
      from the project owner's own Kronos, the same ground-truth-first approach
      as everything else this session -- not attempted yet since that reference
      data doesn't exist in this project yet. Creating an ENTIRELY MISSING bank
      (a new chunk that doesn't exist in the file at all) is a different, much
      riskier class of operation -- it would need to grow the file and update
      chunk-size fields up the whole hierarchy, and directly collides with
      several still-unconfirmed structural facts (the `used`/count header
      field's real meaning, the unexplained 4-byte chunk prefix, and the
      file-header checksum flag) -- explicitly agreed to treat as its own later,
      dedicated research phase, not bundled into this one.
  - **Combi-usage counting extended from 4 to 8 confirmed banks, 2026-08-08**:
    prompted by a direct question -- "why only INT-A..D, we have all banks
    identified" -- while explaining why Duplicates showed "n/a" for Combi
    references outside that range (blind spot #18 above). The two "identified"
    senses turned out to be different: bank *names* (file-order index ->
    "USER-D") are fully identified for all 20/14 banks (§5.2/§5.1); a Combi
    Timbre's own *raw bank code* -- a completely separate number space -- is
    independently confirmed for only 8 individual banks (docs/README.md §6.2:
    INT-A..D = 0..3, plus USER-A=17/USER-D=20/USER-F=22/USER-AA=24). Checking
    the code turned up a real, fixable gap: `timbreBankName()` already knew
    all 8 codes, but `isConfirmedTimbreProgramBank()` only covered 4 (INT-A..D,
    where the file-order index and raw code happen to coincide) -- the other 4
    confirmed codes existed but were never wired into the Combi-usage-counting
    path at all.
    - `src/kronos/PcgFile.cpp`: replaced the three separate, easily-
      desynced encodings of this data (a switch in `timbreBankName()`, a
      range check in `isConfirmedTimbreProgramBank()`, and two ad hoc raw-
      code/file-order-index conflations in `combiUsagesForProgram()`/
      `combiUsageCounts()`) with one shared table, `kConfirmedTimbreBanks`
      (8 `{programBankIndex, rawBankCode, name}` rows), plus two small
      translation helpers (`confirmedTimbreCodeForProgramBank()`/
      `programBankForConfirmedTimbreCode()`, internal linkage, not in the
      header -- nothing outside this file needs the raw translation itself).
      `combiUsagesForProgram(bank, number)` now translates the file-order
      `bank` to its confirmed raw code before comparing against
      `TimbreRef::rawBankCode`, instead of assuming they're the same
      number (only true for INT-A..D); `combiUsageCounts()` translates the
      other direction. `isConfirmedTimbreProgramBank()`'s public signature/
      semantics are unchanged, so `EditorBridge.cpp` and the frontend
      needed no changes on the backend-boundary side.
    - `frontend/library.js`: found the *same* raw-code/file-order-index
      conflation independently re-implemented on the frontend, in
      `formatTimbreRef()` (the expanded Combi row's per-Timbre engine-
      type/Program-name lookup) -- its own `isConfirmedTimbreProgramBank()`
      mirror was a plain `bank <= 3` check applied directly to
      `t.rawBankCode`, and `getProgramBankType(t.rawBankCode)`/
      `programs.find(p => p.bank === t.rawBankCode ...)` both compared a
      raw Timbre code directly against file-order Program bank data. Fixed
      the same way as the backend: a mirrored `CONFIRMED_TIMBRE_BANKS`
      table plus `programBankForConfirmedTimbreCode()`, used throughout
      `formatTimbreRef()`. Every "INT-A..D so far" tooltip/note string in
      this file (Programs table's #CMB `n/a` tooltip, the Program usage
      panel's Combi-unavailable note, the expanded Combi row's own note,
      the new Duplicates button comment) updated to say "8 individually-
      verified banks (INT-A..D, USER-A/D/F/AA)" instead.
    - Verified: extended `tests/pcg_file_test.cpp`'s synthetic CBK1 fixture
      with a second Timbre (raw code 20 = USER-D, file-order index 11 --
      deliberately one of the 4 newly-wired banks, not one of the original
      INT-A..D range, so the test actually exercises the translation
      rather than a case where it's a no-op) plus new assertions:
      `isConfirmedTimbreProgramBank(11)` true, `(4)` (INT-E, unconfirmed)
      false, `combiUsagesForProgram(11, 7)` finds the synthetic reference,
      `combiUsagesForProgram(4, 7)` returns nothing rather than a guess,
      `combiUsageCounts()[11][7] == 1`. Deliberately broken (expected count
      2 instead of 1) then restored, confirming the test actually catches a
      real regression; full app + `pcg_file_test` build clean.
  - **Chunk header fixed to its real 12-byte shape, 2026-08-08 -- resolves
    this project's oldest open question, and the PRG1/CMB1/GLB1
    Internals-pane bug from the same day**: prompted by the project owner
    adding a large new folder of official Korg SysEx parameter
    documentation (`docs/external/KORG/`) and asking to cross-reference it
    against this project's own findings. `SetList.txt`'s per-field byte
    offsets, once compared precisely (a hand-arithmetic attempt got this
    wrong twice before switching to an actual script -- worth remembering:
    verify offset math by running it, not by reasoning through it), showed
    a *consistent* +4 discrepancy against every one of this project's own
    confirmed SBK1 field offsets. Separately,
    `docs/external/Synthify-Kronos-PCG-File-Structures.xlsx` -- already in
    this project's references, just not previously read for this detail --
    turned out to directly state the answer: "A Chunk has a header
    consisting of three 4-byte sized objects... TAG1... size... dwX...
    Data." This project's own model had the extra 4-byte field on the
    *wrong side* of the tag: not an ambiguous prefix sometimes appearing
    *before* the tag (the old `readChunk()`'s "try position 0, then
    position+4" logic), but a fixed, unambiguous third header word
    (`dwX`, meaning still unknown) always *after* `size` and *before*
    content. Every chunk's header is 12 bytes, full stop, no ambiguity.
    - `src/kronos/PcgFile.cpp`: `readChunk()` rewritten around the real,
      unambiguous structure -- tag always at `pos`, `contentStart` always
      `pos+12` (was `p+8`, missing `dwX`), the old dual-position trial
      loop removed entirely. `collectChunks()`'s and `topLevelChunkTags()`'s
      own loop guards (`pos+8 <= end`) updated to `pos+12` to match.
    - **Same root cause as the PRG1/CMB1/GLB1 Internals-pane bug reported
      this session**: a `contentStart` computed 4 bytes short silently
      self-corrected often enough in a *deep, unscoped* recursive search
      (finding `MBK1`/`PBK1` anywhere in the file, regardless of exact
      boundaries) that it went unnoticed, but a *strict* top-level walk
      (`topLevelChunkTags()`) has zero tolerance for drift -- one short
      chunk desyncs every sibling after it. This is why Program/Combi bank
      data always displayed correctly while the Internals pane's chunk
      badges did not.
    - `tests/pcg_file_test.cpp`: **the fixture itself was part of the
      problem** -- it built a flat sibling list (`SDB1`, `SBK1`, `PBK1`,
      ... all top-level, no nesting at all), which is not how a real file
      is shaped and never exercised the bug. Reshaped to the real
      hierarchy (`PCG1 > SLS1 > (SDB1, SBK1)`, `PCG1 > PRG1 > (PBK1,
      MBK1)`, `PCG1 > CMB1 > (CBK1)`, with a `DIV1` sibling first) --
      `appendChunk()` also gained the real `dwX` field (previously an
      8-byte tag+size-only header). `topLevelChunkTags()`'s own expected
      value updated from the old flat 5-tag list to the real 4 top-level
      tags (`DIV1`, `SLS1`, `PRG1`, `CMB1`) -- SDB1/SBK1/PBK1/MBK1/CBK1 are
      correctly nested now, not top-level.
    - **Verified two ways, not just "tests pass"**: (1) the reshaped
      fixture, decoded through the *old* buggy 8-byte-header math (a
      temporary revert), doesn't just fail one assertion -- it fails to
      load *at all* ("No SDB1 chunk found"), since the nested search never
      finds SDB1 inside SLS1's now-misaligned bounds. Confirms this was a
      real, load-bearing bug, not a cosmetic offset difference, and that
      the new fixture is a genuine regression test for it, not just a
      differently-shaped one. (2) The project owner's own "child sizes sum
      to the parent" description of the format was verified structurally:
      each wrapping chunk's declared `size` in the fixture is
      *constructed* as the exact byte-length of its children (via nested
      `appendChunk()` calls building up `sls1Content`/`prg1Content`/
      `cmb1Content` before wrapping each in its own chunk), and the whole
      file round-trips correctly end to end -- proving the parser
      correctly relies on that invariant, not just that the invariant is
      plausible.
    - Verified: deliberate-break-then-restore on the reshaped fixture
      (above); full `cmake --build build` (all three targets) clean;
      `ctest` clean.
  - **SECOND bug found the same day, immediately after attempting to
      commit the above**: the project owner interrupted a `commit and
      push` request -- "the app enters an infinity loop reading
      setlist_test_2.PCG" (a real 36MB file, located just outside the repo,
      first real-file access this project has had in this environment).
      This turned out to be exactly the right call: it caught a second,
      independent, more consequential bug the synthetic-only test suite
      could never have caught, because the synthetic fixture encoded the
      *same wrong assumption* on both the write and read side, so it could
      never disagree with itself.
    - **Root cause**: SDB1/SBK1/PBK1/MBK1/CBK1's own record-array header
      (the "count/numRecords/bytesPerRecord" 3-field, 12-byte shape this
      project had documented since early on) never actually existed as a
      3-field header -- it's 2 fields, 8 bytes (`numRecords`,
      `bytesPerRecord`), confirmed directly against the real 36MB file: at
      the corrected chunk-content boundary, SDB1's first 8 bytes read
      128/3612 (exactly the real numSetlists/bytesPerSetlist), and the
      real Set List name "Preload Set List" begins exactly 8 bytes in, not
      12. The old, wrong 3-field reading had been silently
      **canceling out** against the OTHER bug (the chunk-header fix above)
      the whole time: reading 4 bytes too early at the chunk level, then
      discarding an extra bogus 4-byte field at the record level, landed
      on the exact same real absolute byte position either way -- which is
      *why* real Set List names, Program names, and everything else this
      project had already verified against real data kept working despite
      neither individual assumption being correct. Fixing only the
      chunk-level bug broke that accidental cancellation and exposed this
      one. Confirmed via a battery of hand-written diagnostic probes
      against all 5 real `.PCG` files available locally (not committed,
      `.gitignore`'d, built ad hoc with `clang++` per this project's
      standard practice) -- after this fix: `programBankInfo()`=20 banks,
      `combiBankInfo()`=14 banks, `setlists()`=128, `programs()`=2,560,
      `combis()`=1,792, all exactly matching real physical maximums (before
      the fix: 4 banks, 6 banks, 0 setlists, 19,840/46,860 -- garbage,
      inflated by the same record-boundary corruption `collectChunks()`'s
      recursive-into-everything search was quietly absorbing). Load time
      for the 36MB file: ~3 seconds, not infinite -- the reported "infinite
      loop" was this corrupted, ever-growing false-positive chunk search,
      not a true non-terminating loop.
    - `topLevelChunkTags()` needed one more, separate fix on top: `PCG1`
      itself is a real chunk starting at byte 16 (its own declared size
      exactly spans the rest of the file, confirmed against real data),
      not implicitly consumed by the 16-byte file header as this project
      had assumed without ever checking -- `topLevelChunkTags()` now reads
      `PCG1` first and returns *its* children.
    - `src/kronos/PcgFile.cpp`: all four record-array header readers
      (SDB1, SBK1, the PBK1/MBK1 program-bank loop, CBK1) changed from
      reading a discarded field + two more at `contentStart+4`/`+8` (with
      `recordsStart`/`setlistsStart` = `contentStart+12`) to reading two
      fields directly at `contentStart+0`/`+4` (`recordsStart`/
      `setlistsStart` = `contentStart+8`). A consistent, still-unexplained
      4 bytes are left over between the last record and each chunk's own
      declared end in every case checked -- flagged, not guessed at.
    - `tests/pcg_file_test.cpp`: every synthetic bank/setlist header
      (`sdb1`, `sbk1`, `pbk1BankA`, `pbk1BankB`, `cbk1BankA`) had its
      bogus leading `pushU32BE` removed to match; `buildSyntheticPcgFile()`
      also gained a real `PCG1` wrapper around everything (previously
      `DIV1` sat directly at byte 16, which is not what a real file does).
      Deliberately broken (a wrong offset) then restored, confirming the
      test suite actually catches this class of bug now.
    - **Two more fixes landed the same round, from the project owner's own
      direct byte-level walkthrough of `SetList.txt`'s bit table** (not
      more cross-referencing guesswork -- explicit confirmation, field by
      field): (1) SBK1's Performance Type (byte +12) is genuinely 2 bits
      (`kSbkTypeMask = 0x03`), not the 1 bit this project originally
      decoded -- `isProgram` is now `(typeColor & 0x03) == 1`, correct for
      Program/Combi either way (bit 0 alone already distinguished those
      two) and no longer silently misreads the unused value 3 as Program;
      Song (value 2) still isn't separately represented anywhere in the
      app (nothing needs it yet), but the *read* is now correct rather
      than accidentally-right. (2) Comment is confirmed **512 bytes**, not
      524 (`kSbkRecordSize - 18`, this project's original assumption) --
      fixed in both `PcgFile.cpp`'s `readComment()`/`kSbkCommentMaxLength`
      and, critically, `frontend/components/kronos/setlist-comment.js`'s
      encoder, which previously both allowed writing up to 523 characters
      *and* zero-filled all the way to the record's own end (542) on every
      edit -- both of which would have clobbered the record's trailing 12
      bytes (of genuinely unknown purpose) on a sufficiently long comment.
      This was flagged as a real write-corruption risk earlier the same
      day and deliberately left unfixed pending exactly this kind of
      direct confirmation, per this project's standing rule.
    - `tests/pcg_file_test.cpp`'s synthetic fixture also needed a related
      fix: `garbageBit1`, a parameter that deliberately poked byte +12's
      bit 1 to prove Color-decoding correctly ignores bits it doesn't own,
      no longer makes sense now that bit 1 is a real part of Type --
      removed (every bit of that byte is now owned by something real, so
      there's nothing left to garbage-test there). Deliberately broken
      (wrong Type comparison) then restored to confirm the test still
      catches a real regression.
    - `frontend/components/kronos/setlist-comment.test.js`: one assertion
      ("shortening the comment zero-fills the rest of the record") updated
      to check only through the real 512-byte comment boundary, not the
      full 542-byte record -- the trailing 12 bytes are deliberately left
      untouched now, not zeroed.
    - Verified end to end: full `cmake --build build` clean, `ctest`
      clean, the headless `setlist-comment.test.js` clean, and a final
      re-run of the ad hoc real-file probes against all 5 locally-available
      `.PCG` files (36MB and 9.3MB alike) confirming correct, fast
      (`<3.1s` for the 36MB file), sane results throughout.
    - **Explicitly deferred, per direct agreement**: now that raw-byte
      editing (Setlist Color/Volume/Comment, Program copy) is on solid
      ground again, reordering/swapping entries -- Setlist slots first,
      later Programs/Combis -- looks straightforward as a *fixed-size,
      in-place* operation (swap two records' raw bytes, update whichever
      reference bytes point at them), no file growth involved. Deliberately
      not started: the explicit agreement is to keep proving out "edit what
      we already have" (this round's fixes included) before taking on
      anything more complex, matching this project's existing "small
      iterations, no guessing" discipline rather than a scope change.
  - **Setlist reorder/copy-over + multi-select groundwork (2026-08-08, built)**:
    the "reordering/swapping entries" work flagged as deliberately deferred just
    above is now built, following an explicit RFC (agreed in full): dropping one
    Setlist row directly ON another is "copy over" (target becomes an exact copy
    of source -- name + params -- source unchanged, a genuine behavior CHANGE
    from the old swap-based `moveEntry()`); dropping BETWEEN two rows (or before
    the first / after the last) is "insert with shift" -- a pure rotation of the
    same 128 slots, safe by construction since nothing is added or removed.
    - `src/kronos/PcgFile.h`/`.cpp`: new `nameRecordBytes()`/`putNameRecordBytes()`
      (the 28-byte SDB1 name record -- confirmed to live in a completely separate
      chunk/stride from a slot's SBK1 params, so any relocate/copy must move both
      together or the result mismatches a slot's displayed name against its
      actual content) and `reorderSong()` (relocates one slot's name AND params
      together within one Set List, shifting the intervening range by one -- one
      native call, not N bridge round-trips, matching this project's two-tier
      data-flow model for bulk operations). `moveEntry()` (the old same-Setlist
      swap, in-memory-struct-only, predating the real byte-level write path) is
      deleted, fully superseded.
    - `src/bridge/EditorBridge.h`/`.cpp`, `src/main.cpp`: `getNameRecordBytes()`/
      `putNameRecordBytes()`/`reorderSongEntry()` bound the same way as the
      existing Song-record pair; `copyEntry()` kept, now documented as cross-
      Set-List-only (same-Set-List dragging no longer uses it).
    - `frontend/pane.js`: `dropZoneForEvent()` reads a row's cursor Y-position
      (top/bottom 30% = insert before/after, middle = copy over) and drag
      handlers toggle `.drop-target` (the "copy over" full-row highlight,
      `background`/`outline` in `frontend/style.css`) for "on".
    - **Bug found during manual testing (2026-08-08), same day this landed**:
      the insert before/after gesture's visual feedback never actually
      rendered -- only "copy over" did. Root cause: the insert indicator was
      originally a `box-shadow` on the target `<tr>` itself
      (`.drop-target-before`/`.drop-target-after`), and Bulma's `.table` sets
      `border-collapse: collapse`, under which no current browser paints a
      `box-shadow` on a table row at all -- a real table-rendering
      limitation, not a specificity or z-index bug (confirmed by the "on"
      gesture working fine, since `background`/`outline` don't have this
      limitation). Fixed by replacing the `<tr>` box-shadow entirely with one
      floating `<div class="drop-indicator">` per Setlist panel, absolutely
      positioned against `.entries-scroll` (now `position: relative`) and
      moved via `showDropIndicator(tr, zone)`/`hideDropIndicator()` to
      straddle the boundary above/below the current insert target -- scrolls
      naturally with the table since it's a sibling inside the same
      scrolling element, and sidesteps table-layout quirks entirely rather
      than fighting them. `.multi-selected` (added the same day, see below)
      had the identical latent bug -- its own box-shadow was moved from the
      `<tr>` onto `tr.multi-selected > td:first-child` instead, since
      box-shadow on a `<td>` *does* render correctly under border-collapse
      (the standard workaround for this class of bug).
    - Ctrl/Cmd+click toggles a row into a `multiSelected` Set independent of
      `openPanels` (which rows have an editor open) -- styled via a new
      `.multi-selected` class (a left-edge inset box-shadow using a new
      `--multiselect-accent` token, deliberately additive rather than
      fighting `.is-selected`'s background or `.drop-target`'s outline for
      the same CSS property, since a row can carry any combination of the
      three states at once). Per direct agreement, multi-select has no
      further action wired to it yet ("2.X no further action right now" in
      the RFC) -- purely visual groundwork for a future bulk action.
    - `frontend/app.js`: `onDropEntry()` rewritten to dispatch on `zone`/
      `sameList` -- insert uses the one native `reorderSongEntry()` call; copy-
      over reads+writes both the params and name records (`Promise.all()` pairs)
      since they're separate SBK1/SDB1 records; cross-dataset stays blocked
      (unchanged reasoning, see the function's own doc comment) and cross-
      Set-List-same-dataset stays on the older in-memory-only `copyEntry()` --
      true cross-Set-List insert would have to evict something from an already-
      full 128-slot destination to make room, a real data-loss question still
      deliberately not tackled.
    - `frontend/mock_bridge.js`: `moveEntry()` fake removed; `reorderSongEntry()`
      fake mirrors the real splice-and-reindex semantics; `getNameRecordBytes()`/
      `putNameRecordBytes()` fakes synthesize/parse a 28-byte buffer from a mock
      entry's `label` field (mirroring the existing `makeFakeSlotBytes()` pattern
      for the 542-byte params record).
    - Backend verified: full `cmake --build build` clean, `ctest` clean
      (`PcgFile.cpp`'s `reorderSong()`/name-record methods have their own
      deliberate-break-then-restore coverage in `tests/pcg_file_test.cpp`).
      Frontend verified: `node --check` on every touched file, CSS brace-balance
      checked, and confirmed working in the real app (2026-08-08, manual test
      against a real backup) -- copy-over and insert both write real bytes, as
      intended (see EditorBridge.h's own class doc comment for the one
      exception: cross-Set-List dragging still uses the older in-memory-only
      `copyEntry()`, and nothing is written to disk until an explicit
      `saveFileAs()` call).
  - **"Copy all to opposite" + swap-panes button (2026-08-08, built)**: further
    UI polish requested the same day, once the reorder/copy-over gestures above
    were confirmed working end to end.
    - `src/kronos/PcgFile.h`/`.cpp`: new `copySetlist(srcSetlistIndex,
      dstSetlistIndex)` -- overwrites every one of a destination Set List's 128
      slots (both name and params records) with a source Set List's, reusing
      `nameRecordBytes()`/`songRecordBytes()`/`putNameRecordBytes()`/
      `putSongRecordBytes()` internally (same pattern as `reorderSong()`), one
      native call rather than 256 bridge round-trips. Same-file only (both
      indices are Set Lists within the one already-open `PcgFile`); leaves the
      destination Set List's own name (`Setlist::name`) untouched, only the
      song slots move. `src/bridge/EditorBridge.h`/`.cpp`, `src/main.cpp`:
      `copySetlistEntries(datasetId, srcSetlistIndex, dstSetlistIndex)` bound
      the same way as the other Setlist bridge methods.
    - `tests/pcg_file_test.cpp`: the synthetic fixture gained a SECOND Set
      List ("Gig Setlist", one pre-existing song "Old Song") specifically so
      `copySetlist()`'s test can tell a real overwrite apart from a no-op --
      deliberately broken (skipped the params write) then restored, confirming
      the new test genuinely catches a regression, not just checking the happy
      path.
    - `frontend/pane.js`: the Setlist panel's "Showing ..." row (`.setlist-
      info-row`, `style.css`) gained a "Copy all to opposite" button, enabled
      only when this pane and the opposite pane share one dataset with two
      different Set Lists selected. Reading the OPPOSITE pane's current
      dataset/Set List needed a small addition: `datasets.js` gained
      `notifyPaneSelectionChanged()`/`onPaneSelectionChanged()`, a plain
      broadcast (deliberately no stored state of its own, unlike the datasets-
      list cache above it in the same file) that tells a pane WHEN to re-read
      its sibling's already-authoritative state (`getCurrentDatasetId()`, and
      a new `getCurrentSetlistIndex()` exposed the same way) -- fired whenever
      any pane's own dataset/Set List selection changes, whether or not that
      pane owns the button being recomputed.
    - `frontend/app.js`: `onCopySetlist(source, target)` (mirrors
      `onDropEntry`'s shape) calls the new bridge method and refreshes
      whichever pane(s) show the destination dataset. A new `swapPanes()`
      physically reorders the two `<section class="pane">` DOM elements
      inside `.panes` -- deliberately NOT a data/state swap, since a pane's
      `paneId` ("A"/"B") is only ever used as a label (status log prefixes,
      the cross-pane slot-edit lock), never to decide which side is which, so
      moving the element is sufficient.
    - `frontend/style.css`: the swap button is `position: absolute` against
      `.panes` (now `position: relative`), floating over the 1px seam between
      the two panes rather than being a real third flex item -- keeps both
      panes' widths exactly as Bulma's `.columns` grid already computes them.
    - `frontend/mock_bridge.js`: `copySetlistEntries()` fake added, same
      "overwrite dst's slots while keeping dst's own position/index" contract
      as the real bridge method.
  - **Drag-and-drop insert indicator bug found during the SAME manual test
    session (2026-08-08)**: copy-over (drop directly on a row) visibly
    worked; insert (drop between two rows) showed no feedback at all. Root
    cause: the insert indicator was a `box-shadow` on the target `<tr>`
    itself (`.drop-target-before`/`.drop-target-after`), and Bulma's
    `.table` sets `border-collapse: collapse` -- no current browser paints a
    `box-shadow` on a table row under `border-collapse` at all, a genuine
    table-rendering limitation, not a specificity or z-index bug (confirmed
    by copy-over working fine, since its `.drop-target` uses
    `background`/`outline` instead, neither of which has this limitation).
    Fixed by replacing the `<tr>` box-shadow entirely with one floating
    `<div class="drop-indicator">` per Setlist panel, absolutely positioned
    against `.entries-scroll` (now `position: relative`) and moved via
    `showDropIndicator(tr, zone)`/`hideDropIndicator()` (`frontend/pane.js`)
    to straddle the boundary above/below the current insert target --
    scrolls naturally with the table since it's a sibling inside the same
    scrolling element, sidestepping the table-layout limitation entirely
    rather than fighting it. The `.multi-selected` marker (added the same
    day) had the identical latent bug -- moved from the `<tr>` onto
    `tr.multi-selected > td:first-child` instead, since box-shadow on a
    `<td>` *does* render correctly under `border-collapse` (the standard
    workaround for this class of bug).
  - **Drag-and-drop code reuse assessed, not (yet) refactored (2026-08-08)**:
    asked whether the Setlist drag-and-drop code (`pane.js`) is shared with
    or reusable by Programs' own drag-and-drop (`library.js`, copy-a-Program-
    onto-another-slot). It isn't -- the two are independently hand-written,
    each with its own `dragstart`/`dragend`/`dragover`/`dragleave`/`drop`
    listener set, own `dataTransfer` JSON payload shape, and own accept/
    reject rules (Setlist's is genuinely more complex: 3 drop zones via
    `dropZoneForEvent()` plus the floating indicator above; Programs' is a
    single zone, engine-type-gated). A shared `frontend/dragdrop.js` helper
    extracting just the common listener-wiring boilerplate (JSON
    serialize/parse, `drop-target` class toggling, the `preventDefault`/
    `dropEffect` dance) is a real, low-risk option if this need comes up a
    third time -- explicitly not built now, per this project's "don't build
    for hypothetical future needs" rule: two call sites don't yet justify the
    abstraction, and the domain-specific parts (zone detection, accept
    rules, indicator positioning) would stay per-caller regardless, so the
    win is real but modest.
  - **A-Z/Z-A sort buttons, FIRST VERSION (2026-08-09, built, then corrected
    the same day -- see below)**: two buttons beside the filter input,
    `frontend/pane.js`, toggle-style (`.is-link`) -- sorted the visible rows
    by name ascending/descending, or back to physical slot order if the
    active one was clicked again. Built display-only, exactly like the
    existing filter: a `sortOrder` (`null`/`"asc"`/`"desc"`) applied in
    `renderRows()` on top of the filtered list, right before rendering --
    never touched `entries`/any entry's own `.index`. This turned out to be
    the wrong call (see the next entry) and has been fully replaced, not
    kept alongside the new behavior.
  - **Slot-position-IS-order confirmed directly against `docs/external/
    KORG/SetList.txt` (2026-08-09)**: Korg's own SysEx documentation lays
    out Slot 0 at a fixed record offset and states Slots 1-127 simply
    follow at the same stride, "and the IDX is assigned to 1 ~ 127" -- no
    separate order/pointer field exists anywhere in the structure. Added to
    `docs/README.md`/`docs/content/format/index.md` §3.2 as confirmed
    ground truth: a slot's number IS its physical record position, nothing
    else stores or could store it.
  - **Sort buttons corrected to a real reorder (2026-08-09, same day)**: the
    first version's reasoning was backwards. Since a slot's number IS its
    physical position (previous entry) and nothing else stores order, a
    *display-only* sort can't mean anything to a real Kronos -- it never
    even sees the app's UI state, only the file's bytes. The project owner
    caught this directly: "DAD and SORTING is NOT [display-only]. It has to
    change the underlying rawdata." Rebuilt accordingly:
    - `src/kronos/PcgFile.h`/`.cpp`: new `sortSetlist(setlistIndex,
      ascending)` -- computes the target alphabetical order for all 128
      slots (empty-named slots always trail last, regardless of direction,
      matching the old display convention), snapshots every slot's raw
      name+params bytes up front (unlike `reorderSong()`'s single-range
      shift, this touches all 128 slots in a non-contiguous new order, so
      there's no safe read-then-write direction without snapshotting
      first), then writes them back via the existing
      `putNameRecordBytes()`/`putSongRecordBytes()`. Comparison is a plain
      byte-wise `std::string` compare, not locale-aware -- fine for the
      ASCII-range names seen so far, flagged in the doc comment as a
      known simplification.
    - `src/bridge/EditorBridge.h`/`.cpp`, `src/main.cpp`:
      `sortSetlistEntries(datasetId, setlistIndex, ascending)` bound the
      same way as the other Setlist bridge methods; a small `boolArg()`
      helper added alongside the existing `stringArg()`/`intArg()`.
    - `frontend/pane.js`: the entire client-side `sortOrder`/in-`renderRows()`
      sort is gone. The two buttons now call `sortSetlistEntries()` and
      `refreshEntries()` (re-reading the file's now-actually-different
      physical order) -- a one-shot immediate action, not a toggleable view
      mode, so the `.is-link` active-state styling is gone too (nothing to
      indicate as "currently active" once there's no persistent mode).
      Button tooltips rewritten to say plainly: real bytes, immediate,
      whole Set List, no undo.
    - `tests/pcg_file_test.cpp`: new `sortSetlist()` coverage on the
      existing 2-song fixture (ascending puts "Song One" before "Song
      Zero", empties trail; descending restores the original order, which
      doubles as the test's own cleanup) -- deliberately broken (flipped
      the empty-slots-trail-last comparison) then restored, confirming 8
      real assertions catch the regression.
    - `frontend/mock_bridge.js`: `sortSetlistEntries()` fake added (there
      was nothing to replace here -- the old display-only sort never called
      the bridge at all).
    - `docs/README.md`/`docs/content/format/index.md` §3.2, and the new
      Hugo User Guide's Setlist section, corrected to describe the sort
      buttons as a real, immediate, whole-Set-List rewrite -- explicitly
      flagged as a correction of the same day's earlier (wrong) claim that
      they were necessarily display-only.
    - Verified: full `cmake --build build` clean, `ctest` clean (including
      the deliberate-break-then-restore above), `node --check` clean on
      every touched frontend file.
  - **"Save As..." button (2026-08-09, built)**: written just before the
    sort-buttons correction above, to give the project owner a way to
    actually write a dataset's current in-memory bytes to disk for
    real-hardware testing. The underlying write path (`PcgFile::save()`,
    `EditorBridge::saveFileAs()`) already existed from earlier real-
    hardware validation work, but was only reachable via a devtools
    console script -- no UI. Added `EditorBridge::saveFileDialog(datasetId)`
    (`src/bridge/EditorBridge.h`/`.cpp`, bound in `src/main.cpp`): shows a
    native Save dialog (`NativeFileDialog.h`'s `showSaveFileDialog()`,
    already existed but was unused until now) pre-filled with the
    dataset's own filename, then writes to wherever the user picks via the
    same `PcgFile::save()` `saveFileAs()` already uses -- `saveFileAs()`
    itself is untouched, kept as the lower-level path-supplied building
    block. `frontend/pane.js`: a "Save As..." button next to each pane's
    own dataset selector (per-pane, not global, since each pane already
    knows exactly which dataset it's showing -- no ambiguity about which
    dataset to save the way a single global button would have).
    `frontend/mock_bridge.js`: a `window.saveFileDialog()` fake mirroring
    `openFileDialog()`'s existing `window.prompt()` stand-in pattern, since
    mock/browser mode can't write a real file either. Full `cmake --build
    build` clean, `ctest` clean (no C++ test added specifically for this --
    it's a thin dialog/path wrapper around the already-tested
    `PcgFile::save()`/`saveFileAs()`); `node --check` clean on both touched
    frontend files.
  - **`docs/README.md` demoted from a second full copy to a short pointer
    (2026-08-09)**: raised by the project owner directly -- "Maybe we should
    get rid of the README.md over time?" -- after noticing the dual-
    maintenance cost (`docs/README.md` and `docs/content/format/index.md`
    kept in sync by hand, per this file's own "Keep the docs in sync"
    convention) had already caused real drift: a stale, dangling half-
    paragraph in `docs/README.md`'s Transpose section (an old edit that
    removed a sentence but left its tail behind) that `docs/content/
    format/index.md` didn't have, found while reconciling the two before
    this change. Decided against deleting `docs/README.md` outright (it's
    the one file-format reference someone browsing the repo on GitHub, not
    the Hugo site, can read without leaving) or Hugo's `module.mounts`
    (would need frontmatter in the mounted file, which would show as raw
    text at the top of the GitHub-rendered README) -- settled on a short
    pointer instead. `docs/content/format/index.md` is now the single
    canonical file-format reference; `docs/README.md` is a short redirect
    plus a table of contents. Every in-repo citation of `docs/README.md`
    (§N.N section references throughout `src/`, `frontend/`, `tests/`,
    `tools/`, plus `CLAUDE.md`, the top-level `README.md`, `docs/external/
    README.md`, `docs/references/README.md`, `docs/HUGO-SITE.md`) updated
    to point at `docs/content/format/index.md` instead -- except STATE.md's
    own historical entries below this point, deliberately left as-is (a
    changelog records what was true at the time; the section numbers
    themselves didn't change, only which file holds them). Verified: full
    `cmake --build build` clean, `ctest` clean, `node --check` clean on
    every touched frontend file, and a local `hugo --minify` build clean
    (confirms the Hugo site itself, e.g. the `format`/`overview` pages'
    cross-links, wasn't broken by any of the file moves).
  - **Shared Hugo scaffold extracted to `github.com/jens-goes-mad/
    DIY-HUGO-SCAFFOLD.public` (2026-08-10)**: raised by the project owner --
    `DIY-KRONOS-EDITOR`, `DIY-MIDI-METRONOME.public`, and
    `DIY-PEDALBOARD.public` all run the same hand-copied Hugo/Stack-theme
    site scaffolding (`docs/HUGO-SITE.md` already said as much). Direct
    diffing confirmed `layouts/`, `assets/scss/`, `assets/icons/`, and
    `config/_default/{module,permalinks,markup}.toml` were byte-identical
    or near-identical across all three, and -- concretely -- that this
    session's own `docker-compose.yml` local-dev `baseURL` bugfix was
    already missing, unfixed, in the other two repos' copies. Planned
    (see the plan file this session used) and executed as a real Hugo
    Module import, the same mechanism already used for the Stack theme
    itself:
    - New repo populated from Kronos's own (already-bugfixed) copies of
      the shared pieces, plus a reference-only `docker-compose.yml`/
      `config/_default/{module,permalinks,markup}.toml` (Hugo's own config
      loading never reads `config/` from an imported module, only the main
      project -- these can't be truly shared the way layouts/assets can,
      just copied by hand and kept small).
    - **A real, verified-not-assumed gotcha caught before it shipped**:
      importing the scaffold module *after* the theme (the intuitive
      "site overrides come last" ordering) silently fell back to the
      theme's own placeholder `custom.scss` and default layouts for every
      overlapping file, with no build error at all -- caught only by
      diffing the built `public/` output before/after against a saved
      baseline, not by reading Hugo's docs. The fix, confirmed by that
      same diff going clean: import the scaffold *before* the theme.
      Hugo resolves an overlapping file to whichever import was declared
      *first*. Documented prominently in both `config/_default/
      module.toml`'s own comment and the scaffold repo's README, since
      it's the opposite of what anyone would guess.
    - `DIY-KRONOS-EDITOR/docs/go.mod` now imports the scaffold module
      (`hugo mod get`, pinned to a real pseudo-version); Kronos's own
      `layouts/`, `assets/scss/`, `assets/icons/` deleted, `config.toml`/
      `params.toml`/`menu.toml`/`content/`/`docker-compose.yml` kept local
      (genuinely per-project). `docs/HUGO-SITE.md` updated to explain the
      new structure and the corrected local dev URL (needs the
      `/DIY-KORG-KRONOS-EDITOR/` subpath, per the `--baseURL` fix from
      earlier this session).
    - Verified: `diff -rq` of the full built `public/` output against a
      pre-migration snapshot is byte-identical; local dev server spot-
      checked on `/`, `/overview/`, `/format/`, `/guide/`, `/building/`,
      `/components/`, all 200; `cmake --build`/`ctest` unaffected (docs-
      only change).
    - **Explicitly deferred, not part of this pass**: migrating
      `DIY-MIDI-METRONOME.public`/`DIY-PEDALBOARD.public` to the same
      shared module (they'd pick up tonight's `baseURL` fix and the
      missing `book.svg` icon for free) -- different repos, worth their
      own verification pass rather than bundling into this one. Also
      deferred: sharing `.github/workflows/hugo.yml` as a GitHub Actions
      reusable workflow -- lower value (it's short, changes rarely) and
      more risk (Metronome's workflow has one genuine extra build step) than
      the scaffold itself, not blocking.
  - **Explicitly not committed to being final**: both the project owner and this
    assistant agreed to revisit/rethink this shape as each piece (Program decoder now
    done; chunk-based component wiring next) proves itself against real tests and the
    real UI, rather than committing to it across the whole codebase up front.

--- EXPLORATION: SQLITE-BACKED PATCH DATA MODEL (branch: explore/sqlite-patch-datastore, 2026-08-02, NOT DECIDED) ---

Lives on its own branch, deliberately kept separate from `main` -- this is a genuine
architecture question, not yet a decision, and touches nothing that's currently
shipped. Started from a real, practical concern (memory/perf with several large
`.PCG` files open at once now that Datasets decouple "loaded file" from "pane," see
the ARCHITECTURE section above) and evolved into something bigger worth recording
even in its current unfinished state, so the reasoning isn't lost if this branch sits
for a while.

  - **Where the idea started**: instead of every open dataset holding its own
    full ~50-70MB raw byte buffer in `PcgFile::data_`, back Program (and
    potentially Combi/Set List) storage with SQLite -- an on-disk-backed file
    (not `:memory:`, which wouldn't help RAM at all), so the OS page cache can
    evict cold data instead of everything sitting permanently resident. Since
    `decodeProgramFields()`/`hashProgramRecord()` already operate on a bare
    byte pointer (not on `PcgFile` internals), swapping where that pointer's
    bytes come from -- offset math into `data_` vs. a `SELECT raw FROM
    programs WHERE bank=? AND number=?` -- is invisible to `EditorBridge`'s
    public shape and to any future JS-side component. That property held up
    well and isn't in question.
  - **Where it got more ambitious**: a Program table that persists *across
    sessions*, deduped globally by `content_hash` (not per-dataset) -- "every
    unique Program the editor has ever seen" -- plus a Combi-Timbre table
    modeled as an m:n join to Programs, plus Set List slots as private
    per-row data with a foreign key to a Program/Combi instead of resolving
    bank/number against array lookups by hand. Keeping the raw BLOB per row
    (not just derived columns) keeps this compatible with the project's core
    method -- derived fields stay honestly re-computable if a decoder's
    understanding improves later, rather than becoming a second, driftable
    source of truth.
  - **Where it hit a real wall (the reason this is a branch, not a merged
    change)**: Kronos Program/Combi data is NOT freely content-addressable
    the way the hash-dedup model assumes. A Combi's Timbre reference isn't
    "this Program's content" -- it's "whatever physically sits at raw bank
    code X, number Y," and each sound engine (HD-1, AL-1, CX-3, ...) owns its
    own dedicated bank ranges, so that physical slot has to both exist *and*
    belong to the right engine for the reference to mean anything. Copying a
    CMB bank without its dependent PRG bank(s) doesn't yield "a Combi with
    unknown sounds" -- it yields a structurally broken Combi on the receiving
    unit. (This matches why real commercial patch vendors ship one CMB bank
    plus the one or two specific PRG banks it actually depends on, never an
    arbitrary/whole-unit Program dump.) This is *the* mental block for
    building any "patch manager" on top of a hash-deduped model: content
    hash is a good *compatibility check* ("does bank X/number Y in the
    destination already hold byte-identical content to what this Combi
    expects?"), but it can't be the reference mechanism itself. Any real
    move/merge feature has to solve a physical-placement problem --
    allocating an engine-compatible bank slot in the destination and either
    confirming it already matches or copying the dependency there -- not
    just a content-copy-plus-FK-update problem.
  - **A prerequisite this surfaced that wasn't obvious before, since partly
    resolved (2026-08-02)**: safely moving/merging Combis depends on knowing
    a Program bank's engine. Research (see `docs/external/README.md`)
    turned up more than expected:
    - **Officially confirmed by Korg's own KRONOS Parameter Guide**: a bank
      is either HD-1 or EXi, never mixed -- "Banks can contain either HD-1
      Programs or EXi Programs, but not both" -- and the manual's factory
      table names the *specific* engine per bank by default (INT-D=AL-1,
      INT-E=AL-1 and CX-3, INT-F=STR-1, USER-A=MS-20EX & PolysixEX,
      USER-B=MOD-7, ...). Explicitly the factory *default* -- bank type (and
      by extension real contents) is user-reconfigurable per bank via Global
      mode, and a separately-found community document confirms real
      long-used units routinely drift from this layout. A strong
      default/fallback label set, not a per-file guarantee.
    - **Built and tested (this branch)**: `classifyProgramBankType()`
      (`src/kronos/ProgramDecoder.{h,cpp}`) derives the HD-1/EXi split from
      two signals already parsed at load time -- the bank's own chunk tag
      (`MBK1`=EXi/`PBK1`=HD-1, from `docs/references/PCG-Structure-Kronos-
      DaBlick.txt`) cross-checked against its declared per-record byte
      stride (HD-1=4960/EXi=3706 bytes, from a Synthify community
      spreadsheet, see `docs/external/README.md`) -- deliberately not a
      hardcoded per-bank-index table, since bank type is configurable.
      `ProgramInfo`/`decodeProgram()` now carry a `bankType` field; covered
      by a dedicated synthetic unit test (both match and mismatch cases) in
      `tests/pcg_file_test.cpp`, spot-checked with a deliberately broken
      assertion to confirm it fails loudly.
    - **Still open**: the byte-level mechanism itself (chunk tag + the
      4960/3706 stride figures) hasn't been cross-checked against a real
      backup's actual bytes -- no `.PCG` file was available in the
      environment this was built in. The underlying HD-1/EXi model is now
      officially confirmed; this project's specific *detection* of it from
      raw bytes is not, yet. Also still open: which *specific* EXi engine a
      given EXi bank holds isn't decoded anywhere yet (only the HD-1/EXi
      binary split is built) -- the Parameter Guide's factory table is real
      ground truth for that follow-up, whenever it's wanted.
  - **UI enforcement (BUILT 2026-08-03)**: the per-pane category navbar (see above)
    made it easy to point two panes at two *different* datasets and drag a Setlist
    slot between them -- which surfaced this problem concretely: `copyEntry` happily
    copied a Song's bank/number as-is into the other dataset, even though that
    bank/number is a physical-location reference meaningful only within its own
    dataset's Program/Combi tables. `app.js`'s `onDropEntry` now rejects any
    cross-dataset Setlist copy outright (same-dataset cross-Setlist-list copy, and
    same-list reorder, are unaffected -- both stay within one `PcgFile`, safe).
    `pane.js` also shows this during the drag itself (not just after dropping): a
    shared `draggedFromDatasetId` variable (a plain JS side channel, since
    DataTransfer's payload isn't readable during `dragover` for a same-page drag)
    lets a row being hovered skip `preventDefault()` when the drag came from a
    different dataset, so the browser shows its own "not allowed" cursor and no
    `drop` event fires there at all. Revisit once the physical-bank-position
    problem above is actually solved -- not before.
  - **Category: a second, parallel physical-reference problem (researched 2026-08-03,
    not built)**: prompted by wanting to know what has to be checked/reassigned when
    moving a Program or Combi between datasets. Category (Keyboard/Bass/Strings/etc.,
    used to browse sounds by type regardless of bank/number) turns out to be the SAME
    shape of problem as Bank type -- confirmed via the official Kronos Parameter Guide
    (see `docs/external/Korg-Kronos-Parameter-Guide-Category-excerpt.txt`): each
    Program and Combi (two SEPARATE 18-main x 8-sub-category tables, not shared) is
    assigned a small Main Category (0-17) + Sub Category (0-7) index, but the *names*
    for those indices -- including all 16 "factory" names, not just the 2 open User
    slots -- live in a per-unit-customizable table in Global settings ("Global P3:
    Category Name"), saved via "Write Global Setting." So a Program's category index
    is portable, but its *meaning* isn't guaranteed to match between two datasets whose
    category tables have been renamed differently -- confirms the project owner's
    instinct that moving Programs/Combis between datasets may need explicit user
    confirmation/reassignment when category tables don't match. Not solved, not built
    -- two concrete, not-yet-started follow-ups: (1) locate Category/Sub-Category's
    byte offset in a Program record and (separately) a Combi record -- not in this
    project's own findings, the Synthify spreadsheet, or DaBlick's notes, so genuinely
    unexplored, same as the rest of `GLB1`; needs the same purpose-built test file
    approach already used for Font size/Transpose/Combi Timbre refs. (2) Parse `GLB1`
    itself, at minimum enough to extract both category name tables -- `GLB1` has never
    been touched at all (see Blind Spot #5).
  - **Setlist Bank-jump button, refined (BUILT 2026-08-03)**: a Setlist row's Bank cell
    is a button (`frontend/pane.js`'s `.bank-jump-button`, `stopPropagation()`-ed so it
    doesn't also toggle that row's Comment editor), styled with the same `.lib-tab`
    class as the category nav itself (not a text link) per explicit feedback. Clicking
    it switches this pane to its Programs/Combis category and expands+scrolls to that
    exact entry (`createLibraryPanels()`'s `jumpToEntry()`, found via a `data-entry-key`
    attribute added to each rendered row). `createPane()`'s category-tab-click logic was
    factored into a shared `switchCategory()` so both the tab buttons and this jump
    action stay in sync through one place. The scroll itself computes an exact target
    position (`scrollRowBelowHeader()`, via `getBoundingClientRect()`) so the row always
    lands just below the table's sticky header instead of `scrollIntoView({block:
    "center"})`, which could leave a row (especially one near the top of the list) still
    partly hidden behind it.
  - **Bank-filter buttons (BUILT 2026-08-03)**: the Programs and Combis panels each get
    a row of toggle buttons (one per bank name, between the Name search and the table)
    reusing the bank-name arrays `pane.js` already has. Only buttons for banks actually
    present in the current dataset are enabled; all enabled banks start "pressed"
    (shown) on every fresh dataset load, independently toggleable per category after
    that -- an inclusive multi-select filter, not a single-bank picker. `jumpToEntry()`
    (above) force-presses the target bank before rendering, so a Bank-jump can never
    land on a row its own filter has hidden.
  - **Bank names shortened + button/column widths equalized (BUILT 2026-08-04,
    frontend-only)**: `pane.js`'s `PROGRAM_BANK_NAMES`/`COMBI_BANK_NAMES` now hold
    "I-A".."I-G"/"U-A".."U-FF" (was "INT-A"/"USER-AA" etc.) -- purely a UI-layer
    shortening, not a change to the ground-truth naming: `PcgFile.cpp`'s confirmed
    Timbre bank-code table (`INT-A`=0, `USER-D`=20, ...) and the docs are untouched, a
    new `abbreviateBankName()` helper in `pane.js` shortens a bridge-provided full name
    (e.g. a Timbre's `bankName`) only at render time (`library.js`'s
    `formatTimbreRef()`). `formatBankNumber()` also switched from `"I-C-000"` to
    `"I-C 000"` (space, not dash). Freed-up width let `.col-bank` shrink 9em -> 6.5em
    and `.col-refs` 10em -> 4.5em (paired with renaming the "Setlist refs"/"Combi refs"/
    "Setlist references"/"Combi references" column headers, inconsistent across the
    Programs/Combis/Duplicates tables, to a uniform `#STL`/`#CMB` with a title tooltip
    spelling out the full meaning). Buttons that used to size to their own label's
    length (bank-filter buttons, the Setlist Bank-jump button, the Setlist/Programs/
    Combis/Duplicates category tabs) now share a fixed width per group
    (`.bank-filter-button` 3.6em, `.bank-jump-button` 100% of its now-narrower table
    cell, `.pane-category-tabs .lib-tab` 6.5em) so each row of buttons lines up evenly
    instead of looking ragged.
  - **Setlist row columns trimmed (BUILT 2026-08-04, frontend-only)**: Hold Time
    dropped from the row entirely (still fetched/returned by `getEntries()` --
    `entry.holdTime` is just not rendered here -- planned to resurface in the Comment
    editor panel later, not lost). The separate Color column (a small swatch) is gone
    too -- its color now paints the "#" slot-number cell's own background instead
    (`idxTd.style.background`, same unverified-placeholder hue formula as before, see
    the code comment -- **not** Korg's real color palette, no ground truth for that
    exists yet). Song name column narrowed 15em -> 10.5em (`.col-song`, a 30% cut from
    the same 15em/24-char baseline `.col-name` uses for Program/Combi names -- Set List
    slot names are confirmed the same 24-byte field, docs/README.md §3) -- wraps rather
    than ellipsis-truncates, since this cell can also hold a second line (the
    cross-referenced instrument name) that a hard truncate would clip along with it.
  - **Horizontal scrollbar bug fixed + columns shrunk to fit 800px (BUILT 2026-08-04,
    frontend-only)**: root cause -- `.entries-scroll`/`.library-body` only set
    `overflow-y: auto`, and per spec, leaving `overflow-x` at its default `visible`
    while the other axis is non-`visible` makes it compute to `auto` too, not stay
    `visible`. With two panes side by side, the Setlist table's column widths summed to
    more than a pane's actual width at the app's own 800px minimum (`main.cpp:81`'s
    `setMinimumSize(800, 500)`, unchanged/already correct), so that implicit `auto`
    kicked in as a real horizontal scrollbar. Fixed both properly (`overflow-x: hidden`
    is now explicit on both, so a scrollbar can never reappear by accident) and by
    actually shrinking columns to fit: `.col-index` (`#`) 3.5em -> 1.75em (50%),
    `.col-narrow` (Type/Vol) 4.5em -> 3.15em and `.col-bank` 6.5em -> 4.55em (30% each,
    shared classes so this also affects the Programs/Combis library tables' Type/Bank
    columns, not just Setlist). `.col-bank`'s `white-space: nowrap` was removed too --
    at the new width a label like "U-AA 009" needs to wrap onto a second line rather
    than force the column wider than its declared width. Also added `min-width: 800px`
    to `html, body` -- mirrors the native window's own floor so a plain browser tab
    (mock_bridge.js's no-native-app testing mode) can't be resized narrower than what
    the real app ever allows, which is exactly the width this bug only showed up at.
  - **Real fix for the shrink-layout bugs (BUILT 2026-08-04, supersedes the previous
    attempt, frontend-only)**: the previous pass (`overflow-x: hidden` + `min-width:
    800px` on `html`/`body`) didn't actually work -- reported back as three symptoms:
    the native window's own 800px minimum appearing not to be respected, the right
    pane going partly invisible when shrinking, and columns not visibly shrinking at
    all. Root causes, actually isolated this time:
    - `min-width: 800px` on `html, body` was actively harmful, not just insufficient --
      it forces the PAGE to stay 800px wide regardless of the WebView's real viewport
      width, so the instant the actual window (or content view, mid-resize) is even
      slightly under that, the page overflows its own viewport: a scrollbar appears and
      whatever's past the edge (the right pane) is genuinely off-screen, not just
      visually squeezed. This is almost certainly what made the OS-level
      `setMinimumSize(800, 500)` (`main.cpp:81`, itself unchanged and believed correct
      -- a plain, standard `NSWindow setContentMinSize:` call, no custom resize delegate
      overriding it) look like it wasn't being respected. **Removed** -- the page must
      be able to shrink freely below 800px so it's never wider than its actual viewport
      under any circumstance.
    - The real cause of the right pane vanishing: `.panes` is a CSS grid, and a grid
      item's default `min-width` is `auto`, which resolves to its CONTENT's min-content
      size, not 0 -- so `.pane` (the grid item) could never shrink below whatever its
      content naturally needed, no matter how narrow the `1fr` track was asked to go.
      Same underlying issue one level deeper too: `.pane-category-content` is a flex
      item (in `.pane`'s column flex container) on its cross axis, subject to the exact
      same content-based-minimum default. Fixed by adding `min-width: 0` to both --
      `.entries-scroll`/`.library-body` already got this for free from their own
      `overflow-x: hidden` (per spec, non-visible overflow on an element makes ITS OWN
      automatic minimum resolve to 0), but that never helped the ANCESTOR grid/flex
      items further up the chain, which needed the same treatment explicitly.
    - Why columns weren't visibly shrinking: `.entries-table` never set `table-layout`,
      so it defaulted to `auto` -- in auto layout, a CSS `width` on a `<td>`/`<th>` is
      only a *hint* the browser can still override to fit content (a button's own
      minimum size, an unbroken label, ...), not a hard constraint. Switched to
      `table-layout: fixed`, which makes the first row's declared widths authoritative;
      content now wraps/clips to fit instead of pushing the column wider.
    - **Per explicit request, redesigned as "hard-locked narrow columns + exactly one
      resizable column"**, rather than the previous percentage-shrink pass: `.col-index`,
      `.col-narrow`, `.col-bank`, `.col-refs`, and (new) `.col-badges` now all set
      `width`/`min-width`/`max-width` to the identical value (a genuine lock, not a
      hint, now that layout is `fixed`) -- `.col-song` (Setlist) and `.col-name`
      (Programs/Combis) are the only columns left with no width at all, so they're the
      sole ones that grow/shrink with the pane. `.col-badges` used to be the
      Combis table's own "soaks up leftover space" column (`width: auto`); now fixed at
      10em so `.col-name` is unambiguously the only resizable one there too.
  - **Column widths redone via <colgroup> (BUILT 2026-08-04, supersedes the em-on-
    th/td attempt above, frontend-only)**: the `table-layout: fixed` + hard-locked
    em-width `.col-*` classes pass looked reasonable but was reported completely
    broken in practice (the `#` column rendering far smaller than declared, every
    fixed column refusing to actually resize, Name blowing out). Root cause: `table-
    layout: fixed` only takes each column's width from cells in the table's first
    row, and `.entries-table th` sets `font-size: 12px` while most `<td>`s inherit
    14px (or their own 12px override, inconsistently) -- so an `em`-based width meant
    two different pixel values depending on whether the browser happened to key off
    the `<th>` or a `<td>`, silently producing widths nothing close to intended.
    **Fixed properly with `<colgroup>`**: a new `colgroupHtml(widthsPx)` helper in
    `pane.js` builds `<col style="width:Npx">` per column (absolute px, `null` for
    the one column meant to flex) -- `<col>` width is font-size-independent, shared
    identically by every cell in that column, and is what `table-layout: fixed`
    actually expects to key off. Every `.entries-table` (Setlist in `pane.js`,
    Programs/Combis/Duplicates in `library.js`) now opens with a `colgroupHtml(...)`
    call; the `.col-*` CSS classes are cosmetic-only now (color, font-size, text
    wrapping) -- no width/min-width/max-width left on any of them. Widths chosen
    (px): Setlist `[21, flex, 38, 55, 38]` for #/Song/Type/Bank/Vol; Programs `[55,
    flex, 38, 54, 54]` for Bank/Name/Type/#STL/#CMB (also gave Programs' Name cell
    the `.col-name` class it was missing before, so it gets the same ellipsis
    treatment Combis' always had); Combis `[55, flex, 160, 54]` for Bank/Name/Set
    Lists/#STL (Set Lists -- `.col-badges` -- used to be the "soaks up leftover
    space" column here too, which meant TWO resizable columns competing for the same
    space; now fixed at 160px so Name is unambiguously the only one); Duplicates
    `[55, 54, 54]`, no flexible column (matches its original design -- the group name
    is shown above the table, not in a column).
  - **Missing links in the min-width: 0 chain (BUILT 2026-08-04, supersedes the
    <colgroup> pass above -- that pass was reported as making zero visible
    difference)**: after the <colgroup> fix still tested as completely unchanged,
    re-audited the full flex/grid ancestor chain from `body` down to the table and
    found it was fixed at the wrong end. `.pane` and `.pane-category-content` had
    `min-width: 0` (the previous round's fix), but `.view` (a flex item of `body`,
    column flex, cross axis = width) and `.panes` (a flex item of `.view`, same
    trap) did NOT -- and since a flex/grid item's content-based auto-minimum applies
    at EVERY level independently, leaving even one un-fixed level upstream stops the
    whole chain from ever reaching the levels that were already fixed. The window
    could never actually get narrow enough for the colgroup's px widths to matter,
    which is exactly why that pass changed nothing observable. Added `min-width: 0`
    to both `.view` and `.panes`, completing the chain: `body -> .view -> .panes ->
    .pane -> .pane-category-content` all now either set `min-width: 0` explicitly or
    (`.entries-scroll`/`.library-body`) get the same effect for free from their own
    `overflow-x: hidden`.
  - **Tables rebuilt as CSS Grid, not HTML table layout (BUILT 2026-08-04, supersedes
    both the em/th-td and <colgroup> attempts above -- per explicit "the layout is
    beyond repair, kick in a real grid system" request)**: after the min-width: 0 chain
    was completed and STILL reported as no better ("same"), decided to stop fighting
    HTML table-layout algorithms entirely rather than keep patching around their
    quirks (first-row-only column sizing, th/td font-size context mismatches, engine-
    specific auto/fixed differences). Every `.entries-table` (Setlist in `pane.js`,
    Programs/Combis/Duplicates in `library.js`) is now a genuine CSS Grid: `display:
    grid` on the `<table>`, `display: contents` on `<thead>`/`<tbody>`/`<tr>` (removes
    them from the box tree so their `<th>`/`<td>` children become direct grid items,
    while leaving them in the DOM untouched -- existing click/drag handlers on `<tr>`
    still work exactly as before). Column widths are one `grid-template-columns` value
    set as an inline style directly on each `<table>` (`pane.js`'s new
    `gridTemplateColumns(widthsPx)`, replacing the `<colgroup>` helper) -- the same
    solid, explicit mechanism `.panes` (the two-pane split) has used from the start
    without any of these problems. Two knock-on fixes this forced: (1) `colSpan`
    doesn't work under `display: grid` (it's a table-rendering feature), so the three
    full-width expandable rows (`pane.js`'s Comment editor, `library.js`'s Program
    usage panel and Combi Timbre list) now use `td.style.gridColumn = "1 / -1"`
    instead -- while fixing this, found the Program usage row's old `colSpan = 2` was
    stale (Programs has had 5 columns for a while, so it was only ever spanning 2 of
    them), a real pre-existing bug now moot since `1 / -1` always means "all of them."
    (2) `display: contents` rows have no box of their own to paint a background on, so
    row-level hover/drop-target/expanded state (`tbody tr:hover`, `tr.drop-target`,
    `tr.expanded`) now targets each row's `td` children directly instead (`tr:hover
    td`, etc.) -- the state still lives as a class on the `<tr>` in the DOM, unchanged
    in JS, these are just CSS selector adjustments to reach through it. `cursor: grab`
    stayed on `tr` itself since `cursor` inherits through `display: contents` fine
    (only non-inherited properties like background/outline needed moving).
  - **Adopted Bulma for layout/components (STARTED 2026-08-04, pane shell + Setlist
    table done, library.js/Programs/Combis/Duplicates intentionally NOT converted yet)
    -- supersedes hand-rolling our own grid**: after the CSS-Grid-tables rewrite still
    didn't fix things, we asked directly why not use an established framework instead
    of continuing to hand-roll layout primitives. Landed on Bulma over Bootstrap: CSS-
    only (no JS/Popper dependency, fits this app's all-vanilla-JS interaction model --
    we still hand-write every behavior, Bulma only supplies CSS classes), ~24KB
    gzipped, MIT, vendored as one file (`frontend/vendor/bulma.min.css` + a
    `BULMA_VERSION.txt` note, same pattern as `third_party/CHOC_VERSION.txt`) rather
    than CDN-linked, since this app has no general-internet-access assumption
    (`fetchResource` serves everything from local disk). `index.html` sets
    `data-theme="dark"` on `<html>` to force Bulma's dark palette unconditionally
    (checked the CSS -- Bulma auto-dark-mode is keyed off `prefers-color-scheme` by
    default, which would drift from our own hard-coded dark `:root` whenever the OS
    itself isn't in dark mode; `[data-theme=dark]` is a real, explicit override Bulma
    ships for exactly this).
    - **Corrected a wrong assumption before it shipped**: initially claimed Bulma's
      `.column` bakes in the `min-width: 0` fix this whole saga kept needing --
      actually checked the vendored CSS and it does NOT (`.column{flex-basis:0;
      flex-grow:1;flex-shrink:1}`, no min-width). Bulma doesn't make that bug go away
      for free; `.pane`'s own `min-width: 0` (already in style.css) is still what's
      doing the work, just now on an element that also carries Bulma's `.column`
      class. Surfaced this to the project owner mid-task rather than building on the
      wrong premise -- confirmed to proceed anyway, for the grid pattern + component
      value, not because it's automatic.
    - **`.panes`/`.pane` -> Bulma's real `.columns`/`.column`** (`index.html`), not a
      hand-rolled grid -- this was the actual "we need a row/col concept" ask. Both
      Bulma's inter-column gap and each `.column`'s own padding key off one CSS
      variable (`--bulma-column-gap`); zeroed it on `.panes.columns` and kept our own
      `gap: 1px` + `background: var(--border)` (the existing thin divider-line look)
      instead of fighting Bulma's spacing system or duplicating padding.
    - **`is-mobile` on both `.topbar.level` and `.panes.columns`**: Bulma is mobile-
      first -- `.level`/`.columns` only become row layouts past a 769px breakpoint,
      stacking below it. This app's window has an 800px floor (`main.cpp`), which
      clears that breakpoint, but relying on a 31px margin above a breakpoint is
      exactly the class of narrow-width edge case that broke things repeatedly before
      this rewrite -- `is-mobile` forces row layout unconditionally, no breakpoint.
    - **Topbar**: `.level`/`.level-left`/`.level-right` for the Open button + title +
      loading indicator row; Open button and the Setlist table's Bank-jump button are
      now real Bulma `.button.is-small` (was a hand-rolled `.lib-tab` class).
    - **Category nav (Setlist/Programs/Combis/Duplicates)**: Bulma's real
      `.tabs.is-boxed` component (`<ul><li><a>`, active state as `is-active` on the
      `<li>`), replacing the hand-rolled `.lib-tabs`/`.lib-tab` buttons entirely for
      this nav specifically -- `switchCategory()` updated to toggle `is-active`.
      `.lib-tab` itself is NOT deleted -- library.js's bank-filter-row buttons still
      use it, unconverted on purpose (explicit scope: pane/Setlist-table first).
    - **Form controls**: `.setlist-select`/`.dataset-select` wrapped in Bulma's
      `.select` (`.is-fullwidth` for the Setlist one), `.filter-input` gained Bulma's
      `.input` class, `.setlist-info` gained `.help`. Checked Bulma's actual CSS before
      deleting our own hand-rolled background/border/padding/disabled-opacity rules
      for these -- confirmed `.input`/`.select.is-fullwidth` already handle
      width:100% and disabled state on their own, so that hand-rolled CSS was dead
      weight once removed; the one thing Bulma can't infer on its own (which flex item
      should grow in a specific layout) stayed as a small `.dataset-select-wrap{flex:1}`
      rule.
    - **Explicitly deferred, not forgotten**: library.js's Programs/Combis/Duplicates
      panels (bank-filter-row buttons, the data tables themselves) are UNCONVERTED --
      still `.lib-tab`-styled buttons and the CSS-Grid-based `.entries-table` mechanism
      from the previous pass. Per explicit instruction, Bulma adoption lands here next,
      once the pane shell + Setlist table are confirmed working.
  - **Setlist rebuilt as a real Bulma table + Library (Programs/Combis/Duplicates)
    fully converted too (BUILT 2026-08-04)** -- two rounds landed together:
    - **Setlist**: back to a real `<table>` (Bulma's `.table.is-fullwidth.is-hoverable
      .is-narrow`), not the CSS-Grid-dressed-as-a-table hack from the previous pass --
      per explicit "remove all non-Bulma CSS from the tables and rows" request. Column
      widths moved from px to a genuine 12-based grid (`pane.js`'s `colgroupHtml()`,
      mirroring Bulma's own `.column.is-1..is-12` convention) expressed as percentages
      via `<colgroup><col style="width:N%">`, so the table scales with its container.
      `colSpan` is back to a plain attribute (was a `grid-column: 1/-1` workaround).
      Row highlight (Comment editor open) uses Bulma's real `tr.is-selected`, not a
      hand-rolled `.expanded` class; row hover comes from Bulma's `.is-hoverable`, no
      custom CSS needed at all. What's left as genuinely irreducible custom CSS:
      column-width locking itself (`table-layout: fixed`, since Bulma's `.table` has
      no column-layout system whatsoever), an opaque sticky-header background (Bulma's
      table head background is transparent by default), and two real app-specific
      states no framework has a concept for (drag-and-drop's drop-target hint, "this
      row has a Comment").
    - **Column-width floors**: `<col>` doesn't support `min-width` (ignored by
      browsers), and `table-layout: fixed` ignores per-cell width/min-width past the
      first row -- so a per-column minimum can only live on the `<col>` itself, via
      `calc(N% + Mpx)`. `colgroupHtml()` now accepts `{frac, extraPx}` per column;
      Setlist's #/Type/Vol get +5px, Bank +10px (the jump-button's "I-C 000" text
      needs more room).
    - **Library (Programs/Combis/Duplicates) converted the same way**, closing out the
      staged rollout: same real-`<table>` + `colgroupHtml()` + `tr.is-selected`
      pattern for all three. Bank-filter-row buttons moved from the hand-rolled
      `.lib-tab` to Bulma's `.button.is-small` (pressed/active state via `is-link`,
      the idiomatic Bulma way to show a toggle button as active -- Bulma has no
      dedicated toggle-button component). Set List reference pills (Combis) moved
      from a hand-rolled `.badge`/`.badge-list` to Bulma's real `.tags`/`.tag`
      component. With library.js off it, the entire old CSS-Grid-table mechanism
      (`.entries-table`, its `display: contents` thead/tbody/tr hack, `.col-narrow`/
      `.col-bank`/`.col-refs`/`.col-name`, `.badge-list`/`.badge`, `.library-table`,
      `.lib-tab`/`:hover`/`.active`, `pane.js`'s `gridTemplateColumns()`) had nothing
      left using it -- deleted outright rather than left as dead code.
    - **Fixed a real, unrelated bug found along the way**: the topbar loading spinner
      never actually hid. Root cause -- `.topbar-loading` also carries Bulma's
      `.level-right`, and since it lives inside `.level.is-mobile`, Bulma's actual
      matching rule is `.level.is-mobile .level-right{display:flex}` (3 combined
      classes, specificity 0,0,3,0), which beat our `.topbar-loading[hidden]{display:
      none}` (0,0,2,0) outright regardless of the `hidden` attribute. Fixed with a
      deliberate, narrow `!important` -- the right tool for "must win over a
      third-party framework's conflicting rule for a boolean visibility toggle."
  - **Real Bootstrap-style responsive breakpoints (BUILT 2026-08-04)**: two changes,
    both using Bulma's mobile-first `is-N-mobile`/`is-N-tablet` column-size classes
    (verified against the actual CSS before relying on them: `.column.is-12-mobile`
    is unconditional `width:100%`, `.column.is-6-tablet` only applies inside `@media
    (min-width:769px)` -- and critically, `.columns` WITHOUT `.is-mobile` isn't
    `display:flex` at all below that breakpoint, so `.column` children just stack as
    plain blocks with no wrapping logic needed).
    - **Dataset-select and the category tabs share one responsive row (BUILT
      2026-08-04, corrected same-day)**: the first attempt put them in two separate,
      always-stacked `.columns` rows -- wrong mechanism, per follow-up clarification
      the actual want was Bootstrap's `col-12 col-lg-6` pattern: ONE row that wraps
      into two stacked rows below a breakpoint and merges into one side-by-side row
      above it. Fixed: both back in a single `.columns.is-multiline` row, each
      `.column.is-12-mobile.is-6-desktop` -- full width (stacked, 12+12 doesn't fit
      one row) below Bulma's 1024px desktop breakpoint, half width each (side by
      side, 6+6=12 fits exactly) from there up. `.is-multiline` is load-bearing here
      specifically: the container's own flex-activation breakpoint (769px, tablet) is
      EARLIER than the width-override breakpoint (1024px, desktop) it's paired with,
      so without it, the 769-1024px range would be a flex row of two still-full-width
      items with nothing telling them to wrap -- they'd overflow instead of stacking.
      (`.panes` below doesn't have this mismatch -- its own flex-activation and
      width-override are both 769px, so no `.is-multiline` needed there.) The app's
      default window (1100px, `main.cpp`) clears 1024px, so this is genuinely visible
      in normal use -- shrink the window below ~1024px total (not per-pane, Bulma
      breakpoints are viewport-width-based) to see it stack.
    - **The two-pane split (.panes/.pane) is genuinely responsive now**, not forced
      side-by-side: `is-mobile` removed from `.panes`, `.pane` gained `is-12-mobile
      is-6-tablet` -- stacks full-width below 769px, side-by-side (half each) above
      it. The app's own window has an 800px floor (`main.cpp`), comfortably clearing
      769px, so the native app always renders side-by-side either way; the stacking
      only becomes externally visible testing in a plain browser tab narrower than
      that (mock_bridge.js's no-build mode). The topbar's `.level` keeps its
      unconditional `is-mobile` (nothing useful to stack a title bar into).
  - **Pane-header breakpoint written directly, not via Bulma's grid (BUILT
    2026-08-04, supersedes the .columns.is-multiline attempt above -- reported as
    still not responding to the breakpoint at all)**: reasoning through the Bulma
    mechanism (mismatched 769px container-flex-activation vs 1024px width-override
    breakpoints, `.is-multiline` needed to bridge them) held up on paper, but with no
    screen access to debug Bulma's own minified cascade against what actually
    rendered, kept relying on an unverifiable chain of reasoning wasn't going
    anywhere. Replaced with a small, self-contained rule: `.pane-header-row{display:
    flex;flex-wrap:wrap}`, `.pane-header-col{flex:1 1 100%}` (stacked by default),
    one `@media(min-width:1024px)` flipping to `flex:1 1 0` (side by side, shared
    equally). Same lesson as the entries-table saga a few rounds back -- when a
    framework mechanism can't be visually verified and keeps failing, a few lines of
    plain CSS beat continuing to reason about a library's internals blind.
  - **View-hint row removed, moved to a native hover tooltip (BUILT 2026-08-04)**:
    the always-visible `.view-hint` text row is gone; checked first whether Bulma has
    a tooltip component to use instead (it doesn't -- tooltips were historically a
    separate, unbundled Bulma extension, not part of core) -- used the plain HTML
    `title` attribute instead (a real native hover tooltip, zero JS/CSS/extra markup
    needed), attached to the topbar's own `<h1>`.
  - **Column-width regression: calc() on <col> suspected and removed (BUILT
    2026-08-04)**: reported as "only the Song/Name column shows, everything else is
    invisible" on all four tables (Setlist, Programs, Combis, Duplicates). Root cause
    not independently confirmed (no way to inspect actual rendered layout in this
    environment), but correlates exactly with the one thing that changed since the
    last confirmed-good state: the previous pass added a per-column pixel floor via
    `calc(pct% + Npx)` on each `<col>`'s width, to bake in a min-width `<col>` doesn't
    support natively. `<col>` elements have historically had weak, inconsistent
    cross-engine support for anything beyond a plain width value -- treating that as
    the likely cause even though `calc()` on a `<col>` width is spec-legal. Reverted
    `colgroupHtml()` to plain percentages only, no calc(), across all four tables
    (`pane.js`'s Setlist + `library.js`'s Programs/Combis/Duplicates all share the
    one helper). The "make some columns a bit wider" intent from before is now
    expressed as a non-integer fraction instead (e.g. `1.3` instead of `{frac:1,
    extraPx:5}`) -- same idea, no calc() involved, `colgroupHtml()` already accepted
    any number, not just whole ones.
  - **Bank-filter buttons moved out of the scrolling table area (BUILT 2026-08-04)**:
    they used to live inside `.library-body` (the same scroll container as the
    table), so they scrolled out of view along with the rows -- moved to a new
    `.bank-filter-area` sibling ABOVE `.library-body`, between the Name search input
    and the table, always visible regardless of scroll position. `showPanel()` now
    also toggles which category's bank-filter row (if either -- Duplicates has none)
    is shown, mirroring how it already toggled `panels`. While doing this, proactively
    fixed the same `[hidden]`-losing-to-our-own-unconditional-`display`-rule bug the
    topbar spinner had a few rounds back (`.bank-filter-row[hidden]{display:none}`,
    explicit rather than assumed) -- caught before it needed reporting a second time.
  - **Program bank type (HD-1/EXi) surfaced in the UI (BUILT 2026-08-05)**: was already
    classified and stored per-Program (`ProgramInfo::bankType`, exposed via
    `listPrograms()`), but nothing showed it except the Programs table's own dedicated
    Type column -- the Programs bank-filter buttons and the Setlist/Duplicates Bank
    labels had no way to show it without a specific Program row in hand. Added
    `PcgFile::programBankTypes()` (new, one entry per bank: `{bank, bankType}`,
    derived from the already-classified `programBankLocations_`, no new parsing) and a
    matching lightweight bridge call `getProgramBankTypes(datasetId)` -- much cheaper
    than fetching all ~2560 Program records just to label ~20 banks. Covered by a new
    `pcg_file_test` assertion (verified failing before restoring the correct expected
    value, this project's usual deliberate-break-then-restore check).
    `pane.js`'s `formatBankNumber(entry, bankType)` now takes an optional bank type and
    appends `" (HD-1)"`/`" (EXi)"` -- only ever for Programs (Combis have no engine type
    of their own, so it's a no-op there regardless of what's passed). Wired into: the
    Programs bank-filter buttons (`"U-A (EXi)"`), the Setlist Bank-jump button when it
    points at a Program (`"U-A 008 (EXi)"`), and the Duplicates table's Bank cell
    (which -- unlike Programs -- has no separate Type column, so this is genuinely new
    information there, not a repeat of an adjacent column). Deliberately NOT added to
    the Programs table's own Bank cell, since its Type column already shows the same
    fact right next to it -- would just be the same information twice in one row.
    `createPane()` now fetches+caches this once per dataset load (a `bank -> type` Map)
    and shares it with both `createSetlistPanel()` and `createLibraryPanels()`, so the
    bridge call happens once per dataset change, not once per renderer. Two follow-on
    CSS fixes this forced: `.bank-filter-button`'s old fixed 3.6em width (fine when
    every label was uniformly "I-A".."U-FF") had to go, since `"U-AA (EXi)"` varies too
    much in length now; and Bulma's `.button` forces `white-space: nowrap` by default,
    which would have made the Setlist Bank-jump button overflow its cell once the
    suffix made its text much longer -- overridden to `white-space: normal` so it wraps
    onto a second line instead, plus its column's colgroup fraction bumped 2.6 -> 3.5.
    Caveat carried through honestly, not smoothed over: `ProgramBankType` itself is
    per-file-derived (Kronos OS 3.0+ lets a user reassign INT Program Banks between
    HD-1/EXi, so it was never going to be a hardcoded table) and is flagged in
    `PcgFile.h`'s own doc comment as **not yet independently verified against a real
    Kronos backup** -- this UI surfaces that classification more prominently now, not
    a newly-confirmed fact.
  - **Program drag-and-drop: the first feature that writes immediately into the
    native buffer (BUILT 2026-08-05)**: per explicit direction, editor operations
    stop being purely in-memory-bookkeeping from here on -- this is the first one
    that actually writes into a dataset's retained raw bytes (`data_`), not just
    `setlists_`. Planned via `EnterPlanMode` given the scope (first real write path,
    touches the physical-bank-placement problem this branch exists to explore) --
    plan file preserved the full design reasoning; summary here.
    - **`PcgFile::copyProgramFrom(src, srcBank, srcNumber, dstBank, dstNumber)`**
      (new): copies one Program record's raw bytes from `src` (pass `*this` for a
      same-dataset copy) into this file's target slot, re-decoding the destination's
      `programs()` entry from the freshly-written bytes so cached fields never go
      stale. Five guards, checked in order, nothing written unless all pass:
      out-of-range bank/number, engine-type mismatch (HD-1 record into an EXi bank
      would corrupt it, or vice versa -- this is exactly why bank type was surfaced
      in the UI just before this), a record-size mismatch as a defensive second
      check on top of the type check, the target slot already holding a *different*
      Program (confirmed explicitly with the project owner as a real, no-undo
      action worth a hard block, not silently overwritten), and a byte-identical
      Program already existing anywhere in the destination file. New
      `programBankTypeAt()` (single-bank lookup) alongside it.
    - **Real bug caught and fixed by the test, not by inspection**: the
      duplicate-exists check initially compared the source record's hash against
      *every* entry in the destination's `programs()`, including the source's own
      slot -- which trivially matches itself, so every same-dataset copy rejected
      itself as "a duplicate of itself." Caught immediately because
      `testCopyProgramFrom()` (new, `tests/pcg_file_test.cpp`) actually exercises a
      real same-dataset copy, not just the rejection paths -- fixed by excluding
      only the exact source slot from that comparison (not its whole bank), and
      only when `&src == this`. Also deliberately broken-then-restored once more,
      per this project's usual practice.
    - **`EditorBridge::copyProgram(args)`**: `[srcDatasetId, srcBank, srcNumber,
      dstDatasetId, dstBank, dstNumber] -> {ok}` or `{ok:false, error}`, same or
      different dataset both work (`fileOf()` twice, no aliasing risk since
      distinct (bank, number) pairs never overlap in byte range even when
      `srcDatasetId == dstDatasetId`).
    - **Cross-dataset copying is allowed for Programs specifically** -- confirmed
      with the project owner this doesn't reopen the physical-bank-placement
      problem the SQLite exploration flagged as hard: unlike a Setlist slot or a
      Combi Timbre, nothing *outside* a dataset can already be pointing at one of
      its Program slots, so copying raw bytes into another dataset's slot doesn't
      leave any dangling/wrong reference behind. Setlist's own `onDropEntry`
      (`app.js`) stays same-dataset-only, unchanged.
    - **Frontend**: Programs rows are draggable now (`library.js`, was explicitly
      "not draggable yet" until this pass) -- drag one onto another (same pane or a
      different pane's dataset) to copy. `app.js`'s new `onDropProgram` mirrors
      `onDropEntry`'s shape but only refreshes the *destination* dataset's panes
      (a copy never touches the source, unlike Setlist's swap/copy). Live
      type-mismatch feedback during `dragover` (before drop, not just after) reuses
      each row's own already-known `bankType` -- no extra bridge call needed beyond
      what the bank-type-in-UI pass already wired up. `.programs-table` shares its
      `cursor:grab`/`.drop-target` CSS with `.setlist-table` rather than duplicating
      it (one rule, two selectors).
    - **Not built**: any UI for the reverse direction (does the source disappear?
      No -- copy, not move, confirmed explicitly) or a "target occupied, overwrite
      anyway?" confirmation -- the third guard above is a hard block instead, since
      this app has no modal UI anywhere yet and building one just for this would be
      scope creep beyond what was asked.
  - **Real Kronos Set List slot colors (BUILT 2026-08-05)**: the "#" cell's
    background color used to be a synthetic hue-spread placeholder
    (`hsl(color*47%360, ...)`), explicitly flagged as not Korg's real palette.
    Replaced with `pane.js`'s `SETLIST_COLOR_NAMES`/`SETLIST_COLOR_HEX` (16 real
    color names from the official Korg manual, English + German, provided by the
    project owner) -- **ordering not yet independently confirmed against a real
    Kronos** (noted explicitly in both the code comment and here, per this
    project's "no guessing" standard); the array order is the order they were
    given in (reads like the on-device menu order), a working assumption pending
    a real-hardware cross-check the project owner will do later. Hex values are
    this project's own muted approximation of each named color (not sampled from
    real hardware either), deliberately kept dark enough that the existing
    dim-gray cell text stays legible on top of any of them -- White specifically
    can't be real white for that reason, see the code comment. `mock_bridge.js`'s
    fake Setlist songs now cycle through all 16 colors (`(k % 16) + 1`) instead of
    a fixed `color: 1`, so mock mode can actually exercise the full palette
    visually without needing a real backup file.
  - **Bank-filter grid alignment + Timbre reference engine type/Program name (BUILT
    2026-08-05)**: three small follow-ups from real usage.
    - `.bank-filter-row` moved from `flex-wrap` to a real CSS grid
      (`grid-template-columns: repeat(auto-fill, minmax(6.5em, 1fr))`) -- flex-wrap
      left each button hugging its own label's width, which read as ragged once
      labels started varying in length ("I-A" vs "U-AA (EXi)"); the grid gives every
      column the same width regardless of label length.
    - Combi Timbre references now show engine type and the actual Program name
      (`library.js`'s `formatTimbreRef()`), not just bank/number -- the name was
      "already in memory anyway" per the request: `programs` is the exact array this
      panel already fetched for its own Programs table, just searched by
      (bank, number), no new bridge call. Both are gated to
      `isConfirmedTimbreProgramBank()`'s confirmed range (at the time, bank 0-3 /
      INT-A..D only -- **extended 2026-08-08 to 8 banks total, INT-A..D plus
      USER-A/D/F/AA, see the ARCHITECTURE entry below**)
      `EditorBridge::combiUsagesForProgram()`/`combiUsageCounts()` already use for
      the #CMB column -- outside that range, a Timbre's raw bank code isn't
      confirmed to mean the same thing as a Program's own `.bank` field at all, so
      showing a type/name for it would be a guess dressed up as a lookup, exactly
      what got flagged when a Combi showed `"Timbre 5: code 19 085"` with nothing
      else -- that's not a bug, it's the honest "don't know" case working as
      designed, and is the same reason a name/type can't safely be added for it
      either (mirrored in `mock_bridge.js`: one fake Timbre now deliberately matches
      a fake Program's bank/number so the new lookup has something to demonstrate
      in mock mode too).
  - **Indeterminate loading spinner (BUILT 2026-08-03)**: a pane-wide overlay
    (`.pane-loading`) shown for the duration of a file drop's base64-encode/decode+parse
    -- genuinely indeterminate, since no byte-level progress callback exists for that
    path yet (a real percentage bar would need the transfer itself restructured into
    chunks with progress events, a bigger follow-up, see Blind Spot #15).
  - **Global mode scope, when it's picked up (not started)**: intentionally narrow --
    for now, just pull the category name tables (Program's and Combi's, separately), not
    a general `GLB1` parse. Matches this project's "only extract what's currently
    needed" convention (see `docs/content/components/index.md`) -- other Global
    settings stay unparsed until something concrete needs them.
  - **Not decided, not scheduled**: no schema has been written, no SQLite
    dependency has been added, nothing here has touched `main`. This section
    exists so the reasoning survives even if this branch is set aside for a
    while -- update it in place as the exploration continues, rather than
    letting the thread live only in chat history.

--- NATIVE FILE DIALOG + PROGRESS (branch: explore/sqlite-patch-datastore, 2026-08-03, Phase 1 built) ---

A distinct thread of work from the SQLite exploration above (just landed on the same
branch) -- prompted by asking how the native side actually reads a file today, which
surfaced two real gaps: no working native Open/Save dialog (drag-and-drop is the only
mechanism, specifically *because* the native one is broken -- see Blind Spots), and no
real progress reporting (the loading spinner we built is necessarily indeterminate,
since the whole current pipeline is one monolithic base64-encode-in-JS /
base64-decode-and-parse-in-C++ step with no chunking at all).

  - **Root cause of the broken native dialog, confirmed by reading CHOC's own source**:
    `choc_WebView.h`'s `runOpenPanelWithParameters` delegate (triggered by an
    `<input type="file">` from inside the page) opens `NSOpenPanel` via
    `beginSheetModalForWindow:completionHandler:` -- a *sheet*, attached to the
    WKWebView's own window. That's the documented z-order bug. A directly-invoked,
    **app-modal** `runModal` call is a genuinely different code path -- not attached to
    any window at all, so there's no window for it to end up behind.
  - **BUILT (Phase 1)**: `src/platform/NativeFileDialog.h`/`.cpp` (new) -- macOS-only for
    now, calls `NSOpenPanel`/`NSSavePanel` directly via `choc::objc` (CHOC's own reusable
    Objective-C call helpers, `third_party/choc/choc/platform/choc_ObjectiveCHelpers.h`
    -- safe to include unconditionally, the whole file is `#if CHOC_APPLE`-guarded) and
    `runModal`, bypassing CHOC's own broken delegate entirely. `isNativeFileDialogSupported()`
    lets callers distinguish "not supported on this platform" from "user cancelled" (both
    would otherwise look like an empty result) -- Windows/Linux stub returns `false`/
    `nullopt` rather than untested `IFileOpenDialog`/`GtkFileChooserNative` code with no
    way to verify it here.
  - **BUILT (Phase 1)**: `EditorBridge::openFile()`'s body refactored into a shared
    private `openFileAtPath()`, reused by both the pre-existing `openFile(path)` (JS
    supplies the path -- still not wired to any UI control) and the new
    `openFileDialog()` (no args, calls `kronos::showOpenFileDialog()` then the same
    helper). Bound in `main.cpp`, and `pane.js` gets an "Open..." button next to each
    pane's dataset-select (opens into that specific pane, mirroring drag-and-drop).
    `mock_bridge.js` mirrors it with a `window.prompt()` stand-in, same spirit as its
    existing fabricated-data approach.
  - **Save dialog built but deliberately not wired to any UI yet**: `showSaveFileDialog()`
    exists (same mechanism, proven once Open works) but nothing calls it -- there's
    nothing meaningful to write yet. `moveEntry`/`copyEntry`/`setComment` only mutate the
    in-memory `setlists_` structs, never `data_` (no `putRecordBytes()`/encoder exists).
    Wiring a Save button now would either silently discard every edit (writing back
    unmodified original bytes) or need to be disabled/misleading -- worse than waiting.
  - **CONFIRMED WORKING in the real app (2026-08-03)**: the `runModal` fix does resolve
    the z-order bug -- the panel appears in front and a dataset loads successfully via
    "Open...". Blind Spot #11 updated accordingly. This was the actual gate for
    everything below.
  - **Drag-and-drop-to-open REMOVED (2026-08-03), now that "Open..." works**: the
    file-drop listeners (`dragenter`/`dragover`/`dragleave`/`drop` for *files*, as
    opposed to the still-present Setlist row drag-and-drop, which is unrelated and
    untouched) are gone from `pane.js`, along with `arrayBufferToBase64()`, the
    `EditorBridge::openFileBytes()` bridge method, its `main.cpp` binding, and the
    hand-rolled `decodeBase64()` helper -- all fully unreachable once "Open..." is the
    only way in, removed rather than left as dead code (per this project's usual
    convention). `mock_bridge.js`'s fake `openFileBytes` removed too; its
    no-native-bridge-detected check now looks for `window.openFileDialog` instead.
    `.pane.drag-over` (and the now-pointless `border: 2px dashed transparent` on `.pane`
    that only existed to support it) removed from `style.css`. The `.view-hint` text and
    this bridge's own doc comments updated to stop describing a mechanism that no longer
    exists.
  - **Can't open the same dataset twice (BUILT 2026-08-03)**: `openFileAtPath()` now
    checks `m_datasets` for an existing entry whose `displayName` (which, for every path-
    based open, *is* the real path) exactly matches before loading anything -- if found,
    returns that dataset's existing info (`alreadyOpen: true`) instead of loading a
    second redundant copy. This was only feasible once every open went through a real,
    stable path (drag-and-drop never had one to compare against, which is exactly why
    this wasn't attempted before). `pane.js` logs a distinct "already open" message when
    this happens, but otherwise needs no special handling -- `loadDataset()` just shows
    whichever `datasetId` came back either way. `finishOpen()` and this new check share
    a `datasetResultValue()` helper so the `{datasetId, displayName, setlistCount}` shape
    is built in exactly one place.
  - **Verified**: compiles and links clean (confirms `choc::objc` + the existing
    `-framework Cocoa`/`-framework WebKit` link flags are sufficient, no new link step
    needed), app launches without crashing, `ctest` unaffected (no `PcgFile`/decoder
    changes in Phase 1), all JS syntax-checked, a full grep swept for any leftover
    reference to the removed drag-and-drop/`openFileBytes` code (none found).
  - **"Open..." moved from per-pane to a single topbar button (2026-08-03,
    frontend-only, no C++ changes)**: opening a dataset was never really "for" a
    specific pane (a dataset is decoupled from panes -- see `EditorBridge.h`), so having
    two identical buttons was redundant. `index.html`'s `.topbar` now holds the one
    `.open-file-button` (left side, `h1` flows after it) plus a `.topbar-loading`
    spinner; `pane.js`'s per-pane button/spinner markup and click handler are gone,
    replaced by two small exports (`loadDataset`, `isEmpty`) that `app.js`'s new global
    click handler uses to land a freshly-opened dataset in the first empty pane (A
    checked before B); if both panes already show something, the dataset still becomes
    selectable from either dropdown via the usual `refreshDatasets()` broadcast, just
    not auto-shown. The same-path dedup (`alreadyOpen`) already existed in
    `EditorBridge::openFileAtPath()` from the change above -- confusion about "still
    being able to open the same file twice" turned out to be testing against a stale
    already-running process (native code had changed but the process hadn't been
    relaunched), not a real gap; `mock_bridge.js`'s fake `openFileDialog()` now mirrors
    the same dedup-by-displayName behavior for consistency in plain-browser mode.
    `datasets.js`'s `populateDatasetSelect()` now labels each option `#<id> — <full
    path>` instead of just the bare path, so the id and the complete name are both
    always visible, not just whichever was picked out via truncation/CSS ellipsis.
  - **Phase 2, designed but not built -- only once Phase 1's dialog fix is confirmed
    working**: chunked reading with real progress, reported natively -- `PcgFile::load()`
    gains an optional `std::function<void(size_t,size_t)>` progress callback (seek for
    total size upfront, read in fixed chunks, e.g. 4MB, invoking the callback after
    each). The read runs on a background `std::thread` (so it can't block the WebView);
    progress and the final result both cross back to the main thread via
    `choc::messageloop::postMessage()` (confirmed thread-safe for exactly this use, see
    `choc_MessageLoop.h:67`), which then calls `WebView::evaluateJavascript()` to push a
    `window.__onImportProgress(percent)` / `window.__onImportComplete(result)` call into
    the page -- the first *native-initiated* event this bridge will have used, versus
    every existing method's JS-initiated request/response shape. Only the final
    `m_datasets` insert happens on the main thread -- the read/parse itself touches no
    shared state, so it's safe to run in the background. `openFileDialog()`'s bound call
    becomes fire-and-forget (returns immediately once a path is chosen) rather than
    blocking for the whole read. This is *not* built yet.

--- EXPLORATION: PCG TOOLS FEATURE COMPARISON (2026-08-14, NOT DECIDED) ---

The project's own Overview page now names the gap this app is meant to close: PCG Tools
(Michel Keijzers, hosted at kronoshaven.com/pcgtools/) is a real, capable Windows-only
librarian/editor that's effectively unmaintained. Worth actually checking the comparison
holds up feature-for-feature, not just asserting it. Went through PCG Tools' own published
feature list (kronoshaven.com/pcgtools/) point by point against what this app does today.
Triaged into three buckets -- not a commitment to build anything, just recorded so the
gaps are deliberate choices, not accidental blind spots.

**Already have (some arguably better than a static list-based tool)**:
  - Loading/navigating Programs, Combis, Set List slots -- plus live cross-link jump
    buttons everywhere one references another, with per-pane Back/Forward history
    (PCG Tools has no equivalent to this -- it's a list/editor, not a browser with
    navigation).
  - Set List slot moving/sorting -- real drag-and-drop reorder/insert AND A-Z/Z-A physical
    sort, arguably more capable than PCG Tools' plain "move/sort."
  - Copying Programs between files (drag-and-drop, cross-dataset).
  - Editing Set List slot names/Comments, including multi-line Comments (`\r\n`) -- matches
    PCG Tools' own "editing set list slot descriptions with use of Return characters."
  - Opening multiple files simultaneously (any number of datasets, either pane can show
    any of them).
  - Finding duplicate Programs (byte-exact hash) -- and, unlike PCG Tools' list-only
    approach, actually resolving a duplicate group in the UI (keep one, clear the rest,
    repoint every reference) -- see entries 31-33 above.
  - Basic `.SNG` file support (same parser, same UI).

**Missing, worth looking at later** (real gaps, not obviously out of scope):
  - **Renaming Programs and Combis** -- Set List slot names are editable; Program/Combi
    names are not. A real, surprising gap given how core renaming is to cleanup work.
  - **Combi duplicate detection** -- `findDuplicatePrograms()`/`CombiInfo` deliberately has
    no `contentHash` field ("duplicate detection was only requested for Programs" --
    `PcgFile.h`'s own comment). Same mechanism could extend to Combis if wanted.
  - **Reordering Timbres within a Combi** (move up/down) -- Combi Timbres are read-only
    except for the new duplicate-resolution repoint (which changes a reference, not
    position). PCG Tools has this.
  - **Moving/sorting Programs and Combis within their own banks** -- only Set List slots
    have real reordering; Programs only have cross-slot *copy*, Combis have neither.
  - **"Compact empty slots to the end"** for Program/Combi banks specifically -- Set Lists
    already get this as a side effect of A-Z/Z-A sort; Program/Combi banks have no
    equivalent operation at all.
  - **List export** (CSV/text/HTML of bank usage, Program-to-Combi/Set-List cross-
    references) -- the data already exists and is shown interactively (Program usage rows,
    Combi Set List badges); exporting it as a static reference sheet is a relatively small
    incremental step on top of what's already built, and fits this project's own stated
    motivation (auditing/cleaning up a big backup) directly.
  - **Cross-file Set List slot copy** -- currently deliberately blocked (a slot's Program/
    Combi reference is a raw bank/number pointer, meaningless in a different file's bank
    layout without translation) -- PCG Tools apparently allows this; would need real
    thought about what "translate the reference" even means before attempting it, not a
    quick fix.
  - **Drum Kits** -- `DKT1` chunk exists in the container format but is entirely
    unparsed/unexplored (see [The file format](/format)'s open questions). PCG Tools
    navigates them; this app doesn't parse them at all yet.

**Deliberately out of scope / not planned** (silently ignored until now -- now explicit):
  - **Other Korg workstation models** (Krome, Oasys, etc. -- PCG Tools supports several;
    this project's own name/scope is Kronos-specific, and nothing suggests broadening
    that).
  - **Cubase-specific patch list export** -- too tool/DAW-specific a format to be worth
    building for this project's own stated goals, versus the more general list-export idea
    above.
  - **"Converting" Programs/Combis between models** -- PCG Tools explicitly does NOT do
    this either ("Copying... not converting"), so there's no gap here at all, just
    confirming the two projects agree on scope.

Not acted on yet -- this is a triage/comparison record, not a build plan. Worth revisiting
before picking the next feature to build.

--- EXPLORATION: CREATING A DATASET FROM NOTHING, AND WHOLE-BANK PROGRAM REORDER (2026-08-14, NOT DECIDED) ---

Two questions asked directly, answered here rather than guessed at.

**Can we synthesize a brand-new, empty dataset (Set Lists + a HD-1 bank + an EXi bank +
a Combi bank) without loading a real Kronos backup first? FURTHER INVESTIGATION
REQUIRED -- not confident enough yet, for real, specific reasons, not just caution:**
  - What we DO have solidly: real "Init Program"/"Init EXi Program" template bytes for a
    blank Program slot, both engine types (`resources/Init-Program-HD1.raw`/
    `Init-Program-EXi.raw`, entries 31-33 above) -- and an extensively-exercised
    "genuinely empty Set List slot" shape (every drag-and-drop/sort/copy operation
    already reads and writes these for real).
  - What we DON'T have: no extracted or verified **blank Combi** template at all --
    every Init Program effort so far was Programs-only. The chunk header's own `dwX`
    field ([The file format](/format) open question #1) has never had its *meaning*
    confirmed, only its position/width -- fine when copying it through unchanged from
    an existing valid file, not fine if we'd have to invent a value from nothing. The
    file-header **checksum flag** (open question #11) reads "checksum present" in our
    one real sample, but where that checksum would actually live and how it's computed
    has never been investigated -- if real hardware validates it, a synthesized file
    could be silently rejected. Whether a real backup can legally *omit* a bank at all
    is itself still an open question (#13), so we don't even know if "an empty PRG1
    bank with zero records" is a well-formed thing a real unit accepts.
  - Most fundamentally: every real-hardware verification this project has ever done
    started from an already-valid real file and either just *read* it, or made a
    *small edit* to already-valid bytes (see the User Guide's own "Save As, then load
    onto a Kronos" testing workflow). This project has never tried building a whole
    file's bytes from nothing and having a real Kronos accept it as a valid backup --
    that's a different, larger act of trust than editing one field of a file that was
    already known-good, even where every individual piece is well understood.

**Can we A-Z/Z-A reorder Programs within one bank, like Set Lists already do? Yes,
architecturally -- the primitives already exist, and the real challenge is exactly the
one flagged when asking: repointing every reference, file-wide, not just within the
bank.**
  - The key difference from Set List sorting: a Set List slot has no INCOMING
    references (nothing else in the file points at "Set List 5, slot 12" specifically),
    so `sortSetlist()` is a pure, local, 128-record shuffle. A Program is a heavily
    *referenced-by* target -- every Set List slot across all 128 lists that points at
    it, and every Combi Timbre across every Combi that references it (via the raw-code
    translation, see §6.2), would need to be found and repointed to its new position.
    Reordering a whole bank typically moves most of its records, not just two swapping
    -- so this is the same repointing mechanism `resolveDuplicates()` (entries 31-33
    above) already proved out, just applied to potentially all 128 Programs in one
    bank at once instead of one duplicate.
  - Real shape this would take: (1) snapshot all 128 records' raw bytes up front, same
    "read everything before writing" discipline `sortSetlist()` already uses so a
    record about to move never races its own read; (2) compute an old-position ->
    new-position mapping (same alphabetical/empties-at-the-end convention as Set List
    sort); (3) write all 128 records into their new positions; (4) sweep every Set List
    slot and every Combi Timbre reference in the *entire file* and repoint any hit
    against the mapping.
  - Not a reverse-engineering unknown like the question above -- no blocking "do we even
    know how" gap, just real, substantial engineering (and worth validating performance
    on a large real file before committing to it, though the existing usage-scanning
    code this app already runs on every load suggests it'd be fine).

Neither of these is being built now -- recorded so the reasoning isn't lost, matching
this project's own "note it, don't guess, don't silently build it either" pattern.

--- BLIND SPOTS / STILL OPEN (compacted 2026-09-30) ---

Only what is genuinely open. Every resolved/built entry (App/UI #8-#111,
the old Format list, CLEAN UP) is archived verbatim, same numbers, in
`STATE-ARCHIVE.md` -- one-line index at the end of this section. Re-checked
against the code and docs on 2026-09-30; items later work had settled
(e.g. #18 "n/a" Combi counts, #20/#24/#27's unconfirmed Timbre codes --
all 20 banks confirmed by #29/#30) are not repeated here. Older text in
this file that cites "App/UI Blind Spot #N" / "Blind Spot #N" means entry N
in STATE-ARCHIVE.md; "Format Blind Spot #N" means the old Format list,
also archived there (its still-open items now live in the format doc's §8).

File format -- canonical list: `docs/content/format/index.md` §8 (not
duplicated here). Open there as of 2026-09-30: #1 chunk header `dwX`
meaning; #3 SBK1 +17 bits 0-2; #5 DKT1/WSQ1/GLB1/DPI1/INI1 unexplored
(now also means Drums-mode Programs' samples are unknown -- Drum Kits
carry their own sample UUIDs); #6 `.SQS` dialect; #7 leading spaces in
Comments; #9 Song-type slot never seen; #10 a possible 21st bank; #11
header checksum; #12 second SLS1/PRG1 sequence; (#13 bank = file
position: resolved 2026-11-15 by DIV1, entry #121); #14 Init template
written into another bank; #15 KARMA Switch/Fader Name-IDs on copy (GE Number itself settled 2026-11-15, format doc §6.4: 0-2047 built-in presets, 2048+ = User GE bank U-A from a `.KGE` file); #16
sample-bank references (§5.8's unverified points); #17 Set List name /
Comment length limits on real hardware.

App / UI:
  - Full real backup load -> edit -> save -> load on real hardware is not
    recorded as verified (only a minimal generated file was, #9); ties to
    format §8 #11 (checksum).
  - Import progress is an indeterminate spinner, not a percentage (#15).
  - Linux/Windows halves of the CHOC window-close patch never compiled or
    run (#71). macOS `.app` bundle launch with command-line files untried
    (#109).
  - Cosmetic: possible Internals padding-top mismatch (#19).
  - Sibling reference CHOC project never linked in (#12).
  - A deliberate end-to-end pass over drag-swap/drag-copy and the Set List
    picker was never recorded (#10) -- likely superseded by daily use and
    the drag fixes in #57/#73/#79; confirm and close.
  - Cross Dataset sidebar (frozen, #105): the old stale-state cause is a
    theory, only addressed by the rewrite (#100); tables do not show the
    sample icon yet (#110).

To check on real hardware (owner, noted 2026-09-30):
  - ~~Sample bank UUID stability~~ ANSWERED 2026-12-09: K1, K2, K3 are three
    independent units (owner) and all reference the JB bank with the same
    UUID as its 2021 KSC -- the UUID belongs to the bank (format doc §5.8).
  - PRELOAD.KSC lists only part of each EXs library (e.g. 70 of EXs3's 202
    multisamples): is that what is loaded on the unit (partial EXs load)?
  - K1_20260418.PCG: are the Programs that play "Smp: Old RAM" (Sampling-
    mode memory) really the owner's own sampled sounds? Counting Old RAM as
    user samples (orange icon, entry 110) added 30 orange Programs on top of
    the 14 on generated KSC bank UUIDs: mainly **U-AA** 034, 112-124 (e.g.
    "STWAY STEREO PIANO", "KURZY TRIPLE PIANO", "CLAVY RHODES") and
    **U-BB** 005, 006, 049-054, 058 (e.g. "KURZY CLAS PIANO", "SEQCOVER",
    "Women Choir Aahs"), plus U-D 076/077/103/104/107/108 and U-CC 087. If
    they are not user samples, drop OldRam from `hd1PlayedSampleSources()`'s
    `user` case.
  - Combi Timbre MIDI channel (noted 2026-10-11; decoded and shown in the
    Combi Timbre list as "Ch N"/"Gbl", format doc §6.1):
    - K1_20260418.PCG, Combi **U-A 001** "Separate Ways": Timbres 1+2 store
      raw 1, Timbres 3+4 raw 2, Timbre 5 raw 3. Korg's table says raw 0 =
      channel 1, so the app shows Ch 2 / Ch 2 / Ch 3 / Ch 3 / Ch 4. Does the
      Kronos show the same channels? If it's off by one, fix
      `formatTimbreChannel()` (pane-combi-editor.js).
    - Find a Timbre set to "Global" on the unit and confirm it stores raw 16.
    - About 16,300 Timbres per K1/K2 file are on and point at INT-A 000
      (Program 0/0); since 2026-10-11 the Combi Timbre list shows them (it
      hides Off Timbres only). Are they really used, or placeholders that
      don't sound -- e.g. on a channel nothing plays? Example: U-A 000
      "I dont wanna miss a thin" Timbre 4 (INT-A 000, on, Volume 118, raw
      channel 4). If they're placeholders, find the field that tells them
      apart before filtering them again.
    - Related, not changed: the Programs table's #CMB/usage counts still
      ignore Program 0/0 Timbres (`TimbreRef::isDefault`), so INT-A 000's
      Combi usage is undercounted if those Timbres are real.
  - Program moves / "Compact bank" (noted 2026-10-11; `compactProgramBank()`
    gives byte-for-byte the same result as the existing single moves):
    - Save a compacted bank (K1: U-G, U-EE and U-GG have gaps) and load it
      on the Kronos -- do the moved Programs play and appear in order?
    - Record header bytes 0-3 travel with each Program (format doc §5.7:
      slot 0 holds counter-like values). Does the unit care when a
      different record lands in slot 0?
    - A Program's Drum Track Program reference (bytes 2692-2693) is never
      repointed by any move. Its bank byte numbering isn't decoded (values
      16/24/25 in PRELOAD.PCG). Does a Drum Track still play the right drum
      Program after its target moved?
  - Set List name-record markers (noted 2026-10-11, entry 116): before that
    date, Sort and moves into/out of slot 0 carried slot 0's `28 0f 01 00`
    marker to another slot. Does the Kronos still load such a file with the
    right Set List boundaries? Files saved after the fix keep every marker
    in place -- a sorted + compacted Set List loading correctly on the unit
    would confirm the fix end to end.
  - Setlist header menu on the device (noted 2026-10-11, entry 116): in a
    copy of K1, use Compact Setlist, Copy entire Setlist to opposite, Copy
    entries from Setlist to opposite (with a filter on, including slot 0)
    and Reset entries, save, load on the Kronos. Check: every Set List shows
    its own name and its songs start at slot 000; the copied/compacted songs
    play the right Program/Combi with their Color/Volume/Comment; the other
    Set Lists are unchanged.

Deferred on purpose (recorded when the related work shipped):
  - Init Combi records differ by 40+ unexplained bytes across banks, so
    there is no shipped Init Combi template (#34).
  - EXi2 "Algorithm Type" (a second layered EXi engine) not decoded (#51).
  - Combi cross-dataset duplicates (#89) and a Setlist comparison across
    files (#91).
  - Individual names for the fields folded into "Mixer" in Combi
    divergence descriptions (#93).
  - Generic put: Program/Combi now share `putRecordBytes()` (#111);
    Song/Name record puts are still separate (#43).
  - SGX-2 parameter offsets -- private repo (#53).

Docs clean-up:
  - `docs/README.md` points at the Overview page, while CLAUDE.md calls
    `docs/content/format/index.md` the canonical format reference -- kept
    as edited by the owner's choice; reconcile one way or the other (old
    CLEAN UP #2). (Old CLEAN UP #3, stale `pane.js` references in
    `docs/content/components/index.md`, fixed 2026-09-30.)

Archived entries (full text in STATE-ARCHIVE.md):
  #8 [NOTE] Leading spaces reportedly disappearing from Comment text somewhere in the round-trip
  #9 [BUILT + hardware-CONFIRMED for a minimal file, 2026-08-06] save-to-disk (PcgFile::save()); full-backup round trip still open
  #10 [NOTE] drag-swap/drag-copy + Set List picker never given a deliberate end-to-end pass (since in daily use, see #57/#73/#79)
  #11 [RESOLVED, 2026-08-03] the NSOpenPanel-behind-the-window bug was specifically in CHOC's own WebView-triggered delegate...
  #12 [NOTE] sibling reference CHOC project (conventions/CI) never linked in
  #13 [RESOLVED] CI exists: hugo.yml (docs) + native-build.yml (macOS arm64/Intel, Linux, Windows)
  #14 [RESOLVED, 2026-08-01] committed test infrastructure now exists on both sides
  #15 [PARTIALLY RESOLVED, 2026-08-03] an indeterminate spinner now covers the pane while a dropped file's base64-encode/decode+parse ...
  #16 [RESOLVED, 2026-08-01] the Library view has now been clicked through end to end in the real app (see the Datasets entr...
  #17 [RESOLVED, 2026-08-02] drag-and-drop file loading
  #18 [RESOLVED by #30, 2026-08-08] Duplicates showed "n/a" Combi counts outside the then-confirmed Timbre banks
  #19 [Cosmetic, low-priority, unconfirmed] possible padding-top inconsistency in the Internals pane (2026-08-08)
  #20 [RESOLVED, 2026-08-10] USER-A/D/F/AA's kConfirmedTimbreBanks file-order indices (PcgFile.cpp and its frontend mirror, ...
  #21 [RESOLVED, 2026-08-11] entry 20 above turned out to be incomplete
  #22 [RESOLVED, 2026-08-11] reported immediately after entry 21 shipped
  #23 [BUILT, 2026-08-12] two Combi-panel UI features, both requested directly
  #24 [RESOLVED, 2026-08-12] three more Combi Timbre raw bank codes confirmed directly against real Combis in setlist_test_2...
  #25 [RESOLVED, 2026-08-12] a genuinely new category of Combi Timbre raw bank code confirmed
  #26 [RESOLVED, 2026-08-12] four more permanently-indexless Combi Timbre raw bank codes confirmed the same way as GM (entry...
  #27 [Diagnostic pass, 2026-08-13] scanned every Combi Timbre in all 5 real sample .PCG files for raw bank codes not yet in kConfi...
  #28 [RESOLVED, 2026-08-13] g(5)/g(6)/g(7)/g(9) (codes 11/12/13/15) confirmed the same permanently-indexless way as GM/ G(1...
  #29 [RESOLVED, 2026-08-14] the project owner re-checked the exact same real Combi (I-A 000 "K-Lab: Katja's House" Timbre 7...
  #30 [RESOLVED, 2026-08-14] USER-FF (raw code 29) confirmed via a real Combi (U-A 090 "Days like this" Timbre 1/2, program=...
  #31 [BUILT, 2026-08-13] resources/Init-Program-HD1.raw and resources/Init-Program-EXi.raw
  #32 [BUILT, 2026-08-13] the Duplicates-panel write path entry 31 above was extracted for
  #33 [RESOLVED, 2026-08-14] two real bugs found after using entry 32's feature for real: (a) resolving a duplicate only ref...
  #34 [BUILT, 2026-08-14] Combi rearrangement
  #35 [BUILT, 2026-08-14] Combi copy, a fourth Combi rearrange gesture alongside entry 34's swap/move-within-bank/move-to...
  #36 [RESOLVED, 2026-08-14] real-world use surfaced two bugs and one column-width complaint after entries 34/35 shipped, al...
  #37 [BUILT, 2026-08-14] cross-dataset Combi copy, with Program dependency resolution
  #38 [FIXED, 2026-08-14] files could not be loaded at all unless they contained at least one Set List
  #39 [BUILT] Shift+Cmd+click, a second cross-pane jump gesture alongside plain Shift+click (toOpposite, all ...
  #40 [BUILT, 2026-08-15] cross-dataset Combi copy's unresolved-Program picker gained exact-slot placement
  #41 [FIXED, 2026-08-15] every "is this Program slot free" check in the whole app used name.empty()
  #42 [IDEA, NOT DECIDED, 2026-08-15] a persistent log file to capture exceptions, plus a new header button (left side, beneath the r...
  #43 [BUILT, 2026-08-15] "Unload" a dataset (per-pane header, between the dataset dropdown and "Save As..."), the first ...
  #44 [BUILT, 2026-08-15] EditorBridge no longer formats any value to a display string
  #45 [BUILT, 2026-08-15] category tabs (Setlist/Programs/Combis/ Duplicates) grey out and become unclickable when the cu...
  #46 [BUILT, 2026-08-15] error messages now show as a red toast (showToast(message, {isError: true}), Bulma's semantic -...
  #47 [FIXED, 2026-08-15] the cross-dataset Combi copy panel's per-bank slot dropdowns (entry 40) didn't behave as a radi...
  #48 [BUILT, 2026-08-15] PcgFile::swapPrograms()
  #49 [FIXED, 2026-08-15] Unload's "unsaved changes" confirmation never appeared for a dirty dataset
  #50 [BUILT, 2026-08-15] cross-dataset Combi copy now warns about Timbre references it can't identify at all, instead of...
  #51 [CONFIRMED + BUILT, 2026-08-16] which specific EXi synthesis engine (AL-1/CX-3/STR-1/MS-20EX/PolysixEX/MOD-7/SGX-2/EP-1) an ind...
  #52 [RENAMED + SPLIT, 2026-08-16] the Setlist row editor's codec family, per direct request ("I do not like the names of the JS f...
  #53 [BUILT + VERIFIED, 2026-08-16] multi-window scaffolding
  #54 [REFINED, 2026-08-16] the SGX-2 window is now opened per-Program, not via a single generic topbar button
  #55 [REPO SPLIT, 2026-08-16] per direct request ("maybe this is too much effort for a free open source version")
  #56 [MOVED INTO THE PRIVATE SUBMODULE, 2026-08-16] the SGX-2 window-opening code (previously in this repo's own main.cpp, entry 53/54) now lives e...
  #57 [BUILT, 2026-08-20] Setlist slot copy-over ("on" drop zone) is now save-durable across two DIFFERENT Set Lists in t...
  #58 [BUILT, 2026-08-20] "Reset entry"
  #59 [FIXED, 2026-08-21] third_party/choc/choc/gui/choc_WebView.h's macOS WKWebView setup only ever set the legacy devel...
  #60 [FIXED, 2026-08-21] SyntaxError: Can't create duplicate variable: 'litHtmlPromise' -- only visible once entry 59 ab...
  #61 [RESTRUCTURED, 2026-08-21] the User Guide (docs/content/guide/) split from one flat page into a generic overview (_index.m...
  #62 [BUILT, 2026-08-23] real distribution, in two parts, both prompted by testing the actual published v0.1.0/v0.1.1 re...
  #63 [BUILT, 2026-08-23] choc::ui::WebView::Options::enableDebugMode (main.cpp) now off for Release builds
  #64 [FIXED, 2026-08-23] the v0.1.2 tag's release job failed outright (not just skipped)
  #65 [FIXED, 2026-08-23] reported directly, "You can't use this version of the application 'kronos_editor' with this ver...
  #66 [FIXED, 2026-08-24] reported directly, the real v0.1.4 arm64 release refused to open at all on macOS Sequoia (15.7....
  #67 [BUILT, 2026-08-24] "Duplicates" now covers the inverse question too, per direct request
  #68 [BUILT, 2026-08-25] follow-up to #67 above, per direct 4-part request
  #69 [BUILT, 2026-08-25] same-day follow-up to #68 above, confirmed working by the project owner ("Itried it and it work...
  #70 [BUILT, 2026-08-25] same-day follow-up to #69 above, from two more pieces of direct feedback
  #71 [BUILT, 2026-08-26] two more pieces of direct feedback on #70's resolve picker, plus a substantial new feature
  #72 [FIXED, 2026-08-27] Duplicates panel scrolling + resolve picker follow-ups to #71
  #73 [FIXED, 2026-09-04] two Combis-table drag-and-drop bugs
  #74 [BUILT, 2026-09-04] Combi "Reset entry"
  #75 [FIXED, 2026-09-04] "Combi copy not working, no plus sign appears with neither key combination"
  #76 [FIXED, 2026-09-04] "Hamburger Menu misses in opened editor, CTRL+click open menu but nothing happens"
  #77 [REFACTORED, 2026-09-04] same-day follow-up to entry 76: two direct pieces of feedback
  #78 [BUILT, 2026-09-04] same-day follow-up, per direct request ("make sure PROG works exactly in the same way..
  #79 [FIXED, 2026-09-04] same-day follow-up to #78: "PROG move still does not work" + "COMBI shows the insert-position b...
  #80 [FIXED, 2026-09-04] "COPY shows repointing messages"
  #81 [CHANGED, 2026-09-04] PROG copy message parity with COMBI, and a second piece of feedback
  #82 [BUILT, 2026-09-04] two pieces of direct feedback bringing Setlist up to the same rules Programs/Combis already fol...
  #83 [FIXED, 2026-09-04] closing the gap entry 82 explicitly flagged the same round: PcgFile::sortSetlist()'s "empty slo...
  #84 [CHANGED, 2026-09-05] moved the Combis tab between Setlist and Programs (pane.js, a plain <li> reorder, direct reques...
  #85 [BUILT, 2026-09-05] a Usage Guide window
  #86 [BUILT, 2026-09-05] a public Release Notes page (docs/content/release-notes/index.md, weight 7
  #87 [FIXED, 2026-09-05] reported directly that a push wasn't producing the expected new Hugo nav item
  #88 [BUILT, 2026-09-07] hardened the shippable (resource-embedding) build
  #89 [BUILT, 2026-09-11] cross-dataset Program duplicate finder
  #90 [FIXED, 2026-09-11] a real, reported crash (EXC_BAD_ACCESS inside choc::ui::WebView::evaluateJavascript, hit while ...
  #91 [BUILT, 2026-09-19] "Compare two files"
  #92 [BUILT, 2026-09-20] readable Combi divergence descriptions
  #93 [REFINED, 2026-09-20] the owner added two real Kronos backups specifically to test entry 92 against real data (K1_202...
  #94 [BUILT, 2026-09-20] resolving a Combi divergence for real, per direct RFC spec
  #95 [UI POLISH, 2026-09-20] entry 94's resolve rows, refined per direct request
  #96 [FIXED + BUILT, 2026-09-20] a real bug reported directly ("the hover color in the sidebar is orange, in setlist its a dark ...
  #97 [DOCS, 2026-09-20] two doc updates, per direct request
  #98 [DOCS, 2026-09-21] entry 97 only added the cross-dataset tools (entries 89-96) to the IN-APP Usage Guide, per that...
  #99 [BUILT, 2026-09-25] "Find Differences": content-keyed, slot-independent set difference between two files (Programs)
  #100 [REVISED, 2026-09-26] Cross Dataset sidebar rewrite after it got stuck with a third dataset
  #101 [BUILT, 2026-09-26] Cross Dataset "Compare COMBI" mode; toggle Duplicates | Differences | Compare PROG | Compare COMBI
  #102 [FIXED, 2026-09-26] Cross Dataset: "Differences" error and related fixes
  #103 [BUILT, 2026-09-26] Cross Dataset: only the result area scrolls, collapsible sections
  #104 [DOCS, 2026-09-26] Hugo cross-dataset guide page rewritten to match entries 99-103
  #105 [FROZEN, 2026-09-26] Cross Dataset sidebar frozen after three last tweaks
  #106 [BUILT, 2026-09-26] Tabulator for all Cross Dataset tables (sort + per-column filters)
  #107 [BUILT, 2026-09-26] Cross Dataset: Differences category dropdown, fill-height tables
  #108 [CHANGED, 2026-09-26] Cross Dataset: outer collapsible removed
  #109 [BUILT, 2026-09-26] files given on the command line open as datasets at startup
  #110 [BUILT, 2026-09-28] sample (waveform) icon for Programs that play a user sample bank (KSC)
  #111 [REFACTORED, 2026-09-29] duplication cleanup: Timbre bank table, PcgFile record helpers, bridge name collisions
  #112 [BUILT, 2026-10-01] Cross Dataset filter dropdown in the PGM/COMBI panes (all four modes), shared result store, PcgFile::editCount()
  #113 [BUILT, 2026-10-02] screenshot scenes: `kronos_editor --scene <file>` regenerates all 17 app screenshots (Hugo docs + README), byte-identical run to run (docs/screenshots/)
  #114 [BUILT, 2026-10-02] one Cross Dataset Find runs all four searches; resolve keeps the panes' filter picks
  #115 [BUILT, 2026-10-11] Reset all entries, Combi Timbre MIDI channel + vol 0, Duplicates keep-click + bank-pair bulk resolve + Combi reset, empty slots out of Duplicates, Compact bank
  #116 [BUILT, 2026-10-11] Setlist header menu (copy entire/entries to opposite, reset entries, compact), "Copy all" button removed, Set List name marker kept per slot (bug fix)
  #117 [BUILT, 2026-10-11] "Print Setlist…": leadsheet HTML (2 A4-landscape pages per A4 sheet) opened in the default browser; SET BREAK / GIG marker slot names (macOS only)
  #118 [BUILT, 2026-10-11] Setlist row menu "Reset to SET BREAK…" / "Reset to GIG…" (slot 000, date input); print layout: slot number as last column, comments 15pt
  #119 [FIXED, 2026-10-11] Setlist "Reset entries" took ages: one native call (PcgFile::resetSetlistSlots) + one table refresh -- 128 slots in 68 ms
  #120 [FIXED, 2026-10-31] Set List Program slot bank is a raw bank CODE (format doc §4.3/§6.2), not a file-order index: K1/PRELOAD.PCG Preload slot 10 showed "24 039" instead of U-AA 039 "Human Beat Box Kit"; USER-A..C slots resolved to USER-EE..GG names in 20-bank files, and repoints wrote the index into the byte. Fixed in readSlotParams() (SlotParams::rawBankCode + translated bank) and repointOneSetlistSlot() (both swap loops now use it); bridge sends rawBankCode/bankName (GM etc.); testSetlistProgramBankIsRawCode(). Hardware check of slot 10 = U-AA 039 still to be confirmed by the owner.
  #121 [FIXED, 2026-11-15] Bank numbers come from DIV1's bank masks (format doc §2.1), not chunk file order: Narf "Ultimate Covers" leaves out USER-G (bank 12) in the middle, so USER-AA..FF showed as USER-G..EE, USER-FF/GG looked absent, its Combi bank showed as INT-A (really U-G/U-F) and 225+31 Timbre references hit a missing bank / Init Programs. PcgFile: readBankMasks()/bankNumbersOf(), bank-location vectors indexed by bank with `present`; absent banks skipped by programBankTypes()/programBankInfo()/combiBankInfo(), rejected by bankLocation(); no DIV1 or a mask that doesn't count the chunks -> file order as before. Internals pane caveat removed. testBankNumbersFromDiv1() (real Narf DIV1 bytes); smoke run over all 17 real PCGs: mask = chunk count in each, full backups unchanged.
  #122 [BUILT, 2026-11-15] KARMA GE shown as information (format doc §6.4): Program expanded row "KARMA GE: 652 Analog Velvet 2", Combi expanded row lists Modules A-D that run or set a GE (Run off dimmed, "not running"); a User GE (2048+ = U-A slot, from a .KGE) is accent-coloured with a tooltip. KarmaDecoder.h (shared by both decoders), ProgramInfo::karmaGe, CombiInfo::karmaModules, bridge karmaGe/karmaModules, frontend/karma-ge-names.js (2,048 preset names from Korg's Voice Name List PDF). testDecodeKarma(); headless mock-UI check; Narf "Money For Nothing" = U-F 068, Module A 652, not running. Hardware check pending: that Combi's Module A shows "Analog Velvet 2" on the unit. No GE table per pane yet (needs a KGE reader; see the 2026-11-15 discussion).
  #123 [BUILT, 2026-11-15] Program sample info ("ID and name", format doc §5.8): the Program's expanded row lists each playing zone -- ROM/EXs with number and name, user banks by UUID + MS number (name needs the KSC, not read yet), Sampling RAM by number; Drums modes say "plays Drum Kits -- not decoded". kronos::hd1PlayedMultisamples() (the one zone walk; hd1PlayedSampleSources() now uses it), getProgramUsage() "samples", frontend/multisample-names.js (ROM + 10 EXs libraries from Korg's VNL, 694/694 EXs names match JBS/K1/PRELOAD.KSC). Found on the way: a stereo ROM/EXs reference counts the library's stereo pairs only (270/270 factory refs fit), unlike a user bank's -L number. Tests in testMultisampleBankReferences(); headless mock-UI check.
  #124 [FIXED, 2026-12-02] Saved PCGs had stale bank checksums (format doc §1.3): the Kronos loaded K2_20261202.PCG with "File not found" and without the new Combi U-G 127 "Money For Nothing". The low byte of dwX in MBK1/PBK1/CBK1/DBK1/WBK1/GLB1 = content byte sum mod 256 (369/369 unedited chunks in 18 PCGs); PcgFile::save() now refreshes them (updateChunkChecksums(), only with header flag 1). The file resaved = the same file with exactly 3 bytes changed; an unedited file still saves byte-identical. testSaveUpdatesBankChecksums(). Repaired copy JBS/K2_20261202_fixed.PCG -- hardware check pending. Closes format §8 #11; App/UI blind spot "full backup round trip" gets its first real test with that file.
  #125 [FIXED, 2026-12-02] Combi "Reset all entries" left the bank's last "Init Combi" (often the last slot, sometimes the one before) unreset: resetCombi() only took an exact "Init Combi" donor other than the slot itself, and every reset renames its slot "- Init Combi -", so a bulk reset used up its donors. findBlankCombiDonor() (shared by resetCombi() and moveCombiToBank(), which had the same copy of the search) accepts "- Init Combi -" too (same blank bytes, renamed) and lets a blank slot donate to itself. Test in testResetCombi().
  #126 [BUILT, 2026-12-06] Cross-dataset Combi copy panel (combi-cross-dataset-panel.js), owner's refactor: the "Timbres" list is gone (redundant); each missing Program's row is titled "T01, T08: <name> U-FF 067 (EXi)" (the Timbres playing it, no outer brackets) and the rows are in Timbre order; one button per candidate destination bank (`.bank-filter-row`/`.bank-filter-button`, the panes' filter look) places every missing Program of that engine as a block into consecutive free slots from the first position the run fits, disabled when none exists. Checked headless (Chrome) with the real analysis of Narf "Money For Nothing" -> K2_20260401.PCG U-G 127: buttons U-DD (EXi), U-GG (EXi), U-G (HD-1), U-EE (HD-1), equal width; U-DD + U-EE give U-DD 032-036 / U-EE 015-017 (the owner's own manual placement); a bank with no 5-slot run disables its button. Dead .cross-dataset-dep-* CSS removed. Follow-up (same day): dropdowns share one left edge (bank label fixed 3.5em, was its own width); footer [Cancel] [Apply] [Revert] -- Revert clears every choice (buttons unpressed, dropdowns on the placeholder), disabled while nothing is chosen; checked headless (press U-DD + U-EE -> Revert -> 0 chosen, a hand pick still works).
  #127 [BUILT, 2026-12-06] App icon for the macOS Release bundle: platform/macos/AppIcon.svg (original design: the two panes with a transfer arrow over a keyboard, accent orange, no Korg name/logo) -> AppIcon.icns (sips + iconutil, recipe in platform/macos/README.md), CFBundleIconFile in Info.plist.in, copied to Contents/Resources by CMake. Checked: build-release/kronos_editor.app's Finder icon (NSWorkspace iconForFile) is the new one. Not covered: the Debug build/kronos_editor (a bare executable keeps Finder's "exec" icon), the Windows .exe (needs an .ico + .rc), Linux.
  #128 [FIXED + FOUND, 2026-12-06] From reading PCG Tools' C# source (DaBlick/PCG-Tools, LGPL, read only; docs/references/README.md): (1) The checksum of #124 is in EVERY data chunk, not only the banks -- SBK1 12/12, SDB1 12/12, DPN1/DPD1, DPV1 246/246 (my first check never looked inside SLD1/STL1). So every Set List edit saved until now also left stale checksums; chunkHasChecksum() now lists all 11 tags; the 16 unedited real PCGs re-save byte-identical; testSaveUpdatesBankChecksums() covers SDB1/SBK1. (2) Bank headers carry a bank ID (INT-F = 0x8000) that matches DIV1's numbering in all 18 files (format §2.2). (3) Drum Kit and Wave Sequence references are the zone's MS Number field: 110/110 kit refs and 252/252 WS refs in K1/PRELOAD.PCG name-check (format §5.10); WS numbers are absolute. (4) DPI1 = User Drum Track patterns (per PCG Tools, not decoded). Open: checksum flag byte 7 (PCG Tools) vs 8; OS 1.5/1.6 INI2/INI3 checksum copies. Nothing on KARMA GEs.
  #129 [BUILT, 2026-12-09] Pane header extension slot: an empty `.pane-header-extras` span between the dataset selector and Unload (hidden while empty), plus a "pane-dataset-shown" window event {paneId, slot, datasetId, path} after every dataset switch, reset and Save As (pane.js announceDataset()); the slot also carries data-dataset-id/data-path for a script that loads later. Nothing in this repo fills it -- a generic hook like bridge/EditorExtension.h, used by the private module.
  #130 [BUILT, 2026-12-09] More generic hooks for the private module (nothing here uses them): (1) Pane views -- datasets.js registerPaneView({id, label, mount(container, {paneId}), unmount?}) adds `label` (value "view:<id>") to every pane's dataset selector after the open files; choosing it hides the tabs row and the category panels and hands mount() the new `[data-category-panel="view"]` container (pane.js showView()/hideView(); a pane showing a view isn't "empty" for Open...). `.pane-header-row[hidden]` now really hides. (2) `looksLikeEmptyProgramName()` is public (PcgFile.h), so code outside PcgFile skips empty slots by the same rule. (3) `programRecordsMatchForComparison()` (ProgramDecoder.h): the byte check behind a `hashProgramRecordForComparison()` match, same bytes left out (shared `isComparedProgramByte()`), tested next to the hash. (4) The `.cross-dataset-tabulator` dark table styling may be used by an add-on's tables too.
  #131 [FIXED, 2026-12-09] **Records are framed 4 bytes early.** Every bank chunk's content is exactly 12 + count x size (PBK1/MBK1/CBK1 in K2_20261202, all 128/7810/4960-byte banks; SDB1 and SBK1 in K1_20260418): the header is count, size, bank ID (format §2.2), and the records start at +12. PcgFile reads them from +8 (PcgFile.cpp `contentStart + 8` for SDB1, SBK1, Program and Combi banks). So "record i" in this app = the TRUE record i-1's last 4 bytes (for slot 0: the bank ID) + the true record i's first size-4 bytes. What that explains: the format doc's "+4 shift" against Korg's SysEx offsets (name at file offset 4 = Korg offset 0), and the "record header bytes 0-3: counter-like values in slot 0, stale leftover bytes elsewhere" (= bank ID / the previous record's tail). Reading is self-consistent (every offset was measured in this frame). Whole-record WRITES are not: copy/move/swap/compact/reset/putProgramRecordBytes move the wrong 4 bytes. Verified with a real copy (K1_20260418, Program 0/4 -> empty 16/32 via copyProgramFrom + save): the destination's true last 4 bytes stay `1934a300` (the old empty slot's) instead of the source's `64000000`; the previous record's tail is overwritten with the source's predecessor's; writing into slot 0 would overwrite the bank ID. The true tails are real, varying data: Programs (4352 records over K1/PRELOAD/Narf K2/Korg PRELOAD) mostly `00000000`, but also `64000000` x140, `1934a300` x96, `00001800` x94, `db00a0f8` x82, ...; Combis `00003f3f` x1522 of 2944; DBK1 `00000400`; WBK1 `01000000`; SBK1 `02000000` x6. Their meaning is unknown (Korg lists an HD-1 Program as 3706 bytes, the file uses 4960). Whether the Set List "positional marker" (§3.2, `28 0f 01 00` in slot 0) is the same artifact is not checked yet. Same frame is used by the private library (step 2 stores these 4-early records) and the SGX-2 editor's offsets.
    FIX (owner chose "fix the frame", 2026-12-09): `kBankHeaderSize = 12` for SDB1/SBK1/Program/Combi banks, every record offset -4 = Korg's SysEx offsets (Program name 0, EXi Algorithm 2857, Drum Track ref 2688, Oscillator Mode 2558, zones 2774/3240; Combi name 0, IFX 88, Master Volume 1188, Timbres 4802; KARMA GE 1814). SDB1 name record = 24-byte name + 4-byte trailer (`28 0f 01 00` on the Set List record, `1e 02 00 00` on all 16,384 slots in every file: the old "slot 0 marker" was this trailer read early). SBK1 per Korg's SetList.txt: 24-byte Set List name, 128 slots x 542 (slot name 0-23 = SDB1's name in all 16,384 slots of all 11 files with Set Lists, params 24-29, Comment 30-541), 16 bytes EQ/control surface -- the old 40-byte "header" read each slot 12 bytes late, so a moved "song record" took half the next slot's name. putNameRecordBytes() now writes the name into both SDB1 and the SBK1 slot. Comparison hash: skips only the Drum Track ref 2688-2689 (true-frame recheck K1 vs K3/INIT: 1,257 of 1,713 same-name pairs differ in exactly those). resources/Init-Program-*.raw re-cut in the true frame (bodies match 88 / 81 real Init slots, tails 00000000 / 00001800). Checks: a decoded dump of all 18 real PCGs (247,663 lines: names, banks, sample zones, Timbres, KARMA, volumes, every Set List slot param + comment) is identical before/after; 17 of 18 re-save byte-identical (HALEN-SPLIT_2: the same stale-checksum byte with the old code); a real copy now carries the true tail; ctest 4/4; public JS tests (Set List codecs, fixture re-cut from K1_20260418, Volume kept at the original 127) and private ones (SGX-2, EXi common, IFX, AL-1; fixtures regenerated, each = old shifted) pass. Format doc §2.2/§3/§4/§5/§6.4/§8 rewritten (the "+4 shift" is gone); release notes. Not checked: Hugo build (no hugo here); private docs/sgx2-byte-map.md still uses old F offsets (noted there). wet-dry-cells.test.js fails the same at HEAD under the JavaScriptCore harness (unrelated).
  #132 [BUILT, 2026-12-09] More generic hooks for the private module's library copy-out: (1) `PcgFile::placeProgramRecord(record, type, bank, number)` -- the write half of copyProgramFrom(), which now copies the source record and calls it (one set of rules: OutOfRange / BankTypeMismatch / RecordSizeMismatch / TargetSlotOccupied, nothing written on an error); tested on a fresh fixture load incl. the record's last byte and the untouched next slot. (2) `EditorBridge::placeProgramRecordRaw()` (native only, not bound to JS): the same lock check and messages as copyProgram(). (3) drag-and-drop.js `makeExternalDragSource(el, getPayload)` (same draggedRow side channel, payload `external: "<kind>"`, `datasetId: null`) + `registerExternalDropHandler(kind, handler)`; app.js onDropProgram() routes an `external` source to its handler and refreshes the destination like a copy. The Programs table's own classify() needs no change (another dataset + empty same-engine slot = copy). Checked headless with the mock bridge: an HD-1 library row is accepted on empty HD-1 slots, refused on EXi ones, the drop reaches the handler, toast shown.
  #133 [BUILT + FIXED, 2026-12-10] Combi copy from any source, for the private library's step 4. (1) `PcgFile::CombiCopySource` (the Combi record + each real-Program Timbre's Program record, name, engine, source key srcBank/srcNumber; an add-on may use bank -1 + its own id) with `combiCopySource(bank, number)` for an open file and `analyzeCombiCrossDatasetCopy()` / `applyCombiCrossDatasetCopy()` overloads taking it; the file-based calls now build a source and delegate (new Programs go in with placeProgramRecord(), matches by hashProgramRecord() of the record = contentHash), every existing cross-dataset test unchanged and passing. (2) `EditorBridge::analyzeCombiCopyRaw()` / `applyCombiCopyRaw()` (native only, same JS result shapes; the analysis-to-JS code is one shared helper). (3) combi-cross-dataset-panel.js `startCombiCrossDatasetCopy({..., analyze, apply})` -- defaults to the dataset-to-dataset bridge calls; a source Program with srcBank < 0 is labelled without a bank. (4) pane-combi-editor.js routes an `external` Combi drop to its registered handler (with dstPaneEl/targetLabel/onApplied). (5) `looksLikeEmptyCombiName()` public. **FIXED on the way:** row payloads now carry `kind` ("program" / "combi" / "setlist") and every table's classify() checks it -- before, the Combi table accepted ANY row from the other dataset onto an empty slot (a dragged Program or Set List slot started a Combi copy of whatever Combi sat at that bank/number), and the Set List table any row of the same dataset. Observed, not changed: a Timbre at INT-A 000 counts as "no reference" (TimbreRef::isDefault ignores status), so a Combi playing INT-A 000 neither lists nor carries that Program in a cross-dataset copy -- its bytes pass through as-is.
  #134 [BUILT, 2026-12-10] Set List entry copy from outside the file, for the private library's step 5. (1) `PcgFile::SetlistEntrySource` (the whole 542-byte SBK1 slot + the Program or the Combi CombiCopySource it plays), `analyzeSetlistEntryCopy()` (target must be an empty Set List slot; a Program entry's one Program in a Combi-analysis-shaped list -- found by contentHash or needs a slot; a Combi entry: an equivalent Combi here is reused, else its Programs as in a Combi copy, the Combi going to the first empty Combi slot) and `applySetlistEntryCopy()` (brings the Program/Combi, rewrites the slot's bank (Program: raw code; Combi: index) and number, writes the slot and the SDB1 name). (2) `PcgFile::findEquivalentCombi(CombiCopySource)`: same record apart from the remapped Timbres' bank/number bytes, each of those Timbres playing a byte-identical Program. (3) `looksLikeEmptySetlistName()` public. (4) `EditorBridge::analyzeSetlistEntryCopyRaw()` / `applySetlistEntryCopyRaw()` (native only; analysis = the Combi analysis JS shape + isCombi/combiFound/combiBank/combiNumber). (5) Set List table: an `external` row (kind "setlist") may be copied onto an EMPTY slot; app.js onDropEntry() routes it to its handler with paneEl/targetLabel/onApplied (refreshes entries and Programs/Combis of every pane on that dataset). (6) combi-cross-dataset-panel.js: a Program no Timbre plays (timbreIndex -1, a Set List entry's own) is listed without a "T01" label. Tests: testSetlistEntryCopy() (in-use slot refused, missing Program needs a placement and nothing is written without one, placed into the first empty slot with its last byte, slot name in SDB1 and SBK1, an existing Program reused, a Combi entry finds its own Combi). Observed: real empty Set List slots all point at Program 0/0 (16,226 in K1_20260418), none at a Combi. The INT-A 000 quirk (#133) also means a Combi copied in whose Timbre plays a Program placed at an empty INT-A 000 isn't recognised as equivalent later.
  #135 [BUILT, 2026-12-10] Several Set List entries at once (private library step 5b): `PcgFile::analyzeSetlistEntriesCopy(sources, setlist, firstSlot)` -- the entries go to consecutive slots, all of which must be empty (else a message naming the slot in use); each entry analyzed as in #134, merged into one Program list (each source Program once in `unresolved`), distinct Combis to copy in counted once; capacity checked UP FRONT: missing Programs per engine vs this file's empty Program slots of that engine, Combis vs empty Combi slots ("Doesn't fit: needs 3 HD-1 + 0 EXi Program slots and 0 Combi slots; this file has 2 HD-1 + 0 EXi and 1 Combi slots free."). `applySetlistEntriesCopy()` re-checks, then writes in order via applySetlistEntryCopy() (a Program or Combi brought for one entry is found for the next); should one still fail, `error` says how far it got. The single-entry bridge methods became `EditorBridge::analyzeSetlistEntriesCopyRaw()` / `applySetlistEntriesCopyRaw()` (one entry = a list of one; analysis adds programsNeeded/programSlotsFree [HD-1, EXi], combisNeeded, combiSlotsFree). Tests: three missing HD-1 Programs into two free slots refused with both numbers and nothing written, a run hitting a used slot refused, two entries sharing a Program place it once and both slots play it.
  #136 [FIXED, 2026-12-10] **An HD-1 Program is 3706 bytes** (Korg's Prog_HD-1.txt: "HD-1 Program Size: 3706 byte"; the record is 4960 for both engines). Reported via the private library: "3 Way Stereo Grand" stored 4 times -- two of them differed only in 3912-3945, past the HD-1 Program. On a library of 1,993 HD-1 Programs (9 real files): 1,145 have non-zero bytes past 3706; comparing only the 3706 merges 645 into 643 groups, every group one name (no different-name merges); same-name HD-1 duplicates drop from 662 to 53 (real variants: IFX, Drum Track, Track EQ, OSC1 Drive... differ). `hashProgramRecordForComparison()` / `programRecordsMatchForComparison()` now take the engine and compare an HD-1 Program over its first 3706 bytes (EXi: all 4960) -- used by the Cross Dataset Duplicates/Differences search too. Format doc §5.7. Also: Tabulator's cell tooltips (a popup on <body>, white in Tabulator's own CSS) are dark now (style.css `.tabulator-popup-container.tabulator-tooltip`).
  #137 [BUILT, 2026-12-10] Shared Combi detail row: pane-combi-editor.js's KARMA + Timbre expand row is now the top-level `buildCombiDetailRow(combi, colSpan, describeTimbre)` (with `buildKarmaModules()`), the pane passing its bank-based references/jumps; the private library's view calls the same builder with its own (owner's ask: library data shown like dataset data, same CSS and JS, Combi Timbres with navigation). `EditorBridge::combiToValue()` public so the library hands it the same data shape. Also fixed: `.library-body` had 8px top padding above the sticky table header, so scrolled rows showed in the gap above it (Programs/Combis tabs too) -- now `padding: 0 8px 8px`.
  #138 [BUILT, 2026-12-10] Shared usage list: a Program row's "Set List usage" / "Combi usage" lists (heading, empty text, one jump button per item) are the top-level `buildUsageList(heading, emptyText, items)` in pane-program-editor.js -- before, two hand-written copies of the same loop. The private library's Programs view calls it for its own usage row. Same DOM and classes as before; checked headless: the pane's usage row unchanged. Same day, same pattern: `buildSampleList(samples)` (the "Samples (mode):" zone list) is top-level too, and `EditorBridge::programSamplesToValue()` has an overload taking a record's bytes + bank type (the dataset one now calls it) -- the library shows its stored Programs' samples with both. Checked: both overloads give identical JSON for every Program of K2_20261202 (2560) and Narf K2 (2304).
  #139 [BUILT, 2026-12-11] `kronos::formatSampleBankUuid(uuid16, asBankId)` (ProgramDecoder): a zone's bank UUID as text, optionally with byte 15 bit 0 (the stereo flag) cleared -- the ID as the bank's .KSC writes it. Replaces the bridge's own snprintf (getProgramUsage()'s `uuid`, unchanged output) and serves the private library's sample-bank report, so the formatting exists once.
  #140 [BUILT, 2026-12-12] One modal dialog frame: `frontend/modal-card.js` (ES module) `openModalCard({title, className, body, buttons, onEnter, onClose, mount})` -> `{root, body, setTitle, close}` -- Bulma's `.modal-card` markup in plain DOM, Escape / X / backdrop close, every frame `.app-modal` (style.css's dark card + z-index, before only `.confirm-dialog-modal`). Owner's ask: no duplicated dialog code. It replaces three hand-written copies: confirm-dialog.js (now a thin user, no lit-html any more -- loads the module with `import()`), the private library's sample-bank dialog, and the private SGX-2 editor's `common/modal.js` (kept as a wrapper with its open/update/close API). So the SGX-2 window -- served from the private frontend folder -- can import `/modal-card.js`, main.cpp's per-window fetchResource falls back to the public frontend for a file the window's own folder lacks (a Release build's embedded lookup already checked the public table first); the private standalone SGX-2 tool does the same. Checked headless: confirm (button / Enter -> true; Escape / X / Cancel -> false; no key listener left), the sample-bank dialog (pick, Done), the SGX-2 wrapper (open, update re-builds, Escape, reopen, close). Not checked in a live SGX-2 window: the debug-build fallback serving `/modal-card.js` there.
  #145 [BUILT, 2026-12-20] **Internals -> "Sample banks (UUID)".** Owner's request. A fourth Internals topic lists every sample bank the file's non-empty HD-1 Programs play: bank label (ROM / Sampling RAM / EXs<n> [+ listed EXs127+ name] / User bank), bank ID (stereo bit cleared, as its KSC writes it), Programs, multisamples (first 12 + "+N more", all in the tooltip); summary "7 banks: ROM, Sampling RAM, EXs1, ..., 2 user banks"; a note on what isn't counted (WS/Drum Kit samples, EXi). Code: `kronos::SampleBankCollector` / `collectSampleBanks(pcg)` (ProgramDecoder) -- moved from the private library's SampleNeedsCollector, which is now a thin view on it (one per-bank walk, no copy); getDatasetInternals() returns `sampleBanks`; the bridge's kind names share sampleBankKindName() with the Program row; labels in multisample-names.js (sampleBankLabel()/sampleBanksSummary()). Verified on real files (throwaway binary): Korg 2015 PRELOAD -> ROM, EXs1, 3-7, 17, 18, 272 "KApro Showcase", no user bank; Narf K2 -> + user bank 021cb7e1 (22 Programs, 20 MS); K1_20260418 -> Old RAM 30 Programs, user banks 0d7ac5a6 (9) / 9ff2d166 (5) -- the same numbers the library import reported. Tests: pcg_file_test (collector: order, one count per Program, stereo, EXs272 named), library_test unchanged and passing (the wrapper), js:multisample-names (new, 9 checks), datasets.bridge (empty list on 32-byte records; the entry shape is only compared from the mock side, since the synthetic records hold no zones). Rendered in headless Chrome with the K1 numbers; not yet looked at in the running app. FOUND and fixed on the way: usage-guide-content.js didn't parse since 521aaab (2026-10-11) -- two unescaped backticks around "---- SET BREAK ----" / "---- GIG ... ----" ended the template literal, so the in-app Usage Guide stayed blank; escaped, plus js:usage-guide-content.test.js (mutation-checked: fails on the old text). Same day, two follow-ups (owner): (a) Internals -> Program banks: a missing bank's button opens the same "Init bank as HD-1/EXi" menu + confirm as the Programs tab -- both now call pane.js's showAddProgramBankMenu(ev, bank, onAdd) (the menu/confirm moved out of pane-program-editor.js, no copy); Combi banks still say adding isn't built. Driven headless with the real pane.js/confirm-dialog.js: menu -> EXi -> confirm -> onAddProgramBank(dataset, 12 = U-G, 1). (b) The Program row's zone list called EXs272 zones "User bank fb8e96d4..." while the icon said EXs: programSamplesToValue() now reports a listed EXs127+ bank as kind "exs" with `exs`/`name` (all zones carry both), formatPlayedMultisample() labels it "EXs272 KApro Showcase 006 (stereo)" (no "unreferenced" mark, no multisample name -- EXs127+ stereo numbering is open). Real bridge on Korg's 2015 PRELOAD: U-DD 011 "KApro Cello & Strings 1" -> ["exs", 272, "KApro Showcase", MS 6 stereo]. js:multisample-names 14 checks.
  #144 [DOCS, 2026-12-19] **Sample facts checked on real bytes, format doc §5.9/§5.10/§8 #16.** (1) Korg's EXs272 KSC is a name list only (bank line `...54.0.KApro Showcase` first, 54 `#>>` MS lines, no `#uuid:`); the bank line may come first or last. (2) A full save on the unit (K3 `ALL.*`) writes `ALL.KSC` = load script of a new 8 KB bank (2 KMPs, UUID 0932d9e5-..., referenced by no Program in ALL.PCG) followed by `#>EXS` name lines, plus `ALL/` and `ALL_UserBank.KSC`. parseKsc() reads all 11 banks of both but reports kind FullBackup (last line wins) -- not fixed, no real case needs it yet. (3) Wave Sequences carry sample-bank UUIDs: Korg's 2015 factory PRELOAD.PCG WS U-DD (470-501) holds EXs272 in all 32 records (245 refs, offset 41 + 34*k); the 32 KApro Programs U-DD 000-031 mostly play those sequences, only 5 name EXs272 in their own zones. (4) Open: stereo MS numbering in Korg EXs127+ banks. The full picture (user/technical/developer, plus per-song sound-set delivery) is in the private module's docs/samples.md.
  #143 [BUILT, 2026-12-19] **Add a missing Program bank; copy the visible Programs to the other pane; header ⋯ only with rows.** Owner's RFC (3 items, all built; owner chose the app's own Init templates "- Init Program (HD1/EXi) -" for new banks, and the "cheaper" header action instead of multi-select drag). (1) `appendTableHeaderMenu(table, rowCount, items)` (pane.js, replaces appendResetAllHeaderMenu): no ⋯ (an empty th keeps the column) while the Programs/Combis table shows no rows. (2) A bank the file leaves out: its Programs bank button stays greyed (`is-absent`) but clickable -> menu "Init bank as HD-1/EXi" -> confirm (says the bank then also replaces the Kronos's on load) -> `addProgramBank` (EditorBridge) -> `PcgFile::addProgramBank(bank, type, initRecord)`: PBK1/MBK1 chunk (128 x 4960, bank ID §2.2, dwX 00 05 00 + checksum) inserted in bank order inside PRG1, DIV1 bit set, PRG1/PCG1 sizes grown, file re-read (loadFromMemory, then dirty). Refused without PRG1/DIV1 or when the DIV1 mask doesn't count the banks (file-order fallback). First try had dwX 0x00000500 (misread `dwX>>8 = 0x500`) -- caught by the byte comparison. Verified on real bytes: K3 ALL.PCG with its Init U-G (HD-1) / U-BB (EXi) bank cut out (Python, independent), re-added, own records put back -> saved file == ALL.PCG byte for byte; before that the new chunk's checksum byte = content sum. K1 PRELOAD + U-G (HD-1) + U-GG (EXi): independent Python walk -> bank IDs ascending, DIV1 bits == bank IDs, all bank checksums match. Not yet loaded on a Kronos. (3) Programs header ⋯ "Copy visible entries to the other pane…": visible rows minus empty slots (frontend/program-copy-plan.js + .test.js), dialog: same bank/number or next empty slots of one bank (choices that can't work greyed with the reason) -> `copyPrograms` (EditorBridge, editor locks checked on the planned slots) -> `PcgFile::planProgramsCopy()/copyPrograms()`: everything checked first (source not empty, same engine type/record size, destination empty, no slot twice), then all written. Tests: pcg_file_test testAddProgramBankAndCopyPrograms() (mutation-checked: the old dwX fails it), tests/bridge/program-banks.bridge.test.js, mock-drift (both new functions mocked), js:program-copy-plan. Not checked in the running app: the menus, dialog and refreshes (pane.refreshAfterBankAdded()). Format doc §2.3, guide, release notes. Same day: **"filter Init Programs" checkbox** beside None/All/Invert (Programs only) hides empty slots by looksLikeEmptyProgramName(), not by content -- checked on 16 real PCGs: Init records differ between files (K1_20260418: 377 Init by name, only 170 byte-equal to a known Init record; Kronos 2 PRELOAD 0 of 192; Narf 0 of 114; only K3 ALL 768/768), and one unchanged Init record is named "6882489" (named = a Program to its owner).
  #142 [FIXED, 2026-12-18] **Name padding no longer counts in the Program comparison hash.** Owner reported "Only in INIT.PCG (0)" for K1/PRELOAD.PCG vs K3/INIT.PCG as wrong. The 0 was right (all 17 INIT Programs without an identical PRELOAD sound have a same-name/same-sound partner: 15 Modified twins, 2 Renamed; the two files simply order the factory banks differently, e.g. Berlin Grand INT-A vs U-AA, bank IDs and DIV1 agree), but one "Renamed" pair, "Cat On aMoJo V2" INT-C 050 / INT-A 050, was byte-identical except space vs NUL name padding. `hashProgramRecordForComparison()` / `programRecordsMatchForComparison()` now read the padding after the trimmed name as 0. Real files: PRELOAD vs INIT renamed 2 -> 1, moved 1775 -> 1776; K1 vs K3/ALL, K1 vs K2 unchanged; K1 vs INIT renamed 4 -> 3, moved 1556 -> 1557. pcg_file_test: space vs NUL padding match, a longer name doesn't. The private library stores this hash: its schema 9 drops everything (owner's choice), re-import needed. Format doc §5.7 note, release notes.
  #141 [BUILT, 2026-12-12] `dataset-saved` window event (pane.js, after a successful Save As): `{ datasetId, path }`, for add-ons that act on a saved file -- the private library offers to write the sample banks the file's Programs need next to it. Generic, like `pane-dataset-shown`.

--- OPEN: IDEAS AND IMPROVEMENTS ---

General catch-all for ideas/improvements raised for THIS (public) repo that
aren't yet a concrete numbered entry above -- mirrors the private repo's own
section of the same name (`private/diy-korg-kronos-editor/STATE.md`), split
by which repo the eventual work would actually land in. Created 2026-09-22.

- **KSC/KMP/KSF sample-library support -- research + a "Samples" tab
  (raised 2026-09-22, SCOPED into a phased plan same day, real hex-
  inspection done against real files same day, nothing built into the app
  yet).** This project has so far deliberately stayed inside the `.PCG`/
  `.SNG` backup format; Korg's actual sample audio lives in a completely
  separate file family the Kronos also uses -- `.KSC`, `.KMP`
  (multisample/keymap definitions), `.KSF` (one sample's header + raw
  audio). A repo-wide grep this session found zero mentions of "KSC"/"KMP"/
  "KSF" anywhere in either repo, no reference docs under `docs/external/
  KORG/`, and the `.PCG` file's own top-level chunk directory doesn't embed
  sample audio at all -- genuinely new format territory.
  - **UPDATE 2026-09-28 (entry 110, format doc §5.8)**: the Program side of
    Phase D is decoded and shipped as a flag. Both HD-1 oscillators' 8
    zones (file 2778/3244), Oscillator Mode (2562), and Korg's UUID classes
    (KRONOS_MIDI_SysEx.txt: legacy "KORG...MS" IDs = ROM/Old RAM/EXs1-126,
    anything else = EXs127+ or a user bank) give
    `ProgramInfo::usesUserSamples`/`usesExsSamples` -> the waveform icon. MS Number
    is little-endian (11 name matches against SGC SAMPLES.KSC). Corrections
    to the text below: the Narf file has **22** Programs using the SGC KSC
    (not 4 -- the earlier scan was narrower), and the "no multisample/
    oscillator field is decoded yet" bullet is out of date. Still open for
    D.5 ("mark Programs whose sample is MISSING"): the KSC registry itself
    (nothing loads a .KSC yet), UUID stability on reload (RFC point 4
    below), and Drum Kit / EXi MOD-7 sample references.
  - **UPDATE 2026-10-14: file structure confirmed, plan re-made (format doc
    §5.9 + the stereo paragraph at the end of §5.8).** Checked by script
    against all 46 KMP / 514 KSF of the SGC library: MS Number = KMP line
    order in the load script = filename suffix = KMP `MNO1`; DS Number = KSF
    `SNO1` = manifest `DS<n>`. The load-script KSC carries `#uuid:` itself.
    **Stereo: a Program references a stereo multisample by its `-L` number
    with UUID byte 15 bit 0 set** -- the owner's own JB bank KSC says `...ff36`,
    all ~60 backups store `...ff37` with MS 0/2/4/6/8 only. So "JB: Africa
    Drum"'s KSC (below) was on hand all along, the exact-byte match just
    missed it; any registry lookup must mask bit 0. Third KSC kind found:
    `PRELOAD.KSC` (full backup, copied to `KRONOS-SOUNDS/JBS/K1/`) names EXs
    multisamples per library, but lists only part of each library -- not
    the Programs' used subset either; why is open. Owner answers: the JB
    bank (`JB_20210616_samples`) IS the owner's own sampled bank (confirms
    the stereo reading); UUID stability on reload and the PRELOAD.KSC subset
    are unknown -- both need a deliberate hardware test (listed under "To
    check on real hardware"). The JB KSC itself is still only on the backup
    stick (`BACKUP/202501/`).
    The earlier plan file was overwritten by entry 99's plan, so this
    replaces it. Phases, all read-only, one at a time, each with real-file
    tests before UI:
    0. Docs (this update) -- DONE.
    1. `src/kronos/KscFile.{h,cpp}`: parse all three KSC kinds (text only) into
       {bank UUID with bit 0 masked, bank name, kind, MS/DS number -> name};
       ctest cases from real KSC lines. -- DONE 2026-10-14: `parseKsc()`/
       `parseUuid()`, `testParseKsc()` in pcg_file_test (verbatim excerpts of
       all three kinds; full files not committed). Throwaway run over the
       four real KSCs: 0 unrecognized lines, every footer and count matches
       §5.9. Only in the pcg_file_test target until step 2 uses it.
    2. Global KSC registry (shaped like `datasets.js`'s), native dialog
       accepting `.KSC`, bridge `registerKsc`/`listKscs`/
       `getProgramSampleZones(dataset, bank, number)`. No persistence.
    3. "Missing sample" icon state (old D.5): generated UUID that no
       registered KSC knows. Set List/Combi views inherit it via the
       referenced Program. Table refresh on registry change.
    4. Program zone list: OSC1/OSC2 zones by name (user banks via manifest,
       EXs via PRELOAD.KSC; ROM by number only -- no Voice Name List here).
    5. Samples tab (`createSamplesPanel()`): registered banks, MS/DS lists,
       "which Programs use this multisample" across loaded datasets.
    6. KMP/KSF decode + playback (WAV wrapper + `<audio>`), after deciding
       how multi-MB data crosses the bridge.
    Not before ground truth: Drum Kit (DKT1) / MOD-7 references, the RLP1
    6-byte zone header, SMD1 pre-PCM bytes, `SKIPPEDSAMPL` zones.
  Real files were pointed at same day (`.../KRONOS-SOUNDS/ULTIMATE COVERS
  narfsounds/SGC Samples/`, used by `Narf Ultimate Covers K2.PCG`) and
  hex-inspected read-only (no repo changes) -- **overturned part of the
  original hypothesis and confirmed the PCM encoding by ear**:
  - **`.KSC` turned out to be plain TEXT, not a binary container** -- a
    Korg load-script (`#KORG Script Version 1.0`, a flat filename list +
    `#>User.0.2.<filename>` directives). The two real `.KSC` files here are
    different THINGS, explaining the `_UserBank` name: the small one is the
    load script; the large one is a generated post-load manifest
    (`#>>uuid:<uuid>.MS<N>.1.0.<name>` per multisample, `.DS<N>.1.0.<name>`
    per individual sample, a footer with the counts) -- likely the direct
    answer to the Program-multisample-index cross-link question below, if
    a Program's index matches this `MS<N>` numbering (not yet confirmed).
  - **`.KMP`/`.KSF` ARE separate real files** (confirmed): each `.KMP` sits
    next to a same-named directory of its `.KSF` files, and both use a
    chunked binary format (4-byte tag + big-endian 4-byte length, same
    shape this project's own `.PCG` parsing already uses) -- a real,
    reusable structural match, not just a naming coincidence.
  - **PCM encoding confirmed BY EAR**: a `.KSF`'s `SMD1` chunk starts with
    a 4-byte big-endian sample-rate field (44100, correct), 6 still-unknown
    bytes, then plain 16-bit big-endian PCM -- extracted with a throwaway
    script, wrapped in a WAV header, and the project owner confirmed it
    plays correctly. **No proprietary compression** -- this was Phase A/E's
    biggest open risk and it's resolved: in-app playback via a WAV wrapper
    + the browser's own `<audio>` element is a realistic plan, not just a
    hopeful one.
  - Still unknown: the 6 bytes before PCM data starts in `SMD1` (likely
    loop points/bit depth/channels); a `.KMP`'s `RLP1` per-zone 6-byte
    header; where key-range/velocity-range/root-key zone-mapping actually
    lives (the real substance of a "multisample," not located in the one
    small real file inspected so far).
  - **Follow-up same day, real Program cross-link CONFIRMED**: the project
    owner pointed at two real Programs expected to reference samples
    ("30. Owner Of A Lonely Heart" -- turned out to be a different pack
    than the one on hand, not found in these files; then "JB: Africa Drum",
    `setlist_test_2.PCG` bank=12/USER-G number=0). A throwaway smoke test
    against this project's OWN `PcgFile`/`ProgramDecoder` (real code, not a
    hand-rolled parser) decoded the HD-1 oscillator's per-zone multisample
    reference using `Prog_HD-1.txt`'s param-guide offsets (2774 -> file
    offset 2778 via this project's already-established +4 shift): 1-byte MS
    Type, 16-byte MS Bank UUID, 2-byte MS Number, 22-byte stride, 8 zones.
    "JB: Africa Drum" decoded a real, well-formed UUID
    (`9ff2d166-15a3-41d2-8e96-120b5196ff37`) + index 0 -- its KSC isn't
    available, proving the extraction itself doesn't depend on having the
    matching KSC on hand. Then scanned every HD-1 Program in `Narf Ultimate
    Covers K2.PCG`: 4 embed the EXACT SAME UUID as `SGC SAMPLES.KSC`, byte
    for byte, and their decoded indices resolve to THREE independent real
    name matches in that KSC's own manifest -- "Rosanna Hit"->`MS44`
    (`Rosanna Hit`), "Forum Bari Sax"->`MS17` (`BARITONE SAX`), "Disco
    String Drop T5"/"Kashmir String Drop"->`MS6` (`Disco String HI`). **This
    fully resolves Phase D's original "which loaded KSC did they mean"
    ambiguity concern** -- a Program's multisample reference isn't ambiguous
    at all, it names its own KSC by UUID directly in its bytes; resolving to
    a real sample is just "does a currently-open KSC's UUID match," never a
    guess.
  Full findings and the resulting narrower open-question list live in the
  plan file (see below) -- not duplicated further here. Existing patterns
  reused/relevant, unaffected by the above:
  - **Tab pattern**: every existing tab (Setlist/Combis/Programs/
    Duplicates/Internals) is a `create<X>Panel(container, {getDatasetId,
    log, ...})` factory returning `{onDatasetChanged(), refresh()}`, wired
    into `pane.js`'s `switchCategory()` -- a new "Samples" tab is a new file
    in this exact shape, no new tab infrastructure needed.
  - **No audio playback exists anywhere in either repo** -- confirmed by
    grep and by the private repo's own `STATE.md` stating outright "this
    app has no live audio engine of its own." Recommended direction if
    playback is ever built: decode PCM once in C++, wrap it in a plain WAV
    header, let the browser's OWN `<audio>`/Web Audio playback do the work
    -- avoids ever needing a native audio engine. The one real open gap:
    the existing native<->JS bridge (`EditorBridge::bytesToValue()`, a JSON
    array of numbers) has no precedent above a 4,960-byte Program record;
    a multi-MB sample needs either a base64 data URI or reusing/extending
    the existing embedded-resource-serving mechanism (`readResourceFile`)
    -- not yet decided.
  - **No multisample/oscillator field is decoded yet** in `ProgramDecoder.h`
    -- extending it (using the private repo's `Prog_HD-1.txt` as reference,
    verified against a real Program with a known multisample assignment) is
    in scope for linking an already-loaded Program to a sample in an opened
    KSC, per direct instruction this session. Flagged open question: a
    Program's multisample index likely refers into whatever sample banks
    happen to be loaded on the instrument at save time, which the `.PCG`
    file itself has no record of -- resolving "this Program uses multisample
    #N" to an actual sample may only ever be as good as "whichever KSC the
    user happens to have open," with no way to confirm it's the right one.
  Full phase breakdown (A: format reverse-engineering + a new `docs/content/
  samples/` page, B: native `KscFile`/`KmpDecoder`/`KsfDecoder`, C: the
  Samples tab itself, D: the Program-to-sample cross-link, D.5: mark
  Programs with a missing sample [see below], E: playback feasibility)
  lived in a Claude Code plan file that has since been overwritten -- the
  current phase list is in the 2026-10-14 update above.
  Promote this entry to real numbered STATE.md entries once implementation
  actually starts, rather than duplicating the full plan text here now.
  - **Follow-up, same day (2026-09-22): new Phase D.5, "mark Programs with
    a missing sample reference," scoped as a concrete near-term deliverable
    that ships ahead of the full Samples tab.** Direct instruction: the
    editor must never bulk-load actual sample audio, only lightweight
    references -- enables later on-demand playback without ever preloading/
    caching PCM wholesale, and confirms no KSC/KMP/KSF encoder will ever be
    built (permanently read-only, nothing gets written back). Key design:
    a session-local "registry" built by registering a `.KSC` -- cheapest
    tier parses the plain-text `_UserBank`-style manifest directly (zero
    binary parsing, zero `.KSF` bytes touched); a Program is "missing" if
    none of its decoded (UUID, index) zone references resolve against any
    registered KSC. Grounded against the real Programs list UI
    (`frontend/pane-program-editor.js`'s `createProgramsPanel()`): existing
    precedent for a cell whose content depends on the row's OWN persisted
    fields (the SGX-2 Type-cell button, `refCell()`'s unavailable state),
    but this would be the **first case of row content depending on
    session-local external state** (the registry) rather than persisted
    data -- flagged as genuinely new territory, not just "add a column."
    Note this also RESOLVES the "may only ever be as good as whichever KSC
    the user happens to have open" caveat stated above, from the earlier
    entry's own follow-up the same day (a Program's multisample reference
    embeds its own KSC's UUID directly -- confirmed against 4 real Narf
    Programs, 3 independent real name matches). Full definitions, the
    two-tier registry design, and 4 new open questions (persistence,
    fallback-tier ordering assumption, computed-field placement, Combi
    propagation) are in the plan file, not duplicated here.
  - **RFC, same day (2026-09-22), project owner's own framing: "this opens
    a can of worms with new ideas and features again."** Four threads,
    captured as an RFC (open questions raised, not all resolved) rather
    than a committed design:
    1. Session persistence for reopening datasets/KSCs across restarts --
       confirmed this app persists NOTHING across restarts today (no
       `localStorage`, no prefs file, not even window geometry), so this
       is the app's first-ever persistence layer, not a small addition.
    2. A directory-as-bundle open-dialog UX (open a folder, auto-pair its
       one `.PCG` with any `.KSC`s inside, manual multi-select as
       fallback) -- confirmed today's native dialog is single-file-only
       (`canChooseDirectories`/`allowsMultipleSelection` both `false`,
       `src/platform/NativeFileDialog.cpp`), and that OS-level drag-and-
       drop-to-open was built once then DELIBERATELY REMOVED (2026-08-03)
       once the native dialog proved reliable -- route through the native
       dialog's own flags, don't resurrect drag-and-drop.
    3. Registry scope: one global pool (project owner's own answer),
       confirmed to cost nothing extra architecturally -- `frontend/
       datasets.js` already is exactly this shape for loaded `.PCG` files
       (pane-agnostic cache + broadcast fed by a native-side global
       registry), a KSC registry should mirror it directly.
    4. **The sharpest catch, raised directly by the project owner**: is a
       KSC's UUID even STABLE -- does loading the identical sample
       collection onto a Kronos generate the same UUID every time, or a
       fresh one per load/per unit? If unstable, the exact-UUID matching
       this whole feature relies on could miss a real match just because
       the same library was reloaded, or loaded onto a different unit.
       Cannot be answered without real hardware testing (load the same
       collection twice, diff the resulting UUID). The project owner's own
       proposed fallback -- "this will open a DIFF for KSCs, too" (a
       fuzzy/secondary match beneath exact-UUID, sibling to the existing
       Combi-divergence diff work) -- is logged as a real follow-on idea,
       not designed further until the stability question is answered.

- **RFC (2026-09-25): a third cross-file comparison -- "find all different
  Programs regardless of slot" (raised, not scoped into phases, nothing
  built).** Background from the project owner: two real Kronos units (a
  default one and a special edition) share ~90% of the same patches but
  differ in slot location AND in ~10% of content. Today's two cross-file
  tools each cover half of this and neither answers it: "Find duplicates"
  (`findDuplicateProgramsAcrossFiles()`) reports byte-identical content at
  ANY slot but only ever shows what matches; "Compare two files"
  (`findDivergentProgramsAcrossFiles()`) is strictly position-matched
  (same bank+number, different content), so a shifted-but-identical
  Program looks like two unrelated divergences and a slot only one file
  has is dropped by design. The missing question is a content-keyed SET
  DIFFERENCE: what does A have that B lacks by content, and vice versa.
  Proposed shape (recommendation, not decided): index each file's
  Programs by `contentHash`, drop empty/Init slots via the existing
  `looksLikeEmptyProgramName()`, then classify every Program as (1)
  identical elsewhere (same content, any slot -- optionally listed as
  "moved" when the slot differs), (2) "modified twin" (no content match,
  but the other file has a Program of the same name), or (3) unique to
  its side. Output = "Only in A", "Only in B", "Modified twins (same
  name, different content)", with "Moved" collapsed by default. Read-only
  first, jump-to-row via the existing `jumpToDivergence`-style mechanism.
  Cost is trivial (two hash maps over ~2,560 Programs per file).
  Known catches to decide before building: (a) `contentHash` covers the
  raw record INCLUDING the name (offset 4), so a rename-only difference
  reads as "different" -- a name-masked second hash would separate
  "renamed" from "edited"; (b) sample-based Programs embed their KSC's
  UUID, so if the two units assign different UUIDs to the same library
  (the open UUID-stability question in the KSC entry above) otherwise
  identical Programs will read as modified -- this comparison would be
  the first real victim of that, and a natural place for a UUID-masked
  hash; (c) Combis are NOT slot-independent -- their Timbre refs encode
  Program SLOT numbers, so the same Combi over shifted Programs differs
  byte-wise; a true slot-independent Combi comparison would have to
  compare Timbres by the referenced Program's CONTENT, a separate,
  larger design, so scope here is Programs only; (d) Programs have no
  confirmed field-level diff in the public repo (no offset map), so
  "modified twins" can only say THAT they differ, not WHY, unlike Combi
  divergence -- the private repo's `Prog_HD-1.txt`/`Prog_EXi*.txt` are
  the eventual source for a "what changed" description.
  **Scope decision (2026-09-25, project owner): Programs only first. IMPLEMENTED -- see entry 99.**
  Combis are deliberately out of scope for this comparison until the
  Program version exists and has been used on the real two-Kronos case.

- **RFC (2026-09-26): a real JavaScript table for the result sections
  (IMPLEMENTED the same day as Tabulator -- see entry 106).** Motivation from the project owner: the hand-rolled CSS
  tables have caused repeated layout trouble (entries 102-103: a `display:flex`
  `<td>` dropping out of the column layout, colours lost to Bulma's `.table td`,
  fixed-layout truncation), and the result sections need column search /
  filter / sort -- UI only, over the result arrays already in the page (no
  extra store) -- while still supporting collapsible "editor rows" (the Combi
  change breakdown with its resolve buttons; the Setlist row editors are the
  same idea).
  Constraints found in this repo: no build step, plain `<script>` tags and
  vendored files (`frontend/vendor/`: Bulma CSS, lit-html ESM), offline, runs
  in the CHOC WebView, embedded/obfuscated into release builds (size matters),
  dark theme + `--editor-accent`, ~2,500-row Program lists.
  Candidates (from general knowledge as of early 2026 -- verify versions,
  licenses and sizes before adopting): **Tabulator** (MIT, no dependencies,
  sort + header filters + virtual DOM, custom row content via `rowFormatter`,
  Bulma theme) -- recommended for a pilot; **DataTables** (mature child rows,
  Bulma integration; historically jQuery-based); **TanStack Table core**
  (headless, sort/filter/expanded state supplied, we render with the already-
  vendored lit-html -- no CSS-table layout at all, most code); **AG Grid
  Community** (master/detail is a paid Enterprise feature -- out); Grid.js /
  Simple-DataTables (light, no detail rows).
  Proposed spike (behavior of the frozen sidebar must not change): Tabulator in
  the "Only in A" section and the Compare COMBI table with an expandable
  change row; acceptance = sort, per-column filter, click-to-jump, expand with
  working ←/→ buttons, dark/orange theme, 2,500 rows scroll smoothly, one
  vendored file. Open: expandable rows under virtual scrolling need a height
  re-measure; whether the Setlist/Programs/Combis pane tables (drag-and-drop,
  accordion editors) are ever in scope -- not for the pilot.

- **RFC (2026-10-01): Cross Dataset results as a filter for the PGM/COMBI
  pane lists (design agreed; BUILT the same day in two iterations -- see
  entry 112: edit counter, store, toolbar, PGM dropdown for Duplicates /
  Differences / Compare PROG, COMBI dropdown for Compare COMBI. What's left
  open here is only the multi-pair idea below).** Each pane's toolbar becomes
  two Bulma half columns (`columns is-mobile`, tight gap): left = the name
  filter + None/All/Invert, right = a "Cross Dataset" label + a dropdown. The
  label scopes the entries, so a plain "Duplicates (n)" there cannot be
  confused with the per-pane Duplicates tab. The dropdown is enabled only after
  a Find whose pair includes this pane's dataset, and lists that file's
  categories from its own point of view: Duplicates, Only in this file,
  Renamed, Modified twins, Moved, Diverged slots (PROG); Diverged slots /
  Different songs (COMBI tab). "Only in the other file" is never offered (no
  such slots here); 0-row categories are disabled; hidden on the Duplicates
  tab. The slot filter is ANDed with the name filter and the bank buttons, via
  one shared helper next to `filterByName()`.
  - **Store**: a new `cross-dataset-results.js` (shaped like `datasets.js`:
    getter + `onCrossDatasetResultsChanged()` broadcast) -- the sidebar writes,
    the panes subscribe. Entries keyed by the UNORDERED pair (`min|max`) and
    indexed per dataset id (`perDataset[id] = { otherId, categories: {key:
    Set("bank-number")} }`), so a pane's lookup never depends on which file
    was A or B -- {1,2} and {2,1} yield the same pane filter data.
  - **ONE pair at a time for now** (project owner's decision): any change of
    sidebar dataset A or B clears the store and every pane filter, same as the
    sidebar already drops its results today. The sidebar's OWN cached results
    are not made A/B-symmetric (column order, resolve direction, and the Combi
    change descriptions the bridge re-derives bytes from are A/B-ordered --
    whether those descriptions read the same swapped is unverified), so a swap
    means a fresh Find.
  - **Later, possible: several pairs / several cross-dataset filters at
    once.** The per-dataset store layout already allows it (key by pair, keep
    several entries); what it would add is a "compared with which file" choice
    in the pane dropdown, since one dataset could then belong to several pairs.
    Deliberately not built until there's a real need.
  - **Prerequisite -- invalidation gap**: results are dropped today only on
    close or when the `dirty` flag FLIPS (`datasetsChanged()` in
    `cross-dataset-duplicates-panel.js`); further edits to an already-dirty
    file leave a stale result. Harmless-ish in the sidebar, wrong slots as a
    pane filter. Plan: a per-dataset edit counter in `listDatasets()`, results
    dropped when it changes.
  - First iteration: edit counter + store + two-column toolbar with the PGM
    dropdown for the Differences categories. Then Duplicates, Compare PROG, and
    the COMBI tab.

- **RFC (2026-12-07): hardening the CHOC <-> JS application layer with QuickJS
  (owner's decision 2026-12-12: order 1 -> 3 -> 2, runner and adapter in
  SHARED right away; STEP 1 BUILT 2026-12-12, see below).**
  **Step 1 as built:** `choc/javascript/` vendored from a08bfd8
  (CHOC_VERSION.txt); `js_test_runner` + `jstest.cmake` + README in diy-shared
  `desktop/jstest/`; registered from the PRIVATE module's CMakeLists.txt
  (diy-shared is only reachable there -- a public clone has no JS tests in
  ctest) as `js:<path>` (public frontend/) and `js-private:<path>`.
  `ctest -R '^js'`: 221 tests, 0.7 s, 220 pass. Changes vs. the RFC text below:
  (a) "missing summary = fail" became "printed nothing = fail" (most private
  tests print no summary line); (b) NEW rule, a printed line starting `FAIL`
  fails the test -- ~190 private tests (every effect codec, byte-fields, knob,
  ...) only print `FAIL -- ...` and never exit non-zero, so in ctest they'd
  be green whatever happened; (c) `/x.js` web-root imports (library.test.js
  -> `/modal-card.js`) resolve via WEB_ROOTS in the app's lookup order;
  (d) `cross-dataset-results.test.js` got a `// @jstest-prelude:` line.
  Negative controls run: FAIL line, process.exit(1), throw, missing import,
  unhandled rejection (and a late-handled one passing), silent test, endless
  loop (timeout), nested relative imports, exit after await, a mutated real
  codec test. **Found on day one:** private `common/effects/wet-dry-cells.test.js`
  fails (2 checks disagree whether the label is "Wet/Dry Mod.Source" or
  "Wet/Dry\nMod.Source") -- committed, was invisible before. Owner, same
  day: the "\n" is deliberate, set per component to shorten/align labels
  (e205828 put the unipolar label on one line, kept the bipolar wrapped) --
  so the TEST was stale; fixed (label checked per variant, rest compared).
  **Step 3 BUILT 2026-12-12 (bridge contract tests, `ctest -R '^bridge'`):**
  `bindEditorBridgeFunctions()` moved verbatim from main.cpp into
  src/bridge/EditorBridgeBindings.h, templated over the binder (app: the
  WebView; tests: diy-shared's `WebViewBinder`, which mirrors CHOC's JS
  side -- JSON {fn, params}, promise, native call after the caller
  continues, message-less reject). tests/bridge_contract_runner.cpp = fresh
  EditorBridge per test file + `fixtures.syntheticPcg` (written from
  tests/SyntheticPcg.{h,cpp} -- buildSyntheticPcgFile() and helpers moved
  out of pcg_file_test.cpp unchanged, now shared) + `fixtures.scratchDir`;
  the 3 UI-opening bindings (open/save dialog, openHtmlInBrowser) are
  stubbed {ok:false}. Target in the public CMakeLists.txt, guarded on
  `TARGET diy_jstest_host` (only with the private module). diy-shared's
  runner split into JsTestHost (library, the one QuickJS TU) + plain main,
  plus `--require-exit` (exit 4: an await that never settled). Tests in
  tests/bridge/: datasets (29 checks: open/reopen/missing, list shapes,
  decoded Set List params, raw record reads, library views, errors, stubs),
  writes (22: six refused writes leave bytes/dirty/editCount untouched; an
  accepted write reads back, shows in getEntries, dirties; saveFileAs
  clears dirty and the saved file reopens byte-identical), arguments (5
  checks + 12 `gap()`s pinning today's coercions, measured through the real
  JSON path: "1"/1.9/true/-0.5 as indices, bytes 300->44, -1->255, "7"->7,
  12.7->12, null->0 all {ok:true}; string bank/number reach real slots for
  reads AND writes -- step 2 must flip each gap deliberately). Controls:
  changed gap -> FAIL with a hint, hung await -> exit 4, contract break ->
  FAIL. Found on the way: (1) a Uint8Array argument arrives as a JSON
  object and every put refuses it -- callers must Array.from(); (2)
  ProgramInfo has two shapes: listPrograms() says setlistReferenceCount/
  combiReferenceCount(Available), findDuplicatePrograms() says
  setlistUsageCount/combiUsageCount(Available) for the same counters --
  UNIFIED the same day (owner's decision): both now say
  setlistReferenceCount/combiReferenceCount(Available), set by one helper
  (EditorBridge.cpp's setProgramReferenceCounts(), whole-file tables built
  once per call). Unifying exposed that the two weren't the same number:
  the #CMB column (PcgFile::combiUsageCounts()) counted every TIMBRE
  reference, the Duplicates panel (combiUsagesForProgram().size()) counted
  COMBIS. Owner chose Combis: combiUsageCounts() now counts each Combi once
  per Program, so #CMB equals the usage list's length (Set List counts
  already agreed). C++ test (one Combi layering INT-B 5 in two Timbres ->
  1; the old code fails it with 2), a bridge contract check that duplicate
  members carry their listPrograms() row's counters, #CMB tooltip and
  format doc §(Combi Timbre references) updated, mock passes the fields
  through; (3) CHOC's QuickJS has no BigInt. Not yet:
  mock_bridge.js drift check against these real shapes; the app was BUILT
  with the templated bindings but not launched.
  **Step 2 BUILT 2026-12-12 (strict bridge arguments):** the readers in
  EditorBridge.cpp (intArg/boolArg/stringArg/bytesArg/intArrayArg/
  targetsArg/placements) keep "missing or null = not given -> fallback"
  (JS undefined/NaN arrive as null; optional args rely on it) but throw
  `EditorBridge::ArgumentError` for a present value of the wrong type/range:
  integers must be integral numbers in int range (no "3", true, 2.9, 2**32),
  flags real booleans, strings strings, bytes integers 0..255 (null inside
  a byte array is refused too), list arguments real arrays, and
  {bank, number}/{srcBank, srcNumber, dstBank} members REQUIRED (they
  defaulted to 0). A guard in bindEditorBridgeFunctions()
  (EditorBridgeBindings.h, GuardedBinder -- the 50 bind lines unchanged)
  turns ArgumentError and any other exception into {ok:false, error:
  "<function>: argument N: expected ..., got ..."}, never CHOC's
  message-less reject; applyCombiCopyRaw()/applySetlistEntriesCopyRaw()
  (private-module callers, outside the guard) catch it themselves. Real
  hazards closed, each measured before: copySetlistEntries with a non-array
  slots argument copied ALL 128 slots; a resolve target/placement missing
  its number/bank meant slot/bank 0; string bank/number reached real slots
  for writes. Audit first (why 3 came before 2): all 116 frontend call
  sites pass clean types -- dataset ids from bridge results or
  Number(select.value) (pane.js, cross-dataset panel), bank/number/slot from
  bridge results, drag payloads JSON round-trip numbers, the Combi copy
  dropdown parseInt()s, flags are literal booleans; the private frontend
  calls none of these by name, the private C++ only the native Raw methods.
  arguments.bridge.test.js now has 47 checks (every former gap() is a
  refusal check with its exact message, plus slots/targets/placements
  cases and "nothing touched, still clean"); gap() removed from the kit.
  Full ctest 229/229. NOT done: the app wasn't launched (the screenshot
  scenes would exercise the real UI end to end, but they rewrite the docs'
  PNGs and need the private PCG folder -- the owner's call); the private
  module's own bindings (e.g. LibraryExtension's number()) still coerce --
  out of this step's scope.
  **mock_bridge.js drift check BUILT 2026-12-12**
  (tests/bridge/mock-drift.bridge.test.js, in `ctest -R '^bridge'`): the
  runner hands the test `fixtures.mockBridgeSource` and
  `fixtures.boundFunctions` (recorded while binding); the mock runs from
  its source with a fake `window`, so the real bindings stay put (its three
  pane.js helpers, looksLikeEmpty*Name, are stand-ins -- pane.js needs a
  DOM). Same calls on both, results compared by SHAPE (keys + JS types,
  recursively); an empty list on either side is a SKIP line, not a pass.
  Function coverage is pinned both ways: 13 real functions have no mock
  (KNOWN_UNMOCKED in the test) -- the frontend CALLS 8 of them, so in
  plain-browser mode the cross-dataset Find (4 calls), resolving a Combi
  change, Reset Combi, and dragging a Program within/to a bank fail with
  "not a function"; the mock-only one is the private openSgx2EditorWindow.
  Drift found and FIXED in mock_bridge.js: open results lacked
  dirty/editCount; Set List entries lacked rawBankCode/bankName/transpose
  (now 0/""/0, the real values for a mock INT-A slot); duplicate-Program
  members carried listPrograms()'s *ReferenceCount fields (now only the
  real *UsageCount names, fed from them); a raw NUL byte used as a key
  separator (line ~1404) is now the `\u0000` escape -- same string, but the
  file is text again (CHOC and grep treated it as binary). 29 checks + SKIPs;
  negative control (mock drops `transpose`, adds a field) -> both reported,
  exit 1. Also noticed: `insertSetlistEntry` was bound but nothing in either
  frontend ever called it (added in 682dfe0 for an "Insert SET BREAK/GIG
  before…" row-menu action that was never built) -- the binding and its
  EditorBridge wrapper were REMOVED the same day (owner's decision).
  PcgFile::insertSetlistSlot() stays (no caller, no test yet): the private
  module's Library RFC plans its drop-insert on it; its doc comment now
  says so.
  **Same day, the 8 UI-called functions MOCKED** (owner's request):
  findDuplicateProgramsAcrossDatasets, findDivergentProgramsAcrossDatasets,
  findProgramDifferencesAcrossDatasets, findDivergentCombisAcrossDatasets
  -- straight ports of PcgFile's algorithms (same rules, partner preference,
  pair dedup, sort order), with a mock record's CONTENT = every field except
  slot and reference counts (programContent()/combiContent()) standing in
  for the hashes; resolveCombiDivergenceChange -- the real Timbre lines
  ("Timbre N: <ref> -> <ref>" via the real describeTimbreRef() wording,
  "status: ...", "Volume a -> b") plus the "Other section differs"
  catch-all, each able to copy itself across, same error texts;
  moveProgramWithinBank/moveProgramToBank (one shared
  repointProgramReferences() that collects all referrers before rewriting
  any, so shifted ranges can't re-catch; vacated source = the bank's Init
  Program); resetCombi (blank from a same-bank Init Combi donor, may be
  itself, renamed "- Init Combi -", nothing repointed). KNOWN_UNMOCKED is
  down to 5, none UI-called. The drift test now builds real divergence: the
  runner writes `fixtures.syntheticPcgVariant` ("Test Combi" Timbre 1 ->
  Program 6 instead of 5 -- the bridge can't write Combi bytes and the
  synthetic file has no Init Combi donor) and renames Program 0/2 through
  the bridge; real and mock results of all 8 compared by shape with data on
  both sides, plus behaviour checks (real: "renamed" row, the named Timbre
  change, resolve makes the divergence disappear on both sides, a move
  repoints all 3 Set List refs of the 2 shifted Programs). Not checked: the
  mock in a real browser page (it runs here from its source in QuickJS, the
  pane.js helpers stubbed). The older mock loops repointing Program refs
  (swapProgram/resolveDuplicateProgram/compactProgramBank) were merged into
  repointProgramReferences() the same day (owner's request) -- now the one
  place; it also moves each referrer at most once. That fixed a real mock
  bug: compactProgramBank() rewrote references to numbers its bank doesn't
  hold to `undefined` (48 of 92 refs broke, 50 "repointed" for 1 moved
  Program; now 0 broken, 10 repointed). swap/resolve counts unchanged
  (10/5). The drift test now also compares these three with the real bridge
  and checks every mock Program reference keeps an integer number -- run
  against the old mock, exactly that check fails (48).
  Original RFC text, project owner's framing: "harden our application layer of
  CHOC and JS by QuickJS". Read here as: use CHOC's own QuickJS engine
  (`choc/javascript/`, upstream, same commit we vendor) as a HEADLESS JS
  runtime in `ctest` -- for the frontend's tests and for the bridge contract --
  NOT as a second engine inside the shipping app (see Non-goals).
  **Verified facts (spike, real bytes, no guessing):**
  - Our vendored CHOC (a08bfd8) leaves out `choc/javascript/`. Upstream's
    `choc_javascript.h` + `choc_javascript_QuickJS.h` (~2.2 MB amalgamated
    QuickJS, MIT) at EXACTLY a08bfd8 are byte-identical to upstream `main`
    today, and compile against our vendored tree unchanged (clang++ -O1:
    ~27 s for the one TU, ~940 KB test binary).
  - `Context::runModule(code, resolver)` runs our ES-module tests as they are.
    A ~40-line runner (console.log/error + `process.exit` shims, resolver =
    "read the file relative to the test") ran **all 205 `*.test.js` files**
    -- this repo's `frontend/` (incl. the 4 Setlist codecs, setlist-print),
    the private module's `frontend/` (sgx2-codec, exi-common-codec 332 checks,
    every per-effect `codec.test.js`), and SHARED's `demo-script.test.js` --
    all exit 0, 2-42 ms each. Negative controls: a forced failing check -> exit
    1 with the FAIL line; a missing import / thrown error -> exit 2.
  - **Pitfall found:** CHOC's QuickJS `pumpMessageLoop()` is an empty
    function and nothing in the wrapper calls `JS_ExecutePendingJob`, so any
    `await`/`.then` silently never runs. `cross-dataset-results.test.js` (async
    IIFE, plain script) printed NOTHING and still "passed" exit 0. Fix,
    verified: construct `quickjs::QuickJSContext` ourselves (the
    `Context(std::unique_ptr<Pimpl>)` ctor is public), keep the raw pointer,
    drain `JS_ExecutePendingJob(raw->runtime, ...)` after the run -> 7 jobs,
    "33 passed, 0 failed". `JS_SetMemoryLimit`/`JS_SetMaxStackSize` reachable
    the same way. Consequence for the runner: drain jobs, AND treat "no
    summary line printed" as failure, never as success.
  - **The bridge coerces silently** (`intArg()`/byte readers in
    EditorBridge.cpp, probed with real `choc::json::parse` + the same
    `getWithDefault<double>` path): `"3"` -> 3, `true` -> 1, `2.9` -> 2,
    `-0.5` -> 0, `{}` -> -1, 2^32 -> INT_MIN (float->int out of range is UB);
    a record byte 300 -> 44, -1 -> 255 (also UB), 255.7 -> 255. JS
    `undefined`/`NaN`/`Infinity` all serialize to `null` -> fallback -1
    (safe, range checks refuse it). So a frontend bug passing a string or a
    float bank/number acts on a REAL slot instead of failing, and a codec bug
    producing an out-of-range byte gets written as a different byte.
  - CHOC's `WebView::invokeBinding` turns any C++ exception into a bare
    `reject()` -- no message reaches the JS side.
  **Proposal, in small steps (each its own commit, each proven before the
  next):**
  1. **Headless JS tests in ctest** (the "Current top priority" in CLAUDE.md
     -- the `.test.js` half is "Not built yet"). Vendor `choc/javascript/`
     from a08bfd8 (record in CHOC_VERSION.txt). One `js_test_runner`
     executable (QuickJS compiled once, its own TU, test-only -- never linked
     into kronos_editor), job-queue drain + memory/stack limits + a timeout
     via `Context::cancel()`, missing-summary = fail. CMake globs `*.test.js`
     -> one `add_test()` per file. Plain-script tests (cross-dataset-
     results) get a `// @concat: cross-dataset-results.js` header the runner
     honours, replacing the cat | osascript recipe. Ends the "no node here"
     workaround (memory note) for good.
  2. **Strict bridge arguments.** Replace `intArg()`/`bytesArg()` & co. with
     checked readers: integer-valued number in a stated range, else a
     `makeError("arg 2 (bank): expected integer 0..N, got \"3\"")`; bytes must
     be integers 0..255, exact length where the record size is known. Plus
     one try/catch per binding in `bindEditorBridgeFunctions()` returning
     `makeError(e.what())` instead of CHOC's message-less reject. C++ tests
     for the readers in pcg_file_test style.
  3. **Bridge contract tests from JS.** `bindEditorBridgeFunctions()` is
     templated over a "binder" (anything with `bind(name, fn(ValueView))`):
     the WebView in the app, a QuickJS adapter (ArgumentList -> Value array)
     in tests. Then JS test scripts call the REAL EditorBridge with a real
     fixture .PCG exactly as the frontend does (`await getEntries(1, 0)`):
     return shapes, `{ok:false}` paths, and a small table of hostile
     arguments (strings, floats, 2^32, 300-byte, wrong record length) that
     must all be refused with the dataset left byte-identical (`isDirty` false,
     save == original). Also the place to check `mock_bridge.js` (1,447 lines,
     hand-maintained) against the real shapes so it can't drift unseen.
  **Glue rule (CLAUDE.md, D12):** the runner (step 1) and the binder adapter
  (step 3) are app-agnostic glue the Maschine editor would use identically
  (SHARED's own `demo-script.test.js` already ran under the spike) -> they
  belong in `SHARED/desktop/jstest/` with a `jstest.cmake`
  (`diy_js_tests(<dir>...)`), same shape as `demo/demo.cmake`, CHOC from the
  app's own include path. The strict arg readers (step 2) and the binding
  list stay here (Kronos-specific).
  **Non-goals:** QuickJS inside the shipping app (a second engine next to
  WebKit, ~2 MB, two places one codec could behave differently -- the
  WebView stays the only runtime for real UI); DOM/`.test.html` harnesses
  (stay browser-only; headless Chrome remains the tool there); fuzzing
  beyond a fixed hostile-argument table until step 3 shows it's needed.
  **Open for the owner:** (a) step order -- 1 is pure win, 2 changes visible
  behaviour (a call that "worked" with a string now errors), so 3 before 2
  would first PROVE every current frontend call passes clean types; (b)
  SHARED placement now, or here first and moved on the Maschine editor's
  first use; (c) does the QuickJS TU's ~27 s compile matter for the
  "fast test target" goal (it's built once, cached by CMake).
  Spike source (throwaway, not in any repo): the session scratchpad's
  `spike/qjs_run.cpp`, `spike/script_run2.cpp`, `argprobe.cpp`.
