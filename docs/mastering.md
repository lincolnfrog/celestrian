# Master & Release — and the Station

> Status: **Part A (Master) ruled 2026-11-18. M1 — the report and the
> Car check — is BUILT (§2b); M2–M5 are not.** Part B
> (the Station) is DEFERRED by the owner to its own design pass — he
> wants the radio, live performance and the library designed together,
> apart from mastering; its questions (Q-M14–Q-M19) are parked in §8,
> unruled. §8 records each question, the recommendation and the ruling.
>
> The brief: LANDR goes; distribution moves to a cheap distributor;
> Celestrian's job is everything before the upload. Near one-click —
> editing is the part to design away.
>
> Two parts. **Part A (Master)** is small and replaces LANDR. **Part B
> (the Station)** is the larger idea the brief ends on: Celestrian as a
> live radio engine whose output is already a release. Part B gets its
> own doc once ruled; it is here so the two are ruled together.

## 1. The reframing

LANDR's world is a pipeline: mix → export → upload → master → download.
Each arrow is a chore, and the mastering stage sees only a stereo file.

Celestrian already masters while it plays: Finish (master_bus.md) is on
the root bus, levelling, balancing, gluing and limiting, and on a group
it trims a peak on the track that causes it. A bounce with a Finish in
it already measures the whole span first and renders with Level and
Tone held (master_bus.md §5).

So **a master is not a stage. It is a render of the session with the
master bus held, plus a verdict.** What separates today's bounce from a
release file is a short list:

| Gap | Today | Needed |
|---|---|---|
| The ceiling | sample peak, −1 dBFS | true peak, −1 dBTP (already a Finish follow-up) |
| Landing on the target | Level aims at −18 LUFS in; the output is near the target | measured on the output and corrected, so the file IS at the target |
| The verdict | none | integrated loudness, true peak, loudness range, and what each service will do to the file |
| The tone target | one slope (−4.5 dB/oct) | a PROFILE (§3) |
| Compare | none | a level-matched A/B |
| The file | 32-bit float, one cycle + tail | 24-bit, the song once through + tail (Q-M10, Q-M11) |

And one thing no stereo-file masterer can do: the render has the stems.
A peak is fixed on the kick, mud on the track that makes it.

## 2. What is measured (Phase M1)

An OFFLINE analyser, the standard exactly — not Finish's live reading,
which is a running approximation made for following (master_bus.md §2):

- **Integrated loudness**, ITU-R BS.1770-4: K-weighting, 400 ms blocks
  at 75 % overlap, absolute gate −70 LUFS, relative gate −10 LU.
- **True peak**, BS.1770 Annex 2: 4× oversampled.
- **Loudness range (LRA)**, EBU Tech 3342: 3 s short-term values,
  absolute gate −70, relative gate −20 LU, 10th to 95th percentile.
- Also read: sample peak, DC offset, silence at the head and tail,
  mono-fold loss (how much level a mono speaker loses).

**The verdict says what will happen, not pass/fail on loudness.** A
streaming target is the level a service NORMALIZES to, not a rule. A
file at −11 LUFS is not wrong; it is turned down 3 dB. So the report
reads, per service: *"Spotify (−14): turned down 0.2 dB. Apple (−16):
turned down 2.2 dB."* What can actually FAIL is short: true peak over
the ceiling, clipped samples, DC, a wrong format (Q-M6).

*(The −14 / −16 figures and Spotify's −1 dBTP advice are from memory of
the services' published guidance. Confirm them when the presets are
written.)*

Pinned by: the EBU conformance signals, and agreement with an
independent meter (`ffmpeg`'s `ebur128`) on real bounces (Q-M13).

### 2a. The verdict's three tiers (ruled: Q-M6, Q-M21)

The owner's two LANDR albums are the case to catch: not balanced,
present or punchy in the car — nuance is hard to hear and the bass is
often too loud. *"I want to be warned if one of my masters isn't
great."*

- **RED — a fault.** True peak over the ceiling, clipped samples, DC, a
  wrong format. Do not upload.
- **AMBER — not great.** In plain words, each with its number:
  *bass heavier than the profile*; *presence low, it will sound dull*;
  *squashed — the limiter is working hard, the punch is gone*; *quiet
  parts will vanish under road noise*; *loses level in mono*. A balance
  warning names the TRACK that causes it when the stems say so.
- **Information.** The per-service line.

**The fix button (Q-M21).** A mix can be further off than the master's
broad EQ may correct (Q-M7: about 3 dB): bass 6 dB heavy comes out 3 dB
heavy. The warning then offers ONE move on the track that causes it —
*"Turn Bass down 3 dB"* — an ordinary fader move, visible and undoable;
then Master is pressed again. Master never changes the mix on its own
and never hides a change inside the export.

**The Car check.** A listening mode on the MONITOR path only: a car
cabin's low-end lift and road noise, so the master is heard on
headphones as it will be heard there. Never written to a file. The
report carries the car's own warning (bass over the mids after the
cabin's lift; quiet passages under the noise). The cabin curve and the
noise level are tuned by ear against the owner's own car.

**First use:** run the report over those two albums. What it says about
their low end is the calibration for these warnings.

### 2b. M1 as built (2026-11-18)

**Where it lives.**

| Piece | Home |
|---|---|
| The offline meter, the five bands, the K-weighting (shared with Finish) | `src/dsp/loudness.{h,cc}` — `LoudnessMeter`, `ToneBands` |
| The verdict, the report's shape, reading a file | `src/master_report.{h,cc}` |
| The Car check | `src/dsp/car_check.h`; run last in the device callback |
| Verbs | `getAudioReport(path)`, `getLastBounceReport()`, `chooseAudioForReport()`, `setCarCheck(on)`; state `carCheck` |
| The page | `ui/js/report_panel.js`; Project ▾ → **Loudness report…**; a bounce shows its own card; the **car** chip under the master's **fx** |
| The command line | `CelestrianHeadless --report PATH… [--json]` — files, or folders of them; no engine behind it |

**The verdict's rules.** Every number is a FIRST TUNING, to be set
against real masters by ear (`master_report.cc`).

| Tier | Finding | Rule |
|---|---|---|
| fault | a peak that clips | true peak over 0 dBTP |
| fault | clipped stretches | 3 or more samples in a row at full scale |
| fault | DC | the waveform more than 0.3 % off centre |
| fault | format | under 44.1 kHz, or under 16-bit |
| warn | over the streaming ceiling | true peak over −1 dBTP — over −2 dBTP for a master louder than −14 LUFS (Spotify's published advice) |
| warn | bass heavy / thin | the low end +3 dB over the balance / −4 dB under |
| warn | presence low / high | −3 dB / +4 dB |
| warn | squashed | the peaks under 8 dB over the loudness |
| warn | too wide for a noisy room | loudness range over 12 LU |
| warn | loses level in mono | more than 3 LU |
| warn | a silent head | over 0.5 s before the music |
| warn, the car's line | bass will dominate / detail under the road / quiet parts vanish | low end +1.5 dB / presence −2 dB / range over 9 LU — sooner than the lines above, the car being the harder room |

> **One refinement of the Q-M6 ruling, the owner's to overrule.** The
> ruling listed "true peak over the ceiling" under RED. As built, only
> a peak over FULL SCALE is red; one between the ceiling and full scale
> is amber. By the ruling's own test — it damages the sound or gets the
> file refused — a −0.5 dBTP peak does neither, and most released
> records would read "do not upload".

- **The balance** is the built-in one until profiles exist (M3): five
  bands split by 24 dB/octave crossovers at 80, 300, 2 k and 7 k Hz,
  each read against the MIDS and against a −4.5 dB/octave slope, from
  the audio that passes the loudness gates. "Bass +4" means the low end
  stands 4 dB further over the mids than a balanced mix's does.
- **The services.** Spotify's line follows its own page (read
  2026-11-18): −14 LUFS, and a quiet track lifted only while 1 dB of
  headroom is left. Apple Music's −16, YouTube's −14 and "YouTube only
  turns down" are from memory; what Apple does with a quiet track is
  not known, so its line says "may be turned up".
- **A mono file** is read as the pair it is heard as: 3 LU over a
  single-channel reading (ffmpeg's, for one).
- **Read:** WAV, AIFF, FLAC; the first two channels.

**The Car check.** The cabin leaves the lows where they are and brings
everything above 90 Hz down 8 dB — so the bass leads, nothing is pushed
toward full scale, and it plays QUIETER than the master (turn the
monitors up, as in a car). The road is a rumble under 110 Hz (about
−31 dBFS) with a wash over it (about −42 dBFS), each side its own. It
ramps in and out over 30 ms. It runs after the graph, the fades and the
master meters, so the needles keep reading the master and no bounce or
take can hold it; the monitor's label says what the speakers are
playing. Not saved, not undoable. Curve and levels are untuned.

**What pins it.**

- `tests/loudness_tests.cc`: the EBU's own signals, synthesized — Tech
  3341 cases 1–5 (the calibration and both gates, −23.0 ±0.1 LUFS),
  Tech 3342 cases 1–3 (range 10 / 5 / 20 LU ±1), Tech 3341 cases 15–18
  (true peak between the samples, −6.0 dBTP +0.2/−0.4); then DC,
  clipping, silence, the mono fold, the balance, every verdict rule,
  the Car check (off touches nothing; the bass leads; the road's level
  at two rates; never over full scale), and through the engine: heard
  and never metered, never in a bounce, a bounce leaves its report.
- Against an independent meter (`ffmpeg … -af ebur128=peak=true`), by
  hand on generated files — steady pink noise, a three-level dynamic
  piece, a hot one with peaks between the samples:

  | File | Integrated | Range | True peak |
  |---|---|---|---|
  | steady, 44.1 kHz 24-bit | −22.7 / −22.7 | 0.1 / 0.1 | −12.3 / −12.4 |
  | dynamic, 48 kHz 16-bit | −21.3 / −21.3 | 16.6 / 16.6 | −6.3 / −6.3 |
  | hot, inter-sample peaks | −5.1 / −5.1 | 0.0 / 0.0 | −4.1 / −4.1 |

  (ffmpeg / Celestrian. A four-minute file reads in about 2 s in a
  debug build.)
- `ui/js/tests/report.test.mjs`, `ui/e2e/report.spec.js` (the cards,
  the tiers, the panel, the Car button) and
  `ui/e2e_engine/report.spec.js` (the real engine answers the
  protocol's shape; the mock is held to the same key list).

**Not yet.** No threshold has been set by ear, and none against the
owner's two albums — that is the next step, and it is his to run. The
balance is generic until M3, when a warning will also name the track
and offer the fix. The Car check has not been compared with a car.

## 3. The profile — reference-free, with references as a special case

A reference track is one data point, chosen under pressure, and a full
match to it copies its accidents. A trained model (LANDR's approach, as
LANDR describes it — unverified here) needs paired before/after masters
at scale; that is not a solo project, and for one artist's catalogue it
would not beat the artist's own taste stated as numbers.

The middle is a **profile**: statistics, not a model.

- **What it holds:** per band, the share of energy a finished track has
  — a MEAN and a SPREAD; plus loudness range, crest factor and stereo
  width by band, as hints.
- **Where it comes from:**
  1. *Built in* — the slope Finish uses today. Zero setup.
  2. *Learned from a folder* — point it at ten masters you love, or at
     your own back catalogue. One offline pass with Finish's own
     analysers. This is "your sound", once, not per song.
  3. *One track* — a profile of N = 1. Reference mastering is this
     case; it needs no feature of its own.
- **How it is used:** Tone corrects toward the mean only when a band is
  OUTSIDE the spread, and never by more than its range. Inside the
  spread nothing is touched. (Finish today corrects half of any
  deviation; a profile's spread replaces that rule of thumb.)

**Matchering** (the suggested model). Its repository states **GPL-3.0**
(github.com/sergree/matchering, read 2026-11-18) and describes the
method as matching the target's RMS, frequency response, peak amplitude
and stereo width to the reference, then its own brickwall limiter. *(Its
internals — mid/side analysis of the loudest passages, a matching FIR —
are from memory, not from reading the source.)* Celestrian is
AGPL-3.0-only. My reading, not legal advice: GPLv3 code may be combined
into an AGPLv3 program (GPLv3 §13), but ported files stay GPL-3.0 and
would close off any later relicensing. The IDEA — match average spectra
and loudness, then limit — is a method, not code, and Finish already
holds most of the parts. Recommendation: port nothing (Q-M4).

## 4. The button (Phases M2–M3)

**Master** sits beside Bounce in the project menu. One press:

1. renders the song once through with every Finish measuring;
2. renders again, held; verifies the OUTPUT's loudness and true peak and
   corrects once (a limiter changes loudness, so one closed-loop pass);
3. shows the card: loudness, true peak, range; the per-service line;
   any real failure in red;
4. leaves the master bus HOLDING what it measured, so pressing play is
   the master, and **A/B** flips to the unmastered mix at the same
   loudness. What is compared is what is written.
5. **Export** writes the WAV and the report.

Controls beside the target, three (ruled, Q-M8): **Amount** (exists),
**Brightness** (a tilt of the profile, ±) and **Bass** (the low end,
±). Nothing else. A **Car** button sits beside A/B (§2a).

## 5. The release package — outside the app

Celestrian knows the audio and nothing else. Artwork size, ISRC, UPC,
credits and the explicit flag are facts about a release, not about a
session, and the distributor's form is where they live.

- **Celestrian writes:** the 24-bit WAV, the report, and a sidecar
  `release.json` (title, duration, rate, bit depth, loudness, true
  peak) into a release folder.
- **Outside:** a small checker (a script, not a feature) reads the
  folder — artwork square and big enough, sheet complete — and prints
  the fields ready to paste. Distributor specs differ: check the chosen
  one's before fixing any number in it.

## 6. Part B — the Station

What exists: the radio (sequencer.md §6, §14) — a seeded successor graph
on the root, reproducible: *"the catalog is the instrument, the seed is
the performance."* What is open in tasks.md: **Warp**, **Corpus &
radio**, bounce options, and the radio's cycle (scenarios.md, punted).

The idea, in one line: **play → crate → station → keep → release.**

1. **The station is always mastered.** Finish on the root is a
   broadcast processor. A live set, the radio and a release are one
   signal at one loudness. There is no "export, then master".
2. **Keep, don't edit.** The tape is always rolling. A *Keep* (a key, a
   pedal) says "that was good". Nothing is cut by hand.
   - *Tape* (cheap): the master bus is recorded to a rolling file; a
     Keep cuts the last few minutes out of it, already mastered.
   - *Log* (deep): every verb is journalled with its clock time. A
     radio is already a pure function of (sequence, seed, time); the
     log makes a live set one too. A Keep is then DATA, and a *Cut*
     re-renders it offline — held master, stems, any length, a new
     profile next year.
3. **The crate.** Every committed loop in every project is indexed in
   place: its Q in seconds, key and confidence, role (drums, bass,
   chords, lead, texture), loudness, brightness, density. A track
   recorded through a template already carries its role in its name.
4. **Pulling a loop into the room (Warp).** Fit is a distance: the Q
   ratio to a simple fraction, the key in semitones. A loop within the
   BUDGET (say ±8 % tempo, ±2 semitones; drums ignore key) is stretched
   and transposed to fit; one outside it is not a candidate. Proposed
   as an offline **warped take** — a new take of the slot, labelled —
   not a hidden real-time transform: a take is what it sounds like.
5. **The recombinator is a radio over slots.** Today a radio step is a
   hand-built song. A *recipe* step names roles — "drums: any; bass: in
   key; chords: in key, bright" — and the seed fills them from the
   crate. Still a pure function of the seed, so still reproducible,
   keepable, cuttable. A station has three dials: **Energy** (density
   over time), **Variety** (how often a layer changes — one layer per
   phrase, the drums held longest), **Familiarity** (loops recorded
   together before strangers).
6. **Duet.** The radio as a band: the first take sets Q, the first
   harmonic take sets the key, and the station comps underneath from
   the crate in that Q and key. What is played goes into the crate.
7. **An album is a list of keeps,** mastered against one profile with
   their relative levels kept.

## 7. Phases

**Part A — Master** (each phase ships alone)

| Phase | What | Sound changes? |
|---|---|---|
| M1 ✅ built 2026-11-18 (§2b) | The offline meter; the three-tier report card on any bounce AND on any audio file or folder (so the two LANDR albums can be read first); warnings against the built-in balance; the Car listening mode | no |
| M2 | True-peak ceiling in Finish; the Master verb (hold, verify, correct); 24-bit; the song-once span; hold + A/B on the live bus; the Brightness and Bass sliders | only with Finish on |
| M3 | Profiles: built-in, learned from a folder, one track; warnings against YOUR profile, naming the track; the fix button | Tone's target |
| M4 | Stem-aware moves: per-track mud; width by band | optional |
| M5 | The release folder and sidecar; the outside checker | no |

**Part B — Station** (DEFERRED to its own design pass and doc; the
phases below are the first sketch, not a plan)

| Phase | What | Needs |
|---|---|---|
| R1 | Tape + Keep | M2 (so the tape is a master) |
| R2 | The performance log; Cut = offline re-render with stems | the radio's cycle ruled (Q-M19) |
| R3 | The crate index | — |
| R4 | Warp as takes | a stretcher (licence checked first) |
| R5 | Recipes: radio steps filled from the crate | R3, R4 |
| R6 | Duet | R5 |

## 8. Open questions

| # | Question, as a scenario | Recommendation | Ruling |
|---|---|---|---|
| Q-M1 | Is Master its own engine, or Finish's release render? *You press Master on a session whose root Finish is on at amount 50 %.* | **Finish's render.** One processor, heard live and written to disk; no second chain to keep in step. | **As recommended** (2026-11-18). |
| Q-M2 | What does the tone aim at: a reference track per song, a profile, or the built-in slope? *Ten songs for an EP.* | **A profile**, learned once from a folder; a single track is a profile of one; the slope when nothing is chosen. | **As recommended** (2026-11-18). |
| Q-M3 | Train a model on existing masters, as LANDR is said to? | **No.** The data is the obstacle, and a profile states your taste directly. Revisit only if profiles fall short by ear. | **No model; profiles** (2026-11-18). |
| Q-M4 | Port Matchering's code (GPL-3.0), or rebuild the idea? | **Rebuild the idea.** Finish has the analysers and the limiter; nothing is ported, so no licence follows the file. | **Rebuild; port nothing** (2026-11-18). |
| Q-M5 | One master, or one per service? *A track mastered to −14 LUFS, −1 dBTP: Spotify plays it as is, Apple turns it down about 2 dB.* | **One master.** The report says what each service does to it. | **One master** (2026-11-18). |
| Q-M6 | What may FAIL a master? | Only **true peak over the ceiling, clipped samples, DC, a wrong format**. Loudness and range are information. | **Three tiers, plus a Car check** (2026-11-18; §2a). The owner: *"I want to be warned if one of my masters isn't great"* — his two LANDR albums are not balanced, present or punchy in the car, and the bass is often too loud. RED = real faults; AMBER = quality warnings; loudness per service = information; a Car listening mode. |
| Q-M7 | How finely may Tone match a profile? *The profile is 2 dB brighter at 8 kHz in a narrow band.* | **Broad bands only** (five today, perhaps ten offline), within ±3 dB. A narrow match can wreck a mix; a broad one cannot. | **Broad strokes only** (2026-11-18). |
| Q-M8 | Which controls beside the target? | **Amount and Brightness.** No third. | **Amount, Brightness and Bass** (2026-11-18): the owner chose a third slider for the low end, the thing that went wrong on his last two albums. |
| Q-M9 | What is the A in A/B? *You flip while the chorus plays.* | **The unmastered mix at the master's loudness**, live on the bus, so louder never wins. | **As recommended** (2026-11-18). |
| Q-M10 | The file: depth, rate, dither? | **24-bit at the session's rate, no rate conversion, no dither at 24.** 16-bit (with dither) only if a distributor demands it. | **24-bit at the session's rate** (2026-11-18). |
| Q-M11 | What span is a release? *A 6-step song, 96 Q long, with a reverb. Today's bounce is one cycle and its tail; a loop-only session has no ending at all.* | **The root song once through, then the tail.** A session with no song: a chosen number of cycles, with a fade. Needs the bounce's length option (tasks.md). | **As recommended** (2026-11-18). |
| Q-M12 | Release package: in the app, or outside? | **Outside.** Celestrian writes the WAV, the report and `release.json`; a script checks the rest. | **A separate small tool** (2026-11-18). |
| Q-M13 | Write the BS.1770 meter, or vendor libebur128 (licence to be checked)? | **Write it** (small; the K-weighting exists) and pin it against the EBU signals and an independent meter. | *Not put to the owner: an implementation choice with nothing to hear. Taken as recommended; say so if it should be otherwise.* |
| Q-M14 | Tape or log first? *You jam twelve minutes; minute nine is the one.* | **Tape first**: it works for any performance today. The log comes when stems or re-cuts are wanted. | *Deferred* (2026-11-18). The owner likes the Keep concept and wants "a more comprehensive design together about how the radio, live performances, library of clips, etc. works", apart from mastering. |
| Q-M15 | What does one Keep press take? *Pressed at 9:30.* | **The last four minutes ending now**, snapped to step boundaries; a second press within a minute extends it instead of making another. | *Deferred with Q-M14.* |
| Q-M16 | Warp: a live transform on the clip, or an offline warped take? *A 92 bpm bass loop pulled into a 100 bpm room.* | **A warped take**, rendered once, labelled, undoable. No stretcher on the audio thread, no hidden provenance. | *Deferred with Q-M14.* |
| Q-M17 | How far may a loop be pulled? | **±8 % tempo, ±2 semitones; drums ignore key; Q ratios of ½, 1, 2 only** to start. Outside the budget it is not offered. | *Deferred with Q-M14.* |
| Q-M18 | Where do key and role come from? *A loop the detector calls "A minor, 55 % sure".* | **Role from the template or track name, detection as fallback; key detected with a confidence, correctable by hand; low confidence keeps a loop out of keyed slots.** | *Deferred with Q-M14.* |
| Q-M19 | The radio's cycle (punted in scenarios.md): a radio has no period, so where does the clock wrap, and what does "bounce a radio" span? | **No wrap; the cursor runs on.** A radio render is (sequence, seed, length). Must be ruled before R2 or R5. | *Deferred with Q-M14.* |
| Q-M20 | The order. | **M1 → M2** (LANDR is replaced), then **R1** (Tape + Keep), then **M3** (profiles), then the crate. | **M1 → M2 → M3** (2026-11-18): the report with its warnings and the Car check first, on any audio file; then the Master button; then profiles and the fix button. The Station is out of this order (deferred). |
| Q-M21 | Raised by the Q-M6 ruling. *Your mix has bass 6 dB heavier than your profile; the master's broad EQ may take off about 3 dB; the stems show the Bass track is the cause.* Warn only, offer a fix, or fix it inside the export? | **Warn and offer a fix**: one visible, undoable fader move on the track that causes it, then Master again. | **As recommended** (2026-11-18; §2a). |
