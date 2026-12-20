// The Usage Guide's own content (2026-09-05), rendered by help.html via
// markdown-lite.js's renderMarkdownToHtml(). A deliberately short IN-APP
// quick reference, not a copy of the full docs site (docs/content/guide/*.md,
// published at /guide) -- this is meant to fit one modest window without
// scrolling forever, and is expected to grow incrementally as features are
// added (per direct request: "We will extend this over time"), not to
// duplicate the Hugo site's own much longer walkthrough page-by-page.
//
// A plain JS template-literal string, not a separate .md file fetched at
// runtime -- loaded exactly like every other frontend/*.js file (a plain
// <script> tag, no build step), rather than adding a new "fetch an arbitrary
// asset through CHOC's fetchResource" code path that nothing else in this
// app currently exercises.
const USAGE_GUIDE_MARKDOWN = `
# DIY Kronos Editor -- Usage Guide

A quick reference for how this app is laid out and how its drag-and-drop
editing actually behaves. This window is independent of the main one -- drag
it to a second screen and leave it open while you work.

## The two panes (Norton-Commander style)

The app is always showing two panes, A (left) and B (right). Each pane
independently picks:

- a **dataset** -- one of the open .PCG/.SNG files (Open... in the topbar
  loads a new one)
- a **category** -- Setlist, Combis, Programs, Duplicates, or Internals

Both panes can show the same dataset from two different angles (e.g. two
different Set Lists side by side), or two entirely different files for
comparison. The **⇄** button between the panes swaps which physical side
each pane is showing on. The **Left only / Both / Right only** buttons in the
topbar hide one pane to give the other the full window width -- handy on a
small screen.

## Structure inside a pane

- **Setlist**: 128 Set Lists, 128 slots each. A slot points at a Program or a
  Combi, plus Color/Volume/Hold Time/Font size/Transpose/Comment.
- **Programs** / **Combis**: every bank, filterable by bank and by name.
  A small waveform icon after a Program's engine type (HD-1) shows where
  its samples come from: orange = user samples (a .KSC user bank or
  Sampling mode), light gray = a Korg EXs library, none = ROM only --
  shown wherever that Program appears or is referenced.
  Expanding a Combi lists its switched-on Timbres with their MIDI channel
  ("Ch 1".."Ch 16", "Gbl"); "(vol 0)" marks one that is on but silent.
- **Duplicates**: byte-for-byte identical Programs and Combis (empty slots
  left out). Click a copy to keep it and resolve the others into it
  (Shift+click: show it in the opposite pane). The "by bank pair" view
  resolves every duplicate between two banks at once, e.g. keep U-C,
  clear the U-CC copies.
- **Internals**: raw structural info, mostly for debugging the file itself. **Sample banks (UUID)**
  lists every sample bank the file's HD-1 Programs play, by bank ID -- what another Kronos needs
  installed and loaded besides ROM (Wave Sequence and Drum Kit samples not counted yet). A
  missing bank under **Program banks** can be added there too (Init bank as HD-1 / EXi).

The filter box does a live, display-only substring search -- it narrows what
you see, never what's actually in the file. Setlist's **A-Z / Z-A** buttons
are different: they **physically reorder every one of the 128 slots**, real
bytes, immediately, no undo.

## Drag-and-drop: copy, move, and swap

Every table (Setlist, Programs, Combis) uses the same drag gesture,
with a copy/move/swap decision made per-category:

- **Drop directly onto a row** to copy the dragged slot's content onto it.
- Setlist / Programs: this only works onto an **empty** target -- a row
  that's already in use never even lights up as a drop target, so there's
  nothing to undo by accident. Use **Reset entry** first (below) if you
  need to clear a slot to make it a valid target again.
- Combis: dropping onto an **empty** Combi copies, same as above. Dropping
  onto an **already-used** Combi instead **swaps** the two -- always safe,
  since nothing is destroyed either way.
- **Drop between two rows** (a line appears along the row's top/bottom edge)
  to **insert/move** it there instead, shifting the intervening slots down
  one. For Programs/Combis this works within the same bank, or across two
  different banks -- crossing a bank boundary overwrites whatever sits at
  the destination instead of shifting, since there's no "shift" concept
  spanning two independent 128-slot arrays. Setlist's insert only works
  **within the same Set List** -- a Setlist row can still be copied onto an
  empty slot of a *different* Set List (the onto-a-row gesture above), just
  not inserted/reordered into one.
- **Green** with a **"+"** cursor means the drop will copy. **Blue** means it
  will swap (Combis' onto-occupied gesture, or Programs' Shift+drop below).
  A line along an edge means insert. A "not allowed" cursor means exactly
  that -- nothing will happen if you let go here.

### The one modifier key: Shift, for Programs only

Hold **Shift before you start dragging** a Program (and keep it held) to
**swap** it with the target instead of copying onto it -- the only way to
exchange two occupied Program slots without losing either one's content.
Setlist and Combis don't use Shift at all; Combis get the same "exchange two
occupied slots" outcome for free by dropping onto an occupied Combi (no
modifier needed).

### Reset entry

Right-click any row, or click its **⋯** button, for a small menu with
**Reset entry** -- clears that one slot back to a blank, clearly-marked
placeholder ("- Init Setlist -", "- Init Combi -", or the bank's own factory
Init Program). Immediate, no undo, same as every other write in this app.
A Setlist row's menu also has **Reset to SET BREAK** and, on slot 000 only,
**Reset to GIG** (asks for the date) -- blank marker slots for **Print
Setlist** (below).

The **⋯** in the Programs/Combis table header offers **Reset all entries**:
it resets every row currently shown (after all filters), after one
confirmation. It's only there while the table shows rows. On Programs it
also offers **Copy visible entries to the other pane**: the rows shown
(empty slots left out) go into the file open in the other pane -- either
each to the same bank and number, or all into the next empty slots of one
bank you pick. Nothing is copied unless all of them fit; a choice that
can't work is greyed out with the reason.

Beside **None / All / Invert** on the Programs tab, **filter Init
Programs** hides the empty slots -- recognised by name ("Init Program",
"Init EXi Program", and this app's "- Init Program (HD1/EXi) -"), since
their content differs between files.

A greyed-out bank button on the Programs tab is a bank the file doesn't
contain. Click it for **Init bank as HD-1** or **Init bank as EXi**: the
bank is added with 128 empty Init Programs of that engine type, ready to
copy Programs into. Note: once the file has the bank, loading it into the
Kronos also replaces that bank there (a file without it leaves the
Kronos's bank alone). Not yet tried on a real Kronos.

A Program row's menu also has **Compact bank**: all real
Programs of that bank move up in order, the empty slots go to the end, and
Set List/Combi references follow (experimental -- not yet verified on a
real Kronos).

The **⋯** in the Setlist table header offers: **Copy entire Setlist to
opposite** and **Copy entries from Setlist to opposite** (only the rows
shown, each to the same slot number -- both only when the opposite pane
shows a different Set List of the same dataset), **Reset entries** (the rows
shown), **Compact Setlist** (songs move up, empty slots to the end) and
**Print Setlist** (a leadsheet of song names and comments, two pages per A4
sheet, opened in your browser -- print it or save it as PDF from there; macOS
only for now). A \`---- SET BREAK ----\` slot ends a set (each set starts on a
new page); a \`---- GIG 2025-10-28 ----\` slot puts the gig date in every page
header.

## Cross-links and navigating between panes

Anywhere a slot references another one -- a Setlist slot's Program/Combi, a
Combi Timbre's Program -- clicking it **jumps straight there in the same
pane**, keeping a per-pane Back/Forward history (the ← / → buttons next to
the category tabs) so you can always get back to exactly the row you came
from.

**Shift+click** the same reference to jump in the **opposite pane** instead
-- it switches that pane to the right dataset/category first if it isn't
already showing it. This is the fastest way to compare "what does this
Combi's Timbre 3 actually sound like" without losing your place in the pane
you started from.

## Cross-dataset tools (⧉)

The **⧉** button in the topbar (next to Left only / Both / Right only) opens a sidebar
with four tools that work on two open files at once, independent of either pane. Pick
the two files in the **A** and **B** dropdowns (they follow files being opened/closed),
press **Find** -- one Find runs all four tools at once, the toggle at the top only switches
which result you see. The result appears below as one table that fills the pane (only its rows
scroll; click a column header to sort, type in the box under it to filter):

- **Duplicates** -- finds Programs with the same content in both files, at any slot
  (matched by content, ignoring the slot-dependent header bytes and Drum Track reference).
- **Compare PROG** / **Compare COMBI** -- finds every Program (or Combi) slot both files
  actually have at the same position that's **diverged** between them -- two backups of
  what's meant to be the same setup that have since drifted apart. A Combi row summarises
  what changed (Volume, Timbres, IFX, MFX, TFX, EQ, Mixer) and how many things differ; a
  Combi with a different name and more than 3 changes shows **Different song** instead. Slots named "Init Combi" on
  both sides are hidden by default (a checkbox shows them).
- **Differences** -- matches **Programs by
  content, wherever they sit**, so a patch that just moved to another slot isn't
  reported as a difference. A dropdown picks the category to show: only in A, only in B,
  **Renamed** (the same sound under a different name), **Modified twins** (same name,
  different content) or **Moved** (identical, different slot). Click a row to open
  A in the left pane and B in the right, each at its own slot. Programs only for now.

After a Find, each pane's Programs and Combis lists can be **filtered** to one result
category: the **Cross Dataset** dropdown next to the name filter lists that file's own
categories -- Duplicates, Only in this file / Renamed / Modified twins / Moved, Compare PROG
for Programs; All diverged / Edited / Different songs (Compare COMBI) for Combis. It turns orange while
filtering and resets when the result is gone (another pair, or either file edited).

For Combis specifically, a diverged row tells you *why*, not just *that* it differs.
**Click** it to expand a breakdown of exactly what changed -- a specific value where
it's known (a Volume, a Timbre's Program reference), or a named section otherwise (an
Insert Effect slot, its EQ, its Mixer settings). Each line has its own **←** / **→**
button: **←** copies B's value into A, **→** copies A's value into B -- "A"/"B" here
always mean this sidebar's own left/right columns, not whichever pane currently shows
which side (Left only/Both/Right only and **⇄** don't change that). Resolving a change
removes it from the list right away, and refreshes either pane if it's currently
showing the file that just changed.

**Double-click** a diverged row instead to jump both panes at once -- A's copy of that
slot into the left pane, B's into the right -- for a live side-by-side look. (A Program
row does the same thing on a single click, since it has no further breakdown to expand
yet.)

## Saving

Every edit above writes straight into the loaded file's own in-memory bytes
immediately -- there's no separate "commit" step and no undo. Nothing
reaches disk, though, until you click a pane's own **Save As...** button and
pick a destination via the native Save dialog.

---
*This guide is a living document -- it'll grow as new features land.*
`;
