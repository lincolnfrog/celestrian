# Celestrian Design Language

> Written 2026-07-07 from a full pass over `docs/`; adopted as canon
> through owner review (§5 records the rulings, Q1–Q17, with dates and
> quotes, and indexes the rulings recorded in other docs). Vocabulary,
> numbered invariants (I1–I9), worked examples in the house style, and
> the question record. Companion: `kernel.md`.
>
> Status: **spec** — the invariants are binding; violations are bugs
> (several have been found and fixed by citing them).

---

## 1. The Vocabulary

Every term below appears in the existing docs, but several are defined in
two or three places with drift. These are proposed as the canonical
one-line definitions.

| Term | Definition |
|---|---|
| **Quantum (Q)** | The atomic musical duration of an island, in samples. Established by the first committed take; the grid everything snaps to. "One bar." |
| **Island** | The scope within which Q is shared. One island = one song = one time grid. Distinct islands are musically unrelated universes on the same canvas. |
| **Origin** | The monotonic-clock moment a node's inner time 0 belongs to: for a clip, the performance-time at which `content[0]` occurred; for a stack, the zero of its inner timeline (Q18, composition.md). Stored once per node, never derived; launch point and lane x are projections of it. |
| **Performance time** | The frame the musician lives in: what they *heard*. Input arriving at master time `t` was performed at `t − C` (C = calibrated round trip). All musical positions are performance-time. |
| **Arrival time** | When audio physically reaches the input. Never a musical position; only capture plumbing (the pre-record ring) thinks in arrival time. |
| **Context loop** | The loop the performer was listening to when they hit record: the longest committed sibling (min Q). Determines how their intent wraps. |
| **Cycle (LCM)** | The period after which *every* member of a scope returns to phase 0 simultaneously: LCM of member periods. **A derived legibility device, not a modeling principle** — it exists to make I1 visible, never to constrain it (owner ruling, Q2). |
| **Launch point** | Derived: the playback offset that makes a clip honor its origin. `launch = (−origin) mod period`. |
| **Ghost** | The visual unrolling of a loop across the cycle: its AUDIBLE repetitions, drawn in the cool **echo tone** (Q14c: warm hues are reserved for material — the take tile, the live bar, the composite). For a windowed clip, ghosts echo the WINDOW segment (what sounds), never raw take material. Whole cycle-counts fold away; the performed phase is kept (Q14). |
| **Heard frame (`contextCycle`)** | The EFFECTIVE island cycle a take was performed against (E-C: active windows shorten it), recorded per take at capture start. The modulus that folds "which cycle" out of a take's display anchor (Q14) and the audible-equivalence step for the origin fold (Q15) — it makes take marks stable across frame growth and zero re-bases. |
| **Echo** | A ghost tile's rendering: the audible repetition of a take (or of its window segment), in the echo tone. Full-take echoes are quiet (they duplicate the adjacent bright take); window echoes are more present (they are the only visible representation of what sounds there). |
| **One-shot** | A clip that sounds once per context cycle instead of looping at its own length. *(See Q5 — the current formula in design.md/recording.md is garbled.)* |
| **Composite** | A stack seen from outside: a virtual clip whose content is the sum of its children and whose period is their LCM. |
| **Loop window** | A `[start, end)` restriction on a node's cycle — a one-segment time-map. Active iff valid and not bypassed; independent of view state (time_maps.md, implemented 2026-07-09). |
| **Time-map** | THE mechanism that transforms time: an ordered segment list over a node's inner timeline, anchored at the node's own origin: `inner(t) = mapOffset((t − origin − a0) mod period)` (composition.md §2; the zero-anchored stack form was retired by Q18). Loop windows, non-contiguous selections, and (future) warp and serial connections are all instances (time_maps.md). |
| **Hysteresis snap** | Gesture quantization with tolerance. ARM: the target is always the next Q boundary in the HEARD (latency-compensated, zero-relative) frame — so ANY click before a boundary means that boundary; the old 25%-window deferral mechanism was deleted 2026-07-16 (it overshot by a full Q when compensation was small — Q14). STOP — **owner ruling 2026-07-10: always forward** — a stop request records on to the NEXT boundary (`nextStopBoundary`, computed by the audio thread; the UI shows "finishing…" via `isAwaitingStop`). The snap-BACK idea was deferred then (*"explore later if I hit it in practice"*) and hit 2026-12-22: a 25.3Q bass over a 20Q drum loop committed 26Q and the frame went to 260Q. **Owner ruling 2026-12-22: a plain take's stop FITS the frame it was performed against** (`timing::fitStopTarget`, golden `fit_stop_cases`; the cycle is the one heard at arm). Shorter than that cycle: forward to its next whole-Q divisor — except that a stop on a divisor, or less than 0.15 Q past one (`kHysteresisThreshold`), is a late press and snaps back to it (**owner ruling 2026-12-26**: 2.02Q over a 4Q loop is a 2Q take, not a 4Q one). At or past it: the NEAREST multiple — ahead, recording runs on to it; behind (the snap-back), recording still runs on to the next whole Q, so the tail is kept, and the take loops `[0, length)` inside the take's undo step: *"we just truncate and the user can drag the loop to get those bars back."* A tie runs forward. Widening the frame is deliberate: ⌥-stop (⌥-click ●, ⌥R; `stopRecordingInNode(uuid, free=true)`) is the plain whole-Q stop above. Retakes, through-map takes, a cycle that is not a whole-Q multiple, and takes under Q/2 keep the plain rule. |
| **Fractality** | The law that any subtree, collapsed, obeys exactly the laws of a clip. If a rule doesn't hold recursively, it isn't a rule yet. |

Convention proposal: **samples are the only engine unit; Q is the only
musical unit; pixels are the only UI unit** — and any statement in a doc
must name its unit. Most historical confusion in these docs (and two of
this week's field bugs) came from unlabeled frame mixing.

---

## 2. The Invariants

The docs contain these implicitly; stated here as numbered laws so tests,
code review, and future docs can cite them. Each should be executable —
several already are.

- **I1 — Audio Memory.** Recorded audio plays back aligned with what the
  performer heard while recording. The performer's timing is relative to
  what they heard; that relationship is preserved by default and broken
  only by explicit edits. *(Tested: `pre_record_tests.cc` — "note played
  on the heard beat lands at clip position 0".)*
  **Owner ruling (2026-07-07): I1 is THE prime invariant — every other
  timing rule (LCM, snapping, ghosts) is downstream machinery in service
  of it or of making it visually legible. The only sanctioned break is
  deliberate decoupling: dragging clips, editing launch points, or
  changing loop windows is the user *intentionally* detaching a
  performance from its recorded context.**
- **I2 — Simultaneity.** Two sounds that play simultaneously must draw at
  the same x, and vice versa. *(The 2026-07-07 waveform-scale bug was an
  I2 violation; no invariant test exists yet — it should.)*
- **I3 — Cycle Reset.** At any time `t` with `t ≡ zero (mod LCM)`, every
  member of the scope is at phase 0. No member ever "jumps ahead."
- **I4 — Commit Stability.** Committing a take never audibly or visually
  moves any *other* clip. Ghost extents may grow; nothing shifts.
  *As amended for origins (time_maps.md §5):* no edit moves an origin
  on the engine's own initiative except by whole Qs (whole folds for a
  sub-Q loop) — the continuity re-anchor keeps the anchor's grid phase
  exactly, and a swap (a slide, a cut, a trim) keeps the origin
  outright. **Owner ruling (2026-09-24, loop_selection.md §9): an
  EXPLICIT re-time may move an origin by any amount, sub-Q included.**
  The ↺ drag and the panel's start marker (`setTiming`) are the one
  gesture that re-times: they move exactly the dragged clip's origin —
  whole Q by default, free with ⌥ — and count the move into its
  `retime` so "timing as played" can take it back; no other clip and
  no island fact moves. Pinned by `tests/time_map_record_tests.cc`
  ("setTiming"), scenario S41 and `ui/js/tests/set_timing.test.mjs`.
- **I5 — Fractality.** Every behavior specified for a clip must be
  specified (and equal) for a collapsed composite. A feature that only
  works at depth 0 is unfinished. *(Made true by construction for time
  by Q18: every node has an origin — composition.md. The list continues
  there as I10–I16.)*
- **I6 — Pure Projection.** Every pixel is a pure function of engine
  state. The UI holds no timing state of its own; identical state ⇒
  identical pixels. *(This is the precise form of "UI = Data" — the
  original phrasing conflicts with ui.md's pixels-belong-to-the-frontend
  rule; "UI = f(Data), f pure and shared" resolves it.)*
  **Owner ruling (2026-07-07) — corollary I6b, View Purity: view actions
  never change sound. Expanding or collapsing a stack is display-only.
  ✅ Enforced since 2026-07-09: the old Loop-on-Collapse model was
  replaced by time-map loop windows (time_maps.md phase 1); a unit test
  asserts expanded/collapsed output is sample-identical.**
- **I7 — Empirical Time.** Latency constants are measured on the user's
  hardware, never assumed from driver reports. *(Implemented:
  calibration + persistence, performance.md §7.)*
- **I8 — One Clock.** There is exactly one time authority per island.
  Any second counter (UI-side playhead math, internal transports,
  wrapped copies) must be derivable from it. *(Aspirational — see Q8.)*
- **I9 — The Degradation Contract** *(owner-ratified 2026-07-09)*. When
  an edit deliberately decouples a performance from its context (the
  sanctioned I1 exception), the design owes **predictable,
  non-destructive, reversible degradation** — never coherence, which no
  design can deliver, and never baked-in changes. Undoing the edit must
  restore full coherence. This is why rotation became virtual, why
  origins are stored rather than applied, and why through-map takes
  live in inner time (time_maps.md §3).

---

## 3. Worked Examples (new, in the house style)

The canonical examples live in recording.md (§Examples). These six extend
the set to cover principles the current examples skip. **Proposed
convention: every example carries a state table** — schematics drift
during refactors; tables pin exact expectations and convert directly into
golden vectors (`shared/timing_golden.json`).

Q = 1000 samples throughout.

### E-A. The Pickup (anticipatory start)

User hits record at 3.9Q while a 4Q context loops — 0.1Q before the
boundary, so intent = "the upcoming 1". *(Mechanism note, 2026-07-16:
no special window delivers this — the arm target is simply the next
boundary in the heard, latency-compensated frame, which any click
before a boundary already resolves to. The values below are unchanged.)*

```text
Timeline:   |--Q--|--Q--|--Q--|--Q--|
Context:    [████████████████████████]   (4Q)
            record pressed ↑ 3.9Q
New clip:   [████████ ... starts at 4Q ≡ 0 (mod 4Q)
```

| clip | origin | period | launch | x |
|---|---|---|---|---|
| context | 0 | 4000 | 0 | 0 |
| new | 4000 (≡0 mod cycle) | 4000 | 0 | 0 |

Exercises: PLL tolerance, wrap-at-boundary intent ("record near the END
of the loop means you mean the top" — recording.md's loop-relative anchor
rationale, previously prose-only).

### E-B. Nested Polyrhythm (composite duration)

```text
Outer stack (cycle = LCM(4Q, 6Q) = 12Q):
Clip A:      [████ 4Q ████][░░░ ghost ░░░][░░░ ghost ░░░]        ×3 = 12Q
Inner stack: [██████ 6Q composite ██████][░░░░░ ghost ░░░░░]      ×2 = 12Q
  (expanded: Clip B 2Q ×3, Clip C 3Q ×2 inside each 6Q)
```

| node | origin | period | contributes to parent |
|---|---|---|---|
| Clip A | 0 | 4000 | 4000 |
| Inner stack | 0 | 6000 (LCM 2Q,3Q) | 6000 |
| Outer cycle | — | **12000** | — |

Exercises: I5 (the inner stack IS a 6Q clip from outside), composite
duration = LCM-of-children (the rule `getIntrinsicDuration` currently
gets wrong — refactoring_proposal.md P0-3).

### E-C. Loop Window on a Composite (loop-on-collapse)

Same stack as E-B, collapsed, window `[2Q, 4Q)`:

```text
Windowed:   ▒▒▒▒[░░ active 2Q ░░]▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒▒
                 ↑2Q        ↑4Q       (dim = outside window)
Playhead cycles 2Q → 4Q → 2Q ...
Children hear: child_t = zero + 2Q + ((t − zero) mod 2Q)
               (frame preserved — see time_maps.md §2 warning)
```

Exercises: loop windows change *period* (a windowed composite behaves as
a 2Q clip in its parent's LCM!), and the window-zero time-map.
✅ **Implemented per Q4's ruling (2026-07-09)**: activation is an
explicit active/bypassed state (⟳ toggle), independent of collapse;
phase is `(t − frame_top) mod len` with the window re-basing the zero
for its children (time_maps.md phase 1). Note the consequence: an
active window changes the parent cycle from 12Q to LCM(4Q, 2Q) = 4Q —
by data, never by view.

### E-D. One-Shot Growing into a Loop (progressive disclosure)

Recording from 3Q in a 4Q context:

```text
t=3.0Q..3.8Q:  [┄┄ dashed: one-shot ┄┄]      period = context cycle (4Q)
t=4.2Q:        [████ solid: loop ████...]    period = own length
```

Exercises: the one-shot/loop distinction is a **period choice**, not an
intrinsic clip type — a one-shot is content shorter than its period. This
reframing fixes the garbled formula (Q5) and makes "convert one-shot ↔
loop" a togglable property rather than emergent behavior.

### E-E. The Clap (performance vs arrival frames)

The example the docs lacked until this week's latency work:

```text
performance:  ──────B──────────────────       B = heard downbeat
arrival:      ────────────B+C────────────     clap reaches input C later
capture:      clip[0] ← input(B + C)          (arrival-time window)
playback:     clip[0] sounds at t ≡ B (mod)   → I1 holds
```

| quantity | value |
|---|---|
| C (calibrated) | 6679 samples @48k ≈ 139 ms |
| clip origin | B |
| capture window start (arrival) | B + C |

Exercises: I1, I7, and the performance/arrival frame split. Should be
folded into recording.md, which still describes capture as "starts
immediately" — pre-dating the arrival-time model.

### E-F. Two Islands

```text
Island 1 (Q=1000):   Stack A  [████][░░░░]...     cursor α
Island 2 (Q=1700):   Stack B  [██████][░░░░░░]... cursor β  (unrelated)
```

No shared cursor, no shared cycle, no implied relationship. Exercises:
island scoping — and deliberately poses Q10's question: what does the
global play button even mean here?

---

## 4. Precision Defects in the Current Docs

Found during the 2026-07-07 pass; statuses updated 2026-07-09:

1. ~~The one-shot formula is garbled~~ — ✅ fixed: owner ratified the
   period-source definition (Q5); design.md §6 and recording.md §Clip
   Types now carry it.
2. ~~recording.md Example 2/3 collision~~ — ✅ fixed: Example 3 has its
   heading back.
3. ~~Rotation language is stale~~ — ✅ overtaken by events: rotation was
   deleted entirely (origin model); all rotation prose replaced.
4. ~~design.md numbering~~ — ✅ fixed: sections sequential.
5. **Islands are specified in triplicate** — still open: recording.md
   (inheritance rules, the most complete), implementation.md §8
   (membership rules), design.md §8 (inherit/new-song). recording.md's
   §Islands should be the canonical home; the others should shrink to
   pointers. Low urgency until multi-island work starts (Q10: one active
   island for now).
6. ~~nesting.md is a fossilized status journal~~ — ✅ fixed 2026-07-09:
   surviving content (per-stack LCM) folded into composition.md §10.
7. ~~test_harness.md stale references~~ — ✅ fixed 2026-07-09: rewritten
   with the current harness and the stale-binary gotcha.
8. ~~Doc-type headers~~ — ✅ adopted 2026-07-09: statuses in each doc and
   the docs/README.md index.

---

## 5. Provocative Questions

First review round: 2026-07-07 (owner answered Q1, Q2, Q4, Q7, Q8, Q9;
Q3, Q5, Q6, Q10 not yet reviewed).

### Rulings recorded elsewhere (index, 2026-09-01)

§5 is the ruling INDEX (docs/README.md ground rules): a ruling may live
in the doc that owns its feature, but each has a pointer here.

- **THE STATION (owner, 2026-11-18 and 2026-11-19; docs/station.md
  §13, Q-S1–Q-S25):** radio, live performance and the loop library
  designed as one thing; nothing of it is built. **Always on air** —
  *"Imagine I am doing a live stream while playing at all times,
  ideally the whole performance including my usage of the tool is
  musical"*: no gesture asks him to stop, redo or wait, every one
  lands on a bar line, and nothing silences the output. **Capture is a
  RECORD mode of the sequencer** — *"Performing and building the song
  should be one-and-the-same"*: a pad lands on the next bar line and
  writes a step; a take under Record opens one. **A song is an
  island** (Q10's transition, ruled): New song always means a new bar;
  what still sounds becomes the bed and fades over the new song's
  first four bars; one song on screen under a set strip; a project
  holds its songs — *"projects within projects"*; each song keeps its
  own Finish. **The crate** holds every committed loop as it sounded,
  weeded by ear; a pulled loop is fitted once and saved as a take
  (reach is a likelihood: full within 8 % and 2 semitones, rare out to
  15 % and 4). **Fill only; thumbs, not dials** — the station keeps
  score, and a log is kept for a later trained net. The radio inside a
  song shows the section that is playing (scenarios.md §2 item 1). The
  station also runs live from a server, for celestrian.com.
  **station.md.**

- **MIC ALIGNMENT (owner, 2026-11-04; docs/mic_align.md §11):** a
  group's mics are aligned post hoc, on playback only — a per-track
  `align` fact (whole samples) and `polarity`, read as
  `content[posMod(inner + align, D)]`, so origin, period, top, re-time
  and the one-take fact never move. *"We can keep the stored offsets
  for later takes, the room hasn't changed"*: a new take plays aligned.
  *"Bake it into the drum template"*: track templates carry `alignMs`
  and `polarity`, whole-session templates keep the keys. The reference
  mic keeps its timing; the others are pulled onto it (never the kit
  delayed to its farthest mic — I1). **mic_align.md.**

- **PLAY START (owner, 2026-09-10):** Space / ▶ play FROM the play
  start; stop returns the playhead TO it. The play start is the top by
  default, a ruler seek moves it, a click at the top restores it. UI
  policy composed over the engine's pause/resume + seek — the engine has
  no restart-from-top concept. **session_view.md display law 15.**

- **THE LIVE-TAKE GATE (owner, 2026-09-09; docs/scenarios.md S26–S28):**
  *"can we just refuse edits while recording for simplicity?"* — yes.
  While any take is armed or capturing, every verb that changes what
  sounds when is refused and logged (`AudioEngine::refusedUnderLiveTake`;
  mock `REFUSED_UNDER_LIVE_TAKE`): structural edits, windows and maps,
  sequences and auditions, take-list verbs, period source, undo/redo
  (entries kept), pause, seek, import, load, bounce, and **a second arm
  or new take — one take at a time** (audit D2-6). Mixer and wiring
  knobs stay live (mute, solo, gain, pan, rename, input channels, fx
  slots, monitoring) and so does creating an empty node. This
  supersedes the per-node "hot node" refusals and the "ordinary window
  edit under a live take" branch, and answers audit §7 items 1, 2 and 4
  (pause, second arm, delete-the-definer under a take — all refused).
  The gate is stated ONCE in the engine: the edit log asks it before it
  applies an edit, and which kinds wait for a take is a column of the
  kind table (`src/engine/edit_log.cc`). **An arm validates before it
  changes anything** — a refused arm leaves the graph, the transport
  and the undo log exactly as they were (recording.md).
- **THE STATUS LINE DOES NOT LIE (owner, 2026-10-11):** a verb the
  engine can refuse answers whether it applied, end to end — engine,
  bridge, protocol, mock — and the status line is chosen from that
  answer, never said ahead of it. An edit that would change nothing is
  not applied: no undo step, the redo branch kept. **ui.md "The answer
  law".**
- **THE MOCK IS HELD TO THE ENGINE BY A DIFFERENTIAL, NOT BY REPLAY
  TESTS (owner, 2026-10-11):** one verb sequence is driven against the
  real engine and the mock and every published fact and every answer
  compared (`npm run test:diff`). **test_harness.md.**
- **SELECTION AND HANDLES (owner, 2026-10-11):** a handle press selects
  its track alone, at the press; one-shots keep live edit chrome (trim
  grips, seam handles). **loop_selection.md §15, time_maps.md §6.**
- **ALWAYS BOOT EMPTY (owner, 2026-10-11):** no remembered last
  template; **projects.md.** Import onto a stack is ONE undo step;
  **import.md.**
- **"WHOLE" DROPS A STALE BYPASS (2026-09-10, scenario S34):** clearing
  a node's loop region (loop points (0, 0), D4-7's "whole") also clears
  its bypass flag — nothing is left to bypass, and a window drawn later
  on a still-bypassed node was silently inert (the lane showed the
  region, the engine played the whole take). The inverse restores the
  flag with the geometry (`Edit::restoresBypass`); the mock mirrors it.
  The flag rides EVERY map edit, not only a clear: any map edit's
  inverse puts back the bypass it found, so a live drag that clears and
  re-windows is one undo step that restores it (time_maps.md §7).
- **A BYPASSED MAP IS NOT IN USE (owner, 2026-10-11 — "least surprise:
  a bypassed map means record without it"):** at the second arm a
  bypassed definer map is neither collapsed nor spliced — the take
  stays whole and the map stays stored, bypassed — and a bypassed map
  is not geometry when the definer is judged. A map edit on a bypassed,
  playing node re-anchors nothing (it plays whole before and after).
  time_maps.md §5.
- **EDITING ONE LANE NEVER MOVES THE OTHERS (owner, 2026-09-10):**
  a live map edit keeps the edited lane's audio continuous (origin
  re-anchor), and no other lane's picture moves. *The mechanism ruled
  that day — the frame's zero following by whole cycles of everyone
  else — is superseded by the seating (2026-09-16 below), which gives
  the same pictures for earlier lanes; later lanes follow the edited
  one.* The engine e2e journey "editing one lane's loop region never
  moves the OTHER lanes' tiles" pins it from four start phases.
- **THE FRAME BELONGS TO THE LOOPS ON SCREEN (owner, 2026-09-15):**
  when you shape a loop, the frame starts where that loop starts —
  unless that would move a loop you didn't touch. The cycle-top rule
  fires only on a FREE move (a multiple of every untouched lane's
  fold); the definer test and the "ties don't qualify" clause are gone
  with it. When no free move reaches the shaped loop's top, the
  untouched lanes hold still and the ↺ marker shows where the loop
  starts. Owner: "things shouldn't move randomly around when I am
  changing loop regions as much as possible" — balanced against never
  sitting in the confusing state where the loop you just shaped starts
  mid-frame for no visible reason. *Superseded the next day by the
  seating below — the same pictures, derived instead of ruled.*
- **THE FRAME IS A FUNCTION OF THE LOOPS (owner, 2026-09-16):** the
  shared frame's zero is not stored. The view seats it from the lanes
  in the order shown. Since 2026-09-29 (owner): the first loop LONGER
  than Q places it (its ↺ is the left edge; a 1Q loop never places),
  and every later loop slots in where its ↺ falls, wrap ghosted —
  editing a later loop never moves the frame (until then each later
  lane pulled the zero forward by whole cycles-so-far). The growth re-base, the
  cycle-top rule, the free-move law and continuity's frame ride are
  consequences, no longer rules; no commit or map edit moves an island
  fact. Later lanes follow an earlier lane's edit (the one behaviour
  change; owner: "if it's overall simpler — I'll play with it"). Owner
  on the premise: "your performance plays over what you were hearing
  when you played it, that is paramount" — the anchoring law is
  untouched; only the picture's zero moved out of the kernel.
  frame.md is the spec, with the pictures; pinned by
  `ui/js/tests/under_map_slice.test.mjs`, `frame_seat.test.mjs`,
  `map_record.test.mjs`, scenarios S2 / S32 / S34 / S41 (no commit and
  no map edit moves an island fact, playing or stopped) and the engine
  e2e journeys in `rebase.spec.js` and `loop_edits.spec.js`.
- **LOOP-REGION PHASE 1 (owner, 2026-09-23):** (a) a lane's top seats
  on its NEAREST Q grid line, not the one below (frame.md §1), so an
  ⌥-slide within ±½Q releases with the picture the drag pin showed —
  the field video's −0.15Q slide no longer jumps every lane a Q; the
  drag pin and the held preview last until the final commit settles.
  Pinned by `release_lifecycle.test.mjs` (and `seat_nearest.test.mjs`,
  now `frame_seat.test.mjs`: the nearest rule was superseded on
  2026-09-24 by the edit hold and a floor-with-pickup seat — frame.md
  §1). (b) Loop-region edits are disabled
  while any take records or is pending — simplicity over the
  per-subtree refusal (time_maps.md §7); pinned by
  `ui/js/tests/record_gate.test.mjs` and `ui/e2e/release_chrome.spec.js`.
  (c) The region panel is a full-row, constant-width panel with a
  whole-take navigator (an abstract map of the region and its cuts,
  no waveform — 2026-09-29) over a zoomable detail strip that opens
  fit-to-loop and that +/− zoom about the playhead while it shows;
  slides snap to WHOLE Q (⌥ = free), trims keep the
  whole-Q period snap, and there is no sub-Q grid — the grid is
  arbitrary relative to the music (a meter-aware snap is a MAYBE in
  tasks.md). time_maps.md §6; pinned by `panel_view.test.mjs`,
  `edge_pan.test.mjs`, `region_panel_keys.test.mjs` and
  `ui/e2e/region_panel_view.spec.js`. (d) Heard tiles are sampled per
  column through the map at ONE gain per take (session_view.md law
  16): a slide redraws only the swept sliver; pinned by
  `heard_tile_sampler.test.mjs` and `ui/e2e/heard_tiles.spec.js`.
  (e) The continuity re-anchor keeps the NEAREST origin — a playing
  slide never moves the origin (time_maps.md §5 "The least move");
  pinned by the golden `continuity_origin_cases` and scenario S40.
  The whole system, with worked examples, the Phase 2 roadmap and the
  pending top model: loop_selection.md.
- **LOOP-REGION PHASE 2 (owner, 2026-09-24; built the same day):**
  (a) SWAP vs SHIFT. A region edit — the panel's box and brackets, a
  cut, a splice drag, a nudge — changes WHAT plays and keeps the
  origin, so the groove never moves against the other tracks. The ↺
  top is the ONE handle that re-times (`setTiming`: whole Q, ⌥ free;
  I4 as amended above), and "Timing as played" takes the accumulated
  shift back. The prototype's switch between keeping "the top" and
  "the timing" was a false dichotomy (owner). (b) THE TOP is a stored
  raw mark per clip. A map edit keeps it while the new region plays
  it, else stores the new region start ("why wouldn't it be at 1Q?")
  — a stored start, so the ↺ then stays put like any top, never an
  unset top that rides the region start (the rejected v5 behaviour).
  (c) The ↺ and the splice are INDEPENDENT handles — the lane's upper
  and lower halves; tabs only on the take tile, ghost repeats faint;
  the paired `] [` grips and the "↺ loop top" chip are retired, and
  ⇧-drag on a splice changes the length there. (d) THE EDIT HOLD
  (2026-09-24) is REVOKED (owner, 2026-09-29): the main view shows the
  loops' true alignment at once — an edit realigns it, no deselect;
  the seat reads the top's moment, floor with a ¼Q pickup. (e) THE
  RE-SEAT TWEEN (owner, 2026-10-01): that realign is DRAWN, not jumped
  — when the seat moves the whole frame moves onto it over ~200 ms,
  starting at once, never under a hand, snapping only where the frame
  is re-laid out; the ↺'s own glide is retired with it. Spec loop_selection.md §9–
  §10, §12–§13, frame.md §1, time_maps.md §6–§7; pinned by the goldens
  `top_reconcile_cases` and `effective_top_cases`, scenario S41,
  `frame_seat`, `reseat_tween`, `pending_edits`, `top_fields`,
  `set_timing` and `splice_handles` tests, and
  `ui/e2e/splice_handles.spec.js` and `reseat_tween.spec.js`.
- **THE EDIT BAR; HANDLES ON THE SELECTED TRACK ONLY (owner,
  2026-10-08):** (a) the lane's loop section VISUALIZES how the loop
  aligns with the song; it is not an edit surface for every track
  ("that section is visualizing how the loop aligns with the song").
  Only the SELECTED track wears handles; an unselected lane shows its
  ↺ and splices as quiet lines, and a press there selects it and does
  nothing else (its chip keeps its click). (b) The region panel lives
  in ONE fixed edit bar at the foot of the session view — Ableton's
  clip view — not as a row under the selected lane, so selecting a
  track never moves a lane. (c) The ⌥ ⅛Q nudge is gone (no sub-Q grid;
  fine moves are the ⌥ drag's). (d) The re-seat tween keeps its scope
  as built: every re-seat at rest moves, not only the two gestures the
  proposal named. Spec loop_selection.md §15, time_maps.md §6; pinned
  by `region_panel_keys` and `ui/e2e/slotted_loop.spec.js` ("An
  unselected track").
- **THE ROOT'S ANCHOR RIDES ITS SONG (owner, 2026-09-16; built
  2026-09-17; frame.md §4):** a song authored on the root anchors the
  root — Q18 at depth 0 — at the zero the view had seated when the
  song was authored (`setSequence` carries it, snapped to the Q grid;
  the island zero when none is given), so the song's top is where the
  picture already started and authoring moves nothing. Before this the
  root's song folded from the island zero, and a picture the lanes had
  seated elsewhere jumped to it the moment a song appeared. A root
  already anchored keeps its origin (the song owns the frame); clearing
  the song un-anchors, as does the island revert that clears every
  song; content never anchors the root. The cursor fold, a seek and
  the root's bounce measure from the root's frame top
  (`AudioEngine::rootFrameTop`); a seek shifts the root's origin with
  every other; the session stores it like any stack's. Pinned by
  scenario S39, `ui/js/tests/sequence.test.mjs` (mock parity + the
  seating) and the root-song journey in `see_vs_hear.spec.js`.
- **ONE GESTURE, ONE UNDO — AND NO MORE (owner, 2026-09-10):** a
  drag streams live map commits so the splice is audible while
  dragging, and those fold into ONE undo entry; but two separate cut
  gestures on the same lane, however close in time, are two undo
  steps. Mechanism: `setSegments` / `setLoopPoints` take an optional
  trailing `live`; the UI sends it on every commit after a gesture's
  first (map_core.js `gestureLive`), the engine coalesces only live
  commits (`Edit::live`; `AudioEngine::record`, `src/engine/edit_log.cc`
  — which kinds are gestures is a column of the kind table there), the
  mock mirrors it (mock/undo.js). The one step restores what the
  gesture FOUND — its first origin, island facts, window riders and
  bypass, whichever commit of the drag moved them — and a cancelled
  drag leaves no step at all (`cancelGesture`). Before this,
  consecutive segment edits on one node merged unconditionally.
- **THE GRID YOU SEE IS THE GRID YOU HEAR (owner, 2026-09-09; field
  bug: a 4-section root song sounded the full band over the guitar-only
  section, the guilty section wandering with every take):** a song's
  step grid folds from its OWNER'S frame origin, and the display draws
  it from the same place. CONTENT NEVER ANCHORS THE ROOT — without a
  song its inner timeline is the island timeline, whose zero is the
  ZERO, the ruler every root window and tile is drawn on
  (`settleAnchors` skips the root; `frameOrigin` falls through to the
  zero). Anchoring the root at its first take's origin had parted the
  two on every growth re-base (the zero moves by whole old cycles, the
  origin stayed) — the gates landed whole cycles off the grid on
  screen. *Since 2026-09-17 the root IS anchored while it carries a
  song — at the zero the view had seated when the song was authored,
  which is the grid on screen by construction (the entry below).* A GROUP's song
  folds from the group's Q18 origin, where its window brackets and take
  tile already sit; the lanes now carry that phase (`seqDims[].phaseQ`,
  the grid row's `phaseQ`). Pinned end to end: scenarios S30/S31 (what
  sounds) + the display-contract capture (what the lanes draw of it).
- **NO ORIGIN FOLD (owner, 2026-09-09, reversing Q15):** a take's
  origin is its capture boundary, always. Under a window the heard
  cycle IS the universe; anchoring "an audibly identical slot" whole
  heard cycles earlier is only silent when the heard cycle divides the
  take, and otherwise the phrase restarts mid-phrase the moment the
  take ends (S32: a 3Q take under a 2Q window came back at
  content[2Q]). Take marking already folds by contextCycle (Q14), so
  nothing needed the folded value. Engine + mock; S3 re-pinned.
- **THE ISLAND'S CONTENT CANNOT BE A ONE-SHOT (owner, 2026-09-09):**
  *"Clip 1 establishes the Q and cannot be one shot."* `setPeriodSource
  → context` is refused on a node whose subtree holds ALL of the
  island's committed content (the sole take, or a group of every take);
  once a loop exists beside it, the first take may fire once per cycle.
  If deletes leave only a one-shot, the cycle is Q (the period law:
  nothing contributes). Scenario S28.

- **Q18 — every node has an origin** (2026-09-01): composition.md §0.
  Stacks store an origin (the moment their inner time 0 belongs to);
  one anchoring law for every node (`inner(t) = mapOffset((t − origin −
  a0) mod P)`); re-anchoring a node re-anchors its subtree; a stack can
  be a one-shot. Owner: *"I agree, groups should be able to be
  anchored. I could imagine recording drums (a group of 5 clips) as a
  one-shot for example."* Deletes the zero-anchored stack law, the
  origin riders, `epochViewStep`, and the definer-stack twins of the
  Q13 paths (composition.md §8). Invariants I10–I16 are numbered there.
- **Q19 — what a bounce renders** (2026-09-01): the island ROOT for one
  EFFECTIVE cycle (the whole song when a sequence is active), through
  the real render path at the device rate, letting effect tails ring
  past the end; any node can be bounced the same way. Owner picked
  this over an N-cycles dialog and over selection-dependent scope.
  tasks.md B2.
- **Q20 — software input monitoring** (2026-09-01): OFF by default,
  a per-track toggle; the calibrated latency is shown beside it. Most
  interfaces offer direct monitoring, so software monitoring is opt-in
  and never doubles the signal unasked. tasks.md B1.
- **Q21 — no metronome, no count-in** (2026-09-01): Celestrian has no
  meter and no tempo — Q is one bar of unknown subdivision, so there is
  no beat a click could fall on (owner: *"what is a metronome? … what
  if my take is swung? what if it's in 3/4?"*). The scratch loop IS the
  count-in (Q1: its DNA remains), and the arm target already waits for
  the next boundary. The one meter-free click — a single pulse per Q
  top — is listed as a possible later option only if field use asks
  for it. tasks.md B3 is closed.

- **S1–S22 — the Sequencer** (2026-08-19 → 08-27): sequencer.md §0
  (S1–S7), §9 (S8–S15; S17 opened), §11 (S16–S19, implementation
  record §11.10), §13 (S20–S22 cue steps). §2 is the period /
  composition law: effective period = window ▸ active sequence ▸
  children's effective LCM.
- **Q-V1–V5 — VST3 hosting** (2026-08-15): vst3.md §9 (promote at
  first VST3 slot; no PDC for now; MidiClipNode → content kind; QTime
  notes in the save format; tests link the hosting code).
- **Map coherence is categorical** (2026-08-09): engine_lcm_guard.md —
  every map/window period is a whole multiple or exact divisor of Q,
  refused on both sides; free-length cuts abolished; the Q13 definer
  re-trim (clip or stack) is the sole exception.
- **Projects model** (2026-07-19f–j): projects.md — birth at first
  committed take, continuous mirror, per-track record (2026-07-19h),
  post-hoc groups by drag; the launch ritual is superseded by Q17.
- **Display laws 13 / 14** (2026-08-21 / 2026-08-27): session_view.md
  §6 — a window sets the part's length for groups exactly as for
  clips; the ruler is the seek surface.
- **Q-P1–P4 — Pocket** (2026-11-19; design, unbuilt): pocket.md §12 —
  the best loop of a long drum take, set as an ordinary loop region:
  the Length is the owner's (4Q by default), the groove played most
  wins, one-off fills are passed over, and a pick is made even when
  nothing is clean, with the verdict naming the weakest seam. No meter
  is added (Q21 stands). Ruled 2026-11-26: Q-P10, a pick starts and
  ends on Q lines and may drop whole Qs; Q-P11, the loop to aim for is
  15–20 s. Open there: Q-P5–Q-P9.

### Resolved

**Q1. Why does take #1 get to be dictator forever?**
**RESOLVED — it should.** Owner: "while the first loop is 'throwaway' in
spirit, it sets the groove and every subsequent take is done off of
that. You can imagine muting the original quantum track after recording
a bass and drum loop over it. **The DNA of the original scratch track
remains.**" Consequences: (a) no Q re-seating feature — amended by
Q22 (2026-09-24): Q never re-seats by itself, but the owner can HAND it
to another track explicitly; (b) **Q survives
its creator** — muting or even deleting the first clip must not change
Q. This settles the P0-3 policy question: Q (and the island zero) is
stored at the island root, not derived from surviving clips. Today's
derived-min behavior, where deleting/shortening a clip silently changes
Q, is confirmed as a bug, not a feature.

**Refinement (2026-07-16, Q13 non-sticky):** "survives its creator"
applies to the *locked* Q — once a second take has committed against it,
the DNA is load-bearing and permanent. While still **provisional** (the
island's only committed content is the Q-definer), Q is not yet DNA:
deleting that sole clip reverts the island to no-Q (a blank slate), and
re-trimming its loop re-establishes Q. Survival and reversibility do not
conflict — they are the locked and provisional phases of the same rule
(see Q13).

**Q2. Is the LCM a fact about the music, or just a fact about the math?**
**RESOLVED — neither; it's a display device.** Owner: "the only goal of
LCM is a very simple overarching principle: all audio should play back
in sync with the music the musician was hearing while they were playing
it. All the math is downstream of that (and in service of making that
situation legible visually)." So: **I1 is the sole timing principle; the
LCM is derived legibility machinery** and must never constrain playback.
The sanctioned exception: explicit edits (dragging clips, changing
launch points or loop windows, non-contiguous ranges) are the user
*deliberately* decoupling a performance from its context. The
"polymetric guest" alternative is therefore moot as a model — but the
practical concern survives as UX: a 5Q take in a 4Q song still explodes
the *visual* cycle ×20 (tasks.md open question 5, warning UX).

**Q4. Is loop-on-collapse a mode error by design?**
**RESOLVED — collapse must be sound-neutral, which convicts the current
implementation.** Owner: "Collapsing just displays the full LCM of the
stack; the sound shouldn't change." That is now invariant **I6b (View
Purity)**. ⚠️ But the implemented and unit-tested Loop-on-Collapse model
(the retired loop-on-collapse model — kernel.md §6; `stack_loop_tests.cc`) does the
opposite: the loop window and an internal transport activate on
collapse, audibly changing playback. **The implementation contradicts
the owner's intent and needs redesign** — most likely: the loop window
gets its own active/bypassed state independent of expansion (with
recording semantics inside an active window to be specified). Tracked in
tasks.md.

**Q8. Why does master time ever reset?**
**RESOLVED by principle.** "Mutating the master clock" is engine-internal
jargon (the transport currently resets/snaps/wraps itself at commit
boundaries); the owner's ruling on Q2 governs: any mechanism is fine iff
I1 holds. kernel.md's monotonic-clock design satisfies I1 by
construction, so the transport simplification is an implementation
choice needing no further design ruling.

### Second batch (Q7 resolved 2026-07-09; Q9 superseded by Q12)

**Q7. Recording is the only non-fractal verb.**
**RESOLVED (2026-07-09) — group arm.** The owner ruled via the drum
use-case: a "drums" stack holds ~5 tracks (one per kit mic, each with
its own input); *"I want to be able to arm the entire stack with one
button — I don't want to have to record each track individually."*
Canon: **arming a stack arms every armable child track; record captures
all of them simultaneously, each from its own input**, sharing one arm
target (the next Q boundary, Q11) and one committed duration (one
performance, N microphones). Refinement (owner, 2026-07-09): **arm
targets emptiness** — a clip that already has content cannot be
re-recorded (consistent with no-overdub-by-design), so group record
"should only record clips that don't already have content and just play
the other ones." Re-recording content is the *takes* feature, not arm. Record is thereby fractal: on a clip it records that
clip; on a stack it records the stack's members. Two companions ruled
at the same time: **templates** — a saved node subtree (structure +
names + input assignments) loadable into a session, so the drum stack
is one click, not five manual setups; and **takes** (direction only,
deferred until the core workflow lands) — re-recording a track must be
a first-class verb ("new take" on the record button, a take list per
clip to switch between), explicitly NOT the duplicate-track/mute-old
workaround. Take storage should slot into the clip model as alternate
content buffers sharing one origin/period — the kernel needs no change.

**Q9. Origins in samples will break under Warp.** **SUPERSEDED by Q12
(2026-07-16)** — the question was ruled in its larger form (rational
musical time) without waiting for warp. Original deferral kept below
for history. *(Owner: "I don't know
what 'warp' means yet — skip.")* TODO with the idea parked for later:
"Warp" is roadmap Segment 8 (design.md Challenges §1) — playing audio
faster/slower without pitch change so material recorded at one tempo can
live inside another (the WSOLA/time-stretch engine). The parked
question: when warp exists, a clip anchored "at sample 88200" is
ambiguous after stretching; anchoring "at beat 5/4 Q" is not. Whether
positions are stored in samples or Q-fractions is cheap to decide before
P0-3 and expensive after. Tracked in tasks.md.

### Second review round (2026-07-07, later)

**Q3. Grid honesty when snapping is disabled.**
**DEFERRED — the premise doesn't exist yet.** Owner wasn't familiar with
"auto-quantize" — clarification: it's this codebase's own term for the
always-snap-to-the-next-Q-boundary recording behavior (recording.md:
"Recording/stopping ALWAYS snaps to the next clean quantum boundary";
Future Features lists "Disable Auto-Quantize"). The question — should x
draw sample-precise origins honestly, or should the grid stay
authoritative — only becomes real if that disable-toggle is ever built.
Parked with that feature.

**Q5. What *is* a one-shot?**
**RESOLVED — the period-source definition.** Owner: "Your proposal
matches my intuition. It basically means that clip doesn't loop
continuously; it plays once when the larger LCM playhead crosses its
anchored location." Canonical definition: **a one-shot is a clip whose
period is the context cycle rather than its own length** — it sounds
once per cycle at its origin, then rests. The garbled inequality in
design.md/recording.md is superseded (both docs updated).
✅ **Implemented 2026-08-06** as the first-class knob
(`period_from_context_` / `setPeriodSource`, tasks.md Tier 3): the
context cycle is passed down per scope (lcm of the LOOPING siblings'
periods — one-shots are excluded from every composition fold, so they
adopt the cycle and never extend it), the ↺/1× rail chip toggles it
(undoable), and the display is the ratified dashed-tile-no-ghosts form.

**Q6. Serial composition semantics.**
**RESOLVED (provisionally).** Owner: chaining a 4Q box into a 6Q box
yields a 10Q total sequence, which loops — "we haven't really finalized
how boxes work." So the serial operator is **concatenation of periods**
(4Q ⧺ 6Q = 10Q cycle), pending full box design in Segment 9. In kernel
terms: a serial group is a composite whose time-map routes each child a
sub-range of the cycle — same primitive as everything else.

**Q11. Where does a mid-cycle record click anchor?**
**RESOLVED (2026-07-09).** Owner: "if you hit record mid-Q, the
recording should start at the next Q (or Q0 if you are in the middle of
the final Q of the LCM sequence)." Canon: **the arm target is always the
next Q boundary in the island frame** — the cycle top is not special; it
is simply the next boundary when you click within the cycle's final Q.
(Matches recording.md Example 4. Mechanism note 2026-07-16: the target
is computed in the HEARD — latency-compensated, zero-relative — frame
via `timing::armTarget`, which makes "clicking just before a boundary
means that boundary" true with no extra tolerance machinery; the old
25% deferral window is deleted, Q14.)

**Q10. Transport with multiple islands.**
**RESOLVED (direction) — one active island at a time, for now.** Owner:
global play loops the *active* island. The long-term vision: build a
song in island A, let it play, establish a new Q for island B
(*"potentially while the existing island is still playing? this kind of
contradicts my first sentence"* — acknowledged as undefined), then
transition (e.g. crossfade) between songs. Ruling for now: **focus on
nailing a single island; the kernel must merely not make multiple
islands impossible.** The kernel satisfies this: an island is a subtree
with its own `(Q, zero)`; concurrent islands are subtrees with
different zeros on the same monotonic clock — nothing global assumes
one Q. Cross-island transitions remain far-future (tasks.md).
*(2026-11-18: the transition is now designed and ruled — New song, the
bed and its fade, "a song is an island" — in station.md §4. It is not
built; the kernel pass it needs is station.md §4.7.)*

### Third review round (2026-07-16)

**Q12. What is the unit of musical position in the engine?**
**RESOLVED — rational musical time, adopted now.** (Subsumes Q9, which
had deferred the sample-vs-Q-fraction question until warp; the
unification audit reframed it as the gate for warp, nested tempi,
time-map phases 2–3, and a device-independent Save/Load format —
unification_audit.md §4.) Owner ruling: **adopt now** (not deferred,
not format-only), represented as a **`QTime` exact rational**
`{int64 num, int64 den}` meaning `(num/den)·Q`, gcd-normalized — not
fixed PPQ ticks (free lengths don't lie on a grid), not float beats
(drift breaks exact LCM math). Adopted with the ruling, as
engineering defaults from the same audit section:

- **D-T3 — the sample/QTime boundary:** physical facts stay samples
  (monotonic clock `t`, island zeros, pre-record ring, buffer
  lengths, calibration C); musical facts become QTime (origin as
  offset from zero, period, window segments, arm targets, Q
  subdivisions). The island owns the exchange rate `Q_samples`
  (established at first commit, as today); warp later = a
  time-varying rate, nested tempi = per-subtree rates — the time-map
  rate term, same primitive.
- **D-T4 — one rounding law:** a single shared
  `toSamples(QTime, island)` used identically by capture and playback
  (I1 survives rounding because both sides round the same), pinned by
  golden vectors. This replaces today's silent integer-division
  lossiness (`Q/8` in `nextStopBoundary`).
- **D-T5 — unsnapped content stays sample-exact:** raw take lengths
  and free-length cuts are physical facts; QTime describes where
  content *belongs*, buffers describe what it *is*.

Sequencing: land before time_maps phases 2–3 and before Save/Load;
migrate mechanically alongside the kernel-completion field deletions
(tasks.md Tier 0/1).

**Q13. Can Q be corrected after the first take?**
**RESOLVED (2026-07-16) — Q re-trim before lock.** Owner (from field
use): *"Usually there is some dead air around the music and I need to
find the right loop region. We need some UX to be able to adjust the
loop regions of Q before recording new tracks. This should only be
possible when there is only the initial Q-defining clip in an island.
Once you start recording new tracks, Q becomes locked."* Canon:

- While the island's only committed content is the Q-defining clip,
  adjusting that clip's loop region **re-establishes the island's
  (Q, zero)**: `Q_samples := window length`, `zero := origin +
  window start` (the performance moment of the trimmed loop's top).
- **Lock is DERIVED, not sticky (owner ruling 2026-07-16):** Q is
  mutable ⟺ the island has **exactly one committed clip**; it is locked
  while ≥2 exist. So the lock is a pure function of committed-clip count,
  not a latched flag — if you later delete back down to one clip, Q
  **re-opens** (and whatever clip is now the sole survivor can redefine
  it). `setQuantum` becomes "re-settable while provisional"; the UI
  reflects the locked/unlocked state on the sole clip's loop handles.
- **Deleting the sole committed clip reverts (Q, zero)** to
  unestablished — nothing defines Q anymore, so the next take
  establishes it fresh (companion to the re-open above; both are the
  count==1 boundary).
- All three transitions (re-trim, revert, re-open) ride the undo log:
  the LoopPoints / Remove edits carry the island `(Q, zero)` so undo
  restores the grid, not just the clip or window.
- **Amendments (2026-07-19, from the two-cursors field bug):**
  (a) the zero contract is now enforced in PLAYBACK — clip windows
  anchor at `origin + loopStart`, so island phase 0 audibly IS the
  trimmed loop's top (see time_maps.md phase-1-extension note; without
  this a sub-Q trim put the arm grid mid-loop). (b) In the trim view
  the ONE playhead (I8) maps into the selection (`selStart +
  islandPos`) and loops exactly over it; the lane draws no separate
  amber cursor. (c) Re-trim is gated on `!hasActiveTake()` — a
  performing take already plays against the grid, so a drag mid-take
  is an ordinary window edit, not a Q change.
- **Q13 FOR GROUPS (owner ruling 2026-08-21 — the fractal twin, from
  the field: "I started with drums" and a first take recorded as a
  group could not be trimmed at all):** a stack whose direct clip
  children are the island's ONLY committed content and are ONE take —
  they share the group's length and its start (identical duration, all
  at the group's own origin — N mics, ≥ 2 of them), whether they were
  recorded together or grafted in later (below); a
  single clip keeps the clip path wherever it lives — is the island's
  **definer stack**, and its window re-establishes (Q, zero) exactly
  as a sole clip's does (`AudioEngine definerStack`; mock
  `definerStackNode`; VM `definerStackOf`). Differences forced by the
  structure, not the law: the window lives on the STACK (it IS the
  part under the window law, session_view.md law 13) and the children
  stay whole. The members' ORIGINS re-anchor together with the zero
  (`origin' := t0 − (pT − start)` for every member, `zero := origin'`
  — the sole-clip math made fractal. Solving the zero alone — the
  2026-08-21 form — made the trimmed loop jump by `start` on every
  release, because a stack window then selected ZERO-relative view
  positions while its members read origin-relative. **That two-frame
  split is gone since Q18** (composition.md §0/§8): every node has its
  own origin, maps select buffer coordinates, and nothing selects
  content by the zero — so `epochViewStep` and the `Edit::origins`
  riders are deleted. time_maps.md §8 keeps the superseded frame). **Lock-collapse (audit 2026-08-30 §3.5,
  reversing the 2026-08-21 "no collapse" line; ONE law since audit
  D6-1, 2026-09-08):** at an arm that records a SECOND thing the
  definer — clip or stack — collapses to its window exactly as
  composition.md §5's row says
  (`Edit::Kind::Collapse`: the leaves keep the window's material, the
  node's subtree moves by the window start, the ancestors anchored on
  it follow (one that holds other content stays), the
  window is consumed; re-open reverses it). Without it the raw inner
  cycle survived the lock incommensurate with Q and poisoned every LCM
  the arm math snapshots. There is no group twin any more — see
  composition.md §5 and §8.
  The trim view renders on the
  group lane (the composite, brackets, "sets tempo"); the mics draw
  whole beneath it in the same buffer frame. Lock remains derived: a
  take of a second thing — a track outside the group, anything recorded
  beside other content — ends the definer state.
  - **THE GRAFT (owner ruling 2026-10-22):** *"a second thing only
    counts if it's actually a second thing — like if I record a new
    track inside the group, that's still just one thing."* One take is
    a fact the engine reads off the tracks, never a tag: a perfect new
    take over the top is indistinguishable from one played in concert,
    so a track that lines up — the group's length, the group's start —
    is part of the take. An arm whose every target is an empty track of
    the defining group (the definer holding all the content; the group
    with no active song, no one-shot, nothing above it remapping time)
    is a GRAFT: no lock, a hand-off stands, and each new track records
    ONE PASS of the group's loop — through its window or cells, else
    the whole loop — stored in the group's frame (its origin, its
    length, content at the group's inner positions), silent wherever
    the pass did not play. The group stays the definer: its window still
    re-trims Q over every member, and a window widened past the pass is
    silence in the graft. A SOLE defining track inside a group grafts
    too: its trim moves up onto the group at the take's settle (the
    hoist, composition.md §5), so the one region covers both. Not a
    graft — the lock as before: a target in a nested group or outside
    the group, a definer beside other content, a group with a song
    (`engine_internal::graftOf`; tests/graft_tests.cc).
  **Two refinements (fresh audit 2026-08-31, fuzz-found —
  docs/archive/loop_region_audit.md §7):** (1) **ONLY GEOMETRY WINS** — a
  re-establishment moves the grid under every OTHER authored window or
  map in the island, stranding it permanently incoherent, so BOTH
  definer paths engage only while the definer's geometry is the
  island's only geometry (`hasActiveGeometryOutside`,
  `src/engine/definer.cc`; a BYPASSED window or cell map is not in use
  and is not geometry; a committed
  clip's full-span [0, D) restricts nothing and is not geometry; a
  recorded commit writes NO window — a take is its whole content unless
  trimmed; only an import whose length falls outside the snap tolerance
  arrives with a provisional window, docs/import.md). Clear
  the other window and the definer power returns. (2) **the
  Q-ESTABLISHMENT SCRUB** — authoring windows/maps pre-Q is legal
  (parts can be authored before the first take), but a free length
  chosen with no grid can be incoherent with the Q the first take
  establishes; at establishment, `scrubIncoherentGeometry` clears
  whatever the new grid cannot carry, with a log. Windows also clear
  by re-establishing: emptying the definer's window restores Q := the
  whole take and zero := origin (the base facts), instead of leaving
  the trimmed Q under a full-length loop.
  - **Members whole is an invariant, kept by the engine:** a recorded
    commit writes no window, so every member of a group take lands
    whole, and the window that trims the group is the stack's own. A
    definer re-trim makes whole any member that still holds a window (a
    state loaded from a bundle), riding its undo entry as
    `Edit::windows`. The trim view
    draws the RAW mixdown (composite `raw` mode: whole takes from 0,
    no window/zero tiling) — the picture under the selection is
    exactly what the mics show beneath, and it never regenerates on a
    release. The VM's selection falls back to the members' common
    window when the stack has none, so an old state still reads what
    the ear hears.
  - **One island, one owner of (Q, zero):** only the session root
    holds island facts. A stack assembled DETACHED (Combine builds the
    new stack before inserting it) was its own `rootNode()`, so
    `addChild`'s establishment stamped the first committed child's
    duration/origin onto it; attached, the subtree then ran on that
    private grid — after a delete-all reverted the root's Q, the next
    group take in that stack committed against the stale one (the
    2026-08-29 dump: children `[0, Q_stale/2)`, root Q = 0, UI and
    engine disagreeing on Q from then on). Since 2026-09-10 (audit
    D14-1 stage 1) attaching a child writes no island facts at all —
    only a commit or an import establishes (Q, zero), on the island
    root — so the invariant holds by construction and the structural
    scrub is gone. Pinned by the NESTED FACTS test
    (tests/qtime_lock_tests.cc).
- **LOCK-COLLAPSE (owner ruling 2026-07-19b — the unifying
  simplification):** the trim is a PRE-LOCK affordance, nothing more.
  The moment a second take ARMS, the definer's window **becomes the
  take** — `duration := Q`, `origin := the window top (= zero)`,
  window consumed, content base shifted (`Edit::CollapseTake`,
  undoable) — *"as if the trimmed clip is the only content there, like
  I recorded it perfectly and didn't need to edit."* After lock the
  looper is an ORDINARY whole-Q looper: no incommensurate buffer
  survives to poison arm boundaries, context loops, heard/intrinsic
  cycle snapshots, or LCMs (field: take 2 anchored at origin − zero =
  56298 ∉ Q·Z; frame exploded to 142336Q). The dead air is undo-only
  state — ⌘Z restores the full buffer and the trim; session save
  writes the collapsed take. The pre-Q-lock state is therefore the
  ONLY state where the model deviates from the plain looper, and it
  ends at arm.
- **Companions (2026-07-19c, field):** (a) **RE-OPEN ⟹ UNCOLLAPSE** —
  deleting back down to the sole take restores its full material with
  the old trim as the window (audio-neutral by construction: the
  windowed playback of the restored buffer is the identical loop), so
  the trim can grow again; rides the Remove edit (undo re-collapses
  via a uuid2 rider). (b) **PHASE-PRESERVING TRIM** — a provisional
  re-trim re-anchors the clip's origin so the buffer position sounding
  at the edit moment does not move (folded into the new window if cut
  off): `origin' := t0 − p_target`, zero := origin' + start as ever.
  The audio and the cursor flow continuously while the handles are
  nudged; the bar line re-derives silently. Legitimate because the
  provisional grid is free — nothing else depends on it yet.
- This refines Q1 (Q survives its creator): survival applies to the
  *locked* Q — the DNA that later takes were performed against. Before
  lock, no other performance depends on Q, so re-trimming breaks
  nothing (I1 is vacuous over an audience of one).
- **Q22 re-opens this state on demand:** handing Q to a track makes it
  the definer beside the others, with one stored fact (the designation)
  that the next arm clears — see Q22.
- **QTime interaction (Q12): none — by design.** The Q-definer's
  window bounds are sample-exact physical facts (D-T5); they *define*
  the exchange rate rather than being expressed in it. Its period is
  exactly its bar count in Q (Q23; 1 to begin with) before and after the
  trim, so a re-trim
  changes `Q_samples` and the zero, never any stored QTime fact.

**Q14. Where does the take tile draw for a mid-cycle take?**
**RESOLVED (2026-07-16) — performed phase is kept; whole cycles fold
away.** Field report (owner): *"record clip 3 starting right before 2Q,
record 2Q in length, stop before end. Expected: clip 3 is anchored from
2Q to 4Q in the timeline. Actual: clip 3 jumps to 0Q-2Q."* This refines
the 2026-07-10 take-marking ruling (*"it doesn't matter how many times
I let clip 1 loop before recording clip 2"*): that ruling is about
whole CYCLE counts, which still fold away — but the performed PHASE
within the cycle is a real fact the display must keep. (The audio
cannot distinguish: a 2Q loop at 2Q sounds identical to one at 0Q —
this is purely take marking.) Canon:

- An **era take** (origin at or after the frame's seated zero) marks
  its bright tile at its performed cycle position, `(origin − zero)
  mod committed-cycle` (the zero is the view's seat, frame.md).
- A **pre-frame take** (a take older than the seated zero) has no
  honest performed position in the current frame and marks the first
  full repetition (the 2026-07-10 behavior survives for exactly these).

Fixed alongside (same field flow, engine side): the anticipatory-window
DEFERRAL overshot the anchor by a full Q when latency compensation was
small (uncalibrated I/O) — deleted; `armTarget` over the heard
(latency-compensated) clock already lands any click before a boundary
ON that boundary, which is all the "pickup" ever needed. The vocabulary
entry's "clicking within 25% of Q before a boundary means that
boundary" holds trivially: ANY click before a boundary means that
boundary now.

**Q14b (2026-07-16, same session — the frame-explosion follow-up).**
Owner: *"record clip 4 0Q-5Q — the timeline blows up to a big LCM (as
expected) but the wrong section of clip 4 is highlighted"* (it drew at
12Q–17Q of the new 20Q frame — its raw position, the whole-cycle count
leaking back in once the fold modulus grew). Canon, completing Q14:

- Each take records its **heard frame** (`contextCycle`: the committed
  island cycle at its arm). The take tile marks at the tile ≡ its heard
  PHASE (mod contextCycle) — stable across frame growth and any move of
  the seated zero, for positive and negative rel alike (this subsumes
  the era/pre-frame split; takes with no contextCycle keep
  first-full-rep).
- **A take shows in the cycle it started in.** Ruled here as "every
  cycle growth re-bases the island zero to the take's heard top";
  since 2026-09-16 the same picture is the view's seating (frame.md)
  and no island fact moves at commit. The polyrhythmic keep-the-zero
  rule that preceded both teleported the take at commit. "The cursor
  sails on" refers to the WATCHED cursor, continuous through commit by
  construction.

**Q14c (2026-07-16, same session): ghosts show what SOUNDS.** Owner
ratified the windowed-lane rendering rule: a windowed clip's ghost
tiles are ECHOES of the window segment at its audible repetitions,
in a visibly different (cool) tone — *"the missing piece … is
distinguishing between ghosts and original-audio-outside-current-
loop-window … maybe an entirely different color for ghosts."* The take
tile is the ONE place that renders recorded truth (original material,
dimmed outside the brackets — the standing visual proof that a window
edit is reversible, I9); everywhere else renders audible truth,
matching the composite (Q14b/D13). Window dims apply only to the take
tile on clip lanes.

Follow-up ruling (owner, same day): *"it seems like the ghosts of
clip 1 should be teal too"* — correct, and ratified as the uniform
color grammar: the echo tone marks **every** ghost tile (they are all
audible repetitions, windowed or not, clips and groups alike — I5);
warm tape hues are reserved for MATERIAL (the take tile, the live
recording bar, the group composite). Presence still differs: full-take
ghosts stay quiet (0.22 — they duplicate the adjacent bright take)
while window echoes are more present (0.38 — they are the only visible
representation of what sounds there).

**Q15. Where does a take anchor when windows shorten the heard cycle?**
**RESOLVED (2026-07-16) — the heard-frame origin fold.** Field report
(owner): with a 4Q clip windowed to [2,3), the heard cycle collapses to
1Q and the cursor loops 1Q; arming then anchored the take at a Q slot
of the intrinsic 4Q frame the performer could neither hear nor see —
*"I hit record… trying to start at 0Q. It started recording at 1Q
instead!"* Analysis: the heard world is exactly heard-cycle-periodic
(E-C is exact), so every anchor in `origin − k·heardCycle` is **audibly
identical**; the engine was die-rolling among equivalents and surfacing
the roll. Re-basing the zero instead would rotate other lanes
(violates I4: whole-INTRINSIC-cycle moves are the only phase-neutral
ones); waiting for the 0-mod-intrinsic boundary would stall recording
up to a full frame (violates Q11 responsiveness). Canon: **capture
starts at the real next heard boundary (Q11 unchanged), but the STORED
origin is the equivalence-class representative folded back by whole
heard cycles into the first heard window of the intrinsic frame** —
the take anchors where the cursor actually sweeps. I1 holds exactly
(playback shifts by whole heard cycles); nothing else moves; a no-op
whenever heard == intrinsic (the windowless mainline). The island
snapshots BOTH cycles at arm: intrinsic (`lcm_before_take_` — re-base
baseline and fold frame; windows must not leak into zero permanence)
and heard (`heard_cycle_at_arm_` — the fold step, and now the true
source of each take's `contextCycle`).
**REVERSED (2026-09-09, owner — see §5 "NO ORIGIN FOLD").** The
"audibly identical" premise was wrong whenever the heard cycle does
not divide the take: the folded take restarts mid-phrase right after
it ends. The origin is the capture boundary; the 2026-07-16 field
complaint ("started recording at 1Q instead of 0Q") is a DISPLAY fact
that Q14's contextCycle marking already handles. The heard snapshot
stays (`heard_cycle_at_arm_`, the source of each take's `contextCycle`);
the intrinsic one lost its last reader with the fold and is gone.

### Fourth review round (2026-08-13)

**Q16. What is per-node Play/Stop in a one-transport world?**
**RESOLVED (2026-08-13) — superseded; solo canon pinned.** design.md
§3's "Play/Stop: toggle playback of the specific node" predates Q10
(one active island; global play loops it as a whole) and the prime
invariant's everything-sounds-together model. In that world, "play
just this node" *is* solo + transport on, and "stop this node" *is*
mute — a third per-node play state would be a mute-shaped flag under
another name (the mock's vestigial `isPlaying`/`togglePlay` is exactly
that residue; it dies with this ruling). Owner ruled: **superseded** —
mute/solo plus the one transport ARE the per-node play controls. What
the checkbox still owes is solo semantics, ruled in the same pass:
**solo is island-wide** (any solo mutes every leaf without a soloed
ancestor, anywhere in the island — not just among siblings),
**additive** (multiple solos sum; never radio-button), and **fractal**
(solo on a group solos its subtree — I5, the same shape fx/gain/arm
took). Deserves the group-arm treatment: a C++ invariant test naming
all three properties, plus the mock twin.

**Q17. What does + create?**
**RESOLVED (2026-08-13) — every + is a template picker.** Owner, from
the field flow: *"almost always you will want to create a new track
and pick a template, even if the template is basically just a named
input (like Guitar – input 3)."* So the creation menu is not an
advanced-options escape hatch off a fast path — **templates are the
path, and the bare empty track is the degenerate template**. This also
dissolves the apparent tension with post-hoc grouping (2026-07-19h): a
"Drums" menu item is not an upfront structural decision but a
*recalled* one — the 5-mic decision was made once and saved; the
template replays it. Canon:

- **One control, no second button.** Every + affordance (top-level
  ＋ Track, group rail +, the add-row) opens the SAME menu; group
  entry points insert into their group. A separate "…" menu button
  was considered and rejected: its menu would be a strict superset of
  +, which is the tell that they are one control — splitting one verb
  across two targets makes every add a which-button decision.
- **Fixed default under the cursor.** The menu opens with a "Track"
  row (bare clip, default input) anchored directly under the pointer —
  click-click in place reproduces today's one-verb behavior. FIXED,
  not last-used: muscle memory needs the same thing under the cursor
  every time; an adaptive default sabotages the double-click habit.
- **Templates listed below** — the user's subtree library (Guitar,
  Bass, Drums…). Two clicks either way, and the template click
  *replaces* work rather than adding it: picking "Guitar – input 3"
  does the rename + input-pick (+ stereo pair) it saves.
- **Subtree templates (the Q7 companion, now landing).**
  Save-from-selection: a "Save as template" verb on any track or
  group. Capture = **structure + names + input assignments** (Q7's
  canon minimum; the on-disk format stays additive so fx/gain/pan can
  ride along later without migration). **Global library**, user-level
  — Guitar follows you into every project; deliberately distinct from
  projects.md's whole-session templates. A group template ("Drums" →
  5 named, routed tracks) lands as ONE undoable insert-subtree edit;
  Q7's group ● then gives arm-all-N for free. A group's SONG rides
  along (S14, sequencer.md §7): its steps as Q counts, landing in the
  destination's song grid — on an island with no Q written in it, so
  the first take re-lands it like any song set there.
- **The spark stays one gesture, keyboard-shaped.** With an empty
  project, `R` creates + arms the default track — the R canon's
  no-selection case extended down to zero lanes. Launch → R →
  recording.
- **Boot empty.** `ensureLaunchSession`'s seeded "Track 1" — and the
  auto-load-last-session-template behavior built around it — retires.
  Owner: *"when I am making real music, I'll decide which instrument
  I am using to form the Q."* Whole-session templates remain an
  explicit save-as / new-from choice in the projects UI.

End-state journeys: scratch spark = launch → `R` → recording (one
key); real music = + → Guitar → ● (three clicks, and the track is
already named and routed).

### Fifth review round (2026-09-24)

**Q22. Can another track take over Q?**
**RESOLVED (2026-09-24) — yes, by hand, and loops that no longer fit
drift.** Owner, from the field: *"I recorded a keyboard part and set
the loop region, established Q. It was sort of arhythmic … I recorded a
drum track while listening to this loop … It sounds amazing but now I
am stuck because the first track established the Q but I really want
the amazing drum track to be the Q definer."* Two choices were put to
the owner and both ruled the same day:

- **Hand-off = re-open Q13 on that track.** The rail's Q lamp, unlit
  and hover-revealed on any track that could take Q, hands Q to it
  (`setDefiner`): it becomes THE definer — Q := its loop, the zero :=
  its loop top, nothing sounds different — and trims exactly like a
  first take (the trim view, cyan brackets, sub-Q, "sets tempo").
  Recording the next track locks it again (the Q13 lock-collapse) —
  unless the track is grafted into it, which is no second thing (Q13
  for groups: the hand-off stands, and one handed to a sole track
  inside a group passes to the group with the hoist).
  One undo step. Targets: a committed looping clip, or a group whose
  tracks are one take (Q13 for groups); nothing above it may remap time
  (an active map, a song or a one-shot's fold). A lock-collapsed target
  uncollapses first (re-open ⟹ uncollapse), so its loop can grow again —
  unless a region was drawn on it since the lock, which the old trim
  would audibly replace.
- **Beside other tracks the definer keeps its timing.** Its trims move
  Q and the zero, never its origin (loop_selection.md §9 P1: nothing
  re-times unless the user does it); only a definer holding all the
  content re-anchors phase-preservingly (Q13).
- **Loops that no longer fit DRIFT** (asked: drift / only allow fitting
  loops / restart them each loop — ruled drift). A recorded loop whose
  length is neither a multiple nor a divisor of the new Q keeps playing
  exactly as recorded and lines up differently every pass — the rolling
  the drums were played against. It folds into no cycle (the period
  law's drift clause, composition.md §3; engine_lcm_guard.md), so no
  frame explodes; its lane is badged ↯ and draws the pass that sounds;
  it never seats the frame (frame.md). "Restart it every loop" remains
  the ordinary one-shot (1×) knob.

This amends Q1 (a) and the 2026-08-09 coherence ruling's carve-out
("unless I am modifying the original Q-defining clip" — the handed-to
track is that clip). The owner's companion ask, a Q that is a
SUBDIVISION of the definer's loop, is Q23.

### Sixth review round (2026-12-31)

**Q23. Must Q be the whole first loop?**
**RESOLVED (2026-12-31) — no: the loop is as many bars as you say, and Q
is one bar.** A 20 s first loop made Q 20 s, so every arm and every
missed stop waited up to 20 s. The transport's Q line opens a count,
"The loop is [N] bars". Owner: *"I agree we should allow typing in a
whole number. I doubt we ever want to x2, so probably the only shortcut
that makes sense would be /2."*

- **Any whole number, starting at 1**, which is Q as the whole loop. No
  time signature: Celestrian has no meter (Q21), and a bar is whatever
  the count makes it. Seven bars of 5/4 is 7.
- **One shortcut, ÷2.** It halves Q, so the count doubles. There is no ×2.
- **At any time** after the first take, before the lock or after it, as
  one undo step (`setLoopBars`). With no definer the count is over the
  loop that set Q. A hand-off (Q22) starts over at 1, and so does an
  emptied island.
- **Nothing sounds different.** Songs keep their time, not their count
  of Qs. What follows Q as a unit does change: a loop-synced echo and
  the synth's arpeggiator are timed in fractions of a Q.
- **Bars are whole samples.** When the count does not divide the loop,
  the few samples left over (fewer than one a bar) come off, and every
  other loop, song and placement shrinks in the same proportion, so what
  lined up still does. Without that, loops recorded over the first would
  drift against it.
- **A trim keeps the count:** the definer trimmed shorter is the same
  number of shorter bars. Its end gives up the samples that do not fit.
  A Pocket pick is whole bars already, so on the definer Q stands and the
  count becomes the pick's.
- **The count goes with the loop that sets Q.** When an edit leaves
  another loop setting it (the first loop deleted), the count is how many
  bars that loop holds; the menu shows none while that is no whole number.
- **Refused** when a loop that is whole on the grid would not be whole
  on the new one (a one-bar bass over a two-bar loop cannot become a bar
  and a half): it would drift. ÷2 always fits whole-bar loops.

Not built: the trim view draws bar lines only when the whole take is a
whole number of bars, and Pocket does not set the count from a
first take yet (Q-P6).

---

*Companion: `kernel.md` — the claim that one stored number per clip
(origin) plus one monotonic clock makes I1–I8 true by construction.*
