# Pocket — the best loop out of a long drum take

> Status: **design, ruled with the owner 2026-11-19. Phase P0 — the
> offline rig, for a take over an existing Q — is built (2026-11-26):
> `src/dsp/pocket.h`, `src/headless/pocket_rig.cc` (its files of a
> loop: `pocket_loop_file.h`), `tests/pocket_tests.cc`. Phase P1 —
> Pocket with Q in the app — is built (2026-12-09): the group's seam
> fade (kernel.md §2), then the fact, the three verbs, picking by
> itself, the chip and its menu, the verdict (`src/engine/pocket.cc`,
> `tests/pocket_engine_tests.cc`; `ui/js/mock/pocket.js`,
> `ui/js/session_view/pocket_panel.js`, `ui/e2e/pocket.spec.js`). The
> strip, Another and Shorter / Longer are P2. The owner has
> listened to three files of one run (2026-12-03, §9.1); no pick of the
> present measurement, v6, has been heard.** "Pocket" is a working name
> (Q-P8). §12
> records each question, the recommendation and the ruling; a section
> whose question is ruled states law, and one that is not says so and
> carries a recommendation. **Every number in §3.8 is a starting
> value.** Phase P0 exists to tune them by ear on real takes, and
> nothing here promises how good a pick sounds before that.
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
12. [Rulings (Q-P1–Q-P4, Q-P10–Q-P12), and what is open](#12-rulings-q-p1q-p4-q-p10q-p12-and-what-is-open)
13. [Appendix — alternatives considered and rejected](#13-appendix--alternatives-considered-and-rejected)

---

## 0. In one sentence

Pocket is a switch on a drum group (or a single track): when a long
take lands, it listens to the take, finds the stretch you played best,
and sets it as the group's **loop region** — an ordinary region, made of
up to eight pieces of the take, that you can drag, switch off or undo.
With Q the whole take is kept and nothing about Q moves. A first take
keeps only its loop once the next track is recorded, as every trimmed
first take does today (Q-P9). The only new thing in the engine is the
listening.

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
| with Q as a bar of the loop (design_language.md Q23) | 100 944 samples (2.1 s) | 4Q |

The second row is what this example needs (Q-P6).

---

## 2. The model: a pick is a loop region

### 2.1 The fact

```text
node += {
  pocket : { auto   : bool — pick by itself when a long take lands
             length : whole Qs; by default the count that lands the
                      loop in 15–20 s (Q-P11) }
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
| the take | whole, in memory and on disk — **except a first take once the next thing is recorded**: the lock-collapse saves it as its region alone, and what was cut is undo state, gone at the next load (`writeTakeWav`, `src/session_io.cc`; projects.md Rule 3) | with Q every other candidate is still there, and ⌘Z and the region switch give all of it back; for a first take that holds only while the project stays open (Q-P9) |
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
rise of the level, read every millisecond. A **hit** is a peak of it
that lifts the level over what the band is still holding; its moment is
where its attack starts.

**A drum's own ringing is no hit.** A kick's tail beats, a crash swells
and ebbs for a second, and each of those is a rise in the level. So
each band keeps a **held level**: it follows the level up at once and
falls away slowly, and a rise counts only by how far it carries the
level above the held one. One stroke is one hit, however long it rings.
The price is a stroke much softer than the one still ringing under it —
a ghost note straight after a backbeat, in the same band — which is not
read (§11).

### 3.3 The pattern, and feel — no meter needed

**Celestrian has no meter (Q21), and Pocket adds none.** The take
begins and ends on Q lines, so the cells are known before any
listening. What a cell holds — in 4/4, in 7/4, swung — is never named.

- **A cell's fingerprint** is its hits in the three bands: what was
  hit, when, and how hard. **Each band counts the same**, however many
  hits it holds: sixteen hats do not outvote two kicks, so two bars
  that differ only in their kick figure are two different bars.
- **What it is played on.** The same strokes on a ride and on a closed
  hi-hat fall at the same moments, as hard, in the same band: as hits
  they are one bar, and they do not sound like one. They differ in what
  follows the stroke — a closed hi-hat is gone before the next one, a
  ride sounds on under it. So every stroke has a **ring**: how far its
  band falls before the band's next stroke. A cell's ring in a band is
  that of the strokes that ring shortest in it — what the hand keeps
  time on, not a crash that sounds over a few of them. Where a take's
  cells part into **two sounds** in a band — two lots of cells whose
  rings stand clearly apart — a cell on the one and a cell on the other
  have nothing in common in that band, however alike their strokes.
  Where they do not part, the ring has no say: a take played on one
  sound is measured by its strokes alone. The two sounds are read among
  the cells that stand in a place by their strokes: an odd cell — a
  crash at the end, a fill, a bar of near silence — has no say in what
  they are. And **a cell is on one sound or the other, wholly**: two
  bars on the hi-hat are exactly as alike as their strokes, however much
  tighter the hi-hat was held in one than in the other. Only a cell
  whose ring falls in the narrow middle between the two is between
  them, and alike to each in part.
- **Alike is the take's own measure.** How alike two cells are is
  judged against how alike cells ever are in that take (§3.8): a steady
  player and a loose one are each held to their own best.
- **The pattern.** Many grooves take two or four cells to come round —
  a kick figure that answers itself every other bar. Pocket finds the
  smallest count n at which cell c and cell c + n are, over the take,
  as alike as cells ever are — over the cells that are played: silence
  before, after or in the middle has no say.
- **A place** is the cells that play the same thing — one cell of a
  pattern, wherever in the take it recurs — and its **usual cell** is
  what they have in common. A place whose cells turn out to be of two
  kinds is parted in two. **A groove** is the places that follow one
  another. A take may hold several grooves (a verse beat, a chorus
  beat); a short stretch of other playing with one way in and one way
  out is a groove of its own. **Two places on different sounds** are
  one groove only when the playing goes to and fro between them — a
  figure with the ride in every other bar. Sixteen bars on the hi-hat
  and then eight on the ride are two grooves, whatever few bars lead
  from one to the other: a pick keeps to one, and Another steps to the
  other (Q-P2).
- **An odd cell** is unlike the usual cell of every place: a one-off
  fill, a flub, a break, a stretch of silence. A fill you play the same
  way every fourth cell is a place of its groove and is not odd.
- **A take with no groove.** "As alike as cells ever are in this take"
  finds a best in anything — strokes thrown at random have one too. So
  the take is first held against chance: its cells, a pattern apart,
  must be clearly more alike than the same cells with one of each pair
  slid along its Q. When they are not, **the take is left as played**,
  and Pocket says why (§3.7, Q-P12). Everything a cell is judged by —
  its lean, its scatter, how unlike its place it is — is measured
  against a groove; with none, nothing in the take says what a good
  cell is, so no loop is judged and none is picked. This is not Q-P4's
  take: that one has a groove and no clean loop, and still gets its
  least bad one.

*As built (P0).* Each cell is judged against its own place, not over a
stretch of n cells. What keeps a two-bar figure whole is the cost of a
jump that goes where the playing never does (§3.5) and a Length that is
a whole number of patterns (Q-P11); a pick may still start on either
half.

### 3.4 Tight

The ruler is **the groove's own usual places** — where its hits fall
most often in the pattern — never an even division of Q. Swing is the
feel, not an error, and seven hits in a cell are seven usual places.

- **A usual place** is one that half or more of the place's cells play
  — counted by cells, so a double stroke in a few of them is not one.
- A cell's **lean** is the one shift that best lays its hits on the
  usual places: +14 ms is a cell played 14 ms behind the groove. The
  shift is found first and the hits laid by it, so a cell played 31 ms
  late over hats 60 ms apart reads as 31 behind, not 29 ahead.
- Its **scatter** is what is left once the lean is taken out: a root
  mean square, so one hit far out counts for more than several a little
  out, and a usual place left with no hit in reach counts as one at the
  reach's edge. The reach is held round where a place stands with the
  cell's lean on it: in a cell played 30 ms behind, a snare 45 ms behind
  its place is 15 out, the same as one 15 ms behind it — and a snare
  35 ms ahead of its place, 65 from where the cell puts it, is on no
  place at all.
- A hit counts by how hard it is usually played there: a backbeat for
  more than a ghost note.
- A cell's score falls with its lean (measured from the groove's own
  middle lean), with its scatter, with a level unlike its place's, and
  with how far it falls short of being as alike to its place as cells
  ever are.

### 3.5 Choosing the cells

The pick is the best closed chain of Length cells: the sum of its
cells' scores, less the cost of each seam.

- **The next cell of the take is no seam** and costs nothing.
- **A jump from cell a to cell b** costs by where it goes in the
  playing, never by what it skips. Over the whole take Pocket knows
  which places follow which. A jump between two places that do follow
  one another somewhere in the take costs nothing here: 57, 58, 59 →
  71 is the groove going on as it does everywhere else, whatever cell
  60 holds — a flub, a one-off fill, silence. That is what a splice is
  for. A jump the playing never makes — the first half of a two-bar
  figure straight into the first half again — costs by how unlike the
  landing is to the nearest place that does follow, and the cell left
  to the nearest that does come before. To that is added the seam's
  own cost (§3.6) and a fixed toll, so a pick is spliced only when the
  splice gains more than the toll.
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

The chain is found exactly, and the same take always gives the same
candidates, in the same order. There is no chance in it. The search
first works out, once, the least any chain can still cost from each
cell on; a first cell that cannot beat the best loop found so far is
then settled without being searched. Of loops that cost the same, the
one that starts earliest is the pick — the same as the cheapest of
all, to within a billionth, never as each other in turn. 168 cells by
16 steps takes milliseconds, 720 by 35 under a second, 1200 by 65
about a second; at the most Pocket reads, 2048 cells by 110, three to
six seconds. A take of over 2048 Qs is refused.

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
over 4 ms (`ClipNode::applySeamFades`, kernel.md §2), and so, since
P1, are a group's: every member blends its dry content across the
group's splice or wrap by the same rule (kernel.md §2, "A stack's
seams"). The rig's loop files (`pocket_loop_file.h`) fade by the
same rule, so what was heard there is what the app plays.

### 3.7 The verdict

One sentence on the status line, which must not lie (ui.md, the answer
law).

- Clean: `Pocket: 57–59 + 71 of 168 · 4Q · ±6 ms · seams clean` — the
  cells, the length, the **spread** (how far the pick's hits lie from
  the groove's usual places, typically — a usual place the pick leaves
  unplayed counts as a hit at the reach's edge, so bars that drop hits
  do not read as tight), the seams.
- Not clean (Q-P4): the pick is still made, and the weakest thing is
  named — `Pocket: 100–103 of 168 · 4Q · ±19 ms · seam 103→100: 14 ms
  lean step`; `… · seam 59→71: a sliced hit`.
- Left alone, with the reason: `Pocket: the take is 5Q, too short for
  4Q — left as played`; `Pocket: no hits found — left as played`;
  `Pocket: no groove found — left as played` (§3.3); `Pocket: the take
  is 2100Q, more than the 2048 Pocket reads — left as played`.

The report also holds each groove's lean against the Q line ("the
groove sits 12 ms behind the line"). Pocket never acts on it: nothing
re-times unless you do (loop_selection.md §9), and the ↺ is yours.

### 3.8 Starting values

To be tuned by ear. None is law. The values are those of **measurement
v6** — the fields of `pocket::Tuning` (`src/dsp/pocket.h`), the one place
they live; a change to any, or to the method, raises
`kMeasurementVersion`, and a scoreboard row (§9.1) names the version it
was measured with. A value given out of range is brought into it before
anything is measured: a length is at least a millisecond, a weight or a
toll no less than nothing, a share between 0 and 1.

| what | starting value |
|---|---|
| bands | 30–150 Hz · 150 Hz–2.5 kHz · above 5 kHz |
| onset strength read every | 1 ms |
| a hit | a rise of 0.5 or more **over the band's held level**, in the level compressed about a knee 30 dB under the band's loud level; two hits of a band at least 30 ms apart, peak from peak and start from start |
| the held level falls | 40 dB a second in the low band, 100 in the mid, 150 in the high |
| fingerprint blur (so a few ms do not break a likeness) | ±20 ms — half the lean's reach |
| a stroke's ring | the least the band's level falls to, read in 20 ms stretches from the end of the stroke's first 20 ms to the band's next hit, the last stretch ending at that hit, in dB against the level of those first 20 ms; never read under −30 dB (below that it tells the room, not the drum); a stroke followed sooner than 40 ms is not read |
| a cell's ring, in a band | the mean over the shorter-ringing half of its strokes, each counted by how hard it is |
| one sound or two, in a band | the rings of the cells that stand in a place by their strokes alone, parted in the two lots that lie closest about their own means, three cells or more in each: lots under 5 dB apart are one sound, and the ring is left out; 10 dB or more are two, and a cell on the one shares nothing in that band with a cell on the other; between, in proportion |
| which sound a cell is on | the nearer, wholly — unless its ring lies in the middle fifth of the way from the one sound's mean to the other's, where it is between them by its share of that fifth. A cell may so ring four tenths of the way towards the other sound and be wholly on its own: 4 dB where the two are 10 apart. A cell with no stroke to read stands half way |
| how alike cells ever are, in one take | the 90th percentile of its likenesses |
| alike, for one groove | 0.75 or more **of how alike cells ever are in that take** |
| two places that are one | usual cells 0.85 alike |
| one place that is two | its two halves' usual cells less alike than 0.85 of what two halves taken blindly are |
| two places of one groove | a quarter or more of the rarer one's successions run between them |
| …when they are on different sounds | (their cells stand, in the mean, half the way or more from the one sound to the other in some band) a quarter or more of **each** one's successions |
| pattern lengths tried | 1, 2, 3, 4, 6, 8, 12, 16 cells; the smallest within 0.02 of the best; a length needs as many played pairs as it is long |
| a groove at all | cells a pattern apart 1.4 times as alike as the same cells slid against each other (the middle of 16 slides); a take under that is left as played |
| lean searched | ±40 ms; a hit is laid on a usual place within 40 ms of where the place stands with the cell's lean on it |
| a usual place | where half or more of a place's cells have a hit; two of a band at least 20 ms apart |
| a cell's cost, in ms | its lean off the groove's middle + its scatter + 1 per dB of level off the usual + 40 per unit of unlikeness |
| lead | up to 30 ms before the line, and at least 4 ms (one fade) ahead of the earlier downbeat |
| a sliced hit | one that starts within 10 ms before a cut or inside the fade after it; a strong one costs 30 |
| a ringing step that costs | 6 dB in any band, over the last 80 ms; 2 per dB over |
| a lean step that costs | 12 ms; 2 per ms over |
| a jump | 40 per unit of how far it falls short of a succession the take usually plays (a quarter or more of a place's), and a toll of 6 per splice; 20 more when it is not a whole number of the company's cycles |
| a clean verdict | spread within 10 ms, no seam over either step and none slicing a hit |
| the most cells read | 2048 |
| the loop to aim for | 15 to 20 s (Q-P11) |
| the bar, without Q | 0.8 s to 6 s |
| a steady stretch, without Q | each bar within 1.5 % of the stretch's mean |
| drift followed from bar to bar | 4 % |
| time to measure | under 250 ms for six minutes of eight mics, off the audio thread |
| time to choose | under a second at 700 cells (three to six at 2048, the most read) |

**What the real takes changed (P0, 2026-11-26).** Three of the first
starting values did not survive the corpus:

- **Likeness is judged against the take's own best**, not against a
  fixed 0.75. In the middle, a steady take's cells are 0.84 alike to
  their usual cell and a looser one's 0.45 to 0.6. At a fixed 0.75 (and
  the ±10 ms blur) five of the eleven kits formed no groove at all and
  the other six read two cells in three, or more, as odd; against the
  take's own 90th percentile the groove played most holds most of what
  was played (§9.1).
- **The blur is ±20 ms**, half the lean's reach. At ±10 ms a hit played
  15 ms out — an ordinary error in these takes — no longer counted as
  the same hit: a cell and the next were 0.1 to 0.5 alike in the middle.
- **A hit's timing counts by how hard it is usually played** (its usual
  place's weight), and the scatter is a root mean square in which a
  usual place left empty counts as a hit at the reach's edge. As a plain
  mean over every hit, one rushed kick among a dozen hits moved a cell's
  scatter by a millisecond or two — seen on the made takes (§10), not
  yet judged by ear.

The weights of a cell's cost and of a jump were put in at this pass and
are the least tested numbers here: they decide when a splice pays, and
only listening can set them.

**What the review changed (v2, 2026-12-03).** An adversarial review of
v1 — each point reproduced on a made take before it was accepted —
found the measurement wrong in ways no tuning would mend:

- **A hit was any rise.** A drum's decay swells and beats, and v1 read
  each re-rise as a hit: about three for every stroke on the made
  takes, 46 for one crash. The fingerprint, the usual places and the
  scatter were mostly ringing. A hit now has to carry the level over
  the band's held level (§3.2). The made takes read 112 hits for 96
  strokes — the sixteen more are the kick's click in the mid band —
  and none off a stroke; the real kits 5 to 12 hits a second, where v1
  read 12 to 18.
- **A jump was charged for what it skipped.** v1 costed a splice by how
  unlike its landing was to the cell that would have come next, so
  dropping a fill, a flub or a bar of silence was dearest exactly when
  it was wanted — against Q-P3. A jump is costed by where it goes in
  the playing (§3.5), and costs nothing between places that follow one
  another.
- **The hats outvoted the kit.** Eight hats to the cell against two
  kicks made every cell alike, and a figure two cells long read as one
  place. Each band counts the same (§3.3), and a place whose cells part
  in two is two.
- **No take was ever loose.** Likeness is judged against the take's own
  best, so strokes thrown at random formed a groove. A take has to beat
  itself slid against itself (§3.3); one of the eleven kits does not.
  (v2 still picked a loop from such a take; v3, below, does not.)
- **The lean was not searched.** v1 laid hits on usual places at no
  shift: a cell played 31 ms late among hats 60 ms apart read as 29 ms
  early. The shift is found first (§3.4).
- **Smaller ones.** A usual place is counted by cells, not hits; the
  pattern is judged over played cells only; a short stretch of other
  playing is its own groove; a usual place left empty counts in the
  spread; the choice reads the tuning its take was measured with; the
  search is bounded — 10 to 17 s at 600 to 720 cells became under a
  second — and a take over 2048 cells is refused.

**What v3 changed (2026-12-03): no groove, no pick.** One thing. v2
found that a take held no groove and picked from it all the same: every
played cell was held as one groove and the "least bad" loop chosen —
Q-P4 stretched over a case it was never put for. The owner asked how a
loop is judged when the groove is not known, and it was not judged. On
the one real kit this reached (20260922-04), the one groove had no
usual place at all, so no cell's timing was measured: every cell got
the same flat 20 for scatter that cannot be read. What told the cells
apart was how near each sat to the take's middle loudness, and the pick
fell in the quieter half of the take — his own region is in the louder
half — spliced twice at the toll alone, since with one place no jump
goes anywhere unusual. Such a take is now left as played (§3.3, Q-P12).
Nothing else moved: the other ten kits read the same to the last
candidate and cost (§9.1).

The held level's fall and the 1.4 are new at this pass: set on the made
takes and the eleven kits, heard by nobody.

**What v4 changed (2026-12-03): a second review.** A second adversarial
review, of v2 and v3, found six things in the measurement and the
search; each was reproduced on a made take before anything was touched.
One of them moves the measurement:

- **A hit is laid by its cell's lean.** v2 found a cell's lean and then
  still looked for each hit within 40 ms of the usual place itself, not
  of the place with that lean on it. In a cell played 30 ms behind, a
  snare 15 ms further behind was dropped as missed and the cell read
  10.9 ms scattered; the same snare 15 ms the other way was laid, and
  the cell read 4.1; a snare 65 ms ahead of the cell was laid too. Both
  now read 4.1, and the far one is on no place (§3.4). On the ten kits
  with a groove the hits, the places and the grooves are the same and
  about half of each take's cells score differently — the odd and the
  leaning ones most; the 15–20 s pick is the same cells for nine
  (§9.1).

Three are not the measurement, and move no real pick:

- **Loops that cost the same.** The search held each loop's cost
  against the last one it had taken, so a run of costs each within a
  billionth of the next could walk the pick away from the cheapest: on
  22 hand-made cells, from cell 20 down to cell 1, a hair dearer.
  Sameness is now held to the cheapest cost of all (§3.5).
- **Where a region stands** built the search's tables twice per groove;
  it builds them once.
- **Starting values out of range.** A toll of −50 was measured as given
  and paid a pick 50 for every splice. Weights, tolls and shares are
  brought into range (above).

Two are left as they are, with what was measured, as limits (§11): a
second kick close behind a harder one, and one band alone struck faster
than every 60 ms or so. Both are the price of something v2 did on
purpose, neither shows in the eleven kits, and a starting value turned
to mend either on paper would be one more number nobody has heard.

The rig (§9.1) changed with it. Its WAVs began on a step — the file's
first sample was the outgoing piece's tail at full level, up to −37 dB
in the v3 files — and now fade in; every seam is smoothed by whichever
of the engine's three ways its material allows (kernel.md §2), where
before a piece that ends with the take faded into silence; a region of
several pieces is off the Q line when any edge of any piece is; and a
take's time is brought to six minutes by the square of the lengths'
ratio for what holds every cell against every other, by the ratio for
the rest. The survey reads a group as one take by the engine's own rule
(`isOneTakeStack`): the corpus's 50 units are the same 50.

**What v5 changed (2026-12-03): what the right hand is on.** The owner
listened to the v4 run. Of 20260910-01's pick: it *"mixes sections that
have the right hand on the ride with ones with the right hand on the hi
hat and it doesn't sound cohesive."* What he heard was the pick of his
own region's length, 8Q: cells 14–15 + 18–19 + 22–24 + 45; the 15–20 s
pick, 18–19 + 22–24, crossed the same change. Through cells 21 to 32
the take's top band sounds on between strokes — it falls 16 to 24 dB
under a stroke before the next, where every other cell of the groove
falls 28 or more. v4 could not tell: both hands'
places sit in the top band, at the same moments, as hard, and a
fingerprint of hits holds nothing else. So a stroke now has a ring, a cell a ring in each band,
and a take one sound or two in each (§3.3, the table above):

- **Two cells on two sounds share nothing in that band.** Each band's
  part of a fingerprint is laid over two lanes, by how far the cell's
  ring stands from the take's short sound to its long one: at the short
  sound all of it is in the first lane, at the long one all in the
  second, between them by the cosine and the sine. Two cells on the same
  sound are as alike as their strokes; on the two sounds, not at all in
  that band; never less than not at all.
- **A take on one sound is v4's take.** Where a band's two lots are
  under 5 dB apart the lanes are not used. With the ring left out (10 dB
  set to 0) the ten kits read the same as under v4 to the last hit,
  place, cost and candidate.
- **Grooves part by sound.** Two places on different sounds are one
  groove only when a quarter of each one's successions run between
  them. Under v4's rule — a quarter of the rarer one's — the few bars
  that lead from the hi-hat to the ride and back made one groove of the
  two, and the pick crossed.

What was tried first, and what each got wrong — on the made takes and
the eleven kits, by the numbers:

- *How level a whole cell stays in the band.* It reads how many strokes
  the cell holds, not what they are played on: a bar that drops three
  hats of eight became a place of its own.
- *The level 40 ms after a stroke.* Two or three dB between the two
  stretches of 20260910-01; the difference is later, in whether the
  band empties before the next stroke.
- *The middle stroke of a cell, not the shorter half.* In the mid band
  a snare and a kick's click share the cell, and the middle one flipped
  from bar to bar.
- *The trough with no floor.* A band 40 dB under a stroke against one
  50 under is the room's noise; read as given it broke one kit into
  eight grooves.
- *A cell's ring against the take's middle, with no test for two
  sounds.* Every take has a middle; the pick moved on seven kits of
  ten, kits that read as one sound among them.
- *The mean over all of a cell's strokes.* A few long strokes in a bar
  — a crash on the one, by the numbers; nobody has listened for it —
  lifted five short-ringing cells of 20260910-01 (17, 33, 37, 39, 41)
  to the long sound's reading, and the two grooves joined again.

**The ring's five numbers, and the half way that puts two places on
different sounds, are new at this pass**: set on the made takes and the
eleven kits, heard by nobody. What the ring cannot do is in §11.

**What v6 changed (2026-12-03): a third review.** A third adversarial
review, of v5's ring, made six points on the measurement and three on
the rig, the survey and this folder's index. Each was reproduced on a
made take, on v5 as it stood, before anything was touched. Three move
the measurement:

- **Cells on one sound stood apart by their rings.** v5 laid a cell
  between the two lanes by how far its ring stood from the short
  sound's mean to the long one's, in a straight line. A hi-hat held
  tighter in one bar than the next, beside a ride — its bars ringing
  −26.9 to −19.9 dB — put bars with the same strokes at different turns,
  and they read up to 0.053 less alike than with the ring left out. A
  cell is now on the nearer sound wholly, and only the middle fifth of
  the way is between the two (the table above). Every pair of cells on
  one sound in that take is as alike as its strokes, to 0.0001.
- **Odd cells had a say in what the sounds are.** The two lots were
  parted among every cell with a stroke to read. Three unlike bars of
  crashes at the end of forty bars on one hi-hat made a second sound of
  themselves: a full turn in the mid band and the top. The lots are now
  parted among the cells that stand in a place by their strokes alone.
  The places are formed; the sounds are read among their cells; each
  cell is turned to its sound; and the places are formed once more. A
  take that reads one sound is done at the first forming, and is v4's
  take as before. The take with the crashes reads one sound in every
  band and the likenesses it has with the ring left out.
- **The last stretch before the next stroke was not read.** A ring was
  read in whole 20 ms stretches counted from the stroke, and what was
  left before the next one — up to 19 ms — was dropped. The same open
  hi-hat with its strokes 99 ms apart and 101 ms apart read −14.7 and
  −16.3 dB. The last stretch now ends at the next stroke, and the two
  read within 0.8 dB.

Three are left as they are, with what was measured, as limits (§11):

- **No test that two lots are really two sounds.** A hi-hat opened
  little by little over forty bars is cut in two. The review asked for
  the lots to be held against their own spreads. On that made take they
  stand 2.4 times their summed spreads apart; two true sounds 10 dB
  apart stand 2.0 to 2.5. No such test tells the one from the other.
- **A ring is read up to the next stroke**, so the same cymbal struck
  twice as fast reads longer. A level at a fixed time after the stroke
  was tried under v5 and tells 20260910-01's ride from its hi-hat by 2
  or 3 dB; a rate of fall is untried.
- **A cell with no stroke to read stands half way.** The other choices
  — the short sound, or the take's commoner one — each say something of
  the cell that was not measured.

With the ring left out the ten kits still read as under v4, to the last
hit, place, cost and candidate.

**It did not do what the review expected of two kits.** The review took
the first point to be why 20260915-01's and 20261107-01's picks moved
under v5 without crossing sounds, and expected v4's picks back once it
was mended. Neither came back, and the cause in each is the parting
itself, not the straight line (§9.1, the v6 row). What the second point
did is plainer: no kit reads two sounds in the mid band any more, where
all five did — the longer-ringing lot there was odd cells, three of
them in 20260910-01 — and 20261018-01, whose shorter-ringing lot on
top was three odd cells, reads one sound and is v4's take again to the
last cost.

Three are not the measurement:

- **The owner's region began on the Q line**, in the rig's file, with
  the file's fade-in over its first downbeat. It begins a lead before
  the line, as a pick's file does (§9.1).
- **The rig's seam fade was held to half the shortest piece** of a
  loop, so a region whose edge fell a few ms past a Q line would have
  had every seam of its file cut nearly hard. It is shortened only by
  how close two seams lie. No corpus region has so short a piece; the
  files of the ten kits are smoothed as before.
- **The survey's `isOneTakeStack` read a clip's origin and length as
  Q-counts whether or not its project has a Q.** They are read as every
  other position is (`positionSamples`). The corpus reads the same,
  byte for byte: the 50 units are the same 50.

And docs/README.md said of this document "unbuilt"; it names Phase P0.

**The fifth of the way that is between two sounds is new at this
pass**: set on the made take above — a third was too wide for it — and
heard by nobody.

**After v6 (2026-12-04): a fourth review, of the merged pull request.**
Three points on Pocket and two on its comments. Each was first made to
fail as a test on the code as merged. None moves a number at the
starting values, so the measurement is still v6: the eleven kits read
as in run `20261203-194331` to the last value on the scoreboard, and
the mended rig writes that run's thirty files again, byte for byte.

- **A file begun beside a seam had no fades.** The rig held every fade
  of a file — each seam's, and the file's own two ends — to half the
  file's shortest stretch, and counted the stretch from the file's
  first sample to its first seam as one. A region drawn three samples
  short of a lead before a Q line is heard from three samples before
  its own wrap: every fade came to one sample, which is none. On a made
  take that rises evenly, the file began at full level and stepped by
  0.50 at each wrap, where smoothed no sample of it moves by 0.03. The
  seams' fade is now the loop's, as the engine's is — 4 ms, or half the
  loop's shortest run between two seams, wherever the file begins — and
  the file's two ends are its own: 4 ms each, laid over the finished
  loop, so one that reaches a seam's fade fades that too
  (`src/headless/pocket_loop_file.h`, tests (i)). No file of the corpus
  was touched by it: a region's start must lie from 22 to 38 ms before
  a Q line to be, and of the eleven regions six start on a line and the
  nearest of the rest 75 ms before one.
- **A cell with no stroke to read stood on a sound, not half way, when
  no part of the way is between the sounds** (`ring_between_share` 0):
  on the long sound or the short by the last bit of a division. It
  stands half way at any share. Such a cell is one the band is silent
  in. A bar of kicks alone is one on the made takes; a bar of kicks and
  snares is not, the snare's crack being a stroke in the top band; nor
  is a made roll of 33 strokes 30 ms apart, of which 21 are found and
  the gaps between them read.
- **A take refused once its sounds counted said nothing of them.** The
  refusal left the measurement before the sounds were written to it,
  and the rig's cell table read "one sound, its two lots at 0.0 and
  0.0 dB". The sounds are published when they are read. The made take:
  one figure for the right hand in every bar, on the ride in 24 bars of
  40 that no rule picks, the kick and the snare thrown afresh in each.
  Its cells are 2.20 times as alike as chance by their strokes (0.50
  against 0.23) and 1.96 times once their sounds count (0.35 against
  0.18); under a groove floor between the two it is a groove by its
  strokes and is refused at the second forming, saying it holds two
  sounds at −30.0 and −14.9 dB. A take refused before any cell stood in
  a place has no sound read, and its table says so — the refused kit's,
  20260922-04, among them.
- A take is turned to its sounds once, and the code now refuses to
  build otherwise; the rig's own description said the owner's file
  begins at the Q line, where it begins a lead before it.

The same review made three points on the stock effects, which are not
this document's: session_view.md, the effects bar.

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
waits for it — until the owner says how many bars it is
(design_language.md Q23). This case gives that count its number: the
bars Pocket counted.

Playing with no repeat at all — free time — gives no bar. Nothing is
picked, and the verdict says so.

---

## 5. What you see and press

One switch, a verdict, two controls — the shape the Master & Release
brief asks of a finishing tool (mastering.md: near one-click; editing
is the part to design away).

- **The chip.** `◎` on the node's rail, beside the align chip
  (mic_align.md §7) — a glyph, at a plain chip's width: a group's rail
  had no room for the word (the rail grew 32px for it). Lit = pick by
  itself; its tooltip carries the Length and the last verdict. Its menu: **Pick now**, and
  the Length, in Qs.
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
| `pocketPick(uuid, index?, length?)` — as built, `index` 0 is the best; another index is that candidate (Another, P2) | bool — the candidate applied as one region edit; false when refused (nothing committed, not one take, a live take, no candidate, a take off the Q grid) or when the region already is that candidate |
| `getPocketReport(uuid, length?)` | read — per cell: groove, lean, scatter, score; the candidates with their pieces, spread and seams; which candidate the stored region matches, if any (`playing`, −1 for none) |

The report is derived from the take and cached, never saved: measured
again on demand. A newer measurement may order the candidates
differently; a region already set never changes by itself.

**Walls the build will meet:**

- ~~**A group's seams are hard cuts today**~~ — built (P1, the first
  piece): kernel.md §2, "A stack's seams". On the audio thread it costs
  one window lookup per run, and in a window (4 ms a seam) each leaf
  reads its content twice; nothing allocates.
- **A new take is refused under the group's region** (`newTake`: an
  active map above a slot refuses it, takes.md §2). After a pick, ● on
  the kit does nothing but say so. Playing it again is Q-P5.
- **A trimmed first take is saved as its loop.** At the arm of the
  next thing the definer collapses to its region (composition.md §5),
  and the mirror rewrites its file as that region alone: the cut
  material is undo state, not session state (`writeTakeWav`,
  `src/session_io.cc`; projects.md Rule 3). Reopened, a three-minute
  first take is its four bars — no Another, no Longer, and no example
  of a first-take choice for the pocket log (§5) to keep. Q-P9.
- ~~**The worker and the take's storage.**~~ — met (P1): the message
  thread copies the take's mono sum before the worker starts, so the
  worker reads nothing the engine owns. When the measurement lands,
  the tick checks again that the take is the same take, that nothing
  set a region meanwhile, and that no take is live, before it commits
  the pick as one undo step.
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
| **P0** | The rig: the measurement and the choice, run offline over a project's long takes; the report printed; the candidates written as WAVs. **Built for a take over an existing Q** (2026-11-26): `CelestrianPocketRig`, a console tool of its own — the pure module, a WAV reader and the survey's JSON, no engine | judge picks by ear, and tune §3.8, before anything is in the app | a few real long takes |
| **P1** | Pocket with Q: the fact, the verbs, picking by itself, the chip, the verdict; **the group's seam fade**. **Built 2026-12-09** | play a long take over a loop and get the pick (§1.1) | P0 |
| **P2** | The strip, Another, Shorter / Longer, the pocket log | see why, and choose between candidates | P1 |
| **P3** | Q as a bar of the definer's loop (design_language.md Q23). **Built 2026-12-31** | arm and stop on bars of a long first loop | — |
| **P4** | Pocket without Q: the bar finder, the first-take pick | start a song from three minutes of drums (§1.2) | P1, P3 |
| **P5** | Measuring while you play; landing on the Q line; one loop per groove as pads; a loop that ends in a fill | — | Q-P7; station.md S1 for the pads |

P0 comes first because the scoring is the risk: whether the pick is the
loop you would have chosen can only be heard.

### 9.1 The corpus (surveyed 2026-11-26)

The owner's 28 real projects, copied to `mastering/corpus/sessions`
(git-ignored) and read by `scripts/pocket_survey.mjs` — read-only, from
each `session.json` and the headers of its WAVs. A **unit** is a group
recorded as one take, or a lone audio track. An **example** is a unit
that stores a region shorter than its take: "chose this out of that".

| | |
|---|---|
| units | 50, of them 22 kits (a "Drums" group of five mics) |
| examples | 37, of them 16 kits; 2 spliced by hand (neither a kit) |
| every take a session names has its WAV | yes |
| kit examples drawn over an existing Q | 11 |
| kit examples that are a trimmed first take, never built on | 5 — the whole take survives (§4's case) |
| kits that are a first take cut down and locked | 3 — only the loop is left (Q-P9) |

What the hand-made kit regions say against this design. The owner: do
not over-index on them — they were made by hand, in the editor he
dislikes, for reasons a measurement cannot see.

- **Five of the eleven start off the Q line** — 1Q from 16.616Q, 5Q
  from 41.929Q, 2Q from 83.568Q. The length is whole Qs; the start is
  anywhere. §3's cells on Q lines, with a lead of a few ms, cannot make
  these — and need not: the owner calls them outliers, and a pick
  starts and ends on Q lines (Q-P10).
- **Q is often a whole loop, not a bar.** In a third of the projects Q
  is 10 s to 44 s, most often because the drums came first and their
  trimmed loop became Q (§4, Q-P6). The lengths chosen over an existing
  Q were 1, 1, 1, 1, 1, 2, 4, 4, 4, 5 and 8Q; in seconds the kit loops
  run from 2 s to 44 s, about 10 s in the middle. A default of 4Q fits
  neither a long Q nor the commonest choice. Nor is ten seconds the
  aim: the regions are short because a longer good stretch was hard to
  find by hand, and Pocket is to find 15 to 20 s (Q-P11).
- **Playing it again is a second kit.** Four projects hold two Drums
  groups, one muted or left whole (Q-P5).

**P0 holds Pocket to these**, the eleven drawn over an existing Q
first. The owner (2026-11-26): the case that starts with drums *"is
going to be tricky"*, and *"probably it's easier if I already have a Q
(a bass track or even an existing short scratch drum loop) and then I
play a drum performance of a few minutes and we are trying to find a
good loopable section."* For each kit example: where the owner's
own region ranks among Pocket's candidates, and both bounced for a
blind A/B where they differ; the result kept in a scoreboard stamped
with the measurement's version, so a change to §3.8 cannot make things
worse unnoticed. The pocket log (§5) adds rows as he plays. It is a
check and a tiebreaker for the weights, not the definition of best.

**The scoreboard.** One row per measurement version, from one run of
the rig over the eleven kits drawn over an existing Q:

```bash
node scripts/pocket_survey.mjs mastering/corpus/sessions --json mastering/corpus/pocket_survey.json
```

```bash
./build/CelestrianPocketRig_artefacts/Debug/CelestrianPocketRig --survey mastering/corpus/pocket_survey.json --out mastering/corpus/pocket_rig --cells
```

Each run leaves `scoreboard_v<version>_<stamp>.json` (per kit: the
candidates, the owner's region scored and where it stands, the times),
a summary, and in `wavs_v<version>_<stamp>/` three WAVs per kit, each
looped twice — the owner's region and Pocket's best of that length as
`…_own_length_A` and `…_B`, and Pocket's best at 15–20 s as
`…_long_<n>Q`. The owner's region is heard as the app plays it, in
place: from the Q line inside it and round, wherever its edges lie (a
region from 16.6Q to 17.6Q is heard from 17Q). Until the run of
2026-12-03 16:01 it was written from its left edge, so four of the ten
began part-way through the phrase. Its file begins 30 ms before that
line — the longest lead, and what the loop plays there — so it has
faded in before its first downbeat, as a pick's file has, which is cut
a lead before its line; until v6's run it began on the line, and the
fade-in lay over the downbeat. Each seam in them is smoothed as the
engine's seam fade would smooth it (kernel.md §2) — over 4 ms,
shortened only where two seams of the loop lie closer than two fades —
and each file fades in and out over 4 ms of its own, laid over the
finished loop, wherever it begins (§3.8, after v6). Which of A and B
is whose is in
`blind_key_v<version>_<stamp>.txt`, beside that folder and not in it,
and is thrown afresh for every run: a key read once gives nothing away
about the next. Every file carries the version and the stamp, so no run
writes over another. The WAVs and the measurement hear the mics summed
as the project sets them — each at its gain, polarity and alignment,
muted ones left out; the mics' own effects are not run (§3.1). A kit
whose take holds no loop of the owner's length is left out of the
counts of where his region stands. A kit left as played for holding no
groove is left out of every count: its record holds what it was refused
by and where his region lies, and neither is judged. The rig
is built with `cmake --build build --target CelestrianPocketRig`; its
times are fair only from a Release build. All of it is under
`mastering/corpus/`, which git
ignores. A cost is in ms-equivalent per Q, lower is better; **it says
what the measurement prefers, never how a loop sounds.**

| | v1 · 2026-11-26 |
|---|---|
| kits measured | 11 of 11; the groove played most holds 10 to 82 cells, and 7 to 34 cells a take are odd (the silence before and after the playing among them) |
| the 15–20 s pick | 2Q to 12Q, 15.2 s to 20.3 s; 5 unbroken runs, 6 spliced (two or three pieces); spread ±7 to ±12 ms, ±9 in the middle; 5 with every seam clean, 3 clean by §3.7's whole rule; the others name a ringing step (3), a lean step (2), a sliced hit (1) |
| the owner's region, as whole cells | Pocket's own best loop of that length for 1 kit of 11 — and that one is a region drawn off the Q line; it holds a cell Pocket never chooses for 4; it costs 1.0 to 3.6 times Pocket's best per Q, 1.5 in the middle |
| …among the take's unbroken runs of its length | in the cheapest quarter for 5 kits, the cheapest half for 7 |
| …among the loops Pocket could set (one per first cell) | in the cheapest quarter for 3 kits, the cheapest half for 4 |
| regions that start off the Q line | 5 of 11, scored as the nearest whole cells: a rough stand-in, not his region |
| time to measure | 99 to 130 ms of processor time per six minutes of take, over two runs (a Release build, on a machine other work was saturating); with the rig's own summing scaled to eight mics, 165 to 340 ms — within §3.8's 250 ms for 6 kits of 11 in one run and 9 in the next. Not yet timed on a quiet machine. Choosing: 45 ms at most |
| judged by ear | **no** |

Pocket and the owner disagree on ten kits of eleven. That is what the
scoreboard is for and proves nothing yet: the weights of §3.8 have not
been heard, his regions were drawn for reasons a measurement cannot
see, and five of them cannot be made of whole cells at all. The WAVs
are there to settle it.

**v1 was wrong** (§3.8, what the review changed): its row above stands
as a record, not as a reading of the kits. The same eleven under the
mended measurement, run `20261203-011934`:

| | v2 · 2026-12-03 |
|---|---|
| kits measured | 11 of 11, each mic at its own gain, polarity and alignment (all eleven are at unity, unmuted and unaligned, so v1 heard the same sum). 5 to 12 hits a second. The groove played most holds 9 to 72 cells; 8 to 41 cells a take are odd — 4 cells in 10 in the middle, and up to 7 in 10 |
| a groove at all | 10 of 11: cells a pattern apart are 1.6 to 4.5 times as alike as chance gives. **20260922-04 reads 1.03 — no groove found**; it still gets its least bad loop, and its verdict says so |
| the 15–20 s pick | 2Q to 12Q, 15.2 s to 20.3 s; 6 unbroken runs, 5 spliced (two, two, two, three and five pieces); spread ±8 to ±14 ms, ±10 in the middle; 6 of the ten with a groove have every seam clean, **1 is clean by §3.7's whole rule** (the others' spread is over 10 ms); the rest name a ringing step (3) or a lean step (1) |
| against v1's pick | the same loop for 2 kits (20260915-01, 20261001-01 muted), another for 9 |
| the owner's region, as whole cells | Pocket's own best loop of that length for none; among the first three for 2; it holds a cell Pocket never chooses for 4; it costs 1.1 to 6.4 times Pocket's best per Q, 2.4 in the middle |
| …among the unbroken runs Pocket may choose | in the cheapest quarter for 4 kits, and no more in the cheapest half. v1 counted every run of the take, the silent and the odd among them, which flattered his |
| …among the loops Pocket could set (one per first cell) | in the cheapest quarter for 4 kits, and no more in the cheapest half |
| regions that start off the Q line | 5 of 11, as before |
| time to measure | 49 to 81 ms of processor time per six minutes of take; with the rig's own summing scaled to eight mics, 64 to 157 ms — within 250 ms for 11 of 11, in one run. Choosing: under 1 ms at these lengths (26 to 116 cells); 0.2 to 0.8 s on made takes of 600 to 720 cells |
| judged by ear | **no** |

v2 agrees with the owner no more than v1 did — his region costs 2.4
times Pocket's best in the middle, where v1 said 1.5 — and that is no
mark against either: some of v1's agreement came from what it counted.
What the row does say is where to listen first. Close to half of a real
take's cells read as odd, so the longer picks are heavily spliced —
20261024-01's twelve cells come from five places in the take — and
whether `alike` (0.75) is too strict for a drummer still learning can
only be heard. And one kit reads as no groove at all: either its
playing does not repeat by Q, or the floor (1.4) is wrong for it.

**v3** is v2 with that one kit left as played (§3.8, what v3 changed).
Run `20261203-110902`:

| | v3 · 2026-12-03 |
|---|---|
| a groove at all | 10 of 11, as v2. **20260922-04 (1.03 times chance) is left as played**: no loop is picked from it, and his region in it — five cells, starting off the Q line at 41.93Q — is not scored |
| the ten with a groove | the same as v2 to the last candidate, cost and standing: the pick, the three candidates at each length, his region's score |
| the 15–20 s pick | 2Q to 12Q, 15.2 s to 20.3 s; 6 unbroken runs, 4 spliced (two, two, two and five pieces); spread ±8 to ±14 ms, ±10 in the middle; 6 with every seam clean, 1 clean by §3.7's whole rule; the rest name a ringing step (3) or a lean step (1) |
| the owner's region, as whole cells | Pocket's own best loop of that length for none of the ten; among the first three for 2; it holds a cell Pocket never chooses for 4; it costs 1.1 to 6.4 times Pocket's best per Q, 2.2 in the middle |
| …among the unbroken runs, and the loops, Pocket may choose | in the cheapest quarter for 4 kits of the ten, and no more in the cheapest half |
| regions that start off the Q line | 4 of the ten; the fifth is the kit left as played |
| time to measure | 54 to 79 ms of processor time per six minutes of take; scaled to eight mics, 72 to 135 ms — within 250 ms for 10 of 10. Choosing: under 1 ms |
| judged by ear | **no** |

**v4** lays each hit by its cell's lean (§3.8, what v4 changed). Run
`20261203-141941`:

| | v4 · 2026-12-03 |
|---|---|
| a groove at all | 10 of 11, as v3; 20260922-04 is still left as played |
| against v3, on the ten | the same hits, places and grooves. A quarter to two thirds of a take's cells cost differently, 255 of 560 in all: a leaning cell's hits are laid where v3 missed them, and an odd cell that was too thin to measure now is, and reads dearer — by up to 69 |
| the 15–20 s pick | the same cells as v3 for 9. **20260910-01's moved** from 13–15 + 18–19 to 18–19 + 22–24 (±11 ms to ±9). 2Q to 12Q, 15.2 s to 20.3 s; 6 unbroken runs, 4 spliced (two, two, two and five pieces); spread ±8 to ±14 ms, ±10 in the middle; 6 with every seam clean, 2 clean by §3.7's whole rule; the rest name a ringing step (3) or a lean step (1) |
| the owner's region, as whole cells | Pocket's own best loop of that length for none of the ten; among the first three for 2; it holds a cell Pocket never chooses for 4; it costs 1.1 to 7.7 times Pocket's best per Q, 2.2 in the middle. Two moved far: 20261107-01 from 4.5 times to 2.7, 20260820-04 from 6.4 to 7.7 |
| …among the unbroken runs, and the loops, Pocket may choose | in the cheapest quarter for 4 kits of the ten, the cheapest half for 5 |
| regions that start off the Q line | 4 of the ten, as v3 |
| time to measure | 53 to 75 ms of processor time per six minutes of take — what holds every cell against every other, 2 to 9 % of the time at these lengths, now scaled by the square; scaled to eight mics, 70 to 145 ms — within 250 ms for 10 of 10. Choosing: under 1 ms |
| the WAVs | start and end in silence: the loudest first sample of the v3 files was −37 dB, of these −123 dB |
| judged by ear | **no** |

**The owner listened to the v4 run** (2026-12-03, three files). Two of
the three he marked down were his own regions, and one of those was
being played from its left edge, part-way through the phrase — mended
in the rig (above). The third was Pocket's: 20260910-01's pick mixed
the ride with the hi-hat. **v5** reads what a cell is played on (§3.8,
what v5 changed). Run `20261203-164249`, held against v4's run
`20261203-160101`:

| | v5 · 2026-12-03 |
|---|---|
| a groove at all | 10 of 11, as v4; 20260922-04 is still left as played |
| one sound or two | **five kits read one sound in every band** and are v4's to the last hit, place, cost and candidate: 20260820-02, 20260820-04, 20260929-01 and both of 20261001-01. **Five read two** in the top band and the mid band both — lots 9 to 12 dB apart on top, 7 to 11 in the mid: 20260910-01, 20260915-01, 20261018-01, 20261024-01, 20261107-01. No kit reads two in the low band |
| 20260910-01, the take he named | **two grooves where v4 read one of 36**: 27 cells on the short sound and 7 on the long (21, 23, 25–27, 29, 31; four more of that stretch are odd, and cell 24 reads between the two and is held with the short). The 15–20 s pick is **18–19 + 42–44**, every cell on the short sound, where v4's was 18–19 + 22–24. The 8Q pick he heard is now 10–11 + 14–15 + 18–19 + 42–43, the same. Another steps to the long sound's groove (Q-P2): 21 + 23 + 25–26 + 29, at 44 a Q with an 18 dB ringing step — dear, since that groove has seven cells to choose from |
| the other four | **20261024-01**: grooves of 60, 7 and 4 where v4 read 53 and 22. The four are cells 36–38 and 40, on the long sound; v4 held 36 and 37 in one place with some twenty short-sound cells further on, which now stand with the main groove. v4's pick took no long-sound cell; the new one, 70–73 + 81 + 83–85 + 104–107, has clean seams where v4's had a 7 dB step, and uses cells v4 kept in the other groove. **20260915-01**: 5 and 3 where v4 read 9 (five on the long sound, 18–22; three on the short). **20261107-01**: one groove of 20 (22): two long-sound cells at the take's end are now odd. **20261018-01**: one groove of 22 (21), and the same pick |
| picks that moved without crossing sounds | on 20260915-01 (19–21 at 30.4 a Q, a 13 dB ringing step at the wrap, where v4's 18–19 + 21 was clean at 26.0) and 20261107-01 (7–8 at 24.1, a 10 dB step, where v4's 21–22 was clean at 22.1) neither pick crossed sounds before or does now, and each new pick has a seam the verdict names where the old had none. Two things changed under them and were not told apart: cells of one sound whose rings differ by a few dB stand a little apart and read a few hundredths less alike (20260915-01's cell 18 went from 0.67 to 0.64, its cell 20 from 0.64 to 0.68), and a place that lost its other-sound cells has another usual cell. **Whether these two are worse picks is the first thing to listen for** |
| the 15–20 s pick | the same cells as v4 for 6. 2Q to 12Q, 15.2 s to 20.3 s; 7 unbroken runs, 3 spliced (two, two and four pieces); spread ±8 to ±14 ms, ±10 in the middle; 5 with every seam clean, 2 clean by §3.7's whole rule; the rest name a ringing step (5) |
| odd cells | 8 to 45 a take, 217 in all (v4: 209) |
| the owner's region, as whole cells | Pocket's own best loop of that length for none of the ten; among the first three for 2; it holds a cell Pocket never chooses for 4; it costs 1.1 to 7.7 times Pocket's best per Q, 2.2 in the middle |
| …among the unbroken runs, and the loops, Pocket may choose | among the runs: the cheapest quarter for 4 kits of the ten, the cheapest half for 5; among the loops: 3 and 5 |
| time to measure | 64 to 101 ms of processor time per six minutes of take (v4's run: 53 to 75, on the same machine, not a quiet one — how much of the rise is the ring was not separated); scaled to eight mics, 83 to 157 ms — within 250 ms for 10 of 10. Choosing: 1 ms at most |
| judged by ear | **no** — not the new picks, and not whether the two sounds Pocket reads in five kits are two sounds to him |

**v6** reads the two sounds among the cells that stand in a place, and
puts a cell on one sound wholly (§3.8, what v6 changed). Run
`20261203-194331`, held against v4's run `20261203-160101` and v5's
above. v5's row stands as a record: its picks are not this
measurement's.

| | v6 · 2026-12-03 |
|---|---|
| a groove at all | 10 of 11, as v5; 20260922-04 is still left as played |
| one sound or two | **six kits read one sound in every band** and are v4's to the last hit, place, cost and candidate: v5's five and **20261018-01**, whose top band's two lots now stand 4 dB apart (−21.5 and −17.5). **Four read two, in the top band only**: 20260910-01 (−29.6 and −18.4 dB), 20260915-01 (−30.0 and −19.2), 20261024-01 (−29.9 and −19.5) — each a full turn — and 20261107-01 (−30.0 and −23.6: 6.4 dB apart, 0.29 of a turn). No kit reads two in the mid band, where v5 read all five so |
| 20260910-01, the take he named | still two grooves: 27 cells on the short sound and **9 on the long** (21–23, 26–30, 32; 25 and 31 are odd). Cell 24 rings −24.4 dB, in the middle fifth, and stands a third of the way to the long sound; it is held with the short one's groove and no pick takes it. The 15–20 s pick is **18–19 + 42–44**, as v5's, every cell on the short sound; the 8Q pick is 10–11 + 14–15 + 18–19 + 42–43, as v5's. Another steps to the long sound's groove (Q-P2): **23 + 26–29**, at 30.2 a Q with a 17 ms lean step — where v5's, from seven cells, cost 44 with an 18 dB ringing step |
| 20260915-01 | **v4's pick did not come back.** Grooves of 5 and 3, as v5; the pick is 19–21 (30.5 a Q, a 13 dB ringing step at the wrap), as v5's, where v4's was 18–19 + 21, clean at 26.0. The cause is the parting, not how a cell was laid between the sounds: under v4 cell 24, on the short sound, stood in one place with 18–22, on the long. Cell 24 is odd now; without it that place has five cells and other usual places; cell 18's head leans 39 ms ahead where it leaned none (38 of its hits are laid, of 45 before), and v4's wrap from 21 to 18 now carries that step. Cells 19, 20 and 21 cost less than under v4 (12.9, 50.3 and 13.4, from 14.9, 58.0 and 16.8) and 18 more (40.7 from 37.7) |
| 20261107-01 | **nor did this one.** One groove of 23 (v4: 22; v5: 20), 12 odd. The pick is 29–30 (26.5 a Q, seams clean) where v4's was 21–22 (22.1, clean) and v5's 7–8. The take's last seven cells, 28–34, ring longer on top than the 28 before them, which all read −30 dB. Every pair among those 28 is exactly as alike as under v4; the seven are a tenth less like them in the top band. That is enough to form this take's places elsewhere — its cells a pattern apart are 0.29 alike — and five cells of v4's groove are odd now (19, 21, 22, 24, 28), 21–22 among them, and six that were odd are in it (2, 11, 12, 20, 25, 26). The places hold as v4's at a turn of 0.11 and have moved by 0.29 (tried by the gap under which two lots are one sound: 6.0 dB and 5) |
| 20261024-01 | grooves of 60, 7 and 4, as v5. The pick is 70–73 + 81 + 83–85 + 94–96 + 104, with an 11 dB ringing step from 85 to 94, where v5's ended 104–107 with clean seams. Both cost 18.6 a Q; every one of those cells is in the same place and on the same sound in both, and their costs moved by 2 or 3 |
| the 15–20 s pick | the same cells as v4 for 6, as v5 for 8. 2Q to 12Q, 15.2 s to 20.3 s; 7 unbroken runs, 3 spliced (two, two and five pieces); spread ±8 to ±14 ms, ±10 in the middle; 5 with every seam clean, 1 clean by §3.7's whole rule; the rest name a ringing step (4) or a lean step (1) |
| odd cells | 8 to 45 a take, 213 in all (v4: 209; v5: 217) |
| the owner's region, as whole cells | Pocket's own best loop of that length for none of the ten; among the first three for 2; it holds a cell Pocket never chooses for 4; it costs 1.1 to 7.7 times Pocket's best per Q, 2.2 in the middle |
| …among the unbroken runs, and the loops, Pocket may choose | among the runs: the cheapest quarter for 4 kits of the ten, and no more in the cheapest half; among the loops: 3 and 4 |
| time to measure | 68 to 130 ms of processor time per six minutes of take, on a machine other work was using; scaled to eight mics, 90 to 149 ms — within 250 ms for 10 of 10. A take of two sounds forms its places twice. Choosing: 1 ms at most |
| the WAVs | his region's file begins 30 ms before its Q line (above); A and B are thrown afresh |
| judged by ear | **no**. The first things to listen for: whether 20260915-01's and 20261107-01's picks are worse than v4's, which are in v4's run; and whether the last bars of 20261107-01 are another sound to him at all |

**20260922-04 has a groove, and it is not on the Q's lines.** The owner
listened to the take (2026-12-03): its first half is experiments that
settle on nothing, and about its last half is one clear groove — which
is where his region lies. Pocket reads the take as chance: a cell and
the next are 0.06 alike in the middle, and no length up to 16Q does
better; its Q is 1.47 s.

A probe apart from Pocket's measurement says why (one onset curve of the
summed kit, held against itself at every lag, not only at whole Qs; a
scratch script, not in the repository). The last half comes round every
2.43 s — 1.65Q — and again at twice that. Held against itself that far
on it reads 0.30; a whole Q on, 0.12; four, six and seven Qs on, nothing.
The same probe on 20261024-01, whose Q is 1.46 s, finds that kit's
strongest periods at 1.00Q, 0.51Q, 2.01Q and 1.50Q. So the first half
hides nothing: no Q line of this take falls on the same part of the bar
twice running, and whole-Q cells cannot hold its groove. His 5Q region
is three of those bars to within about a percent.

The project holds this kit and nothing else, and its Q was not drawn
from it. Where a lone kit's region set Q (the Q13 re-trim), the region
is exactly 1Q and the take some fraction of Qs — four of the corpus's
projects are so. Here the take is 56.00Q and the region 5.00Q: a take
ends on a Q line only when Q is there as it is played, so something
1.47 s long set Q before this take and has since been deleted (Q
survives its creator, recording.md), leaving no audio behind. The take
was recorded over a Q and not played to it. The survey counts a take as
played over a Q when it is a whole number of Q long, which let this one
in; it belongs with the takes that have no Q (§4). What Pocket should
say of such a take meanwhile is open (Q-P13).

The survey also found 35 WAVs in the projects that no track names —
some thirty minutes of audio, apparently takes of deleted tracks. Not
Pocket's business; noted for projects.md.

---

## 10. What will pin it

The first three are pinned for the case with Q by
`tests/pocket_tests.cc` (`--category=Pocket`), on the made takes of
`tests/pocket_made_takes.h`; the rest wait for P1.

- **Made takes with a known answer** (C++, on the pure module): a
  programmed pattern in three bands with a planted best stretch, a
  planted flub, a planted crash across a line, a lean that steps, and,
  for §4, a drifting tempo. Patterns in 3, 4, 5 and 7 to the cell, and
  swung. For what a cell is played on: the same bar on a ride and on a
  hi-hat — as one stretch after another (two grooves, a pick on one
  sound, Another on the other), with the hi-hat coming back for a bar
  now and then (still two), and bar about (one groove, a figure of
  two); and what is no second sound — a take on one sound, read to the
  last cost as with the ring left out; a room that hisses louder in
  half the take; a crash on every fourth one; bars that drop hats;
  three unlike bars of crashes at the end. A hi-hat held tighter in some
  bars than in others beside a ride: every pair of cells on one sound is
  as alike as with the ring left out. The same open hi-hat with its
  strokes 99 ms and 101 ms apart rings the same.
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
- **Lengths** are whole Qs. Shorter / Longer halve and double; any
  other count is set on the chip.
- **Under Record** (station.md §3) a pick is a region edit like any
  other. How a region edit is written into the song is S1's question.
- **Playing it again** (Q-P5).
- **A soft stroke inside a louder one's ring** — a ghost note straight
  after an accent, in the same band — is softer than the held level and
  is not read (§3.2). It neither helps nor hurts a cell.
- **A second kick close behind a harder one** is that same limit where
  it costs most: the low band's held level falls slowest, 40 dB a
  second. A kick at half the level of the one before it is read from
  about 200 ms behind it, and not at a sixteenth's distance at 120 BPM
  (125 ms); on the made kick an equal one is lost within 100 ms, where
  the first one's ring cancels part of it. A faster fall reads them and
  reads the ring too — at 100 dB a second the made take's 32 kicks read
  as 48 hits — which is the fault v2 was made to mend. To be listened
  for on a take with doubled kicks; none of the eleven kits was looked
  at for them.
- **One band alone, struck faster than every 60 ms or so.** The
  fingerprint's blur runs such strokes into a ridge, a cell slid along
  its Q is then nearly as alike as one that is not, and no playing
  however steady clears the floor: sixteen hats to a 1 s Q, each within
  4 ms, read 0.99 alike against a chance of 0.90 — 1.1 times, where a
  groove needs 1.4 — and are left as "no groove found". Twelve hats to
  the second pass (1.44), and the same sixteen with a kick and a snare
  beside them read 3.2. No take whose chance is over 0.71 can pass.
- **What the right hand is on** is read by one thing only: whether a
  band empties between its strokes (§3.3, the ring). What that leaves:
  - **Two sounds that both ring, or both stop.** A ride against an open
    hi-hat, a closed hi-hat against a rim: nearer than 5 dB in the ring,
    they are one sound, and a pick may cross between them as v4's did.
  - **Three sounds in one band** are read as two: the rings are parted
    in two lots, and the third falls in with the nearer.
  - **Strokes closer than their own dying away.** A ring is read up to
    the band's next stroke, so fast strokes have less time to fall and
    read longer than slow ones on the same cymbal. A made take on one
    half-open hi-hat (35 ms to fall to 1/e), twenty bars in eighths and
    twenty in sixteenths at a 1 s Q, reads −25.8 and −10.1 dB: two
    sounds, two grooves of twenty. By their strokes alone the forty bars
    are one place, 0.93 alike, and a pick splices eighths with
    sixteenths. So the misreading parts what a pick should arguably not
    mix; it is a misreading all the same, and a take whose right hand
    doubles for a bar now and then may lose those bars. The level at a
    fixed time after the stroke does not mend it — tried on
    20260910-01, it tells its ride from its hi-hat by 2 or 3 dB
    (§3.8). A rate of fall, dB a second over the gap, is untried.
  - **One sound that changes little by little** is cut in two where its
    cells part best. A made hi-hat opened evenly over forty bars, from
    12 ms to 75 ms, reads lots at −28.7 and −16.3 dB, fully two sounds,
    and grooves of 22 and 18 with the cut between bars 17 and 18. No
    test for "really two" is built. The ring's floor piles the closed
    bars at −30 dB (twelve of the forty), which draws the lower lot
    tight: the two lots stand 2.4 times their summed spreads apart,
    where two true sounds 10 dB apart read 2.5 if each scatters by 2 dB
    and 2.0 if by 2.5. A test strict enough to refuse this take would
    refuse a ride beside a loosely held hi-hat, which is the complaint
    v5 was built for. The cut costs a pick little — it keeps to bars
    that ring alike — and each groove has fewer cells to choose from.
  - **A cell with no stroke to read in a band** — the band silent in
    it, or every stroke of it followed within 40 ms — stands half way
    between the two sounds, whatever share of the way is between them,
    and what strokes it has there are alike to each in part. No made
    roll is such a cell: of 33 strokes 30 ms apart 21 are found, and
    the gaps between them are read (§3.8, after v6).
  - **A groove by its strokes that is none once its sounds count.** The
    places are formed by the strokes alone, and again with each cell
    turned to its sound; a take that clears the groove floor the first
    time and not the second is left as played, and its measurement says
    which two sounds parted it. No corpus kit does, nor any made take
    at the starting values; one made take does under a groove floor set
    for it (§3.8, after v6). Whether such a take should be picked from
    by its strokes alone has not been put to the owner.
  - **A fill you play the same way, on another sound,** is a place of
    its groove only when it comes often enough: places on different
    sounds need a quarter of each one's successions between them, which
    a fill every fifth cell meets where the pattern is one cell, and
    every eighth where it is two. Rarer, it is a groove of its own, and
    no pick of the main groove holds it; under v4 it was a place of the
    groove however rare (§3.3). No corpus kit or test shows the case.
  - **The mics summed.** The ring is read in the sum, as everything
    else is (§3.1). On the overheads alone the ride and the hi-hat of
    20260910-01 stand further apart than in the sum; reading a mic by
    itself is not built.
  - **A cell between the two** — half its strokes on each, or a few
    ride strokes in a hi-hat bar — is on the nearer sound wholly unless
    its ring falls in the middle fifth of the way, and there it is
    alike to both in part. In 20260910-01 cell 24, inside the stretch
    that rings on, reads 5 dB off the one sound and 6 off the other,
    stands a third of the way to the long one and is held with the
    short one's groove; no pick takes it. Nobody has listened to what
    it is. A cell a hair to either side of that fifth is on one sound
    as wholly as any other: the edge is as sharp as the fifth is
    narrow.
  - **Two sounds a little apart move a loose take's places.** Lots 5 to
    10 dB apart turn the cells in part. In 20261107-01 a turn of 0.29
    — its last seven cells a tenth less like the rest in the top band
    — formed the take's places elsewhere and moved its pick (§9.1). At
    0.11 nothing moved. Whether those bars are another sound to the ear
    is unheard; where the gap that counts as one sound should stand
    (5 dB) is that question.
  - **A place parted by sound is a smaller place.** Its usual places
    are found among fewer cells, and a cell's lean and cost with them.
    In 20260915-01 the long sound's place lost one short-sound cell and
    v4's clean pick became a dearer one with a seam the verdict names
    (§9.1).
- **A take with no low drum** still shows low hits where its loud
  strokes land: the low band is read from a thinned signal, and what is
  far above it leaks in. They sit on real strokes, so they do no harm
  to timing; the low band says nothing true about such a take.
- **A cell that leans 20 ms or more under close hats** gives its last
  hat to the cell that follows (a hit within 40 ms before a line counts
  with the next cell), and reads some 9 ms more scattered than it is.
- **2048 cells.** A longer take is refused, and says so (§3.7).
- **A take with no groove on Q** is left as played (§3.3). Pocket looks
  for a groove on the Q's lines and nowhere else, so playing that comes
  round at a length of its own reads as no groove: 20260922-04 does, and
  to the ear its last half is a clear groove (§9.1). Pocket cannot yet
  tell that from playing that does not come round at all, and "no groove
  found" is said of both (Q-P13).
- **The groove floor is asked of the take as a whole.** A groove held
  for only part of a take is read with the rest of it, so it has to be
  that much stronger to clear the floor. No corpus kit shows this.

---

## 12. Rulings (Q-P1–Q-P4, Q-P10–Q-P12), and what is open

Each question was put as a situation in bars. The four were put
together, each with its recommendation, and accepted together.

| # | Question, as a scenario | Recommendation | Ruling |
|---|---|---|---|
| Q-P1 | How long is the pick? *You play 168Q. The tightest material is 57–59 with 71; there is also a clean, slightly looser 8Q run at 100–107.* | **The Length on the chip**, 4Q by default; Shorter / Longer afterwards. | **As recommended** (2026-11-19). Not the longest loop that is still tight. |
| Q-P2 | Two grooves in one take. *Groove A for cells 1–40, B for 41–120, A again to the end.* | **The best loop of the groove you played most**; Another steps to the other groove. | **As recommended** (2026-11-19). One loop per groove as pads is for later (§11). |
| Q-P3 | Fills. *Cells 57–59 are groove; 60 is a clean fill into a crash.* | **Groove only for now**: 57–59 + 71. | **As recommended** (2026-11-19). Not a fill kept as the loop's last cell. |
| Q-P4 | Nothing clean. *The whole take is loose; the best 4Q has a 14 ms lean step at its wrap.* | **Still pick the least bad**, and the verdict names the worst seam. | **As recommended** (2026-11-19). Not the whole take left looping. |
| Q-P10 | Where a pick may start. *Q is 10 s. The best ten seconds of your take run from 6 s into one Q to 6 s into the next.* Five of the owner's eleven kit regions start off the Q line (§9.1). | **Anywhere**: whole Qs long, starting wherever the stretch is best. | **On Q lines** (2026-11-26). The owner: *"the cases where the start was not on a Q boundary are outliers IMO, it's fine if the auto selection plugin only considers options that start and end on a clean Q boundary (though it should consider cutting out entire Qs where the performance is bad)."* §3 stands as written: whole cells, and splices that drop the bad ones. |
| Q-P11 | How long a loop to aim for; amends Q-P1's default. *The corpus's kit loops are about 10 s in the middle, and 1Q is the commonest choice.* | **About ten seconds** by default. | **15 to 20 seconds** (2026-11-26). The owner: *"I do think in general 10 seconds is too short. Ideally the drum loop is longer than that, I would say closer to 15-20 seconds would be ideal. The main reason lots of them are only 10 seconds is I am still learning drums … so sometimes it's tough to find a good section. Hopefully this tool will actually allow us to find longer loops! that's the goal."* The default Length is the whole number of Qs that lands the loop in 15–20 s — the nearest to it when none does, never under 1Q. The Length on the chip is still his. His hand-made regions are a floor for Pocket, not its target. |
| Q-P12 | No groove at all. *You play 56Q over a 1.5 s Q, and nothing in the playing comes round: a cell is no more like the cell a pattern on than like any other.* | As built in v2, by stretching Q-P4: **still pick the least bad**, with "no groove found" in the verdict. | **Left as played** (2026-12-03). The owner: *"how do you judge the loop if you have no idea what the groove is?"* It was not being judged (§3.8, what v3 changed), and on being shown that he chose no pick over an unbroken run chosen by its seams alone. Q-P4 stands for a take that has a groove and no clean loop. |

**Open, with a recommendation.**

| # | Question | Recommendation |
|---|---|---|
| Q-P5 | Playing it again. *Pocket picked 57–59 + 71. It is fine, the song is on air, and you think you can play it better.* Today ● on the kit is refused under its region (§7). | ● records a fresh long take of any length while the old loop keeps sounding; its pick replaces the old one when it lands, and the old take is kept. This bends takes.md's law that a slot's takes share one period, so it needs its own pass. |
| Q-P6 | What Q is after a first-take pick. *Pocket finds 2.1 s bars and picks four of them.* | Q is one bar and the loop is 4Q: Pocket sets the count, the Q line shows it, and typing another or pressing ÷2 corrects it. The control is built and ruled (design_language.md Q23: any whole number, ÷2, no ×2); Pocket setting it is what is left. |
| Q-P7 | When a pick or Another lands. *You press Another halfway through a bar.* | At once, keeping the beat, in P1 — what a handle drag does today. On the next Q line once an edit can be asked for there (station.md §10). |
| Q-P8 | The name. | Pocket. |
| Q-P9 | What a first take keeps on disk. *You play three minutes, the loop is bars 41–44, you record a bass over it, and you reopen the project next week.* Today the file holds bars 41–44 and nothing else (§7). | Keep the whole recording, with where the loop sits stored beside it, so a reopened project can re-open its first loop as an open one can and Pocket's other candidates survive. It costs disk — three minutes of eight mics is about 280 MB — and changes the session format, so it is a ruling for projects.md, not only for Pocket. |
| Q-P13 | A groove that is not on Q. *The project's Q is 1.47 s. You play 82 s of drums and settle into a groove whose bar is 2.43 s — 1.65Q, so no Q line falls on the same part of the bar twice running (20260922-04, §9.1).* Today Pocket says "no groove found — left as played", which is not what you hear. | Still left as played, and said truly: `Pocket: no groove on Q — left as played` now; `the groove comes round every 1.65Q, not on Q` once the playing's own bar is measured (§4). Picking from such a take is the case without Q — whole bars of its own, and what Q becomes is Q-P6. One way in, when that case is built: a kit that is the project's only content may re-set Q by its region anyway (Q13), so Pocket could read it as drums-first and pass over a Q nothing else holds. The owner (2026-12-03): that *"makes sense"*, and *"I don't want to overindex on this one project"* — one take is not grounds to build it, and nothing is built for it meanwhile. |


**Taken as recommended, not put** (say so if any should be otherwise):
a take shorter than Length + 2 cells is left as played; the take's
first and last cell are never chosen; the whole take is kept wherever
the engine keeps it today (Q-P9 for a first take);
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
