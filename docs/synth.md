# Celestrian Synth — Built-In Tactile Synthesizer & Q-Arpeggiator

> Status: **phases 1–4 built (2026-12-30): the synth plays, records, saves, has
> its panel, and answers to the keyboard's knobs, faders and pads. Phase 5
> (watched recipe files, groove context) is still design.** §12 is what was
> built and where it departs from the sections before it; where the two
> differ, §12 and the code are right.
> Target aesthetic: **warm / analog / funk / lo-fi** (instrumental trip-hop).
> Primary physical controller: **Arturia KeyLab 88 MKII** (88 weighted keys,
> 9 rotary encoders, 9 faders, 16 pads, pitch/mod wheels, aftertouch, sustain).
> Index: `docs/README.md`.

This document specifies Celestrian's built-in MIDI synthesizer and Q-locked
arpeggiator. It sits inside the existing `dsp::FxChain` instrument-slot
machinery (`docs/vst3.md §8`), obeys the audio-thread contract
(`docs/performance.md §1`) and timing invariants (`docs/design_language.md`),
and keeps its pure DSP core cleanly isolated under `src/dsp/synth/` so it can
be extracted later into a standalone VST3/AU plugin if desired.

**Contents**

1. [Product thesis & goals](#1-product-thesis--goals)
2. [Architecture & extraction boundary](#2-architecture--extraction-boundary)
3. [The two-layer parameter model (Deep Recipe + 8 Human Macros)](#3-the-two-layer-parameter-model)
4. [Sound engine DSP (warm / analog / lo-fi voice)](#4-sound-engine-dsp)
5. [The 8 Trip-Hop Materials & bounded Mutate](#5-the-8-trip-hop-materials--bounded-mutate)
6. [The Q-based arpeggiator](#6-the-q-based-arpeggiator)
7. [Arturia KeyLab 88 MKII mapping & MIDI learn](#7-arturia-keylab-88-mkii-mapping--midi-learn)
8. [External LLM recipe workflow (file-IO + groove context)](#8-external-llm-recipe-workflow)
9. [Celestrian integration (slot, clock, persistence, bridge, UI)](#9-celestrian-integration)
10. [Phased implementation & verification plan](#10-phased-implementation--verification-plan)
11. [Open rulings & design decisions](#11-open-rulings--design-decisions)
12. [As built (phases 1–4)](#12-as-built-phases-14)

---

## 1. Product thesis & goals

Software synths routinely fail musicians at two opposite extremes:

- **The Engineer's Synth** exposes 150+ low-level synthesis controls
  (oscillator matrices, filter slopes, envelope curves). A performer grooving
  over a drum loop cannot steer it quickly toward what is in their head.
- **The Preset Swamp** offers 10,000 over-produced showroom patches drowned
  in reverb, gimmicky arps, and stereo wideners. Most turn a real groove to
  mud; the usable few feel hyper-specific and borrowed; auditioning hundreds
  kills creative momentum.

**Design thesis:** Build a **tactile, hardware-style instrument** modeled on
why small knob-per-function synths (Juno-106, Minilogue, Rhodes, OP-1) work:
**constrained musical sweet spots + coupled performance macros mapped to
physical knobs + a groove-locked arpeggiator** — then put an **external LLM
recipe interface** underneath it so an agent (Claude Code, Gemini CLI,
Antigravity, local models) can compile brand-new custom instruments and
variation banks into the exact same 8-knob hardware surface on the fly.

**Goals:**
- **10-second sound shaping:** Drop in one of 8 dry, mix-ready Trip-Hop
  *Materials*, play over a drum loop, twist 2–3 physical KeyLab knobs, and
  own the sound immediately.
- **No-garbage guardrails:** Every macro moves coupled DSP parameters along
  curated curves; output loudness is auto-normalized; velocity drives timbre
  and dynamics like an acoustic instrument; dry-by-default (Celestrian's
  downstream EQ / Comp / Echo / Reverb chain handles space).
- **Q-native arpeggiator:** Subdivisions of Celestrian's exact island Quantum
  `Q` (in samples), phase-locked to the island clock (`I8`), with MPC swing,
  Euclidean groove density, Latch, and deterministic Q-looping Turing random.
- **Zero-API-key LLM workflow:** External CLI agents edit a live-watched
  `*.recipe.json` (or call the bridge) to swap deep DSP parameters *and*
  redefine what the 8 KeyLab knobs control, hot-reloaded lock-free while
  holding notes.
- **Clean extraction boundary:** Everything under `src/dsp/synth/` has zero
  dependency on `AudioNode`, `AudioEngine`, `session_io`, or the WebView UI.

**Non-goals (v1):**
- Sample playback / multisample libraries (warmth comes from 2-op FM tines,
  PolyBLEP analog waves, filtered texture noise, ZDF filtering, tape drift,
  and BBD chorus).
- In-app LLM API key management or chat pane (external CLI tools + watched
  JSON files are strictly better and vendor-agnostic).
- Per-parameter DAW automation lanes (consistent with `docs/vst3.md §1`).

---

## 2. Architecture & extraction boundary

```text
src/dsp/synth/                    ← PURE DSP CORE (extractable; JUCE audio_basics + STL only)
├── clock_context.h               ← POD BlockClock { sample_rate, quantum, island_pos, island_zero, is_playing }
├── synth_recipe.h                ← POD SynthRecipe (~42 deep params + 8 MacroDef + arp defaults + variation bank)
├── recipe_compiler.h / .cc       ← JSON ↔ SynthRecipe parser/serializer, strict clamping, validation report
├── materials.h / .cc             ← The 8 built-in Trip-Hop Materials + bounded Mutate()
├── synth_voice.h / .cc           ← Single voice: PolyBLEP Osc A + Sub + Osc B/FM + Texture + ZDF Filter + 2 Envs + Drift
├── synth_fx.h / .cc              ← Post-voice stereo character bus: Tape Drive, Lo-Fi Bandwidth, BBD Chorus, Safety Limiter
├── q_arp.h / .cc                 ← Deterministic Q-locked arpeggiator + Euclidean density + Turing random + Latch
├── cc_map.h / .cc                ← KeyLab 88 MKII default CC map, relative/absolute encoders, soft takeover, MIDI Learn
└── synth_engine.h / .cc          ← Top-level 12-voice poly / mono-legato engine: MIDI + BlockClock → stereo float buffers

src/dsp/synth_slot.h / .cc        ← THIN CELESTRIAN ADAPTER (SynthSlot : public FxSlot)
├── owns SynthEngine + atomic D4 pointer to active RecipeBank + 16-slot recipe history ring
├── implements FxSlot (typeId="synth", isInstrument=true, wantsStereo=true, isSelfGenerating)
└── message-thread recipe watch/reload hook + groove_context.json writer
```

**Audio-thread law (`docs/performance.md §1`):**
- `SynthEngine::process(float* l, float* r, int n, const juce::MidiBuffer& midi, const BlockClock& clock)` performs **zero heap allocations, zero locks, zero I/O, zero logging**.
- Every macro and deep parameter passes through `dsp::Smoothed` (`src/dsp/effects.h`) — recipe swaps and CC moves glide over ~20–25 ms with zero clicks.
- Recipe swaps from the UI, Mutate, Pads, or the file watcher go through a lock-free triple buffer (`recipe_mailbox.h`): a recipe is a flat POD, so it is copied, and nothing is retired.

---

## 3. The two-layer parameter model

### 3.1 Deep layer (`SynthRecipe`)

All synthesis detail lives in one flat, self-contained POD struct (~42 fields)
representing one sound, plus 8 `MacroDef` definitions. Every field has hard
physical/musical clamps enforced by `RecipeCompiler` so neither hand edits
nor LLM output can ever produce NaN, DC offset, runaway feedback, or
ear-splitting gain jumps.

### 3.2 Surface layer (8 Performance Macros)

The user and the KeyLab's 8 rotary encoders only ever touch **8 normalized
macros** `m0..m7 ∈ [0.0, 1.0]` (plus the Q-Arp performance controls).

Each macro `MacroDef` defines:
```cpp
struct MacroTarget {
  DeepParamId param = DeepParamId::None;
  float delta_lo = 0.0f;  // offset at macro = 0.0 (relative to recipe base)
  float delta_hi = 0.0f;  // offset at macro = 1.0 (relative to recipe base)
  CurveKind curve = CurveKind::Linear;  // Linear, Exp, BipolarCenter (0 at 0.5)
};

struct MacroDef {
  char label[16];            // e.g. "tone", "snap", "bark", "wobble"
  float default_value = 0.5f;
  uint8_t target_count = 0;  // 0..4 coupled targets
  MacroTarget targets[4];
};
```

At block start (or per chunk of 16 samples on the audio thread), the effective
value of every deep parameter `p` is:
```text
effective[p] = clamp(recipe.base[p] + Σ_{k=0..7} evalTarget(macro[k], target_k_p),
                     paramMin(p), paramMax(p))
```
This is what makes the synth simultaneously dead simple for a human and
wildly expressive for an LLM:
- Built-in Materials use the **universal 8 macro roles** below so muscle memory
  transfers across every Material.
- An LLM recipe can keep those roles **or** invent bespoke macro labels and
  multi-parameter curves tailored to a specific sound (e.g., `"bark"`,
  `"cassette"`, `"hollow"`, `"sub-growl"`), which immediately update the UI
  dial labels while staying mapped to the same 8 physical KeyLab knobs.

### 3.3 The 8 universal macro roles (built-in default)

| Macro | KeyLab | Musical role | Typical coupled deep targets |
|---|---|---|---|
| **0 · Tone** | Knob 1 | Dark & muffled ↔ open & airy | `filter_cutoff` (log), `filter_keytrack`, `lofi_bandwidth` |
| **1 · Snap** | Knob 2 | Slow pad bloom (0.0) ↔ playable keys (0.5) ↔ funky pluck/stab (1.0) | `amp_attack`, `mod_env_to_cutoff`, `mod_env_decay`, `fm_env_decay` |
| **2 · Tail** | Knob 3 | Staccato damped ↔ lush sustained | `amp_decay`, `amp_sustain`, `amp_release`, `mod_env_release` |
| **3 · Weight** | Knob 4 | Light/cut ↔ chesty sub presence | `sub_level`, `hpf_hz` (inverse), `drive_warmth` |
| **4 · Grit** | Knob 5 | Clean ↔ saturated tape/tube bite | `pre_filter_drive`, `tape_drive`, `lofi_crush` (auto gain-staged) |
| **5 · Alive** | Knob 6 | Tight & steady ↔ worn physical instrument | `voice_slop`, `pitch_drift`, `tape_wow`, `stereo_spread`, `vel_to_cutoff` |
| **6 · Char** | Knob 7 | Core timbre morph (per-Material signature) | `osc_a_shape`, `osc_b_mix`, `fm_depth`, `chorus_mix` |
| **7 · Motion** | Knob 8 | Still ↔ Q-locked rhythmic movement | `lfo1_depth` (tremolo / auto-pan / filter wobble / PWM / vibrato) |

---

## 4. Sound engine DSP

Designed specifically for **warm, organic, mix-ready instrumental trip-hop**
(Rhodes/Wurlitzer electric pianos, rubbery SH-101/Moog basses, Juno/Prophet
chords, dusty Mellotron/tape pads, damped wood plucks, cinematic noir brass).

### 4.1 Polyphony & playability

- **12 voices** (`kMaxVoices = 12`) in poly mode (headroom for sustained
  88-key chords with pedal); **1 voice with legato portamento (`glide_ms`)**
  in mono mode (ideal for rubber bass and leads).
- **Voice stealing:** Prefer already-releasing voices, then quietest active
  voice, with a 4 ms fast fade-out ramp so stealing never clicks.
- **Expression (tuned for weighted 88 keys):**
  - **Velocity** drives amp level (`vel_to_amp`), filter brightness
    (`vel_to_cutoff`, default > 0 on keys/plucks), and FM tine bite
    (`vel_to_fm`) so playing soft stays warm and digging in barks naturally.
  - **Sustain pedal (CC 64)** holds voices until pedal up and integrates
    cleanly with the Q-arp.
  - **Pitch Bend** (±2 semitones default, recipe-configurable up to ±12).
  - **Channel Aftertouch** and **Mod Wheel (CC 1)** route to configurable
    recipe targets (default: `aftertouch → filter_cutoff + lfo1_depth`,
    `mod_wheel → lfo1_depth / vibrato`).

### 4.2 Per-voice signal flow

```text
Osc A (PolyBLEP Sine↔Tri↔Saw↔Pulse + PWM) ──┐
Sub Osc (−1 or −2 oct, Sine/Tri/Sq blend) ──┼──► Pre-Filter Drive ──► ZDF Filter ──► HPF Trim ──► Amp Env ──► Pan/Spread
Osc B (Analog Detune/Interval OR 2-Op FM) ──┤        (tanh)          (LP24/LP12/     (12 dB)      (ADSR)     (per-voice)
Texture Noise (Vinyl / Pink / Key Chiff)  ──┘                         BP12 + bass     comp)
```

1. **Oscillator A:** Band-limited **PolyBLEP** continuous-morph waveform
   (`0.0` Sine → `0.33` Triangle → `0.66` Saw → `1.0` Pulse with `pw ∈ [0.1, 0.9]`).
2. **Sub-Oscillator:** Phase-locked to Osc A at `−12` or `−24` semitones;
   morphs clean sine → warm triangle → hollow square (`sub_shape`, `sub_level`).
3. **Oscillator B (dual mode):**
   - **Analog mode:** PolyBLEP wave with `osc_b_semi` (`−24..+24`, common: `0`,
     `+7` fifth, `+12` octave), `osc_b_detune_cents` (`−35..+35`), and `osc_b_shape`.
   - **2-Op FM / Tine mode:** Clean phase-modulated sine at harmonic/bell
     ratios (`fm_ratio ∈ {0.5, 1, 2, 3, 4, 5, 7, 14}` or continuous
     `0.5..14.0`) with dedicated exponential `fm_decay_ms` and `fm_depth`
     (modulated by velocity). This produces convincing Rhodes tines,
     Wurlitzer bark, damped marimbas, and dusty vibraphones without samples.
4. **Texture / Chiff Generator:**
   - Filtered noise source with `texture_mode` (`Vinyl/Tape`, `Warm Pink`,
     `Hammer/Breath Chiff` — fast 15–60 ms transient burst at note-on) and
     `texture_level`.
5. **Filter:**
   - **Zero-Delay Feedback (ZDF) Cytomic SVF** (12 dB LP / BP / HP) cascaded
     for **LP24** mode, with gentle internal stage saturation (`tanh`) and
     **bass-compensated resonance** (low-frequency gain makeup proportional
     to resonance so resonant funk bass stays heavy).
   - Cutoff range `35 Hz..16 kHz` (log), keyboard tracking (`0..1`), and
     per-voice static cutoff/pitch offset (`voice_slop`) for Prophet-5 style
     analog richness.
   - Dedicated **12 dB/oct HPF trim** (`20..600 Hz`, off at 20 Hz) so pads and
     keys stay out of the kick's sub region.
6. **Envelopes (2 × exponential ADSR):**
   - **Amp Env:** `amp_attack_ms` (`1..2000`), `amp_decay_ms` (`15..4000`),
     `amp_sustain` (`0..1`), `amp_release_ms` (`10..4500`). Minimum 1 ms
     attack and 10 ms release prevent clicks unconditionally.
   - **Mod Env:** `mod_attack_ms`, `mod_decay_ms`, `mod_sustain`,
     `mod_release_ms` → routed to `mod_to_cutoff` (`−4..+6` octaves),
     `mod_to_pitch` (`−12..+24` semitones, fast punch for plucks/bass), and
     `mod_to_fm`.
7. **Per-Voice Analog Drift:**
   - Independent slowly wandering smooth random LFO per voice (`0.15..0.6 Hz`,
     seeded deterministically per voice index) scaled by `pitch_drift_cents`
     (`0..25 cents`).

### 4.3 Modulation LFOs (shared / Q-synced)

- **LFO 1 (`Motion`):** Locked to exact fractions of `Q` (`1/1, 1/2, 1/3, 1/4,
  1/6, 1/8, 1/12, 1/16`, same musical grammar as `FxEcho::kSyncFractions`, or
  free `0.1..12 Hz` when `lfo1_sync == 0` or `Q == 0`). Phase is computed
  directly from `(island_pos - island_zero) / period` when synced so it stays
  phase-locked across loops and bounces (`I3`, `I8`).
  - Waveforms: `Sine`, `Tri`, `Sample&Hold (smoothed)`, `RampDown` (dub pulse).
  - Targets: `Filter`, `Tremolo / Auto-Pan` (classic Rhodes stereo pan!),
    `Pitch (Vibrato)`, `PWM`.
- **LFO 2 (`Tape Wow & Flutter`):** Asymmetric slow drift (~0.4–1.2 Hz wow +
  ~5–7 Hz gentle flutter) imparting worn-cassette pitch/level motion scaled
  by `tape_wow` (`0..1`).

### 4.4 Post-voice stereo character bus (`synth_fx.h`)

Runs on the summed stereo voice bus inside `SynthEngine`:
1. **Tape Drive:** Asymmetric soft-clip saturator with subtle warmth tilt
   (gentle low-mid bloom, gentle >10 kHz roll-off) and **auto gain-staging**
   (inverse RMS curve so driving `tape_drive` from `0 → 1` keeps perceived
   loudness within ±1.5 dB).
2. **Lo-Fi Bandwidth / DAC:** Subtle low-pass tape ceiling (`16 kHz → 2.4 kHz`)
   plus mild vintage sample-and-hold / soft quantization tuned for SP-1200 /
   cassette dust rather than harsh digital aliasing.
3. **BBD Analog Chorus:** Classic 2-voice quadrature-modulated short delay
   line (`4–12 ms`, filtered feedback path rolled off at ~6 kHz) for instant
   Juno-60 width (`chorus_mix`, `chorus_rate`).
4. **Auto-Loudness Calibration + Safety Limiter:** Each recipe carries a
   calibrated `trim_db` (clamped `−12..+12 dB`) targeting roughly **−18 LUFS** (as built, §12)
   on a medium-velocity triad, followed by a transparent soft clipper at
   −1 dBFS so runaway stacks or LLM patches can never clip the output bus.
   **No built-in reverb or delay** — Celestrian's existing downstream
   `EchoSlot` and `ReverbSlot` own space.

---

## 5. The 8 Trip-Hop Materials & bounded Mutate

Instead of a preset browser, the synth ships with **8 hand-crafted, dry,
mix-ready Materials** (defined as `SynthRecipe` presets in `materials.cc`,
also serving as canonical reference examples for LLMs):

| # | Material | Mode | Character & sonic target | `Char` (Knob 7) | `Motion` (Knob 8) |
|---|---|---|---|---|---|
| 1 | **Dusty Rhodes** | Poly | Warm triangle body + 2-op FM tine (`ratio 7`), hammer chiff, velocity bark | Tine bell ↔ Wurli bark | Q-synced stereo auto-pan tremolo |
| 2 | **Rubber Bass** | Mono / glide | Punchy LP24 ladder + −1 oct sub, subtle pitch-drop attack, sits under kick | Sub round ↔ funky saw bite | Subtle Q/8 filter pulse |
| 3 | **Analog Keys** | Poly | Juno/Prophet saw+tri chords, warm BBD chorus, velocity-bright filter | Warm pad-keys ↔ chorus shimmer | Gentle stereo vibrato |
| 4 | **Tape Pad** | Poly | Hollow PWM + detuned fifth, slow bloom, built-in 140 Hz HPF, cassette wow | Hollow tri ↔ Mellotron fifth | Slow Q/1 filter breath |
| 5 | **Wood Pluck** | Poly | Damped kalimba / muted-guitar FM transient + resonant decay (Q-arp star!) | Soft wood ↔ glassy mallet | Q/4 resonant filter sway |
| 6 | **Smoke Brass** | Poly | Detuned dual-saw noir swells, slow filter opening, tape saturation | Velvet horn ↔ gritty brass | Slow pitch/filter swell |
| 7 | **Glass Bell** | Poly | Dusty vibraphone/celesta FM (`ratio 4`) + vinyl dust, rounded top end | Warm vibes ↔ eerie music-box | Q/6 stereo shimmer pan |
| 8 | **Lo-Fi Lead** | Mono / glide | Expressive vocal pulse/saw, subtle cassette grit, aftertouch/mod vibrato | Hollow flute ↔ buzzy tape lead | Expressive pitch vibrato |

### Bounded Mutate (`🎲`) & Recipe History Ring

- **Mutate (`mutateRecipe(recipe, seed, amount = 0.12)`):** Perturbs only
  safe timbral dimensions (`osc_a_shape`, `osc_b_detune`, `fm_depth`,
  `filter_cutoff`, `filter_res` capped ≤ 0.65, `env_decays`, `tape_drive`,
  `chorus_mix`, `texture_level`) within ±12% of their musical range. Never
  transposes coarse pitch, never breaks mono/poly intent, never pushes
  resonance into self-oscillation, never changes output loudness dramatically.
- **16-entry per-slot Recipe History Ring:** Every Material load, Mutate, or
  LLM hot-reload pushes onto a lightweight ring buffer (`prevRecipe` /
  `nextRecipe`) inside `SynthSlot` (message thread). Jamming with Mutate or
  an LLM is completely fearless: one tap on KeyLab Pad 13 or UI `↶` steps
  back immediately without polluting session undo.

---

## 6. The Q-based arpeggiator

Lives inside `src/dsp/synth/q_arp.h/.cc`, upstream of `SynthEngine`'s voice
allocator. Driven strictly by `BlockClock` (`I8 — One Clock`).

### 6.1 Exact Q-subdivision clock math (zero drift)

Let `Q = clock.quantum` (in samples; when `Q == 0` before the first take
commits, fall back to a default virtual `Q_fallback = round(sample_rate * 2.6667)`
— i.e. 1 bar at 90 BPM, a natural trip-hop pulse — and seamlessly lock to `Q`
the moment an island establishes one).

Supported divisions `N` (steps per `Q`):

| Index | Label | Steps / Q | Musical feel (when Q = 1 bar of 4/4) |
|---|---|---|---|
| 0 | `Q/2` | 2 | Half notes |
| 1 | `Q/3` | 3 | Half-note triplets |
| 2 | `Q/4` | 4 | Quarter notes |
| 3 | `Q/6` | 6 | Quarter triplets |
| 4 | `Q/8` | 8 | Eighth notes |
| 5 | `Q/12` | 12 | Eighth triplets (classic trip-hop swing!) |
| 6 | `Q/16` | 16 | Sixteenth notes |
| 7 | `Q/24` | 24 | Sixteenth triplets |
| 8 | `Q/32` | 32 | Thirty-second notes |

**Exact sample boundary of step `k` (integer rational math — zero drift):**
```text
nominal(k) = island_zero + floor(k * Q / N)
swing_shift(k) = (k mod N is odd, and N is even) ? floor((swing - 0.5) * 2.0 * (Q / N)) : 0
step_sample(k) = nominal(k) + swing_shift(k)
```
where `swing ∈ [0.50, 0.70]` (`0.50` = straight, `~0.58–0.64` = MPC/trip-hop
pocket). Every `N` steps lands on `island_zero + m * Q` **to the exact
sample**, regardless of whether `Q` is divisible by `N`.

For each audio block `[t0, t0 + n)` (where `t0 = clock.island_pos` when
`is_playing`, or a monotonic free-running sample counter when transport is
stopped so live auditioning still arpeggiates!):
- Enumerate all integer `k` with `step_sample(k) ∈ [t0, t0 + n)`.
- Emit generated `NoteOn` at exact block offset `step_sample(k) - t0`, and
  schedule its `NoteOff` after `gate_samples = max(64, floor(step_len * gate))`
  (`gate ∈ [0.10, 1.25]`; values > 1.0 allow lush legato overlap).

### 6.2 Patterns, Groove Density & Turing Loop

- **Patterns:** `Up`, `Down`, `UpDown`, `AsPlayed`, `Chord` (rhythmic chord
  stabs — *essential* for trip-hop Rhodes/brass!), `Turing` (Q-looping
  deterministic random).
- **Octave span (`1..3`):** Expands the sorted/ordered held note pool upward
  by `octaves` octaves.
- **Groove Density (`0.15..1.0`) + Groove Rotate (`0..N-1`):**
  - Computes a **Euclidean rhythm** `E(K, N)` where `K = clamp(round(density * N), 1, N)`:
    step `s = (k + rotate) mod N` fires iff `((s * K) % N) < K`.
  - Turns robotic 16th-note runs into syncopated dub/trip-hop rhythms with
    a single fader!
  - Natural velocity accent: downbeat (`s == 0`) +10% velocity, weak offbeats
    −12% velocity (subtle, musical, never flat).
- **Turing Mode (Q-Looping Deterministic Random):**
  - Loop length `loop_qs ∈ {1, 2, 4}` (default `1Q` or `2Q`).
  - Step index inside the loop: `idx = posMod(k, loop_qs * N)`.
  - Pure integer hash `h = splitmix64(seed ^ idx)` selects the note index in
    the expanded pool + subtle velocity variation.
  - Because `idx` depends *only* on `(k, loop_qs, N, seed)`, **every cycle
    repeats identically** (`I3 — Cycle Reset`), and offline bounce matches
    live playback bit-for-bit!
  - **Mutate fader (`arp_mutate ∈ [0..1]`):** At `0.0`, the pattern is locked
    forever; > 0 blends in a slow secondary cycle-keyed perturbation so the
    phrase gently evolves while staying anchored, and **Re-seed** (Pad 11 /
    UI button) picks a fresh `seed`.

### 6.3 Latch, Quantized Entry, Recording & Sound-Off Semantics

- **Quantized entry grace:** If the player presses the first note of a chord
  up to `25%` of a step *after* `step_sample(k)` when the arp was silent,
  fire that step immediately (at block offset of the key press) rather than
  making the performer wait a full step, then lock subsequent steps to `k+1,
  k+2, ...`.
- **Latch / Hold:**
  - When `latch == true`: releasing physical keys keeps the chord in the
    arp's `latched_pool`. Once all physical keys have been lifted, pressing
    any new key starts a fresh chord (clearing the old `latched_pool`).
  - Turning `latch` OFF immediately drops non-physically-held notes and emits
    note-offs for any sounding arp notes.
- **Non-destructive MIDI recording (`I9`) & Bounce parity (`docs/bounce.md`):**
  - Because `ClipNode` captures incoming MIDI into `MidiSequence` *upstream*
    of `FxChain`, recorded clips store the **raw held chords**, never baked
    arp notes. Changing arp rate, swing, density, pattern, or synth recipe
    after recording re-renders non-destructively!
- **Sound-off edge discipline (`docs/vst3.md §8.3`):**
  - Note-off events from recorded content at a loop/map seam remove those
    notes from the arp pool cleanly (live finger-held notes stay untouched).
  - CC 123 (All Notes Off) / CC 120 (All Sound Off) from a closing edge
    (transport stop, mute gate landing shut, device stop) clears both the
    latched pool and all active arp notes so nothing hangs.
- **Self-generation tail fix (`ClipNode::renderMidi`):**
  - Currently `ClipNode::renderMidi` stops running the chain `4.0 s` after
    the last incoming MIDI event (`midi_tail_samples_left_`). A **latched
    live arp** with no recorded clip playing produces sound indefinitely with
    zero new incoming MIDI events!
  - Therefore `FxSlot` gains `virtual bool isSelfGenerating() const { return false; }`,
    overridden by `SynthSlot` to return `true` while the arp has held/latched
    notes or any voice is still sounding. `renderMidi` keeps
    `midi_tail_samples_left_` refreshed whenever `fxChain()->hasSelfGeneratingInstrument()`
    is true.

---

## 7. Arturia KeyLab 88 MKII mapping & MIDI learn

The synth's `MidiCcMapper` (`src/dsp/synth/cc_map.h/.cc`) sits inside
`SynthEngine` and intercepts incoming MIDI CCs (and optional pad notes/CCs
on a dedicated control channel) before they hit the voice allocator.

### 7.1 Physical layout on the Arturia KeyLab 88 MKII

| Hardware section | Default Synth Assignment | Why it feels great |
|---|---|---|
| **88 Weighted Keys** | Poly/Mono notes + Velocity → Amp/Cutoff/FM | Full-range piano chords + bass splits feel acoustic |
| **Pitch / Mod Wheel** | Pitch Bend (±2 st) / Mod Wheel (CC 1 → Motion/Vibrato) | Standard expressive control, recorded into takes |
| **Aftertouch + Sustain** | Channel Pressure → Cutoff/Motion; CC 64 → Sustain | Lean into held trip-hop chords to bloom the filter |
| **Knobs 1–8** | **Macros 0–7** (`Tone, Snap, Tail, Weight, Grit, Alive, Char, Motion` — or LLM custom labels) | Dedicated sound-sculpting row |
| **Knob 9** | **Master Output Trim / Mix** (or Arp Groove Rotate) | Instant level ride |
| **Faders 1–6** | **Q-Arp:** `Rate`, `Gate`, `Density`, `Swing`, `Octaves`, `Mutate` | Visual hardware feedback of your entire arp groove! |
| **Faders 7–8** | **Quick Character:** `Chorus Mix`, `Tape Wow/Grit` | Instant lo-fi depth without menu diving |
| **Fader 9** | **Synth Output Level** | Dedicated channel fader |
| **Pads 1–8** | **Recall Material 1–8** (or **LLM Variations 1–8** when a multi-variation recipe is loaded!) | Tap a pad mid-groove to audition variations |
| **Pad 9** | **Arp On / Off** (toggle) | One-tap arp engagement |
| **Pad 10** | **Arp Latch / Hold** (toggle) | Lock chord → both hands free for knobs & faders |
| **Pad 11** | **Arp Re-seed** (Turing pattern) | Instant new Q-looping melody |
| **Pad 12** | **Mutate (`🎲`)** | Bounded ±12% musical surprise |
| **Pad 13** | **Previous Recipe (`↶`)** | Step back in the 16-entry recipe history ring |
| **Pad 14** | **Mono / Poly** toggle | Flip between chord mode and legato bass/lead |

### 7.2 Encoder modes, Soft Takeover & MIDI Learn

Because KeyLab 88 MKII encoders/faders can be configured in Arturia's
**Analog Lab**, **DAW**, or **User** preset modes (with different CC numbers
and either Absolute `0..127` or Relative `#1/#2/#3` encoder messages):

1. **Built-in Profiles:** Ship a `"KeyLab 88 MKII (User / Default)"` CC
   profile (editable JSON in user preferences, alongside Celestrian's
   `preferences.js` / audio calibration persistence) + a `"Generic MIDI"`
   fallback.
2. **Auto-detected Relative vs. Absolute Encoders:** Each mapped control
   supports `Absolute` (0..127) and Arturia `Relative` (64±delta / 2's
   complement) modes.
3. **Soft Takeover (Pickup) for Absolute Knobs/Faders:** When switching
   Materials or loading an LLM recipe, a physical fader/knob at position `X`
   does **not** jump the parameter from `Y` to `X` until the physical control
   crosses within ±3 MIDI steps of `Y`. The UI dial shows a subtle ghost tick
   where the hardware control currently sits so pickup is visually obvious.
4. **1-Click MIDI Learn:** Click `Learn` in the Synth Drawer → click any UI
   knob, fader, or pad button → wiggle the physical KeyLab control → bound
   and persisted globally. Zero hunting for CC numbers in Arturia MIDI
   Control Center!
5. **MIDI Recording Policy for Control CCs (see §11 Q-SY2):**
   - Performance gestures (`Notes`, `Velocity`, `Pitch Bend`, `Mod Wheel CC 1`,
     `Sustain CC 64`, `Aftertouch`) **always record** into `MidiSequence`.
   - Mapped hardware CCs (Knobs/Faders/Pads bound in `MidiCcMapper`) are
     handled as live instrument parameter edits on the active armed synth
     track (updating the slot's atomics so the UI tracks your hands in real
     time!), and are filtered out of raw note recording by default so switching
     materials or tapping Latch doesn't bake stale controller spam into a loop.

---

## 8. External LLM recipe workflow

Zero API keys, zero vendor lock-in. Any CLI agent (Claude Code, Gemini CLI,
Antigravity, Codex, Ollama) or plain text editor can tune a synth live while
you play.

### 8.1 Canonical JSON schema (`synth_recipe_v1`)

```json
{
  "schema": "celestrian.synth_recipe.v1",
  "name": "Dusty Midnight Rhodes",
  "notes": "Warm 2-op tine with cassette flutter, carved below 90 Hz for kick.",
  "voice_mode": "poly",
  "trim_db": -1.5,
  "base": {
    "osc_a_shape": 0.25,
    "sub_level": 0.12,
    "sub_octave": -1,
    "osc_b_mode": "fm",
    "fm_ratio": 7.0,
    "fm_depth": 0.28,
    "fm_decay_ms": 140,
    "texture_mode": "chiff",
    "texture_level": 0.14,
    "filter_mode": "lp12",
    "filter_cutoff_hz": 2400,
    "filter_res": 0.12,
    "filter_keytrack": 0.55,
    "hpf_hz": 90,
    "pre_filter_drive": 0.18,
    "amp_attack_ms": 2,
    "amp_decay_ms": 1400,
    "amp_sustain": 0.22,
    "amp_release_ms": 380,
    "mod_attack_ms": 2,
    "mod_decay_ms": 260,
    "mod_sustain": 0.0,
    "mod_release_ms": 200,
    "mod_to_cutoff_oct": 1.6,
    "vel_to_amp": 0.85,
    "vel_to_cutoff": 0.65,
    "vel_to_fm": 0.70,
    "voice_slop": 0.18,
    "pitch_drift_cents": 5.0,
    "stereo_spread": 0.35,
    "lfo1_sync": "1/4",
    "lfo1_wave": "sine",
    "lfo1_target": "autopan",
    "lfo1_depth": 0.30,
    "tape_wow": 0.22,
    "tape_drive": 0.24,
    "lofi_bandwidth": 0.78,
    "chorus_mix": 0.18
  },
  "macros": [
    { "label": "tone",   "default": 0.50, "targets": [{ "param": "filter_cutoff_hz", "lo": -1.8, "hi": 2.2, "curve": "oct" }] },
    { "label": "bark",   "default": 0.40, "targets": [{ "param": "fm_depth", "lo": -0.18, "hi": 0.45 }, { "param": "pre_filter_drive", "lo": -0.10, "hi": 0.50 }] },
    { "label": "tail",   "default": 0.55, "targets": [{ "param": "amp_decay_ms", "lo": -900, "hi": 1800 }, { "param": "amp_release_ms", "lo": -280, "hi": 1200 }] },
    { "label": "weight", "default": 0.35, "targets": [{ "param": "sub_level", "lo": -0.12, "hi": 0.55 }, { "param": "hpf_hz", "lo": 120, "hi": -70 }] },
    { "label": "grit",   "default": 0.30, "targets": [{ "param": "tape_drive", "lo": -0.20, "hi": 0.65 }, { "param": "lofi_bandwidth", "lo": 0.20, "hi": -0.45 }] },
    { "label": "alive",  "default": 0.45, "targets": [{ "param": "tape_wow", "lo": -0.20, "hi": 0.55 }, { "param": "pitch_drift_cents", "lo": -4, "hi": 14 }] },
    { "label": "chorus", "default": 0.25, "targets": [{ "param": "chorus_mix", "lo": -0.18, "hi": 0.65 }] },
    { "label": "trem",   "default": 0.35, "targets": [{ "param": "lfo1_depth", "lo": -0.30, "hi": 0.65 }] }
  ],
  "arp": {
    "enabled": false,
    "division": "1/8",
    "pattern": "chord",
    "swing": 0.58,
    "density": 0.62,
    "gate": 0.65
  },
  "variations": [
    { "name": "Drier / Tighter", "base_overrides": { "amp_decay_ms": 650, "chorus_mix": 0.05 } },
    { "name": "Worn Cassette",   "base_overrides": { "tape_wow": 0.55, "lofi_bandwidth": 0.45, "texture_mode": "vinyl", "texture_level": 0.22 } }
  ]
}
```

**Design rules of the schema:**
- **Partial / forgiving:** Every field in `base`, `macros`, and `arp` is
  optional — omitted fields inherit safe defaults from the base material. An
  LLM only needs to write the fields it cares about!
- **Strict clamping (`RecipeCompiler`):** Unknown keys produce warnings
  (never fatal); out-of-range numbers clamp silently with a warning list;
  invalid JSON leaves the current live sound untouched and writes the error
  message to `<recipe>.status.json` so the LLM can self-correct on its next
  turn.
- **Variations bank (`variations[0..7]`):** An LLM can deliver up to 8
  variations in one edit; they immediately bind to **KeyLab Pads 1–8** and
  the UI variation pills so the musician can jam and pick the winner by ear.

### 8.2 Live File Watch & Groove Context Sidecar

1. Clicking **"Watch JSON"** in the Synth Drawer writes the slot's current
   recipe to `<project>/synth/<track-slug>.recipe.json` (or a scratch folder
   if the project is unsaved yet), copies the path to the clipboard, and arms
   a **message-thread mtime poller (~4 Hz)** — zero audio-thread I/O.
2. Whenever the file's mtime/size changes (atomic write or rewrite, with a
   50 ms debounce so half-written files settle):
   - Parse & compile on the message thread.
   - Push the previous snapshot onto the 16-entry history ring.
   - Publish the new `RecipeSnapshot` atomically (D4) and retire the old one.
   - Active voices smoothly glide (~25 ms) into the new sound — **zero clicks
     even while holding a chord on the KeyLab**.
   - Write `<track-slug>.status.json` (`{ ok, loaded_at, warnings[], active_variation }`).
3. **Groove Context Sidecar (`<project>/synth/groove_context.json`):**
   Written whenever the user enables Watch (and refreshed on demand via
   "Update Context" or when Q/session structure changes):
   - `quantum_samples`, `sample_rate`, `quantum_seconds`,
     `implied_bpm_4beat` (`240.0 / quantum_seconds`)
   - Active track names + current synth recipe + live macro positions
   - Coarse 7-band RMS spectral profile (`sub <60 Hz`, `bass 60–160`,
     `low_mid 160–400`, `mid 400–1.2k`, `upper_mid 1.2k–3.5k`,
     `presence 3.5k–8k`, `air >8k`) of the *other* active tracks (computed on
     the message thread via existing `dsp/fft.h` from the mix/clips) so an
     LLM can intentionally carve frequency space around the drums!
4. **LLM Prompt Reference (`docs/synth_llm_guide.md`):** A short, dense,
   copy-pastable reference file listing every `base` key, unit, safe range,
   and 3 trip-hop sound-design idioms so any external agent produces great
   sounds on the first shot.

---

## 9. Celestrian integration

### 9.1 Chain & slot model (`src/dsp/fx_chain.h/.cc`)

- **`SynthSlot : public FxSlot`:**
  - `typeId()` → `"synth"`
  - `isInstrument()` → `true` (automatically partitioned to the chain head by
    `FxChain::makeFromSlots`, makes the clip `ContentKind::Midi`, shows the
    `♪` MIDI chip on the rail, auto-arms MIDI on record — all for free from
    `docs/vst3.md §8`!)
  - `wantsStereo()` / `mayWantStereo()` → `true`
  - `isSelfGenerating()` → `true` while arp is latched/holding notes or any
    voice has non-zero energy
  - **NOT added to `FxChain::kBuiltInTypes`:** Audio tracks stay audio tracks
    by default, and `ui/js/tests/effect_contract.test.mjs` stays unbroken.
    Instead `FxChain::makeBuiltIn("synth")` constructs a `SynthSlot` (and
    `AudioEngine::addBuiltInInstrumentSlot(nodeUuid, "synth")` adds it via
    `Edit::Kind::AddSlot`, undoable identically to VST3 plugins).
- **Clock plumbing (`BlockClock`):**
  - Add a tiny POD `dsp::BlockClock { int64_t quantum = 0; int64_t island_pos = 0; int64_t island_zero = 0; bool is_playing = false; };`
  - `FxSlot::setClock(const BlockClock& c)` defaults to calling `setQuantum(c.quantum)` so `EchoSlot` and `Vst3Slot` need zero changes.
  - `ClipNode::renderMidi` (and `AudioNode::fxProcess`) passes `BlockClock` from `ProcessContext` (`context.quantum`, `context.island_pos`, `context.island_zero`, `context.is_playing`).

### 9.2 Persistence (`src/session_io.cc`)

A `SynthSlot` saves cleanly inside the node's `effects` array:
```json
{
  "slot": "<uuid>",
  "type": "synth",
  "enabled": true,
  "m0": 0.50, "m1": 0.50, "m2": 0.55, "m3": 0.35,
  "m4": 0.30, "m5": 0.45, "m6": 0.40, "m7": 0.30,
  "master_trim": 0.0,
  "arp_on": 0, "arp_latch": 0, "arp_div": 4, "arp_pat": 0,
  "arp_gate": 0.65, "arp_density": 1.0, "arp_swing": 0.50,
  "arp_octaves": 1, "arp_mutate": 0.0, "arp_seed": 1,
  "variation": 0,
  "recipe": { "...full synth_recipe_v1 JSON..." },
  "watchPath": "synth/rhodes.recipe.json"
}
```
- `fillParams()` publishes the flat numeric macro + arp atomics (and
  `fillMeters()` publishes lightweight live UI telemetry: active voice count,
  current arp step index `0..N-1`, and hardware CC pickup ghosts for the 20 Hz
  poll — never saved).
- `fillPersistentExtras()` writes `recipe`, `variation`, and `watchPath`.
- `session_io.cc` restores `recipe` via `RecipeCompiler::fromVar()` before
  publishing the chain. Track templates (`track_template.h`) carry the full
  synth slot automatically so users can save favorite synth + FX rigs under
  the `+` track menu!

### 9.3 Bridge verbs (`src/bridge_dispatch.cc`, `ui/js/protocol.js`)

Reuses `setSlotEnabled` and `setSlotParam` for all macros and arp dials.
Adds a minimal set of synth-specific verbs (all obeying `docs/ui.md`'s
answer law and mirrored in `ui/js/mock/`):

| Verb | Purpose |
|---|---|
| `addSynthToChain(nodeUuid)` | Adds a `"synth"` slot at chain head (`Edit::Kind::AddSlot`, undoable) |
| `loadSynthMaterial(nodeUuid, slotUuid, materialIndex)` | Loads one of the 8 built-in Materials (pushes history ring) |
| `selectSynthVariation(nodeUuid, slotUuid, index)` | Switches active variation `0..7` in the current recipe bank |
| `mutateSynth(nodeUuid, slotUuid)` | Applies bounded ±12% musical mutation (pushes history ring) |
| `stepSynthHistory(nodeUuid, slotUuid, delta)` | Steps backward (`-1`) or forward (`+1`) in the 16-entry history ring |
| `setSynthRecipe(nodeUuid, slotUuid, recipeJson)` | Validates, compiles, and hot-swaps a `synth_recipe_v1` JSON (also usable over HTTP!) |
| `watchSynthRecipe(nodeUuid, slotUuid, enable)` | Starts/stops file-watching `<project>/synth/<slug>.recipe.json` + writes `groove_context.json`; returns `{ ok, path, contextPath }` |
| `setSynthMidiLearn(nodeUuid, slotUuid, targetKeyOrEmpty)` | Arms/cancels 1-click MIDI Learn for a macro/arp/pad target |

### 9.4 UI design (Tape Room aesthetic, `docs/session_view.md`)

- **Adding the synth:** Appears at the very top of the FX bar `+` picker as
  `🎹 Celestrian Synth` (above third-party VST3 plugins, zero scanning).
- **FX bar card (`fx_row.js`):** Compact card matching `fx-card` showing
  power switch, active Recipe/Material name, tiny live waveform/step LED
  strip, quick `ARP` toggle, and an **Expand** button.
- **Synth Drawer (docked in the bottom edit bar beside/like the Region Panel
  — never covers the session lanes):**
  - **Header strip:** 8 Material pills (auto-switched to Variation tabs when
    an LLM recipe bank has variations) · `🎲 Mutate` · `↶/↷` History ·
    `📄 Watch JSON` (pulses amber briefly on every live LLM reload; shows
    warning tooltip if `.status.json` has clamp notes) · `🎹 Learn`.
  - **Left/Center (8 Sound Macros):** 2×4 grid of tactile rotary dials
    displaying the recipe's current human labels (`tone`, `snap`, `bark`,
    etc.), value readout, and a subtle outer tick when a physical KeyLab knob
    is waiting for soft-takeover pickup.
  - **Right (Q-Arp Console):** `ARP` + `LATCH` + `RE-SEED` buttons, Pattern
    pills (`Up · Down · UpDn · Played · Chord · Turing`), `Q/` division
    selector (`Q/2 .. Q/32`), step-activity LED strip pulsing in sync with Q,
    and 6 vertical faders (`Rate, Gate, Density, Swing, Oct, Mutate`) visually
    mirroring the KeyLab's physical faders.
  - **Collapsible "Recipe JSON" drawer (closed by default):** Inspect/paste
    raw `synth_recipe_v1` JSON or copy the LLM prompt guide with one click.

---

## 10. Phased implementation & verification plan

Each phase compiles cleanly, passes all existing Celestrian tests, and adds
its own targeted test suite before moving to the next phase.

### Phase 1 — Standalone DSP Core (`src/dsp/synth/`)
- **Build:** `clock_context.h`, `synth_recipe.h`, `recipe_compiler.h/.cc`,
  `materials.h/.cc`, `synth_voice.h/.cc`, `synth_fx.h/.cc`,
  `synth_engine.h/.cc`.
- **Tests (`tests/synth_dsp_tests.cc`, `juce::UnitTest`):**
  - Every one of the 8 Materials renders finite, DC-free, non-clipping stereo
    audio across low (C1), mid (C3), and high (C5) notes at 44.1 kHz & 48 kHz.
  - Auto-loudness parity: all 8 Materials land within ±3 dB RMS of each other
    on a reference velocity-90 C minor 7 triad.
  - Smoothness: sweeping every macro `0 → 1` or hot-swapping recipes mid-note
    produces zero single-sample step discontinuities (click detector).
  - Voice stealing (16 simultaneous notes on 12 voices) & mono/legato glide
    never click or leak voices.
  - Fuzz test on `RecipeCompiler`: malformed JSON, extreme values (`±1e9`,
    `NaN`, unknown keys) always clamp safely and produce bounded audio.
  - Determinism: identical MIDI + `BlockClock` → bit-for-bit identical output.

### Phase 2 — Q-Arpeggiator & Clock Plumbing (`src/dsp/synth/q_arp.*`)
- **Build:** `q_arp.h/.cc`, `dsp::BlockClock` plumbed through `FxSlot::setClock`,
  `FxChain::run`, `AudioNode::fxProcess`, `ClipNode::renderMidi`, plus
  `isSelfGenerating()` tail fix.
- **Tests (`tests/synth_arp_tests.cc`):**
  - Exact Q-subdivision test with non-divisible `Q` (e.g. `Q = 91337` samples,
    `N = 12` and `N = 16`): step `N` lands on `island_zero + Q` with **0
    samples of drift**.
  - Swing test: even steps stay on grid, odd steps delay by exact swing ratio.
  - Euclidean density test: `E(5, 16)` and `E(3, 8)` fire exact expected step
    indices.
  - Turing determinism (`I3`): notes at `t` and `t + loop_qs * Q` are
    identical; bounce render == live render bit-for-bit.
  - Latch & sound-off edge test (`docs/vst3.md §8.3`): CC 123 clears latched
    pool; loop seam releases content-held notes without dropping live finger
    notes; latched arp stays alive past 4 s with no new MIDI input.

### Phase 3 — Celestrian Slot, Persistence, Bridge & UI
- **Build:** `src/dsp/synth_slot.h/.cc`, `FxChain::makeBuiltIn("synth")`,
  `session_io.cc` save/load, `bridge_dispatch.cc` + `ui/js/protocol.js`,
  `ui/js/mock/` parity, `fx_row.js` card + `+` picker entry, and the docked
  Synth Drawer (`ui/js/synth_drawer.js` + `ui/css/session.css`).
- **Tests:**
  - C++ integration tests (`tests/synth_slot_tests.cc`): add/remove undo,
    MIDI clip record → playback → bounce parity, save/load full recipe
    round-trip, `effect_contract.test.mjs` remains green.
  - JS unit + differential tests (`ui/js/tests/synth.test.mjs`): mock matches
    engine bridge answers for all synth verbs.

### Phase 4 — Arturia KeyLab 88 MKII Mapping & Soft Takeover
- **Build:** `src/dsp/synth/cc_map.h/.cc`, default KeyLab 88 MKII profile,
  absolute + relative encoder handling, soft-takeover pickup, 1-click MIDI
  Learn UI + preferences persistence.
- **Tests (`tests/synth_cc_tests.cc`):**
  - Soft takeover refuses jumps until physical CC crosses current value.
  - Relative encoders increment/decrement smoothly and clamp `[0, 1]`.
  - Mapped control CCs update macros/arp without polluting recorded
    `MidiSequence`, while CC 1 (mod wheel), CC 64 (sustain), pitch bend, and
    aftertouch pass through and record normally.

### Phase 5 — External LLM Live-Reload & Groove Context Sidecar
- **Build:** Message-thread file watcher for `*.recipe.json` with 50 ms
  debounce, `.status.json` feedback writer, `groove_context.json` Q + 7-band
  spectral exporter, variation-bank Pad 1–8 binding, and
  `docs/synth_llm_guide.md`.
- **Tests (`tests/synth_watch_tests.cc`):**
  - Writing a valid recipe file swaps the live snapshot atomically and writes
    `ok: true` to `.status.json`.
  - Writing broken JSON keeps the previous recipe playing uninterrupted and
    reports the parse error in `.status.json`.
  - Writing a multi-variation file switches cleanly across variations 0..7.

---

## 11. Open rulings & design decisions

Decisions to settle with the owner as phases land (numbered `Q-SY*` in the
house style):

| ID | Question | Proposed default |
|---|---|---|
| **Q-SY1** | **Polyphony & CPU budget:** Is 12 voices the right default for sustained 88-key Rhodes chords with pedal, or should it be configurable (e.g. 8 / 12 / 16)? | **12 voices** fixed default (`kMaxVoices = 12`): pure PolyBLEP + SVF is small (measured: 2.4–3.3% of one core of a cloud machine at 12 voices) and gives generous sustain-pedal headroom on an 88-key weighted board. |
| **Q-SY2** | **Recording mapped knob CCs into MIDI takes:** Should twisting KeyLab Macro Knobs while recording stay live-only (like mixing a track) or record into the MIDI take? | **Live-only by default** (matches Celestrian's non-automated FX model in `vst3.md §1`; keeps loops cleanly tweakable after recording). Mod Wheel, Sustain, Pitch Bend, and Aftertouch always record. |
| **Q-SY3** | **Synth Drawer placement:** Docked in the bottom Edit Bar (same slot as the Region Panel) vs. collapsible full-width drawer directly under the track's FX row? | **Docked in the bottom Edit Bar** (selection-follows-track, never shifts lanes — honors `docs/design.md §4` and `docs/loop_selection.md §15`). |
| **Q-SY4** | **KeyLab 88 MKII default mode:** Target Arturia's out-of-the-box **User 1** CC map or **Analog Lab** mode out of the box? | Ship a **KeyLab 88 MKII User-mode default** (standard continuous CCs, no SysEx handshake required) + **1-click MIDI Learn** so any mode works in 30 seconds. |
| **Q-SY5** | **First-clip Q establishment with Q-Arp:** When recording the *very first* clip of an empty session with the Arp ON (so `Q == 0`), should the Arp's 90 BPM fallback grid be adopted as the clip's natural tempo, or stay purely free until the take commits `Q`? | Purely free fallback (`90 BPM` default, adjustable when `Q == 0`); committing the take sets `Q` via Celestrian's normal first-take rule (`docs/recording.md`), and the arp immediately locks to that committed `Q`. |

Q-SY1, Q-SY2, Q-SY3 and Q-SY5 are built as proposed. Q-SY4: the map is the
KeyLab's *factory* one, what it sends before anything is set up (§12.2).

---

## 12. As built (phases 1–4)

### 12.1 What there is

- The core, `src/dsp/synth/`: as §2 lists it, plus
  `recipe_mailbox.h` (a recipe's way to the audio thread), `synth_math.h` and
  `calibrate.h/.cc` (levelling).
- `src/dsp/synth_slot.h/.cc`, the slot; `AudioEngine::addSynthToChain` and
  `editSynth`; the bridge verbs of §9.3 but `watchSynthRecipe`, plus
  `getSynthRecipe`, which reads the recipe back, and `setSynthMono`.
- `src/engine/synth_controls.cc`, the keyboard's controls onto the armed
  track's synth: `setSynthLearn` (the design's `setSynthMidiLearn`),
  `clearSynthControl`, `resetSynthControls`, and `synthControls` in the
  published state.
- `ui/js/synth_schema.js` (names and ranges, held to the C++ tables by
  `synth_contract.test.mjs`), `ui/js/session_view/synth_drawer.js`, the card in
  `fx_row.js`, and the mock's `ui/js/mock/synth.js`, held to the engine by the
  differential journey `fx/synth`.
- Tests: `tests/synth_dsp_tests.cc`, `tests/synth_arp_tests.cc`,
  `tests/synth_slot_tests.cc`, `tests/synth_cc_tests.cc` (category `Synth`), `ui/e2e/synth.spec.js`.

### 12.2 Where it departs from the design

**Macros.** A macro at its *default* adds nothing: `lo` and `hi` are the
offsets at the dial's two ends, and each side of the default is its own curve
(`linear`, `exp`, `oct`). So a recipe's `base` is the sound at rest, whatever
the defaults are. In §3.2's struct this replaces `BipolarCenter`.

**Level.** A recipe without a `trim_db` is levelled when it is compiled: about
a second of a reference chord (for a mono sound a low C and then a middle one,
the louder counting: a lead is faint down where a bass plays) is rendered
offline and brought to −18 LUFS momentary. So is every mutation. −18, not −16:
at −16 a full chord leaned on the ceiling. The Materials' trims are stored
numbers that a test holds to the measurement.

**Resonance** has no bass makeup (§4 asks for one). This filter's low-pass
passes the bass at full level whatever its resonance, so there is nothing to
make up: a gain on top only made the resonance dial louder.

**Char never turns the FM ratio.** Between whole numbers a ratio is out of
tune, so a sweep through them clangs. On the FM Materials the dial turns how
deep the FM is and how long it rings; the ratio is the recipe's.

**Swing.** The odd steps are counted within the bar, and a division with an
odd number of steps (Q/3) is always straight. Counted from the island's zero
instead, a Q/3 swing would fall on other steps every second bar.

**A take plays the same phrase every pass.** `Up` and its like start from the
bottom at the first step the chord sounds on, not from the step's place in
all time, which would start the phrase elsewhere on each pass of the loop. A
rolled chord's late notes join a `Chord` stab that has just struck, within the
grace of §6.3.

**Latch and the selection.** The keys follow the selected track
(vst3.md §8.1). A latched arp plays on when they go to another; keys that are
*down* at that moment go up here (`AudioNode::liveMidiFor`), for this track
will not hear their note-offs.

**What a bounce matches.** When the arp's notes fall is a function of the
clock and the take alone, so a bounce has the same notes at the same samples.
The *audio* is a function of what came before as well (free oscillator
phases, tape drift, a tail still ringing), so it is the same sound, not the
same bits.

**Where it can go.** On a track that is empty or holds a MIDI take, one
instrument to a track. An instrument overwrites what reaches it, so the engine
refuses one over a group's mix or a recorded sound, and the ＋ does not offer
it there.

**Undo.** Adding and removing the slot are session edits. A recipe is a knob,
like every parameter, with its own way back (↶ ↷, the last sixteen, each with
its dials where they stood). Undoing a *take* does not bring back the recipe of
the time, as it does a hosted instrument's state (vst3.md §8.4): the way back
through the recipes is the way to it.

**Selecting a variation keeps the dials** where they are; loading a sound puts
them at its defaults. `variation` −1 is the recipe itself.

**The recipe file.** Everything in §8.1 is read. Beyond it: `"material":
"Dusty Rhodes"` lays the rest over a built-in sound (absent, a neutral init
sound), and the keys `mod_to_pitch_semi`, `bend_range_semi`,
`touch_to_cutoff_oct`, `touch_to_lfo`, `wheel_to_vibrato` and `wheel_to_lfo`.
The full table, with ranges, is `kParams` in `synth_recipe.h`. `arp` also
takes `gate`, `rotate`, `loop` (bars: 1, 2 or 4) and `seed`. What `{ } Recipe`
shows is the recipe on *and* the arp as its dials stand, so what is copied out
loads back whole; a session keeps the arp as the slot's own parameters.
`"mutated": true` marks a sound that Mutate moved: it keeps its name, lights no
Material, and the drawer says so.

**Where a control is taken (§7).** Not inside `SynthEngine`: by then a take has
heard it. The audio callback takes a mapped control out of the live MIDI as it
arrives, and hands it to the message thread, which turns the dials sixty times
a second, the way the page does. So a take, a hosted instrument and the voices
never see one, a pad can load a sound (no job for the audio thread), and the
session knows it changed. With the keys on anything but a synth nothing is
taken: the CCs go to the hosted instrument.

**The map** is the KeyLab mkII's factory one, whose knobs and faders are also
the MIDI standard's sound controllers, so many other keyboards fit it as they
are. Several published maps of the keyboard agree on the numbers; Arturia's
manual does not print them, and it has not been tried on the instrument.

| | Sends | Turns |
|---|---|---|
| Knobs 1–8 | CC 74 71 76 77 93 18 19 16 | the eight sound dials |
| Knob 9 | CC 17 | arp rotate |
| Faders 1–6 | CC 73 75 79 72 80 81 | arp division, gate, density, swing, octaves, stray |
| Faders 7–8 | CC 82 83 | arp phrase length and pattern |
| Fader 9 | CC 85 | level |
| Pads 1–8 | notes 36–43, channel 10 | the sounds, or the recipe's variations |
| Pads 9–14 | notes 44–49, channel 10 | arp, latch, re-seed, mutate, back, mono |

Faders 7–8 were to be chorus and tape wow. Those are the recipe's and have no
dial of their own; *alive* and *grit* reach them.

**Encoders** are not configured. An endless one is found out: it sends one
value twice running, which a control with a place does not. (One that has shown
itself to be a fader has to repeat itself six times, for a fader can be heard
twice.) All three of Arturia's relative modes are read.

**Learn** binds a control to one target and a target to one control, for the
machine and not the session: `synth_controls.json`, beside the audio device's
settings. The mod wheel, the pedal and the channel mode messages cannot be
bound. A dial takes a CC; a button takes a CC or a pad's note.

**Before phase 5:** a file with eight variations and no `trim_db` renders nine
levelling passes on the message thread, a stall a paste can bear and a watched
file cannot. Levelling has to move off that thread first.

**The edit bar** grows from 132 to 212 px while the drawer is open, and keeps
that height across selections, so selecting a track still never resizes the
session.

### 12.3 Not judged yet

The Materials were tuned by measurement: level, brightness against velocity
and Tone, clicks, DC. How they *sound* is the owner's to say, and
their numbers in `materials.cc` are the first thing to move.
