# The Station — radio, live performance and the library as one thing

> Status: **design, ruled with the owner 2026-11-18 and 2026-11-19.
> Nothing here is built.** What exists is the seeded radio inside one
> song (sequencer.md §6, §14), Finish (master_bus.md) and the bounce
> (bounce.md). §13 records every question, the recommendation and the
> ruling. All twenty-five are ruled; one (Q-S22) is ruled "decide
> later". A few smaller choices were taken as recommended without
> being put; §13 lists them.
>
> The brief (owner, 2026-11-18): Celestrian as a *"live radio creation
> engine"* whose music feeds *"an infinite recombinator of drum loops
> and instruments"*, matched by key and Q tempo, with *"some
> transformation to draw nearby clips into each other's Q/key space"* —
> designed together, apart from mastering (mastering.md Part A).
>
> This doc replaces the first sketch in mastering.md §6 and its parked
> questions Q-M14–Q-M19. The rulings moved the design a long way from
> that sketch; §14 says what was dropped and why.
>
> **Two things must be designed before their phases can be built:**
> islands in the kernel (§4.7) and the server (§9). Both are named
> here by what they must do, not how.

**Contents**

1. [The one thing](#1-the-one-thing)
2. [What exists today](#2-what-exists-today)
3. [Record — performing writes the song](#3-record--performing-writes-the-song)
4. [Islands — a song is an island](#4-islands--a-song-is-an-island)
5. [The crate](#5-the-crate)
6. [The fit](#6-the-fit)
7. [Fill, and the station](#7-fill-and-the-station)
8. [The radio inside a song](#8-the-radio-inside-a-song)
9. [The station on celestrian.com](#9-the-station-on-celestriancom)
10. [How it sits on the engine](#10-how-it-sits-on-the-engine)
11. [Phases](#11-phases)
12. [Limits, and what is not designed](#12-limits-and-what-is-not-designed)
13. [Rulings (Q-S1–Q-S25)](#13-rulings-q-s1q-s25)
14. [Appendix — alternatives considered and rejected](#14-appendix--alternatives-considered-and-rejected)

---

## 1. The one thing

**Celestrian is always on air.** The owner's picture (Q-S4): *"Imagine
I am doing a live stream while playing at all times, ideally the whole
performance including my usage of the tool is musical."* And (Q-S1):
*"Performing and building the song should be one-and-the-same, that's
sort of the whole point of all this."*

Radio, live performance and the library are then one thing seen three
ways. They differ only in **who chooses what plays next.**

| | Who chooses | From where |
|---|---|---|
| You, performing | your hands: takes and pads | what you play |
| Fill | you ask, the library answers | every song you have played |
| The station | the seed and your thumbs | every song you have played |

Everything else is shared, so each is built once:

- **A song is an island** (§4): its own bar, its own loops, its own
  sequencer song. A set is songs in a row. The station plays songs
  too, and hands over the way you do.
- **Performing writes the song** (§3). The sequencer's Record mode is
  the only capture there is. Master makes the file (mastering.md).
- **Every loop you commit is in the crate** (§5), and Fill and the
  station draw from it (§7).

### The on-air principle (ruled, Q-S4)

Nothing in this design asks you to stop, to redo, or to wait.

- **Every gesture lands on a bar line** — a pad, New song, Fill, a
  swap, a thumbs-down.
- **Nothing silences the output.** Rendering, measuring and fitting
  happen away from the engine you are playing (§5.3).
- **A fix is made in place**, on the pad grid, never by performing
  again.

### Vocabulary

| Word | Meaning |
|---|---|
| **song** | an island: one Q, its loops, one sequencer song (§4) |
| **set** | the songs of a project, in the order played; the **set strip** shows it (§4.3) |
| **on air** | the song being played and heard. One song is on air; another may be **leaving** |
| **Record** | the sequencer's mode in which performing writes the song (§3) |
| **New song** | the gesture that leaves this song's bar behind and opens the next island (§4.2) |
| **bed** | what is still sounding of a song that is leaving; it fades (§4.2) |
| **loop** | a crate entry: one committed performance as it was heard (§5.1) |
| **crate** | the index of every loop in every project (§5) |
| **fit** | the change that brings a loop to a song's bar and notes (§6) |
| **print** | a fitted loop, saved once as an ordinary loop of the song that uses it (§6.4) |
| **Fill** | the verb: an empty track asks the crate for a loop that fits (§7.1) |
| **shape** | one of your songs with the loops taken out: tracks with roles, and steps (§7.2) |
| **station** | the seed playing songs — yours, and shapes refilled (§7.3) |
| **thumb** | up or down on a song; the station's only control (§7.4) |

"Bar" below means Q. Celestrian has no meter (Q21): a bar is whatever
the first loop of a song was.

## 2. What exists today

Checked in the code on 2026-11-18. The design leans on each of these.

- **The radio inside a song** (`src/sequence.h`). A sequence's steps
  carry weighted successors and the sequence a `seed`; `finalize`
  unrolls ONE program from them (`draw(seed, visit)`, a counter hash).
  A program that does not close on step 0 is a `radio`: root-only,
  unrolled to `kMaxVisits` = 256 visits, after which it repeats. It
  plays only what is already in the song.
- **Steps.** At most `kMaxSteps` = 64 (a gate row is a 64-bit mask).
  Whole Qs by default (S2). A step carries fades (S13). A step can be
  auditioned: it loops alone (S17).
- **A take recorded into an auditioned step is gated on in that step
  only** (S19): the take's edit carries the sequence that swaps in
  with it.
- **One island at a time** (Q10, design_language.md): a session is
  one island with one Q. The same ruling kept the door open — *"the
  kernel must merely not make multiple islands impossible"*: an island
  is a subtree with its own (Q, zero) on the one monotonic clock, and
  nothing global assumes one Q. Cross-island transitions were left as
  far future.
- **Q can be handed to another loop** (`setDefiner`, Q22), and a loop
  that no longer fits Q then **drifts**: it plays as recorded and
  folds into no cycle (engine_lcm_guard.md).
- **One-shots** (Q5): a track whose period is its context's cycle
  sounds once per pass.
- **Edits wait for a live take** (S26): while a take is armed or
  capturing, a sequence edit is refused, as are a window, a delete and
  an import. An insert, a mute, a rename and rack changes go through
  (`traitsOf`, `src/engine/edit_log.cc`).
- **The edit log** (`src/engine/edit_log.cc`) is the undo history:
  inverses, in memory, without clock times, afresh on every load.
- **The bounce** (`src/engine/bounce.cc`) renders one effective cycle
  into memory with the device callback detached: **the speakers are
  silent while it runs.** A node bounces from its ↺, through its own
  rack. With a Finish it renders twice, held (master_bus.md §5).
- **Projects** (`src/project_manager.*`). A folder: `session.json`
  and one 32-bit float WAV per committed take, mirrored continuously,
  born at the first committed take. One project is one island.
- **Templates** keep structure, names, inputs and songs; whole-session
  templates keep effect settings too (projects.md Rule 2). **Neither
  carries a role.**
- **Import** (`src/engine/import.cc`) decodes a file into a committed
  take and resamples it (Lagrange).
- **Monitoring** (Q20) is off by default: with the interface's direct
  monitoring, what you play reaches the master bus only as a committed
  loop, from its second pass.
- **A headless engine** (`CelestrianHeadless`) loads and renders
  projects without a device. There is no Linux build of anything
  (tasks.md Tier D).

**What does not exist:** a Record mode on the sequencer; a second
island; any index of loops; any key, role or pulse fact; any
time-stretch or pitch-shift; any feedback that is remembered; a
server; a website.

## 3. Record — performing writes the song

Ruled: Q-S1, Q-S2, Q-S3, Q-S4, Q-S19.

### 3.1 The mode

A stack's sequencer has a **Record** switch (the root's sequencer is
the song's; the grid is the one control at every depth, S15). While it
is on, the grid has a **live column** — the step being written — and
performing writes steps:

- **A pad pressed in the live column lands on the next bar line**
  (Q-S2). There the step before it closes and a new one opens with the
  new gates. Press a little early and it lands on the one. Several
  pads pressed in one bar land together and make one step. So every
  step is a whole number of bars.
- **A take recorded under Record opens a step too** (Q-S3). Its arm is
  already on a bar line; the new track is off in every step before it
  and on from that step. Its first pass is in the song, played from
  the take itself through the track's rack — although on the night it
  was heard through the interface (§2).
- **Nothing else writes a step.** A track's mute, a solo and a fader
  are not the performance. The owner: *"Instead of just 'muting the
  drum track' I should be using the sequencer to deactivate the
  drums."*

*Example.* A bar is 2.4 s. Record is on in an empty song. You record
drums (4 bars), then bass at 0:19, then guitar at 0:58; at 2:31 you
press the drums' pad and they drop at 2:33.6, the next bar line; eight
bars later you press it again. The song has five steps: drums → drums
and bass → all three → bass and guitar → all three. Played from its
top, the drums start alone, on the pass you recorded them.

### 3.2 When Record is switched off

The song is an ordinary song: static, every pad editable, looping as a
whole (S3). **Switching Record off changes nothing you hear** — the
last step goes on looping, as an auditioned step does, until you press
something. Playing the song from its top is its own press. *(Not put
to the owner; it follows from the on-air principle.)*

Switched on again, **Record carries on from the song's end**: the last
step comes on air on the next bar line and writing continues after it.
*(Not put; recommended.)*

### 3.3 Fixing it

On the pad grid, directly (Q-S4). A stack keeps one song. There are no
takes of a song and no punching in from a step.

### 3.4 A part that plays once

A solo that is not meant to loop is in the song **only if you recorded
it** (Q-S19), on a track set to play once (a one-shot, Q5). Under
Record it opens a step like any take and sounds one time, at that
place in the song. Nothing records your inputs unasked.

### 3.5 Record meets Master

Nothing in mastering.md changes. Master renders the song once through,
then the tail (Q-M11), held, with the verdict, A/B and the fix button.
**Record makes the song; Master makes the file.**

One thing mastering.md must take from here: by the on-air principle a
Master cannot silence the output, and today's bounce does (§2). The
render belongs in a second engine (§5.3 has one).

### 3.6 What Record does not write

Fader, pan and effect-knob moves. They are heard on the night; the
song holds the settings as they stand (there is no automation,
tasks.md Tier D).

## 4. Islands — a song is an island

Ruled: Q-S5–Q-S10, Q-S23–Q-S25. The owner: *"We need the island UX to
exist, though, it currently does not."*

### 4.1 The law

**A song is an island**: its own bar, its own zero, its own loops, its
own sequencer song. Twenty minutes on one island is one song (Q-S7);
*"I will intentionally move onto a new island if I want to denote a
new song."* There is no Keep press and nothing guesses where a song
ends.

Two islands share nothing but the output they sum into. No cycle spans
them and no bar is common to them.

### 4.2 New song, and the bed

The owner (Q-S5): *"it's important that I could start a new song with
a new Q and leave the old song's Q structure behind. To do this with a
smooth transition could involve letting one of the less rhythmic
tracks (though up to my discretion) loop on while I start the new
song, then make the old one fade out later (or have that fade be more
automatic, ideally)."*

**New song** lands on the current song's next bar line. There:

1. **The song closes.** Under Record its open step ends on that line.
2. **What is still sounding becomes the bed.** It loops on at its own
   length, on the old song's clock. You chose it by what you left
   playing. Everything else of the old song is silent and stays with
   it.
3. **The new island opens, empty, with no bar.** Your first take
   starts when you play and its length is the new bar — the first-take
   rule, unchanged.
4. **The bed fades as the new song takes hold** (Q-S6). It holds at
   full level while you play the first loop. From the moment that loop
   starts repeating, the bed fades and is gone four bars of the new
   song later. Hold its pad to keep it; press its pad to drop it
   sooner.

*Example.* Song A, bar 2.4 s. You strip it to one pad and press New
song. You play B's first loop, 3.1 s. The pad sounds under it, out of
time with it, at full level; when B's loop comes round the pad starts
down and is gone 12.4 s later.

**With nothing sounding** the same gesture is *clear and begin*: the
tails ring, the room is empty, and the next first take sets a new bar.

**One rule for every hand-over:** *the bed holds until the incoming
song has a bar, then fades over four of them.* A song that is already
finished has its bar at once (§4.4, §7.3).

### 4.3 The view

One song on screen, and a set strip (Q-S8):

```text
SET   [ A ]  →  [ B ]  →  [ C  ● on air ]          + New song
───────────────────────────────────────────────────────────
leaving   B · Pad   ▓▓▓▓▒▒░░    fading, 3 bars left
───────────────────────────────────────────────────────────
C    bar = 3.1 s

Drums   |████████|████████|████████|████████|
Bass    |██████▌                              ● recording

[ pad grid of C ]
```

- The screen is the song on air, exactly as a session looks today
  (session_view.md): its lanes, its ruler, its pad grid. Playing a
  song does not change.
- The **set strip** lists the project's songs in order, the one on air
  lit.
- A song that is **leaving** is one slim bar with its bed's pads on
  it; when it has faded it is only its chip.
- **Zooming into a song is entering its own world** (Q-S10): the
  fractal move, one level up from stepping into a group.

### 4.4 Going back

Pressing a song's chip (Q-S9): on the current song's next bar line its
sounding loops become the bed, and **the chosen song plays from its
top**, in its own tempo, as performed — build-up, drops and all. You
can play over it and flip its pads. It is the move the station makes
when it plays one of your songs.

### 4.5 A project holds its songs

Ruled, Q-S10: *"it's weird to not be able to open the project and see
the same setup I had when I was originally performing it. That
asymmetry makes no sense. … this is the fractal concept of celestrian,
projects within projects."*

- **The project is the set.** Opening it shows the evening as it was
  performed: the strip, every song, the hand-overs.
- **A song is a project inside it** — a folder with its own
  `session.json` and `audio/`. Copied out, it opens alone (projects.md
  Rule 1 holds for it).
- The outer `session.json` holds what belongs to the set and to no
  song: the order, and each hand-over (which loops were the bed, when
  it faded).
- A project made before islands is a set of one song.
- Nothing in the format stops a song from holding songs. The first
  build is two levels.

### 4.6 New song always means a new bar (ruled, Q-S23)

One gesture, one meaning. There is no "new song at the same bar".
*Strip down to the drums and build on them, in time* is staying on the
island, and by Q-S7 that is the same song. If the drums carry and the
tempo carries, nothing new has begun.

### 4.7 What the kernel must be given

Islands as first-class objects are tasks.md Tier D, and the law would
live in composition.md. Q10 already ruled the shape — an island is a
subtree with its own (Q, zero) on the one clock — and left the
transition undefined (*"potentially while the existing island is still
playing?"*). §4.2 is that transition, ruled. What the kernel must then
do:

- two islands may sound at once; only one is **played** (armed,
  padded, drawn);
- each has its own Q, zero, cycle and transport position on the one
  monotonic clock;
- a leaving island does nothing but loop its bed and fade;
- an island can be closed and re-entered from its top.

The bed is close to something the engine already has: a loop that no
longer fits Q drifts — plays as recorded, belongs to no cycle (§2).
Whether the hand-over is built from that or from true sibling islands
is the kernel pass's call. **That pass comes before Phase S3.**

### 4.8 Two songs at once: the sound, and the files

**Each song keeps its own Finish** (ruled, Q-S24). During a hand-over
A's bed goes through A's Finish and B through B's, and neither moves
the other: B does not duck because A's pad is still sounding. Above
both sits only a safety limiter, which does nothing except in a moment
when two songs are loud together. So **what you hear on air for a
song is what its master will sound like** (live it follows, in the
file it is held: master_bus.md §5). There is no processor for the
whole stream.

**A fades alone; B starts clean** (ruled, Q-S25). On air A's pad faded
under B's first loop. In the files:

- **A's song ends as you ended it.** It gains a last step — the bed
  alone, for as long as it sounded on air, fading where it faded — so
  Master's "once through, then the tail" (Q-M11) writes the strip-down,
  the pad carrying on by itself, its fade, then silence. That step is
  as long as the hand-over was, which need not be a whole number of
  A's bars (S10 permits it).
- **B's song opens with its first loop** and nothing under it.
- Played back to back the two files do not recreate the overlap, and
  the evening is not written as one continuous file.

## 5. The crate

Ruled: Q-S11, Q-S12.

### 5.1 A loop

**Every loop you commit is in the crate, without your doing anything**
(Q-S11). A **loop** is one committed performance **as it sounded in
its own song** (Q-S12): a clip, or a group recorded as one take — a
five-mic kit is one stereo loop — rendered for one period from its ↺
through its own rack and the racks of the groups it sits in, the
song's own bus excluded, with its effect tail folded back into its
head so that it loops.

- A guitar arrives with its amp and delay. Nothing depends on that
  plugin still being installed. The dry recording does not come along.
- Indexed: what each slot sounds like now (its active take or comp);
  note clips, through their instrument.
- **Not indexed:** a print — **nothing is ever stretched twice**; a
  one-shot.

### 5.2 What is known about a loop

| Fact | What it is | From |
|---|---|---|
| **length** | seconds; and its song's bar in seconds | the song |
| **pulse** | how it divides its length — in twos and fours, or in threes — and how much it swings | measured |
| **role** | drums, bass, chords or lead (§5.4) | the template, the name, else measured |
| **notes** | how much of each of the 12 notes it plays, and how far its tuning sits from concert pitch, in cents; a key NAME read from them (§5.5) | measured; the name correctable |
| **level** | its loudness, and its loudness against its own song's mix | measured |
| **brightness, density** | where its energy sits; how many attacks per bar | measured |
| **company** | the loops it was recorded with | the song |
| **marks** | *never*, and strikes (§5.6) | you, by ear |
| **scores** | what your thumbs have said (§7.5) | you, by ear |

### 5.3 Where the index lives

- **In each song's folder: `crate.json`** — that song's loops, their
  facts and your marks. It travels with the song.
- **Beside the projects: `Crate/`** — a cache: the union of every
  `crate.json`, and each loop's as-heard render. Delete it and nothing
  is lost but time. It is also what is published to the server (§9).
- **Nothing is copied into a library.** The crate points at songs
  where they are. Audio is written once more only when a loop is USED:
  its print lands in the song that uses it (§6.4), so that song still
  holds everything it needs (projects.md Rule 1).

The index is built by the **crate worker** — a headless engine in its
own process (the plugin scanner's precedent, vst3.md §4) that opens a
song from disk, renders each loop and measures it. It runs when a song
is closed or left, and on demand; never in the engine you are playing,
which a render would silence (§2). The same worker is where a Master
can render without stopping the stream (§3.5).

### 5.4 Role

One of **drums, bass, chords, lead**. From, in order: the track
template the track was made from (a new, additive `role` on a
template); the track's name (*kick, snare, hat, perc, kit* → drums;
*bass*; …); else measured — no pitch and sharp attacks is drums, one
low note at a time is bass, several notes at once is chords, the rest
is lead. Shown as a chip on the loop; one click corrects it. *(Not
put to the owner: nothing to hear until it is built. Was the first
half of Q-M18.)*

### 5.5 Notes, not key names

A key name is a guess about a whole song; a two-bar bass riff does not
have enough notes to say major from minor. So loops are matched **by
the notes they play**, and the key name is only how those notes are
shown.

- A song has notes too: everything pitched that sounds in it.
- A loop **fits in key** when some shift within reach (§6.3) puts its
  notes on the song's notes. The shift is not always a whole
  semitone: a session tuned 20 cents flat is brought up 20 cents.
- A riff in A minor pentatonic therefore fits a song in A minor and a
  song in C major with no shift at all.
- Drums have no notes and fit any key.

*(Not put to the owner; a recommendation. The correction is ruled:
§5.6.)*

### 5.6 Weeded by ear (ruled, Q-S11)

The detector will be wrong sometimes, and some loops are bad. Nothing
is fixed in a form.

- **✕ on a sounding layer** swaps it out on the next bar line and
  counts a **strike** against that loop in that company. Two strikes
  in pitched company and its notes are treated as unsure: it stays out
  of pitched slots until its key chip is confirmed.
- **Hold ✕: never.** The loop is not played again, anywhere.

## 6. The fit

Ruled: Q-S13.

### 6.1 Distance

A loop is a candidate for a song when three things are near enough:

- **Tempo.** Its length must land on 1, 2, 4, 8 or 16 bars of the
  song (or half a bar). The distance is how far it must be pulled to
  get there. *A loop 8.0 s long; the song's bar is 2.1 s; 4 bars are
  8.4 s: 5 % slower.* A loop 6.0 s long is 29 % from 8.4 s and 43 %
  from 4.2 s.
- **Notes.** The shift that puts its notes on the song's (§5.5).
- **Pulse.** Twos with twos, threes with threes; swing near enough.
  This one has no cure: a mismatch is not a candidate.

### 6.2 Two tools

| Tool | What it does | What you hear |
|---|---|---|
| **Tape speed** | plays the loop faster or slower; pitch moves with it — 6 % faster is one semitone up | nothing but the pitch: no artifacts at any amount |
| **Stretch and shift** | changes length and pitch separately | small pulls are clean; further out, attacks soften, cymbals and chords take on a shimmer, a shifted voice changes character |

- **Drums fit by tape speed alone.** 8 % slower is a kit tuned about
  1.4 semitones lower — a slightly bigger kit, and no smear on the
  cymbals.
- **Pitched loops use stretch and shift** — except when tempo and
  notes happen to want the same thing (6 % faster AND a semitone up):
  then tape speed does both for nothing, and such a fit ranks first.

### 6.3 Reach is a likelihood, not a wall (ruled, Q-S13)

The owner: *"Maybe average is (1) but allow for 'wide' with some lower
probability to allow for some strange combos?"*

| Distance | Chance of being drawn |
|---|---|
| within **8 %** and **2 semitones** | full |
| out to **15 %** and **4 semitones** | rare — about one draw in ten, to be tuned by ear |
| beyond | never |

The numbers are tuned on the owner's own loops when the fit is built.

### 6.4 The print

A fitted loop is **brought over once and saved as an ordinary loop of
the song** (Q-S13's scenario) — a **print** — labelled with where it
came from and what was done: *"Bass · 20260905-02 · +1 st · 4 %
slower"*. The label is information; playback never reads it. A take is
what it sounds like.

- Nothing stretches on the audio thread.
- A print behaves as every take does. If the song's bar later moves,
  it plays as it was printed (the drift clause, §2); **Fit again**
  prints a new one from the source.
- The source loop is never changed.

### 6.5 Stretch libraries and their licences

Celestrian is AGPL-3.0-only. Each licence below was read on the
project's own page on 2026-11-18. The compatibility column is my
reading, not legal advice.

| Library | Licence | In an AGPL-3.0-only program |
|---|---|---|
| Signalsmith Stretch | MIT | no conditions beyond the notice |
| Bungee | MPL-2.0 (a commercial "Pro" edition exists) | MPL-2.0 §1.12 names AGPL-3.0 as a Secondary License; its files stay MPL. Check that no file is marked incompatible |
| Rubber Band | GPL-2.0-or-later (commercial licence otherwise) | taken as GPLv3, which AGPLv3 §13 lets be combined; its files stay GPL and would close off any later relicensing (the Matchering reasoning, mastering.md §3) |
| SoundTouch | LGPL-2.1 | usable as a library; an older method *(its quality on chords is from memory)* |
| libkeyfinder | GPL-3.0-or-later | as Rubber Band |

Signalsmith's own page says its stretch *"sounds best for more modest
changes (between 0.75x and 1.5x)"* — wider than the reach here.

**Recommendation.** Tape speed needs only a resampler, which exists.
For stretch and shift, start with **Signalsmith Stretch** (no licence
follows the file) and judge it by ear on real loops at the edge of
reach; move to Rubber Band or Bungee only if ears reject it. **Write
the note and pulse measurements**; port no key detector (the Q-M13
reasoning). *(Not put to the owner: nothing to hear until it is
built.)*

## 7. Fill, and the station

Ruled: Q-S14, Q-S15, Q-S16, Q-S17.

### 7.1 Fill — the band arrives when called

An empty track wears a **Fill** button beside its ●. One press and a
loop from another song, brought to this song's bar and notes, enters
on the next bar line. Press again and another takes its place. ✕ takes
it away (§5.6).

- **Fill only** (Q-S17). Nothing joins by itself; every entrance is
  your gesture and part of the performance.
- A track with a role is filled for that role. A track with none is
  filled with what the song lacks: drums, then bass, then chords, then
  lead.
- Until something pitched is in the song, only drums can be dealt.
  The song's key chip shows the reading of its notes; one click
  corrects it.
- **The lock aids, never blocks.** If nothing is within reach, the
  track stays empty and says why — *"no drums within reach: the
  nearest is 19 % away"*.
- **Nothing is dealt or swapped while you are recording**: a print
  arrives as an import, which a live take refuses (§2). A press made
  under a live take lands on the first bar line after it commits.
- Under Record a Fill opens a step, as a take does (§3.1).
- What you play feeds the crate; the prints do not (§5.1).

### 7.2 A shape is a song with the loops taken out

A **shape** is the tracks of one of your songs, by role, and its
steps: *step 1 drums; step 2 drums and bass; step 3 everything; step 4
no drums; …*. Every song you perform is a shape, with nothing to save
or name. One shape is built in — *build, full, break, full, out* — so
the station can play before you have performed anything under Record.

### 7.3 The station (ruled, Q-S14)

**The station plays songs**, each with a beginning and an end:

- **yours, exactly as performed**; and
- **new ones**: the shape of one of your songs, refilled from the
  crate — drums from one night, bass and chords from another.

Each is an island, with its own bar. A refilled song is an ordinary
song over ordinary loops: the pad grid shows it, a chip plays it
again, Master masters it. Not one endless groove, not a jukebox only,
not new combinations only.

**It hands over as you do** (§4.2). At a song's end the station leaves
the least rhythmic layer still sounding as the bed — the lowest
density (§5.2) — and the bed fades over the next song's first four
bars.

**Taking the air.** You press **Station**; on your next bar line what
you left sounding becomes the bed and the station's first song begins.
You come back in one of two ways:

- **play into its song**: your take lands in its tempo; the song is
  now partly yours, it is saved in the project, and the station stops
  choosing until you press Station again;
- **New song**: the station's layers become the bed (§4.2).

**What keeps a refilled song coherent:** one bar and one set of notes;
one loop per role at a time; the shape's steps decide what enters
when; pulse matches (§6.1); every print sits as loud against the band
as it sat in its own song's mix (§5.2).

### 7.4 Thumbs, not dials (ruled, Q-S15)

The owner: *"I just want to give thumbs up or thumbs down to a 'song'.
The model should somehow learn based on that feedback."* The station
has no dial — not Energy, not Familiarity. How full, how strange, how
long, and how much of it is your own songs are all learned.

- **👍** on a station song: it becomes a real song of the project,
  its prints saved. On a song of your own: it is a keeper — listed
  first for Master.
- **👎**: the station hands over on the next bar line, and it counts.
- A station song with no thumb is remembered by its chip — which
  loops, which fits, a few hundred bytes — and can be played again
  exactly, or thumbed, later.

*(What each thumb does on air is not put to the owner; recommended.)*

### 7.5 What the learning is (ruled, Q-S16)

**It keeps score.** No training step. Each thumb moves a score on
everything that song was made of:

- each loop; each pairing of two loops; the shape;
- how full it was (layers), how strange (its furthest pull, §6.3), how
  long, how fast;
- whether it was one of yours or refilled.

The station draws in proportion to the scores and **always leaves a
small chance for the untried** — the rare wide reach of §6.3 is the
same idea. It works from the first thumb. It can say in plain words
what it has learned (*"you turn down songs above five layers"*), any
score can be reset, nothing leaves the machine, and **the same seed
with the same thumbs plays the same station.**

**The ground for a trained net, laid now** — the owner: *"ensure that
we build the infrastructure for the trained neural net once we have
enough data later."* For scale, an evening gives perhaps twenty
thumbs and a year a thousand, which is why counting comes first.

- **The thumbs log.** One appended record per thumb: the song's whole
  make-up (shape, steps, every loop with its fit and level, the seed),
  the facts of every loop as measured that day with the version of the
  measurement, the thumb, the time, and where it was heard. Enough to
  rebuild the song and render its audio again, offline, years later.
- **One door.** The picker asks one question — *how good is this
  candidate song?* — and counting answers it today. A model can later
  stand behind the same door, or beside the counts.
- Nothing else is built for the net until the log is long enough to
  be worth it.

### 7.6 The seed

A choice is a draw from the seed and a counter — the hash the radio
already uses — over the candidates in a fixed order, weighted by the
scores. The crate and the scores grow, so a seed alone is only as
fixed as they are. What is fixed for good is what was PLAYED: every
song the station airs leaves its chip in the set (§7.4).

## 8. The radio inside a song

Ruled: Q-S18. Scenarios.md's open item 1, and Q-M19.

A song whose sections are joined by arrows with chances has no period.
Today it is unrolled to 256 visits and the whole unroll is the frame.

- **You see the section that is playing.** The lanes show that step's
  span and its gates, as a step audition does; the cursor sweeps it;
  at the seam the picture is the next step. The pad grid lights the
  step in the graph. A clock counts from the start of the run.
- **The engine stays as built**: 256 visits, then the same run again —
  about an hour and a half of 20-second sections. Re-roll for
  another.
- **"Render a radio" is Record.** With Record on, what the radio plays
  is written down as plain steps, in order. When Record is switched
  off the stack's song is that plain run — a stack keeps one song
  (Q-S4), so the arrows are gone and undo brings them back — and
  Master renders it like any song.
- When the station plays such a song it has no end to play to: it
  hands over on a section boundary once the song has run as long as
  your songs usually do (§7.5).

## 9. The station on celestrian.com

Ruled: Q-S20, Q-S21. The owner: *"I also want to deploy a website that
is always just doing station mode using my growing library of
material. I already own the celestrian.com domain, we will want that
to be both the landing page for the DAW with per-platform prebuilt
binaries for download and also instructions on how to clone/build from
source yourself if you prefer. It should also have the radio/station
running at the top in a little gizmo that can be paused, etc."*

### 9.1 The page

- The landing page for the DAW.
- Prebuilt binaries per platform (the packaging scripts exist; the
  signed builds are still open: tasks.md B8).
- How to clone and build from source.
- **The radio, at the top**: a small player — play, pause, what is on
  air.

The page and the downloads need nothing else in this doc and can go
up at any time.

### 9.2 Truly live, from a server (ruled, Q-S21)

*"I was imagining 'truly live from a server' but can't we deploy this
to Google cloud and have it run there? I don't think it needs that
much compute? I think we could have my celestrian (possibly opening
up to others, but starting just me) upload new loops to the server at
some cadence / on-demand?"*

**A headless Celestrian on Google Cloud composes the station day and
night**, and everyone who presses play hears the same broadcast.

- **What it is given: the published crate** — each loop's as-heard
  render and its facts, your songs as shapes with their loops, the
  scores and the *never* marks. Your Celestrian uploads what is new,
  at a cadence or on demand. Nothing that was not uploaded can air.
- **It needs no plugin and no project.** Loops are stored as they
  sounded (Q-S12), so the server plays finished audio, fits it, gates
  it and runs Finish. This is what makes a small server enough.
- **The compute is small**: a handful of stereo loops summed, one
  Finish, a fit now and then. A fraction of one core — *to be
  measured; the instance and its price are to be checked at build, not
  looked up here.* What grows with success is bandwidth, not
  composition: about 58 MB per listener-hour at 128 kbit/s.

### 9.3 What must exist first

- **The engine on Linux**, headless (tasks.md Tier D).
- **The station** (§7.3) running with no device, clocked by the wall.
- **An encoder outside the engine** — a separate process fed raw
  audio — so that no codec is linked into Celestrian and no codec's
  licence follows it. Which codec, and which browsers play it, is to
  be checked at build.
- **Delivery** as short files behind a cache, so listeners never
  connect to the machine that composes. *(Recommended; not put.)*
- **The source of the running build, offered on the page.** Listeners
  interact with Celestrian over a network, which is what AGPL-3.0 §13
  is about. The page already links the source; if the server runs a
  modified build, that build's source is what must be offered.

### 9.4 Open

- **Q-S22 — your live set on the site.** *At 9 pm someone is listening
  to the station and you start playing at home.* Recommendation: the
  station hands over to you and takes the air again when you stop.
  **Ruled: decide later** (2026-11-19). Nothing here would be undone
  either way.
- **Thumbs on the site.** Yours come from your Celestrian and travel
  with the scores. Listeners' thumbs need accounts and a defence
  against abuse: not designed.
- **Other people's loops.** *"Possibly opening up to others, but
  starting just me."* Rights, identity and moderation: not designed.

## 10. How it sits on the engine

**Nothing new runs on the audio thread for Record, Fill or the
station.** They author on the message thread; the engine plays what it
is given. Islands are the exception (§4.7).

| Piece | Stands on | New |
|---|---|---|
| A pad landing on the bar line | a sequence is a program in time: the live step is ended ON the next bar line by a `setSequence` published before it | the live column; the open-ended last step |
| A take opening a step | S19: the take's edit carries the sequence that swaps in with it | "on from this step", not "in this step only" |
| Record over a radio | the program's visits | writing them as plain steps |
| The radio's frame | the step audition's derived window | the transport's position within a visit |
| Islands | the hand-off and the drift clause (§2) | **the kernel pass** (§4.7); songs inside a project; the set strip |
| The crate worker | `CelestrianHeadless`; a node's bounce from its ↺ | folding the tail; the measurements; `crate.json` |
| The fit | import's resampler; a take | the stretcher (§6.5); printing a loop so that it still loops |
| Fill | insert; import-as-take | the picker |
| The station | songs; islands; Fill | shapes read from songs; `role` on templates; scores; the thumbs log |
| The server | the headless engine | Linux; publishing; the wall clock; the encoder beside it |

**Walls the build will meet:**

- **64 steps** (`kMaxSteps`: a gate row is a 64-bit mask). A long
  performance with a change every few bars passes it. Raising it is
  part of Phase S1.
- **A sequence edit is refused under a live take** (S26). Under Record
  a pad pressed while a take is being recorded must still land on its
  bar line, so Record's own writes need a way through that gate, or
  the pad waits for the commit. To be settled in S1 against the reason
  the gate exists.
- **A song under Record has no end yet**, so its stack has no period
  until Record is switched off — the radio's situation (§8).
- **The bounce silences the output** (§2): every render in this doc
  runs in the worker.

## 11. Phases

Ruled, Q-S20: **Record → islands → Fill → station.** Each ships alone.
Mastering (mastering.md M1–M3) is built separately and meets this at
"Master renders a song".

| Phase | What | You can then | Needs |
|---|---|---|---|
| **S1** | Sequencer Record: the live column; pads land on the bar line; a take opens a step; a play-once part; more than 64 steps | perform a song and have it written | — |
| **S2** | The radio's frame is the section playing; Record over a radio | watch a radio song, and write one down | S1 |
| **S3** | Islands: New song, the bed and its fade, the set strip, chips, songs inside a project | play a set of several songs at several tempos | the kernel pass (§4.7) |
| **S4** | The crate worker and index (length, pulse, role, level); **Fill for drums**, by tape speed; ✕ and Never | call a drummer from another song, in time | — |
| **S5** | Notes and the key chip; the stretcher; Fill for bass, chords and leads; the rare wide reach | call the rest of the band, in key | S4 |
| **S6** | The station takes the air: shapes, refilled songs, thumbs, scores, the thumbs log | rest your hands | S3, S5 |
| **S7** | The server: Linux, publishing, the broadcast; the radio on celestrian.com | leave it on, for everyone | S6 |

The landing page and downloads (§9.1) are outside this order.

## 12. Limits, and what is not designed

- **Knob moves are not in a song** (§3.6).
- **One bar per song.** Tempo changes between songs, not inside one.
- **The station does not listen.** It does not thin out when you play
  busily, nor follow a chord change. It reads a song's bar and notes
  when it deals.
- **No odd lengths yet.** A 3-bar or 5-bar loop is dealt only into a
  song whose loops share that length.
- **A set is two levels**: a project and its songs.
- **An album** — several songs mastered against one profile with their
  relative levels kept — belongs to mastering.md and is not ruled.
- **Sharing a crate** between people or machines, beyond publishing
  your own to your own server.

## 13. Rulings (Q-S1–Q-S25)

Each question was put as a situation, with what would be heard or seen
under each answer. Mastering.md's parked questions are answered here:
Q-M14 → Q-S1; Q-M15 → Q-S7; Q-M16 and Q-M17 → Q-S13; Q-M18 → Q-S11
and §5.4; Q-M19 → Q-S18.

| # | Question, as a scenario | Recommendation | Ruling |
|---|---|---|---|
| Q-S1 | What is a keep? *You build a groove from nothing for five minutes, play with it, and press Keep at 9:30.* | **A song, written from what you did** — each loop entering where you played it in, first pass included, every mute where you made it — not a tape of the output, which holds no first pass and nothing played live (Q20). | **A song — performed ON the sequencer** (2026-11-18). The owner: *"it's ok if I have to play via the sequencer to get this behavior to work properly. Instead of just 'muting the drum track' I should be using the sequencer to deactivate the drums. I think a lot of the stuff you are describing should go into more sophisticated features in the sequencer, like a 'record' option that keeps a history of my sequencing as I build a song. Basically I would build up my sequence of loops and then start live sequencing which should build to a static sequenced state in the sequencer that was captured from my sequencing 'performance'. Performing and building the song should be one-and-the-same, that's sort of the whole point of all this."* Capture is a RECORD mode of the sequencer (§3). No tape, and no log of track mutes. |
| Q-S2 | When does a pad press land? *Record is on; drums, bass and guitar loop; a bar is 2.4 s and the guitar is 8 bars. Halfway through bar 3 you press the drums' pad.* | **At the next bar line**, as an arm does. | **At the next bar line** (2026-11-18). Not the phrase top, not the press itself, and no setting. |
| Q-S3 | Is the build-up part of the song? *Record is on in an empty room; you record drums, bass at 0:19, guitar at 0:58, then press pads.* | **Yes**: a take recorded under Record opens a step; its first pass is in the song. | **The build-up, as played** (2026-11-18). |
| Q-S4 | A second try. *You perform the arrangement, four minutes, and fumble the ending. You press Record and perform it again.* | **Each performance kept beside the last**, like takes of a slot. | **Neither kept nor redone: fix it on the sequencer** (2026-11-18). The owner: *"I would just fix it directly via the sequencer, not by redoing the entire song. Imagine I am doing a live stream while playing at all times, ideally the whole performance including my usage of the tool is musical. I would like to avoid expensive operations like 'redo the whole performance' where possible."* A stack keeps one song. This is the on-air principle (§1). |
| Q-S5 | From one song to the next, on air. *You have just performed an eight-minute song and want the next without dead air.* | **Strip down and build on**, and **the station takes the air**. | **Three ways, and islands** (2026-11-18): strip down and build on; the station takes the air; clear and begin. Not a second deck in headphones. The owner: *"I had envisioned this idea of 'islands' - I think it's important that I could start a new song with a new Q and leave the old song's Q structure behind. To do this with a smooth transition could involve letting one of the less rhythmic tracks (though up to my discretion) loop on while I start the new song, then make the old one fade out later (or have that fade be more automatic, ideally). I think exploring this space is important."* |
| Q-S6 | When does the old song go? *A's bar is 2.4 s. You strip it to one pad, press New song, and play B's first loop, 3.1 s. A's pad still sounds, out of time with B.* | **It fades as B takes hold**: from the moment B's first loop starts repeating, gone four bars of B later; hold its pad to keep it, press it to drop it sooner. | **As recommended** (2026-11-18). |
| Q-S7 | How does a set become songs? *Record on for a twenty-minute set at one tempo; minutes 0–8 one song, then stripped to the drums and a second built over them.* | **A Keep press as a song ends.** | **A song is an island** (2026-11-18). The owner: *"I am not sure I agree with the framing. I think if I do a 20 minute performance and I never move onto a new island, it's a single song. I guess that's essentially option 1 - I will intentionally move onto a new island if I want to denote a new song. We need the island UX to exist, though, it currently does not."* No Keep press; nothing guesses. |
| Q-S8 | The island view. *Forty minutes into a stream; A and B are done; you pressed New song eight seconds ago and are recording C's first bass loop while B's pad fades.* | **One song on screen, as a session looks today, under a set strip**; the leaving song is one slim bar. | **As recommended** (2026-11-18), the picture in §4.3. Not boxes on a canvas, not songs stacked down the page. |
| Q-S9 | Going back. *C is on air; you press A's chip.* | **A plays from its top**, in its own tempo, as performed; C's sounding loops become the bed. | **As recommended** (2026-11-18). |
| Q-S10 | Where the songs live. *Tonight's stream had six songs. Tomorrow you open the project menu.* | **Six dated projects and a set** that remembers their order. | **One project holding the songs — projects within projects** (2026-11-18). The owner: *"My thinking is closer to two - 'one project holding six songs' - it would be kind of cool to see something like (1) but it's weird to not be able to open the project and see the same setup I had when I was originally performing it. That asymmetry makes no sense. I could see being able to zoom into a song and the UX makes it feel like its own world - this is the fractal concept of celestrian, projects within projects."* |
| Q-S11 | What is in the crate, and who keeps it clean? *Seventy sessions, some of them false starts, a few with an out-of-tune bass.* | **Everything, automatically; weeded by ear.** | **As recommended** (2026-11-19): one press swaps a bad layer on the next bar line and counts against it; a held press bans it. Not "only starred songs", not "added by hand". |
| Q-S12 | How does a borrowed loop sound? *A guitar recorded through an amp plugin and a delay; a five-mic kit, balanced and aligned.* | **As it sounded in its own session**, effects printed, the kit one stereo loop. | **As recommended** (2026-11-19). Not dry, and the dry recordings do not come along. |
| Q-S13 | How far may a loop be pulled? *Your bar is 2.40 s; a drum loop from a session 8 % faster; a bass line two semitones low. Each is brought over once and saved as an ordinary loop.* | **8 % and 2 semitones; drums by tape speed**; further is not offered. | **Mostly that, sometimes wide** (2026-11-19). The owner: *"I am torn between 'wide' and your first recommended choice. Maybe average is (1) but allow for 'wide' with some lower probability to allow for some strange combos?"* The table in §6.3. That a pulled loop is saved once as plain audio was part of the scenario and stands (was Q-M16). |
| Q-S14 | What does the station play? *It takes the air for half an hour while you rest your hands.* | **Songs — yours as performed, and shapes of yours refilled — mixed by one dial, Familiarity.** | **As recommended** (2026-11-19) — and Q-S15 then took the dial away: the mix is learned. |
| Q-S15 | Which dials? *You leave the station on while you cook and it is not quite right.* | **Energy, and at most one more.** | **No dials: thumbs** (2026-11-19). The owner: *"I kind of want to embrace the simplicity and traditional models of 'training'. I just want to give thumbs up or thumbs down to a 'song'. The model should somehow learn based on that feedback. I don't know what that looks like - an actual trained neural net or I invoke you, an AI model, to periodically review the data?"* |
| Q-S16 | What is the learning? *An evening gives perhaps twenty thumbs, a year a thousand.* | **It keeps score.** No net: with a thousand ratings it would learn noise. No AI review: it reads numbers, it does not hear the music. | **Scores now; the ground laid for a trained net later** (2026-11-19). The owner: *"Let's do (1) but ensure that we build the infrastructure for the trained neural net once we have enough data later."* §7.5. |
| Q-S17 | How does the band arrive? *You start a song alone: one guitar loop, bar 2.4 s.* | **Fill on each empty track; a Band switch makes it automatic.** | **Fill only** (2026-11-19). No Band switch. |
| Q-S18 | The radio's cycle (scenarios.md open item 1). *A song of four sections joined by arrows with chances has played for ten minutes.* | **You see the section that is playing**; the 256-visit run repeats as built; Record writes down what it plays, and Master renders that. | **As recommended** (2026-11-19). Not an endless run, not one long ruler. |
| Q-S19 | Playing that is not a loop. *On stream you play a one-minute solo over a song.* | **In the song only if you recorded it**, on a track set to play once. | **As recommended** (2026-11-19). Nothing records your inputs unasked. |
| Q-S20 | The order. | **Record → islands → Fill (drums) → Fill (pitched) → station.** | **As recommended — and the station gets a second home** (2026-11-19): the website, quoted in §9. |
| Q-S21 | The station on celestrian.com. *Two people open the site at the same moment and press play.* | **One broadcast from songs rendered ahead of time**, no engine on a server. | **Truly live from a server, on Google Cloud** (2026-11-19), quoted in §9.2: his Celestrian uploads loops at a cadence or on demand; just him to start. |
| Q-S22 | Your live set on the site. *At 9 pm someone is listening to the station and you start playing at home.* | **The station hands over to you**, and takes the air again when you stop. | **Decide later** (2026-11-19). |

| Q-S23 | A new song at the same tempo. *A's bar is 2.4 s; you strip it to the drums and want what comes next to be its own song, built on them, in time.* | **A second form, New song at the same bar**: the new song keeps the bar and the drums are copied into it; nothing fades. | **Not needed** (2026-11-19). If the drums carry and the tempo carries it is the same song. New song always means a new bar: one gesture, one meaning (§4.6). |
| Q-S24 | The master processor during a hand-over. *A's pad fades under B's first loop for twelve seconds; each song has its own Finish.* | **Each song keeps its own**; above both only a safety limiter. What you hear on air for a song is what its master will sound like. | **As recommended** (2026-11-19). Not one processor for the whole stream, and not both (§4.8). |
| Q-S25 | The files of two songs that overlapped. *Next morning you master A and B as two tracks.* | **A's file ends with its pad fading alone; B's starts clean.** | **As recommended** (2026-11-19). B does not carry A's pad, A does not stop at the press, and the evening is not also written as one continuous file (§4.8). |

**Taken as recommended, not put** (say so if any should be otherwise):
what plays when Record is switched off, and Record carrying on from
the song's end (§3.2); where role comes from (§5.4); matching by
notes (§5.5); the stretch library (§6.5); what each thumb does on air
(§7.4); delivery from the server as cached files (§9.3).

## 14. Appendix — alternatives considered and rejected

Kept so they are not re-proposed. Each was in the first sketch
(mastering.md §6 as it stood on 2026-11-18), in this doc's first
draft, or among the answers offered.

**A tape of the master output, cut by a Keep press** (the sketch).
**Rejected** (Q-S1). Monitoring is off by default (Q20), so the output
holds no loop's first pass and nothing played live; its level rides;
it has no stems for Master to name or fix. The owner put capture in
the sequencer instead.

**A log of every gesture, and a Keep that writes a song from it into
its own project** (this doc's first draft). **Rejected** (Q-S1, Q-S7).
It gathered the song from track mutes and saved it apart from the
session. The owner: the pads are the performance, and the song belongs
where it was performed.

**A Keep press to close a song; Celestrian guessing where songs end.**
**Rejected** (Q-S7). A song is an island; moving on is the only mark.

**Keeping every performance of a song, like takes; punching in from a
step.** **Rejected** (Q-S4): *"I would just fix it directly via the
sequencer."*

**A pad landing at the phrase top, at the press, or by a setting.**
**Rejected** (Q-S2) for the bar line.

**A second deck in headphones** — building the next song off air.
**Rejected** (Q-S5): building is the performance.

**Songs as boxes on a canvas; songs stacked down one page.**
**Rejected** (Q-S8) for one song on screen under a set strip.

**A chip that brings a song back as you left it, or opens a new song
from its loops.** **Rejected** (Q-S9): a chip plays the song from its
top.

**New song at the same bar** — the new island inheriting the old one's
bar, with what still sounds either copied into it or fading in time
(design.md §10's "Inherit"). **Rejected** (Q-S23): if the tempo
carries it is the same song.

**One Finish for the whole stream, alone or on top of each song's
own.** **Rejected** (Q-S24): what is heard on air must be what a
song's master sounds like.

**Both files carrying the overlap; A's file stopping at the press; the
evening also written as one continuous file.** **Rejected** (Q-S25).

**Each song its own dated project, with a set file beside them; only
starred songs saved.** **Rejected** (Q-S10): the project must open as
it was performed.

**A crate of starred songs only, or of loops added by hand.**
**Rejected** (Q-S11).

**Borrowed loops arriving dry**, or as heard with the dry recordings
alongside. **Rejected** (Q-S12).

**The fit as a live effect on the track** (Q-M16's other half, and
tasks.md's "rate term on `TimeMap`" for this purpose). **Not chosen**:
a pulled loop is saved once as plain audio (Q-S13). Warp as a kernel
feature stays in tasks.md Tier D on its own merits.

**A hard wall at 8 % and 2 semitones; a tight 4 % and 1; a wide 15 %
and 4 for everything; a Reach dial.** **Rejected** (Q-S13) for a
likelihood that falls with distance.

**One endless groove; a jukebox only; new combinations only.**
**Rejected** (Q-S14).

**Dials** — Energy, Variety, Familiarity, Strangeness, Song length,
Mood. **Rejected** (Q-S15) for thumbs.

**A trained net now; an AI model reviewing the thumbs.** **Not now**
(Q-S16). The data is the obstacle, as it was for a mastering model
(Q-M3). The log is kept so a net can be tried when there is enough.

**A Band switch** — players joining by themselves. **Rejected**
(Q-S17).

**An always-rolling record of the inputs**, so that an unrecorded solo
could be added afterwards. **Rejected** (Q-S19).

**A radio that never repeats; the whole unrolled run as one ruler.**
**Rejected** (Q-S18).

**A web radio of songs rendered ahead of time, as one shared broadcast
or one per visitor.** **Rejected** (Q-S21) for an engine composing
live on a server.

**A "recipe" step that names roles and is filled by the seed** (the
sketch). **Dissolved**: a refilled song is an ordinary song whose
tracks were filled before it began (§7.3), so no new kind of step
exists.

**Matching by key name.** **Not chosen** (§5.5): short loops do not
hold enough notes to name a key; matching the notes themselves needs
no name.
