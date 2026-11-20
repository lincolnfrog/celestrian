# Pocket — the best loop out of a long drum take

> Status: **design, ruled with the owner 2026-11-19. Nothing here is
> built.** "Pocket" is a working name (Q-P8). §12 records each question,
> the recommendation and the ruling; a section whose question is ruled
> states law, and one that is not says so and carries a recommendation.
> **Every number in §3.8 is a starting value.** Phase P0 exists to tune
> them by ear on real takes, and nothing here promises how good a pick
> sounds before that.
>
> The brief (owner, 2026-11-19): a drum tool that *"automatically
> selects the best loop from a drum performance. The criteria for the
> best loop are sections that align with the beat and have similar feel
> and also have it select a loop point that is smooth without pops or an
> awkward timing transition."* Two cases: a long take over an existing Q
> — *"It figures out that 57-60Q are the best section but then also
> includes 71Q to make it a total of 4Qs"* — and a first take with no Q
> — *"select the best ~4-16 bar section to loop."* And the worry: *"I
> don't know how you will know if I am playing in 4/4 or 3/4 or 7/4."*
>
> Companions: time_maps.md §4–§5 (segments, the seam theorem,
> anchoring), kernel.md §2 (the seam fade), engine_lcm_guard.md,
> design_language.md Q13 / Q21 / Q22, composition.md §5, takes.md,
> mic_align.md (the precedent: a group tool that measures a take),
> loop_selection.md §9 and §15, station.md §1 and §5.2, tasks.md Tier F.

**Contents**

0. [In one sentence](#0-in-one-sentence)
1. [What you hear](#1-what-you-hear)
2. [The model](#2-the-model-a-pick-is-a-loop-region)
3. [The measurement, with Q](#3-the-measurement-with-q)
4. [Without Q](#4-without-q-a-first-take)
5. [What you see and press](#5-what-you-see-and-press)
6. [On air](#6-on-air)
7. [How it sits on the engine](#7-how-it-sits-on-the-engine)
8. [One measurement, two readers](#8-one-measurement-two-readers)
9. [Phases](#9-phases)
10. [What will pin it](#10-what-will-pin-it)
11. [Limits, and what is not designed](#11-limits-and-what-is-not-designed)
12. [Rulings (Q-P1–Q-P4), and what is open](#12-rulings-q-p1q-p4-and-what-is-open)
13. [Appendix — alternatives considered and rejected](#13-appendix--alternatives-considered-and-rejected)

---

## 0. In one sentence

Pocket is a switch on a drum group (or a single track): when a long
take lands, it listens to the take, finds the stretch you played best,
and sets it as the group's **loop region** — an ordinary region, made of
up to eight pieces of the take, that you can drag, switch off or undo.
The whole take is kept, nothing about Q moves when Q exists, and the
only new thing in the engine is the listening.

### Vocabulary

| Word | Meaning |
|---|---|
| **cell** | one Q of a take: cell k is the take's positions `[kQ, (k+1)Q)`, counted from 0 |
| **hit** | one attack in the take, with the moment its attack starts |
| **pattern** | how many cells your playing takes to come round (§3.3) |
| **groove** | the stretches of a take that play the same pattern |
| **odd cell** | a cell that breaks its pattern: a fill, a flub, a break |
| **lean** | how far a cell sits ahead of or behind its groove's usual place, in ms (+ is behind) |
| **scatter** | how unevenly a cell's hits sit once its lean is taken out, in ms |
| **seam** | a place where the loop jumps in the take: a splice between two pieces, and the wrap |
| **lead** | how far before the Q line a seam is cut |
| **candidate** | one loop Pocket could set; the **pick** is the one it sets |
| **verdict** | the status line's sentence about the pick |

"Bar" in the owner's words is Q here (station.md §1: a bar is whatever
the first loop of a song was).

---

## 1. What you hear

Both examples at 48 kHz.

### 1.1 A long take over an existing Q

A short loop has set Q = 2 s = **96 000 samples**. The kit is a group of
five mics with Pocket lit and Length 4. You press ●, play for five and a
half minutes, and press ● again. The take ends on the next Q line
(recording.md): **168Q = 16 128 000 samples**, cells 0–167.

Pocket finds one groove through most of the take. Cells 57, 58 and 59
are its tightest run. Cell 60 opens with a rushed kick. Cell 71 is the
same bar played clean, and it follows 59 the way 60 should have. The
pick is **57, 58, 59, 71** — the owner's own example, read as the
stretch from 57Q to 60Q plus the cell at 71Q.

| piece | from (samples) | to (samples) | length | holds |
|---|---|---|---|---|
| 1 | 5 471 568 | 5 759 712 | 288 144 | cells 57–59: cut 432 (9 ms) before the 57Q line, 288 (6 ms) before the 60Q line |
| 2 | 6 815 712 | 6 911 568 | 95 856 | cell 71: cut 288 before the 71Q line, 432 before the 72Q line |
| | | | **384 000 = 4Q** | |

- **The splice** (59 → 71) skips 6 815 712 − 5 759 712 = 1 056 000
  samples = 11Q. **The wrap** (71 → 57) goes back 1 440 000 = 15Q. Both
  are whole Qs, so the downbeats never hiccup (the seam theorem,
  time_maps.md §4).
- Each seam is cut a few ms **before** its Q line, in the gap before the
  downbeat, by the same amount on both sides (§3.6). The pieces are
  therefore not whole Qs each; their sum is.
- The pick's lowest piece sounds where it was played (the anchoring
  law, time_maps.md §5): cell 57 lands on the same Q lines it was
  played over, and the rest follow.

The status line: `Pocket: 57–59 + 71 of 168 · 4Q · ±6 ms · seams
clean`. ⌘Z gives the whole 168Q take back, looping; ⌘Z again removes
the take. The region's own switch plays the whole take and the pick in
turn, as any region's does.

### 1.2 A first take, no Q

The kit is the first thing in the song. You play for three minutes
(8 640 000 samples) and press ●. There is no Q, so the take ends at the
press. Pocket is lit, Length 4.

| what Pocket finds | value |
|---|---|
| the pattern comes round every | about 2.10 s (2.14 s early in the take, 2.07 s late) |
| the first hit — taken as the one | 0.412 s |
| bars followed from it | 85 |
| the pick | bars 41–44: the steadiest tight stretch of its groove |
| its length, measured from the playing (§4.4) | 8.412 s = 403 776 samples |
| bar 41's downbeat | 86.250 s = sample 4 140 000 |
| the region, cut 7 ms (336 samples) ahead of it | `[4 139 664, 4 543 440)` |

It lands as the first-take trim (Q13, design_language.md): the region
re-establishes the song's Q and zero.

| | Q | the loop |
|---|---|---|
| as the engine stands | 403 776 samples (8.4 s) | 1Q |
| with Q as a subdivision (tasks.md Tier F, Phase P3) | 100 944 samples (2.1 s) | 4Q |

The second row is what this example needs (Q-P6).

---

## 2. The model: a pick is a loop region

### 2.1 The fact

```text
node += {
  pocket : { auto   : bool — pick by itself when a long take lands
             length : whole Qs — 1, 2, 4, 8 or 16; default 4 }
}
```

On any node: a group, or a single track (I5). Stored, published, saved
with the session (additive; absent = off), and carried by track
templates, as a kit's mic alignment is (mic_align.md §6) — a drum
template with the chip lit picks in every session built from it.

### 2.2 The pick

**A pick is one map edit**, committed through the path every region
takes: `setSegments` / `setLoopPoints` → `AudioEngine::commitMap`
(`src/engine/map_edits.cc`). So every law of a region holds without a
new line of timing code:

- the period is judged by the coherence guard (engine_lcm_guard.md);
- the content sounds at its performed place (the anchoring law), and a
  pick that lands while the group plays keeps the beat (the continuity
  re-anchor, time_maps.md §5);
- it is one undo step, switched off and on by the region's own switch,
  and edited afterwards by the region's own handles (loop_selection.md
  §15) — a drag snaps by whole Q and keeps the leads Pocket set (§9
  there);
- on a first take it is the definer's re-trim (Q13).

**Nothing marks a region as picked.** A take is what it sounds like
(owner, 2026-10-22), and so is a region: the strip (§5) shows which
candidate is playing by comparing the stored region with the
candidates. A region dragged by hand matches none, and nothing else
knows the difference.

### 2.3 When it runs

**By itself**, when all of these hold:

1. the node's `pocket.auto` is on;
2. a FIRST take settles (`AudioEngine::reconcileTakes`) whose clips are
   every committed clip beneath the node, as one take — the shape the
   definer law and mic alignment already read (`isOneTakeStack`,
   `src/engine/definer.cc`), or a single clip;
3. the take holds at least Length + 2 cells (with Q), or that many bars
   (without);
4. no region is stored on the node.

A new take of a slot (takes.md §2) is one period by law and is never
picked from. A graft is one pass of the group's loop, the same.

**By hand**, from the chip's menu (§5): the same pick on any committed
node of that shape, at any time — a take recorded before the chip was
lit, or an imported drum file (import.md), which is a take like any
other.

### 2.4 What a pick leaves untouched

| fact | after a pick | consequence |
|---|---|---|
| the take | whole, on disk and in memory | every other candidate is still there; ⌘Z and the region switch give all of it back |
| origins | with Q, moved by whole Qs if at all (the continuity re-anchor, time_maps.md §5): fixed when the pick does not hold what is sounding — a first landing, where the whole take has only just begun again — and the least whole-Q move when it does (an Another over the loop that is playing). Without Q, re-anchored by the Q13 law | nothing re-times; the drums stay on the Q lines you played them to |
| Q and the zero | unchanged with Q; set by the pick without Q (Q13) | Q coherence is never in question |
| `retime`, `align`, `polarity` | unchanged | "Timing as played" still reads the kit's groove; a constant lean is reported, never corrected (§3.7) |
| takes, comp | unchanged | a pick is not a comp: a comp chooses between takes at one place, a pick moves cells in time |

---

## 3. The measurement, with Q

### 3.1 What is listened to

The node as it plays before any rack: its tracks summed with their
gains, and with their mic alignment and polarity unless the group's
align bypass is on. One mono signal. A reverb or delay on the rack
would smear every attack, so the rack is left out.

### 3.2 Hits

The signal is split in three bands — low, mid and high: roughly kick,
snare and toms, cymbals. In each band the **onset strength** is the
rise of the level, read every millisecond. A **hit** is a peak of it;
its moment is where its attack starts.

### 3.3 The pattern, and feel — no meter needed

**Celestrian has no meter (Q21), and Pocket adds none.** The take
begins and ends on Q lines, so the cells are known before any
listening. What a cell holds — in 4/4, in 7/4, swung — is never named.

- **A cell's fingerprint** is its onset strength in the three bands:
  what was hit, when, and how hard.
- **The pattern.** Many grooves take two or four cells to come round —
  a kick figure that answers itself every other bar. Pocket finds the
  smallest count n at which cell c and cell c + n are, over the take,
  as alike as cells ever are. Feel is judged over stretches of n cells,
  so a two-bar figure is never broken into its halves.
- **A groove** is the set of stretches that are alike. A take may hold
  several (a verse beat, a chorus beat).
- **An odd cell** is unlike the cells n before and n after it and unlike
  its groove at that place in the pattern: a one-off fill, a flub, a
  break. A fill you play the same way every fourth cell is part of the
  pattern and is not odd.

### 3.4 Tight

The ruler is **the groove's own usual places** — where its hits fall
most often in the pattern — never an even division of Q. Swing is the
feel, not an error, and seven hits in a cell are seven usual places.

- A cell's **lean** is the one shift that best lays its hits on the
  usual places: +14 ms is a cell played 14 ms behind the groove.
- Its **scatter** is what is left once the lean is taken out.
- A cell's score falls with its lean (measured from the groove's own
  middle lean), with its scatter, and with a level unlike the groove's.

### 3.5 Choosing the cells

The pick is the best closed chain of Length cells: the sum of its
cells' scores, less the cost of each seam.

- **The next cell of the take is no seam** and costs nothing.
- **A jump from cell a to cell b** costs by how unlike b is to the cell
  that followed a, and a to the cell that came before b — so a jump
  lands on what would have come next (57, 58, 59 → 71, where 71 is
  what 60 should have been). To that is added the seam's own cost
  (§3.6) and a fixed toll, so a pick is spliced only when the splice
  gains more than the toll.
- **The wrap** from the last cell to the first is a jump like any
  other. In an unbroken run it is the only seam.
- **Company.** When the loops the take was played against come round
  less often than every Q (the take's `contextCycle`, recording.md), a
  jump of a whole number of those cycles keeps every cell against the
  phrase it was played to, and is preferred. Over a 1Q loop every jump
  is one.
- **Never chosen:** odd cells (Q-P3); the take's first and last cell —
  the last is where you reached for the button; a cell twice.
- **The engine's map is ordered** (`setSegments`: rising, disjoint
  segments; time_maps.md §4). Read round the loop, positions rise and
  fall back once: a pick has one backward jump and at most
  `TimeMap::kMaxSegments` = 8 pieces.
- **Which groove** (Q-P2): the one you played most. **How long**
  (Q-P1): the Length on the chip. When the pattern does not divide the
  Length, the pick is still made and the verdict says so.

The chain is found exactly — 168 cells by 16 steps is small work — and
the same take always gives the same candidates, in the same order.
There is no chance in it.

The loop's ↺ (its top, loop_selection.md §9) is put on the first cell
of the pick's longest run.

### 3.6 The seams

Three things make a seam heard, and each is judged — on the wrap as on
a splice.

1. **A sliced hit.** A downbeat played a little early lies across the
   Q line, and a cut on the line would slice it. Each seam is cut at a
   **lead** before its line: ahead of the downbeat that follows on
   either side, at the quietest moment in reach. Both sides of a seam
   take the same lead, so every jump is still a whole number of Q — the
   refinement time_maps.md §4 defers as the micro-snap. Positions are
   free in the engine; only a region's length is judged
   (engine_lcm_guard.md).
2. **Ringing that starts or stops.** A crash still sounding at the end
   of cell a, and nothing sounding where cell b picks up — or the
   reverse — is heard as a tail cut off or a tail from nowhere. The
   level in each band just before the cut on one side is compared with
   the same moment on the other; a step costs.
3. **A lean step.** From a bar played 15 ms behind to one played 10 ms
   ahead is a 25 ms lurch in the beat. The lean at the end of a and at
   the start of b are compared; a step costs. This is the brief's
   "awkward timing transition".

**The click itself is the engine's.** A clip's own seams are crossfaded
over 4 ms (`ClipNode::applySeamFades`, kernel.md §2). **A group's are
not**: that section's scope is a clip's own seams, and a stack's map
re-times its children's clocks without smoothing them
(`StackNode::forEachSeamRun`). The brief's kit is a group, so the
group's seam fade is part of Phase P1 (§7, the first wall).

### 3.7 The verdict

One sentence on the status line, which must not lie (ui.md, the answer
law).

- Clean: `Pocket: 57–59 + 71 of 168 · 4Q · ±6 ms · seams clean` — the
  cells, the length, the **spread** (how far the pick's hits lie from
  the groove's usual places, typically), the seams.
- Not clean (Q-P4): the pick is still made, and the weakest thing is
  named — `Pocket: 100–103 of 168 · 4Q · ±19 ms · seam 103→100: 14 ms
  lean step`.
- Left alone, with the reason: `Pocket: the take is 5Q, too short for
  4Q — left as played`; `Pocket: no hits found — left as played`.

The report also holds each groove's lean against the Q line ("the
groove sits 12 ms behind the line"). Pocket never acts on it: nothing
re-times unless you do (loop_selection.md §9), and the ↺ is yours.

### 3.8 Starting values

To be tuned in Phase P0. None is law.

| what | starting value |
|---|---|
| bands | below 150 Hz · 150 Hz–2.5 kHz · above 5 kHz |
| onset strength read every | 1 ms |
| fingerprint blur (so a few ms do not break a likeness) | ±10 ms |
| alike, for one groove | likeness of 0.75 or more |
| pattern lengths tried | 1, 2, 3, 4, 6, 8, 12, 16 cells |
| lean searched | ±40 ms |
| lead | up to 30 ms before the line, and at least 4 ms (one fade) ahead of the earlier downbeat |
| a ringing step that costs | 6 dB in any band, over the last 80 ms |
| a lean step that costs | 12 ms |
| a clean verdict | spread within 10 ms and no seam over either step |
| the bar, without Q | 0.8 s to 6 s |
| a steady stretch, without Q | each bar within 1.5 % of the stretch's mean |
| drift followed from bar to bar | 4 % |
| time to measure | under 250 ms for six minutes of eight mics, off the audio thread |

---

## 4. Without Q: a first take

With no Q there are no cells, so Pocket first finds the stretch that
will be Q.

1. **The bar is where the pattern comes round.** Not a time signature:
   the shortest stretch after which the banded onset strength repeats
   nearly as well as it ever does. In 7/4 that is seven beats; nothing
   counts them.
2. **Drift is followed.** Nobody holds a tempo for three minutes
   without a click. Bar lines are tracked from bar to bar, each bar's
   length close to its neighbour's.
3. **The first hit is the one.** You start on the one; the bar lines
   are counted from it. A wrong guess is a drag of the ↺.
4. **The pick is one unbroken run** of Length bars from one groove:
   tight (§3.4, with bars stretched to a common length for comparing
   only), steady in tempo, and not the take's first or last bar. No
   splices: bars from different minutes differ in length, and nothing
   here stretches audio (§11). **Its length is measured from the
   playing** — the length at which the run lines up best with what you
   played straight after it — not from a tempo figure, so the wrap
   keeps the pulse. Its start takes a lead (§3.6).
5. **It lands as the Q13 re-trim** of the definer — a clip, or the
   definer group (design_language.md Q13 for groups): `Q := the
   region's length`, `zero := its top` (composition.md §5).
6. **Half or double.** A simple beat can repeat at half a bar, and a
   two-bar figure can read as one bar. Either is one press to put right
   (Q-P6).

**What Q becomes is open (Q-P6).** As the engine stands Q is the whole
loop — four bars make a Q of 8.4 s in §1.2, and every arm and stop
waits for it. The owner has already asked for Q as a subdivision of the
definer's loop (design_language.md Q22, tasks.md Tier F). This case
needs it, and gives it its number: the bars Pocket counted.

Playing with no repeat at all — free time — gives no bar. Nothing is
picked, and the verdict says so.

---

## 5. What you see and press

One switch, a verdict, two controls — the shape the Master & Release
brief asks of a finishing tool (mastering.md: near one-click; editing
is the part to design away).

- **The chip.** `pocket` on the node's rail, beside the align chip
  (mic_align.md §7). Lit = pick by itself. Its menu: **Pick now**, and
  the Length (1 · 2 · 4 · 8 · 16).
- **The verdict** on the status line (§3.7).
- **The strip**, in the edit bar (`#region-dock`, loop_selection.md
  §15) when the node is selected: one tick per cell over the whole
  take — brighter is tighter, the colour is the groove, odd cells are
  hollow — with the candidates as numbered chips, the one playing lit.
- **Another**: the next candidate. The order is fixed: the best loop of
  the groove you played most, then the best of each other groove, then
  the second-best of each (Q-P2). A numbered chip goes straight to its
  candidate.
- **Shorter / Longer**: halve or double the Length and pick again.
  Candidates that hold what is playing come first, so Longer usually
  grows the loop you have.
- Each press is one region edit and one undo step. The handles on the
  region stay what they are.

**The pocket log** *(not put to the owner; recommended)*. One appended
record per pick in the project's folder, after the thumbs log's pattern
(station.md §7.5): the candidate's numbers, the version of the
measurement, and what you did next — kept it, pressed Another, dragged
it by hand, undid it. It is the ground for learning what "best" means
to you; nothing reads it yet.

---

## 6. On air

The on-air principle (station.md §1) holds: nothing here asks you to
stop, redo or wait, and nothing silences the output.

- **The measurement runs off the audio thread** and reads only the
  committed take.
- **The pick lands as soon as it is measured** — a moment after the
  take commits. For that moment the whole take loops from its top and
  the frame shows all of it; then the region lands, keeping the beat,
  and the frame settles to the loop. Landing on the next Q line instead
  is open (Q-P7).
- **An arm never waits for a pick.** A region edit is refused while a
  take is live (the live-take gate, design_language.md §5;
  `AudioEngine::refusedUnderLiveTake`): a pick still being measured
  when you arm the next thing is dropped, and Pick now is one press
  later.
- **Later (P5): measuring while you play**, so the pick is ready at the
  stop line and the first thing you hear after the take is the loop.

---

## 7. How it sits on the engine

**Nothing new runs on the audio thread for the pick itself.** It is
authored on the message thread; the engine plays the region it is
given. The group's seam fade is the exception.

| Piece | Stands on | New |
|---|---|---|
| The pick | `setSegments` / `setLoopPoints` → `commitMap`; the coherence guard; the anchoring law and the continuity re-anchor; the edit log | nothing |
| The first-take pick | the Q13 re-trim, clip or definer stack | the bar finder; Q as a subdivision (P3) |
| Picking by itself | the settle of a take (`reconcileTakes`) | the trigger (§2.3); a worker |
| The measurement | `src/dsp/fft.h`; the pure-function shape of `src/dsp/mic_align` | a pulse module (§8) and the choice of §3.5–§3.6, both free of engine types |
| The fact | the align fact: a node fact, published, saved, in templates (`src/track_template.h`) | `pocket { auto, length }` |
| A clean seam on a group | the clip's seam fade (kernel.md §2) | **the same fade at a stack's map seams** |
| The chip and the strip | the rail chips; the edit bar | the strip; Another; Shorter / Longer |
| The mock | canned lags per scenario (`ui/js/mock/align.js`) | canned reports per scenario |

**The verbs** — three, each in the bridge's three places (ui.md):

| Verb | Answers |
|---|---|
| `setPocket(uuid, auto, length)` | bool — false for an identity |
| `pocketPick(uuid, index?, length?)` | bool — the candidate applied as one region edit; false when refused (nothing committed, not one take, a live take, no candidate, a take off the Q grid) or when the region already is that candidate |
| `getPocketReport(uuid)` | read — per cell: groove, lean, scatter, score; the candidates with their pieces, spread and seams; which candidate the stored region matches, if any |

The report is derived from the take and cached, never saved: measured
again on demand. A newer measurement may order the candidates
differently; a region already set never changes by itself.

**Walls the build will meet:**

- **A group's seams are hard cuts today** (§3.6). Without the fade a
  pick on a kit clicks wherever a cymbal rings through a seam, however
  well the lead is placed. It is audio-thread work in the render path
  and is to be designed against performance.md §1 before P1.
- **A new take is refused under the group's region** (`newTake`: an
  active map above a slot refuses it, takes.md §2). After a pick, ● on
  the kit does nothing but say so. Playing it again is Q-P5.
- **The worker and the take's storage.** A settled take is compacted
  onto the heap and the old storage retired (`compactIdleTakes`,
  `GraphReclaimer`). The worker must hold what it reads, or measure
  before the compaction.
- **No edit can be asked for "at the next Q line"** today. Record
  mode's pads need the same thing for a sequence (station.md §10);
  Q-P7 waits on it.
- **Eight pieces, in rising order** (§3.5).

---

## 8. One measurement, two readers

station.md §5.2 lists what the crate must know about a loop: its
**pulse** ("how it divides its length … and how much it swings") and
its **density** (attacks per bar), both "measured". They are §3.2–§3.4
read over one loop. The onset strength, the hits, the pattern and the
usual places are built once, as one module, for Pocket and for the
crate worker (station.md §5.3).

A picked group is a crate loop like any other: the crate renders one
period from its ↺ (station.md §5.1), which is the pick.

---

## 9. Phases

Each ships alone.

| Phase | What | You can then | Needs |
|---|---|---|---|
| **P0** | The rig: the measurement and the choice, run by the headless engine over a project's long takes; the report printed; the top three candidates written as WAVs | judge picks by ear, and tune §3.8, before anything is in the app | a few real long takes |
| **P1** | Pocket with Q: the fact, the verbs, picking by itself, the chip, the verdict; **the group's seam fade** | play a long take over a loop and get the pick (§1.1) | P0 |
| **P2** | The strip, Another, Shorter / Longer, the pocket log | see why, and choose between candidates | P1 |
| **P3** | Q as a subdivision of the definer's loop (tasks.md Tier F) | arm and stop on bars of a long first loop | its own ruling (Q-P6) |
| **P4** | Pocket without Q: the bar finder, the first-take pick | start a song from three minutes of drums (§1.2) | P1, P3 |
| **P5** | Measuring while you play; landing on the Q line; one loop per groove as pads; a loop that ends in a fill | — | Q-P7; station.md S1 for the pads |

P0 comes first because the scoring is the risk: whether the pick is the
loop you would have chosen can only be heard.

---

## 10. What will pin it

- **Made takes with a known answer** (C++, on the pure module): a
  programmed pattern in three bands with a planted best stretch, a
  planted flub, a planted crash across a line, a lean that steps, and,
  for §4, a drifting tempo. Patterns in 3, 4, 5 and 7 to the cell, and
  swung.
- **Every candidate is a legal region**: rising and disjoint pieces, at
  most eight, inside the take; every jump a whole number of Q; the
  period a whole multiple of Q — judged by `commitMap` itself.
- **Sameness**: one take, one report, every time.
- **The engine end to end** (the headless engine): a made long take
  recorded on a lit group; the pick lands; the status line reads the
  verdict; ⌘Z gives the take back.
- **The mock and the differential** (test_harness.md): the mock answers
  the three verbs from a scenario's canned report, and a journey holds
  its answers and its graph to the engine's.
- **A real mouse** on the chip, Another and the candidate chips.

---

## 11. Limits, and what is not designed

- **Drums.** Pocket reads hits. A pad or a bowed part has none, and
  Pocket says so and leaves it.
- **Whole cells.** With Q, a pick is whole Qs and never shorter than Q,
  however long Q is.
- **No stretch.** Cells are spliced as played. A bar that drags is
  passed over, never corrected.
- **It never re-times** (§3.7).
- **One loop per take.** One loop per groove, as pads to perform with,
  is Q-P2's other answer and waits for Record (station.md §3).
- **A loop that ends in a one-off fill** is Q-P3's other answer.
- **Lengths** are 1, 2, 4, 8 and 16. Any other length is a drag of the
  region afterwards.
- **Under Record** (station.md §3) a pick is a region edit like any
  other. How a region edit is written into the song is S1's question.
- **Playing it again** (Q-P5).

---

## 12. Rulings (Q-P1–Q-P4), and what is open

Each question was put as a situation in bars. The four were put
together, each with its recommendation, and accepted together.

| # | Question, as a scenario | Recommendation | Ruling |
|---|---|---|---|
| Q-P1 | How long is the pick? *You play 168Q. The tightest material is 57–59 with 71; there is also a clean, slightly looser 8Q run at 100–107.* | **The Length on the chip**, 4Q by default; Shorter / Longer afterwards. | **As recommended** (2026-11-19). Not the longest loop that is still tight. |
| Q-P2 | Two grooves in one take. *Groove A for cells 1–40, B for 41–120, A again to the end.* | **The best loop of the groove you played most**; Another steps to the other groove. | **As recommended** (2026-11-19). One loop per groove as pads is for later (§11). |
| Q-P3 | Fills. *Cells 57–59 are groove; 60 is a clean fill into a crash.* | **Groove only for now**: 57–59 + 71. | **As recommended** (2026-11-19). Not a fill kept as the loop's last cell. |
| Q-P4 | Nothing clean. *The whole take is loose; the best 4Q has a 14 ms lean step at its wrap.* | **Still pick the least bad**, and the verdict names the worst seam. | **As recommended** (2026-11-19). Not the whole take left looping. |

**Open, with a recommendation.**

| # | Question | Recommendation |
|---|---|---|
| Q-P5 | Playing it again. *Pocket picked 57–59 + 71. It is fine, the song is on air, and you think you can play it better.* Today ● on the kit is refused under its region (§7). | ● records a fresh long take of any length while the old loop keeps sounding; its pick replaces the old one when it lands, and the old take is kept. This bends takes.md's law that a slot's takes share one period, so it needs its own pass. |
| Q-P6 | What Q is after a first-take pick. *Pocket finds 2.1 s bars and picks four of them.* | Q is one bar and the loop is 4Q: Pocket sets the count, the Q chip shows it, and ÷2 / ×2 beside it correct a half or double guess. This is tasks.md Tier F's open control, answered from here. |
| Q-P7 | When a pick or Another lands. *You press Another halfway through a bar.* | At once, keeping the beat, in P1 — what a handle drag does today. On the next Q line once an edit can be asked for there (station.md §10). |
| Q-P8 | The name. | Pocket. |

**Taken as recommended, not put** (say so if any should be otherwise):
a take shorter than Length + 2 cells is left as played; the take's
first and last cell are never chosen; the whole take is always kept;
each Another is its own undo step; feel is judged over the pattern, not
the single cell (§3.3); the measurement listens before the rack (§3.1);
the pocket log (§5); the ↺ on the longest run's first cell (§3.5).

---

## 13. Appendix — alternatives considered and rejected

Kept so they are not re-proposed.

**A time signature, on the song or on the tool.** **Rejected.**
Celestrian has no meter (Q21), and none is needed: Q gives the cells,
and the pattern gives everything inside them (§3.3).

**An even grid inside Q as the ruler** — hits judged against sixteenths
of Q. **Rejected.** Swing and odd counts read as errors. The groove's
own usual places are the ruler (§3.4).

**Cutting the take down to the pick, or bouncing the pick to a new
track.** **Rejected.** It throws away every other candidate. A region
gives back what was stored.

**The pick as takes, or as a comp.** **Not chosen.** A comp chooses
between takes at one position (takes.md §3); a pick moves cells in
time, which is what a map is.

**A "picked by Pocket" mark on the region.** **Rejected.** A take is
what it sounds like (owner, 2026-10-22). The strip compares (§2.2).

**The same region on every mic instead of on the group**, to borrow
the clip's seam fade. **Not chosen.** The part is the group (Q13 for
groups; session_view.md law 13), and eight regions cannot be dragged as
one. The group gets the fade.

**Always on, for every take.** **Not chosen.** The owner prefers
deliberate modes and turned down every guess-for-me option in the
station pass (Q-S7, Q-S17, Q-S19). Pocket is a chip you light, and a
take no longer than you asked for is left as played.

**A zero-crossing snap as the whole of a smooth seam.** **Not chosen.**
The fade removes the click. What is heard after that is a sliced hit,
ringing that starts or stops, and a lean step — the three things §3.6
judges.

**The longest loop that is still tight; the tightest loop whatever its
groove; one loop per groove by default; a one-off fill kept as the last
cell; the whole take left looping when nothing is clean.** The answers
not chosen in Q-P1–Q-P4.

**A trained model for "best".** **Not now.** There is no data, the
station's own reason (Q-S16). The pocket log is kept so one can be
tried.

**A beat-tracking library.** **Not chosen for now.** With Q nothing
tracks a beat at all. Without Q the need is one repeat length and its
drift. If one is looked at later, its licence is checked as the stretch
libraries' are (station.md §6.5).
