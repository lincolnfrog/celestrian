# Projects: Folders, Birth, the Mirror, and Templates

> Status: **spec** — owner-ratified 2026-07-19f (both forks ruled:
> birth at first committed take; continuous mirror). Implemented the
> same night: `src/project_manager.{h,cc}`, session_io SaveOptions,
> bridge + mock + UI. Pinned by `tests/project_manager_tests.cc` and
> `tests/project_lifecycle_tests.cc`.

The design distills the owner's Ableton workflow (template → seed take →
build → save-as-date) into three rules.

## Rule 1 — A project is a folder; the folder name is its ID, not its name

```text
~/Music/Celestrian/Projects/20260719-01/
    session.json      the graph (QTime, device-independent; an island
                      with no Q as held, in samples — session_io.h)
                      + "name" (display) + "created"
    audio/<uuid>.wav  one 32-bit float wav per committed take
```

- Auto-named `YYYYMMDD-NN`, first free serial that day, from `-01` —
  the owner's dating convention, codified. No dialogs.
- **Rename edits `name` inside session.json and never moves the
  folder.**
- **Loading never reads the folder name.** Everything a project needs
  is inside its folder; copy it anywhere (another machine, a renamed
  folder), point Celestrian at it, it loads. That is the portability
  contract.
- "Duplicate project" copies the folder to the next free serial and
  forks FORWARD (you keep working in the copy; the original stays as a
  checkpoint) — the `-02` habit, codified for versioning.

## Rule 2 — A template is a project with no performances

Same bundle format, stored in `~/Music/Celestrian/Templates/<name>/`.
"Save as template" keeps STRUCTURE — track names, order, groups, input
assignments, mute, fx settings — and strips every PERFORMANCE fact:
audio, durations, origins, windows, and (Q, zero). Since Q is born
from the first take, **a template is pre-Q by construction** — loading
one drops you exactly at the top of the ritual: play the seed on
whichever instrument wants to start, Q is born, build.

- **A template has an id and a name, like a project.** The NAME is what
  was typed and lives in its session.json. The ID is its folder: the
  name's legal-file-name form (`createLegalFileName`), so a name is
  never used as a path. A name with nothing legal in it — or only dots
  (`.`, `..`) — is refused. `listTemplates` answers `{id, name, path}`
  and `newProjectFromTemplate` takes the id. Re-saving a name
  overwrites its template.
- **Loading a template is a fresh UNBORN session**: the seed take
  births — and names — the project.

## Rule 3 — Save is a mirror, not an event

- **Birth at the first committed take** (owner ruling): the dated
  folder is auto-created the moment a performance worth keeping
  exists. Junk sessions are a folder delete, not a lost save.
- **Continuous mirror** (owner ruling): after birth, the folder tracks
  the session. Takes are written **incrementally** — committed audio
  is immutable (no overdub), so a wav is written once and skipped
  thereafter; a Q13 lock-collapse changes the clip's duration, which
  is exactly the mismatch that triggers the one legitimate rewrite.
  session.json rewrites on each heartbeat tick (3 s, message thread),
  never while a take is in flight (transient state is not saved).
- **The mirror is flushed wherever a session is about to be replaced
  or dropped** (`ProjectManager::flush()`: birth if a take has
  committed, then mirror; a no-op while a take is in flight). The
  heartbeat is "return idle takes' storage to exact size, then flush";
  the same flush runs at the top of opening another project and of
  new-from-template, and when the app quits — so the last edits made
  between two ticks are on disk before anything replaces them.
- **A take that cannot be written fails the save.** `save` answers
  false (and logs) when any take WAV could not be written; the clip's
  files stay marked dirty, so the next mirror tries again. Only an
  incremental (mirror) save that wrote every take clears that mark — a
  save to another folder never does. session.json is still written.
- **A crash loses at most the take in flight.**
- ⌘S remains as "checkpoint now" — and an explicit ⌘S before the
  first take is intent enough to birth the project early.

## Loading replaces; it never merges

A load puts the live root into the state the bundle describes, whatever
the previous project left there:

- a root record with no rack gets the DEFAULT rack; one with no usable
  song — no step of positive length — gets NO song, and the
  song-bypass flag is reset with it;
- every node's top and re-time load, the root's included (absent =
  unset / as played), and a load clears the live root's;
- racks are prepared at the DEVICE's rate, whatever rate the bundle was
  saved at (vst3.md §3.2);
- a take whose WAV exists but cannot be opened loads EMPTY, and a LATER
  take whose WAV is missing loads silent in its slot (so `activeTake`
  and the comp keep naming the takes that were saved); the session
  still loads;
- a damaged song block loads the steps that are sound (sequencer.md
  §14);
- the undo history starts afresh, and placeholder plugins the registry
  knows are revived (vst3.md §6).

**Takes recorded at another rate are refused** (owner: refuse, or warn).
A bundle's `sampleRate` is the rate its takes were RECORDED at, and the
engine plays one sample per device sample: opened on a device at another
rate they would sound at the wrong speed, with new takes beside them at
a rate the bundle does not name. So the open is refused, nothing
changes, and the status line says which rate to set the device to
(`getProjectInfo.openRefusal`). A template and a session with no take
hold nothing at a rate and always open. Before any device has started
there is no rate to judge by, and the bundle opens. The mirror never
rewrites the recorded rate: a device switched under an open project
leaves `sampleRate` as its first take has it.

Pinned by `tests/session_io_tests.cc` and
`tests/session_negative_tests.cc`.

## The launch ritual

- **Boot EMPTY, always** (Q17). There is no seeded "Track 1", no
  default template and no "last template" remembered between launches:
  nothing is loaded at startup, and nothing on disk names a session or
  a template to load.
  `R` creates and arms the default track; every `+` is a template
  picker. Whole-session templates stay an explicit save-as / new-from
  choice in the Project menu — "Save as template" says where the
  template is then found (Project ▾ → New from template).
- **PER-TRACK RECORD, no global button**: the track's ● is THE record
  verb — the core journey is "song looping → ＋ Track → hit its ● →
  recording at the next boundary". A group's ● records all
  its empty tracks (the drum-mic case); a recording track's ● stops
  it; full tracks disable it (no overdub).
- **The tempo track is explicit**: while Q is provisional, the
  definer's rail wears a red TEMPO chip; the badge retires when a
  second take locks the island (Q belongs to the island, not a track).
- **Creation lives in the canvas**: a persistent ＋ Track row under
  the lanes. **Groups are a post-hoc GESTURE, not an upfront
  decision**: drag one track's rail onto another's —
  clip target → the two combine into a new group (undoable Combine
  edit); group target → the dragged track moves inside; nesting falls
  out (drop onto a track inside a group combines in place). Groups
  keep their internal add-track rows. The transport carries no
  creation or record buttons — it is transport + project identity.
- **Selection + the grouping verbs' inverses**: click a
  rail to select (⌘-click adds, Escape/canvas-click clears); ≥2
  selected raises a floating "Group N tracks" bar (combine at the
  first-selected's slot); dragging a selected rail carries the whole
  selection. DRAG-OUT: while dragging, the ＋ Track row becomes the
  "move to top level" target — the same physical language, inverted.
  UNGROUP: a hover control on group rails moves the children up to the
  group's slot and removes the shell. Composed verbs step through ⌘Z
  one edit at a time (single-edit undo for composites is a recorded
  follow-up).
- No onboarding copy in the product. The empty state (only reachable
  by deleting every track) is one dry line.

## Surfaces

- Transport bar: the project name IS the menu button
  ("20260719-01 ▾"); rename is an inline row in the menu.
- Templates and recents live in the Project menu.
- Bridge: `getProjectInfo`, `renameProject`, `saveProjectNow`,
  `listTemplates`, `listRecentProjects`, `newProjectFromTemplate`,
  `openProjectPath`, `saveAsTemplate`, `duplicateProject` (3-place
  contract: protocol.js ↔ bridge_dispatch.cc ↔ mock). The listings
  answer records and arrays (not JSON text); the verbs that can fail
  answer whether they applied, and the menu's status line reads that
  answer (ui.md "The answer law"). `loadSession(path)` with a path goes
  through `openProject` like every other open; with none it is the
  native chooser. One native chooser shows at a time: opening another
  closes the one still up and answers its call as cancelled.

## Deferred (recorded, not designed away)

- Orphan wav pruning (undo can resurrect deletes; disk is cheap — a
  cleanup pass on close/save later).
- Device-name-aware input fallback on cross-machine load (today:
  channel indices load as-is).
- Cross-rate load: resampling a bundle's takes to the device's rate
  instead of refusing it (the QTime storage makes it possible without a
  re-cut; not yet implemented).
- **MP3 / compressed export.** WAV bounce shipped once the sequencer
  answered "how long is the piece" — a bounce renders one EFFECTIVE
  cycle of the island root, which is the whole song when a sequence is
  active (bounce.md, Q19). Compressed formats are still open.

---

## Appendix — alternatives considered and rejected

**Boot into the last-used or Default template.** On first run the app
would BUILD a minimal Default template (one ready track, "Track 1"),
save it, and boot into it — the Ableton default-set ritual — so that
"the app never boots into an empty screen, and recording is always one
click." **Rejected 2026-08-13 by Q17 "boot empty."** The seeded track
was a stranger in the user's session; `R` creating and arming a track on
demand gives the same one-gesture start without pre-populating anything.
`ensureLaunchSession`'s seeded track went with it.

**A global record button**, with a staging model where the transport
owned the record verb. **Rejected 2026-07-19h:** it optimized the
first-run demo at the expense of the core journey, which is "song
looping → ＋ Track → hit its ● → recording at the next boundary." The
transport now carries no creation or record buttons — it is transport
plus project identity.

**Groups as an upfront decision** — choosing to make a group before
filling it. **Rejected:** groups are a post-hoc gesture (drag one rail
onto another), so structure follows the music rather than preceding it.
