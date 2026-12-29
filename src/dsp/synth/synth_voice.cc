#include "synth_voice.h"

#include <algorithm>
#include <cmath>

namespace celestrian::dsp::synth {

namespace {
constexpr float kPi = 3.14159265f;
/** Velocity 90 is where a recipe sounds as written: harder opens it up,
 * softer closes it down. */
constexpr float kReferenceVelocity = 90.0f / 127.0f;
constexpr float kVoiceGain = 0.24f;
constexpr float kCutSeconds = 0.004f;

/** A phase one step on (both under a turn). */
inline float stepTurn(float x, float by) {
  x += by;
  return x >= 1.0f ? x - 1.0f : x;
}

/** The PolyBLEP residual of a unit step at phase 0. */
inline float blep(float t, float dt) {
  if (t < dt) {
    t /= dt;
    return t + t - t * t - 1.0f;
  }
  if (t > 1.0f - dt) {
    t = (t - 1.0f) / dt;
    return t * t + t + t + 1.0f;
  }
  return 0.0f;
}

// Every shape starts its fundamental as +sin, so morphing between two
// never cancels.
inline float triangle(float t) {
  return t < 0.25f ? 4.0f * t : t < 0.75f ? 2.0f - 4.0f * t : 4.0f * t - 4.0f;
}
inline float saw(float t, float dt) { return 1.0f - 2.0f * t + blep(t, dt); }
inline float pulse(float t, float dt, float pw) {
  const float naive = t < pw ? 1.0f : -1.0f;
  return naive + blep(t, dt) - blep(stepTurn(t, 1.0f - pw), dt) -
         (2.0f * pw - 1.0f);  // a narrow pulse's own DC
}

/** 0 sine → ⅓ triangle → ⅔ saw → 1 pulse. */
inline float morph(float shape, float t, float dt, float pw) {
  const float x = shape * 3.0f;
  if (x <= 1.0f) return lerp(sinTurn(t), triangle(t), x);
  if (x <= 2.0f) return lerp(triangle(t), saw(t, dt), x - 1.0f);
  return lerp(saw(t, dt), pulse(t, dt, pw), std::min(1.0f, x - 2.0f));
}

/** 0 sine → ½ triangle → 1 square. */
inline float subWave(float shape, float t, float dt) {
  const float x = shape * 2.0f;
  if (x <= 1.0f) return lerp(sinTurn(t), triangle(t), x);
  return lerp(triangle(t), 0.8f * pulse(t, dt, 0.5f), std::min(1.0f, x - 1.0f));
}
}  // namespace

void SynthVoice::init(int index) {
  seed_ = (uint32_t)mix64((uint64_t)index + 1) | 1u;
  Noise n{seed_};
  slop_pitch_ = n.next();
  slop_cutoff_ = n.next();
  drift_rate_a_ = 0.15f + 0.20f * std::abs(n.next());
  drift_rate_b_ = 0.35f + 0.25f * std::abs(n.next());
  // Voices alternate sides, each pair further out.
  const float out = (float)(index / 2 + 1) / 6.0f;
  place_ = (index % 2 == 0 ? -1.0f : 1.0f) * std::min(1.0f, out);
  reset();
}

void SynthVoice::reset() {
  amp_.kill();
  mod_.kill();
  gated_ = waiting_ = cutting_ = false;
  cut_gain_ = 1.0f;
  fm_env_ = fm_env_target_ = chiff_env_ = chiff_target_ = 0.0f;
  s1_ = s2_ = s3_ = s4_ = h1_ = h2_ = 0.0f;
  noise_.s = seed_;
  pink_.fill(0.0f);
  crackle_ = crackle_lp_ = chiff_lp_ = chiff_hp_ = 0.0f;
  Noise n{seed_ * 31u | 1u};
  drift_a_ = std::abs(n.next()) * 0.999f;
  drift_b_ = std::abs(n.next()) * 0.999f;
}

void SynthVoice::strike(int note, float velocity, const VoiceControl& c) {
  wait_note_ = note;
  wait_velocity_ = velocity;
  wait_released_ = false;
  if (amp_.active() && (cutting_ || note != note_)) {
    waiting_ = true;
    cutting_ = true;
    return;
  }
  begin(c);
}

void SynthVoice::begin(const VoiceControl& c) {
  waiting_ = false;
  cutting_ = false;
  cut_gain_ = 1.0f;
  const bool fresh = !amp_.active();
  note_ = wait_note_;
  velocity_ = wait_velocity_;
  if (fresh) {
    phase_a_ = phase_sub_ = phase_b_ = phase_fm_ = 0.0f;
    s1_ = s2_ = s3_ = s4_ = h1_ = h2_ = 0.0f;
    fm_env_ = chiff_env_ = 0.0f;
    pitch_ = (float)note_;
    amp_.kill();
    mod_.kill();
  }
  coeffs_stale_ = true;
  amp_.start();
  mod_.start();
  fm_env_target_ = chiff_target_ = 1.0f;
  gated_ = !wait_released_;
  if (wait_released_) {
    amp_.release();
    mod_.release();
  }
  control(c, fresh);
}

void SynthVoice::glideTo(int note) {
  if (waiting_)
    wait_note_ = note;
  else
    note_ = note;
}

void SynthVoice::release() {
  if (waiting_) {
    wait_released_ = true;
    return;
  }
  gated_ = false;
  amp_.release();
  mod_.release();
}

void SynthVoice::cut() {
  waiting_ = false;
  gated_ = false;
  if (amp_.active()) cutting_ = true;
}

void SynthVoice::control(const VoiceControl& c, bool snap) {
  const auto& p = c.p;
  const float sr = (float)c.sample_rate;
  const float top_hz = 0.45f * sr;
  pitch_ += ((float)note_ - pitch_) * c.glide;

  drift_a_ = wrapTurn(drift_a_ + drift_rate_a_ * kControlSamples / sr);
  drift_b_ = wrapTurn(drift_b_ + drift_rate_b_ * kControlSamples / sr);
  const float drift = 0.6f * sinTurn(drift_a_) + 0.4f * sinTurn(drift_b_);
  const float cents =
      drift * p[kPitchDrift] + slop_pitch_ * 9.0f * p[kVoiceSlop];
  const float semi =
      pitch_ + c.bend_semi + 0.01f * cents + mod_.value() * p[kModToPitch];
  const auto hz = [&](float s) {
    return std::min(top_hz, 440.0f * std::exp2((s - 69.0f) / 12.0f));
  };
  const float base = hz(semi);
  inc_a_ = base / sr;
  inc_sub_ = inc_a_ * std::exp2(p[kSubOctave]);
  const float b_hz = hz(semi + p[kOscBSemi] + 0.01f * p[kOscBDetune]);
  inc_b_ = b_hz / sr;
  inc_fm_ = std::min(0.45f, inc_b_ * p[kFmRatio]);

  const float v = velocity_ / kReferenceVelocity;  // 1 at the reference
  const float fm_vel = lerp(1.0f, v * std::sqrt(v), p[kVelToFm]);
  const float fm_mod = lerp(1.0f, mod_.value(), p[kModToFm]);
  // The index stops where the sidebands would pass Nyquist and fold.
  const float index_room = std::max(0.0f, (0.5f - inc_b_) / inc_fm_ - 0.8f);
  const float index =
      std::min(7.0f * p[kFmDepth] * fm_vel * fm_env_ * fm_mod, index_room) /
      (2.0f * kPi);

  const float cut_oct = c.cutoff_oct + mod_.value() * p[kModToCutoff] +
                        (v - 1.0f) * 4.0f * p[kVelToCutoff] +
                        (pitch_ - 60.0f) / 12.0f * p[kFilterKeytrack] +
                        slop_cutoff_ * 0.3f * p[kVoiceSlop];
  const float fc = std::clamp(p[kFilterCutoff] * std::exp2(cut_oct), 25.0f,
                              std::min(18000.0f, top_hz));
  const float g = std::tan(kPi * fc / sr);
  const float k = lerp(1.42f, 0.05f, p[kFilterRes]);
  hp_g_ = std::tan(kPi * p[kHpf] / sr);

  const float pw = std::clamp(p[kOscAPw] + c.pw_offset, 0.08f, 0.92f);
  level_ = lerp(1.0f, v * std::sqrt(v), p[kVelToAmp]);
  const float angle = (1.0f + place_ * p[kStereoSpread]) * 0.25f * kPi;
  // Resonance thins a low-pass's bass: made up in proportion.
  const float gain = kVoiceGain * level_ * (1.0f + 0.9f * p[kFilterRes]);
  const float gl = gain * std::cos(angle) * 1.41421f;
  const float gr = gain * std::sin(angle) * 1.41421f;

  if (snap) {
    index_ = index;
    pw_ = pw;
    g_ = g;
    k_ = k;
    gain_l_ = gl;
    gain_r_ = gr;
  }
  constexpr float step = 1.0f / kControlSamples;
  index_step_ = (index - index_) * step;
  pw_step_ = (pw - pw_) * step;
  g_step_ = (g - g_) * step;
  k_step_ = (k - k_) * step;
  gain_l_step_ = (gl - gain_l_) * step;
  gain_r_step_ = (gr - gain_r_) * step;
}

float SynthVoice::texture(const VoiceMix& m, float chiff_env) {
  const float white = noise_.next();
  // Kellet's economy pink filter.
  pink_[0] = 0.99765f * pink_[0] + white * 0.0990460f;
  pink_[1] = 0.96300f * pink_[1] + white * 0.2965164f;
  pink_[2] = 0.57000f * pink_[2] + white * 1.0526913f;
  const float pink = 0.18f * (pink_[0] + pink_[1] + pink_[2] + white * 0.1848f);
  // Vinyl: a quiet bed with a sparse tick through a short decay.
  if ((noise_.bits() & 0xFFFu) == 0) crackle_ = noise_.next() * 2.5f;
  crackle_ *= 0.93f;
  crackle_lp_ += (crackle_ - crackle_lp_) * 0.35f;
  const float vinyl = 0.30f * pink + crackle_lp_;
  // Chiff: a band of noise at the strike.
  chiff_lp_ += (white - chiff_lp_) * 0.35f;
  chiff_hp_ += (chiff_lp_ - chiff_hp_) * 0.04f;
  const float chiff = 1.6f * (chiff_lp_ - chiff_hp_) * chiff_env;
  return m.vinyl * vinyl + m.pink * pink + m.chiff * chiff;
}

void SynthVoice::render(float* l, float* r, int n, int at,
                        const VoiceControl& c) {
  const float cut_step = 1.0f / (kCutSeconds * (float)c.sample_rate);
  VoiceMix m = c.mix;
  const VoiceMix& d = c.mix_step;
  const auto advance = [&](float by) {
    m.a += d.a * by;
    m.sub += d.sub * by;
    m.analog += d.analog * by;
    m.fm += d.fm * by;
    m.vinyl += d.vinyl * by;
    m.pink += d.pink * by;
    m.chiff += d.chiff * by;
    m.drive += d.drive * by;
    m.lp24 += d.lp24 * by;
    m.lp12 += d.lp12 * by;
    m.bp += d.bp * by;
  };
  if (at > 0) advance((float)at);
  const float shape_a = c.p[kOscAShape], shape_b = c.p[kOscBShape];
  const float shape_sub = c.p[kSubShape];
  const float hp_k = 1.41421f;
  const float hp_a1 = 1.0f / (1.0f + hp_g_ * (hp_g_ + hp_k));

  for (int i = 0; i < n; ++i) {
    if (!amp_.active()) {
      if (!waiting_) return;
      begin(c);
    }
    advance(1.0f);
    index_ += index_step_;
    pw_ += pw_step_;
    g_ += g_step_;
    k_ += k_step_;
    gain_l_ += gain_l_step_;
    gain_r_ += gain_r_step_;

    // The strike bursts rise fast rather than jump: a jump in the FM
    // index is a jump in the wave.
    fm_env_ += (fm_env_target_ - fm_env_) *
               (fm_env_target_ > 0.0f ? c.fast : c.fm_decay);
    if (fm_env_target_ > 0.0f && fm_env_ > 0.95f) fm_env_target_ = 0.0f;
    chiff_env_ += (chiff_target_ - chiff_env_) *
                  (chiff_target_ > 0.0f ? c.fast : c.chiff_decay);
    if (chiff_target_ > 0.0f && chiff_env_ > 0.95f) chiff_target_ = 0.0f;

    float x = 0.0f;
    if (m.a > 1.0e-5f) x += m.a * morph(shape_a, phase_a_, inc_a_, pw_);
    if (m.sub > 1.0e-5f) x += m.sub * subWave(shape_sub, phase_sub_, inc_sub_);
    if (m.analog > 1.0e-5f)
      x += m.analog * morph(shape_b, phase_b_, inc_b_, 0.5f);
    if (m.fm > 1.0e-5f)
      x += m.fm * sinTurn(wrapTurn(phase_b_ + index_ * sinTurn(phase_fm_)));
    if (m.vinyl + m.pink + m.chiff > 1.0e-5f) x += texture(m, chiff_env_);
    phase_a_ = stepTurn(phase_a_, inc_a_);
    phase_sub_ = stepTurn(phase_sub_, inc_sub_);
    phase_b_ = stepTurn(phase_b_, inc_b_);
    phase_fm_ = stepTurn(phase_fm_, inc_fm_);

    // The coefficients follow the glide every fourth sample of the tick.
    if (((at + i) & 3) == 0 || coeffs_stale_) {
      coeffs_stale_ = false;
      constexpr float k2 = 1.41421f;
      a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
      a2_ = g_ * a1_;
      a3_ = g_ * a2_;
      b1_ = 1.0f / (1.0f + g_ * (g_ + k2));
      b2_ = g_ * b1_;
      b3_ = g_ * b2_;
      drive_out_ = 1.0f / std::sqrt(m.drive);
    }
    // Drive: louder in, and brought back by about what it gained.
    x = softClip(x * m.drive) * drive_out_;

    // The filter: two zero-delay state-variable stages at one cutoff;
    // the first is the resonant one, and its state saturates.
    const float v3 = x - s2_;
    const float band = a1_ * s1_ + a2_ * v3;
    const float low = s2_ + a2_ * s1_ + a3_ * v3;
    s1_ = 2.5f * softClip((2.0f * band - s1_) * 0.4f);
    s2_ = 2.0f * low - s2_;
    const float w3 = low - s4_;
    const float band2 = b1_ * s3_ + b2_ * w3;
    const float low2 = s4_ + b2_ * s3_ + b3_ * w3;
    s3_ = 2.0f * band2 - s3_;
    s4_ = 2.0f * low2 - s4_;
    float y = m.lp24 * low2 + m.lp12 * low + m.bp * band * 1.4f;

    // The low trim.
    const float h3 = y - h2_;
    const float hb = hp_a1 * h1_ + hp_g_ * hp_a1 * h3;
    const float hl = h2_ + hp_g_ * hb;
    h1_ = 2.0f * hb - h1_;
    h2_ = 2.0f * hl - h2_;
    y = y - hp_k * hb - hl;

    mod_.next(c.mod);
    y *= amp_.next(c.amp);
    if (cutting_) {
      cut_gain_ -= cut_step;
      if (cut_gain_ <= 0.0f) {
        amp_.kill();
        mod_.kill();
        cutting_ = false;
        cut_gain_ = 1.0f;
        continue;
      }
      y *= cut_gain_;
    }
    l[i] += y * gain_l_;
    r[i] += y * gain_r_;
  }
}

}  // namespace celestrian::dsp::synth
