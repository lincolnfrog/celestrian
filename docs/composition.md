# Composition: how nested loops compose time

> Written 2026-09-01 from the foundation audit. This is the recursive
> theory the canon docs stated in seven places (kernel.md §2,
> time_maps.md §2, sequencer.md §2/§9/§13, engine_lcm_guard.md,
> loop_region_audit.md §0, session_view.md law 13, design_language.md
> Q5/Q13/Q15) stated once, plus the ruling that makes it hold at every
> depth: **every node has an origin** (Q18, §0).
>
> Status: **spec**. Where an older doc disagrees with this one, this one
> wins; the older docs carry pointers. Companion: design_language.md
> (vocabulary, I1–I9, ruling index), kernel.md (the historical
> derivation).

---

## 0. The ruling (Q18, 2026-09-01): every node has an origin

The kernel says a node is `(content, period, origin)`. Until this
ruling only clips stored an origin; a stack anchored its time-map to the
zero it received. The two anchoring laws agreed only while
`zero ≡ origin (mod D)`, and every loop-region defect of August 2026
was a gesture that moved one without the other (loop_region_audit.md
§0). The fix that landed then — "content-selecting frames move
together", enforced by origin riders, `epochViewStep`, and a group twin
of every sole-clip path — was a stack reaching into its children to
simulate the origin it did not have.

**Owner ruling (2026-09-01):** *"I agree, groups should be able to be
anchored. I could imagine recording drums (a group of 5 clips) as a
one-shot for example."*

Canon:

- **A stack has an origin**: the monotonic-clock moment its inner
  time 0 belongs to, exactly as a clip's origin is the moment
  `content[0]` belongs to. It is stored, never derived (kernel.md §2).
- **One anchoring law for every node** (§2). A stack's time-map anchors
  at `origin + mapOffset(0)`, as a clip's does. The zero no longer
  selects content anywhere in the render path.
- **Re-anchoring a node re-anchors its subtree** (§5): a node's content
  is its subtree, so an origin shift is applied recursively. This
  replaces the origin riders and makes seek, the definer trim,
  lock-collapse and continuity one operation each, for clips and
  stacks alike.
- **A stack can be a one-shot** (Q5 generalized): `periodSource =
  context` on a stack fires its subtree once per context cycle from its
  origin — the drum-group use case. Its children render only while the
  stack's phase is inside its inner cycle; the rest of the cycle is
  honest silence through the group's rack.

---

## 1. The node record

```text
node = {
  content   : samples (leaf)  |  children (stack)
  origin    : int64 samples on the monotonic clock — the moment
              inner time 0 belongs to (clip: content[0]; stack: the
              inner timeline's zero). Stored. Set by the events in §5.
  intrinsic : D — clip: committed length; stack: LCM of the LOOPING
              children's intrinsic durations (one-shots excluded).
  map       : the active time-map, or none. Segments are INNER
              positions in the map's DOMAIN [0, W): what the node plays
              with no map of its own — clip: D; stack: its active
              song's length, else the LCM of its children's effective
              periods (one-shots excluded, judged on no grid). One
              implementation (time_map.h); W is period_law::mapDomainOf.
  periodSrc : own | context  (Q5 — loop at own period, or sound once
              per context cycle)
  sequence  : stacks only — steps + gates + cues (sequencer.md)
  stage     : gate (mute/solo/sequence, pre-fx, ramped) → fx →
              gain·pan → parent   (unification_audit §2.4, S7)
}
```

Units: every field above is samples (engine) or a rational of Q at the
metadata/persistence boundary (Q12). The island holds the exchange rate.

**Unanchored stacks.** A stack with no committed content in its subtree
has no origin yet (`anchored = false`). Until the first content arrives
its inner zero is the received cycle top (`origin := frame_top` for
the block). No member exists to disagree, so this is not a second law;
it is the empty case. Pre-Q authored geometry on such a stack meets
the establishment: a map over the stack's song lands with the song,
and what the new grid cannot carry is scrubbed (§5).

---

## 2. The one equation

For a node with origin `O`, active map `m` (or the full span `[0, D)`
when no map is active), map period `P = m.period()`, and
`a0 = m.mapOffset(0)` (the first segment's start):

```text
inner(t)  = m.mapOffset((t − O − a0) mod P)          // an inner position in [0, D)
```

- **Leaf:** `out(t) = content[base + inner(t)]` (base = the
  lock-collapse content base, a storage detail).
- **Stack:** children render at `t_child = O + inner(t)`; the child
  frame's cycle top is `O + a0`. With no active map this is the identity
  `t_child = t`.
- **One-shot** (`periodSrc = context`, context cycle `C > P`): the fold
  runs on `C` instead of `P`:
  `h = (t − O − a0) mod C`; sound `inner = m.mapOffset(h)` while `h < P`,
  silence otherwise. The (map, fold) pair a stack reads is ONE function,
  `timing::stackFold` (twin `ui/js/time_map.js`, golden
  `stack_fold_cases`). **A one-shot stack's rest silences CONTENT, and
  nothing else.** Its children still render through the rest, handed a
  context that says their content is silent
  (`ProcessContext::content_silent`): every member's rack keeps running
  (an echo tail rings on after the shot), a member's monitored input is
  still heard — live input answers to the gate alone — and the members'
  cursors keep moving. For a MIDI member the rest is a DISCONTINUITY,
  not a stop (`ProcessContext::resting`): the recorded notes release
  once at the rest's top, no sound-off pair is sent, and the instrument
  runs on (vst3.md §8.3).
- **Sequence** (stacks): the step lookup runs at the SONG position,
  which is `inner(t)` measured from the stack's frame top — the map
  selects song positions (S9). A CUED step re-bases the child clock to
  the step top: `t_child = O + a0 + (songRel − stepStart)`, a derived
  per-step map layered under the authored one (§13 of sequencer.md).
  Gates are looked up on the song timeline, never through the cue.

Consequences that used to be special cases:

- The single-segment map `[s, s+len)` gives `inner(t) = s + ((t − O − s)
  mod len)`: window content sounds at its own performed moment (the
  2026-07-19 clip law), now for stacks too.
- A windowed group of N mics recorded as one take (`O_member = O_stack`)
  renders sample-identically to each mic windowed alone. That is the
  content-frame law made true by construction instead of by riders.
- I1 is exact through any nesting: `content[k]` of a leaf at depth n
  sounds at `t` iff the composed maps select it, and every composed map
  is anchored to material, never to the display frame.

The message-thread statement of this equation is `heard_index.h`
(`nodeInner`, `leafIndex`); it is pinned against the render by a golden
test so the solvers (§5) can never restate it by hand again.

---

## 3. Periods and cycles

Two periods per node, three cycle notions per scope. This table is the
authority. The effective-period row is stated ONCE in code
(`src/period_law.h`: `own` = map ▸ sequence ▸ content, `contribution` =
0 for a one-shot or a DRIFTING node, `islandCycle` = lcm(Q, own(root))) and instantiated
over two providers — the ownership tree on the message thread and the
graph snapshot on the audio thread; `ui/js/period_law.js` carries
the JS twin and `period_law_cases` in `shared/timing_golden.json` pins
all three on tree fixtures (audit D2-1, 2026-09-08). **A clip's own
period is its COMMITTED take**: a slot whose new take is being recorded
keeps its period in every fold, and a first take has none until it
commits (takes.md §2; the fixtures include a clip that is really
capturing). A one-shot stack's
shot is its OWN period. (A one-shot stack WITH a sequence is not a
well-defined idea yet — owner, 2026-09-08; the law currently reads the
song as the shot, provisionally, pending a design pass.)

| Quantity | Definition | Who consumes it |
|---|---|---|
| **intrinsic** `D` | clip: committed length. stack: LCM of looping children's intrinsic. | a clip's take; the definer stack's take (its members go whole with its map edit) |
| **domain** `W` | what the node plays with NO map of its own: clip: `D`; stack: active sequence length ▸ LCM of the children's `P_eff` with one-shots excluded and no drift clause (a drifting child repeats too) — `period_law::mapDomainOf`, twin `ui/js/period_law.js mapDomain`, golden `period_law_cases` (`domain`) | the extent the node's map selects over (owner, 2026-10-22: a group's loop window selects from what it plays): `setLoopPoints` clamps a window to it and `setSegments` refuses a list past it, live commits too, as for a clip's take; with no map in force, the whole span the continuity re-anchor and the heard index read; what a take recorded through the node's map commits — a graft's included (time_maps.md "Recording through a map"); with no map, the kept set a top (↺) must lie in (`AudioNode::mapDomain`; the view's `topOf`); a group lane's brackets, bands and panel. A stack with nothing looping (`W = 0`) has no bound. A window stored longer by an older session stays as stored and is judged at its next edit |
| **effective** `P_eff` | active map ▸ active sequence length ▸ clip: `D` / stack: LCM of children's `P_eff` (one-shots excluded) | the parent's LCM; masterPos wrap; heard cycle at arm; the frame-health badge |
| **context cycle** (`context_cycle`) | THE one scope cycle (`period_law::scopeCycle`, twin `ui/js/period_law.js`, golden `scope_cycle_cases`): the stack's own period (map period ▸ sequence length ▸ `lcm(Q, looping children's contributions)`) ▸ inherited when the scope has no looping content | one-shot playback fold (§2); one-shot echo display; arm targets (`armTarget`, min Q) and stop boundaries — the former `context_loop` (deleted, audit D2-4: a free-length song restarts the arm grid at its top at every depth, I5) |
| **heard cycle** (`heard_cycle_at_arm_`) | `lcm(Q, P_eff(root))` at arm — E-C | the take's `contextCycle` (display fold, Q14) |

Rules:

- **Period law** (sequencer.md §2): an active sequence sets the stack's
  effective period to the sequence length; intrinsic is unchanged.
- **A map selects from what the node plays** (owner, 2026-10-22): its
  domain is `W` above, not the raw `D`. A group's own song is its
  domain ("loop the verse" is a window over song positions, S9), a
  group around a sequenced group selects over that song, and a group
  whose member plays a window of its take selects over what the member
  plays. A window authored over an active song keeps its sequence domain
  (S16): it reads inactive while the song is bypassed and returns with
  it.
- **Q-coherence** (engine_lcm_guard.md): every authored period is `kQ`
  or `Q/k`, so every LCM above is finite. The sole exception is a
  definer re-trim (§5), which re-establishes Q instead of fighting it.
- **One-shot exclusion** (Q5): a one-shot node contributes nothing to
  any fold; it adopts the scope's cycle and never extends it.
- **Drift exclusion** (Q22, design_language.md §5): a node whose own
  period is neither `kQ` nor `Q/k` DRIFTS — it can only arise when Q is
  handed to another track and re-trimmed off the old grid. It plays
  exactly as recorded (its render folds on its own period from its own
  origin) and contributes nothing to any fold, so no cycle ever widens
  to `lcm(Q, P)`. A song holder is exempt (S10 owns a song's drift). The
  clause is the same line in `period_law.h` and `ui/js/period_law.js`
  (`periodDrifts`), pinned by `period_law_cases`.
- **Stochastic successors** (S12) have no period: root only.

---

## 4. The island zero

The island keeps one fact besides Q: its **zero**, the first take's
origin (in code still `islandZero`). It is a grid fact, not a content
fact (Q2: the LCM and everything derived from it is legibility
machinery), and its consumers are exactly:

1. the arm grid: targets are the next Q boundary from the zero (Q11);
   every plain-armed origin is ≡ the zero (mod Q), so arm targets and
   content share one grid;
2. the root's own frame: a root song's steps and a root window fold
   from it, as a group's fold from the group's origin (a root window
   only while the island has a Q: with none, the root's map is not in
   use, §5);
3. the published `islandPos` (`t − zero`), from which the view recovers
   the raw clock.

Where the frame's left edge sits on screen is **not** stored anywhere:
the view seats it from the lanes (frame.md). No commit and no map edit
moves the zero; a Q13 re-trim re-sets it to the definer's new top with
Q, as does handing Q to a track (Q22: the zero := that track's loop
top), and a seek shifts it with every origin (`shiftOrigins(root, delta)`
plus `zero += delta`, so every placement `origin − zero` is invariant
and the phase jumps, §5).

No render-path consumer selects content by the zero. The agreement
condition `zero ≡ origin (mod D)` is not load-bearing: the trim view
relies on it only for where to draw the brackets, not for what sounds.

---

## 5. Anchoring events

| Event | Effect on origins |
|---|---|
| First take under a stack commits | `stack.origin := take.origin` for every unanchored ancestor stack between the clip and the island root — **the root itself excluded**: content never anchors it; without a song its inner timeline is the island timeline and its zero is the zero (ruling 2026-09-09, design_language §5) (rides the take's undo entry; Untake un-anchors) |
| A song is authored on the root (2026-09-17, frame.md §4) | `root.origin := the zero the view had seated` (snapped to the Q grid; the island zero when none is passed), anchored — Q18 at depth 0, so the song's top is where the picture already started. A root already anchored keeps its origin; clearing the song un-anchors, and so does the DELETE that empties the island. Rides the Sequence edit's inverse. **Both reverts to no Q keep every song** (owner, 2026-10-22): the delete that empties the island keeps every song, and the root's stored map, as songs authored before any take — their lengths stand, written in the Q the island leaves (`Sequence::grid`), and the root lets go of its anchor (its undo brings it back), so the song's top lands on the zero the next take sets; an island with no Q saves what it holds as held, in samples — its songs with their grid, its positions (session_io.h). **The root's map is not in use while the island has no Q**: it is the island's loop region, and a map over an empty island has nothing to select. A map the delete keeps is stored and published as stored, and plays nothing — the island's clock, its frame, its cycle and the next first take's origin and zero are an island's that never had it — until the first take sets Q, whose settle judges it as any kept geometry: kept and in use again when the new Q fits it (re-landed first when it was drawn over the root's song, below), scrubbed when not; that take's undo gives it back as kept. One predicate, `StackNode::hasNoLoopRegion` (the island root while Q is 0), stands behind every reader of the root's map — the clock fold, the heard index, the published facts, the frame — and behind the verbs that refuse to set or bypass one there. **Songs follow Q:** a song on an island with no Q knows the Q it is written in — a song set there is written in the pre-Q grid, one second per Q (`AudioEngine::songGrid`) — and the first take (or an import that establishes Q) re-lands it on its Q, every length and fade × newQ / grid (`relandSongs`, sequencer.md "Sequences track Q"); a map drawn over the song (its window domain the song's, S16) is written in the song's units and lands with it, bounds and top where the song puts them. Its undo, which reverts Q and the zero, gives every song and every such map back exactly as the take found them, the root's anchor with them. |
| Combine (post-hoc group) | `new.origin := min(member origins)`, anchored |
| Committed content inserted into an unanchored stack (Insert, Move, undo) | `stack.origin := child.origin` |
| Definer re-trim (Q13, clip or stack) | while the definer holds ALL the island's content — phase-preserving: `p0 = inner-now`, `pT = fold(p0)`, `O' = t0 − pT`; `shiftOrigins(node, O' − O)`. One law for a window and for cells, over the whole take or over a map: a re-trim that still plays the sounding sample keeps it sounding; one that REMOVES it goes on at the CONTENT FOLD, `pT = mapOffset((p0 − a0) mod P)` (`a0` the new map's first start, `P` its period — for one window `pT = s + ((p0 − s) mod len)`), so the take keeps its beat (`heard::originForHeard`; time_maps.md §5). Beside other tracks (a handed-Q definer, Q22) — nothing moves: `O' = O` (they play against it; nothing re-times unless the user does it, loop_selection.md §9). Then `zero := O' + start`; `Q := len`. **One implementation** for clips and stacks, one commit for both map verbs (`commitMap`, `src/engine/map_edits.cc`); a window is judged as CLAMPED to its domain — the definer's take, its members going whole with the edit — so a drag past the end that lands on the stored window is an identity for a stack as for a clip. |
| Q handed to a track (Q22, `setDefiner`) | no origin moves (a lock-collapsed target uncollapses first — audio-neutral); `Q := own period`, `zero := O + a0`; the designation is stored on the root and cleared by the next take that records new content |
| The bar count (Q23, `setLoopBars`) | the loop that sets Q, `L` long, is `n` bars: `Q := L' / n`, `L'` the greatest length ≤ `L` that `n` — and every fraction of `L` a coherent loop is — divides. `L' = L`: no origin moves and the zero stays. `L' < L`: the island's whole timeline runs at `L' / L` from the clock `t0` — `zero' := t0 − (t0 − zero)·L'/L`, `O' := zero' + (O − zero)·L'/L`, every duration, map, top, re-time and song length alike — so coherent loops keep their ratios exactly. The definer's re-trims keep `n`: their map's end gives up `P mod n`, `Q := P / n` |
| Lock-collapse at an arm that records a SECOND thing (clip or stack definer) | leaves under the node: `base += s`, `D := len`; `shiftOrigins(node, s)`; the ancestors anchored ON the node (its subtree holds all of their committed content) follow, an ancestor that holds other content stays; node window consumed. Audio-neutral (§2). Re-open reverses it — unless a region was authored on the node or its leaves since the lock, which stands. A clip's CUT map collapses by a SPLICE: the kept cells become the take (every take of the slot, and a MIDI take's notes, are cut alike), `origin += a0`, and NO window is left — whole is no window; the un-splice restores takes, map and comp. **A bypassed map is not in use**: the arm collapses nothing and splices nothing, and a bypassed map is not geometry when the definer is judged. The collapse is one of the arm's own edits: applied to judge the arm, put back if the arm is refused, logged only when it proceeds (recording.md). A GRAFT records no second thing, and collapses nothing (next row). |
| A graft: new tracks recorded INTO the definer's group (design_language.md Q13 for groups; `engine_internal::graftOf`) | the definer holds all the island's content and every target is an empty direct track of its group G (the definer itself, or a sole defining track's group below the root) — G with no active song, no one-shot in it, nothing above it remapping time. No lock, no origin moves, a hand-off stands. Each new track commits ONE PASS of G's map — or of its whole loop — in G's frame: `origin := O_G`, `D := D_G`, content index = G's inner position, silent wherever the pass did not play; so it is one take with G's tracks, and G's window goes on re-trimming Q over every member. **The hoist** (a sole defining track's group): at the graft's settle the track's map, top and bypass move onto G and G anchors at the track's origin — audio-neutral, as the track plays the same map from the same origin and a transparent group's origin sounds nothing; the track goes whole; a hand-off to it passes to G. `Edit::Kind::Hoist`, riding the take's log entry: one undo takes both back, and a cancelled graft hoists nothing. |
| Map edit while playing (the continuity rider) | `shiftOrigins(node, O' − O)` with `O'` = `originForHeard` reduced to the representative nearest `O` modulo the node's fold (`heard::continuityOriginFor`, time_maps.md §5 — a slide never re-anchors); the island zero stays (the view re-seats the frame, frame.md) |
| Seek | `shiftOrigins(root, delta)`, `zero += delta`, history absolutes shifted |
| Cycle growth at commit | nothing moves — the view seats the new take in the cycle it started in (frame.md) |

`shiftOrigins(node, delta)` is recursive: it moves the node's origin and
every descendant's. For a clip it is `origin += delta`. Every origin
write from the message thread is gated on the island generation
(`setOriginGated`) so a block adopts new origins and the new zero
together or neither.

---

## 6. Invariants (continuing design_language.md I1–I9)

- **I10 — One anchoring law.** Every node's map anchors at its own
  origin (§2). No node selects content by a frame it does not own.
- **I11 — Subtree anchoring.** Re-anchoring a node re-anchors its
  subtree; a node's origin is the only thing a parent may move in it.
- **I12 — Period chain.** A node's effective period is map ▸ sequence
  ▸ intrinsic, and a parent composes only effective periods (§3).
- **I13 — Q-coherence.** Every authored period is `kQ` or `Q/k`; the
  definer re-trim is the one edit that changes Q rather than obeying it.
  When it changes Q under recorded loops that no longer fit (Q22), they
  drift and fold into nothing (§3) — no LCM is ever taken over an
  incoherent period.
- **I14 — One owner of island facts.** Only the island root stores
  `(Q, zero)`; nested stacks never do.
- **I15 — Encapsulation.** A parent sees a child as `(origin, effective
  period, output)` and nothing else. (`epochViewStep` violated this by
  reading windowed stacks' inner cycles; it is deleted.)
- **I16 — Musical facts track Q.** Sequences rescale on a Q
  re-establishment; at the establishment a song written in a grid of
  its own lands on Q with every map drawn over it, and geometry the new
  grid cannot carry is scrubbed.

---

## 7. Worked examples (Q = 1000 samples)

### G-1. The drum group as definer (five mics, one take, trimmed)

Five mics armed as a group (Q7) on an empty island; the take runs 4Q
with dead air before the groove. Origins: every mic `O = 10000`, the
stack anchors at `O_s = 10000` at commit; `zero = 10000`, `Q = 4000`
provisional.

Owner trims the GROUP window to `[1000, 2000)` while playing at
`t0 = 15400`.

| step | value |
|---|---|
| inner now | `(15400 − 10000) mod 4000 = 1400` |
| fold into window | `pT = 1000 + ((1400 − 1000) mod 1000) = 1400` |
| new origin | `O' = t0 − pT = 14000`; `shiftOrigins(stack, +4000)` → mics `14000` |
| island | `zero := O' + start = 15000`, `Q := 1000` |

| node | origin | period | contributes to parent |
|---|---|---|---|
| mic 1..5 | 14000 | 4000 (D) | — (members of the windowed stack) |
| drums stack | 14000 | 1000 (window) | 1000 |
| island | — | 1000 | — |

Render check at `t0`: `inner = 1000 + ((15400 − 14000 − 1000) mod 1000)
= 1400` — the sample that was sounding keeps sounding. No rider touched
the mics individually; they moved because their parent moved.

Second arm (lock-collapse): each mic `base += 1000, D := 1000`;
`shiftOrigins(stack, +1000)` → mics and stack at `15000 = zero`; stack
window consumed. The island is an ordinary whole-Q looper.

### G-2. The drum group as a one-shot (Q18's motivating case)

Locked 4Q island: bass loop (`O = 0`, D = 4000). Drums group (three
mics, one 2Q take at `O_s = 2000`), set `periodSource = context`.

| node | origin | intrinsic | periodSrc | contributes to parent |
|---|---|---|---|---|
| bass | 0 | 4000 | own | 4000 |
| drums stack | 2000 | 2000 | context | — (excluded) |
| island | — | cycle 4000 | | |

Context cycle for the drums' scope = `lcm(Q, 4000) = 4000`. Drums
render while `h = (t − 2000) mod 4000 < 2000`, i.e. at island phases
`[2000, 4000)`, silent at `[0, 2000)`: they fire once per bar from the
moment they were performed. Display: dashed group tile at `2Q`, no
ghosts, mics drawn whole beneath. Trimming the drums' window to
`[500, 1500)` fires the window segment once per cycle at `O_s + 500`.

---

## 8. What Q18 deletes

> Status 2026-09-08 (audit D6-1): this list is now TRUE in code. The
> lock-collapse is `Edit::Kind::Collapse` over the definer node
> (`AudioEngine::collapseNode` / `uncollapseNode`, the §5 row), with
> `applyArmEdits` the one arm-time site; the definer predicate is
> `engine_internal::definer(root)` (`src/engine/definer.cc`); leaves are
> anchored by construction
> and `frameOrigin` lives on `AudioNode`; the group equation is
> `heard::nodeInner` composed through `heard::receivedAt`.

- `AudioEngine::epochViewStep` and both rider branches that step by it.
- `Edit::origins` riders on definer trims (the recursive shift is the
  edit's own origin field applied to a subtree).
- The definer-STACK twins of `setLoopPoints`, `setSegments`, Remove
  re-open, Insert re-collapse, arm-time collapse, `Edit::CollapseGroup`,
  `collapseGroupNow` / `uncollapseGroupNow`, `collapseToWindow(shift_origin=false)`.
- `heard::memberHeardIndex`'s second law (the group equation is the node
  equation composed).
- "CLIPS ONLY" in `setPeriodSource`; "a stack has no origin to anchor a
  firing to" (tasks.md); "groups tile from frame 0 — a composite is not
  a performance" (session_view law 9); "no origin re-anchor" (Q13 for
  groups).
- The `context_loop` carve-out "nested stacks contribute 0": a stack
  contributes its intrinsic duration like a clip.

---

## 9. Display twins

- **Group lanes get a take mark.** A stack's lane x is
  `(origin − zero) mod frame`, exactly a clip's `takeStartQ`. Brackets
  and cut bands on a group lane are INNER positions offset by that mark.
- **Composite waveform** is unchanged: it already mixes each member's
  audible content at the member's own origin.
- **One-shot groups** are drawn from the fold the engine reads
  (`shotOf` / `fireReps`, `ui/js/vm/tiling.js`, over the mirrored
  `stackFold`): the group's shot at every firing, empty in its rest.
  The whole subtree — clips and groups, at any depth — is built in the
  SHOT's frame and fired with it, so the members restart with every
  firing and show nothing in the rest. The lane carries the cadence as
  `shotEveryQ` (session_view.md §2).
- **Mock parity**: `mock/maps.js`, `mock/definer.js` and
  `mock/recording.js` carry the same anchoring events, held to the
  engine by the differential (test_harness.md); the view model reads
  `origin` on stacks and never derives it.

---

## 10. Nesting in practice

*(Folded in from the retired stacks.md, 2026-09-15.)*

**Every level of the hierarchy behaves identically.** A stack is not
just a container — it is a **composite** that acts like a clip at its
nesting level. Stacks nest to unlimited depth; a sub-stack holds clips
and stacks, shows a composite waveform, supports recording, solo and
mute, and its duration is the LCM of its children.

| Feature | Clip | Stack (composite) |
|---|---|---|
| Waveform display | ✓ own audio | ✓ mixed child audio |
| Playhead | ✓ shows position | ✓ shows position |
| Loop region handles | ✓ adjustable | ✓ adjustable |
| Dim layers | ✓ outside loop region | ✓ outside loop region |
| Origin / take mark | ✓ recording start point | ✓ its own origin (§0) |
| Looping behavior | ✓ loops at duration | ✓ loops at effective period |

**Q islands.** All stacks in one hierarchy share Q from the first
recorded clip. **The root is a stack**, so "the session" is not a
special object — depth 0 is the fractal identity. Its output stage is
the master bus (session_view.md §2) and its sequence is the song
(sequencer.md §1).

### Per-stack LCM

The LCM that determines a stack's timeline width is **per-stack**, not
global:

- **Independent timelines.** Multiple top-level stacks can have
  different LCMs and widths.
- **Nested composites.** An inner stack contributes its composite
  duration (`StackNode::getIntrinsicDuration`) as a single duration to
  the parent's LCM — and with an active window or sequence it
  contributes its **effective** period instead, in the precedence §3
  and kernel.md §2 name: map period ▸ sequence length ▸ children's
  effective LCM.
- **Isolation.** Adding a clip to Stack A never affects Stack B.
- **Ghosts render per-stack.** Each stack tiles its clips' ghosts to its
  own LCM width, in its own coordinate space.

```text
┌──────────────────────────────────────────────────────────────┐
│ Outer Stack (LCM = 12Q)                                      │
│   [Clip 1 (4Q)]━━━━━━━━━━━━━[ghost]━━━━━━━━━━━━━[ghost]      │
│   [Inner Stack ═══ 6Q composite ═══]━━━━[ghost]━━━━━         │
│   (expanded: shows 2Q + 3Q clips internally)                 │
└──────────────────────────────────────────────────────────────┘
```

Recursive LCM and recursive solo/mute both live on `StackNode`; loop
geometry is shared through the `AudioNode` base (`loopStart`,
`loopEnd`), with launch and anchor phase derived from `origin` rather
than stored.

### Composites in the display

A stack displays a **composite waveform** — the summed audio of its
children — as the primary representation of its content.

- **Generation:** mix all child waveforms at their relative positions,
  accounting for each clip's origin offset, looping clips repeated at
  their correct positions. The mix is the VIEW's
  (`ui/js/composite_waveform.js`, from the clips' own peaks): the
  engine answers peaks for clips only, and `getWaveform` on a stack is
  empty.
- **Caching:** keyed by peak count, window geometry, and the children's
  durations, with segments folded in for mapped nodes; invalidated when
  children change. Lives in `ui/js/session_view/lane_body.js` and
  `context.js`.
- **Settled material only** — never recording takes, never live meter
  peaks (session_view.md display law 8).
- **Echoes** tile across the cycle in the echo tone, exactly as a clip's
  do (Q14c).
