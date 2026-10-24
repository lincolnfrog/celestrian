# Time-Maps: Loop Windows, Non-Contiguous Selections, and Recording Through Them

> Status: **spec**. A loop window, a trim, and a non-contiguous drum
> selection are one object — the time-map. Companions: kernel.md (the
> playback equation), composition.md (Q18: every node has an origin),
> engine_lcm_guard.md (map coherence is categorical). Index:
> docs/README.md.
>
> §8 records the designs that were tried and rejected on the way here.
> It is the only backward-looking section; §1–§7 state present law.

**Contents**

1. [Motivation](#1-motivation)
2. [The primitive](#2-the-primitive)
3. [Recording through an active map](#3-recording-through-an-active-map)
4. [Non-contiguous selections (the drum case)](#4-non-contiguous-selections-the-drum-case)
5. [Anchoring: where a map's phase comes from](#5-anchoring-where-a-maps-phase-comes-from)
6. [The editing surfaces](#6-the-editing-surfaces)
7. [Implementation and pins](#7-implementation-and-pins)
8. [Appendix — alternatives considered and rejected](#8-appendix--alternatives-considered-and-rejected)

---

## 1. Motivation

Three open problems, one object:

1. **Loop-on-Collapse violates I6b** (owner ruling: "collapsing just
   displays the full LCM; the sound shouldn't change"). The superseded
   model activated the stack loop window on collapse and ran a private
   `internal_transport_` clock that restarted at the collapse moment —
   sound changed from a view action, and phase depended on *when* you
   collapsed (a second clock, violating I8).
2. **Recording inside a windowed stack** needs defined semantics that
   honor Audio Memory (I1) without promising the impossible.
3. **Non-contiguous looping selections** (e.g. the stack loops Q1 & Q3,
   skipping Q2 & Q4 — critical for drum tracks) need a home that also
   answers №2.

---

## 2. The primitive

A **time-map** is an ordered list of segments over a node's inner
timeline:

```text
map    = { state: none | active | bypassed,
           segments: [ [a1, b1), [a2, b2), ... ] }
period = Σ (bi − ai)
a0     = mapOffset(0)
inner(t) = mapOffset((t − origin − a0) mod period)
t_child  = origin + inner(t)
```

The same object serves clips and stacks (Q18, composition.md §2): every
node has an origin, and the map anchors at `origin + a0`.

- **Origin-anchored phase.** `inner` is a pure function of the node's
  own origin and the monotonic clock — no stored counter, no dependence
  on when the user collapsed anything.
- **One implementation, fractal (I5).** A clip's loop region is a
  one-segment map; a stack's window is the same object; non-contiguous
  selections are multi-segment maps; Warp (Segment 8) later adds a rate
  term to the same primitive.
- **View purity (I6b).** Expand/collapse changes *nothing* audible. The
  `active/bypassed` state is data, edited by an explicit toggle. Collapse
  is purely a display choice.
- **Period contribution.** An active map makes the node contribute
  `period` — not its full inner duration — to the parent cycle
  (design_language.md E-C), deterministically and independent of view
  state.
- **Segments select buffer coordinates.** A window `[ws, we)` selects
  buffer samples `[ws, we)`; a multi-segment map walks its segments in
  buffer coordinates. Nothing selects content by the zero, so a zero
  move on its own never re-selects a windowed group's material. Pinned
  by `tests/content_frame_tests.cc` — which buffer sample is audible,
  not which phase is published.

---

## 3. Recording through an active map

**Semantics: the take is captured into the node's INNER timeline,
through the map.** No new invariant is needed — this is what the
existing plumbing does once the map drives the child clock:

- Children receive time via `context.master_pos`, which the mapping node
  maps before passing down.
- Capture is arrival-time based: the clip writes content at whatever
  positions its clock names. Under a `{Q1, Q3}` map, audio performed
  during the heard Q1-pass lands at inner Q1; the Q3-pass at inner Q3;
  inner Q2/Q4 stay empty.

Consequences, all falling out of the storage model:

| Situation | Behavior |
|---|---|
| Map unchanged | Playback through the map reproduces exactly what was heard — **I1 holds by construction** |
| Map deactivated/edited | The clip plays its inner timeline honestly: content where you played, gaps where you didn't, seam-crossing phrases split *at the seams* (where the performance was actually stitched) |
| Same map re-activated | **Full coherence returns** — nothing was baked; the degradation is a round trip, not a cliff |

The coherence question is settled by the owner's Q2 ruling: *editing
loop points is deliberate decoupling*.

> **The Degradation Contract** (invariant I9, design_language.md). The
> design does not owe coherence across window changes — no design can
> deliver it. What it owes is **predictable, non-destructive, reversible
> degradation**: deactivate the window and the clip plays its inner
> timeline honestly — content where you played, silence where you
> didn't, seam-crossing phrases split exactly where the performance was
> stitched. Nothing is ever baked, so re-activating the same window
> restores full coherence.

### The one-period cap (inherent, not chosen)

A looping map makes inner time revisit itself; a take longer than one
window period would overwrite its own first pass, and Celestrian has no
overdub by design. Therefore: **a take recorded through an active map
uses the window as its context loop and commits at ≤ one window
period** (hysteresis snapping as usual, computed in *heard* time). This
applies to contiguous windows equally — it is the price of any map that
loops child time. (Ordinary recording over looping clips never hits
this: island time is monotonic; clips loop, the timeline doesn't.)

### Arm/anchor semantics

Arm math runs in heard (mapped) time — you anchor against what you
hear, per the Q11 rule (next Q boundary) — then the anchor maps to an
inner-time origin through the map. Anchors land inside visited segments
by construction.

### Ruled behaviour (owner, 2026-07-09)

1. **Bypassed map → plain recording** (full inner timeline).
2. **Through-map takes commit at the mapping node's full cycle** (e.g.
   4Q) — what it plays with no map, its domain — with **literal
   silence** in unvisited regions — one dense, zero-initialized buffer,
   exactly what capture already produces.
3. **Record through the active map**, with a visual cue that a map is
   shaping time.

---

## 4. Non-contiguous selections (the drum case)

A `{Q1, Q3}` selection over a 4Q stack is simply
`segments = [[1Q,2Q), [3Q,4Q)]`, period 2Q.

### The seam theorem (groove-transparent cuts)

A cut is **groove-transparent iff the amount of time removed is a
multiple of Q** — the seam jumps inner time by `kQ`, so content phase
mod Q is continuous through it and the downbeat grid never hiccups.
Segment *boundaries* may sit anywhere (mid-Q punch-outs are fine); only
the removed *length* matters. Q-cell toggles are the special case where
boundaries lie on the grid. Corollary: if the inner span is a Q multiple
and every removal is a Q multiple, the map's period stays a Q multiple
and the parent LCM stays sane.

### Coherence is categorical

Every map/window period is a whole multiple or exact divisor of Q,
refused categorically by the editor, the engine and the mock
(engine_lcm_guard.md). There is no free-length escape hatch; the `⚠`
badge in the editor is defensive display only.

### The gestures

The map machinery permits arbitrary segments; coherence assistance lives
entirely in the editor.

- **Cell cut.** Double-click the take → a 1Q cut on that Q cell — a
  step-sequencer gesture, natural for drums.
- **Punch cut.** Drag inside the waveform to place a cut's in-point;
  the out-point **snaps to in + kQ** — the two edges are linked and move
  in lockstep, so incoherent cuts are impossible. The dimmed cut band
  carries a length badge ("1Q", "2Q"). This generalizes design.md's
  original "Conservation of Loop Length" linked-edge rule to modular
  arithmetic.
- **Heal.** Double-click a cut, or right-click any seam handle, chip, or
  cut band; on a heard lane, double-click or right-click a cut's splice
  — or ⇧-drag it until the material before it closes the cut (§6).

The vocabulary splits cleanly: leading/trailing exclusions are the
**window brackets'** domain; **bands** are only the INNER gaps. The two
gestures never overlap.

Recording through a punch-cut map needs nothing extra: heard time is
groove-continuous across seams (the theorem), so arm math is unaffected;
capture write positions simply jump by kQ at each seam, which
arrival-based capture handles by construction.

**Deferred refinements:** zero-crossing micro-snap at seams (design.md
"Intelligent Edge Analysis") adjusting BOTH edges by the same amount so
the kQ length is preserved; a seam-audition control that loops playback
across the splice before committing; the true heard-frame unroll of a
mapped group's children (it breaks the shared vertical time grid and
needs its own ruling).

---

## 5. Anchoring: where a map's phase comes from

### The anchoring law

`inner(t) = mapOffset((t − origin − a0) mod period)` for clips and
stacks alike. Its single-segment case is `origin + loopStart` anchoring:
the window's content sounds at its OWN performed moment (mod len), the
un-windowed case (`start = 0`) unchanged. Pinned in
`tests/qtime_lock_tests.cc` ("windowed playback anchors at origin +
loopStart").

### The resting view is heard time

A windowed clip lane displays the window's CONTENT tiled where it
audibly sounds (displayed period = window length; every rep carries the
segment src); the display frame is the audible cycle; the one white
cursor is honest on every lane. Heard tiles sit on the frame grid with
the loop's phase baked in as content rotation (`srcTopFrac`) — a loop
that fills the frame is ALL material, so there are no wrap slivers and
no false ghosts, and cross-lane phase alignment (I2) is preserved.
Tiles are painted per pixel column through the same mapping (each
column's heard phase → `mapOffset` → its fractional raw range), so a
slide repaints only the strip its seams sweep — session_view.md
display law 16. The loop's top is the `↺` handle and each splice its
own handle (§6, 2026-09-24 — they replaced the paired trim grips).

This is session_view.md law 13 as amended: law 13's original concern —
content hidden with no way to see it — is answered by the editing
surfaces in §6, not by refusing to reframe.

### Where the frame starts

The anchoring law says where a loop's content *sounds*. Where the
frame's left edge sits is a separate fact, and it is not stored: the
view **seats** the zero from the lanes in the order they are shown —
the first loop longer than Q places it (its ↺ is the left edge), and
every other loop slots in where its ↺ falls, wrap ghosted (owner,
2026-09-29). The full statement, the pictures and the
rulings live in frame.md. No map edit and no commit moves an island
fact; the island zero is the first take's origin, Q's grid phase, and
only a Q13 re-trim or a seek moves it.

The case the rule exists for — A is 1Q, B a 10Q take, digits are B's
Qs; every state drawn is one the user sees:

```text
record A, 1Q            A  |a   |

record B, 10Q           B  |0   |1   |2   |3   |4   |5   |6   |7   |8   |9   |
                        A  |a   |a   |a   |a   |a   |a   |a   |a   |a   |a   |

window B to 6Q..10Q     B  |6   |7   |8   |9   |     A constrains nothing;
                        A  |a   |a   |a   |a   |     B's top seats the frame
```

And the case that needs no rule — A is a 2Q loop, B a 4Q loop whose
top falls 1Q after A's — is drawn honestly, wrap ghosted:

```text
     0    1    2    3
A    |p   |q   |p   |q   |
B    |4   |1   |2   |3   |     offset 1Q; ↺ marks the loop's top
```

A map edit while playing re-anchors the edited lane's origin (next
section) and nothing else; the seating re-derives from the new origin,
and the map-gesture pin holds the zero for the length of a drag.

### The continuity re-anchor

A map edit changes a clip's period, and the anchoring law re-derives its
phase from that period — so without intervention *which* cell is
sounding jumps arbitrarily at the commit. `continuityOrigin` (engine and
mock in lockstep) keeps the sounding sample sounding:

- **Only while the new map still covers the sounding position.** When
  the edit deletes what you are hearing, origin stays FIXED — the
  audible jump is expected (you removed that sound), and the lane stays
  anchored at the click.
- **I4 as amended:** for whole-Q maps origin moves by whole Qs only, so
  the anchor's grid phase (mod Q) is exactly preserved. Which cell
  aligns re-derives from the edit instant — the looper's
  launch-quantized feel. The re-anchor preserves whatever phase the
  origin HAS: a re-timed origin (§7, `setTiming`), which may sit
  anywhere (owner, 2026-09-24: an explicit re-time moves an origin by
  any amount), keeps its sub-Q offset through every map edit, and the
  re-anchor never counts toward the clip's `retime`.
- **The least move (seam-model SM-4, 2026-09-23).** Every origin
  congruent modulo the node's fold (its period; a one-shot's context
  cycle) sounds the same sample, and the solve `t0 − heard phase`
  answers the MOST RECENT pass — the old origin plus every whole pass
  played since. The origin is therefore the representative **nearest
  the old one** (`heard::nearestRepresentative`): a trim moves it by
  the least whole-Q amount, and **a pure slide never re-anchors** —
  moving the window (length held) leaves the sounding sample's heard
  phase where it was, so the old origin is itself the answer. Before
  this the pass count leaked out: the view seats from absolute tops
  (frame.md), so the same slide re-seated the frame or not with the
  parity of the pass count, a group's composite re-keyed, and bypass
  played the take away from where it was performed (the Degradation
  Contract). The fold, not lcm(fold, Q): the fold is a multiple or a
  divisor of Q, so a whole-Q solve stays whole-Q either way, and for a
  sub-Q loop only the fold is free of the pass count.
- **Playing only.** Idle edits keep the deterministic fixed-origin
  layout.
- **Never under a bypass.** A bypassed node plays whole before the
  edit and whole after it: nothing heard changes, so nothing
  re-anchors. Drawing or cutting a map on a bypassed, playing take
  leaves its origin where it was.

Net behaviour for the origin: a cut AFTER the playing point causes no
re-anchor and no jump; BEFORE it, the least whole-Q re-anchor and no
jump; AT it, no re-anchor and one expected jump; a slide, none at all.
Where the loop then sits on screen is the view's seating (frame.md),
in every case. The algebra is `heard::continuityOriginFor` (mock twin
`mock/heard.js continuityOriginFor`), golden-pinned by
`continuity_origin_cases`; engine-level continuity tests in
`tests/time_map_record_tests.cc`, scenario S40, the mock journeys in
`ui/js/tests/continuity_origin.test.mjs`; the I4 regression pin asserts
the mod-Q invariant and that a playing slide keeps the origin.

### Q13: the definer's re-trim

While the island's only committed content is the Q-defining clip (or
definer stack), a segments re-trim re-establishes `Q := period`,
`zero := origin' + a0`, with the phase-preserving origin re-anchor
generalized through the map inverse (`heardOffsetOf`). One law for
both verbs, by a window or by cells and whether or not a map was in
force before the edit (`soleDefinerOrigin`, `src/engine/map_edits.cc`;
`heard::originForHeard`, golden `origin_for_heard_cases`): **a re-trim
that still plays the sounding sample keeps it sounding; one that
REMOVES it goes on at its CONTENT FOLD** — content position `p` sounds
on as heard phase `(p − a0) mod P` of the new map (`a0` its first
start, `P` its period), as if the new loop had been repeating along the
take. For one window that is the window's own fold; for cuts on bar
lines it keeps the take's beat within the bar. (A 40000 take playing
27648: the window [12000, 20000) goes on at 19648, the cuts
[12000, 16000) + [20000, 24000) at 23648 — and at 23680 when playing
27680 under [10000, 30000).)

Lock-collapse of a multi-segment definer is a **splice copy** — kept
cells into an exact-size buffer — and the edit inverse owns the
pre-splice buffer and map, so undo un-splices (`Edit::Kind::Collapse`;
the owned-subtree precedent). **A splice leaves NO window on the
take**: the kept cells ARE the take, and whole is no window — the same
state the single-window collapse leaves (`windowActive` false,
`loopEnd` 0). Every take of the slot is cut to the same cells, a MIDI
take's notes too, and a comp is flattened into the active take
(takes.md §3). Undo puts the cut map back; redo splices again.

**A bypassed map is not in use** (owner, 2026-10-11: least surprise — a
bypassed map means "record without it"). At the second arm a bypassed
definer map is neither collapsed (one window) nor spliced (cells): the
take stays whole, the map stays stored and bypassed, and no undo entry
is made for it. Nor is a bypassed map GEOMETRY when the definer is
judged — a bypassed window or cell map on a sibling does not stop the
sole take from being the definer.

Full statement of Q13, including the group case, lives in
design_language.md.

---

## 6. The editing surfaces

Two surfaces, one law (`ui/js/session_view/map_core.js`). The **lane**
edits in heard time where heard time is exact and in raw time where it
is not: a SWAP (a splice slid, the period held) changes only the strip
it sweeps (the anchoring law, loop_selection.md §4.1), so it is direct
manipulation on the heard lane; a LENGTH change re-tiles every repeat
and often the frame (§4.2 there), so it cannot be drawn in place and
opens the raw take (the same-scale reveal). The **region panel** edits
in raw time throughout. Both are one protocol: `setSegments` for the
map, `setTiming` for the one gesture that re-times (the ↺, §7).

### The lane: splices and the top (loop-region phase 2, 2026-09-24)

A committed heard lane — clip or group, not a one-shot, not the
Q-definer — wears two kinds of handle in their own layer
(`splice_handles.js`, `.lr-*`), outside the keyed overlay: positioned on
every patch, they move with a drag's local preview and with the frame
when it moves onto a new seat. A **plain
loop** — a clip with no map, its whole take looping — wears the ↺ alone:
nothing to swap, so no splice, but its timing is the ↺'s to shift ("my
drum loop is 40 ms late").

| Element | Gesture |
|---|---|
| **Splice** handle on every heard repeat of the wrap (where the loop's end jumps back to its start) and of each inner cut — a splice resting on the frame's left edge shows at the right edge too (`.lr-end`, the loop's END); grabbed by the lane's LOWER half, its tab on the bottom edge ("splice", "‖ 1Q") | drag = **swap** (`slideSeam`: the wrap moves the first start and the last end together, a cut slides between its neighbours; whole Q from the grab — `slideSeamWhole`, never the clamp's fractional bound — ⌥ free); ⇧-drag = **length** at that splice (`lengthAtSeam`, through the reveal below); a cut's splice: double-click / right-click = heal |
| **↺ top** on every heard repeat of the loop's one, wherever the clip can be re-timed (`canRetime`, or inert under the recording gate — `retimeLocked`): a heard map, and a plain loop (at `topHeardQ + k·S`, S its take). Grabbed by the UPPER half, its tab "↺ top" on the top edge — on a plain loop by the tab only, since its line sits on the latent start bracket, which keeps its press. Never on a one-shot, the Q-definer, a child under a parent's map, comp mode (the cells own the take tile) or a **bypassed map** (its raw-framed brackets own the lane; the panel's "Timing as played" still reaches it) | drag = **shift**: the origin moves with the hand (`setTiming`; whole Q, ⌥ fine) — the audio, the ↺ and the splices move together |
| The lane body | double-click = a 1Q cell cut (§4) |
| `[` / `]`, `{` / `}` | walk the viewport through the take tile's splices and ↺ / jump to the outermost |

- **The swap is previewed locally.** Each move sets the lane's pending
  edit (`pending_edits.js`: the segments, and the top the engine will
  land on) and re-derives from the last poll at once (`requestRender`),
  so the tiles change under the pointer with no round trip; live
  commits stream at most every 90 ms under one undo step; a badge
  names the swap, a dashed ghost marks the whole-Q landing, and the
  swept strip is tinted by the SIGNED drag distance (never "the short
  way round"). The ↺ stays put — unless the new region drops its
  sample, when it resets to the region start (the reconcile rule, §7),
  as the preview already shows. The shift previews the same way (the
  origin moved locally). The top previewed is the ENGINE's own
  (`lane.storedTopQ`, the published `loopTop`), never the ↺ as shown:
  on a loop that slots into the frame the ↺ shows where it starts
  playing (frame.md §1), which the engine does not publish, and a
  preview predicted from it never matched the commit's answer — it
  outlived the commit by the whole hold cap, so an undo or a nudge made
  meanwhile did not show (2026-10-01; `swap_preview.test.mjs`). An
  undo or redo drops any preview still up (`edit_verdict.js`
  `dropStale`): no poll will ever match it.
- **Whole Qs, never a sliver (2026-10-01).** A plain drag moves by the
  largest whole number of Qs its clamp allows (`slideSeamWhole`), 0
  when none fits. `slideSeam`'s own bound — the take's edge, the 1/64 Q
  segment floor — is fractional: asked for a whole Q it could not have,
  it landed ON the bound, so a cut dragged toward a 1Q neighbour left a
  1/64 Q sliver of material playing at the splice, and a drag into the
  take's edge re-gridded a free offset. ⌥ still reaches the bound.
- **Both edges (2026-10-01).** A splice ON the frame's left edge is the
  end of the last repeat too, and shows at the right edge as well
  (`spliceSpots`, `.lr-end`): the loop's END handle — the "right
  handle" the owner missed on 2026-08-18. ⇧ moves the end of the
  material BEFORE a splice, so the right-edge handle shortens by
  dragging INWARD, the material it gives up in view; the left-edge one
  lengthens the same way. Since 2026-09-29 the loop that places the
  frame has its wrap on the left edge always; with that handle alone a
  shorter loop meant dragging off the lane, where the reveal's edge pan
  ran the length away (1.2Q of hand took 3Q). On a loop shorter than
  the frame the right-edge handle ends a ghost repeat, and is a ghost.
- **Independent handles.** The ↺ and a splice coincide on a fresh take
  (an unset top IS the region start) and come apart on a swap; each
  grabs by its own half, so either is always reachable.
- **Ghosts** (session_view.md §3). On a loop shorter than the frame only
  the take tile's handles wear tabs; a ghost repeat's is a faint line
  whose tab shows on hover, still grabbable, and never a teleport stop.
  A plain loop's take tile sits where it was performed, so its ↺ wears
  the tab in the take's PASS — the tile, or the part the frame's end
  clips, sounding at its start (`inTakePass`): a top moved into the take
  can sound there, and its one ↺ must not be a tabless ghost.
- **Created mid-gesture, removed after.** A repeat entering the frame
  mid-drag gets its handle at once; nothing is removed until the
  gesture ends (the grabbed handle holds the pointer capture), and the
  grabbed handle keeps standing for the repeat nearest the hand.
- **A reset ↺ lands at once; the frame moves onto it.** An instant edit
  that resets the ↺ — a cut, heal, nudge, undo or redo dropping its raw
  sample — puts it on its new place with no glide of its own (the
  ~380 ms ↺ glide of 2026-09-24 was retired 2026-10-01). On the loop
  that places the frame that moves the seat, and the whole frame then
  moves onto it — every lane, the ruler and the cursor together,
  ~200 ms (the re-seat tween, frame.md §1) — once no pin holds the
  frame (a nudge chain's, a drag's). A slotted-in loop's ↺ rests at the
  left edge always: it never moves on screen.
- **The recording gate** draws every handle inert (`.lr-inert`, the
  gate's tooltip, no gesture). The ↺ reads the VM's own verdict,
  `retimeLocked` (re-timeable but for the gate): the map chrome's
  `bandLocked` needs a ≥ 2Q take, and a 1Q loop's ↺ would vanish.
- **What else keeps its chrome.** A one-shot keeps its edge grips (trim
  through the reveal) and seam handles — its offset IS its placement
  (Q5), so it has no splice to swap and no ↺ to shift. They are live
  edit surfaces (owner, 2026-10-11: a one-shot can be edited), placed
  from where the shot starts sounding and repeated at the shot's FIRING
  cadence (`shotEveryQ`), not at the loop period. The Q-definer
  keeps its free brackets (Q13), and raw-framed lanes their brackets,
  latent brackets and cut bands (a plain loop's under its ↺).

### The same-scale reveal

⇧ on a lane splice (and a one-shot's grip or seam) drags in raw
coordinates at the lane's **own** px-per-Q (`map_bands.js
runRevealDrag`). Since 2026-09-24 a plain splice drag is a heard-space
swap (above), so on those lanes the reveal serves length changes only.

- **Engage gate.** A real drag is > 4 px of travel or a 160 ms hold. A
  click never edits, so both clicks of a double-click land on the same
  world.
- **The unroll.** The lane unrolls the raw take around the grabbed
  thing: a reveal layer draws the visible raw slice (waveform + raw-Q
  gridlines) where the heard tiles were, the preview layer's
  dims/brackets/bands sit over it, and the view is placed so the grab
  pixel IS the raw bound the drag moves — for ⇧ on a splice, the end of
  the material before it (the loop's end bracket at the wrap; at a cut,
  the band from the hand to the cut's end, closing to a heal). The
  bound never leaves the pointer; nothing rescales. The heard handles
  step aside meanwhile (opacity only: the grabbed one keeps its
  capture).
- **Edge panning.** Dragging into a visible edge (36 px, clipped by the
  viewport) pans the raw take under the hand (`PAN_MAX_PX_PER_S`), the
  bound following. The rule is **direction-aware** and shared with the
  region panel's drags (`edge_pan.js`, 2026-09-23): a drag pans toward
  an edge only once the pointer is *outward of where it grabbed* (past
  a 4 px slop). A handle resting at the lane's edge starts inside the
  zone, and the old rule ran the loop outward on a fine inward move.
- **The frame stays pinned** for the whole gesture; live commits stream
  and are audible; release commits and the lane relaxes.
- **Cursors.** The white playhead is masked over a `.revealing` body
  like an inspector; the amber `.reveal-cursor` maps the engine's map
  phase through the committed segments (`rawCursorQ`) — sweeping kept
  material, jumping the dimmed cuts.

### The region panel

The selected clip or group's panel shows in **the edit bar** at the foot
of the session view (`#region-dock`, 2026-10-08 — Ableton's clip view;
loop_selection.md §15). Every lane builds its panel (`region_panel.js`,
`.lane-region[data-lane-id]`) but mounts it in the bar, so selecting a
track swaps what the bar shows and never moves a lane (until 2026-10-08
the panel was a 68 px row under the selected lane, and every lane below
moved by its height). The bar has a fixed height while there are lanes;
for a selected track with no panel it says why (`noPanelReason`: a 1Q
loop, the Q-definer, a member under its group's map, a take in
progress). It sits outside the session's scroll, so the panel keeps one
width whatever the main zoom and scroll, and the label column is a rail
wide, so the detail strip starts where a lane's body does. It holds a
label (the track's name over "loop 4Q · 52Q take") and a column of two
strips (2026-09-23, zoomable):

- the **overview**, 12 px: the WHOLE raw take (clip peaks; a group's map
  mixdown — the same array the heard tiles slice), the kept segments
  tinted, each inner cut notched, the ↺'s tick, the amber cursor, and
  the detail view as an outlined box;
- the **detail** strip, the editing surface: the take drawn through the
  panel's own **view** `{q0, spanQ}`.

| Element | Gesture |
|---|---|
| The kept region (`.region-kept`) | drag = **slide** by whole Qs; ⌥ = any amount (`slideMoveFn`) |
| Bracket handles | drag = **trim** (`trimMoveFn`; the period snaps to whole Qs); ⌥ slides |
| Inner cuts (bands) | slide by their chip; resize by their handles |
| The ↺ (`.region-top`, clips), grabbed ONLY by its tab — its line sits in the box and never steals a slide. Over an active map's kept set, or a plain loop's whole take `[0, duration)`; never a bypassed map's (a top must lie in its STORED region, which is not what plays) | drag = **the start marker** (Ableton's): the top `T′ = T0 + δ` (whole Q from the grab, ⌥ free, clamped into the kept set, gaps skipped) and the shift `heardOffset(T0) − heardOffset(T′)` — on a plain loop simply `T0 − T′` — in one `setTiming`, so the ↺ keeps its moment and the take re-times under it; the lane above previews it |
| The label's timing readout and "Timing as played" (clips) | "timing: as played" / "shifted +1Q" / "shifted −0.025Q (40 ms earlier)"; the button re-times by `−retime` (disabled at 0). Shown where a ↺ is offered, and wherever the take is shifted, ↺ or not (a bypassed map's reset); hidden only where nothing can act on it |
| The detail strip | double-click = a 1Q cell cut on the take's own Q grid (`cellCutAt`) |
| A box or bracket drag near the strip's edge | pans the view under the hand (`edge_pan.js`, the reveal's rule; cut-chip and cut-handle drags do not pan yet) |
| Ctrl/⌘+wheel or a pinch over the panel | **zoom the panel** about the Q under the pointer — through the view on the detail strip, through the whole take on the overview (inside the view box; elsewhere the view's middle). The main view does not zoom |
| Shift+wheel or a horizontal swipe | pan the panel; a plain wheel scrolls the page |
| The overview's box | drag = pan, drag down/up = zoom in/out; its edges set the span |
| The overview elsewhere | click = centre the view there; double-click = the whole take |
| The label's "loop NQ" / "NQ take" | fit the region / the whole take (`Z` / `⇧Z`) |

Excluded material is dimmed, the kept region a bright box, and the amber
raw-time cursor runs across both strips (hidden when outside the view;
it lives outside the keyed overlay, so a rebuild never shows it at raw
0). The detail strip is a band host framed through the view
(`cycleQ = spanQ`, anchor `−q0`), so it reuses the lane's raw-frame band
code verbatim. Gridlines are **whole Qs only**, thinned to 1, 2, 4 … Q
so they stay ≥ 7 px apart and numbered from 40 px/Q (owner ruling
2026-09-23: a sub-Q grid is arbitrary relative to the music; slides
snap to whole Qs, ⌥ is free). Every slice is drawn at **one gain per
take** (`peaksBoost`), so zooming or panning never changes the
waveform's apparent loudness.

**The view** (`panel_view.js`) is per lane, in the panel's module state
(never the view model — a poll must not undo a zoom), remembered for the
session, and reset when the take's length changes. It opens at **fit
region**: the loop fills ~55% of the strip, centred and clamped to the
take, or the whole take when that span would be ≥ 80% of it. After that
**only explicit input zooms**. Commits and nudges only **pan**, the
least that keeps the region in view (8% margin). While a panel drag is
live or its commit is held, the view holds still (wheel ignored), apart
from the drag's own edge pan. Narrow kept boxes (< 78 px) wear their
brackets outside, so the box's whole width stays grabbable for a slide.

**Shown** for the most recently selected lane with a ≥ 2Q take. **Not
shown** for the Q-definer (its trim law SETS Q), a pinned inspector (the
lane is its own overview), a child under a parent's map, or a recording
lane.

Overview and detail are both live: a panel drag re-tiles the heard lane
per commit; a lane drag re-draws the panel.

### Selection is the affordance

The panel appears with selection and leaves with it. Deselect with
Escape, a click on empty canvas, or a click on the top bar's empty space
(`#transport`, controls excluded).

**Handles on the selected track only (owner, 2026-10-08).** An
unselected lane's loop section shows how its loop aligns with the song,
and is not an edit surface: its ↺ and splices draw as quiet lines (no
tabs, no grab), and its brackets, grips and cut handles and chips are
not drawn (`session.css`, `.lane:not(.sel)`). A press anywhere on it
SELECTS the track and does nothing else — captured on the lane body
before any handle, band or cut sees it (`lane_build.js`) — and a
double-click whose first press selected never cuts. The chip keeps its
click (a readout and a switch, not a handle) and selects the track too.
Selected, the lane wears its handles, and the edit bar shows its panel;
no lane moves. Handing Q to a track (its Q lamp) selects it, since its
trim view's brackets set Q. Pinned by `slotted_loop.spec.js` ("An
unselected track").

**A handle press selects its track alone, at the press** (owner,
2026-10-11). With several tracks selected, grabbing a handle on one
makes it the selection from the first frame of the drag, and the edit
bar shows it. The gesture runner selects once it has accepted the press
(`map_core.js` `runMapDrag`); a press it refuses selects nothing. An
additive click (⌘ / ⇧) on the only selected rail keeps it: the
selection is never emptied that way. Pinned by `lane_chrome.spec.js`
and `release_lifecycle.test.mjs`.

**Keyboard:** `←` / `→` slide the selected region by 1Q (⇧ 4Q), length
held, one undo step per press (`nudgeRegion`). There is no ⌥ step: the
⌥ ⅛Q nudge was removed on 2026-10-08 (owner: no sub-Q grid; fine moves
are the ⌥ drag's). A **chain** of
nudges (presses within 800 ms) is one pinned gesture: the first press
pins the frame (`drag_pin.js`), and the pin drops once the chain window
has passed the last press and its commit has settled, so the frame
never re-seats per press (`makeChainPin`). The panel's view pans to keep
the nudged region in sight. `Z` / `⇧Z` fit the panel to the loop / the
whole take, only while a panel is shown (plain `z` is otherwise
unbound). `[` / `]` walk the viewport through the selected track's
**lane** handles — a heard lane's take-tile splices and ↺ — never the
panel's (`isTransientHandle` skips `.lane-region`: the panel cannot be
centred by scrolling the session, and the walk used to stick on its cut
handles) nor a ghost repeat's; `{` / `}` jump to the outermost handle.

Pinned by `ui/js/tests/map_edit.test.mjs` (`slideSeam`,
`slideSeamWhole`, `lengthAtSeam`),
`map_core.test.mjs` (the move laws, the length law, the timing
readout), `swap_preview.test.mjs` (the swap preview's top is the
engine's answer, mock parity), `ui/e2e/slotted_loop.spec.js` (a loop
that slots into the frame: its ↺ and its panel marker, the swap, the
re-time, the start marker and its cancel, no sliver, the nudge's round
trip, a new take never moving the frame — real mouse),
`reseat_tween.test.mjs` and `ui/e2e/reseat_tween.spec.js` (an edit
that moves the seat ends in a ~200 ms move of the whole frame, never a
jump; a re-layout snaps; never under a hand),
`splice_handles.test.mjs` (where the splices and the ↺ sit — the frame's
right edge too —
ghosts, the swap preview's top, the grabbed handle's
pairing, who wears what — the plain loop's lone ↺ and its tab in the
take's pass, none on a bypassed map, inert under the gate — the
panel's start marker and when the timing shows), `top_fields.test.mjs`
(`canRetime`, `retimeLocked`),
`release_lifecycle.test.mjs` (every map drag's lifecycle on the one
runner: engage, live commits under one step, cancel, the held picture;
a handle press selects its track),
`pending_edits.test.mjs`, `panel_view.test.mjs` (fit, clamp, zoom,
pan, keep-in-view, the whole-Q grid, the wheel and overview-box laws,
one gain per take), `edge_pan.test.mjs` (the direction-aware pan),
`region_panel_keys.test.mjs` (the nudge chain's pin, the teleport
filter, the edit bar's hint), `ui/e2e/splice_handles.spec.js` (the swap changes only the
swept strip and keeps or resets the ↺; the shift, whole Q and ⌥;
Escape puts both back; ⇧ length at the wrap and at a cut, to a heal;
the start marker; "Timing as played"; ghosts; a reset ↺ landing at
once and the frame moving onto it; the ↺ clear of the chip; no grips or chip; a plain loop's ↺
alone — its shift, its start marker over the whole take, its reset,
inert under the gate, a 1Q loop's too),
`ui/e2e/region_panel.spec.js` (panel on select / off on top-bar click
and Escape; panel trim, slide, cut; nudges; the ⇧ reveal keeps the
bound under the pointer, never pans on an inward move, and pans
outward at the edge), `ui/e2e/release_chrome.spec.js` (the held
release, the mask, the gate) and `ui/e2e/region_panel_view.spec.js`
(the view's navigation and every gesture under zoom, real mouse
input).

---

## 7. Implementation and pins

### Storage and the verb

- Multi-segment maps live behind ONE atomic pointer per node — one
  inline seqlocked `TimeMap` (`AudioNode::storedMap` / `setMap`), a
  window being the `n = 1` case. The loop atomics remain the
  single-segment form; the bypass flag gates both. `activeTimeMap()` is
  the single read point, so every consumer is segment-general.
- The map is a TYPE: `src/time_map.h` ↔ `ui/js/time_map.js` (segments +
  `period` / `mapOffset` / `seamDistance`), pinned by the
  `time_map_cases` goldens including multi-segment vectors.
- **The verb** is `setSegments(uuid, map)`. The engine validates
  WELL-FORMEDNESS only — ordered, disjoint, non-empty, within the node's
  DOMAIN, ≤ 8; the editor owns coherence (§4). The domain is what the
  node plays with no map of its own (composition.md §1, owner
  2026-10-22): a clip's take; a stack's active song, else the LCM of
  what its children play — never the raw LCM of their takes; a stack
  with nothing looping has none (an empty group's map is a part
  authored ahead of its first take). `n ≤ 1` delegates to
  `setLoopPoints`, so there is one single-segment path. Undoable via
  `Edit::Segments`, whose inverse captures the RAW old storage, so
  bypassed geometry survives undo. Drags stream throttled commits and
  `Edit::Segments` coalesces in the undo log, keeping one gesture to one
  undo step.
- **One commit for both verbs** (`AudioEngine::commitMap`,
  `src/engine/map_edits.cc`). `setLoopPoints` (which CLAMPS a window to
  its domain — live commits too: a clip's take, a stack's what it plays,
  the definer stack's judged with its members whole as its edit leaves
  them) and `setSegments` (which takes a list literally and refuses one
  past the domain, or malformed) are its two entry points; everything
  after is shared:
  - **The root of an island with no Q takes no map.** The root's map is
    the island's loop region — it selects from the island's own
    timeline and folds from the island zero — and an island with no Q
    has neither. A non-empty map on it is refused, live commits
    included, and so is its bypass toggle (`toggleLoopWindow`). A CLEAR
    is not refused: a delete that empties the island leaves the root's
    map stored, and it must be removable. That stored map is NOT IN USE
    until a first take sets Q: the root's `activeTimeMap()` reads none,
    so nothing folds the clock a first take is captured against, the
    heard index and the frame read the island's own, and the root
    publishes `windowActive` false over the stored bounds — one
    predicate, `StackNode::hasNoLoopRegion`, behind these readers and
    the refusals above. The first take's settle judges it as any kept
    geometry (composition.md §5). With content the root is a stack like
    any other. An empty GROUP is different — a part authored ahead of
    its first take — and keeps its pre-Q window; a window over its song
    lands with the song at the first take (sequencer.md §7).
  - **Identity records nothing**: re-committing the stored map logs no
    step, keeps the redo branch and answers false.
  - **A window is judged as CLAMPED**: identity and coherence are
    judged on the map that would be stored. A drag past the end of a
    definer stack's take that lands on the window it already has is an
    identity — no step, no origin moved — exactly as for a clip. A
    window stored past the domain (an older session) stays as stored,
    and is judged at its next edit.
  - **Coherence**, with the definer exempt (its map re-establishes Q);
    the three definer branches (cleared, with company, sole); the
    members-whole riders; the continuity rider.
- **The bypass rides every map edit.** The inverse of a map edit puts
  back the bypass flag it found (`bypassRider`,
  `src/engine/edit_geometry.cc`), not only a clear's: a window drawn on
  a clip whose bypass is on, undone, comes back bypassed; a live drag
  that clears and re-windows is one undo step that restores the bypass
  the gesture found. A forward clear still drops a stale bypass.
- **A map switched on again plays as stored** (owner, 2026-10-22). The
  toggle is no edit of the region: when Q moved while the map was
  bypassed (the definer re-trimmed under it), the map comes back with
  its own period, and one that no longer fits Q DRIFTS — the drift
  clause (composition.md §3), the lane badged ↯ — until its next region
  edit, which is judged on the new grid.
- **A live gesture is one undo step that restores what it FOUND**: the
  step a drag's live commits coalesce into keeps the first origin (and
  ancestor lift), island facts and window riders — whichever commit of
  the drag moved them.
- **A cancelled drag leaves no trace** (`cancelGesture(uuid)`,
  2026-10-01). Escape — or a lost capture — mid-drag asks the engine to
  CANCEL the open gesture: the entry its live commits coalesced into is
  applied and dropped (never moved to redo), and the redo branch that
  entry's first commit invalidated comes back (the engine keeps it with
  the gesture, `gesture_redo_`, for as long as the gesture can be
  cancelled; a seek shifts it like the rest of the log). The map, the
  origin, the re-time and the top are exactly the gesture's start — an
  unset top unset again. Until then the UI restored by one more live
  commit: the gesture's entry read (start → start), a ⌘Z that did
  nothing; the redo branch was gone; and the status line promised "⌘Z
  to undo". A no-op with no gesture open on the node, or one that logged
  nothing; refused under a live take, like undo. Mock twin
  `mock/undo.js` `mockCancelGesture`; UI `map_core.js`
  `cancelBandGesture` (every drag's cancel path). Pinned by
  `tests/time_map_record_tests.cc` ("a CANCELLED drag"),
  `undo.test.mjs`, `release_lifecycle.test.mjs`,
  `e2e/splice_handles.spec.js` and `e2e_engine/loop_edits.spec.js`.
- Bridged in all three places (`protocol.js` ↔ `bridge_dispatch.cc` ↔
  mock); `segments` (flat samples) in metadata, `segmentsQ` (QTime
  pairs) in the save format (additive; templates strip it).

### The top and the re-time (loop_selection.md §9; built 2026-09-24)

A map edit is a **swap** — it changes what plays and keeps the origin.
The one edit that changes **when** a take plays is the re-time: the
lane's ↺ drag and the panel's start marker. Two per-clip facts carry
it, beside the origin:

- **The top** (`AudioNode::storedTop`): a RAW take position, the ↺ —
  where the loop reads as starting — or unset (`timing::kNoTop`) on a
  take no edit has touched (a fresh take, a session saved before tops),
  when the region start stands in. It sounds at `origin + a0 +
  heardOffsetOf(T)`, so a swap, which keeps the origin, never moves its
  moment. Metadata publishes `loopTop`, the EFFECTIVE top: the stored
  one while the stored map plays it, else the region start
  (`segments[0]`; else `loopStart` while the single window is active;
  else 0). Clip or group alike since 2026-09-29 (fractal, owner: a
  group is a loop like any other); Phase 2 kept stacks at their region
  start. Both facts live on `AudioNode`.
- **The re-time** (`AudioNode::retime`): the cumulative USER shift of
  the origin, samples; 0 = as played. Published as `retime` on every
  node. A group's shift moves its whole subtree, so its members keep
  their placement inside it. The continuity re-anchor, a Q13 re-trim, a lock-collapse and a
  seek move the origin without counting.
- **The verb** is `setTiming(uuid, shiftSamples, topSamples?, live?)`:
  the origin moves by the shift — any amount, never re-folded (I4 as
  amended, owner 2026-09-24) — the re-time counts it, and a finite
  `topSamples ≥ 0` stores the top, which must lie in the clip's kept
  set or the whole call is refused. The lane ↺ drag sends a shift; the
  panel's start marker sends a top and the compensating shift, so the ↺
  keeps its moment; "timing as played" sends `−retime`. One undoable
  `Edit::Timing` carrying the three as ABSOLUTE values (the verb folds
  the shift in; `iorg` rides `setsOrigin`, so a seek re-frames it like
  every logged origin), so `live` commits coalesce by dropping later
  inverses — Timing into Timing only, never into a map step (swap and
  shift are different gestures). The origin reaches the audio thread
  the continuity rider's way (a named island generation published with
  the unchanged Q and zero); the top and the re-time never reach it.
  Refused for the root, a node with nothing committed (an empty clip, a
  group no content has anchored), the Q-definer (the published
  `definerId` — its frame top IS the island zero), a top outside the
  kept set, and anything under a live take. An identity — a zero shift
  with no top, or with the top the node already SHOWS (its effective
  top) — records nothing, keeps the redo branch and answers false: a
  top never stored stays unstored, since storing the one it shows would
  pin it against the next map edit while nothing published moves. The
  lane's ↺ drag never sends a top.
- **The reconcile rule** (owner, 2026-09-24) rides inside every map
  edit's applier, so it is part of that edit's undo state:
  `reconcileTopRider` after LoopPoints / Segments (setLoopPoints,
  setSegments, clears, cell cuts and heals, the Q13 definer re-trim),
  and the window riders' own copy. It starts from `T0`, the EFFECTIVE
  top before the edit (`AudioNode::effectiveTop`, read before the
  geometry moves — on a take never edited, its region start), and
  STORES `T0` while the new kept set plays it, else the new region start
  (`timing::reconcileTop`): never unset, so `kNoTop` means only "never
  edited". "The region start" is the map's first start while the map is
  ACTIVE, and a map is active in the domain the edit leaves it in: both
  appliers stamp a stack's window domain BEFORE the top reconciles
  (sequencer.md §11.8), so a window re-drawn over a suspended one lands
  its top on its start by either verb. The inverse restores the old stored top exactly, unset
  included. **Why materialize** (P2, owner 2026-09-24: an existing ↺
  stays put when the region moves, if it can): an unset top IS the
  region start, so a reset left unset rode every later slide — bars
  1–4 slid to 3–6 (the reset) and back to 2–5 carried the ↺ to bar 2,
  and a fresh loop's first slide left dragged its ↺ along: v5's
  rejected "every slide moved the ↺" (loop_selection.md §9.3, §11).
  Stored, the reset stays on bar 3. A LIVE map commit reconciles from
  the effective top its gesture STARTED with (the base the gesture's
  first inverse records, `AudioEngine::record`), so a splice drag that
  sweeps past the ↺ and back keeps it, as the drag previewed (the
  preview predicts from the published effective top alone,
  `splice_handles.js predictTop`). A bypass toggle leaves the top
  alone. The lock-collapse re-expresses it (`T − s` in the collapsed
  take; the splice maps it to its heard offset — one it drops to the
  spliced take's start, 0 — and the un-splice puts the raw one back),
  keeping its moment; a whole-clip take strip carries it with the take.
- **Saved** as `loopTopQ` / `retimeQ` (QTime of Q like `originQ`;
  additive — absent = unset / as played, every bundle before
  2026-09-24; templates strip both).
- **The mock twin** (`mock/maps.js setTiming`,
  `reconcileStoredTop`, `topBaseFor`) keeps `storedTop` private and
  publishes the same two fields; the pure algebra is `ui/js/time_map.js
  keepsTop / reconcileTop / regionStart / effectiveTop`, golden-pinned
  against `src/time_map.h` (`top_reconcile_cases` — chains of edits,
  each reconciled from the effective top before it — and
  `effective_top_cases`).
- **A new take plays as performed** (owner, 2026-09-24): armed at the
  slot's own top (the current, possibly re-timed origin), it resets the
  clip's `retime` to 0 when it settles, so the readout and "timing as
  played" describe the newest take while the older takes keep their
  shift as a baked fact, which ⌘Z can still undo (the re-time before the
  take rides its `Untake`, `TakePayload::setsRetime`).

### Recording through a map

- **Context.** `ProcessContext` carries `island_pos` (the invariant
  monotonic clock — the folded `master_pos` cannot drive arm triggers),
  the innermost active `map` and its heard grid anchor
  (`map_heard_top`). A mapping stack publishes them in `childContext` and
  hands its children the map period as their `context_cycle`.
- **Capture.** `timing::throughMapDest` folds destinations through the
  frozen map — bounded seam runs, dense zero-initialized `[0, C)` buffer
  (zeroed at ARM on the message thread; documented D4 deviation),
  literal silence in unvisited regions.
- **Commit.** `duration = C`, the mapping node's DOMAIN snapshotted at
  arm — what it plays with no map (`period_law::mapDomainOf`,
  composition.md §3: a group over a sequenced member plays the member's
  song), never less
  than the map's period; under the mapping node's own active song, the
  map period alone (S18). A graft commits its frame's domain the same
  way. No island fact moves (none does at any commit). Compaction keeps
  `max(recordedLength, duration)`.
- **Seam-exact playback.** `StackNode` and `ClipNode` split blocks into
  runs at `seamDistance` boundaries, so playback through a map is
  sample-exact across mid-block seams.

### Gates and refusals

- Nested ACTIVE ancestor maps refuse the arm — their composition is a
  map product, not yet designed. A refused arm changes NOTHING: the
  through-map refusals are judged against the graph the arm's own edits
  (the lock-collapse, the end of a hand-off) would leave, and a refusal
  puts those edits back unlogged (recording.md).
- **The UI refuses every map edit while any take records or is pending**
  (owner ruling 2026-09-23: simplicity over a per-subtree gate). The
  view model's `anyTakeActive` locks every lane (`bandGate`:
  `bandEditable` false, `bandLocked` true where the chrome would be
  live), so the lane's splices and ↺ (and a one-shot's grips and seams),
  cut bands, the region panel's box, brackets, bands and ↺, "Timing as
  played", double-click cuts and ←/→ nudges all do nothing; the chrome
  that shows the loop (the splices, the ↺, the panel's box) stays
  drawn, inert — no grab cursor, no hover reveal, a tooltip saying why.
  The engine refuses them too, as defense in depth: the global
  live-take gate (`refusedUnderLiveTake`) and the per-subtree refusal
  of a window edit on a node whose subtree holds a live take.
- A mapped cycle too large for a dense buffer refuses with a log.

### UI cues

Recording lanes under a map carry `throughMap` / `mapPeriodQ` — an
amber-tinted capped bar and a "⟲ NQ map" rail cue; the mapping group's
rail shows "⟲ map live". A resting mapped lane shows dims over
uncovered regions, seam ticks, and one `map · NQ` chip that reads out
the period and toggles bypass. Children of a mapped group project the
map's excluded regions as dims (`parentMapSegs`).

### What is pinned where

| Layer | Tests |
|---|---|
| Map algebra | `time_map_cases` / `map_inverse_cases` goldens, `ui/js/tests/segments.test.mjs` |
| The top and the re-time | `top_reconcile_cases` / `effective_top_cases` goldens; `tests/time_map_record_tests.cc` ("setTiming", "the top rides every map edit", "an UNSET top … until the first map edit STORES it", the Q13 re-trim and collapse, the splice); scenario S41; `tests/session_io_tests.cc`; `ui/js/tests/set_timing.test.mjs` (mock parity) |
| Kernel + capture | `tests/time_map_record_tests.cc` (context plumbing, fold/cap/commit, I1 round trip, I9 degradation round trip, multi-segment node fold, bypassed == plain, gates) |
| Content frame | `tests/content_frame_tests.cc` (which buffer sample is audible) |
| Definer + splice | `tests/qtime_lock_tests.cc`; the re-trim's content fold: `origin_for_heard_cases` golden, `tests/definer_handoff_tests.cc` |
| A map's domain | `period_law_cases` (`domain`) golden; `tests/undo_tests.cc` (clamp / refuse over what a group plays), `tests/sequencer_tests.cc` (S9 at depth, rendered; the continuity re-anchor over a song); `ui/js/tests/stack_map_domain.test.mjs` (the lanes) |
| Frame/zero rules | scenarios S2, S32, S34, S41 (`tests/scenario_tests.cc`: no commit and no map edit moves an island fact, playing or stopped), `tests/monotonic_clock_tests.cc`, `ui/e2e_engine/loop_edits.spec.js` |
| Undo | `tests/undo_symmetry_tests.cc` (every edit kind: edit, undo == found, redo == made, undo == found, over the whole published graph), `tests/undo_tests.cc` (the root of an empty island, the clamped identity, the top under a suspended window, a live gesture's one step) |
| Persistence | `tests/session_io_tests.cc` |
| Editor algebra | `ui/js/tests/map_edit.test.mjs`, `ui/js/tests/map_core.test.mjs`, `ui/js/tests/map_moves.test.mjs`, `ui/js/tests/frame_seat.test.mjs`, `ui/js/tests/splice_handles.test.mjs` |
| Gestures end-to-end | `ui/e2e/splice_handles.spec.js`, `ui/e2e/region_panel.spec.js`, `ui/e2e/slotted_loop.spec.js`, `ui/e2e/lane_chrome.spec.js` |
| Mock ↔ engine | the differential's `window/*`, `cuts/*`, `timing/*` journeys (test_harness.md) |

### What the map replaced

Deleted: `internal_transport_` and its reset logic; the loop-on-collapse
branch in `StackNode::process`; the collapse-moment phase jump.

**Deferred generalization:** storing a **birth map** on the clip
(contiguous heard-time buffer + mapping metadata) instead of eager
inner-time slicing — strictly more flexible (post-hoc re-mapping),
meaningfully more complex. Eager slicing is v1; the storage formats are
compatible, since slicing is applying the birth map at write time.

---

## 8. Appendix — alternatives considered and rejected

Kept so they are not re-proposed. Each entry states the design, why it
lost, and where its replacement lives.

**The modal cell/punch editor** (2026-07-22). A dedicated editing mode
with a full-lane punch surface, cells toggled in one mode and punches
dragged in another. **Rejected** after one field session: the punch
surface intercepted the bracket drags. *Modes are where it went wrong* —
the gestures now live directly on the lane (§4).

**Heard-space editing** (2026-07-23). Cuts as zero-width seam handles on
the heard lane, trim grips wrapping mod the frame. **Rejected:** cut and
trim geometry is raw-frame data, and every heard-space scheme fought
that fact — a cut has zero width in heard space, so the pointer is never
"inside" it and heal could not match. Replaced by raw-coordinate editing
(§6). *Revived for SWAPS only, 2026-09-24:* sliding a splice with the
period held changes nothing but the strip it sweeps (the anchoring
law), so a swap IS exact in heard time and the splice handle drags
there; lengths stay raw (⇧ opens the reveal), and a cut heals by its
splice handle, not by a pointer "inside" it.

**The lane's edge trim grips, the `] [` pair and the "↺ loop top" chip**
(retired 2026-09-24). Latent grips at the loop's heard
bounds, dragged through the same-scale reveal (a plain drag trimmed,
⌥ slid); when the loop's top rested mid-lane the two met as a `] [`
pair, nudged 16 px apart and named by a "↺ loop top" chip. **Retired:**
the owner's field video (2026-09-22, loop_selection.md §1) showed the
pair reading as a cut the user never made, the chip doubling at
release, and every grab swapping the lane to raw audio — and a grip
conflated two different effects. Phase 2 splits them
(loop_selection.md §9): a splice is one instant, so it gets ONE handle
whose drag is a swap; the loop's one is a separate ↺ whose drag is a
shift; and length is ⇧ on a splice (§6). One-shots keep their edge grips
(their offset IS their placement, Q5), without the chip.

**The plain-drag reveal on the lane** (2026-09-11 → 2026-09-24). Every
lane handle drag unrolled the raw take. **Superseded** for swaps, which
are exact in heard time and are now previewed there (a local pending
edit, no round trip, no content swap under the hand); the reveal serves
⇧ (a length change re-tiles the lane and cannot be drawn in place) and a
one-shot's grips.

**One grabbable seam per cut** (the take rep's `.seam-handle` + chip,
passive ticks on the other repeats; retired 2026-09-24). A cut
repeated across the frame was grabbable at only one of its places.
**Replaced** by a splice handle on EVERY repeat — the take tile's with
its tab, the ghosts' as faint lines with the tab on hover (a tab on
every repeat buried a 3Q loop in a 12Q frame under twelve labels).

**The expanded map drag** (2026-07-23 → 2026-09-11). Grabbing a map
handle expanded the lane to its full raw take for the duration of the
drag, then relaxed on release. **Rejected:** with a 1Q definer and a 52Q
take that is a 13× rescale under the pointer (300 → 23 px/Q at 1200 px)
— snap targets smaller than a fingertip, the kept region a 92 px sliver
in a field of dims, and the other lanes still on the old grid. Owner:
"all sorts of issues happen — I am very confused about where the current
selection is." Replaced by the same-scale reveal (§6), which never
rescales.

**Eased capture** (2026-07-25). The heard↔raw grab offset measured at
pointerdown, decayed over pointer travel and then also over time, so the
handle caught up to the pointer without teleporting. **Deleted:** it
existed only to paper over the expanded drag's rescale. Two rejected
siblings, recorded because they are the obvious first ideas: *pure
delta* leaves a permanent offset and makes lane-edge bounds unreachable;
*pure absolute* teleports the handle on first move.

**The pointer warp** (2026-07-25). A `warpPointer(x, y)` bridge verb
moving the OS cursor onto the followed handle
(`juce::Desktop::setMousePosition` ← `CGWarpMouseCursorPosition`), so
the drag could be pure 1:1 absolute. **Rejected:** `CGWarp` during a
held button interleaves events from the warped cursor and the un-warped
hardware position, so the stream flip-flopped ~1.5Q under a stationary
hand — visible as flicker, audible as the map honestly following the
flip-flop. The echo filter that suppressed it had to be time-boxed, and
then the same-scale reveal removed the need entirely. *The bridge verb
still exists in `main_component.cc` and `protocol.js` with no JS caller,
kept for protocol parity.* A fourth alternative was ruled out here too:
pointer-lock warping is fragile in the webview.

**Anchoring the expansion around the grip.** Considered as a way to keep
the grabbed handle still. **Rejected:** it breaks "whole clip visible,
raw 0 at left".

**Free-length cuts** (`⌥`-resize, badged "1.37Q ⚠"). Permitted as
deliberate decoupling under Q2. **Abolished 2026-08-09**
(engine_lcm_guard.md): map coherence is categorical, refused on both
sides. The `⚠` badge survives as defensive display only.

**The fold branch of the continuity re-anchor** (2026-07-25).
Re-anchoring origin to a folded heard phase when the edit deleted the
sounding region. **Rejected:** it produced "continuity" into an
arbitrary cell, and the honest display then rotated the whole heard lane
so the new seam rendered at the playhead instead of at the click ("the
cut appears to the far left"). Origin now stays fixed in that case
(§5).

**The chip-click inspector** (retired 2026-09-13). Clicking a lane's
"window NQ" chip opened the lane's full raw duration on its own
horizontal scale, with a "done" chip and a `windowEdit` view state.
**Rejected** — owner: "I have never used it." The chip is now the
readout + bypass toggle like every other chip. *`windowEditLane`
survives only as comp mode's raw lane (takes.md §6).*

**The handle nav dock** and its ticks/viewport box. **Replaced** by the
region panel (§6), which shows the same overview under the lane and is
editable. The `[` `]` `{` `}` teleport keys survive.

Three navigations for the zoomable region panel were **rejected** when
it gained its own view (2026-09-23, §6):

- **A fisheye (focus + context) strip.** Pointer speed would change
  across the lens edge, and the lens would have to follow the region,
  moving under the hand. The overview strip keeps the context instead.
- **Tying the panel's scale to the main zoom.** A 5Q frame at lane scale
  cannot show a 56Q take, and a panel whose px/Q moved with the main
  zoom and scroll ran off-screen (diagnosis N3). The panel has its own
  view at a constant width.
- **An automatic re-fit after a commit.** The box would rescale right
  after release, the "jump" the owner already dislikes. Commits only
  pan; only explicit input zooms.

**The double-click flash-expand.** A ~0.9 s expansion so a new cut was
seen landing in raw context. **Gone:** the cut now lands in raw context
on the region panel, permanently.

**Stacks-only scope for multi-segment maps**, and an **invisible
wrapper node** to give clips maps by indirection. Both considered at
phase 3 and **rejected** in favour of making maps fractal — owner:
"clips too, now."

**Sparse clip storage** for through-map takes. **Rejected** — owner:
"probably a UX nightmare." Through-map takes commit as one dense,
zero-initialized buffer with literal silence in unvisited regions (§3).

**The zero-anchored map frame** (pre-Q18). Stacks anchored their map at
the RECEIVED zero (`m(t) = frame_top + walk_segments((t −
frame_top) mod period)`), so a stack window selected *zero-relative*
view positions while clips read their buffers origin-relative. The two
frames agreed only while `zero ≡ origin (mod D)`, which forced a
"content-selecting frames move together" law: definer re-trims carried
`Edit::origins` riders, seeks carried every origin by the zero delta,
and map-edit riders had to move in `AudioEngine::epochViewStep` steps.
**Superseded by Q18** (composition.md §0, §8): every node has its own
origin, maps anchor at `origin + a0` for clips and stacks alike, and
nothing selects content by the zero — so `epochViewStep` and both rider
branches are deleted. The hazard the old frame created is worth keeping:
a map that emits zero-stripped small values shifts every child whose
origin ≢ 0 (mod its duration) — the 2026-07-09 field bug where a 2Q clip
looped its Q2 under a Q1 window, still pinned by scenario S8 (a
member's published playhead on its group's MAPPED clock, block by block
over three window passes) and S35.

**A stored frame zero, moved by rules** (2026-07-19 → 2026-09-16). The
frame's left edge was the island "zero", a stored absolute sample the
engine moved for display reasons: at commit by whole old cycles (the
growth re-base, Q14b), on a window edit to the shaped loop's top (the
cycle-top rule, 2026-08-18; later gated to the loop that *defined* the
cycle, then to a "free" move invisible to every untouched lane,
2026-09-15), and alongside a playing lane's origin re-anchor (two-anchor
continuity, 2026-08-09, then only by whole cycles of everyone else,
2026-09-10). Each rule was a patch on where that number should go, it
rode every undo entry and the bundle, and the mock twinned every write.
**Rejected by the owner** as a kernel abstraction with no user-facing
meaning: the zero is not stored at all — the view seats it from the
lanes in the order shown, which reproduces every picture those rules
produced (frame.md). The engine keeps the island zero as the first
take's origin, Q's grid phase, and never moves it for a commit or an
edit.
