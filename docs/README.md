# Celestrian Docs Index

> Every doc carries a status: **spec** (binding — drift from code is a
> bug), **proposal** (direction, not yet fully built), or **journal**
> (history — kept for context, may describe superseded designs).
> Index trued 2026-10-12.
>
> A spec states what IS, in present tense. Where a doc has needed to
> record what it *used* to be, that lives in a final **Appendix —
> alternatives considered and rejected**: one entry per fork, saying
> what was tried, why it lost, and where its replacement lives. Nothing
> before the appendix looks backwards.

## Canon (read these first)

| Doc | Status | What it is |
|---|---|---|
| [design_language.md](design_language.md) | spec | The vocabulary (§1), the numbered invariants (I1–I9), worked examples with state tables, and the owner-ruling INDEX (§5: Q1–Q17 and Q22 in full, plus one-line pointers to rulings recorded elsewhere). **Start here.** |
| [kernel.md](kernel.md) | spec — implemented | The cyclic kernel: one monotonic clock, per-node origins, time-maps. §2 is the kernel itself, §3 the transport + recording lifecycle, §5 the migration record. Appendix §6. |
| [recording.md](recording.md) | spec | Recording math: quantum, origins, arm/stop snapping, the LCM cycle view, ghosts. The worked examples are the executable spec (golden vectors). |
| [time_maps.md](time_maps.md) | spec | Loop windows and non-contiguous selections as time-maps; recording through a map; the seam theorem; anchoring (§5 — the anchoring law, the cycle-top rule, the continuity re-anchor, the content frame); the editing surfaces (§6 — the same-scale reveal and the region panel). Appendix §8. |
| [loop_selection.md](loop_selection.md) | guide + proposal | Loop regions end to end, with worked examples: the anchoring law in pictures, what each edit does in heard time (a slide moves only the splice), seating and the drag pin, both editing surfaces, the field-video glitches and their Phase 1 fixes (2026-09-23), the top model (§9) and the Phase 2 roadmap (§10), appendix §11; then the 2026-10-01 audit and what was built from it (§12–§14) and the edit bar with handles on the selected track only (§15 — the present law for selection and handles). |
| [sequencer.md](sequencer.md) | spec | The fractal Sequence primitive on stacks: the **period law** (§2 — a stack's effective period is window ▸ active sequence length ▸ LCM of children's effective periods), gate/cue entrances, record-into-a-step, cue steps, successor graphs + the seed (§14 — the PROGRAM, root-only radios), per-step fades, and Sequencer Record (§17 — performing writes the song). Rulings S1–S22 (§0, §9, §11, §13). Appendix §16. **Section numbers are cited by other docs — do not renumber.** |
| [engine_lcm_guard.md](engine_lcm_guard.md) | spec | The Q-coherence ruling (2026-08-09): every map/window period is a whole multiple or exact divisor of Q, enforced categorically on both sides; free-length cuts abolished. When a Q hand-off (Q22) moves the grid under a recorded loop, that loop drifts and folds into no cycle. |
| [performance.md](performance.md) | spec | The audio-thread contract (§1 is project law), latency model, calibration feature, perf backlog and instrumentation. |
| [composition.md](composition.md) | spec | The recursive theory of time composition stated once: the node record, the one anchoring law for every node (Q18 — stacks have origins), the period/cycle consumer table, the zero's role, anchoring events, invariants I10–I16, worked group examples, and nesting in practice (§10 — the fractal principle, per-stack LCM, composites). **Read after design_language.md.** |

## Supporting

| Doc | Status | What it is |
|---|---|---|
| [design.md](design.md) | vision | Product vision, UX flows, feature roadmap. Broadest and oldest; overruled mechanics carry bracketed pointers to the ruling. |
| [session_view.md](session_view.md) | spec | The Tape Room session view (was `ui_overhaul.md`): the skeleton (§2), the interactions (§5), and the display laws (§6, laws 1–15, incl. the window law 13, the seek law 14 and the play-start law 15). Colors live in `ui/css/session.css`, not here. Appendix §8. |
| [projects.md](projects.md) | spec | Projects as folders, birth at first take, the continuous mirror, whole-session templates, per-track record, post-hoc groups, the launch ritual (boot empty, Q17). Appendix at the end. |
| [vst3.md](vst3.md) | spec | VST3/AU effect + instrument hosting: the dynamic per-node chain, native editor windows, out-of-process scanning, MIDI input and note clips (§8). Rulings Q-V1–V5 (§9). Appendix §11. |
| [ui.md](ui.md) | spec | Frontend/backend separation of concerns; the masterPos contract; **the answer law** (a verb that can be refused answers whether it applied; an edit that changes nothing is not applied; the status line reads the answer); bridge placement rules (`ui/js/protocol.js` is the method list). |
| [test_harness.md](test_harness.md) | spec | How to build and run every test layer — C++, JS unit, mock e2e, engine e2e, and the DIFFERENTIAL that holds the mock to the engine — the gotchas, the mock's stepped clock, the shared e2e recipes, adding a bridge method or timing math, and the field checklists. |
| [bounce.md](bounce.md) | spec | Bounce / export (Q19): the span rule (root: one effective cycle from the zero; node: one effective period from origin + a0), the −90 dBFS tail, stereo float WAV at the device rate, the bounce == live render golden. |
| [takes.md](takes.md) | spec | Takes and comping (B4): a committed slot holds N immutable takes sharing one origin/period; the new-take arm rule (`t ≡ origin mod period`, one-period cap, stop = cancel); per-Q-cell comp with cell seams, on a grid stored with the comp; undo shapes; persistence keys; the UI (§6). Engine and UI shipped. |
| [import.md](import.md) | spec | Audio file import (B6): a WAV/AIFF/FLAC as a committed take — nearest-Q placement from the drop, the hysteresis length law, pre-Q import defines Q, a new take onto a committed slot, resampling, undo; the WebView path limit (a drop without a path → the chooser at the drop's Q). |
| [mic_align.md](mic_align.md) | spec — built 2026-11-04 | Mic alignment for a multi-mic group (the in-DAW Auto-Align), post hoc and playback-only: a per-track `align` fact (whole samples) + `polarity`, read as `content[posMod(inner + align, D)]` so origin, period, top, re-time and the one-take fact never move; GCC-PHAT measurement on the message thread; the verbs `alignMics` / `setAlign` / `toggleAlign`, the `Align` edit, the rail chips and the align panel; templates carry it; the owner rulings (§11). |
| [master_bus.md](master_bus.md) | spec — built 2026-11-09 | Finish, the automatic master bus processor: a fifth built-in rack slot (HPF → Level → Tone → Glue → Makeup → lookahead limiter behind `amount` and `target`); the SOURCE TRIM on a stack (peaks caught on the child that causes them, before the sum); its latency and the root's place in the recording compensation; the two-pass bounce; the owner rulings; v1 limits. |
| [mastering.md](mastering.md) | **Part A ruled 2026-11-18; M1 built (the report and the Car check, §2b), M2–M5 not; Part B moved to station.md** | Master & Release. Part A (ruled): a master is Finish's held render plus a three-tier verdict (red faults, amber "not great" warnings that name the track, loudness per service as information; BS.1770 meter, true peak), a Car listening check, profiles instead of a reference track, one button with Amount, Brightness and Bass, a one-click fix on the offending track, the release package outside the app; order M1 → M2 → M3. Part B (the Station) lives in station.md, which answers Q-M14–Q-M19; §6 here says what Master must take from it (its unit is a song, and its render may not silence the output). |
| [station.md](station.md) | **design, ruled 2026-11-18/19; unbuilt** | The Station: radio, live performance and the library as one thing, designed with the owner (rulings Q-S1–Q-S25, §13). The on-air principle (nothing asks him to stop, redo or wait; every gesture lands on a bar line). Capture is the sequencer's RECORD mode — pads and takes write the song as it is performed (§3). A song is an ISLAND: New song leaves the old bar behind, what still sounds becomes the bed and fades over the new song's first four bars; one song on screen under a set strip; a project holds its songs, projects within projects; each song keeps its own Finish, and a song that handed over ends with its bed fading alone (§4). The crate indexes every committed loop as it sounded, in place, weeded by ear (§5); the fit — tape speed for drums, stretch and shift for pitched loops, reach as a likelihood, a pulled loop saved once as a print, stretch-library licences checked against AGPL (§6); Fill, shapes, and the station playing your songs and refilled ones, steered by thumbs and scores, with a log kept for a later trained net (§7); the radio inside a song — its frame is the section playing, which settles scenarios.md's open item 1 (§8); the station live from a server for celestrian.com (§9); phases S1–S7 (§11). **Islands in the kernel and the server each need their own design pass first.** |
| [pocket.md](pocket.md) | **design, ruled 2026-11-19; Phase P0 — the offline rig, for a take over an existing Q — built 2026-11-26; nothing in the app** | Pocket (working name): a switch on a drum group that, when a long take lands, sets the best-played stretch as the group's loop region — an ordinary region of up to eight pieces of the take, so the take is kept and the pick drags, switches off and undoes like any region (§2). With Q: cells, the pattern and the groove's own usual places instead of a meter, the choice of cells, and seams cut at a lead before the Q line (§3; every number in §3.8 is a starting value). Without Q: the bar is where the pattern comes round, and the pick lands as the Q13 re-trim (§4) — which needs Q as a subdivision of the definer's loop (tasks.md Tier F). The chip, the verdict, the strip, Another, Shorter / Longer (§5). Rulings Q-P1–Q-P4, and Q-P10 / Q-P11 of 2026-11-26 (a pick starts and ends on Q lines; aim for a 15–20 s loop); open Q-P5–Q-P9 (§12); the corpus of the owner's real projects and what it showed (§9.1) — Q-P9 is what a trimmed first take keeps on disk (today only its loop). **A group's map seams are not crossfaded today (kernel.md §2): that fade is part of the first phase.** Shares its measurement with the crate's pulse (station.md §5.2). |
| [synth.md](synth.md) | **phases 1–3 built 2026-12-29 (the synth, its arpeggiator, the slot and the drawer; §12 is as built); phases 4–5 design** | Celestrian Synth: the built-in warm, analog, lo-fi synthesizer and its Q-locked arpeggiator (`src/dsp/synth/`, cleanly extractable); the two-layer recipe and its 8 macros, the 8 Materials and bounded Mutate, the recipe JSON; still to come, the Arturia KeyLab 88 MKII map with soft takeover and MIDI Learn, and live-watched recipe files with a groove context for an external LLM. |
| [release.md](release.md) | guide | Putting a version out: what each system needs, unsigned test builds, certificates, the release steps. Notes for 1.0: [release_notes_1.0.md](release_notes_1.0.md). |
| [frame.md](frame.md) | spec | Where the frame starts: the shared frame's zero is seated by the view from the lanes in the order shown (each loop's top at the left edge when a whole cycle-so-far reaches it, else where it fell, wrap ghosted), never stored. The engine keeps Q and the island zero (the first take's origin) and moves neither for a commit or a map edit. The pictures, the rulings it replaced (2026-09-16), what is pending. |
| [tasks.md](tasks.md) | tracker | Tiered task list + the Open Design Questions table. |
| [mockups/](mockups/) | design artifacts | HTML mockups (`sequencer_ux.html`, `sequencer_ux2.html` — the 2026-08-19 sequencer rounds behind S15). |

## Archive (`docs/archive/` — history; not edited)

**The archive is inert: you never need to open it to learn current
law.** Live docs may cite it for *provenance* ("this came from the
2026-08-31 fuzz audit"), never for content. If you find yourself
opening an archived doc to find out how something works today, that is a
bug in the live doc — fix the live doc.

| Doc | What it was | Where its content lives now |
|---|---|---|
| [refactoring_proposal.md](archive/refactoring_proposal.md) | The 2026-07-07 refactor plan (P0–P3). Its **P-numbers are still cited** — see the legend below | The kernel migration (kernel.md §5; all P0 landed); remaining items in tasks.md |
| [implementation.md](archive/implementation.md) | Architecture status snapshots + the pre-session-view waveform-rendering design | kernel.md, performance.md, time_maps.md; UI by session_view.md |
| [unification_audit.md](archive/unification_audit.md) | The 2026-07-16 audit of the engine against the kernel; the rational-time decision (§4) | §1–§3 all fixed / primitives built; §4 RULED 2026-07-16 as Q12 (design_language.md) |
| [loop_region_audit.md](archive/loop_region_audit.md) | The 2026-08-30/31 loop-region / time-map audit | Content-frame law → time_maps.md §8 + composition.md §0/§8 (the island frame it described is deleted by Q18); §5 field checklist → test_harness.md; Q13-for-groups refinements → design_language.md Q13 |
| [design_alternatives.md](archive/design_alternatives.md) | Options considered and rejected, with reasons | The rulings in design_language.md §5 |

### P-number legend

The refactor plan's labels outlived it — 21 comments in `docs/`, `src/`
and `ui/js/` still cite them. They resolve here, so the archive stays
closed:

| Label | The item | Where it landed |
|---|---|---|
| P0-2 | Make the audio thread real-time safe | performance.md §1 (project law) |
| P0-3 | Store the Quantum explicitly | kernel.md §5 step 1; design_language.md Q1 |
| P0-4 | Extract the transport into a testable state machine | kernel.md §3 (`ClipNode::RecState`) |
| P0-5 | Stop hardcoding the sample rate | performance.md §4 |
| P1-6 | `ClipNode::process` god function → context down | kernel.md §5 step 2 |
| P1-7 | Pixels out of the engine | kernel.md §5 step 2; ui.md |
| P1-8 | Shrink `AudioNode`; virtual `forEachChild`/`getNodeType` instead of per-block `dynamic_cast` | performance.md §1 (threading split) |
| P2-9 | A single backend facade | ui.md; `ui/js/backend.js` |
| P2-10 | Derive a view model, then patch the DOM | session_view.md §4 |
| P2-11 | Mock backend: state + protocol only | test_harness.md |

## Where the rulings live

Q1–Q17, Q22, Q23 — design_language.md §5 · S1–S22 — sequencer.md §0/§9/§11/§13 ·
Q-V1–V5 — vst3.md §9 · map coherence — engine_lcm_guard.md · projects
model — projects.md · display laws 13/14 — session_view.md §6 · the
answer law — ui.md · selection and handles — loop_selection.md §15 ·
Q-M1–M24 — mastering.md §8 · Q-S1–S25 — station.md §13 ·
Q-P1–P4 — pocket.md §12.

## Ground rules for editing docs

- **design_language.md §5 is the ruling INDEX.** A ruling may live in
  the doc that owns its feature (sequencer S-series, vst3 Q-V series,
  engine_lcm_guard), but §5 must carry a one-line pointer for each.
  Rulings are recorded with dates and, where possible, direct quotes;
  docs cite rulings rather than restating them.
- Worked examples carry **state tables** (origin/period/launch/x per
  clip) — schematics drift during refactors; tables pin exact values and
  convert into golden vectors.
- Name your units: samples (engine), Q (musical), pixels (UI). Unlabeled
  frame-mixing has caused multiple field bugs.
- **A spec states what IS.** Resolve amendment chains rather than
  stacking them: if a rule was ruled, then amended twice, the body
  carries the rule *as it stands now*. A reader must never have to
  replay the history to learn the current law.
- **When a design is superseded, it moves to the doc's final
  Appendix — alternatives considered and rejected.** One entry per
  fork: what was tried, why it lost, where the replacement lives. The
  point is not the record, it is that nobody re-proposes it. Drop the
  maintenance log (which bug, which round, which iteration) unless it
  states a standing hazard — and if it does, that hazard belongs on the
  law it guards, or in `.agent/tech.md`. Whole docs that are pure
  history move to `docs/archive/` with a 2-line ARCHIVED banner.
- **Some section numbers are an API.** sequencer.md especially is cited
  by number from eight other files (and by `.agent/style.md`'s example
  of citation form). Check `grep -rn '<doc>.md §' docs .agent` before
  renumbering anything.
- **Verify before restating.** These docs name the symbol and the test
  behind nearly every law. When rewriting one, grep `src/`, `ui/js/`,
  and `tests/` for the names it cites; a symbol that no longer exists
  means the doc has drifted, and that is a finding to report, not a
  sentence to copy forward.
