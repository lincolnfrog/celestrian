#pragma once

#include <array>
#include <cstdint>

#include "synth_math.h"
#include "synth_recipe.h"

namespace celestrian::dsp::synth {

/**
 * One voice (docs/synth.md §4.2): Osc A + sub + Osc B (analog or 2-op
 * FM) + texture → drive → ZDF filter → low trim → amp envelope → pan.
 * Audio thread only; no allocation.
 */

/** A choice parameter as weights that glide, so switching a filter mode
 * or an oscillator mode crossfades. */
struct VoiceMix {
  float a = 0, sub = 0, analog = 0, fm = 0, vinyl = 0, pink = 0, chiff = 0;
  float drive = 1, lp24 = 1, lp12 = 0, bp = 0;
};

/** What every voice shares, worked out once per control tick. */
struct VoiceControl {
  double sample_rate = 48000.0;
  std::array<float, kParamCount> p{};
  VoiceMix mix, mix_step;  // the mix at the tick's top, and per sample
  float bend_semi = 0.0f;  // wheel, tape wow and vibrato, together
  float cutoff_oct = 0.0f;
  float pw_offset = 0.0f;
  // One-pole coefficients of the envelopes (attack, decay, release).
  struct Env {
    float attack, decay, sustain, release;
  };
  Env amp{}, mod{};
  float fm_decay = 0.0f, chiff_decay = 0.0f, fast = 0.0f;
  float glide = 0.0f;  // per control tick
};

/** An exponential ADSR: each stage is a one-pole run, so any stage
 * starts from wherever the last one had got to. */
class Envelope {
 public:
  enum class Stage : uint8_t { Off, Attack, Decay, Release };
  void start() { stage_ = Stage::Attack; }
  void release() {
    if (stage_ != Stage::Off) stage_ = Stage::Release;
  }
  void kill() {
    stage_ = Stage::Off;
    value_ = 0.0f;
  }
  bool active() const { return stage_ != Stage::Off; }
  bool releasing() const { return stage_ == Stage::Release; }
  float value() const { return value_; }
  inline float next(const VoiceControl::Env& e) {
    switch (stage_) {
      case Stage::Attack:
        // Aimed past the top, so it arrives at speed and turns.
        value_ += (kOvershoot - value_) * e.attack;
        if (value_ >= 1.0f) {
          value_ = 1.0f;
          stage_ = Stage::Decay;
        }
        break;
      case Stage::Decay:
        value_ += (e.sustain - value_) * e.decay;
        break;
      case Stage::Release:
        value_ -= value_ * e.release;
        if (value_ < 1.0e-5f) kill();
        break;
      case Stage::Off:
        break;
    }
    return value_;
  }
  static constexpr float kOvershoot = 1.25f;

 private:
  Stage stage_ = Stage::Off;
  float value_ = 0.0f;
};

class SynthVoice {
 public:
  /** `index` seeds the voice's own character: its slop, drift and
   * place in the stereo field. */
  void init(int index);
  void reset();

  /** Strikes `note`. A voice that is sounding another note fades it out
   * over 4 ms first (`legato` instead slides to the new pitch). */
  void strike(int note, float velocity, const VoiceControl& c);
  void glideTo(int note);
  void release();
  /** Fades to silence over 4 ms. */
  void cut();

  bool active() const { return amp_.active(); }
  /** Sounding `note`, or about to. */
  bool plays(int note) const {
    return waiting_ ? wait_note_ == note
                    : amp_.active() && !cutting_ && note_ == note;
  }
  bool gated() const { return waiting_ || (gated_ && amp_.active()); }
  bool waiting() const { return waiting_; }
  float level() const { return waiting_ ? 1.0e3f : amp_.value() * level_; }
  /** When it was struck, in strikes: the older of two equals is taken. */
  uint32_t age = 0;

  /** The control tick: the voice's pitches and filter for the next
   * kControlSamples. */
  void control(const VoiceControl& c, bool snap);
  /** Adds `n` samples to l and r. `at` is where in the tick they start. */
  void render(float* l, float* r, int n, int at, const VoiceControl& c);

 private:
  void begin(const VoiceControl& c);
  float texture(const VoiceMix& m, float chiff_env);

  // Its character, fixed at init.
  float slop_pitch_ = 0, slop_cutoff_ = 0, place_ = 0;
  float drift_rate_a_ = 0, drift_rate_b_ = 0;
  uint32_t seed_ = 1;

  int note_ = 60, wait_note_ = 60;
  float velocity_ = 0, wait_velocity_ = 0;
  bool gated_ = false, waiting_ = false, wait_released_ = false;
  bool cutting_ = false;
  float cut_gain_ = 1.0f;
  float pitch_ = 60.0f;  // glides toward note_
  float level_ = 0.0f;   // velocity's

  Envelope amp_, mod_;
  float fm_env_ = 0, fm_env_target_ = 0;
  float chiff_env_ = 0, chiff_target_ = 0;

  float phase_a_ = 0, phase_sub_ = 0, phase_b_ = 0, phase_fm_ = 0;
  float inc_a_ = 0, inc_sub_ = 0, inc_b_ = 0, inc_fm_ = 0;
  float index_ = 0, index_step_ = 0;  // the FM index
  float pw_ = 0.5f, pw_step_ = 0;
  float g_ = 0.1f, g_step_ = 0, k_ = 1.4f, k_step_ = 0;
  float a1_ = 0, a2_ = 0, a3_ = 0, b1_ = 0, b2_ = 0, b3_ = 0;
  float drive_out_ = 1.0f;
  bool coeffs_stale_ = true;
  float hp_g_ = 0.01f, hp_a1_ = 1.0f;
  float gain_l_ = 0, gain_r_ = 0, gain_l_step_ = 0, gain_r_step_ = 0;
  float s1_ = 0, s2_ = 0, s3_ = 0, s4_ = 0;  // filter state
  float h1_ = 0, h2_ = 0;                    // low trim state
  float drift_a_ = 0, drift_b_ = 0;
  Noise noise_;
  std::array<float, 3> pink_{};
  float crackle_ = 0, crackle_lp_ = 0;
  float chiff_lp_ = 0, chiff_hp_ = 0;
};

}  // namespace celestrian::dsp::synth
