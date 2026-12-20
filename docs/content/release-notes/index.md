---
title: Release Notes
links:
  - title: What's changed, release by release
    description: a running, user-facing summary of what each tagged version added or fixed -- see STATE.md in the repo for the full day-by-day history
menu:
    main:
        weight: 7
        params:
            icon: calendar-stats

toc: true
---
A short, user-facing summary of what changed in each tagged release -- not a full commit
log (see [`STATE.md`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/blob/main/STATE.md)
in the repo for that level of detail).

## Unreleased

- **Add a missing Program bank**: a greyed-out bank button on the Programs tab (a bank the
  file doesn't contain) now offers **Init bank as HD-1** / **Init bank as EXi** -- the bank is
  added with 128 empty Init Programs, with the checksum and bank list the Kronos expects.
  Loading such a file into the Kronos then replaces that bank there too. Not yet tried on a
  real Kronos.
- **Copy visible entries to the other pane** (Programs header **⋯**): copies all Programs the
  table shows at once -- to the same slots, or to the next empty slots of one bank -- all or
  nothing.
- The header **⋯** of the Programs/Combis tables only appears while the table shows rows.
- **filter Init Programs** checkbox beside None / All / Invert on the Programs tab: hides the
  empty slots (by name -- Korg's and this app's Init names; their content differs between files).
- **Internals -> Sample banks (UUID)**: every sample bank the file's HD-1 Programs play -- ROM,
  Sampling RAM, Korg EXs libraries (EXs272 included) and user banks -- with its bank ID, how
  many Programs play it and which multisamples. Multisamples played only through Wave
  Sequences or Drum Kits aren't counted yet.
- **Internals -> Program banks**: a bank the file leaves out offers the same **Init bank as
  HD-1 / EXi** as the Programs tab.
- A Program's sample list now shows EXs272 zones as "EXs272 KApro Showcase", not as a user bank
  (the icon already counted them as Korg EXs).
- Fixed: the in-app **Usage Guide** was blank since the Print Setlist release (two code marks
  ended its text early).
- **Cross Dataset: the same name with different padding is no longer "Renamed"**. Korg files
  fill short Program names with spaces or with zero bytes; two otherwise identical Programs
  now count as the same sound (Moved / Duplicates) instead of renamed.

## 0.1.15 (latest)

Everything since 0.1.12 -- 0.1.13 and 0.1.14 were tagged without notes of their own.

- **Filter box on the Programs and Combis tabs**: the name search, None/All/Invert, the
  Cross Dataset dropdown and the bank buttons now sit together in a **Program filter** /
  **Combi filter** box above the table. Click its title to fold it away and give the table
  more room; the app remembers the choice. See
  [Browsing Programs and Combis](/guide#browsing-programs-and-combis).
- **Korg's EXs272 "KApro Showcase" library is marked as a Korg library** (light gray
  waveform icon) instead of as user samples (orange). Korg's newer EXs libraries use the
  same kind of ID as user sample banks; the app now recognizes the ones it knows. See
  [Sample-based Programs](/guide/prog#sample-based-programs).
- **#CMB counts Combis**: a Combi that plays the same Program in several Timbres now counts
  once, so the Programs table's #CMB matches the list you see when you expand the row.
- Tables reach the pane's border (no more small gap left and right of each row), and the
  controls sit right under the tabs.

- **Fixed: edits saved by earlier versions could be lost on the Kronos.** A `.PCG` holds a
  checksum for each bank and for the Set List data, and the Kronos checks it when loading.
  The app didn't update it, so the Kronos ignored the edited parts -- e.g. a Combi copied
  into U-G didn't appear, with a "File not found" message. Saving now updates every
  checksum. **Open and save again any file you edited with an earlier version** before
  loading it on the Kronos.
- **Fixed: copying, moving and resetting Programs, Combis and Set List slots moved 4 bytes
  wrongly.** The app read every record 4 bytes too early, so a copied Program or Combi lost
  its own last 4 bytes and changed the last 4 bytes of the record in front of it (writing
  into a bank's first slot changed the bank's ID); a moved Set List slot carried half of its
  name in the Set List data. Reading was not affected. Records are now read where the
  Kronos puts them. If you copied, moved, sorted or reset entries with an earlier version,
  check those entries on the Kronos.
- **Cross Dataset Duplicates/Differences: HD-1 copies of the same sound now match.** An HD-1
  Program is 3706 bytes (Korg's own size), but each slot holds 4960; the bytes after the
  Program differ between copies and made identical sounds look like "modified twins".
- **Fixed: table tooltips** (Cross Dataset tables) showed as a white box.
- **Fixed: dragging a Program or Set List entry onto an empty Combi slot** in the other pane
  started a Combi copy (of whichever Combi had that bank and number). Each table now only
  accepts its own kind of row.
- **Fixed: Combis "Reset all entries"** stopped before the last slot (sometimes the one
  before it) when the bank had run out of blank Combis to copy from.
- **Copying a Combi to another dataset**: one button per destination bank places all
  missing Programs of that engine at once, in free slots one after another (e.g. U-DD 032,
  033, ...); each row names the Timbres that use its Program (`T01, T08: ...`); **Revert**
  clears every choice so you can place them by hand. See
  [Combi](/guide/combi).
- **macOS app icon** for the downloaded app.

- **Sound packs with missing banks show correctly**: a backup or sound pack can leave out
  banks anywhere -- e.g. a commercial sound pack with U-AA to U-FF but no U-G. The app now
  reads from the file which banks it contains. Before, every bank after such a gap showed
  one bank too early (U-AA as U-G, U-FF as U-EE), its Combi bank showed as INT-A, and Combis
  seemed to point at missing or empty Programs.
- **KARMA GEs**: expanding a Program shows its KARMA GE by name; expanding a Combi shows its
  KARMA modules A-D, a muted one dimmed. A User GE (from a `.KGE` file) is marked orange.
  See [KARMA GEs](/guide/prog#karma-ges).
- **Samples by name**: expanding a Program lists which multisample each zone plays -- ROM and
  Korg EXs libraries by name, user sample banks by ID. See
  [Which samples, by name](/guide/prog#which-samples-by-name).
- **Print a Set List**: **Print Setlist** in the Setlist table's header menu opens a
  leadsheet in your browser -- song name, the slot's comment exactly as stored, and the
  Kronos slot number, two A4-landscape pages stacked on each A4 sheet with a cut line. A
  song is never split across pages; print it or save it as PDF from the browser. macOS only
  for now. See [Printing a Set List](/guide/setlist#printing-a-set-list).
- **Set breaks and gig date**: a slot's row menu has **Reset to SET BREAK** (anywhere) and
  **Reset to GIG** (slot 000, asks for the date). These named marker slots live on the
  Kronos itself; the printout starts each set on a new page and puts the gig date in every
  page header.
- **Set List header menu** (the **⋯** in the table header): **Copy entire Setlist to
  opposite**, **Copy entries from Setlist to opposite** (only the rows shown, to the same
  slot numbers), **Reset entries** and **Compact Setlist** (songs move up, empty slots to
  the end). It replaces the old "Copy all to opposite" button.
- **Reset entries** on a Set List is now instant -- resetting all 128 slots used to take a
  long time.
- **Programs / Combis**: **Reset all entries** in the table header resets every row shown;
  **Compact bank** (Program row menu) moves real Programs up and empty slots to the end,
  with every Set List and Combi reference following (experimental -- not yet checked on a
  real Kronos).
- **Combi Timbres** list: shows each Timbre's MIDI channel, marks Timbres that are on but at
  Volume 0 with "(vol 0)", and hides only the Timbres that are Off.
- **Duplicates**: clicking a copy keeps it and resolves the others (Shift+click jumps to it
  in the opposite pane); a new "by bank pair" view resolves many groups at once; empty
  slots are no longer listed as duplicates.
- Fixed: sorting, moving or copying Set List slots could carry slot 000's hidden "first
  song of the Set List" marker to another slot. Every slot now keeps its own marker.
- The documentation screenshots are now generated by the app itself, so they match the
  current version.

## 0.1.12

- **One Find does everything**: in the Cross Dataset sidebar, a single **Find** now runs all
  four searches at once (Duplicates, Differences, Compare PROG and Compare COMBI -- about a
  tenth of a second for two full backups). The mode buttons only switch which result you
  see, and the panes' **Cross Dataset** filter offers every category right away.
- The sidebar now reads top to bottom: **Dataset A**, **Dataset B**, **Find**, then the mode
  buttons directly above the result they switch.
- Resolving a Combi difference with **←** / **→** no longer resets the panes' Cross Dataset
  filter.

## 0.1.11

- **Filter a pane by a Cross Dataset result**: the Programs and Combis lists now have a
  **Cross Dataset** dropdown next to the name filter. After a search, it narrows the list to
  one result category, seen from that pane's own file -- e.g. only the Programs that exist
  only in this file, the renamed ones, or the Combis that were edited versus replaced by a
  different song. It works together with the name filter and the bank buttons, and turns
  orange while filtering.
- New **Differences** search: matches Programs **by content, wherever they sit**, so a patch
  that only moved isn't reported. A dropdown picks the category: only in A, only in B,
  renamed, modified twins (same name, different content) or moved.
- **Duplicates** across two files now ignores the slot-dependent bytes of a Program (its
  record header and the Drum Track's Program reference), so the same sound in another
  backup or slot layout is actually found.
- Every Cross Dataset result table can be **sorted** by any column and **filtered** per
  column; only its rows scroll. **Compare COMBI** shows how many things changed, marks a
  renamed Combi with more than 3 changes as a **Different song**, and hides untouched "Init
  Combi" slots by default.
- Cross Dataset results are now reliably dropped as soon as either file is edited -- before,
  a result could go stale after more than one edit.
- A small **waveform icon** after a Program's engine type shows where its samples come from:
  orange = user samples (a .KSC user bank or Sampling mode), gray = a Korg EXs library.
- A Combi Timbre that points into a bank missing from a partial backup now says "(not in
  this backup)" instead of offering a dead jump.
- Files named on the command line open at startup (`kronos_editor a.PCG b.PCG`), the first two
  in the left and right pane.

## 0.1.10

- New **Cross Dataset analysis** sidebar (topbar button) that compares two open files:
  find the same Program in both, and **compare two files slot by slot** -- every Program or
  Combi that sits at the same position in both but has diverged.
- A diverged Combi shows **what** changed (Master/Timbre Volume, a Timbre's Program, or the
  IFX/MFX/TFX/EQ/Mixer section), and each change can be **copied from one file to the
  other** with a ← / → button.
- The sidebar can be resized.
- Fixed a crash when a dataset changed after a secondary window had been closed.
- New public User Guide page for the cross-dataset tools.
- The experimental Program parameter editor window grew a lot (the SGX-2 editor, all 186
  effects, Insert Effect routing) -- visible only in builds that include the optional private
  companion module, not in the public build.

## 0.1.9

- Added an **"i" info button** next to the pane-visibility toggle that opens a Usage Guide
  in its own separate window, so it can be kept open on a second screen while you work.
- Reordered the category tabs so **Combis** sits between Setlist and Programs.
- Added an experimental **MIDI Settings panel** for managing MIDI SysEx device
  communication -- visible only in builds that include the optional private companion
  module, not in the public build.
- Published a new public reference page on the Kronos's MIDI SysEx protocol.

## 0.1.8

- **Programs and Combis now share the same drag-and-drop gestures**: swap two slots, move
  a slot within or between banks, or copy it onto an empty one -- with every affected Set
  List reference repointed automatically.
- Added a **"Reset entry" action** to quickly clear a Set List, Program, or Combi slot back
  to a blank, clearly-marked placeholder.
- Removed a restriction that used to block copying a Program onto a slot when identical
  content already existed elsewhere in the file.
- Dragging a Set List slot onto one that's already in use now refuses the drop instead of
  silently overwriting it.
- Fixed Set List A-Z/Z-A sorting so a freshly reset slot lands with the other empty ones
  instead of sorting alphabetically ahead of real content.
- Reworked the Duplicates panel: Combi support, a clearer resolve picker, and a new
  "consolidate" mode.
- Fixed a bug where quitting the app could sometimes leave it running in the background.
- Fixed macOS release builds ("app is damaged" on first launch, a missing execute
  permission, and shipping a real `.app` bundle) and the Windows build.

## Initial (0.1.0)

- Browse Programs, Combis, and all 128 Set Lists in a dual-pane, side-by-side browser.
- Reorder and copy Set List slots by drag-and-drop; edit a slot's Name, Color, Volume,
  Comment, and Font size.
- Detect byte-for-byte duplicate Programs and resolve a group in one click.
- Cross-links between Set List slots, Combis, and the Programs they reference, with
  per-pane jump history.
- Save an edited file via a native Save dialog.
- One shared codebase, with native builds for macOS, Windows, and Linux.
