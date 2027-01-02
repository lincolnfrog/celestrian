# Map coherence is categorical (owner ruling 2026-08-09)

**Status: RULED AND IMPLEMENTED, both sides.** Extended 2026-09-24 by
Q22: the definer may be a track Q was handed to, and a recorded loop the
new grid cannot carry drifts (below).

## The ruling

> "Edits can only snap to Q unless I am modifying the original
> Q-defining clip. If there is some case where it is possible to make
> an edit that is non-Q aligning, that shouldn't exist. We should
> prevent this on both sides of the engine categorically."

This supersedes the earlier "deliberately freed (⚠, never silent)"
carve-out in the seam-theorem language of time_maps.md §4: there is no
free mode. The ⚠ badge machinery remains as defensive display only.

## The incident that forced the ruling (field video 2026-08-08)

3Q take → 1Q cut, slid freely (position is free by design; length is
not) → loop end trimmed. The trim snapped the **bound** to a whole Q,
but over a fractional seam a whole-Q bound is not a whole-Q **period**:
a 0.6546…Q period committed, `lcm(quantum, period)` exploded the
effective cycle to **66187Q**, and the timeline blanked. The same class
previously hit the display path ("142336Q", field 2026-07-19b) and was
guarded only there, by a display-side clamp. That clamp is gone: the
view's frame is the period law's island cycle (`ui/js/period_law.js`,
read over the published tree), the same law the engine wraps on, so the
two cannot disagree about a cycle.

## What enforces it now

Editor (the UI snaps — every gesture lands on a whole-Q period):

- **Trims** snap the PERIOD, not the bound: `trimBoundForPeriod`
  (map_edit.js) walks the covered set to the raw bound where the kept
  total is exactly the rounded target. Regression-pinned in
  map_edit.test.mjs against the video's exact scenario.
- **Cut resizes** have no free mode (the ⌥ escape hatch is removed)
  and are capped by the room to the neighbouring gap.
- **Slides** stay position-free but are clamped to the cut's kept
  neighbourhood (`cutBounds`): a cut meets a neighbouring gap only at
  exact adjacency — whole ∪ whole stays whole — never by fractional
  overlap (which silently removed fractional kept material).
- **Commit guard**: `commitBandSegs` refuses any fractional-period
  map outright (console warning), so a future gesture bug degrades to
  "the edit didn't take", never a cycle explosion.

Engine (refusal, mirrored in the mock for parity):

- Both map verbs commit through ONE function (`AudioEngine::commitMap`,
  `src/engine/map_edits.cc`), which refuses a map whose period is
  neither a whole multiple nor an exact divisor of Q
  (`isPeriodCoherentWithQuantum`, the period law's own drift test).
  (Divisors are first-class: short takes commit at Q/2 · Q/4 · Q/8 via
  SUBDIVISIONS, and lcm(Q, Q/k) = Q, so they can never explode the
  cycle.)
- A window is judged as it would be STORED: `setLoopPoints` clamps it
  to the material first (a clip's take, the definer stack's inner
  cycle), then judges identity and coherence on the clamped window.
- Sole exception, per the ruling's own carve-out: the Q13
  sole-definer re-trim — the definer CLIP (one committed clip on the
  island, no take in flight) or, since Q13-for-groups (design_language
  Q13, 2026-08-21), the definer STACK (its direct clip children are the
  island's only committed content, recorded as one take) — where the
  edit *re-establishes* Q rather than fighting it. Since Q22 the
  definer may also be a track Q was HANDED to (`setDefiner`), beside
  other tracks: it is "the Q-defining clip" of the ruling's own words.
  A bar count (Q23, `setLoopBars`) also re-establishes Q, and is refused
  when it would leave a coherent loop incoherent.
  One-shots (`periodSource: context`) never contribute a
  period to the LCM in the first place (Q5) and need no exception.
- Mock parity: `ui/js/mock/maps.js` `setSegments` / `setLoopPoints`
  (one `commitMap` there too) refuse identically, and the differential
  compares the refusals against the engine's (`window/coherence`,
  `cuts/refusals`; test_harness.md).

## When Q moves under a recorded loop: drift (Q22, owner 2026-09-24)

The guard keeps every EDIT on the grid. A Q hand-off (design_language
Q22) moves the grid itself: hand Q to the drums, trim their loop to the
drummer's bars, and the keyboard loop that set the old Q — recorded
whole, never edited — is neither a multiple nor a divisor of the new Q.
The owner's ruling: **it keeps playing exactly as recorded and DRIFTS**
against the grid, each pass lining up differently (the rolling the
drums were played against). Nothing refuses and nothing explodes, by
one clause in the period law (`period_law.h`, `ui/js/period_law.js`
`periodDrifts`): a node whose own period is incoherent with Q
contributes NOTHING to any fold, exactly like a one-shot — so the island
cycle, the transport wrap, the heard cycle at arm and the display frame
all stay on the coherent loops. The drifting lane is badged ↯ and draws
the pass the playhead is in (session_view.md). Edits on a drifting loop
still obey the guard: a region edit lands it back on the grid.

The same clause settles a standing rounding hazard. A short take commits
at a subdivision through THE rounding law (`subdivisionSamples`, Q12),
so when Q does not divide exactly — Q/8 of 44100 is 5513 samples — its
period is not an exact divisor: it drifts by a few samples per Q. Before
the clause, `lcm(44100, 5513)` blew the island cycle up to hours; now it
folds into nothing like any drifting loop, and the rail does not badge
a drift that is only this rounding (`driftsByRoundingOnly`).

## Note for a future golden vector

The refusal rule (period % Q ≠ 0 ⇒ refuse, except Q13 re-trim) is
behavioral, not numeric, so it isn't pinned in
`shared/timing_golden.json`. What keeps the two implementations from
diverging is the differential harness: its journeys send the same
refused and accepted maps to the engine and to the mock and compare
the answer and the graph after each (test_harness.md). A new map-edit
entry point needs a journey there.
