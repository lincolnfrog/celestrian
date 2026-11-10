# Mic alignment — one kit, many mics, one arrival

> Status: **spec — built 2026-11-04** (engine, bridge, mock, UI, tests),
> from the proposal of the same day and the owner's rulings on it (§11).
> The in-DAW answer to Sound Radix's Auto-Align for a GROUP of drum
> mics: measure how much later each mic heard the kit than a reference
> mic, and pull every mic onto the reference, polarity included — after
> the take, on playback only; recording is untouched. Code:
> `src/dsp/mic_align.{h,cc}` (the estimator), `src/engine/align.cc` (the
> verbs), `ClipNode::align` / `polarity`, `StackNode::alignBypassed`,
> `Edit::Kind::Align` / `AlignBypass`, `ui/js/mock/align.js`,
> `ui/js/session_view/align_panel.js`, `ui/js/vm/lane_common.js`
> `alignFields`. Tests: `tests/mic_align_tests.cc` (`--category=MicAlign`),
> `ui/js/tests/align.test.mjs`, `ui/e2e/align.spec.js`,
> `ui/e2e_engine/align.spec.js`. Companions: composition.md §1–§2 (the
> node record and the one equation), design_language.md Q13 (the
> one-take fact), loop_selection.md §9 (the re-time this is NOT),
> takes.md, performance.md §1 (the audio-thread contract), ui.md (the
> answer law), test_harness.md.

**Contents**

0. [In one sentence](#0-in-one-sentence) · 1. [What you hear](#1-what-you-hear-the-worked-example) · 2. [The model](#2-the-model-an-align-fact-not-a-re-time) · 3. [The measurement](#3-the-measurement) · 4. [The verbs](#4-the-verbs) · 5. [The edit](#5-the-edit) · 6. [Persistence and templates](#6-persistence-and-templates) · 7. [What the state publishes and the view shows](#7-what-the-state-publishes-and-the-view-shows) · 8. [The mock and the harnesses](#8-the-mock-and-the-harnesses) · 9. [Tests](#9-tests) · 10. [Scope](#10-scope) · 11. [Rulings](#11-rulings-owner-2026-11-04) · 12. [Appendix — alternatives considered and rejected](#12-appendix--alternatives-considered-and-rejected)

---

## 0. In one sentence

A mic that stands a metre further from the snare than the snare-top mic
hears every hit **3 ms later**; mic alignment stores that 3 ms on the
mic's track as an **align fact** (whole samples, plus a polarity flag),
and the render reads the mic's content **3 ms ahead**, so the hits
coincide in the sum — with the mic's origin, period, top and re-time
left exactly as they were, so nothing about Q, the one-take fact or
"timing as played" changes. It runs **post hoc, on demand, and affects
playback only**: the takes on disk are untouched, and nothing in the
capture path knows the feature exists.

---

## 1. What you hear (the worked example)

A six-mic kit recorded as ONE group take (the group's ●, Q7): kick in,
snare top, snare bottom, overhead L, overhead R, room. Sound moves
**34 cm per ms**; at 48 kHz that is **7.1 mm per sample**. Every mic
hears the snare's crack when the sound reaches it:

| mic | distance from snare top | arrives | `align` (samples @ 48 kHz) | `polarity` |
|---|---|---|---|---|
| snare top | 0 | reference | 0 | — |
| snare bottom | 0.10 m | +0.3 ms | +14 | **Ø** (the bottom head moves the other way) |
| kick in | 0.70 m | +2.0 ms | +98 | — |
| overhead L | 1.10 m | +3.2 ms | +154 | — |
| overhead R | 1.20 m | +3.5 ms | +168 | — |
| room | 3.40 m | +9.9 ms | +476 | — |

**Before.** The snare's crack reaches the overheads 3 ms after the top
mic: the sum of the two is a comb filter with its first notch near
156 Hz and the attack is two attacks 3 ms apart — the snare sounds
thin and the hit smeared. Top and bottom cancel at the drum's
fundamental because the bottom mic sees the head moving away while the
top sees it coming.

**After "Align now".** Every mic's content is read `align` samples
early, the bottom mic's sign is flipped. The crack is one crack, the
fundamental comes back, the room mic's reflections sit behind the
direct sound instead of 10 ms beside it. **The bass track did not
move, and neither did the kit's groove**: the reference mic (snare
top) keeps `align = 0`, so the kit plays exactly where the snare top
was heard. ⌘Z gives the unaligned kit back in one step; the group's
align chip toggles between the two for an A/B without touching the
stored numbers.

What it does NOT do: it does not move the kit against the bass (that is
the ↺, loop_selection.md §9), it does not change any loop's length or
Q, and it does not touch the live input while you overdub (a far mic
is monitored as it arrives — §10). This is the mock's `drum-kit`
scenario (`ui/js/mock/scenarios.js`), lag for lag.

---

## 2. The model: an align fact, not a re-time

### 2.1 The node record gains two message-thread facts

```text
clip += {
  align    : int64 samples — the content ADVANCE: at heard inner
             position p the clip plays content[p + align]. +98 = the
             mic heard the kit 98 samples late and is pulled 98 early.
             0 = as recorded (the default; the reference mic's value).
  polarity : bool — the content's sign is flipped (Ø). Default false.
}
stack += {
  alignBypass : bool — while true, every clip beneath plays with align
                0 and polarity false; the stored values stay. "Hear it
                unaligned." Default false.
}
```

`ClipNode::align()` / `setAlign`, `polarity()` / `setPolarity`,
`StackNode::alignBypassed()` / `setAlignBypassed`: atomics the render
loads once per block. Both facts are properties of **the slot** (the
mic's track), not of a take — a new take of the same placement plays
aligned at once (§11 ruling 1); a mic that moves is a new placement,
and the user runs the verb again.

### 2.2 Where it sits in the one equation

composition.md §2 gives a leaf `out(t) = content[base + inner(t)]`. The
align fact adds one term and a wrap (`clip_node_render.cc`,
`forEachReadRun`):

```text
inner(t) = m.mapOffset((t − O − a0) mod P)          // unchanged
read(t)  = base + posMod(inner(t) + align, D)        // D = the slot's duration
out(t)   = (polarity ? −1 : +1) · content[read(t)]
```

- **The wrap is the loop.** A looping clip reads its content modulo its
  own duration `D` (`ClipNode::duration_samples`, the committed length,
  a lock-collapsed slot's window length after a collapse), so a far mic
  pulled 10 ms early plays its last 10 ms at the head of the loop — the
  tail that, in a seamless loop, precedes the downbeat anyway. A
  negative align (a mic pulled LATER, against a farther reference)
  plays the loop's tail first.
- **A one-shot clip in effect** (`frame.fold > frame.map.period()`)
  wraps nothing: outside `[0, D)` it reads silence, as its rest does. A
  one-shot GROUP of looping mics (the drum use case of composition.md
  §0) is the first case, not the second: the members are loops inside
  the group's shot, and the group's rest silences them through
  `content_silent` as today. The shot's last `align` samples of a far
  mic are lost to the wrap — under 30 ms, and the alternative is the
  silence past the take.
- **The comp picks by `inner`, reads at `read`.** A comp cell is chosen
  by the heard inner position as today (`ClipNode::runSource` reads the
  cell off `inner`); the chosen take's buffer is then read at
  `inner + align`. Takes of one slot share their coordinates (takes.md
  §1, one base per slot), so the read is the same stretch of whichever
  take the cell names.
- **The seam moves with the read.** A loop's content seam (the jump
  from `D − 1` to `0`) now falls where the READ wraps, `align` samples
  before the top; `applySeamFades` finds the seams by asking the read
  itself — a segment edge the read runs straight through (a whole
  loop's top, an unwindowed one-shot's end past its content) is no
  seam — and bounds the fade by half the least gap between
  consecutive seams, so no two fades ever overlap. Window and cell
  seams are unchanged (they are seams of `inner`).
- **The polarity flips the CONTENT, after the fades** (which blend raw
  reads in), and nothing else: the monitored live input is heard as it
  arrives, flip and all (§10). Playback only, exactly.
- **The group's bypass rides the context.** `StackNode::childContext`
  sets `ProcessContext::align_bypassed` for its subtree when its flag is
  on (a group above a group inherits downwards); a member under it
  renders with `align = 0, polarity = false`. One block-top read, no
  per-sample branch beyond the `posMod` the loop already pays for its
  bounds guard.

### 2.3 What the fact leaves untouched (and why that is the design)

| fact | after an alignment | consequence |
|---|---|---|
| `origin_samples` | unchanged | the one-take shape (`isOneTakeStack`, definer.cc) still holds: the group stays the Q-definer, grafts still land, nothing re-anchors |
| period / `D` | unchanged | Q coherence (engine_lcm_guard.md) is never in question; the island cycle does not move |
| `storedTop`, `retime` | unchanged | the timing readout still says "as played"; "Timing as played" still means the kit's groove, not its mic placement |
| map (window, cuts) | unchanged | the group's splices stay where they are and stay aligned across mics: every member jumps at the same heard instant |
| takes, comp | unchanged | a take is still what it sounds like; the alignment is a readout on the rail, never a hidden tag on the material |

The invariants it keeps: **I1** — the reference keeps its timing, so the
kit plays where it was heard; **I2** — the lane shows the figure on the
rail (the tile itself is not rolled: a few ms is under a pixel at any
working zoom; tasks.md Tier E keeps the roll as a follow-up); **I4** —
no other clip moves; **I5** — the verb takes any group, nested or not
(its direct audio members); **I6** — the picture is a pure function of
the published `align`; **I9** — one edit, fully reversible, nothing
baked.

The audio-thread contract (performance.md §1) is kept by construction:
the two facts are atomics read once per render; the measurement (§3)
runs on the message thread over committed, immutable take buffers and
never touches the callback.

---

## 3. The measurement

**Where:** `src/dsp/mic_align.h/.cc`: pure functions over sample spans,
no engine types, so the unit tests feed them synthetic signals. The
verb in `src/engine/align.cc` gathers the members and applies the
result as one edit (§5). Message thread, synchronous, like
`AudioEngine::bounce` — but it reads only the active takes' buffers
(`ClipNode::activeContent`), which are immutable once committed
(takes.md §1), so it detaches no device callback and refuses only under
a live take (whose buffer is still being written).

**Inputs.** For each DIRECT audio clip member `m` of the group: the
active take's content over the slot, `content[base, base + D)` (a comp
is ignored — the measurement is of the mic, and every take of the slot
shares its placement); a stereo member contributes its mid, `(L+R)/2`,
and receives one `align` for both channels. Skipped: MIDI clips,
members with no take, nested stacks (a nested stack is not a mic — the
verb may be run on it separately). At most `kMaxMics` (16).

**Precondition — one performance.** The members' content is compared
at equal HEARD time, which is equal content index only when the members
share one origin and one duration. The verb requires exactly that of
the members it measures (the one-take shape of `isOneTakeStack` minus
its "≥ 2 and no one-shot" clauses: one-shots are fine, and so is a group
that is not the definer) and refuses otherwise: *"the mics are not one
take of this group"*. A re-timed member (`retime ≠ 0`) has moved its
origin and so fails this test; "Timing as played" on it first.

**The estimator — GCC-PHAT**, the standard time-difference-of-arrival
estimator, chosen because it sharpens the correlation peak in a
reverberant room and is insensitive to level and spectral tilt between
mics (a snare-bottom mic and an overhead agree on *when*, never on
*how loud* or *how bright*). `dsp::mic_align::alignKit`:

1. **Lag window** `Lmax`: default 30 ms (≈ 10 m), ceiling 100 ms. The
   frame `N` = the smallest power of two ≥ max(8192, 4·Lmax samples)
   (`frameLengthFor`), so circular aliasing cannot put a true lag
   outside the window. Hop `N/2`, Hann.
2. **The voting frames**: the `kMaxFrames` (64) loudest frames by the
   kit's summed energy, each above −60 dBFS — the hits carry the
   information, and silence does not vote. The cost is then bounded
   whatever the take's length: sixty-four frames × mics FFTs of `N`
   points, tens of milliseconds for a kit (`src/dsp/fft.h`, a radix-2
   with its tables built once per size; `juce_dsp` is not linked).
3. **Cross-power accumulation** per pair: `G_ab(f) += X_a(f) · conj(X_b(f))`
   over the voting frames — every pair when the reference is to be
   chosen, the reference's pairs alone when it is named.
4. **PHAT weighting in band** `B = [80 Hz, 8 kHz]`: `Ĝ(f) = G(f)/|G(f)|`
   inside `B`, 0 outside (and 0 where `|G| < ε`). The band drops the
   rumble that would otherwise dominate and the air above 8 kHz where
   the mics' spectra stop agreeing.
5. **The correlation** `R(τ) = IFFT(Ĝ)`, read over `τ ∈ [−Lmax, Lmax]`.
6. **The peak and the polarity**: `τ* = argmax |R(τ)|`; `polarity =
   R(τ*) < 0` (a flipped mic correlates negatively at its true lag).
7. **Confidence**: `p1 = |R(τ*)|`; `p2 = max |R|` outside `τ* ± 1 ms`;
   `σ` = RMS of `|R|` over the window excluding that neighbourhood.
   Accept when `p1/p2 ≥ kMinPeakRatio` (2.0) and `p1/σ ≥ kMinPeakToFloor`
   (6.0); both constants named in the header and pinned by the unit
   test (§9). A rejected member is **skipped**, left as it is, and
   named in the answer: *"no clear alignment"*. A mic whose active take
   is a different pass from the others' (take 2 on the snare, take 1
   elsewhere) fails here rather than being aligned to nonsense; so do
   two close mics on different drums whose bleed points both ways.
8. **Sub-sample**: a parabola through `R(τ*−1), R(τ*), R(τ*+1)` gives
   `τ̂`; the stored `align = round(τ̂)`. Whole samples are applied
   (§10); the fraction is reported.

**The reference.** Named by the caller, else chosen: the mic **the most
others align to with confidence** (the most accepted pairs), ties to
the **earliest arrival** (the most negative mean lag against the
others — the mic nearest the dominant source, snare top or kick in on a
kit). Every member's lag is then re-expressed against it: `align_m :=
lag(m, ref)`, `polarity_m := polarity relative to ref`, so the reference
lands on 0 / unflipped. Earliest, not latest, so the kit is pulled TO
its closest mic and never delayed as a whole against the rest of the
song (the plugin convention of delaying to the farthest mic would move
the kit 10 ms late against the bass — an I1 break this design refuses
to make).

**Conventions** (`mic_align.h`): a lag of +d means x arrived d samples
after y (`x[t] ≈ ±y[t − d]`); `estimateLag(x, y)` answers it;
`alignKit(mics, n, reference, params)` answers the kit's.

---

## 4. The verbs

Three bridge methods (`ui/js/protocol.js`, the table in
`src/bridge_dispatch.cc`, the mock's `handlers`; test_harness.md
"Adding a bridge method"), under the answer law (ui.md):

| method | params | answers |
|---|---|---|
| `alignMics` | `groupUuid`, `referenceUuid?`, `maxLagMs?` | the REPORT `{reference, applied, members: [{uuid, alignSamples, fractional, polarity, confidence, skipped, why?}]}` when the measurement ran; `false` when refused |
| `setAlign` | `uuid`, `alignSamples`, `polarity`, `live?` | `bool` — the mic's alignment changed (the panel's figure or Ø) |
| `toggleAlign` | `groupUuid` | `bool` — the group's bypass flipped |

**`alignMics`** (`AudioEngine::alignMics`, with an `AlignReport`)
**refuses** (answers `false`, logs why, nothing changes): not a group,
or the root; a take live anywhere on the island; fewer than two
measurable members, or more than sixteen; members that are not one
performance (§3); a reference that is not one of them; takes that are
silent throughout (nothing to measure). A measurement that finds
nothing to change — every confident member already at its measured
value — answers the report with `applied: false` and records nothing
(the identity rule, ui.md); a measurement whose every member is skipped
answers the same, each member saying why. The report, not the bool, is
what the panel and the status line read (`seekTransport` answers
`{advance, clock} | false` by the same pattern). A skipped member's
`alignSamples` / `polarity` in the report are what it KEEPS;
`confidence` is the peak ratio.

**`setAlign`** refuses a non-clip, a clip with no audio take, a count
that is not a number, `|alignSamples|` past `ClipNode::kMaxAlignSeconds`
(100 ms) of the take's rate, and the live-take gate; the identity (the
values the clip already has) answers `false` — the shell checks the
last poll first, as `lane_verbs.js` does for every lane verb. `live =
true` joins a gesture entry (§5).

**`toggleAlign`** refuses a non-group, the root, a group none of whose
direct mics is aligned (the bypass is a fact of an alignment, as a
song's is of the song), and the live-take gate.

**Status lines** (`lane_verbs.js`, read off the report): *"Aligned 5
mics to Snare top — Snare bottom 0.3 ms Ø · Kick in 2.0 ms · OH L 3.2 ms
· OH R 3.5 ms · Room 9.9 ms (⌘Z to undo)"*; *"Already aligned — the kit
stands as measured"*; *"Aligned 4 mics to Snare top — … · left alone:
Room"*; *"Nothing aligned — no clear alignment: … (choose another
reference, or pull a mic by hand)"*; refused: *"Not aligned — a take is
live"* / *"… this group needs two or more tracks with takes"* / *"… its
tracks are not one take (one start, one length)"*.

---

## 5. The edit

Two kinds (`src/edit.h`):

```text
Edit::Kind::Align        // aligns = one AlignRider per clip: {uuid, align,
                         // polarity} — ABSOLUTE values, so the inverse is the
                         // same kind holding the old ones. uuid = the group it
                         // was run on (or the one clip, for setAlign). A rider
                         // equal to the stored facts is dropped; none left = Nop.
Edit::Kind::AlignBypass  // uuid = the group, b1 = bypassed.
```

The `traitsOf` rows (edit_log.cc): `Align` is `T::FACTS, U::WAITS,
G::ALIGN` — its own gesture family, so a panel edit sent `live`
coalesces into one undo step exactly as `G::TIMING` coalesces a ↺ drag;
`AlignBypass` is `T::FACTS, U::WAITS, G::NONE`. Both WAIT under a live
take: nothing changing what sounds WHEN applies while a take is live,
and these do. The appliers are `applyAlign` / `applyAlignBypass`
(edit_facts.cc). Undo shapes:

| verb | edit | inverse |
|---|---|---|
| `alignMics` | `Align` (riders: the measured values, the reference's 0) | `Align` (riders: the old values of every clip that changed) |
| `setAlign` | `Align` (one rider) | `Align` (one rider) |
| `toggleAlign` | `AlignBypass` (b1) | `AlignBypass` (!b1) |

Nothing is owned by an inverse (no buffer, no subtree): the facts are
two atomics per clip, so the log entry is a few bytes, and the
reclaimer is not involved. `cancelGesture` on an open `setAlign` gesture
drops the step as it does for a ↺ drag.

**Structural edits carry the facts with the node.** A mic moved to
another group (`Move`) keeps its `align` and `polarity` and meets the
new group's `alignBypass`; a group exploded (`Explode`) leaves its
members aligned (their facts are theirs). A `Remove`'s inverse restores
the node whole, facts included, because the subtree comes back as the
same object. **A new take of the slot keeps them** (§11 ruling 1): the
take payload carries no align rider, and nothing resets it.

---

## 6. Persistence and templates

Additive keys in the bundle (session_io.cc), absent = 0 / false:

| record | key | value |
|---|---|---|
| clip | `align` | int, **samples at the take's rate** — written when ≠ 0 |
| clip | `polarity` | bool — written when true |
| stack | `alignBypass` | bool — written when true |

`align` is a physical delay, not a musical position, so it is NOT a
`writePosition` Q-rational: it is written in the take's own samples
(a clip keeps the content rate it was recorded at, so a load at another
device rate scales nothing). The mirror writes it with the node record
as it writes `retime`.

**Templates carry it** (§11 ruling 2: *"we could also do an alignment
pass first, similar to the latency test, and then bake it into the drum
template"*). A whole-session template (projects.md) strips the takes
and keeps `align`, `polarity` and `alignBypass`. A track template
(`track_template.h`, Q17) captures `alignMs` — **milliseconds**, so the
kit lands right at any device rate — and `polarity` per mic, and
`alignBypass` per group; `build` rounds the milliseconds to the
destination's samples. The workflow this buys: set the kit up, record a
test hit, Align now, save the kit as a template — every session built
from it starts aligned. (A kit template whose mics have moved is
re-aligned in one click; the figures on the rail say what it carries.)

---

## 7. What the state publishes and the view shows

**Published** (`getMetadata`): on a clip `align` (samples) and
`polarity`; on a stack `alignBypass`. The mock publishes the same from
its own state (`ui/js/mock/publish.js`).

**The view model** (`ui/js/vm/lane_common.js`):

```text
alignFields(node, parentBypassed)      — a mic lane
  align          samples (0 = as recorded)
  alignMs        align / rate × 1000: how late the mic heard the kit
  alignCm        alignMs × 34.3, the distance a reader checks against the room
  polarity       Ø
  aligned        a non-zero align or a flip is stored here
  alignBypassed  the group above has its bypass on (read off the scope,
                 which pushGroupChildren extends with the group's flag)
groupAlignFields(node)                 — a group lane
  alignMics      its direct mics with takes (two or more can be aligned)
  aligned        any of them is
  alignBypassed  its own flag
```

**The rail and the lane** (`lane_build.js`, `rail.js`, `lane_body.js`).
A group rail's foot gains an **align chip** beside the sequencer's:
`align` with nothing stored (disabled under two mics with takes), lit
cyan `aligned` with something, struck while bypassed
(`patchGroupAlignChip`). A mic's figure sits **on the material it
shifts**: a small badge at the top-right of its take tile (the ↺ tab
owns the top-left; `patchAlignBadge`, `.align-badge`) — `2.0 ms`, `0.3 ms Ø`, `−9.9 ms`
(`alignChipText` in `sv_util.js`; `fmtMs` in `math_utils.js`) — present
only once something is stored on the slot, struck while the group's
bypass holds. (Not a head chip: an indented rail has no room, and the
first thing a chip there pushed off was the delete button.) The chip
and the badge both open:

**The align panel** (`align_panel.js`, a popover under the rail like the
take list — `.align-menu`): a note (*"6 mics · the mic that heard the
kit first keeps its timing"*, or the chosen one's name), one row per
mic — the reference pick (◉/○), the name, how late the mic heard the
kit in **ms as an input** (Enter commits one `setAlign`), the **Ø**
toggle, and the figure with its distance (*"9.9 ms · 340 cm"*; a mic
the last run skipped shows why instead) — and three actions: **Align
now / Align again** (`alignMics` against the picked reference, else
automatic), **Hear unaligned / Hear aligned** (`toggleAlign`) and
**Reset** (every aligned mic back to 0 / unflipped, one `setAlign`
each through `callEach`). What the last run left alone is named under
the rows. A mic's chip opens the kit's panel with THAT mic as the
reference offer. The panel re-reads the published graph while open
(every 120 ms, re-rendering only on a change, never under a focused
input), so a verb's answer lands in the rows on the next poll.

**The shell** (`lane_verbs.js`): `onAlignMics`, `onSetAlign`,
`onToggleAlign`, `onResetAlign`, wired in `app.js`; the identity never
sent; the lines of §4.

---

## 8. The mock and the harnesses

The mock has no audio, so it twins the VERBS' shape, never the
measurement: `ui/js/mock/align.js` holds `setAlign` and `toggleAlign`
as ordinary edits (undo family `align`, `LIVE_ARG` 3, in
`mock/undo.js`), and an `alignMics` that answers a report built from a
fixture — `state.mockAlignLags` (id → `{lag, polarity, skipped}`), which
the `drum-kit` scenario fills with §1's figures at the page's rate; the
default is a deterministic pattern (37 × index samples, member 2
flipped), so a page sees chips, panel and undo without caring about the
numbers. It refuses, judges one take and answers the identity exactly
as the engine does (`protocol_contract.test.mjs` drives the applied and
refused case of every bool verb).

**The differential** (`ui/differential`, `npm run test:diff`) compares
the published facts after the same verbs on both backends; `setAlign`
and `toggleAlign` are ordinary verbs there. `alignMics` is the one verb
whose answer depends on audio the mock does not have, so the
differential does not drive it; the aligned STATE is reached on both
sides through `setAlign`. The engine e2e (§9) owns the measurement.

**The headless server** (`src/headless/headless_main.cc`) gained a
`noise` input kind and per-channel `delays` / `flips` on its `input`
control op (`input {kind: 'noise', delays: [0, 97, 613], flips: [false,
false, true]}`): N mics of one source, so the real engine's measurement
is checked against known delays.

---

## 9. Tests

| layer | file | pins |
|---|---|---|
| estimator | `tests/mic_align_tests.cc` (a), `--category=MicAlign` | noise through delays 0 / 97 / 613 → exactly those lags; one mic negated → `polarity`; 40 dB apart changes nothing; the automatic reference is the earliest; a chosen reference re-expresses the pair signs and lags; two different passes → not accepted; a band-limited 100.4-sample delay → lag 100, fraction ≈ 0.4; a 2000-sample lag is never found inside a 30 ms window and is found at 60 ms; `frameLengthFor` (8192 at 30 ms, 32768 at 100 ms) |
| render | (b) | `content[posMod(inner + align, D)]` sample-exact at the head and across the wrap; a negative align; polarity; a one-shot's silence past its content; a group's bypass reads the plain law and keeps the fact |
| verbs | (c) | a 3-mic kit recorded from three delayed inputs (`KitRig`) aligns to 0 / 97 / 613 with the third flipped, the reference the earliest, as ONE edit; the aligned renders coincide; the identity second run records nothing; undo / redo; `toggleAlign` (the fact stays; standalone the mic is still aligned — the bypass is the group's); `setAlign` by hand, the identity, the cap, the root and a group refused; a re-timed member → not one take; a chosen reference; a NEW TAKE of the kit keeps the alignment |
| persistence | (d) | the bundle round-trips `align`, `polarity`, `alignBypass`; a track template captures `alignMs` and lands it at another rate |
| bridge | `tests/bridge_dispatch_tests.cc` | `setAlign` applied / the identity / the cap / the root / a non-number; `toggleAlign` on a clip and the root; `alignMics` on the root and a clip — each refused `false`, graph and undo flags unchanged |
| contract | `ui/js/tests/protocol_contract.test.mjs` | both backends bind the three verbs in the declared kinds; the mock's applied and refused case of `setAlign` and `toggleAlign` |
| mock + view | `ui/js/tests/align.test.mjs` | the drum-kit scenario aligns to its lags as one step, the identity, undo / redo; a chosen reference; the bypass; `setAlign` and the refusals; `alignFields` / `groupAlignFields` / `alignChipText` / `fmtMs` |
| mock e2e | `ui/e2e/align.spec.js` | the group chip opens the panel; Align now lights the chips with their figures and Ø; ⌘Z; Hear unaligned strikes the chips and keeps the figures; Ø flips one mic; a mic's chip offers it as the reference |
| engine e2e | `ui/e2e_engine/align.spec.js` | the real UI on the real engine: three mics of one noise source through 0 / 97 / 613 samples, the third flipped; Align now finds exactly that; the chips; the bypass; two undo steps |

Not pinned by a scenario of its own: the bounce renders through the
same read, so bounce == live holds by construction (bounce.md).

---

## 10. Scope

- **Post hoc, playback only.** Nothing in the capture path reads the
  facts; the takes on disk are what the mics heard.
- **Whole samples.** The estimator is sub-sample; the fact is an
  integer. One sample at 48 kHz is 7 mm of mic placement — below what a
  stand holds still. A fractional delay would put an interpolating FIR
  on every aligned mic in the render path; it is the first thing to add
  if ears ask for it (the fraction is already in the report).
- **Time and polarity only.** No frequency-dependent phase correction
  (Auto-Align 2's spectral rotation). That is a filter, and it belongs
  in the rack as an effect if it is ever wanted.
- **Content only.** The live input of a far mic is heard as it arrives
  while you record through it, polarity included; aligning it would
  mean DELAYING the reference's monitoring instead, and the design keeps
  the near mic as played. After the take commits, the alignment applies
  to it.
- **No automatic re-run.** A new take, a graft, a moved mic: the stored
  facts stand until the user runs the verb again.
- **Direct members.** The verb aligns a group's direct audio clips; a
  nested group is aligned by running it there. A flat session (mics at
  the root) groups them first — the root has no rail for the chip.
- **The lane tile is not rolled** by the align (a few px at most);
  tasks.md Tier E keeps the roll as a follow-up, with a live nudge drag.

---

## 11. Rulings (owner, 2026-11-04)

1. **A new take of the kit keeps the alignment.** *"I agree, we can keep
   the stored offsets for later takes, the room hasn't changed."* The
   facts live on the slot; a take payload carries none.
2. **Templates carry it.** *"Theoretically we could also do an
   alignment pass first (similar to the latency test) and then bake it
   into the drum template."* Track templates store `alignMs` and
   `polarity`, whole-session templates keep the keys (§6).
3. **Build it, with the UX.** *"Go ahead and build this as best you can,
   make some nice UX for it."* The chips and the panel of §7.

The proposal's other questions were decided by the build as
recommended: the automatic reference is the mic the most others agree
with, ties to the earliest (§3); a partial result is applied and the
skipped mics named (§4); the verb lives on the rail (§7).

---

## 12. Appendix — alternatives considered and rejected

- **A re-time per mic (`setTiming` on each member).** It is the
  existing verb and the engine already shifts an origin. It lost four
  ways: a member whose origin differs from the group's is no longer one
  take (`isOneTakeStack` reads origins), so aligning the definer kit
  would un-define Q and break every graft; the timing readout would say
  "shifted −0.07Q" about a mic that was not re-timed, and "Timing as
  played" would undo the alignment; a group splice would fall at
  different heard instants per mic (the map folds from the origin), so
  a windowed kit would click at every seam; and a re-time is whole-Q by
  default for a reason. Its replacement is the align fact (§2).
- **Baking the alignment into a new take** (content rotated by the lag,
  negated for polarity, appended as take N+1). Reversible (Untake) and
  no new render term — but not adjustable (a nudge is another take), it
  fills the take list with copies, and it hides the number the user
  needs to see on the rail. Takes are performances, not edits.
- **A delay effect per mic in the rack.** A plugin can only delay, so
  the kit would be pulled to its farthest mic (the I1 break of §3), the
  numbers would live in slot state the lanes cannot read, and a bounce
  would differ from the lane picture. A sign flip there is fine as an
  effect, but the time belongs to the graph.
- **Measuring on the audio thread** (a running correlator). Never:
  performance.md §1; and the content is already committed and
  immutable, so there is nothing a live estimate would know that the
  message-thread pass does not.
- **Plain normalized cross-correlation** instead of GCC-PHAT. Simpler,
  but its peak is as wide as the kit's autocorrelation (a kick's
  fundamental smears it over milliseconds) and a bright overhead against
  a dull kick-in mic biases it. PHAT whitens both; the band limit keeps
  it from chasing noise. The unit test's 40 dB case pins the reason.
- **Aligning to the farthest mic** (delay-only, the plugin convention).
  Rejected for I1: see §3 "The reference".
- **Flipping the monitored input's polarity with the content.** The
  first draft did, so a Ø mic sounded Ø while overdubbing through it;
  dropped so the feature is playback-only in the strictest sense, and
  one sentence describes it.
- **Measuring every frame of the take.** Correct but unbounded: a long
  take at 48 kHz with eight mics was seconds on the message thread. The
  sixty-four loudest frames carry the hits, which carry the lag.
