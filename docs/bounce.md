# Bounce / export

> Status: **spec**. The ruling is design_language.md Q19; the tracker
> item is tasks.md B2. Code: `src/engine/bounce.cc`,
> `AudioEngine::bounce`, the `bounce` / `bounceWithDialog` bridge verbs.

## The ruling (Q19)

A bounce renders the island ROOT for one EFFECTIVE cycle — the whole
song when a sequence is active — through the real render path at the
device rate, letting effect tails ring past the end. Any node can be
bounced the same way. No N-cycles dialog, no selection-dependent scope.

## The span

- **The start — one law for every node (audit D15-1, 2026-09-10):** the
  node's frame top, `origin + a0` (a0 = the active map's first segment
  start; an unanchored stack's frame is the island frame, so its top is
  the island zero — the root's too, unless a song anchors it at the
  zero the song was authored on (frame.md §4); so a root bounce starts
  at its frame top `+ a0`: the moment its song or window starts, not
  the moment the island cycle wraps). The caller may name the start
  outright (`bounce(uuid, path, start)`, absolute samples): the app
  bounces the song from the frame zero the view has seated, so the
  file starts where the picture starts (frame.md, 2026-09-17) — the
  engine reads no frame of its own.
- **A loop starts at its ↺ — as shown (owner, 2026-09-24 and
  2026-10-01; loop_selection.md §9, §13.3):** "Bounce selected…" opens
  the file on the loop's one, not on the splice where the recording
  wraps; the two part after a swap (the ↺ stays on bar 5, the splice
  moves to bar 2), and a file starting at the splice would open
  mid-phrase. Which moment that is follows the ↺ the lane WEARS
  (frame.md §1):
  - the loop that **places the frame** shows its own top, and bounces
    from it — the top's moment, `origin + a0 + heardOffset(T)`;
  - every **other** loop's ↺ is the sample it plays at the frame's top,
    so it bounces from the frame's top: the very sample "Bounce song…"
    starts on. Stems of different tracks line up with each other and
    with the song. (Its *stored* top is a moment nothing on screen
    marks — until 2026-10-01 a clip-3 bounce opened there.)

  The app names that start (`bounceStartOf`, `ui/js/vm/lane_common.js`:
  the zero drawn plus the ↺'s place on the lane; `bounce(uuid, path,
  start)`, sent by the project menu, `ui/js/project_menu.js`). A
  lane with no ↺ — a one-shot, the Q-definer, a member shown through
  its parent's map — is left to the engine's default: its frame top
  plus its own top's heard offset, for a clip and for an anchored
  group alike (the top lives on `AudioNode`; until 2026-10-01 the
  default read it off clips only). An unset top is the region start, so
  a node never re-topped starts at its frame top, as before tops
  existed. One pass from any moment is the loop's own pass, rotated —
  the render is the kernel equation at absolute time — so a named start
  before the node's origin, or before the clock's zero, is as good as
  any (`tests/bounce_tests.cc` "A named start").
- **The span — root:** one effective cycle
  (`calculateEffectiveCycleLength`; Q19 — the cycle the transport wraps
  on, so a root window shorter than Q repeats within it).
- **The span — any other node:** its own period by THE PERIOD LAW
  (`period_law::ownPeriodOf`: map ▸ sequence ▸ content). A one-shot
  bounces its shot.

The render clock starts at the frame top and advances in 512-sample
blocks; the monotonic transport is untouched, so musical time never
moves for the UI. Blocks are built by `engine_internal::renderContext`,
the SAME builder the device callback uses — the bounce adds nothing to
it, which is what makes the bounce the live render, offline.

## A Finish in the render

When the bounced subtree holds an enabled Finish (master_bus.md §5) the
span is rendered TWICE: once unheard, every Finish measuring, the racks
then left to ring out; then for the file, each Finish's Level and Tone
held at what the span measured. The bounced node's own Finish delay
(§4 there) is rendered past the span and cut from the file's head, so
the file still starts on the node's top. Every Finish returns to its
live state afterwards. Without a Finish the bounce is one pass, as
below.

## The report

Every bounce that writes its file is read by the offline meter as
written (mastering.md §2): `getLastBounceReport` answers its loudness,
true peak, range, balance and three-tier verdict, and the page shows it
as a card, the status line saying how the file came out ("Bounced —
good"). The report changes nothing in the file.

## The tail

Past the span every block carries `ProcessContext::content_silent`:
leaves render silence into their racks (a closed gate with no ramp)
while gates, chains and output stages keep running. Rendering continues
until the block peak has stayed under −90 dBFS for 0.5 s, capped at
10 s; the file keeps the tail through its FIRST block under the floor.
A node with nothing ringing ends exactly at its span.

`content_silent` has a second user: a resting one-shot stack hands it
to its subtree (composition.md §2). The flag means the same thing in
both — **content is silent; nothing else is** — and two things follow:

- **A rest silences content, not monitored input.** Live input answers
  to the gate alone, so a member of a resting group is still monitored.
  A bounce is unaffected: its context carries no pre-record ring, so no
  input reaches it either way.
- **A bounce tail is a STOP; a rest is not.** For a MIDI clip the tail
  is a closing edge — the held notes' note-offs and the sound-off pair,
  once (vst3.md §8.3). A group's rest is told apart by
  `ProcessContext::resting` and releases the recorded notes only. A
  bounce tail that begins inside a resting group is still a stop.

## The format

Stereo 32-bit float WAV at the device sample rate. Parent directories
are created; an existing file is replaced.

## Refusals

`false`, no file: a take armed or recording anywhere (the render would
advance every leaf's control phase on its own clock); a target with no
committed content; an unknown node; a file that cannot be written.

## Caveats

- The device callback is removed for the render and re-added after:
  the speakers fall silent for the duration, and live effect tails
  (echo lines, plugin state) are perturbed by the render — the graph's
  DSP scratch is advanced by exactly one renderer at a time.
- Q20 software monitoring is not rendered — the bounce context carries
  no pre-record ring, so input never reaches a bounce (tests/monitor_tests.cc).

## The golden

`tests/bounce_tests.cc` pins **bounce == live render**: a ramp-input
take is bounced, then the live callback is driven from the same frame
top over the same cycle, and the WAV equals the output sample for
sample on both channels. Alongside: a windowed group spans exactly its
effective period, a live take refuses, an echo tail rings past the
span and ends under the floor; a clip and a group each open on their
↺; a named start renders the loop's own pass, rotated (a window, a cut
map, a group). UI: `ui/js/mock/bounce.js` is the mock twin;
`ui/js/tests/top_fields.test.mjs` pins the start the app names
(`bounceStartOf`), and `ui/e2e/bounce.spec.js` drives the project menu
— the song, and a selected loop that slots into the frame.
