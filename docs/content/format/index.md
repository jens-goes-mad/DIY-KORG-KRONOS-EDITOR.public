---
title: The .PCG/.SNG File Format
links:
  - title: Reverse-engineering the Korg Kronos backup file format
    description: container/chunk layout, Set Lists, Programs, Combis, and Combi Timbre references
menu:
    main:
        weight: 3
        params:
            icon: book

toc: true
---
This is the complete internals reference for the file format this project
parses. Korg has never published a single spec for this specific container
format, so the core of it was derived by hex-inspecting real backups and
confirming every offset against ground truth given directly (known
song/Combi/Program names, or deliberately-constructed test files that vary
one parameter at a time) -- nothing here is a plausible-looking guess left
unchecked. Alongside that, real external sources are used wherever they
exist and help: Korg's own SysEx/Parameter Guide documentation
(`docs/external/KORG/`, see `docs/external/README.md`) and an independent
third-party reverse-engineering effort
([DaBlick/PCG-Tools](https://github.com/DaBlick/PCG-Tools)), both
cross-checked against this project's own findings rather than trusted
blindly. Field names are our own working labels, not necessarily Korg's
internal terminology, unless stated otherwise.

The ground truth: real full backups of several Kronos units (~48MB each),
Korg's own factory `PRELOAD.PCG`, third-party sound packs, and purpose-built
test files created specifically to isolate individual fields (one of them
~36MB, including full instrument-bank data). Anything marked **CONFIRMED**
below was checked against one or more of these; anything else is a working
hypothesis.

Status legend used throughout: **CONFIRMED** (checked against real/known
data), **assumed** (mechanically plausible, not independently verified),
**unknown** (not yet investigated).

---

## Status at a glance

A quick summary before the full section-by-section reference below -- moved here from the
[Overview](/overview) page, which now stays high-level and links here for the technical
detail.

- **Container format**: chunked, RIFF/IFF-like but big-endian -- every chunk has a
  fixed 12-byte header, `[4-char tag][u32 size][4-byte unknown field "dwX"]`, followed
  by exactly `size` bytes of content (a nested chunk's own size is counted in full
  toward its parent's, all the way down). `PCG1` itself is a real top-level chunk
  spanning the rest of the file, not implicit padding before the "real" content
  starts. Top-level children of interest: `SLS1` (Set Lists), `PRG1` (Programs, 20
  sub-banks), `CMB1` (Combis, 14 sub-banks) -- `DKT1`/`WSQ1`/`GLB1`/`DPI1` (Drum Kits,
  Wave Sequences, Global settings, and one unidentified chunk) exist but are unexplored.
  See §1-§2.
- **Set Lists** (`SDB1`): all 128 Set Lists, 128 song slots each, extracted correctly --
  verified against real user-named lists and real song titles given directly as ground
  truth, not guessed. See §3.
- **Per-slot parameters** (`SBK1`): Program-vs-Combi flag, bank, number, color, hold
  time, volume, Font size, Transpose, and a free-text comment, all at confirmed fixed
  offsets within a 542-byte-stride record -- Font size and Transpose are each a few bits
  packed into bytes otherwise used by Color/Bank, confirmed via a purpose-built test file
  that isolated each field one at a time. See §4.
- **Instrument name cross-reference** (`CBK1`/`MBK1`/`PBK1`): every Set List slot's real
  Program/Combi name, resolved and shown inline -- confirmed against three independent
  named anchors. See §5.
- **Combi Timbre-to-Program references**: each Combi's 16 Timbres sit at a fixed
  188-byte stride starting 4802 bytes into the Combi's own record: byte 0 is the
  referenced Program's number, byte 1 a raw bank code, byte 2 an on/off/engine-type
  status (Internal/External/Ex2/Off). All 20 Program banks now have a confirmed raw
  Combi Timbre bank code, plus 9 more permanently-indexless codes (`GM` and the "g(d)"
  family) confirmed by name only -- an absolute, gapped numbering scheme (not simple
  file order), fully mapped as of 2026-08-14. Independently cross-checked against a
  third-party reverse-engineering of this same format,
  [DaBlick/PCG-Tools](https://github.com/DaBlick/PCG-Tools) -- both sources agree at
  every point they overlap, and it resolved what first looked like a gap in this
  project's own model (turned out to be a Combi sample whose remembered state didn't
  match what was actually saved in the file, not a parsing error). See §6.
- **Factory "Init Program" template bytes**: the raw record Korg ships for every
  untouched Program slot (`Init Program` for HD-1 banks, `Init EXi Program` for EXi),
  extracted and cross-verified against two independent real backup files -- now used
  directly by the Duplicates panel's "keep this one" feature to clear the other copies
  of a duplicate back to a real blank slot. See §5.5.
- **HD-1 multisample references**: each HD-1 Program names the multisample every
  oscillator zone plays by sample-bank UUID + number (both oscillators, 8 zones, same
  22-byte shape), and Korg's own UUID scheme tells ROM / EXs1-126 banks apart from
  generated ones (a user sample bank loaded from a `.KSC`, or EXs127+). Cross-verified
  against a real KSC's own manifest (its UUID, and 11 multisample names). Drives the
  app's sample (waveform) icon. See §5.8.
- **KARMA GE / Drum Track pattern references**: a Combi's 4 KARMA modules and a
  Program's one each name a GE by number (u16 little-endian): 0-2047 Korg's built-in
  presets, from 2048 User GEs from a loaded `.KGE` file (factory: `PRELOAD.KGE`, bank
  U-A) -- never data in the PCG. A Drum Track names a Preset
  or User pattern; User patterns aren't in the PCG. See §6.4.
- **Sample library files**: `.KSC` is a plain-text load script / name manifest, `.KMP` (one
  multisample) and `.KSF` (one sample, uncompressed 16-bit PCM) use the PCG's chunk framing;
  MS/DS numbering cross-checked against a real 514-sample library. Not read by the app yet.
  See §5.9.

Deliberately **not** solved yet: a handful of reserved bytes whose purpose isn't known
(a Set List slot's byte +29 still has unexplained bits even after Font size/Transpose were found), Drum
Kits/Wave Sequences/Global settings, and whether a Program's KARMA Switch/Fader Name
IDs and GE RTP data are safe to copy verbatim (the GE Number names a built-in or a
`.KGE` User GE, §6.4) -- `copyProgramFrom()` copies them with no special handling. See §8 for the full, numbered list of open questions.

---

## 1. Container format

The file uses a chunked container similar in spirit to RIFF/IFF/AIFF, but
**big-endian** sizes throughout (Korg's synth DSPs are historically
Motorola-style big-endian, unlike Microsoft's little-endian RIFF).

### 1.1 Fixed 16-byte file header

```
offset  bytes                              meaning
0       "KORG"                             magic
4       0x68                               Product ID (identifies "Kronos" specifically) -- assumed
5       0x00                               format flag: 00=PCG, 01=SNG (assumed) -- our real sample is a
                                            .PCG file and reads 0x00 here, consistent
6       0x02                               Main Version -- assumed
7       0x01-0x02 (varies by file)         Minor Version -- assumed
8       0x00-0x01 (varies by file)         checksum flag: 00=none, 01=checksum present -- assumed,
                                            location of any actual checksum not investigated
9-15    00 00 00 00 00 00 00               reserved, all-zero in every sample seen so far
```

Byte meanings above are **assumed**, not independently derived -- sourced
from an external reference ([`DaBlick/PCG-Tools`](https://github.com/DaBlick/PCG-Tools),
see §7) and cross-checked against this project's own real file's actual
byte values, which are consistent with every claim (including the format
flag reading 0x00 on a real `.PCG` file). Nothing downstream in this
parser depends on these fields yet.

### 1.2 Chunk framing — CONFIRMED (2026-08-08, revises an earlier wrong model)

After the file header, the rest of the file is a sequence of chunks, each
with a **fixed 12-byte header**:

```
[4-char tag][4-byte big-endian size][4-byte unknown field "dwX"][size bytes of content]
```

**Confirmed** via `docs/external/Synthify-Kronos-PCG-File-Structures.xlsx`
(fetched independently, see §9's external-references list), which
describes exactly this structure in its own words: "A Chunk has a header
consisting of three 4-byte sized objects... TAG1... size... dwX... Data".
Cross-checked against this project's own byte-level findings via two
*other* independently-fetched official/community documents
(`docs/external/KORG/SetList.txt` and `CombiAndSongTimbreSet.txt`, Korg's
own SysEx parameter documentation) -- every field offset in those documents
lines up exactly with this project's own confirmed on-disk offsets once
this 12-byte header (not the old 8-byte one) is accounted for.

This **revises an earlier, wrong model**: this project previously believed
an extra 4-byte field of unknown purpose *preceded* the tag, ambiguously
(sometimes present, sometimes not), requiring a chunk header to be searched
for at two candidate positions. That was backwards -- the unknown field
(`dwX`) isn't a prefix before the tag at all; it's the *third* word of a
fixed, unambiguous header, right after `size` and right before the content
starts. The old model's "try position 0, then position+4" logic happened
to self-correct the resulting drift often enough (especially for deep,
unscoped searches like finding `MBK1`/`PBK1` bank chunks anywhere in the
file) that it went unnoticed for a while -- but a strict top-to-bottom walk
of a file's *top-level* chunks (`PcgFile::topLevelChunkTags()`, added for
the Internals pane) drifted out of sync after the first nested chunk with
the old math, which is what surfaced this. `dwX`'s low byte is a
checksum in the bank chunks (§1.3); the rest of it is still unknown.

All tags found so far are 4 characters, first an uppercase letter,
remaining three uppercase letters or digits (`[A-Z][A-Z0-9]{3}`) --
`KORG`, `PCG1`, `DIV1`, `SLS1`, `SLD1`, `SDB1`, `STL1`, `SBK1`, `PRG1`,
`MBK1`, `PBK1`, `CMB1`, `CBK1`, `DKT1`, `WSQ1`, `GLB1`, `DPI1`, and
`DBK1`/`WBK1` (Drum Kit/Wave Sequence sub-banks, §7) and `INI1` (seen
once in the external reference, §7, purpose entirely unknown -- not
observed by this project directly yet).

A container chunk's own declared `size` covers *all* of its content,
including any chunks nested inside it -- i.e. for a chunk that's itself a
parent of children, the children's own full sizes (their own 12-byte
header plus their own content, recursively) sum to exactly the parent's
declared size, with no gap and no overlap. This is what lets a strict,
non-recursive walk of one level (e.g. `topLevelChunkTags()`) skip cleanly
from one top-level chunk directly to the next sibling, and what lets a
deep, unscoped recursive search (`collectChunks()`) find a chunk regardless
of how many levels it's nested at. Verified end-to-end via a synthetic test
fixture built with a *real* nested hierarchy (`PCG1 > SLS1 > (SDB1, SBK1)`,
`PCG1 > PRG1 > (PBK1, MBK1)`, `PCG1 > CMB1 > (CBK1)`, matching §2 below) --
deliberately reverting the header-size fix while keeping that nested
fixture makes the whole file fail to load at all ("No SDB1 chunk found"),
confirming this isn't just a cosmetic offset difference but the mechanism
a nested walk actually depends on.

### 1.3 Checksums in `dwX` — CONFIRMED (2026-12-02, extended 2026-12-06)

In every **data** chunk -- `MBK1`, `PBK1`, `CBK1`, `DBK1`, `WBK1`, `GLB1`,
and (2026-12-06) the Set List chunks `SBK1`/`SDB1` and the Drum Track
pattern chunks `DPN1`/`DPD1`/`DPV1` -- `dwX`'s **low byte is a checksum:
the sum of all the chunk's content bytes mod 256** (the upper bytes look like a type/version: `0x0005..` Program
banks, `0x0003..` Combi/Drum Kit banks, `0x0001..` Wave Sequence banks,
`0x0002..` GLB1). Checked against 18 real PCGs (all with the header's
checksum flag, §1.1 byte 8, = 1): it matched in all 369 such chunks the
Kronos or a vendor wrote; the only mismatches were banks this app had
edited. Containers (`PCG1`, `SLS1`, `PRG1`, `CMB1`, `DKT1`, `WSQ1`),
`DIV1`, `SLD1`, `STL1` and `DPI1` never match -- no checksum there.

**2026-12-06 extension**: PCG Tools (`DaBlick/PCG-Tools`,
`KronosPcgMemory.cs` `FixChecksumValues()`) computes the same sum into the
same byte for `PBK1`/`MBK1`/`CBK1`/`SBK1`/`GLB1`/`WBK1`/`DBK1` -- an
independent confirmation, and the pointer to `SBK1`, which the first check
had missed (it treated `SLD1`/`STL1` as leaves and never looked inside).
Re-checked with a walk into every container: `SBK1` 12/12, `SDB1` 12/12
(not in PCG Tools' list), `DPN1`/`DPD1` 1/1, `DPV1` 246/246 match; `DPS1`
(`0x400`) is a container. So until 2026-12-06 every Set List edit this app
saved also left stale checksums. Re-saving each of the 16 unedited real
PCGs with the full list gives a byte-identical file.

Open (§8 #11): PCG Tools takes the checksum flag from header **byte 7**
(0 = OS 1.0/1.1, no checksums; 1 = OS 2.x; 2 = OS 3.x), not byte 8; every
file at hand reads `02 01` there, so both readings agree on all of them.
PCG Tools also says OS 1.5/1.6 files carry a second copy of each checksum
in an `INI2`/`INI3` chunk (bank's entry + 54) -- no such file at hand, and
`save()` doesn't update it.

Found the hard way: a backup edited with the app (Programs copied into
U-DD/U-EE, a Combi into U-G 127) loaded on the Kronos with "File not found" and without
the new Combi -- the three edited banks' checksums were stale. The same
file with only those three bytes corrected is what `PcgFile::save()` now
writes (`updateChunkChecksums()`, only when the header flag is 1); an
unedited file still saves byte-identical. Hardware confirmation of the
corrected file: pending.

## 2. Chunk hierarchy

```
PCG1                                -- whole-file container
 ├─ DIV1                            -- which banks the file contains (§2.1)
 ├─ SLS1                            -- Set Lists (all 128 of them -- see §3, §4)
 │   ├─ SLD1
 │   │   └─ SDB1                    -- Set List NAMES (§3)
 │   └─ STL1
 │       └─ SBK1                    -- Set List per-slot PARAMETERS (§4)
 ├─ PRG1                            -- Programs: 20 sub-banks (§5.2)
 │   └─ MBK1 / PBK1  x0..20         -- in bank order, MBK1/PBK1 per bank's engine
 ├─ CMB1                            -- Combis: 14 sub-banks (§5.1)
 │   └─ CBK1  x0..14
 ├─ DKT1                            -- Drum Kits (DBK1 banks, §2.2, §5.10)
 ├─ WSQ1                            -- Wave Sequences (WBK1 banks, §2.2, §5.10)
 ├─ GLB1                            -- Global settings -- NOT explored
 └─ DPI1                            -- User Drum Track patterns (per PCG Tools):
     ├─ DPN1, DPD1                     DPD1 = pattern names + headers
     └─ DPS1 > DPV1 ...                the patterns -- seen in one file, NOT decoded
```

`PCG1` itself is a real, explicit chunk (its own 12-byte header, §1.2)
starting at byte 16, immediately after the 16-byte file header (§1.1) --
**not** implicitly consumed by that file header. Confirmed directly
against a real 36MB backup: `PCG1`'s own declared content size exactly
spans the rest of the file, and `DIV1`/`SLS1`/`PRG1`/`CMB1`/`GLB1` are its
direct children, one level inside its own content -- `topLevelChunkTags()`
(`PcgFile.cpp`) reads `PCG1` first and returns *its* children, not
whatever it finds naively starting at byte 16.

Only one `SLS1`/`SLD1`/`SDB1`/`STL1`/`SBK1` chain exists per file, but that
single chain holds all 128 of the unit's Set Lists internally (§3) -- this
is not a limitation.

**`SLS1` (and everything inside it) is entirely optional** -- CONFIRMED
2026-08-14 against two real third-party PCG sound-bank distributions
(both donated for testing) that contain zero `SLS1`/`SDB1`/`SBK1` anywhere: just `PCG1 > (DIV1, PRG1, CMB1)`
(one also with `WSQ1`/`DPI1`). Set Lists are one of several categories the
Kronos's own backup dialog lets you include/exclude, and sound-bank-only
distributions (the common case for sharing Programs/Combis, as opposed to a
personal backup) have no reason to include any. The editor originally
treated a missing `SDB1` as a fatal load error -- fixed; see STATE.md entry
38.

`SLS1`'s total size is far larger than `SLD1` alone -- the remainder is
`STL1`/`SBK1` (§4), which fully accounts for it (no further mystery region
left inside `SLS1` once `SBK1`'s own header + 128 blocks are subtracted).

### 2.1 DIV1 -- which banks the file contains — CONFIRMED (2026-11-15)

A file can leave out any bank, not just the last ones. The bank chunks carry
no bank number of their own (`dwX` holds no bank number either: two
files' copies of the same bank have different values). What says which bank each
chunk is: `DIV1`'s 44-byte content, a list of 16-bit big-endian
`(mask, value)` pairs:

```
content offset  field
4   u16be  Program bank mask, bits 0-15 = Program banks 0-15 (§5.2's index)
6   u16be  0x0015 in every file seen (21; meaning not known -- see §8 #10)
8   u16be  Program bank mask, bits 0-3 = Program banks 16-19
10  u16be  0x0015 in every file seen
12  u16be  Combi bank mask, bits 0-13 = Combi banks 0-13 (§5.1)
14..       further pairs (Drum Kits, Wave Sequences, ... per the external
           reference, §7) -- not decoded
```

Bank chunks appear in ascending bank order: the n-th `MBK1`/`PBK1` chunk is
the Program bank of the n-th set bit, the same for `CBK1` and the Combi mask.

Checked against all 17 real PCGs at hand: in every one, the set bits count
exactly the bank chunks present. Ground truth from outside this project:

| File | Program mask | Combi mask | Independent source |
|---|---|---|---|
| a commercial sound pack, Kronos 1 file | `efff` + `0007`: banks 0-11, 13-18 (no USER-G, USER-GG) | `2000`: bank 13 (USER-G) | the pack's PDF: Combis in U-G, U-G/U-GG left free |
| the same pack, Kronos 2 file | same | `1000`: bank 12 (USER-F) | the PDF: Combis in U-F |
| a single-bank Combi export | none | `0080`: bank 7 (USER-A) | its file name |
| full backups | `ffff` + `000f`: all 20 | `3fff`: all 14 | -- |
| Korg's `PRELOAD.PCG` (Kronos 1 and 2) | `6fff`: 0-11, 13, 14 (ends at USER-BB, no USER-G) | `000f`: INT-A..D | -- |

With the masks, the sound pack's Combis resolve: of their 1,002 active,
non-default Timbre references to stored Program banks, 977 find their Program
(24 more point at GM banks). With file order they didn't: USER-AA..FF showed as
USER-G..EE, and 225 references pointed at a bank the editor thought absent and
31 at Init Programs.
The one reference still unresolved (one Combi's Timbre 8 -> USER-G 124)
points into a bank the pack doesn't ship -- the pack's own mistake,
on the Kronos it plays whatever that unit has there.

`bankNumbersOf()` (`PcgFile.cpp`) applies this; a file without `DIV1`, or whose
mask doesn't count exactly the chunks present, falls back to file order (the
only reading this project had before).

### 2.2 Bank IDs in the bank headers — CONFIRMED (2026-12-06)

Every bank chunk's content starts with three u32be: record count, record
size, **bank ID** (records follow). Pointed at by PCG Tools
(`PcgFileReader.cs`), checked against all 18 real PCGs: mapped as
Program `0..4` = INT-A..E, **`0x8000` = INT-F**, `0x20000 + k` = USER-A + k
(file index 6 + k); Combi `0..6` = INT-A..G, `0x20000 + k` = USER-A + k
(index 7 + k); the IDs give exactly the bank numbers DIV1's masks give
(§2.1) in every file, including the sound pack with gaps -- two independent
sources for the same answer. Drum Kit (`DBK1`) and Wave Sequence (`WBK1`)
banks carry the same three words (`0` = INT, `0x20000 + k` = USER-A + k).

**Records start right after these 12 bytes -- CORRECTED 2026-12-09.** Every
bank chunk's content is exactly `12 + count x size` bytes (all Program, Combi,
SDB1 and SBK1 banks checked in two full backups). Until
this date the app read records from content + 8, i.e. 4 bytes early: every
"record" was the previous record's last 4 bytes (for slot 0: the bank ID)
plus the real record minus its own last 4 bytes. Reading stayed right
because every offset had been measured in that frame -- the "+4 shift
against Korg's SysEx offsets" this document used to apply everywhere was
this framing error, not a property of the format: **a record's offsets are
Korg's SysEx offsets** (the name is bytes 0-23). Whole-record writes (copy,
move, swap, compact, reset) moved the wrong 4 bytes, though: the real last
4 bytes vary (Programs e.g. `64000000`, `1934a300`, `db00a0f8`; about half
the Combis `00003f3f`; meaning unknown) and stayed behind, and a write to
slot 0 hit the bank ID. Verified on a real copy (STATE.md #131); the
decoded content of all 18 real files was identical before and after the fix.
Set List slots (SBK1) were additionally misplaced, see §4.2.

### 2.3 Adding a Program bank — CONFIRMED byte for byte (2026-12-19)

A bank a file leaves out can be added with what §1.3, §2.1 and §2.2 already
say -- nothing else in the file names the banks:

- a `PBK1` (HD-1) or `MBK1` (EXi) chunk inside `PRG1`, between the banks
  with the next lower and higher number (bank chunks are in bank order);
- its content: count 128, record size 4960, the bank ID (§2.2), 128 records;
- `dwX` = `00 05 00 xx`, `xx` the content checksum (§1.3) -- `00 05 00` in
  every Program bank of all 18 real files, HD-1 and EXi alike;
- the bank's bit set in `DIV1` (§2.1);
- `PRG1`'s and `PCG1`'s sizes grown by the chunk's 12 + content bytes. The
  16-byte file header holds no size.

A Kronos itself fills an unused user bank of a full backup with 128
identical records, "Init Program" (HD-1) or "Init EXi Program". Checked by a
round trip on a real full backup: an HD-1 bank (USER-G) and, separately, an
EXi bank (USER-BB) cut out (chunk removed, DIV1 bit cleared, sizes shrunk)
and added again this way, with the cut bank's own records put back, gives
the original file **byte for byte**. The app's "Init bank as HD-1/EXi" fills
the bank with its own Init templates (`resources/Init-Program-*.raw`) instead;
such a file hasn't been loaded on a Kronos yet.

## 3. SDB1 -- Set List names — CONFIRMED

Found by grepping a real backup for known Set List/song names directly
(`"Rolling in the Deep"`, `"emergency exit"`, `"Wiener Hof Old Stars"`,
`"Misplaced Childhood"`) and reconstructing the byte layout around each
hit. This was necessary because the factory-preload data alone is
*misleading*: its slots are named after their demo engine/category (e.g.
`"HD-1"`, `"Combi"`), which looks like structural metadata rather than a
free-text name field until real user data is checked against it.

### 3.1 Header (8 bytes, at SDB1's content start) — CORRECTED 2026-08-08

```
offset  field                  sample value
0       u32be numSetlists      128       -- matches real hardware's 128 Set Lists
4       u32be bytesPerSetlist  3612      -- == 129 * 28
8..     `numSetlists` Set List blocks, `bytesPerSetlist` bytes each
```

**Was previously documented as a 12-byte header** with a leading `used`
field (sample value 344, "meaning unclear") before `numSetlists`. That
extra field never existed -- it was a misreading, caused by an unrelated
bug in this project's *chunk-level* header parsing (a 4-byte field, `dwX`,
that belongs to the chunk wrapper around SDB1, not to SDB1's own content --
see §1.2) that happened to shift every offset in this section by exactly
4 bytes in a way that canceled itself out end-to-end, so real Set List
names still decoded correctly despite the wrong field labels. Fixing the
chunk-level bug on its own (2026-08-08) broke this cancellation and
exposed the real, always-8-byte header underneath -- confirmed directly
against a real 36MB backup: `numSetlists`/`bytesPerSetlist` land exactly
where expected, and the whole 128-Set-List table (including all 5 real
user-named Set Lists in the exact confirmed order, §3.2) decodes correctly
with this header shape and no other. The 4 bytes left over
(`bytesPerSetlist * numSetlists` is 4 bytes short of the chunk's content)
are a third header word, the bank ID (`0`), see §2.2 -- the Set List blocks
start at content + 12, not + 8 (corrected 2026-12-09).

### 3.2 Set List block (129 x 28-byte records)

```
record 0        the Set List's own name
records 1..128   its 128 song/program slots, in order
```

Every record: `[24-byte ASCII name, NUL-padded][4-byte trailer]`.

| Trailer | Where |
|---|---|
| `28 0f 01 00` | The Set List's own name record (record 0) -- all 128 Set Lists. |
| `1e 02 00 00` | Every song slot (records 1..128) -- all 16,384 in every real file checked. |

**CORRECTED 2026-12-09.** This document used to describe the record as a
4-byte "marker" *before* the name, with `28 0f 01 00` flagging "the first
song slot" -- that was the same 4-byte misframing as §2.2: read 4 bytes
early, slot 0's "marker" is really the Set List record's trailer, and every
other slot's is the previous slot's `1e 02 00 00`. Since the trailer is the
same on every slot, moving whole name records would be harmless; this app
still writes only the 24-byte name (and keeps it equal in SBK1, §4.3).

Unpopulated song slots are empty strings (an all-NUL name) --
most factory-default Set Lists (`"Set List 005"` .. `"Set List 127"`) have
no songs assigned.

**This app's own "reset a slot" marker (2026-09-04, not Korg's)**: unlike a
Program or Combi, a genuinely untouched Set List slot has no factory
placeholder text at all -- just the blank string confirmed above -- so this
project's own Reset entry feature (`pane-setlist-editor.js`'s
`resetEntry()`) writes real, hardware-matching blank bytes for the SBK1
params record, but patches the SDB1 name field specifically to
`"- Init Setlist -"` (the 24-byte name only; the trailer stays) rather
than leaving it blank too. Purely a visibility convention so a deliberately-cleared slot
reads differently from one nobody's ever touched -- same reasoning as
Programs' own `"- Init Program (HD1) -"`/`"- Init Program (EXi) -"` below
(§5.5), and Combis' `"- Init Combi -"` (not yet written up in this document
-- see `PcgFile.cpp`'s `moveCombiToBank()`/`resetCombi()` and STATE.md
entries 34/74 for that one). `looksLikeEmptySetlistName()` (`pane.js` and,
for `PcgFile::sortSetlist()`'s own "empty slots sort last" logic,
`PcgFile.cpp`) recognizes both the blank string and this marker as "empty."

**Verified** end to end against the real 47.9MB sample: all 128 Set Lists
extracted correctly, including 5 real user-named ones (`Preload Set List`,
`emergency exit`, `Wiener Hof Old Stars`, `Misplaced Childhood`, `Pink
Floyd`) with real song titles (`Rolling in the Deep`, `Sex on Fire`,
`AC/DC`, `Africa`, `Purple Rain`, ...) and 123 untouched `Set List NNN`
defaults.

**A slot's position IS its order — CONFIRMED, no separate ordering field.**
`docs/external/KORG/SetList.txt` (Korg's own SysEx documentation) lays out
records 24..565 as "Slot 0", then states records 566..69399 are "Slot 1 ~
127 ... and the IDX is assigned to 1 ~ 127" -- i.e. a slot's on-hardware
number/order is simply which fixed-stride record it physically occupies,
with no separate "play order"/"next slot" pointer field anywhere in the
structure. This is the direct ground truth behind why this project's
reorder/copy operations (`PcgFile::reorderSong()`/`copySetlist()`/
`sortSetlist()`, see STATE.md) all physically move the 28-byte name +
542-byte params records themselves rather than writing to some lighter-
weight order/index field -- there isn't one to write to (since 2026-12-09
the "params record" is the whole 542-byte slot, name included, §4.2). It's also why
the editor's own on-screen A-Z/Z-A sort buttons (`frontend/pane.js`)
perform a real, immediate whole-Set-List rewrite rather than a display-
only convenience (an earlier version of this app got that wrong -- see
STATE.md's "Sort buttons corrected to a real reorder" entry): a real
Kronos loading this file plays Set List slots back strictly in raw record
position, so a *displayed* sort order would mean nothing to it -- the
only way to make actual hardware show a different order is to physically
write different bytes into those fixed positions, exactly what the sort
buttons now do.

## 4. SBK1 -- per-slot parameters — CONFIRMED (mostly)

Every SDB1 song record turned out to be **name-only** -- confirmed with a
purpose-built test file containing 4-6 identical-name slots per test
parameter, whose SDB1 bytes were 100% identical across the group, proving
no parameter data hides there. The real parameters live in `SBK1`, found
only by a *generic* chunk-tag scan (not a targeted SDB1-only search).

### 4.1 Header (same 8-byte shape as SDB1, see §3.1)

```
offset  field                  sample value
0       u32be numSetlists      128
4       u32be bytesPerSetlist  69,416  -- == 24 (name) + 128 * 542 + 16 (Set List EQ etc.)
8       u32be bank ID          0       -- §2.2
12..    `numSetlists` Set List blocks, `bytesPerSetlist` bytes each
```

Previously documented as a 12-byte header with a leading `count` field
(347/470 seen across two files) -- same correction as §3.1, same cause
(canceled out against an unrelated chunk-level bug until 2026-08-08).
Confirmed directly against a real 36MB backup: `numSetlists`=128,
`bytesPerSetlist`=69,416 land exactly where expected with this 8-byte
shape, and all 128 Set Lists' worth of slot parameters (2,560 Programs /
1,792 Combis' worth of references, matching the real maximums exactly)
decode correctly.

### 4.2 Set List block -- Korg's own layout (CORRECTED 2026-12-09)

Per Korg's `docs/external/KORG/SetList.txt` ("Number Of Bytes = 69416"): the
Set List name (24 bytes), then 128 slots on a **542-byte stride** (offset
24 + k x 542), then 16 bytes of Set List EQ / control-surface settings
(69400-69415). A slot is its own name (0-23 -- the same text as SDB1's name
record in all 16,384 slots of every real file checked), the performance
params (24-29) and the Comment (30-541).

This app used to read a 40-byte "header" (from content + 8) and records on
the same stride, so its "song record" began 12 bytes into a slot and ran 12
bytes into the next one: the parameter offsets came out as +12..+18 and the
slot name's two halves looked like "12 unexplained bytes" at each end. A
reorder or copy therefore moved half of one slot's name with the next
slot's params. No saved real file shows such damage (SDB1 and SBK1 names
agree everywhere), but the writes were wrong; fixed with §2.2's framing.

### 4.3 Slot layout (offsets relative to the slot's start = Korg's SetList.txt)

Confirmed by diffing two purpose-built test files, in which the
project owner set up groups of 4-6 near-identical slots each varying
**exactly one** parameter and told us the exact values used:

| Offset | Field | Encoding | Confirmed via |
|---|---|---|---|
| +0..+23 | Slot name | 24-byte ASCII, NUL-padded -- the same text as the SDB1 name record (§3.2); this app writes both | All 16,384 slots of every real file agree |
| +24 | Type + Color + Font size (low 2 bits) | bits 0-1 = Type (0=Combi, 1=Program, 2=Song); bits 2-5 = `4*(color-1)`, 1-based color (this byte's bits 0-5 only -- see §4.4 note); bits 6-7 = Font size's low 2 bits, see §4.4 | Color values `1,2,4,16` -> byte `1,5,13,61`, exact match. Type: **CORRECTED 2026-08-08** -- was documented (and coded) as a single bit (bit0 only, 1=Program/0=Combi); Korg's own SysEx documentation (`docs/external/KORG/SetList.txt`) confirms it's 2 bits, and this project's own code was accidentally still correct for Program-vs-Combi specifically (bit0 alone distinguishes those two), just not for Song (a slot this project has still never observed in a real file) and the unused value 3. |
| +25 | Bank + Transpose (high 3 bits) | bits 0-4 = bank: for a **Program** slot the raw bank **code** (§6.2 -- same number space as a Combi Timbre's, NOT §5.2's file-order index); for a Combi slot used as-is; bits 5-7 = Transpose's high 3 bits, see §4.4 | Korg's `SetList.txt` gives the range as `00~1E` "INT-A~U-GG" (31 values = §6.2's code space, not 20 indices). **CORRECTED 2026-10-31**: was read as a §5.2 index, which only coincides for INT-A..F. Korg's `PRELOAD.PCG` (Kronos 1): its Preload Set List slot 10 stores 24 (USER-AA) / 39 = "Human Beat Box Kit" and showed as a bare "24 039"; across all sample files, Program slots only ever hold 0-3 and 17-26, never 6-16 (USER-A..D as indices). Combi slots: values seen (0, 1, 7, 8, 13) all resolve against 14 Combi banks, no evidence of a separate code space. |
| +26 | Number | program/combi number within that bank (0-127) | see §5 |
| +27 | Hold Time | `byte = HoldTime + 1` | Values `1,2,3,5` -> byte `2,3,4,6`, exact match. Default/baseline byte value 6 => default Hold Time is 5. |
| +28 | Volume | raw 0-127, MIDI-style, no transform | Values `0,1,80,127` matched exactly. Default/baseline is 127. |
| +29 | Font size (high bit) + Transpose (low 3 bits) + Keyboard Track | bit 4 = Font size's high bit, see §4.4; bits 5-7 = Transpose's low 3 bits, see §4.4; bits 0-3 = Keyboard Track (track 1-16), per `docs/external/KORG/SetList.txt` -- not yet decoded anywhere in this app (nothing needs it yet). Bits 0-2 specifically still not independently isolated by this project's own test files. | see §4.4; Keyboard Track per Korg's own SysEx doc, 2026-08-08 |
| +30.. | Comment | free ASCII text, **512 bytes** -- to the slot's very end (30 + 512 = 542), can contain literal `\r\n`; NUL-terminated only if shorter than the full 512 bytes (a full-length comment has no terminator, same convention as this format's name fields) | Multiple test comments matched exactly, incl. multi-line ones; length cap per `docs/external/KORG/SetList.txt` |

Bits 6-7 of +24 and bit 4 of +29 (Font size), and bits 5-7 of +25 and +29
(Transpose), overlap with fields already documented above (Color, Bank) --
**always mask to the bits you actually own when reading or writing any of
these four fields**. A naive full-byte read of Bank/Color would silently
produce wrong values on any real slot that also has a non-default Font
size or Transpose set. Presumably Korg packed fields this tightly because
the format predates spare bytes being cheap -- see the open questions
list for what bit 3 and bits 0-2 of +29 might still be doing.

### 4.4 Font size and Transpose — CONFIRMED

Both isolated and confirmed via a purpose-built test file (Set List 127,
slots 0-4 for Font size, slots 8-19 for Transpose -- confirmed to be
properly isolated this time, unlike the earlier Font size false start,
see below) with the exact real values used confirmed on real hardware.
Both fields turn out to be a handful of bits packed across two otherwise-
unrelated bytes rather than living in one clean byte of their own.

**Font size** -- 3 bits, split across +24's top 2 bits and +29's bit 4:

```
value = ((byte29 >> 4) & 1) * 4 + ((byte24 >> 7) & 1) * 2 + ((byte24 >> 6) & 1) * 1
0 = S (the true baseline/default -- zero extra bits set)
1 = XS
2 = M
3 = L (== M's bit | XS's bit, i.e. both of the other two bits set)
4 = XL
```

**Transpose** -- a 6-bit two's-complement signed value (range -32..+31),
high 3 bits in +25's top 3 bits, low 3 bits in +29's top 3 bits:

```
unsigned6 = ((byte25 >> 5) & 0x7) << 3 | ((byte29 >> 5) & 0x7)
transpose = unsigned6 >= 32 ? unsigned6 - 64 : unsigned6
```

Verified against all 12 of our real test values
(`-24, -23, -12, -11, -10, -1, 0, 1, 11, 12, 13, 24`) -- every single one
round-trips exactly through this formula, no exceptions.

**Why the earlier attempt failed**: the original "Font size" observation
(`0x41, 0x01, 0xc1, 0x01`, recorded as unsolved) was never from isolated
Font-size-only slots at all -- confirmed on real hardware. Those
byte values are exactly the Color-sweep test's own edge-case slots
(colors 17, 1, 49, 1 -- byte `+24`'s bits 6-7 set to non-zero, which the
plain Color formula misreads as "colors beyond the documented 1-16
range" precisely because those bits are Font size's, not Color's). The
old Transpose partial fit (`byte(+28-ish) = (transpose*32) mod 256` (old 12-late offsets, translated),
matched only for small values) is also now explained: that's `+29`'s top
3 bits, the low half of the real 6-bit value -- it looked right for
small transpose values because the high 3 bits (in `+25`) happened to
still be 0 for those, and broke down for larger values because the high
half lives in a completely different byte.

### 4.5 Color names — CONFIRMED

The `color` field (+24, bits 2-5, see §4.3) is 1-based, 1-16. Confirmed
against real Kronos hardware (2026-08-06, via `tools/
generate_setlist_test_matrix.{js,cpp}`'s Group 5, one real color written
to a Set List slot per value 1-16, checked by eye on the device) -- and
substantially different from this project's earlier working guess, which
used generic named colors ("Red"/"Blue"/"Black"/"White"...) in what turned
out to be the wrong order too. The real palette is Korg's own curated,
muted set -- none of the generic names exist at all:

| Value | Name | Hex (as read off the device) |
|---|---|---|
| 1 | Default | `#494c55` |
| 2 | Charcoal | `#282b31` |
| 3 | Brick | `#af4350` |
| 4 | Burgundy | `#661b27` |
| 5 | Ivy | `#929a33` |
| 6 | Olive | `#233519` |
| 7 | Gold | `#aa8c3e` |
| 8 | Cacao | `#723d3f` |
| 9 | Indigo | `#3759bf` |
| 10 | Navy | `#0410ab` |
| 11 | Rose | `#9478c7` |
| 12 | Lavender | `#745ad2` |
| 13 | Azure | `#5588c2` |
| 14 | Denim | `#385f9c` |
| 15 | Silver | `#546180` |
| 16 | Slate | `#2a3149` |

Hex values are our own on-screen reading, not a
pixel-sampled measurement -- close enough to use directly (this app's UI
brightens them a bit further for on-screen legibility, a purely cosmetic
display-time adjustment, see `frontend/pane.js`'s `brightenHex()`), but not
guaranteed pixel-perfect. **Open question, not yet investigated**: whether
this palette (names and/or hex) is identical across every Kronos hardware
variant/revision, or whether it differs by model (e.g. an original unit vs.
a limited/"silver edition" unit) -- confirmed so far only on the one unit
this project has access to.

## 5. Instrument-name cross-reference — CONFIRMED

An SDB1 song name is just a label -- it can be (and often is) edited
independently of the actual Program/Combi it points to. The *real*
instrument banks are top-level siblings of `SLS1` inside `PCG1` (found by
scanning the whole file's top level, not just inside `SLS1`).

`CBK1` (Combi) and `MBK1`/`PBK1` (Program) banks all share **one record
shape**:

```
offset  field                     Combi value   Program value
0       u32be numRecords          128           128
4       u32be bytesPerRecord      7810          4960
8..     `numRecords` records, `bytesPerRecord` bytes each
```

**Corrected 2026-08-08** (was previously documented as a 12-byte header
with a leading "count (unknown)" field) -- same fix, same cause, as
§3.1/§4.1's identical correction: the extra field never existed, it was a
misreading canceled out by an unrelated chunk-level bug until that bug was
fixed. Confirmed directly against a real 36MB backup with this 8-byte
shape: all 20 Program banks and all 14 Combi banks decode with
`numRecords`/`bytesPerRecord` exactly as expected, and the resulting
Program/Combi counts (2,560 / 1,792) exactly match the real physical
maximums (20×128 / 14×128). Same unexplained 4-byte gap as §3.1 between
the last record and the chunk's own declared end.

**Confirmed directly** (real Kronos hardware behavior we confirmed
2026-08-07, not derived from parsing): a bank is the
unit's atomic storage granularity -- its capacity is a fixed 128 slots,
and a bank is always either fully populated or entirely absent from a
given backup, never partially saved. This is why `numRecords` above reads
exactly 128 for every real Program/Combi bank this project has ever
parsed, rather than something that just happened to be 128 in the files
examined so far. It also sharpens what "a bank is missing from this
backup" can mean in practice -- see the [Internals pane](/overview) and
open question #13 below: the only real absence a backup can have is a
whole bank chunk missing entirely, never a partial one.

Each record's name is a **fixed 24-byte field starting 4 bytes into the
record** -- space/NUL-padded, but **not NUL-terminated**: a full-length
24-character name has no terminator at all, so trailing NUL/space must be
trimmed rather than scanned-for. `parseNamedBanks()` in `PcgFile.cpp`
handles both bank types uniformly; a slot's `bank`/`number` (from SBK1,
§4.3) directly index `[bank][number]` into whichever list matches its
type. Whether a bank is tagged `MBK1` or `PBK1` turned out to be
irrelevant to name lookup -- just two tag values for the identical record
shape. The tag itself is understood (via an external reference, §7) to
signal which sound engine that bank's Programs use; see §5.2 below.

### 5.1 Combi banks (`CMB1 > CBK1`) -- 14 banks

Bank numbers (**CONFIRMED**; which of them a file contains: §2.1):

```
0  INT-A     4  INT-E      8  USER-B    12  USER-F
1  INT-B     5  INT-F      9  USER-C    13  USER-G
2  INT-C     6  INT-G     10  USER-D
3  INT-D     7  USER-A    11  USER-E
```

### 5.2 Program banks (`PRG1 > MBK1`/`PBK1`) -- 20 banks

Bank numbers (which of them a file contains: §2.1). **CORRECTED 2026-08-10**: this used
to assume `INT-A..G` (7 letters, indices 0-6) followed by a `G(d)` filler
before `USER-A` at index 8. The project owner checked directly on real
Kronos hardware: there is no `INT-G` bank at all -- what the unit shows
after `INT-F` is `GM`, then `g(d)`, neither of which is a stored PBK1/MBK1
chunk (consistent with §5.4 below). `USER-A` starts right after `INT-F`,
at index 6, confirmed both by name (`INT-F`'s own real slot 0, "Doubled
Screamer") and by a full round-trip: Combi U-A 016 Timbre 2 (raw bank 17,
raw number 47) had been resolving to the wrong Program ("Xfade
StagePianoATK Kn5", the old index-8 reading) until this fix -- index 6,
record 47 is "EXi Overdrive Organ", exactly what we
confirmed on the unit. USER-D/F/AA were independently confirmed the same
way (index 9/11/13, matching "Vibraphone 2"/"Harmonic Bass/Lead"/"The
Temple SW1" on real hardware). That also means `USER-A..G` is genuinely 7
single-letter banks, not 6 -- resolving the `USER-G` contradiction flagged
in §6.2:

```
0  INT-A      6  USER-A     13  USER-AA
1  INT-B      7  USER-B     14  USER-BB
2  INT-C      8  USER-C     15  USER-CC
3  INT-D      9  USER-D     16  USER-DD
4  INT-E     10  USER-E     17  USER-EE
5  INT-F     11  USER-F     18  USER-FF
           12  USER-G     19  USER-GG
```

**All 20 indices confirmed 2026-08-11**: we checked every
single position-0 Program name in the app against the real Kronos's own
on-screen bank browser, for the entire list above -- every one matched
exactly (`INT-A..F`, `USER-A..G`, `USER-AA..GG`), including the ones this
document previously listed as unconfirmed (`USER-B/C/E` and
`USER-BB/CC/DD/EE/FF`). This confirms the bank *order/labels* fully -- it
does not, on its own, confirm a raw Combi Timbre code for the codes still
missing one (`USER-E`, `USER-BB/EE/FF`, see §6.2); those need their own
independent raw-byte check against real hardware, same as `USER-B/C`
already have (name only, no index needed for that -- see §6.2).
`frontend/pane.js`'s `PROGRAM_BANK_NAMES` -- the app's single source of
truth for this list (see below) -- had drifted out of sync with this
correction until this same check caught it: index 6 read `"I-G"` and
index 7 read `"G(d)"` there, an old leftover from the pre-2026-08-10
scheme, so labels 6-19 were all still off by 2 in the actual UI even
though `PcgFile.cpp`'s Combi-Timbre-code table had already been fixed --
fixed the same day.

Note `GM` itself is *not* one of these 20 stored banks -- bank values
`>=20` seen in real slot data don't correspond to anything stored per-file
(see §5.4), consistent with `GM` being fixed MIDI-spec content Korg
doesn't need to store, rather than the 21st item in this list.

**Confirmed directly** (2026-08-07): which sound engine a
Program bank uses (HD-1 vs EXi, see §7's `MBK1`/`PBK1` note) is a *global,
per-bank* setting on the unit itself -- Programs within one bank can't
individually be assigned to different engines. Combined with the
whole-bank-or-nothing storage granularity noted above, this means a
Program bank chunk found in a file is always a complete, single-engine
128-slot unit; this project's own `ProgramBankType`
(`src/kronos/PcgFile.h`) is tracked per bank for exactly this reason,
never per record. (This confirms the *behavior* -- one engine per bank, no
partial banks -- not the specific `MBK1`=EXi/`PBK1`=HD-1 tag mapping
itself, which remains externally sourced only; see §7.)

### 5.3 Verification anchors (ground truth given directly, not guessed)

| Anchor | Type | Location found | Result |
|---|---|---|---|
| "Rolling in the Deep" | Combi | bank 7 (USER-A) / record 9 | Exact match -- Set List slot name, Combi name, and our own stated bank/number all agree |
| "Berlin Grand SW2 U.C." | Program | PRG1 bank 0 / record 0 | Exact match |
| "Rain Again" | Program | PRG1 bank 0 / record 127 | Exact match |
| "Subdivisions", "Perfect Kiss", "Sirius" | Program | PRG1 bank 0 / records 90, 91, 92 (consecutive) | Exact match -- confirmed Program uses the identical record layout/mechanism as Combi |
| "KARMA INTERNAL COMBI" | Combi | banks 7 & 8, several records | Matched a real (placeholder/default) Combi name -- confirms those banks parse correctly, though this specific name recurs as a generic default, not a unique identifier |
| "Dont stop believin" | Combi | bank 7 / record 4 | Exact match |

Across a full pass of a real-ish test file, 143 of
152 assigned slots resolved to a name; all 9 misses had a bank value
outside the stored range (§5.4) -- **zero** in-range lookups failed.

### 5.4 Bank values outside the stored range

Program bank values `>=20` and Combi bank values `>=14` seen in real slot
data don't correspond to any stored bank (there are only 20/14
respectively). These are near-certainly `GM`/`GM2` references (fixed
content per the MIDI spec, not stored per-file) rather than a parsing
bug. A one-off bank-231 (Combi) and bank-192 (Program) reference were also
seen once each in real data -- more likely genuine data corruption/an
edge case in that one specific slot than anything this parser mishandles.
All out-of-range cases are left showing a raw `bank-number` rather than a
guessed label, both for the name (empty, degrading gracefully) and the
UI's bank label.

Note this is a *different* number space from a Combi Timbre's own
`rawBankCode` (§6.2) -- both ultimately point at the same real-world
concept (`GM` being fixed MIDI-spec content, not stored per-file), but a
Song/Program slot's `bank>=20` signal and a Combi Timbre's confirmed
`rawBankCode=6="GM"` are two separate bytes in two separate record types,
confirmed independently of each other. Don't conflate them.

### 5.5 Record size — CORRECTED 2026-08-13, and the factory "Init Program" template

`PcgFile::copyProgramFrom()`'s own doc comment used to claim HD-1 records are
4960 bytes and EXi records are 3706 bytes. The EXi figure was never actually
checked against real bytes. Confirmed against `programBankInfo()` over two
independent real backup files: every
one of the 20 PRG1 sub-banks, HD-1 or EXi alike, uses 4960-byte records. The
comment in `PcgFile.h` is corrected; `RecordSizeMismatch` in
`copyProgramFrom()` is kept regardless as a belt-and-suspenders check, since
a third real file could yet show a genuine stride difference this project
hasn't hit.

A new `PcgFile::programRecordBytes(bank, number)` accessor (mirrors
`songRecordBytes()`/`nameRecordBytes()`'s shape) exposes one Program's raw
record directly. First use: extracting Korg's own factory-default "Init
Program" (HD-1) and "Init EXi Program" (EXi) record bytes as this app's own
known-good template for a future "clear a Program slot" feature -- see
`resources/Init-Program-HD1.raw`/`Init-Program-EXi.raw`, both 4960 bytes,
extracted from a representative slot in one real backup and confirmed
byte-identical against the same two names' records in an independent
second one. **Re-cut 2026-12-09** in the true record frame (§2.2): both
bodies match real Init Program slots in that first backup (HD-1: 88 slots,
EXi: 81), each with one consistent last 4 bytes
(`00000000` / `00001800`) -- the old files had the previous record's tail
in front instead. That write path exists now (see `STATE.md`
entries 32/33): the Duplicates panel's "keep this one" button clears every
OTHER duplicate to the matching template and repoints Combi/Set List
references to the kept slot.

**Consequence initially missed (found and fixed 2026-08-15, STATE.md entry
41)**: this real-name-not-blank fact wasn't fed back into the app's own
"is this Program slot free to write into" checks for a while --
`copyProgramFrom()`/cross-dataset Combi copy's bank/slot resolution all
tested `name.empty()`, which every one of this project's own synthetic test
fixtures happened to satisfy but no real hardware-written file ever does.
Reported directly against a real personal Kronos backup. Fixed via a shared
`looksLikeEmptyProgramName()` helper recognizing both real factory names
(plus this app's own two customized template names below) as "free," not
just a blank string.

**Name field deliberately customized (2026-08-14)**: once the write path
was real, the stored bytes' actual 24-byte name field (Korg's own real
factory content, `"Init Program"`/`"Init EXi Program"`) turned out too
subtle in the UI -- a cleared slot looked identical to any other
already-blank one. `resources/Init-Program-HD1.raw`/`Init-Program-EXi.raw`
now carry `"- Init Program (HD1) -"`/`"- Init Program (EXi) -"` in that same
24-byte field instead (22 characters each, fits with room to spare -- the
field is a hard 24-byte limit, confirmed, not a guess), so a cleared slot
reads as unmistakably different at a glance. Every other byte in both
files -- including the still-unresolved Tone Adjust value below -- is
still the real, cross-verified extracted content; only the name field was
touched.

While verifying: every "Init Program"/"Init EXi Program" slot is byte-
identical to every other slot of the same name **within its own bank**, but
bytes 2632-2633 differ consistently **across** banks (e.g. bank 12 vs bank
17, both HD-1) -- first suspected as a per-bank identity tag baked into the
record. Cross-checked against Korg's own official parameter reference
(`docs/external/KORG/Prog_HD-1.txt` and `Prog_EXi_Common.txt`, identical
entry in both): it's "Tone Adjust" / "Switch8 On Value", a real Program
parameter, nothing bank-identity-related. Still an open practical question
for the planned Duplicates feature above: a factory Init Program's Tone
Adjust value isn't identical across every bank, so writing one bank's
template into a *different* bank's slot would carry over whichever value
that source bank's Init Program happened to have -- not yet checked whether
that reads as harmless on real hardware.

### 5.6 EXi Algorithm Type — which specific engine an EXi Program uses, CONFIRMED 2026-08-16

§5.2 already confirms HD-1-vs-EXi (`ProgramBankType`) is a coarse, *per-bank*
setting -- every Program in one bank shares the same engine family. What
that doesn't cover: **within** an EXi bank, each individual Program
independently picks *which* EXi synthesis engine it actually uses (AL-1,
CX-3, STR-1, ...) -- a finer-grained, per-record field, not per-bank.

Korg's own SysEx reference (`docs/external/KORG/Prog_EXi.txt`) opens with
an explicit legend for this:

```
0:Off       4:STR-1      8:SGX-2
1:HD-1      5:MS-20EX    9:EP-1
2:AL-1      6:PolysixEX
3:CX-3      7:MOD-7
```

`Prog_EXi_Common.txt` lists the byte as `EXi1 Common > Algorithm Type` at
SysEx offset **2857**, range `00~09` (`Off~EP-1`, matching both legend
endpoints exactly), within a table whose own header states
`EXi Program Size: 4960 byte` -- exactly this project's own independently-
confirmed real Program record size (§5.5); the SysEx offset is the record
offset (§2.2) -- **verified directly**, not just inferred, against the two
real, byte-extracted templates in `resources/`:

| File | offset 2857 (EXi1 Algorithm) | offset 3909 (EXi2 Algorithm) |
|---|---|---|
| `Init-Program-HD1.raw` | `0` (Off) | `0` (Off) |
| `Init-Program-EXi.raw` | `2` (**AL-1**) | `0` (Off) |

Consistent with a coherent story on all counts: an HD-1 Program has no EXi
engine active (both slots read Off), the factory "Init EXi Program"
defaults to AL-1, and the very next byte (`EXi1 Common > Transpose`, a
plain signed range `-60~+60` centered at raw `0`) reads a plausible `0` in
the same template -- three independent checks landing exactly where
predicted, not one coincidental match.

A second, identical field exists at SysEx offset 3909 (= record offset,
`EXi2 Common > Algorithm Type`) -- a Program can apparently layer two
independent EXi engines. Only EXi1 is currently decoded
(`ProgramFields::exiAlgorithmType`, `src/kronos/ProgramDecoder.h`); EXi2 is
noted here but not wired into the parser yet, same "don't build for
hypothetical needs" convention as everywhere else in this project.

### 5.7 Slot-dependent bytes inside a Program record -- CONFIRMED 2026-09-26

A whole-record hash of a Program (`ProgramInfo::contentHash`) is *not* a reliable "same sound"
test across two files: the same Program at another slot, or in another instrument's backup,
differs in a few bytes that describe *where it sits* rather than *what it sounds like*. Found
by comparing same-named Programs in a full Kronos 1 backup against a factory-state backup
(1,711 names occurring once in each file): in **1,244** of those pairs the *only* differing
bytes were the ones below. Re-checked 2026-12-09 in the true record frame (§2.2): of 1,713
same-name pairs at different slots, **1,257** differ in exactly bytes 2688-2689 and nothing
else -- the "record header" this table used to list was the previous record's tail.

| File offset | Meaning | Evidence |
|---|---|---|
| **2688-2689** | **Drum Track > Program Number / Program Bank** -- a *reference* to another Program slot. Prog_HD-1.txt and Prog_EXi_Common.txt both list them at SysEx offsets **2688 / 2689** (`Program Number` `00~7F`, `Program Bank` `00~1E`, `INT-A~U-GG`). | Same field in both engine references; the only bytes that differed in 1,257 same-sound pairs. Two instruments with different slot layouts point the Drum Track at different slots. |

`hashProgramRecordForComparison()` (`src/kronos/ProgramDecoder.cpp`) hashes the record *without*
those bytes (and, on request, without the 24-byte name field) -- used by the cross-file
[Duplicates and Differences](/guide/cross-dataset) searches. The in-file features (duplicate
detection, resolve) keep using the byte-exact `contentHash`.

**An HD-1 Program is 3706 bytes -- CONFIRMED 2026-12-10.** Korg's `Prog_HD-1.txt` gives "HD-1
Program Size: 3706 byte" (its table ends at offset 3705); the file's record is 4960 bytes for
both engines, and an HD-1 record's bytes from 3706 on are leftovers that differ between copies
of the same sound -- the block around 3912-3945 in 299 of the pairs above lies there. On a
library of 1,993 HD-1 Programs from 9 real files, 1,145 carry non-zero bytes past 3706, and
comparing only the first 3706 merges 645 of them into 643 groups, every group of one name. So
`hashProgramRecordForComparison()` compares an HD-1 Program over its 3706 bytes (an EXi
Program over all 4960). **Still not explained:** other differences between same-named Programs,
e.g. a recurring rotating bit pattern (`40 20 10 08 04 02 81`) in otherwise unused regions
inside the 3706 -- not masked, without a decoded reason hiding them would be a guess.

**Name padding varies -- CONFIRMED 2026-12-18.** A name shorter than 24 characters is padded
with spaces in some files and with NULs in others: Korg's factory "Cat On aMoJo V2" is padded
with spaces in one factory PCG and with NULs in another, the records otherwise identical. The
comparison hash therefore treats both paddings as the same name.

### 5.8 HD-1 multisample references -- which sample bank a Program plays, CONFIRMED 2026-09-28

An HD-1 Program names every multisample it plays by **bank UUID + multisample number**, per
velocity zone. Offsets are Korg's own `Prog_HD-1.txt` SysEx offsets (= record offsets,
§2.2); the byte order of MS Number and the raw Oscillator Mode codes 2/5 were read off real
data, not stated by Korg. **HD-1 layout only** -- an EXi Program has Step Sequence data at
these offsets (`Prog_EXi_Common.txt`); EXi's own MOD-7 `[PCM]` section has separate, bit-packed
multisample fields that are not decoded.

| File offset | Field | Evidence |
|---|---|---|
| **2558**, bits 2-0 | **Oscillator Mode**: 0 Single, 1 Double, 2 Drums, 5 Double Drums | Korg lists the four names (Parameter Guide p. 54) and range `00~05`; raw 2 = every single-kit Program, raw 5 = every two-kit "Dry/Amb" Program in a commercial sound pack. |
| **2774** (OSC1), **3240** (OSC2) | 8 zones x 22 bytes, same shape for both oscillators: `+0` bits 1-0 **MS Type** (0 Off, 1 Multisample, 2 Wave Sequence), `+1..16` **MS Bank UUID**, `+18..19` **MS Number**, little-endian | The real `Init-Program-HD1.raw` holds OSC1 Zone1 = Multisample from `4b4f5247-...-4d530000` (ROM, below). Little-endian MS Numbers resolve to the matching multisample name in the sample library's own `.KSC` manifest for 11 of a commercial sound pack's Programs checked by hand (e.g. a brass hit -> MS44, a baritone sax -> MS17, a trumpet section -> MS15). |

**What a bank UUID means** -- Korg's `KRONOS_MIDI_SysEx.txt`: byte 15 bit 0 is only a mono/stereo
flag; `00..00` and `00..01` are reserved invalid; ROM, "Smp: Old RAM" and EXs1-126 use the fixed
legacy form `4b4f5247-0000-0000-0000-00004d5300nn` (`KORG` ... `MS`, bank number in bits 1-7 of
`nn`: 0 ROM, 1 Old RAM, 2 EXs1, ...). **Every other UUID is generated** -- "EXs127 and above and
all user banks", which the UUID alone cannot tell apart. The app therefore lists the EXs127+
libraries whose own Korg `.KSC` is at hand by that ID (`kronos::knownKorgSampleBanks()`, so far
EXs272 "KApro Showcase", `fb8e96d4-cef2-4d42-a1df-4c2537cf0cb6` from its `#>uuid:` line) and
counts them as Korg EXs; every other generated UUID counts as a user bank. Real distribution (a
full backup and a commercial sound pack, every non-Off Multisample zone): mostly ROM, EXs1-18
and Old RAM; generated UUIDs only on the user-sampled Programs, and in the sound pack those are
exactly its own sample library's UUID (from that library's `.KSC`).

**A user bank's UUID belongs to the bank, not to the unit** (checked 2026-12-09): a user
sample bank the project owner sampled in June 2021 (KSC `9ff2d166-15a3-41d2-8e96-120b5196ff36`)
is referenced with that same UUID (bit 0 set, `...ff37`) by backups of three independent
Kronos units (four backups, 2024-2026). Sample RAM is
reloaded from the KSC at every boot, so the UUID also survives reloads -- it is read from the
KSC's `#uuid:` line, not generated on load. Still open: whether building a *new* bank from the
same samples gets a new UUID (expected, not tested), and whether the Kronos accepts a KSC
written by another tool with a UUID of its choosing.

Two traps found in the real data:
- **Stale OSC2 data.** Single-mode Programs keep OSC2 zone settings (303 / 458 non-Off OSC2 zones
  on Single Programs in the two files), so OSC2 only counts in Double mode.
- **Drums modes** play Drum Kits (a separate record, `DrumKit.txt`, own sample UUIDs), not these
  zones -- zone data there is ignored, and Drum Kit sample references are not decoded.

`hd1PlayedSampleSources()` (`src/kronos/ProgramDecoder.cpp`) applies exactly this -- HD-1 bank,
OSC1 (+ OSC2 if Double), MS Type = Multisample -- and reports which bank kinds those zones play:
**user samples** (a generated UUID, or the Sampling-mode "Smp: Old RAM") and/or **Korg EXs**
(legacy EXs1-126); ROM-only reports neither. Exposed as `ProgramInfo::usesUserSamples` /
`usesExsSamples`, the app's orange / light-gray sample (waveform) icon. References never re-derive
them: a Set List slot (`EditorBridge::getEntries()` via `PcgFile::findProgram()`) and a Combi
Timbre (the frontend's `findProgram()`) read them off the referenced Program itself. On real
files: a commercial sound pack 22 user / 184 EXs; a test backup 14 user (generated UUIDs only --
Old RAM not yet counted then); a full Kronos 1 backup 44 user (14 generated + 30 Old RAM) / 121
EXs; a factory-state backup 0 user / 166 EXs; never an EXi Program. Open points: §8 #16.

**Stereo multisamples -- CONFIRMED 2026-10-14 (user banks), 2026-11-15 (ROM/EXs).** A stereo
multisample is stored as an `-L`/`-R` pair of consecutive MS numbers, and a Program zone
references it with UUID byte 15 bit 0 set. **What its MS Number counts differs by bank kind:**
in a **user bank** it is the **`-L` number**; in **ROM and the EXs libraries** it is the index
among that library's **stereo pairs only** (mono entries not counted). The ROM/EXs rule is checked
against Korg's factory `PRELOAD.PCG` (Kronos 1): read that way, all 270 stereo ROM/EXs references land on
fitting names, none out of range ("Eleanor Rigby Strings" -> ROM stereo 10 "Strings Ensemble 1",
"Brass Section Sfz EXs18" -> EXs18 stereo 30 "2Tp+2Tb-sfp<", "M/F Whisper EXs18" -> 12
"Choir-Whisper-Male", a piano Program -> EXs7 stereo 7 "Piano2.jp main8"); read as the -L
number they don't ("Sforzando Brass" would play "Flute 2-Attack"). Mono references index the
full list ("The Kalimba" -> ROM 076 Kalimba, "Orchestral Celesta" -> 090 Celesta, "Musette" ->
155 Musette). The user-bank rule: Ground truth: the manifest of the project owner's own sampled bank
lists its bank as `9ff2d166-15a3-41d2-8e96-120b5196ff36`
(bit 0 clear) with MS0/1, 2/3, 4/5, 6/7, 8/9 as `-L`/`-R` pairs; every backup that uses it (about
60 real PCG files) stores `...ff37` with MS
Numbers 0, 2, 4, 6, 8 only -- never `ff36`, never an odd number. One exception seen (2026-12-16): a
Program in a third-party file references an `-R` multisample with the stereo bit set, next to
others using its `-L` -- what the Kronos plays then is unknown, so "stereo" alone doesn't tell
which number is the partner. So any lookup of a Program's bank
UUID in a KSC (§5.9) must ignore bit 0, as `classifyMultisampleBankUuid()` already does for the
legacy form.

**Shown in the app (2026-11-15):** a Program's expanded row lists every playing zone ("OSC1
Zone 1: ROM 076 Kalimba", "EXs7 007 Piano2.jp main8 (stereo)", "User bank
<bank ID> 044" -- the bank ID with the stereo bit cleared, i.e. as its
KSC writes it -- marked "unreferenced" until a KSC with that ID is attached, which the app can't
do yet). `hd1PlayedMultisamples()` (`ProgramDecoder.cpp`) is the one zone walk;
`hd1PlayedSampleSources()` (the icon) now reads its result. ROM/EXs names are in
`frontend/multisample-names.js`, copied from Korg's Voice Name List (pp. 187-197, extracted with
each text run's position, since its multi-column pages mix libraries in plain text order) and
checked: all 694 EXs names a real Kronos wrote into its `PRELOAD.KSC` match (`#>EXS<e>`
there = EXs `e+1`). User-bank and Sampling-RAM names live in the bank's `.KSC` / the
instrument and aren't shown; Drums modes play Drum Kits (not decoded); EXi Programs show nothing.

### 5.9 Sample library files (`.KSC` / `.KMP` / `.KSF`) -- structure CONFIRMED 2026-10-14

Sample audio is never inside a `.PCG`; a Program only holds the (bank UUID, MS Number) reference
of §5.8. The banks themselves live in a separate file family. Checked against two real
libraries: a commercial sound pack's sample library (46 KMP, 514 KSF, every number below
cross-checked programmatically) and a user bank the project owner sampled, plus a full
backup's `PRELOAD.KSC`.

**On disk**, one user bank `X`:

```
X.KSC              load script (bank UUID + list of files)
X_UserBank.KSC     manifest (names per MS/DS number) -- generated, see below
X/                 the bank's files
  ABCDE017.KMP     one multisample; the 3-digit suffix is its MS Number
  ABCDE017/        that multisample's samples: MS017000.KSF, MS017001.KSF, ...
  ABCD0287.KSF     loose samples (not part of any multisample)
```

**`.KSC` is plain text** (`#KORG Script Version 1.0`, `#v2`; PRELOAD.KSC uses CRLF). Three
kinds seen:

| Kind | Lines after the 2-line header |
|---|---|
| Load script (`X.KSC`) | `#uuid:<bank UUID>`; the bank's `.KMP` files, one per line, then its loose `.KSF` files; then one `#>User.0.2.<file>` line per file of that same list, in the same order (`0.2` not decoded) |
| Manifest (`X_UserBank.KSC`) | `#>>uuid:<UUID>.MS<n>.1.0.<name>` per multisample, `#>>uuid:<UUID>.DS<n>.1.0.<name>` per sample, footer `#>uuid:<UUID>.<msSlots>.<dsSlots>.<bank name>` (`1.0` not decoded) |
| Full-backup list (`PRELOAD.KSC`, written next to `PRELOAD.PCG`/`.KGE`) | `#>EXS<e>.MS<n>.1.0.<name>` / `.DS<n>...` per EXs library, each library closed by `#>Bank<e>.<msSlots>.<dsSlots>.EXs<e+1> <name>` |

What was checked, and how:
- **MS Number = KMP order = filename suffix = the KMP's own `MNO1` value** -- all 46 KMPs of the sound pack library.
  The load script's `#uuid:` equals the manifest's UUID, and the 11 Program-to-name matches of
  §5.8 resolve through it.
- **DS Number = a KSF's own `SNO1` value**, and resolves to the manifest's `DS<n>` name for all
  514 KSFs of that library. 514 files but 473 DS entries: some KSFs share an `SNO1` (the same sample appears
  in more than one KMP folder).
- **The footer counts are number *ranges*, not line counts**: the JB manifest lists DS0-7 and
  DS10, footer `.10.11.` (MS 0-9, DS up to 10). Gaps are real.
- **PRELOAD.KSC lists only part of each EXs library**, and that part is not "what the backup's
  Programs use": e.g. `#>Bank2.202.0.EXs3 Brass & Woodwinds` with 70 MS lines (indices up to 201).
  For EXs4/6/7/17/18 every MS Number PRELOAD.PCG references is in the list (assuming `EXS<e>` =
  legacy UUID bank number `e+2`, which fits these five but is not proven for all). What decides
  the listed subset is **unknown**.

**`.KMP` and `.KSF` are binary**, the same chunk framing as the PCG (4-byte tag + big-endian
4-byte length; every file of that library walks to its exact end):
- KMP: `MSP1` (16-char name + 2 bytes), `MNO1` (BE uint32 MS Number), `NAME` (24-char name),
  `RLP1` = 18 bytes per zone: 6 not-yet-decoded bytes, then a 12-char KSF filename (in the KMP's
  own folder); further `RLP<n>` chunks follow. A zone may name the placeholder `SKIPPEDSAMPL`
  instead of a file (18 zones in 16 of its KMPs, all in `-L`/`-R` stereo pairs) -- meaning unknown.
  The 6 bytes look like a key range (`18 18`, `19 1a`, `1c 1d`...), **unverified**.
- KSF: `SMP1`, `SNO1` (BE uint32 DS Number), `NAME`, `SMD1` = BE uint32 sample rate (that library: 347 at
  44100, 167 at 48000), then not-yet-decoded bytes, then 16-bit big-endian PCM (confirmed by ear,
  2026-09-22). No compression.

**Korg's EXs127+ libraries ship as name lists only** (checked on EXs272 "KApro Showcase"):
Korg's `EXs272 KApro Showcase.KSC` has only `#>` lines: the bank line
`#>uuid:fb8e96d4-cef2-4d42-a1df-4c2537cf0cb6.54.0.KApro Showcase` (54 MS, no DS) and one
`#>>uuid:...MS<n>.1.0.<name>` line per multisample -- no `#uuid:` load line. The audio is
installed on the unit itself, not shipped as KMP/KSF files. The bank line isn't always last:
it comes first there, last in a third-party manifest.

**A full save on the unit writes both kinds at once** (checked on one Kronos 3 save): `<name>.KSC`
is a load script (`#uuid:` + 2 KMPs + their `#>User.0.2.` lines) followed by the same `#>EXS<e>`
name lines as `PRELOAD.KSC`; `<name>/` holds those 2 KMPs ("NewMS 000" `-L`/`-R`, 8 KB);
`<name>_UserBank.KSC` names them, with a bank line named after the save. No Program in the
saved PCG references that bank's UUID -- its 30 Sampling-mode Programs still point at Old RAM.
Reading (not verified): the save stores the sample RAM as a new bank named after the save.

The public app parses all three KSC kinds (`parseKsc()`, `src/kronos/KscFile.h`) but doesn't
read KMP/KSF audio. Open points: §8 #16.

### 5.10 Drum Kit and Wave Sequence references — CONFIRMED (2026-12-06)

Pointed at by PCG Tools (`KronosOasysProgram.cs` `GetUsedDrumKit()`,
`KronosProgram.cs` `GetUsedWaveSequence()`), whose offsets predate the
UUID layout of §5.8; on today's files both references sit in the zone's
**MS Number field** (+18..19, little-endian), with the fixed legacy UUID
`4b4f5247-0000-0000-0000-00004d530000` in +1..16:

- **Drum Kit**: Oscillator Mode Drums / Double Drums (§5.8) -> OSC1 zone 1
  (and OSC2 zone 1 for Double Drums). Number = INT kits first (40 of them
  in Korg's file), then 16 per user bank. `PRELOAD.PCG` (Kronos 1): all 110
  references name their own kit ("Studio Standard Kit" -> 21 "Studio
  Standard Kit", "Rock Kit Ambi3 Mic SnOff" -> 51 "RockAmbi Kit SnOff
  Amb3", "Crazy Triki Kit" -> 6 "Tricki kit"). That file's kit banks are
  INT, U-A, U-B, U-C, so this doesn't yet tell file order from absolute
  numbering.
- **Wave Sequence**: a zone with MS Type 2 (§5.8). Number is **absolute**:
  INT 0-149, then 32 per user bank (USER-F = 310-341). `PRELOAD.PCG`
  (Kronos 1; WS banks INT, U-A, U-F): all 252 references land on a sequence of that
  file, with fitting names ("Crimson King Strings WS" -> 141 "Looped Tape 3
  Violins 2", "Stradivari Legato EXs18" -> 310-314 "R.R. Strad Staccato
  p..ff"). Counted in file order instead, they'd run past the file's 214.

Both are references **into whatever the unit holds**: a commercial sound
pack has 284 Wave Sequence references, 264 to sequences the pack doesn't
contain, and two full backups (Kronos 1 and 3) hold no Drum Kits at all (no `DKT1`), yet 51 of their Programs play kits.

**Wave Sequences play sample banks too** (checked 2026-12-19). In Korg's 2015 factory
`PRELOAD.PCG`, the 32 KApro Programs in U-DD 000-031 mostly play Wave Sequences 470-501
(WS bank U-DD, "KA R.R. Solo Strings 1" ...); only 5 of them name EXs272 in their own zones.
All 32 sequences of WS U-DD hold the EXs272 bank UUID -- 245 times, at record offset 41 and
every 34 bytes after it (2216-byte records); the INT, U-A and U-F sequences never do. So a
Program's sample needs include those of the sequences it plays. The rest of a step's layout
is not decoded, and the app doesn't follow sample references through sequences yet.

## 6. Combi Timbre references — CONFIRMED (Program refs), status byte CONFIRMED

Each Combi record (`CMB1 > CBK1`, §5.1) has 16 Timbre slots, each optionally
referencing a Program. Confirmed with several
real Combis with known Timbre->Program assignments, and independently
cross-checked against a third-party reverse-engineering of this format
([DaBlick/PCG-Tools](https://github.com/DaBlick/PCG-Tools), see
[docs/references](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/blob/main/docs/references/README.md)) --
both sources agree at every point they overlap.

### 6.1 Layout

16 fixed-size 188-byte blocks starting 4802 bytes into the Combi's own
record (i.e. `recordOffset + 4802 + timbreIndex * 188`, Korg's own SysEx offset, §2.2), regardless of how
many Timbres are actually in use -- this stride does **not** vary with
content, an earlier "variable-length" theory was tested and disproven.
Decoded fields within each block:

```
offset  field
0       Program number (0-127), raw byte
1       raw bank code (see §6.2 -- NOT the same index space as §5.2's
        Program bank list; some other, absolute Kronos-internal numbering)
2       status byte -- top 3 bits ((byte >> 5) & 0x07): 0=Off, 1=Internal,
        3=External (MIDI), 4=Ex2 (expansion board). Lower 5 bits
        (byte & 0x1F) are the Timbre's MIDI channel -- see below.
5       Volume (0-127)
```

**MIDI channel (status byte, lower 5 bits) -- CONFIRMED 2026-10-11.** Korg's
own table (`docs/external/KORG/CombiAndSongTimbreSet.txt`, "Timbre1 > MIDI
Channel", SysEx 4804 bits 4~0, `00~10` -> `1~Global`) puts the MIDI channel
here. This document used to call these bits "the Timbre's own 0-based index",
because they often count up across a Combi's unused Timbre slots. That was
wrong: in a full Kronos 1 backup, Combi U-A 001's Timbres 1 and 2 are
on the same MIDI channel on the real unit, and both store raw value 1 here
(Timbres 3/4 store 2, Timbre 5 stores 3). Raw 0-15 = channel 1-16, 16 =
Global per Korg's table -- that +1 display mapping is taken from Korg's table
and not yet checked on the hardware itself.

**Volume (offset 5)** -- Korg's "Timbre1 > Volume", SysEx 4807; confirmed
against two full backups (see `decodeCombiTimbreVolume()`
in `CombiDecoder.h`).

**Off does not imply "no reference stored"**: a Timbre can hold a genuine,
non-zero Program number/bank while its status is Off (e.g. temporarily
disabled without clearing the assignment). The all-zero
number=0/bank=0/status=Off pattern seen on every genuinely-untouched
Timbre slot is a *separate* signal (`TimbreRef::isDefault` in
`PcgFile.h`) from the on/off status (`TimbreRef::status`) -- both are
tracked independently rather than collapsed into one flag, since anything
usage-counting-related (e.g. "is this Program safe to delete") should
probably still count an Off-but-referenced Timbre as a real reference.

### 6.2 Confirmed raw bank codes

```
0   INT-A       17  USER-A     24  USER-AA
1   INT-B       18  USER-B     25  USER-BB
2   INT-C       19  USER-C     26  USER-CC
3   INT-D       20  USER-D     27  USER-DD
4   INT-E       21  USER-E     28  USER-EE
5   INT-F       22  USER-F     29  USER-FF
                23  USER-G     30  USER-GG
```

All 20 Program bank indices now have a confirmed raw Combi Timbre code
(`USER-FF` was the last gap, resolved 2026-08-14 -- see below).

Every code above is a directly-verified byte value (from a real Combi
sample, the external reference, real hardware, or several of these
together) -- not an extrapolation.

These 20 codes are a *different number space* from this project's own PBK1
file-order Program bank index (`ProgramInfo::bank`) -- they coincide for
INT-A..F (all six happen to use 0..5) but diverge for the other 14 (e.g.
USER-D is file-order index 9, but Timbre code 20). `PcgFile.cpp`'s
`kConfirmedTimbreBanks` table pairs each confirmed code with its file-order
index so Combi-usage counting (`combiUsagesForProgram()`/
`combiUsageCounts()`, backing the Programs table's `#CMB` column, the
Program usage panel, and Duplicates' per-copy reference counts -- all of
them count *Combis*: a Combi playing the Program in several Timbres counts
once, since 2026-12-12) can
translate between the two and cover all 20 confirmed banks correctly, not
just the INT-A..D range where the numbers happen to match (fixed
2026-08-08 -- previously only INT-A..D actually fed into usage counting,
even though USER-A/D/F/AA's codes were already sitting right here,
confirmed but unused for that purpose). **CORRECTED 2026-08-10**:
USER-A/D/F/AA's file-order indices were originally 8/11/13/14 -- see
§5.2's own note above for the full derivation of the real 6/9/11/13.
`USER-G` (index 12) and `USER-GG` (index 19, resolving the raw-code-30
question below) were added the same day once independently confirmed by
name against real hardware too.

**Promoted 2026-08-11**: `INT-F`/`USER-B`/`USER-C`/`USER-CC`/`USER-DD`
(codes 5/18/19/26/27) used to sit in a separate name-only table -- their
raw code was directly confirmed (checked real Combis against real Kronos
hardware: Combi U-A 002 Timbre 2 -> code 5, verified `INT-F`; Combi U-A 000
Timbre 0 -> code 26, verified `USER-CC`; `USER-B`/`USER-C`/`USER-DD`
confirmed the same way against other real Combis), but the matching PBK1
file-order index wasn't, so they didn't participate in Combi-usage
counting's index<->code translation and their Program name never showed
in the Combi Timbre list at all (`isConfirmedTimbreProgramBank()` returned
false, so `library.js`'s `formatTimbreRef()` skipped the name lookup
entirely -- e.g. Combi U-A 002 "Sex on Fire" Timbre 2, raw bank 5/`INT-F`,
showed the bank label but no Program name). Once §5.2's full 20-bank order
got independently confirmed against real hardware (below), all five turned
out to already have a confirmed index too (5/7/8/15/16) -- promoted into
`kConfirmedTimbreBanks` directly, and the reported bug fixed: index
5/record 71 in a real backup reads "Vokal Dancing", matching
"Vocal Dancing" on the real unit for that exact Combi Timbre. The
now-empty name-only table (`kConfirmedTimbreBankNamesOnly`) was removed
entirely rather than left around empty.

**Raw code 30 = `USER-GG`, RESOLVED 2026-08-10**: real bytes from
a real backup (Combi U-A 016, Timbre 3: raw program 15, raw bank
30) pointed at file-order index 19/record 15, which reads "... THEREMIN"
in that file -- and we independently confirmed, by directly
browsing Program bank `USER-GG` position 15 on real hardware, that it
really is that Theremin Program. Two independent paths (the raw Combi Timbre
bytes, and a direct Program-bank browse) landing on the same name is
enough to confirm this the same way as the rest of this table. An earlier
hypothesis that raw code 30 meant `INT-D` (bit-sharing with code 3) was
tested directly against real byte data first and found unsupported (Bank
MSB/LSB were always 0x00 for both, no other byte anomaly) -- worth noting
as a case where the *first* hypothesis tested was wrong, and only got
resolved once a full round of ground-truth checking worked through the
whole revised §5.2 bank order.

**USER-BB/EE confirmed (2026-08-11); INT-E/USER-E RESOLVED, retracting an
earlier misreading (2026-08-14)**: checked directly against real Combis in
a real backup. `USER-BB` (25) and `USER-EE` (28) fit the expected
`+11`-offset pattern exactly (Combi I-A 000 "K-Lab: Katja's House" Timbre
9/index 8 has raw program=29/bank=25; Combi U-A 014 "KARMA Org 1'2'3
Piano 4" Timbre 7/index 6 has raw program=1/bank=28). This section briefly
claimed `USER-E` was raw code 4 -- "a genuine surprise" breaking the
contiguous 17-23 block every other single-letter USER bank sits in --
based on our own real-hardware report for the same
"K-Lab: Katja's House" Combi's Timbre 7/index 6 (raw program=61/bank=4).
That report was a misreading of the unit's display: re-checking the exact
same Timbre confirmed real hardware actually shows `INT-E`, not `USER-E`,
for that reference. So there was no anomaly at all -- `INT-A..F` are
simply raw codes 0-5 in order (index == code for all six, extending the
same coincidence `INT-A..D` already had), exactly what the "obvious"
extrapolation always said. `USER-E` is confirmed separately, via a
different real Combi (I-A 001 "Stradivarius Goes POP" Timbre 7, raw
program=73/bank=**21**) -- and 21 turns out to be exactly the "obvious"
gap in `USER-A..G`'s 17-23 block after all (A=17,B=18,C=19,D=20,E=21,
F=22,G=23, fully contiguous). Left as a methodology note rather than
scrubbed from history: the original "genuine surprise" framing was itself
the mistake, caught only because we re-verified a specific
real-hardware reading instead of trusting the first transcription --
exactly the kind of double-check this project's whole method depends on.
`USER-FF` was the one remaining unconfirmed double-letter code, and the
*only* one of the 20 Program bank indices with no confirmed raw Combi
Timbre code at all -- checked directly (not assumed at 29 just because the
rest of the series fit `+11` cleanly, given the `INT-E`/`USER-E`
precedent) via a real Combi (U-A 090 "Days like this" Timbre 1/2,
program=87/bank=29, program=85/bank=29), **RESOLVED 2026-08-14**: it
really is `USER-FF`, exactly as the pattern predicted this time. All 20
Program bank indices now have a confirmed raw Combi Timbre code -- this
table is complete.

**One name, one place (2026-08-11)**: `kConfirmedTimbreBanks` used to also
carry a `name` string per entry, redundant with §5.2's `PROGRAM_BANK_NAMES`
for every index the two tables share -- which is exactly how they drifted
apart on 2026-08-10 (this table's indices got corrected without anyone
noticing `PROGRAM_BANK_NAMES` still had the old wrong order, since nothing
forced the two to agree). Removed the `name` field instead of just
re-syncing the strings: `library.js`'s `formatTimbreRef()` looks up
`PROGRAM_BANK_NAMES[programBankIndex]` for every entry in
`kConfirmedTimbreBanks` instead of reading a name off the bridge.
`timbreBankName()` resolves a name only for a raw code confirmed by name
but with NO PBK1 index (`kConfirmedTimbreBankNamesOnly`) -- removed on
2026-08-11 as permanently empty (every entry in it at the time had gained
a confirmed index once §5.2's full order was known), then reintroduced the
next day once a genuine counterexample turned up (`GM`, below) --
confirming the "unlikely but not structurally impossible" case really can
happen. `frontend/mock_bridge.js`'s fake Timbre data matches this contract
too, including one `GM` example.

**`GM` (raw code 6), PERMANENTLY indexless, confirmed 2026-08-12**: Combi
U-A 030 "Bad Name" Timbre 2 -- raw bytes program=91/bank=6 in
a real backup, confirmed on real hardware
exactly ("code 6 - 091" -> `GM 092`). Unlike every other confirmed code
above, `GM` is not "not yet" indexed -- it structurally can never be:
`GM` is fixed MIDI-spec content, not one of the 20 stored PBK1/MBK1
Program banks at all (§5.2/§5.4), so there is no PBK1 file-order index to
ever confirm for it. Shown as a bare "GM" bank label with the raw number,
no Program name -- there's nothing in this file's own `programs` array to
look one up from (that would need a hardcoded General MIDI
instrument-name table, a real but separate feature decision, not implied
by just labeling the bank). No jump-to-Program button either, for the same
reason -- `library.js`'s Timbre-bank-jump button only renders when a
confirmed PBK1 index exists.

**`G(1)`..`G(4)` (raw codes 7-10), same treatment, confirmed 2026-08-12**:
Combi I-C 022 "Rainbow Bridge" (our early note said "Rainbow
Brodge" -- a typo, not a different Combi; the real name matches exactly)
Timbres 1-4 -- raw bytes program=122/bank=7, program=122/bank=8,
program=122/bank=9, program=122/bank=10 in a real backup, all four
confirmed on real hardware exactly. These sit
right after `GM` (6) as a contiguous block, consistent with §5.2's own
note that the real Program bank browser shows "GM" then "g(d)" right
after `INT-F` -- very likely that same "g(d)" family (four separate
banks?), though this project doesn't know Korg's own official name or
purpose for `G(1)`..`G(4)` specifically, and isn't guessing. Same
permanently-indexless treatment as `GM`: no PBK1 index, no Program name,
no jump button. We also recorded the specific Program
names found there (program 122/"123": "Rain"/"Thunder"/"Wind"/"Stream" for
`G(1)`/`G(2)`/`G(3)`/`G(4)` respectively) -- useful as confirmation these
are real, distinct, content-bearing banks (and a suggestive hint they
might be General MIDI Level 2's SFX/nature-sound kits), but these
per-program names aren't stored anywhere in this codebase; showing them
would be the same separate feature decision as `GM`'s own instrument names
above.

**`g(5)`/`g(6)`/`g(7)`/`g(9)` (raw codes 11/12/13/15), same treatment,
confirmed 2026-08-13**: extend the same contiguous block right past
`G(4)`, verified against real Combis in a real backup (Combi I-B
055 "Prehistoric Predator" Timbres 5/6, Combi I-B 039 "Planetary
Explosion" Timbre 5, Combi I-A 096 "Guitar Hero" Timbre 4). `g(8)` (code
14) has NOT been checked -- not assumed just because the run around it
fits. Lowercase this time, matching exactly what was confirmed on real
hardware (`G(1)`..`G(4)` were reported uppercase) -- kept verbatim rather
than normalized, since it isn't confirmed which casing (if either
consistently) the real Kronos UI uses. The reported Program names
("Bubble"/"Seashore"/"Jetplane"/"Polyphonic Synth") continuing right after
`G(4)`'s "Stream" in the same nature/SFX theme is suggestive of a General
MIDI 2 SFX Kit note sequence (Rain/Thunder/Wind/Stream/Bubbles/... is a
real, externally documented GM2 order) -- worth noting, not asserted as
confirmed without checking that specific external spec directly.

**`code 21` = `USER-E`, RESOLVED 2026-08-14** -- see the `INT-E`/`USER-E`
entry above for the full story (this section briefly flagged a conflict
between this and an earlier, mistaken `USER-E`=code-4 report; the
mistaken report was retracted, not code 21). Worth noting as its own
methodology lesson: code 21's sheer usage count (over 1,200 occurrences
across the sample files, by far the most of any previously-unidentified
code) was floated here as a hint it might be a heavily-used bank like the
still-unconfirmed `INT-E` rather than a `USER-*` bank -- that guess was
also wrong. Frequency alone isn't reliable evidence either; `USER-E`
really is that common in practice.

### 6.3 A resolved "anomaly" (worth recording as a methodology note)

An early Combi sample ("061 Sledgehammer") appeared to contradict this
model: Timbre 3 and 4's raw bytes didn't match the Program numbers we
recalled from memory, and Timbres 5-9 (which we
believed were "active") read as all-zero/Off. Decoding the status
byte resolved this completely: Timbres 5-9 in that specific saved backup
are genuinely `Off` in the file (not a parsing gap -- our
recollection of that Combi's live state didn't match what was actually in
the saved backup), and Timbre 4's raw bytes (`number=85, bank=22`) decode
cleanly to `USER-F-085` once bank 22 was identified -- not the
`INT-A-093` recalled from memory. Both the external reference's own
independent test data and this project's byte-level analysis agree,
which is what settled it. Left in as an example of a "disagreement" that
turned out to be bad ground truth, not a model gap -- consistent with
this document's practice of recording what was *actually* resolved and
how, not just the final answer.

### 6.4 KARMA GE and Drum Track pattern references — GE byte order and User GE mapping CONFIRMED (2026-11-15)

A KARMA module plays a **GE** (Generated Effect), named by number. Fields per Korg's
own tables; the record offset is Korg's SysEx offset (§2.2):

| Record | Field | Offset (Korg = record) | Value |
|---|---|---|---|
| Combi (`CombiAndSongTimbreSet.txt`) | KARMA Module A/B/C/D GE Number | 1814 / 2558 / 3302 / 4046 | u16 **little-endian**, `0000~0DFF` |
| Program (`Prog_HD-1.txt`, `Prog_EXi_Common.txt`) | KARMA Module GE Number (one module) | 1814 | same |
| Combi and Program | Drum Track Pattern Number / Pattern Bank | 1292 / 1294 | u16 LE `0~999` / byte, 0 Preset, 1 User |
| Combi (Program: fixed On) | KARMA Module A/B/C/D "Run GE" | 2108 / 2852 / 3596 / 4340, bit 5 | 1 = runs, 0 = muted (Parameter Guide: "The Run settings are stored with the combination") |

**Run GE checked against real bytes**: Korg's Program tables give it as fixed On,
and it is set in all 6,656 Programs of a full Kronos 1 backup, Korg's `PRELOAD.PCG` and a
commercial sound pack -- which also confirms the offsets this far into the KARMA block.
(`KARMA Fx Switch`, byte 1306 bit 7, is *not* the front-panel KARMA ON/OFF state
as one might guess: set in only 4 of `PRELOAD.PCG`'s 1,792 Programs. What
stores that switch is still open.)

**Byte order checked against real bytes**: read little-endian, every GE Number in
a full Kronos 1 backup, Korg's `PRELOAD.PCG` and both files of a sound pack lies within
Korg's `0000~0DFF` (max exactly 3583); read big-endian, 1,515 of `PRELOAD.PCG`'s Combi
module values fall outside it.

**GE numbers 0-2047 are Korg's built-in preset GEs**, listed by number and name in
the Voice Name List (`docs/external/KORG/KRONOS_VNL_EFGSJ3.pdf`, "KARMA GEs Preset",
from p. 225: 0 "Arp Model 01 Up/Dn" -- also Korg's own label for value `0000` in
the parameter tables -- up to 2047). They are in the instrument; the PCG holds no
GE data of its own.

**GE numbers from 2048 are User GEs: 2048 + k = slot k of User GE bank U-A**,
whose data comes from a **`.KGE` file** loaded on the unit, not from the PCG.
Korg's factory `PRELOAD.KGE` (Kronos 1 and 2 byte-identical, 325,804
bytes) is one such bank, listed in the Voice Name List as "KARMA GEs USER-A"
(p. 255 on). Checked by name: Korg's factory Programs "Vel Expression Lead"
2056 -> slot 8 "Vel Expression Lead", "Solar Winds" 2060 -> 12 "Solar Winds",
"Knee-Deep Bass"/"Pure Power Bass" 2107 -> 59 "Electro Bass", "VJS SyncBlaster
Lead" 2109 -> 61 "Blaster", "DONKADrums" 2117 -> 69 "Dumb Kut". `0x0DFF` (3583)
is the top of the range, i.e. room for 12 User GE banks of 128 (U-A..?) -- only
U-A has been seen; 3583 itself occurs in factory Combis, meaning unknown.

KGE layout (seen in the three KGE files at hand), PCG-style chunks after a
32-byte header starting `KORG`: `KGE1 > (GENM > GENB, GEDT)`. `GENB`: u32be 128
(GEs), u32be 32 (name stride), 8 more bytes, then the bank name ("Bank U-A")
and the 128 GE names, 32 bytes each, NUL-padded (the first at file offset
0x6C; slot 127 of the factory bank is "Init GE U-A127"). `GEDT` (321,588 bytes)
holds the GE data itself, not decoded.

So copying a GE reference is safe for 0-2047 (identical on every unit, provided
its OS has that GE). From 2048 on it is like a sample-bank reference (§5.8):
the copy is only right where the same KGE is loaded. Not yet checked on real
hardware: that the unit shows the PDF's name for a preset number (anchor below).

**A commercial cover-song sound pack**, as an example of a third-party pack:

- Combis: only 6 of 128 set a GE, all in Module A, all presets (e.g. 652
  "Analog Velvet 2", 4 "Arp Model 05 Rand", 2034 "Clav Snap RT"). Modules B-D
  are always 0. Only 3 of the pack's 512 Combi modules have Run on, so as
  saved most of those GEs are muted. (One Combi's GE is the GE of its own pad
  Program; a Program's KARMA doesn't run inside a Combi -- Korg's manual, not
  checked here -- so whatever plays the song's pattern isn't a GE.)
- Programs: 817 distinct GEs; the 26 at 2048 or above (User GEs) are 24 Korg
  factory Programs (same name and GE as in Korg's PRELOAD files) plus two of
  the pack's own bell Programs, both 2074 = factory U-A slot 26 "Glassica",
  like Korg's "Ensem-Bell". The pack ships no KGE: these rely on the factory
  `PRELOAD.KGE` being loaded. No GE of the pack's own.
- Drum Track: every Combi and Program uses a Preset pattern except one
  Program with User pattern 12. User patterns are not in this PCG -- per PCG
  Tools they'd be in a `DPI1` chunk (§2, seen only in one other third-party
  file, not decoded) -- so on another unit that Program plays whatever that
  unit's User pattern 12 is.

**Hardware anchor to check**: the pack's Combi with GE 652 in Module A,
loaded as shipped, should show "Analog Velvet 2" there.

Shown in the app (2026-11-15): a Program's expanded row starts with its GE, a
Combi's with its modules that run or have a GE other than 0 (a muted one
dimmed, "not running"); a User GE is accent-coloured with a "needs the KGE"
tooltip. Decoded in `src/kronos/KarmaDecoder.h`, named in
`frontend/karma-ge-names.js` (the preset list copied from the Voice Name List).

Still open (§8 #15): the Switch/Fader Name IDs (`0000~02FF`) -- very likely
the Voice Name List's "KARMA RTC Name" list (p. 256), i.e. also built-in, but
not checked -- and the module on/off and scene fields.

## 7. Notes from an external reference (not yet used by this parser)

[`docs/references/PCG-Structure-Kronos-DaBlick.txt`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/blob/main/docs/references/PCG-Structure-Kronos-DaBlick.txt)
(see [docs/references](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/blob/main/docs/references/README.md)
for origin/license) goes further than this project has in a few areas.
Recorded here for later, even though nothing below is wired into
`PcgFile.cpp` yet:

- **`DIV1` chunk** (a `PCG1` sibling, right after the 16-byte file header):
  a table of counts/bitmasks for how many banks of each kind the file
  actually has (Program, Combi, Drum Kit, Wave Sequence, Global, DPI, Set
  List slots). **Now used** (2026-11-15): its Program/Combi bank masks
  are what number the bank chunks, see §2.1.
- **Program bank count discrepancy**: the external doc's `DIV1` example
  reads `21` Program banks, but this project has only ever found/parsed
  20 `MBK1`/`PBK1` chunks in real files (§5.2). Unresolved which is
  right -- possibly a 21st bank this project's chunk scan is missing
  entirely, or a quirk of that specific example file.
- **`MBK1` = EXi bank, `PBK1` = HD-1 bank**: the two Program bank tags
  this project already treats identically for name lookup (§5) turn out
  to signal which *sound engine* that bank's Programs use (EXi = the
  software synth engines like AL-1/MOD-7/etc., HD-1 = the PCM sample
  playback engine). Plausibly relevant to why some Combi Timbre blocks
  (§6) have visibly different internal parameter layouts from each other
  -- likely engine-dependent -- but not confirmed or acted on yet. The
  underlying *behavior* this describes -- engine assignment is a global,
  per-bank setting, never mixed within a bank -- **is** independently
  confirmed directly (§5.2); only the specific claim that the `MBK1`/
  `PBK1` tag is what encodes it remains externally sourced only.
- **A possible third Set List slot type -- bit width CONFIRMED 2026-08-08,
  a real Song-type slot still not reproduced**: this project's SBK1
  parsing (§4.3) used to read a single bit (`isProgram`: 1=Program,
  0=Combi). This external doc's claim of a byte with three possible
  values (`00=Combi, 01=Program, 02=Song`) is now independently confirmed
  by a *second*, separate source -- Korg's own SysEx parameter
  documentation (`docs/external/KORG/SetList.txt`) -- and this project's
  own decoder has been corrected to match (§4.3). What's still open: no
  real file has been seen with a slot actually carrying type value 2, so
  whether Set List slots genuinely *can* reference a Song/sequence
  directly (vs. that value simply being reserved/unused in practice) isn't
  confirmed, just the bit layout that would represent it if it exists.
- **`DKT1` (Drum Kits) / `WSQ1` (Wave Sequences)**: confirmed to contain
  `DBK1`/`WBK1` sub-bank chunks following the same general
  numRecords/bytesPerRecord header shape as every other bank type in this
  format (§5's now-corrected 2-field, 8-byte version, not the original
  3-field guess -- see §5's own correction note; not independently
  re-verified for DKT1/WSQ1 specifically, but the pattern has now held for
  every other chunk type checked) -- still entirely unparsed by this
  project (open question §8.5), but now known to at least share the
  familiar shape rather than being a total unknown. Unlike Programs/Combis' uniform
  128-slots-per-bank, the external doc's example shows **non-uniform**
  bank sizes here: Drum Kits split as 40 (Int) + 16 per USER letter
  (`000-039` Int, `040-055` U-A, ... up to `136-151` U-G, 152 total);
  Wave Sequences as 150 (Int) + 32 per USER letter (`000-149` Int,
  `150-181` U-A, ... up to `342-373` U-G). Doesn't affect this
  project's existing bank-scanning code either way -- it already reads
  each bank's own `numRecords` from its header rather than assuming 128
  -- just recorded since it's a real structural difference from every
  bank type parsed so far.
- **An `INI1` chunk tag**, seen once in the external doc's example
  (immediately after `GLB1`, before what looks like a second
  `SLS1`/`PRG1`/`MBK1`/`PBK1` sequence starting right after it) --
  purpose entirely unknown, not observed by this project's own chunk
  scan yet. Whether that apparent second Set-List/Program sequence is a
  real second copy of something (an `.SNG` "song snapshot" bundling its
  own referenced Set List/Programs alongside the main `.PCG` content,
  maybe?) or just how the source document orders its own notes isn't
  clear from the excerpt available -- flagged as a real "huh, what's
  that" rather than asserted as a confirmed structure.
- **An unresolved anomaly in the source itself**: its own test data shows
  a Timbre meant to reference `GM127` decoding to `number=126, bank=6`
  instead -- flagged by that document's own author as unexplained. Left
  unresolved there too; recorded here in case it becomes relevant once
  GM/bank-6 territory is explored further.

## 8. Open questions (consolidated)

1. **RESOLVED (2026-08-08), see §1.2**: the 4-byte field is not an
   ambiguous prefix *before* the tag -- it's a fixed 12-byte header's third
   word (`tag`, `size`, `dwX`), always right after `size` and right before
   content. Its own *meaning* is still a completely open question (a
   running byte offset? An index? Untested) -- only its position and
   fixed width are confirmed now, not what it contains.
2. **RESOLVED (2026-08-08)**: there is no separate `used`/`count` field --
   see §3.1/§4.1/§5's corrected header shapes. It was a misreading of an
   unrelated chunk-level field (`dwX`, open question #1) that bled into
   this project's understanding of SDB1/SBK1/PBK1/MBK1/CBK1's own content,
   caused by a bug in chunk-level parsing that happened to cancel out
   end-to-end until that bug was fixed on its own.
3. Set List slot byte +29's bits 0-2 (§4.3) -- **still open**, though bit 3 is now
   resolved (see §4.3: Keyboard Track, bits 3-0). Korg's own SysEx
   parameter documentation (`docs/external/KORG/SetList.txt`) plus a
   direct byte-level check confirm bits 3-0 of this byte are Keyboard
   Track (4 bits, `00~0F` = track 1-16) -- an exact bit-width match for
   what was flagged unexplained here, consistent with real files showing
   isolated non-zero values there independent of Font size/Transpose (e.g.
   `0x08`). Not yet wired into `SlotParams`/decoded anywhere in the app
   (nothing needs it yet), and the remaining bits 0-2 of this same byte are
   still genuinely unaccounted for.
4. Exactly which of the 20 PRG1 banks maps to which *display label* -- the
   lookup mechanism itself is confirmed (§5.3), and §5.2's label order is
   now fully confirmed for all 20 indices (2026-08-11). See #13 below for a
   more fundamental version of the same uncertainty.
5. `DKT1` (Drum Kits), `WSQ1` (Wave Sequences), `GLB1`, `DPI1`, and `INI1`
   (§7, tag observed once, never by this project directly) -- entirely
   unexplored. Unknown whether Set List slots can reference these
   directly (if so, the instrument-name lookup has a gap there too).
6. The older SoundQuest `.SQS` backup dialect (`LIST`/`FORM`/`BANK`
   wrapping, seen in some third-party backup tools) is structurally
   different from the `KORG`/`PCG1` dialect this document/parser covers --
   never tested against it, likely needs its own separate reverse-
   engineering pass if ever needed.
7. Reported (not yet reproduced): leading spaces disappearing from
   Comment text somewhere in a round-trip through the app. Neither the
   read nor write path does any trimming in code, so the cause -- if
   real -- isn't obvious from inspection alone.
8. **FULLY RESOLVED (2026-08-14)**: all 20 Program bank indices now have a
   confirmed raw Combi Timbre code (§6.2) -- `INT-E`=4, `USER-E`=21, both
   exactly the "obvious" extrapolation from their neighbors, after a brief
   2026-08-11 misreading had them swapped (`USER-E` reported as code 4, an
   apparent "genuine surprise" that turned out to just be a mistaken
   transcription of the real unit's display -- see §6.2's `INT-E`/`USER-E`
   entry for the full correction); `USER-FF`=29, the last gap, confirmed
   the same day and exactly matching the `+11`-offset pattern this time.
   This entire table (§6.2's `kConfirmedTimbreBanks`) is now complete --
   no remaining Combi Timbre bank codes to identify.
9. **Bit layout RESOLVED (2026-08-08)**, real occurrence still unconfirmed:
   the third SBK1 slot type ("Song", §7) is now correctly readable (Type
   is 2 bits, not the 1 this project originally decoded) -- see §4.3. No
   real file has been seen with a Song-type slot yet, so whether this
   value actually occurs in practice remains open.
10. Whether the external reference's `21`-Program-banks `DIV1` reading
    (§7) points at a real 21st bank this project's chunk scan is missing.
    2026-11-15: that 21 is the `0x0015` beside each Program bank mask
    (§2.1), the same in every file; the masks themselves only ever use
    20 bits. Its meaning is still open.
11. **RESOLVED (2026-12-02), see §1.3**: the checksum the header flag
    announces is per data chunk, in `dwX`'s low byte. Still open: whether
    the flag is byte 7 (PCG Tools) or byte 8 (the external reference), and
    the OS 1.5/1.6 `INI2`/`INI3` copies (§1.3).
12. The apparent second `SLS1`/`PRG1`/`MBK1`/`PBK1` sequence right after
    an `INI1` chunk in the external reference's example (§7) -- a real
    second copy of something, or an artifact of how that document's own
    notes are ordered? Not investigated against a real file.
13. **RESOLVED (2026-11-15), see §2.1**: bank numbers come from `DIV1`'s
    bank masks. A commercial sound pack turned out to leave out USER-G in the
    *middle* (bank 12), not just its last bank -- exactly the relabelling
    case described here, and it had been misread as harmless. Original
    question, kept for the record: **a more fundamental version of #4,
    surfaced 2026-08-07**: every
    Program/Combi bank "index" this project uses anywhere is actually just
    that bank's *position* among however many PRG1/CBK1 sub-bank chunks
    were found in the file, in file order -- not a confirmed bank identity
    tied to anything in the bytes themselves. This has been silently
    correct so far only because every real file examined happened to
    contain a complete, canonically-ordered set of banks. If a real backup
    can omit banks (plausible -- Kronos backup tools appear to let you
    choose which data to include when saving), a file missing one bank
    would silently relabel every later bank as one position earlier than
    its real identity, with nothing in this project currently able to
    detect it. Each PRG1/CBK1 sub-bank chunk's own first 4 bytes (see #2's
    `used`/`count` field -- currently read and discarded, "meaning not
    understood yet") are a real candidate for a per-chunk identity field
    that would fix this properly. Not yet investigated with real test data
    that's actually missing a known bank. **Real partial backups exist (2026-09-21):** a
    commercial sound pack has only 18 PRG1 sub-banks, and its Combis
    still reference `USER-FF` -- read at the time as the last banks simply
    being omitted. Wrong: see the note at the top of this item.
14. **Mostly RESOLVED (2026-08-13), see §5.5**: a 2-byte field (offset
    2632-2633) that differs between a factory "Init Program"'s bytes in
    different banks turned out to be "Tone Adjust"/"Switch8 On Value" (a
    real Program parameter, per Korg's own official reference), not a
    per-bank identity tag as first suspected. Still open: whether writing
    one bank's Init Program template into a different bank's slot (the
    planned Duplicates-panel feature) is safe given that value isn't
    identical across banks even for untouched factory content.
15. **PARTLY RESOLVED (2026-11-15), see §6.4**: the GE Number is a
    number into Korg's built-in preset GEs (0-2047) or, from 2048, into the
    User GE banks loaded from a `.KGE` file (2048 + k = U-A slot k) -- never
    into data stored in the PCG. Copying it is safe for presets; a User GE is
    only right where the same KGE is loaded (like a sample bank). Still open below: the Switch/Fader Name IDs and
    the GE RTP data. Original question: **NOT YET INVESTIGATED (2026-08-14)**
    -- a real risk flagged directly,
    not discovered by this project's own testing: a Program's raw record
    (Korg's own `Prog_HD-1.txt`/`Prog_EXi_Common.txt`) has a whole "KARMA
    Common" section -- Module Control, GE/Time Signature, and eight each
    of "SwitchN Name ID"/"FaderN Name ID" (`0000~02FF`, i.e. a numeric
    index into *something* with up to 768 entries) -- plus KARMA's own
    separate GE (Generated Effect) module structure
    (`docs/external/KORG/KARMA_GE_RTP.txt`: a GE's own name plus up to 32
    named "RTParm" real-time parameters). Whether any of these Name
    ID/GE-module fields are simple self-contained values (safe to copy
    verbatim, like most of a Program record) or are *references* into a
    KARMA Scene/GE library that isn't necessarily identical between two
    files -- or even between two banks of the same file -- is completely
    unknown. `PcgFile::copyProgramFrom()` (used by same-dataset Program
    drag-copy AND the new cross-dataset Combi copy's own Program
    placement, see STATE.md) copies a Program's ENTIRE raw record
    verbatim, byte for byte, with no special handling for these fields --
    if any of them turn out to be file- or bank-relative references
    rather than portable values, a copied Program's KARMA behavior could
    silently end up wrong (pointing at the wrong GE/Scene/parameter name)
    with no error at all, whether that copy happened *within* one dataset
    or *across* two. Not reproduced against a real file yet -- recorded so
    the risk isn't lost, not because it's been confirmed to actually
    happen.
16. **Sample-bank references (§5.8), open points (2026-09-28):** what a
    Wave Sequence zone's UUID field means (such zones are skipped); a
    generated bank UUID can be EXs127+ *or* a user bank, which the UUID
    alone cannot tell apart (Korg's SysEx doc) -- EXs127+ libraries are
    recognized only when listed (§5.8, EXs272 so far); (answered 2026-12-09: a
    user bank's UUID stays the same across reloads and units, §5.8); Drum Kit sample references
    (`DKT1`, see #5) and EXi MOD-7's bit-packed `[PCM]` multisample fields
    are not decoded, so Drums-mode and MOD-7 Programs are never flagged.
    Added 2026-10-14 (§5.9): the 6 bytes before each KMP `RLP1` filename
    (key range?), the KMP `SKIPPEDSAMPL` zones, the KSF `SMD1` bytes between
    sample rate and PCM, the `0.2` / `1.0` fields in KSC lines, and why
    PRELOAD.KSC lists only part of each EXs library. Added 2026-12-19: how a stereo MS Number
counts in a generated-UUID **Korg EXs127+** bank -- the user-bank rule (`-L` number) or the
ROM/EXs1-126 rule (index among stereo pairs); a factory KApro Program plays EXs272 MS 6 with
the stereo flag, and the two rules name different multisamples there. Also: the Wave Sequence
step layout around the bank UUID (§5.10).
17. **Set List name / Comment length limits on real hardware -- UNCONFIRMED**
    (the project owner's recollection, 2026-08-07, moved here from STATE.md
    on 2026-09-30): a slot's name (SDB1, §3) is single-line and truncated at
    24 characters -- matches the byte layout exactly (the 24-byte name
    field), but the device's behavior when typing past it is
    untested; the Comment reportedly truncates at 512 characters, which is
    exactly its field (slot bytes 30-541, §4.2 -- the "523 bytes" this item
    used to quote came from reading slots 12 bytes late). Still needs an isolated
    hardware test (write exactly 512 and 523 characters, see what the
    device shows).

## 9. Where this is implemented

- [`src/kronos/PcgFile.{h,cpp}`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/tree/main/src/kronos) --
  the parser itself: chunk-tag scanning, SDB1/SBK1/CBK1/MBK1/PBK1 record
  parsing, the instrument-name cross-reference.
- [`src/bridge/EditorBridge.{h,cpp}`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/tree/main/src/bridge) --
  exposes parsed data (and edits: Set List move/copy, Program copy, and Set
  List slot Comment/Color/Volume -- the latter three via
  `getSongRecordBytes`/`putSongRecordBytes`, writing straight into the
  loaded file's own raw bytes) to the web UI, plus `saveFileAs()` to write a
  dataset's edited bytes back to a file (`PcgFile::save()`, a verbatim write
  of the retained buffer -- no Save UI wired up yet, see `STATE.md`).
- [`tools/generate_setlist_test_matrix.{js,cpp}`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/tree/main/tools) --
  hardware-validation helpers, not part of the shipped app: generate a
  matrix of Setlist Comment/Color/Volume/Font-size test permutations into a
  scratch file, for checking against a real Kronos by eye.
- [`resources/Init-Program-HD1.raw`/`Init-Program-EXi.raw`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/tree/main/resources) --
  real, extracted Korg factory "Init Program"/"Init EXi Program" record
  bytes (see §5.5), meant as this app's own known-good template for a
  future "clear a Program slot" feature. Not read by the app yet.
- See the top-level [`README.md`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/blob/main/README.md)
  for how to build/run the app, and
  [`STATE.md`](https://github.com/jens-goes-mad/DIY-KORG-KRONOS-EDITOR/blob/main/STATE.md)
  for current project status and the same open questions in project-planning form.
