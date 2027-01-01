#include "synth_engine.h"

#include <algorithm>
#include <cmath>

namespace celestrian::dsp::synth {

namespace {
constexpr double kGlideMs = 22.0;
/** How long the bus runs on after the last voice: the chorus line. */
constexpr double kBusTailSeconds = 0.1;

float onePole(double samples) {
  return (float)(1.0 - std::exp(-1.0 / std::max(1.0e-3, samples)));
}
}  // namespace

SynthEngine::SynthEngine() {
  for (auto& m : dials.macro) m.store(0.5f);
  for (int i = 0; i < kMaxVoices; ++i) voices_[(size_t)i].init(i);
}

void SynthEngine::prepare(double sample_rate) {
  sr_ = sample_rate;
  control_ = {};
  control_.sample_rate = sample_rate;
  fx_.prepare(sample_rate);
  reset();
}

void SynthEngine::reset() {
  for (auto& v : voices_) v.reset();
  fx_.reset();
  arp_.reset();
  down_.fill(0);
  pedalled_.fill(false);
  pedal_ = false;
  mono_count_ = 0;
  seeded_ = false;
  targets_stale_ = true;
  tick_at_ = 0;
  quiet_ = (int)sr_;
}

ArpSettings SynthEngine::arpSettings() const {
  const auto whole = [](const std::atomic<float>& a, int lo, int hi) {
    return std::clamp((int)std::lround(a.load()), lo, hi);
  };
  ArpSettings s;
  s.division = kArpDivisions[(size_t)whole(dials.arp_div, 0,
                                           (int)kArpDivisions.size() - 1)];
  s.pattern = (ArpPattern)whole(dials.arp_pat, 0, (int)ArpPattern::Count - 1);
  s.gate = std::clamp(dials.arp_gate.load(), 0.1f, 1.25f);
  s.density = std::clamp(dials.arp_density.load(), 0.15f, 1.0f);
  s.swing = std::clamp(dials.arp_swing.load(), 0.5f, 0.7f);
  s.rotate = whole(dials.arp_rotate, 0, 31) % s.division;
  s.octaves = whole(dials.arp_octaves, 1, 3);
  s.mutate = std::clamp(dials.arp_mutate.load(), 0.0f, 1.0f);
  s.loop_qs = 1 << whole(dials.arp_loop, 0, 2);
  s.seed = (uint64_t)std::max(0.0f, dials.arp_seed.load());
  s.latch = dials.arp_latch.load() >= 0.5f;
  return s;
}

// ===== Notes =====

void SynthEngine::playNote(int note, float velocity) {
  ++strikes_;
  if (mono_) {
    SynthVoice& v = voices_[0];
    const bool legato = mono_count_ > 0 && v.gated();
    for (int i = 0; i < mono_count_; ++i) {
      if (mono_stack_[(size_t)i] != note) continue;
      std::copy(mono_stack_.begin() + i + 1, mono_stack_.begin() + mono_count_,
                mono_stack_.begin() + i);
      --mono_count_;
      break;
    }
    if (mono_count_ < (int)mono_stack_.size())
      mono_stack_[(size_t)mono_count_++] = note;
    if (legato)
      v.glideTo(note);
    else
      v.strike(note, velocity, control_);
    v.age = strikes_;
    return;
  }
  SynthVoice* pick = nullptr;
  for (auto& v : voices_)
    if (v.plays(note)) pick = &v;
  if (pick == nullptr)
    for (auto& v : voices_)
      if (!v.active() && !v.waiting()) {
        pick = &v;
        break;
      }
  if (pick == nullptr) {
    // Steal: a voice already let go before one still held, then the
    // quieter, then the older; one that waits to strike comes last.
    const auto before = [](const SynthVoice& a, const SynthVoice& b) {
      if (a.waiting() != b.waiting()) return b.waiting();
      if (a.gated() != b.gated()) return !a.gated();
      if (a.level() != b.level()) return a.level() < b.level();
      return a.age < b.age;
    };
    pick = &*std::min_element(voices_.begin(), voices_.end(), before);
  }
  pick->strike(note, velocity, control_);
  pick->age = strikes_;
}

void SynthEngine::stopNote(int note) {
  if (mono_) {
    int kept = 0;
    const bool top =
        mono_count_ > 0 && mono_stack_[(size_t)mono_count_ - 1] == note;
    for (int i = 0; i < mono_count_; ++i)
      if (mono_stack_[(size_t)i] != note)
        mono_stack_[(size_t)kept++] = mono_stack_[(size_t)i];
    mono_count_ = kept;
    if (!top) return;
    if (mono_count_ > 0)
      voices_[0].glideTo(mono_stack_[(size_t)mono_count_ - 1]);
    else
      voices_[0].release();
    return;
  }
  for (auto& v : voices_)
    if (v.plays(note) && v.gated()) v.release();
}

void SynthEngine::keyDown(int note, float velocity) {
  if (down_[(size_t)note] < 255) ++down_[(size_t)note];
  down_velocity_[(size_t)note] = velocity;
  pedalled_[(size_t)note] = false;
  if (arpOn())
    arp_.noteOn(
        note, velocity, arp_settings_, grid_, now_,
        [this](int k, float v) { v > 0.0f ? playNote(k, v) : stopNote(k); });
  else
    playNote(note, velocity);
}

void SynthEngine::keyUp(int note) {
  if (down_[(size_t)note] == 0) return;
  if (--down_[(size_t)note] > 0) return;
  if (pedal_) {
    pedalled_[(size_t)note] = true;
    return;
  }
  releaseKey(note);
}

void SynthEngine::releaseKey(int note) {
  if (arpOn())
    arp_.noteOff(note, arp_settings_);
  else
    stopNote(note);
}

void SynthEngine::setPedal(bool down) {
  pedal_ = down;
  if (down) return;
  for (int note = 0; note < 128; ++note) {
    if (!pedalled_[(size_t)note]) continue;
    pedalled_[(size_t)note] = false;
    releaseKey(note);
  }
}

void SynthEngine::soundOff(bool hard) {
  arp_.silence([this](int k, float) { stopNote(k); });
  arp_.reset();
  down_.fill(0);
  pedalled_.fill(false);
  pedal_ = false;
  mono_count_ = 0;
  for (auto& v : voices_) hard ? v.cut() : v.release();
}

void SynthEngine::switchArp(bool on) {
  if (on == arp_on_) return;
  const auto stop = [this](int k, float) { stopNote(k); };
  if (on) {
    // What is held goes from the voices into the pool.
    for (int note = 0; note < 128; ++note)
      if (down_[(size_t)note] > 0 || pedalled_[(size_t)note]) stopNote(note);
    arp_.reset();
    arp_on_ = true;
    for (int note = 0; note < 128; ++note)
      if (down_[(size_t)note] > 0 || pedalled_[(size_t)note])
        arp_.noteOn(note, down_velocity_[(size_t)note], arp_settings_, grid_,
                    now_, [this](int k, float v) {
                      v > 0.0f ? playNote(k, v) : stopNote(k);
                    });
  } else {
    arp_.silence(stop);
    arp_.reset();
    arp_on_ = false;
    for (int note = 0; note < 128; ++note)
      if (down_[(size_t)note] > 0 || pedalled_[(size_t)note])
        playNote(note, down_velocity_[(size_t)note]);
  }
}

void SynthEngine::handle(const juce::uint8* bytes, int size) {
  if (size < 2) return;
  const int status = bytes[0] & 0xF0;
  const int a = bytes[1] & 0x7F;
  const int b = size > 2 ? bytes[2] & 0x7F : 0;
  switch (status) {
    case 0x90:
      if (b > 0)
        keyDown(a, (float)b / 127.0f);
      else
        keyUp(a);
      break;
    case 0x80:
      keyUp(a);
      break;
    case 0xB0:
      if (a == 1) wheel_ = (float)b / 127.0f;
      if (a == 64) setPedal(b >= 64);
      if (a == 120) soundOff(true);
      if (a == 121) bend_ = wheel_ = touch_ = 0.0f;
      if (a == 123) soundOff(false);
      break;
    case 0xD0:
      touch_ = (float)a / 127.0f;
      break;
    case 0xE0:
      bend_ = (float)((b << 7 | a) - 8192) / 8192.0f;
      break;
    default:
      break;
  }
}

// ===== The control tick =====

void SynthEngine::tick() {
  const float sr = (float)sr_;
  const double ticks = sr_ / kControlSamples;
  auto& p = control_.p;
  if (targets_stale_) {
    targets_stale_ = false;
    effectiveParams(mailbox_.current(), macro_seen_, target_);
  }
  const float step = onePole(kGlideMs * 0.001 * ticks);
  const auto toward = [&](float& v, float to) {
    v = seeded_ ? v + (to - v) * step : to;
  };
  for (int i = 0; i < kParamCount; ++i) {
    // Frequencies and times glide in octaves.
    if (kParams[(size_t)i].unit == Unit::Log) {
      const float to = std::log2(target_[(size_t)i]);
      if (glide_[(size_t)i] == to && seeded_) continue;
      toward(glide_[(size_t)i], to);
      if (std::abs(glide_[(size_t)i] - to) < 1.0e-5f) glide_[(size_t)i] = to;
      p[(size_t)i] = std::exp2(glide_[(size_t)i]);
    } else {
      toward(p[(size_t)i], target_[(size_t)i]);
    }
  }
  toward(bend_s_, bend_);
  toward(wheel_s_, wheel_);
  toward(touch_s_, touch_);
  toward(trim_, dbToGain(mailbox_.current().trim_db + dials.level_db.load()));

  // The choices, as weights (from the TARGET: the value is a name).
  const auto is = [&](ParamId id, int choice) {
    return (int)std::lround(target_[id]) == choice ? 1.0f : 0.0f;
  };
  VoiceMix& m = mix_target_;
  const VoiceMix was = m;
  // Osc A gives way as B comes up, so the blend keeps its level.
  toward(m.a, 1.0f - 0.6f * target_[kOscBMix]);
  toward(m.sub, 0.9f * target_[kSubLevel]);
  toward(m.analog, 0.9f * target_[kOscBMix] * is(kOscBMode, 0));
  toward(m.fm, 1.1f * target_[kOscBMix] * is(kOscBMode, 1));
  toward(m.vinyl, target_[kTextureLevel] * is(kTextureMode, 0));
  toward(m.pink, target_[kTextureLevel] * is(kTextureMode, 1));
  toward(m.chiff, target_[kTextureLevel] * is(kTextureMode, 2));
  toward(m.drive,
         1.0f + 6.0f * target_[kPreFilterDrive] * target_[kPreFilterDrive]);
  toward(m.lp24, is(kFilterMode, 0));
  toward(m.lp12, is(kFilterMode, 1));
  toward(m.bp, is(kFilterMode, 2));
  control_.mix = seeded_ ? was : m;
  VoiceMix& d = control_.mix_step;
  const auto slope = [&](float VoiceMix::*f) {
    d.*f = (m.*f - control_.mix.*f) / kControlSamples;
  };
  for (auto f :
       {&VoiceMix::a, &VoiceMix::sub, &VoiceMix::analog, &VoiceMix::fm,
        &VoiceMix::vinyl, &VoiceMix::pink, &VoiceMix::chiff, &VoiceMix::drive,
        &VoiceMix::lp24, &VoiceMix::lp12, &VoiceMix::bp})
    slope(f);

  // LFO 1: synced, its phase IS the island's position; free, it runs.
  const int cycles = kLfoCyclesPerQ[(size_t)std::lround(target_[kLfoSync])];
  if (cycles > 0) {
    const int64_t span = grid_.q;
    const int64_t into = (now_ - grid_.zero) % span;
    const double turn =
        (double)(into < 0 ? into + span : into) / (double)span * cycles;
    lfo_phase_ = (float)(turn - std::floor(turn));
  } else {
    const float next = lfo_phase_ + p[kLfoRate] * kControlSamples / sr;
    if (next >= 1.0f) ++lfo_cycle_;
    lfo_phase_ = wrapTurn(next);
  }
  float lfo = 0.0f;
  switch ((int)std::lround(target_[kLfoWave])) {
    case 0:
      lfo = sinTurn(lfo_phase_);
      break;
    case 1:
      lfo = lfo_phase_ < 0.5f ? 4.0f * lfo_phase_ - 1.0f
                              : 3.0f - 4.0f * lfo_phase_;
      break;
    case 2: {
      // A new level each cycle: by its place in the bar, or, running
      // free, by count (never by rate · time: turning the rate late in a
      // session would race through hundreds of levels).
      const int64_t cycle =
          cycles > 0
              ? ArpGrid::posMod(
                    ArpGrid::floorDiv((now_ - grid_.zero) * cycles, grid_.q),
                    cycles)
              : lfo_cycle_;
      lfo = (float)(mix64((uint64_t)cycle) >> 40) / 8388608.0f - 1.0f;
      break;
    }
    default:
      lfo = 1.0f - 2.0f * lfo_phase_;
      break;
  }
  // Softened at its corners, so a ramp or a random step never clicks.
  const float corner = onePole(0.004 * ticks);
  lfo_value_ = seeded_ ? lfo_value_ + (lfo - lfo_value_) * corner : lfo;
  const float depth =
      std::min(1.0f, target_[kLfoDepth] + wheel_s_ * target_[kWheelToLfo] +
                         touch_s_ * target_[kTouchToLfo]);
  for (int t = 0; t < (int)lfo_to_.size(); ++t)
    toward(lfo_to_[(size_t)t], depth * is(kLfoTarget, t));

  vibrato_phase_ = wrapTurn(vibrato_phase_ + 5.3f * kControlSamples / sr);
  wow_phase_ = wrapTurn(wow_phase_ + 0.73f * kControlSamples / sr);
  flutter_phase_ = wrapTurn(flutter_phase_ + 6.1f * kControlSamples / sr);
  // The wow leans one way, as a worn capstan does.
  const float wow_wave = sinTurn(wow_phase_);
  const float wow =
      p[kTapeWow] * (0.16f * (wow_wave + 0.35f * wow_wave * wow_wave) +
                     0.045f * sinTurn(flutter_phase_));
  control_.bend_semi =
      bend_s_ * target_[kBendRange] + wow + 0.45f * lfo_to_[3] * lfo_value_ +
      0.5f * wheel_s_ * p[kWheelToVibrato] * sinTurn(vibrato_phase_);
  control_.cutoff_oct =
      2.2f * lfo_to_[0] * lfo_value_ + touch_s_ * p[kTouchToCutoff];
  control_.pw_offset = 0.35f * lfo_to_[4] * lfo_value_;
  control_.glide =
      p[kGlide] < 1.0f ? 1.0f : onePole(p[kGlide] * 0.001 / 3.0 * ticks);

  // A stage's time is when it has covered 95 % of its way (three time
  // constants); the attack's, when it arrives.
  const auto env = [&](ParamId at, ParamId dt, ParamId s, ParamId rt) {
    const auto coeff = [&](float ms, double constants) {
      return onePole(ms * 0.001 * sr_ / constants);
    };
    return VoiceControl::Env{
        coeff(p[at],
              std::log(Envelope::kOvershoot / (Envelope::kOvershoot - 1.0f))),
        coeff(p[dt], 3.0), p[s], coeff(p[rt], 3.0)};
  };
  control_.amp = env(kAmpAttack, kAmpDecay, kAmpSustain, kAmpRelease);
  control_.mod = env(kModAttack, kModDecay, kModSustain, kModRelease);
  control_.fm_decay = onePole(p[kFmDecay] * 0.001 * sr_ / 3.0);
  control_.chiff_decay = onePole(0.012 * sr_);
  control_.fast = onePole(0.0004 * sr_);

  fx_control_.drive = p[kTapeDrive];
  fx_control_.bandwidth = p[kLofiBandwidth];
  fx_control_.crush = p[kLofiCrush];
  fx_control_.chorus = p[kChorusMix];
  fx_control_.chorus_rate = p[kChorusRate];
  fx_control_.trim =
      trim_ * (1.0f - 0.12f * p[kTapeWow] * (0.5f + 0.5f * wow_wave));
  const float trem = 1.0f - 0.45f * lfo_to_[2] * (1.0f - lfo_value_);
  // The pan keeps its power whatever the tremolo does over it.
  const float pan_l = 1.0f - 0.75f * lfo_to_[1] * lfo_value_;
  const float pan_r = 1.0f + 0.75f * lfo_to_[1] * lfo_value_;
  const float pan_norm = std::sqrt(2.0f / (pan_l * pan_l + pan_r * pan_r));
  fx_control_.pan_l = trem * pan_norm * pan_l;
  fx_control_.pan_r = trem * pan_norm * pan_r;

  for (auto& v : voices_)
    if (v.active()) v.control(control_, !seeded_);
  seeded_ = true;
}

// ===== The block =====

void SynthEngine::process(float* l, float* r, int n,
                          const juce::MidiBuffer& midi,
                          const BlockClock& clock) {
  // The voices' tails run into denormals, which cost four times the CPU.
  const juce::ScopedNoDenormals no_denormals;
  if (n <= 0) return;
  juce::FloatVectorOperations::clear(l, n);
  juce::FloatVectorOperations::clear(r, n);

  if (mailbox_.take()) {
    targets_stale_ = true;
    if (mailbox_.current().mono != mono_) {
      arp_.silence([this](int k, float) { stopNote(k); });
      for (auto& v : voices_) v.release();
      mono_count_ = 0;
      mono_ = mailbox_.current().mono;
    }
  }
  for (int m = 0; m < kMacroCount; ++m) {
    const float v = dials.macro[(size_t)m].load(std::memory_order_relaxed);
    if (v == macro_seen_[(size_t)m]) continue;
    macro_seen_[(size_t)m] = v;
    targets_stale_ = true;
  }

  // THE CLOCK: the island's while it plays; standing still, the synth
  // counts on from where it stopped, so a held chord keeps arpeggiating.
  if (clock.is_playing) now_ = clock.island_pos;
  grid_.zero = clock.quantum > 0 ? clock.island_zero : 0;
  grid_.q = clock.quantum > 0 ? clock.quantum : QArp::fallbackQuantum(sr_);
  const bool was_latched = arp_settings_.latch;
  arp_settings_ = arpSettings();
  grid_.n = arp_settings_.division;
  grid_.swing = arp_settings_.swing;
  if (was_latched && !arp_settings_.latch) arp_.unlatch();
  switchArp(dials.arp_on.load() >= 0.5f);

  auto event = midi.begin();
  const auto end = midi.end();
  for (int pos = 0; pos < n;) {
    // The tick first: a strike reads the control it makes.
    const bool fresh = tick_at_ == 0;
    if (fresh) tick();
    for (; event != end && (*event).samplePosition <= pos; ++event)
      handle((*event).data, (*event).numBytes);
    if (arpOn())
      arp_.run(arp_settings_, grid_, now_, [this](int k, float v) {
        v > 0.0f ? playNote(k, v) : stopNote(k);
      });

    int run = std::min(n - pos, kControlSamples - tick_at_);
    if (event != end) run = std::min(run, (*event).samplePosition - pos);
    if (arpOn()) run = (int)arp_.untilNext(grid_, now_, run);

    bool any = false;
    for (auto& v : voices_) {
      if (!v.active() && !v.waiting()) continue;
      any = true;
      v.render(l + pos, r + pos, run, tick_at_, control_);
    }
    quiet_ = any ? 0 : quiet_ + run;
    if (quiet_ < (int)(kBusTailSeconds * sr_)) {
      fx_.process(l + pos, r + pos, run, fx_control_, fresh);
    } else {
      // The bus has rung out and rests. It wakes as new, with the next
      // sound's settings, not gliding there from the last one's.
      if (quiet_ - run < (int)(kBusTailSeconds * sr_)) fx_.reset();
      quiet_ = (int)(kBusTailSeconds * sr_);  // held: never overflows
    }
    arp_.advance(run);
    now_ += run;
    pos += run;
    tick_at_ = (tick_at_ + run) % kControlSamples;
  }

  // Unreachable with clamped recipes; a NaN must still never reach the
  // speakers or live on in a filter.
  float broken = 0.0f;  // 0 · NaN and 0 · ∞ are NaN, and stay
  for (int i = 0; i < n; ++i) broken += 0.0f * l[i] + 0.0f * r[i];
  if (!std::isfinite(broken)) {
    juce::FloatVectorOperations::clear(l, n);
    juce::FloatVectorOperations::clear(r, n);
    for (auto& v : voices_) v.reset();
    fx_.reset();
  }

  int live = 0;
  for (const auto& v : voices_) live += v.active() || v.waiting() ? 1 : 0;
  voices_live_.store(live, std::memory_order_relaxed);
  arp_step_.store(arpOn() && arp_.hasPool() ? arp_.lastStep() : -1,
                  std::memory_order_relaxed);
  sounding_.store(live > 0 || (arpOn() && arp_.hasPool()) ||
                      quiet_ < (int)(kBusTailSeconds * sr_),
                  std::memory_order_relaxed);
}

}  // namespace celestrian::dsp::synth
