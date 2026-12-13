---
title: Private edition
aliases:
  - /experimental/
links:
  - title: What the private edition adds, and what comes next
    description: a sound library across all your backups, sound search by character, effect and engine editors, a MIDI connection to the Kronos
menu:
    main:
        weight: 8
        params:
            icon: circuit-diode

comments: false
toc: true
---
The free, public app covers everything on the other pages of this site. A second,
**private edition** builds on it: the same app with an extra module whose source isn't
public. It's for players and sound designers who keep many backups and want to work with
the sounds in them, not just the files.

This page is a short tour of what the private edition does today and what's planned. If
something here would help you, **tell me** -- write via the mail link in the sidebar, or
leave a note on [Ko-fi](https://ko-fi.com/diykorgkronoseditor). Interest decides what gets
finished first, and whether the private edition becomes available to others.

## Available today

### A library of all your sounds

- **Import every backup** you have into one library on your computer. A Program, Combi or
  Set List entry found in several files is kept **once**; the **Copies** column shows how
  often it turned up.
- **Open the library in either pane**, like a dataset, with its own Setlist, Combis,
  Programs and Samples tabs, and search it by name.
- **Drag from the library into any open file**: a Program onto an empty slot, a Combi with
  every Program its Timbres play, a Set List entry with its Program or Combi. You choose
  where anything missing goes, the same way as a
  [Combi copy between files](/guide/combi).
- **Sample banks come along.** Importing a backup also finds the user sample banks its
  Programs need (`.KSC` files next to it) and stores them in the library; saving a file
  can write the banks it needs right next to it, ready for the Kronos.

### Find a sound by its character

Every Program in the library is described by **sound tags**, worked out from its
parameters -- no audio recording, no analysis of samples:

- **Envelope**: how fast it starts (fast / medium / slow), whether it holds or dies away,
  how long it rings after you let go.
- **Filter movement**: a sweeping filter envelope or an LFO on the cutoff.
- **Space**: dry, or a short / medium / long reverb -- only effects you actually hear
  count, not ones switched off or turned to dry.
- **Effects**: which kinds of effects shape it (chorus, rotary, delay, amp, ...), and its
  Category.

A **Program filter** with small graphic controls picks any combination ("slow attack,
long release, long reverb"), and every Program shows its tags as colored badges. The
rules were checked against over 5,000 real Programs by their names: organs and pianos
come out as fast attacks, pads mostly as slow ones.

### Effect and engine editors

- **Effects**: all 185 Insert/Master/Total Effect algorithms have their own editing panel
  -- knobs, switches and pickers laid out per effect, each parameter described with Korg's
  own words from the Parameter Guide. The **Insert Effect routing** has a table-style
  editor of its own.
- **SGX-2 piano**: a full parameter editor for the SGX-2 piano engine, in its own window,
  opened from the Program's engine-type button.

### MIDI connection to the Kronos

Request a Program, Combination or Global dump from a connected Kronos and save it. macOS
only for now, one object at a time.

### How-to videos

The app plays back scripted how-tos -- clicking, typing and pointing on its own -- and
records its own window. The public [DIY-AI-TOOLS](https://github.com/jens-goes-mad/DIY-AI-TOOLS.public)
then voices each step and renders a narrated video. The first one, a tour of the main
window, is in the works.

## Planned next

- **Sound sets for sound designers**: put together your own Programs, Combis and Set Lists
  with the samples they need, as a package for other Kronos owners. Only samples you own
  go in: Korg's samples and other vendors' libraries are never packaged, just listed as
  what the buyer needs to have installed. Every sample bank gets marked at import --
  yours, Korg's, or another vendor's.
- **Sound tags for the EXi engines** (AL-1, CX-3, MS-20EX, ...), which so far get only
  their effect and Category tags.
- **Audition on the Kronos**: send a Program from the library or a file straight into a
  spare slot on the instrument, to compare two versions by ear before you decide.
- **Editors for more EXi engines**, after the SGX-2.

## Status

Following this project's ground-truth-first method, the effect and engine decoders are
still being checked against a real Kronos, parameter by parameter. The library, its
sample handling and the sound tags work today and are covered by tests on real backup
data.

The free app builds and runs fully without any of this -- see
[Building the app](/building).
