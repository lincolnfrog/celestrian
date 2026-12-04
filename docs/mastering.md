# Master & Release — and the Station

> Status: **Part A (Master) ruled 2026-11-18. M1 — the report and the
> Car check — is BUILT (§2b); M2–M5 are not.** Part B
> (the Station) has its own doc, **station.md**, ruled with the owner
> on 2026-11-18 and 2026-11-19; the questions parked here
> (Q-M14–Q-M19) are answered there. §8 records each question, the
> recommendation and the ruling.
>
> The brief: LANDR goes; distribution moves to a cheap distributor;
> Celestrian's job is everything before the upload. Near one-click —
> editing is the part to design away.
>
> Two parts. **Part A (Master)** is small and replaces LANDR. **Part B
> (the Station)** is the larger idea the brief ends on: Celestrian as a
> live radio engine. It lives in station.md; §6 says what Master must
> take from it.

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
| The tone target | the reference's range, built in (§2a, Q-M24; one slope, −4.5 dB/oct, until 2026-11-19) | a PROFILE of the owner's choosing (§3) |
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
turned down 2.2 dB."* What can actually FAIL is short: clipped samples,
DC, a wrong format (Q-M6, revised 2026-11-19).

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

- **RED — a fault.** Clipped samples, DC, a wrong format. Do not
  upload. (A true peak over full scale was red as first built; see the
  reference, below.)
- **AMBER — not great.** In plain words, each with its number:
  *bass heavier than the profile*; *presence low, it will sound dull*;
  *squashed — the limiter is working hard, the punch is gone*; *quiet
  parts will vanish under road noise*; *loses level in mono*; *a true
  peak over full scale, or over the streaming ceiling*. A balance
  warning names the TRACK that causes it when the stems say so.
- **Information.** The per-service line.

**The reference (ruled 2026-11-19, Q-M22).** *"We should consider Random
Access Memories the gold standard for all Celestrian music."* The house
balance — what the report judges against, and what Finish's Tone steers
toward — is that album's:

- per band, the MEDIAN of its 13 songs is the centre;
- the RANGE its songs span is what counts as fine. A band warns only
  when it lies OUTSIDE that range, and says by how far: *"Bass (80-300
  Hz) is 2.5 dB over the reference's heaviest song."*
- a loudness range warns when it is wider than the reference's widest
  song.

So no song of the reference warns for its balance or its range. It does
warn for its peaks — they run to +0.4 dBTP on 12 of 13 songs, with no
clipped sample — which is why a peak over full scale is amber and not
red. This is §3's built-in profile, learned from an album instead of
guessed; a profile of the owner's choosing (M3) will stand in its place.
One album is one taste: its top octave comes largely from a live kit's
cymbals, and a looped set without them should not chase that number.

**No band is the yardstick (Q-M23, 2026-11-19).** A song's tonal balance
is a SHAPE, and what it is measured against decides what the report
says:

- *Against the mids* (as first built). A song with scooped mids then
  reads as too much of everything else. The reference's opener, *Give
  Life Back to Music*, has the album's lowest mids, and so set the upper
  limit of all four other bands: one fact, counted four times. On the
  owner's songs 04 and 07 (scooped the same way) the bass read 5.5 and
  4.3 dB over the reference's heaviest.
- *Against the song's loudness* (the first remedy proposed). About 70 %
  of the reference's K-weighted loudness sits under 300 Hz, so loudness
  is the bass by another name: too much bass would read as too little
  of everything else. The mirror image of the first fault.
- *Against the song's own middle* (as built). Each band is set against
  where the reference's median song has it, and the song's overall
  offset is taken out as the average of those five figures WITH THE
  HIGHEST AND THE LOWEST LEFT OUT. One odd band then reads as itself and
  moves no other: mids scooped 6 dB read −6 in the mids and 0 elsewhere.
  Two odd bands still lean on the rest (a low end pushed 6 dB in both
  its bands reads +4 there and −2 elsewhere).

So the mids are a band like the others, and warn like them. Read this
way, eight different songs set the reference's ten limits; the opener
sets one (the lowest mids). Songs 04 and 07 read bass 3.5 and 1.9 dB
over the reference's heaviest, with mids low but inside its range.

A band counts as THERE when it lies within 18 dB of the strongest (each
against the reference). Fewer than three there is no mix — a test tone,
a rumble, a kick on its own — and nothing is said of its balance.

**One reading, for the report and for Finish (Q-M24, 2026-11-20).**
*"It makes sense to unify Finish and our new concept of mastering."*
Finish's Tone (master_bus.md §2) reads the mix through the same two
functions as the report (`ToneBands::balanceOf`, `outsideDb`), and
**corrects what the report would warn about**: a band outside the range
the reference's songs span, by how far it is outside, up to its own
range (±3 dB × Amount). Inside the range it touches nothing.

- *Doin' it Right*, the reference's lightest in the bass (7.4 dB under
  its median song): until this ruling Tone gave it 1.5 dB more bass at
  the default Amount, and moved all 13 of the reference's songs. Now it
  moves none of them.
- The owner's *I Am Thought* (bass 3.5 dB over the reference's
  heaviest, deep bass 0.6 over): Tone takes 1.5 dB off the bass and
  0.6 off the deep bass at the default Amount, 3.0 and 0.6 at full.
  What is left of the bass (about 2 dB over at the default, about 0.5
  at full, if the filters do exactly what is asked of them) is what the
  fix button, below, is for.
- Tone stops at the EDGE of the range, not at the median: the gain is
  continuous as a band crosses the edge, and the edge is still
  something the reference does.

(Those figures are computed from the report's readings of the files;
nothing was rendered through Finish, and nobody has heard it.)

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

**First use (2026-11-18 and 19).** The report was run over the owner's
second album (ten LANDR masters he is "medium happy" with) and over the
reference. The first tunings failed the reference — red on 12 of its 13
songs (the peaks), "presence low" on 8, the car's line on all 13 — and
the ruling above is the correction. Against the reference at equal
loudness (medians −10.6 and −10.9 LUFS; peak-to-loudness 10.3 and
11.3 dB, so LANDR's loudness and limiting are not what differs), the
owner's album has about 2 dB more in the 125 Hz octave and 3 to 5 dB
less from 1 kHz to 8 kHz (octave bands by `ffmpeg`, which agrees with
the report's bands on how songs differ: correlation 0.97 to 1.00).
"At equal loudness" leans on the bass (Q-M23): the same tilt, read with
no band as the yardstick, is the album's median song at deep bass +1.7,
bass +3.3, mids +0.6, presence −1.8, top end −5.2 dB against the
reference's. As the report now reads it: bass over the reference's
heaviest song on 8 of the 10, deep bass on 5, the top end under its
darkest on 7, the mids over its fullest on 2.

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

**The verdict's rules** (`master_report.{h,cc}`). The balance and the
loudness range are the REFERENCE's (§2a, re-centred 2026-11-19); the
other numbers are first tunings.

| Tier | Finding | Rule |
|---|---|---|
| fault | clipped stretches | 3 or more samples in a row at full scale |
| fault | DC | the waveform more than 0.3 % off centre |
| fault | format | under 44.1 kHz, or under 16-bit |
| warn | a peak over full scale | true peak over 0 dBTP (the reference runs to +0.4) |
| warn | over the streaming ceiling | true peak over −1 dBTP — over −2 dBTP for a master louder than −14 LUFS (Spotify's published advice) |
| warn | a band outside the reference's range | deep bass (under 80 Hz) outside −1.8…+1.5 dB; bass (80–300 Hz) outside −7.4…+1.5; midrange (300 Hz–2 kHz) outside −2.9…+3.5; presence (2–7 kHz) outside −5.2…+2.3; top end (over 7 kHz) outside −4.2…+3.0 — the song's shape against the reference's median song, no band the yardstick (`kReferenceRange`, §2a) |
| warn | squashed | the peaks under 8 dB over the loudness |
| warn | too wide for a noisy room | loudness range over 13.9 LU, the reference's widest song |
| warn | loses level in mono | more than 3 LU |
| warn | a silent head | over 0.5 s before the music |
| warn, the car's line | the deep bass will boom (else: the bass will dominate) / detail under the road / quiet parts vanish | deep bass over its range (else bass over its range) / presence under its range / range over 13.9 LU |

> **Q-M6 revised (2026-11-19).** As first built, a true peak over full
> scale was RED and the car's line warned sooner than the others (low
> end +1.5 dB, presence −2 dB, range over 9 LU). Read against the
> reference, that marked 12 of its 13 songs "do not upload" and put the
> car's line on all 13. Now a peak over full scale is amber, and the
> car's line speaks only when a finding it cares about does. How much
> SOONER a car should warn waits on the owner's own car.

- **The balance** is the reference's (§2a) until a profile is chosen
  (M3): five bands split by 24 dB/octave crossovers at 80, 300, 2 k and
  7 k Hz, read from the audio that passes the loudness gates, as a
  SHAPE with no band the yardstick (§2a, Q-M23). Each band's share of
  the power is set against the reference's
  (`ToneBands::kReferenceShapeDb`: sub +6.9, low +6.4, mid +3.7,
  presence −6.3, air −10.8 dB, fitted so each band's median over the 13
  songs reads 0), then the average of those five figures less the
  highest and the lowest is taken out (`ToneBands::balanceOf`). "Bass
  +4" means the song has 4 dB more bass, for its own middle, than the
  reference's median song. The summed low end (`lowEnd`) is gone from
  the report: nothing read it.
- **Finish's Tone** reads a mix through the same functions and corrects
  what lies outside the same range (`ToneBands::kReferenceRange`,
  `outsideDb`; §2a, Q-M24). The reference is stated once, in
  `ToneBands`; the slope, `kReferenceDb` and the mids-anchored view are
  gone.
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

**Not yet.** The balance and the range are set from ONE album, the
reference; squashed, mono and the silent head are still first tunings,
and nothing has been set by ear. A warning does not yet name the track
or offer the fix (M3). The Car check has not been compared with a car.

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
  1. *Built in* — the reference's balance (§2a; a plain −4.5 dB/octave
     slope until 2026-11-19). Zero setup.
  2. *Learned from a folder* — point it at ten masters you love, or at
     your own back catalogue. One offline pass with Finish's own
     analysers. This is "your sound", once, not per song.
  3. *One track* — a profile of N = 1. Reference mastering is this
     case; it needs no feature of its own.
- **How it is used:** Tone corrects toward the mean only when a band is
  OUTSIDE the spread, and never by more than its range. Inside the
  spread nothing is touched. (Built for the built-in profile on
  2026-11-20, Q-M24: what lies outside is taken off, so a corrected
  band lands on the edge of the spread, not on the mean. Until then
  Finish corrected half of any deviation.)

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

**Moved to [station.md](station.md)**, designed and ruled with the
owner on 2026-11-18 and 2026-11-19. The first sketch that stood here
(a tape and a Keep press, a performance log, recipe steps, three
dials, duet) did not survive the rulings; station.md §14 records what
was dropped and why.

What Part A must take from it:

- **Capture is the sequencer's Record mode** (station.md §3):
  performing writes the song. Master renders that song once through,
  then the tail (Q-M11) — unchanged.
- **A song is an island, inside a project that holds several**
  (station.md §4). Master's unit is the song, not the project.
- **Nothing may silence the output** (the on-air principle,
  station.md §1): the owner pictures himself playing live at all
  times. Today's bounce detaches the device callback (bounce.md
  Caveats), so the Master render (M2) belongs in a second engine —
  the worker of station.md §5.3 is one.
- **Each song keeps its own Finish** (station.md Q-S24, §4.8): while
  two songs overlap neither moves the other, and the bus above them
  carries only a safety limiter. What is heard on air for a song is
  what its master sounds like; there is no processor for the stream.
- **A song that handed over ends with its bed fading alone, and the
  next starts clean** (station.md Q-S25, §4.8). The fade is a last
  step of the song, so "once through, then the tail" (Q-M11) writes
  it with no new span rule.
- **Still open:** an album mastered with its songs' relative levels
  kept (station.md §12).

## 7. Phases

**Part A — Master** (each phase ships alone)

| Phase | What | Sound changes? |
|---|---|---|
| M1 ✅ built 2026-11-18 (§2b) | The offline meter; the three-tier report card on any bounce AND on any audio file or folder (so the two LANDR albums can be read first); warnings against the built-in balance — the reference's since 2026-11-19 (§2a); Finish's Tone on the same reading and the same range since 2026-11-20 (Q-M24); the Car listening mode | Finish's Tone: it corrects only outside the reference's range |
| M2 | True-peak ceiling in Finish; the Master verb (hold, verify, correct); 24-bit; the song-once span; hold + A/B on the live bus; the Brightness and Bass sliders | only with Finish on |
| M3 | Profiles: built-in, learned from a folder, one track; warnings against YOUR profile, naming the track; the fix button | Tone's target |
| M4 | Stem-aware moves: per-track mud; width by band | optional |
| M5 | The release folder and sidecar; the outside checker | no |

**Part B — Station:** station.md §11 (Record → islands → Fill → the
station → the server). It meets Part A at "Master renders a song".

## 8. Open questions

| # | Question, as a scenario | Recommendation | Ruling |
|---|---|---|---|
| Q-M1 | Is Master its own engine, or Finish's release render? *You press Master on a session whose root Finish is on at amount 50 %.* | **Finish's render.** One processor, heard live and written to disk; no second chain to keep in step. | **As recommended** (2026-11-18). |
| Q-M2 | What does the tone aim at: a reference track per song, a profile, or the built-in slope? *Ten songs for an EP.* | **A profile**, learned once from a folder; a single track is a profile of one; the slope when nothing is chosen. | **As recommended** (2026-11-18). When nothing is chosen it is the reference, not the slope (Q-M22, 2026-11-19). |
| Q-M3 | Train a model on existing masters, as LANDR is said to? | **No.** The data is the obstacle, and a profile states your taste directly. Revisit only if profiles fall short by ear. | **No model; profiles** (2026-11-18). |
| Q-M4 | Port Matchering's code (GPL-3.0), or rebuild the idea? | **Rebuild the idea.** Finish has the analysers and the limiter; nothing is ported, so no licence follows the file. | **Rebuild; port nothing** (2026-11-18). |
| Q-M5 | One master, or one per service? *A track mastered to −14 LUFS, −1 dBTP: Spotify plays it as is, Apple turns it down about 2 dB.* | **One master.** The report says what each service does to it. | **One master** (2026-11-18). |
| Q-M6 | What may FAIL a master? | Only **true peak over the ceiling, clipped samples, DC, a wrong format**. Loudness and range are information. | **Three tiers, plus a Car check** (2026-11-18; §2a). The owner: *"I want to be warned if one of my masters isn't great"* — his two LANDR albums are not balanced, present or punchy in the car, and the bass is often too loud. RED = real faults; AMBER = quality warnings; loudness per service = information; a Car listening mode. **Revised 2026-11-19 (Q-M22):** a true peak over full scale is AMBER — the reference's own peaks run to +0.4 dBTP — so RED is clipped samples, DC and a wrong format. |
| Q-M7 | How finely may Tone match a profile? *The profile is 2 dB brighter at 8 kHz in a narrow band.* | **Broad bands only** (five today, perhaps ten offline), within ±3 dB. A narrow match can wreck a mix; a broad one cannot. | **Broad strokes only** (2026-11-18). |
| Q-M8 | Which controls beside the target? | **Amount and Brightness.** No third. | **Amount, Brightness and Bass** (2026-11-18): the owner chose a third slider for the low end, the thing that went wrong on his last two albums. |
| Q-M9 | What is the A in A/B? *You flip while the chorus plays.* | **The unmastered mix at the master's loudness**, live on the bus, so louder never wins. | **As recommended** (2026-11-18). |
| Q-M10 | The file: depth, rate, dither? | **24-bit at the session's rate, no rate conversion, no dither at 24.** 16-bit (with dither) only if a distributor demands it. | **24-bit at the session's rate** (2026-11-18). |
| Q-M11 | What span is a release? *A 6-step song, 96 Q long, with a reverb. Today's bounce is one cycle and its tail; a loop-only session has no ending at all.* | **The root song once through, then the tail.** A session with no song: a chosen number of cycles, with a fade. Needs the bounce's length option (tasks.md). | **As recommended** (2026-11-18). |
| Q-M12 | Release package: in the app, or outside? | **Outside.** Celestrian writes the WAV, the report and `release.json`; a script checks the rest. | **A separate small tool** (2026-11-18). |
| Q-M13 | Write the BS.1770 meter, or vendor libebur128 (licence to be checked)? | **Write it** (small; the K-weighting exists) and pin it against the EBU signals and an independent meter. | *Not put to the owner: an implementation choice with nothing to hear. Taken as recommended; say so if it should be otherwise.* |
| Q-M14 | *Moved to station.md.* Tape or log first? | — | *Deferred* (2026-11-18): the owner wanted "a more comprehensive design together about how the radio, live performances, library of clips, etc. works", apart from mastering. **Answered by station.md Q-S1**: neither — capture is the sequencer's Record mode. |
| Q-M15 | *Moved to station.md.* What does one Keep press take? | — | **station.md Q-S7** (2026-11-18): there is no Keep press; a song is an island. |
| Q-M16 | *Moved to station.md.* Warp: a live transform, or a warped take? | — | **station.md Q-S13** (2026-11-19): a pulled loop is saved once as an ordinary loop. |
| Q-M17 | *Moved to station.md.* How far may a loop be pulled? | — | **station.md Q-S13** (2026-11-19): mostly within 8 % and 2 semitones, rarely out to 15 % and 4, never beyond. |
| Q-M18 | *Moved to station.md.* Where do key and role come from? | — | **station.md Q-S11** (2026-11-19) and its §5.4–§5.6: measured, never tagged in a form, weeded by ear. |
| Q-M19 | *Moved to station.md.* The radio's cycle, and what "bounce a radio" spans. | — | **station.md Q-S18** (2026-11-19): the frame is the section that is playing; the 256-visit run repeats as built; Record writes down what a radio plays, and Master renders that. |
| Q-M20 | The order. | **M1 → M2** (LANDR is replaced), then **R1** (Tape + Keep), then **M3** (profiles), then the crate. | **M1 → M2 → M3** (2026-11-18): the report with its warnings and the Car check first, on any audio file; then the Master button; then profiles and the fix button. The Station is out of this order (deferred). |
| Q-M21 | Raised by the Q-M6 ruling. *Your mix has bass 6 dB heavier than your profile; the master's broad EQ may take off about 3 dB; the stems show the Bass track is the cause.* Warn only, offer a fix, or fix it inside the export? | **Warn and offer a fix**: one visible, undoable fader move on the track that causes it, then Master again. | **As recommended** (2026-11-18; §2a). |
| Q-M22 | Raised by the first readings (§2a). *The first tunings mark 12 of Random Access Memories' 13 songs "do not upload" for peaks 0.1 to 0.4 dB over full scale, and 8 of them "presence low".* What is the house balance, and what counts as outside it? | **Re-centre the report on the reference**: its median per band is the balance; the range its own songs span is what is fine; a peak over full scale becomes amber; the car's line stops firing on everything. | ***"We should consider Random Access Memories the gold standard for all Celestrian music. Go ahead and re-center"*** (2026-11-19). Taken for the report AND for Finish's Tone, which shares the balance (master_bus.md §2) — heard by no one yet. |
| Q-M23 | Raised by the owner: *"Should we consider excluding Give Life Back to Music if it's an outlier?"* It is an outlier in deep bass alone, yet set the upper limit of all four bands, because every band was read against the MIDS and its mids are the album's lowest. Drop the song, or change the yardstick? | **Keep all 13 songs; read each band against the song's loudness and judge the mids too.** | ***"Yes, re-anchor"*** (2026-11-19). **Built differently from the recommendation, the owner's to overrule:** measured before building, loudness turned out to be about 70 % bass, which would have mirrored the fault. Built with NO band as the yardstick — each band against the reference, the song's overall offset out as the average of the five less the highest and the lowest (§2a). The mids are judged. |
| Q-M24 | Raised by the owner. After Q-M23 the report and Finish's Tone read the reference two ways, and Tone corrected half of ANY deviation from its median. *You run "Doin' it Right" — the reference's own song, its bass 7.4 dB under the median song's — through Finish at the default Amount: Tone gives it 1.5 dB more bass, and it moves all 13 of the reference's songs. Your own "Underberg", bass and deep bass both over the reference's heaviest: Tone cuts them 0.5 dB and lifts the mids, presence and top end 1.5 dB each.* Should Finish read and correct as the report reads and warns? | **One reading, and Tone corrects only what the report warns about**: a band outside the range the reference's songs span, by how far it is outside, up to ±3 dB × Amount; inside the range nothing is touched (§3's rule for a profile, applied to the built-in one). | ***"I think we should also update Finish - it makes sense to unify Finish and our new concept of 'mastering' right?"*** (2026-11-20). Built as recommended (§2a, master_bus.md §2). **Not put to the owner, his to overrule:** Tone stops at the EDGE of the range, not at the median — so a corrected mix can still sit at the heavy end of what the reference does. Unheard. |
