#pragma once

#include <array>
#include <atomic>

#include "effects.h"
#include "loudness.h"

namespace celestrian::dsp {

/**
 * THE LOOKAHEAD GAIN SMOOTHER, shared by Finish's limiter and the
 * source trim (docs/master_bus.md §2–§3). Fed one TARGET gain per
 * sample (≤ 1: what that sample needs), it answers the gain for the
 * sample `delay()` samples back, and guarantees
 *
 *     answer ≤ the target that sample was fed with,
 *
 * so audio delayed by `delay()` and multiplied by the answer never
 * exceeds what the targets asked. The shape: a sliding minimum over the
 * lookahead window, an exponential release, then a boxcar of the window
 * (a linear ramp into every reduction — no gain step).
 *
 * Audio thread: fixed storage, no heap.
 */
class LookaheadGain {
 public:
  static constexpr int kMaxWindow = 256;

  /** `window` samples of lookahead (clamped to [2, kMaxWindow]);
   * `release_seconds` is the release's time constant. Resets. */
  void prepare(int window, double release_seconds, double sample_rate);
  void reset();

  /** How far behind the newest input the answers run. */
  int delay() const { return window_ - 1; }

  /** Nothing is being reduced and nothing in the window asks for it. */
  bool idle() const { return ones_run_ >= window_; }

  float step(float target);

 private:
  int window_ = 2;
  float release_ = 0.0f;  // per-sample approach toward unity
  std::array<float, kMaxWindow> targets_{};
  std::array<float, kMaxWindow> box_{};
  int write_ = 0;
  float held_ = 1.0f;  // the window's minimum
  int hold_left_ = 0;  // steps until `held_` leaves the window
  float released_ = 1.0f;
  double box_sum_ = 0.0;
  int ones_run_ = 0;  // consecutive unity steps into the boxcar
};

/**
 * FINISH: the automatic master bus processor (docs/master_bus.md) —
 * HPF → Level → Tone → Glue → Makeup → Limiter, on fixed tuned settings
 * behind two parameters. The parameters follow the effects.h house
 * style (public atomics, clamped by the slot's table in fx_chain.cc).
 * Tone reads the mix as the offline report reads a file
 * (ToneBands::balanceOf) and corrects what the report would warn about:
 * a band outside the range the reference's songs span.
 *
 * prepare runs on the MESSAGE thread and precedes the first enable;
 * process / processStereo run on the audio thread. The MEASURE / FREEZE
 * verbs belong to the offline bounce (message thread, the device
 * callback detached — bounce.cc).
 */
class FxFinish {
 public:
  static constexpr int kToneBands = ToneBands::kCount;

  /** The level every later stage is tuned for, LUFS. */
  static constexpr float kWorkingLufs = -18.0f;
  /** The limiter's ceiling, linear (−1 dBFS). */
  static constexpr float kCeiling = 0.8912509f;
  /** The lookahead of the limiter — and of the source trim. */
  static constexpr double kLookaheadSeconds = 0.001;
  /** The source trim's deepest reduction per child at amount 1, dB. */
  static constexpr float kTrimDepthDb = 4.0f;

  std::atomic<float> amount{0.5f};
  std::atomic<float> target_lufs{-14.0f};

  void prepare(double sample_rate);
  void process(float* x, int n) { run(x, nullptr, n); }
  void processStereo(float* l, float* r, int n) { run(l, r, n); }

  /** The limiter's delay in samples at the prepared rate. */
  int lookaheadSamples() const { return lookahead_.load(); }
  /** The window that delay comes from: the source trim sizes its own
   * lookahead with it, so both stages delay alike. */
  static int lookaheadWindow(double sample_rate);

  // --- Readouts (any thread) ---
  /** The output's short-term loudness, LUFS; very negative = silence. */
  float outputLufs() const { return out_lufs_.load(); }
  /** The gain Level is applying, dB. */
  float levelDb() const { return level_shown_db_.load(); }
  /** The gain Tone is applying to band `i`, dB. */
  float toneDb(int i) const { return tone_shown_db_[(size_t)i].load(); }
  /** Glue's and the limiter's reduction, dB ≥ 0, with a short hold so a
   * 20 Hz poll sees a transient. */
  float glueReductionDb() const { return glue_shown_db_.load(); }
  float limitReductionDb() const { return limit_shown_db_.load(); }

  /** THE PREDICTED CEILING for the source trim (master_bus.md §3): the
   * peak the SUM may reach before Level, Glue and Makeup lift it to the
   * limiter's ceiling. Linear. */
  float trimCeiling() const { return trim_ceiling_.load(); }

  // --- The bounce's two passes (master_bus.md §5) ---
  /** Start measuring: the live adaptive state is set aside, everything
   * that remembers the live input starts over (the file does not depend
   * on what played before it), and the integrated loudness / band
   * energies of the input accumulate. */
  void beginMeasure();
  /** Hold Level and Tone at what the measurement found (neutral, when it
   * heard nothing over the gate). */
  void freezeFromMeasure();
  /** Back to the live follower, exactly as beginMeasure found it. */
  void endFreeze();

 private:
  enum class Mode { Live, Measure, Frozen };

  /** The follower's memory: what a bounce sets aside and restores. */
  struct Adaptive {
    double open_ms = 0.0;      // K-weighted mean square over the floor
    double open_weight = 1.0;  // (1 − c)^n: a reading's missing mass
    double loud_ms = 0.0;      // …and within the relative gate of it
    double loud_weight = 1.0;
    std::array<double, kToneBands> band_ms{};
    double band_weight = 1.0;
    float level_db = 0.0f;
    std::array<float, kToneBands> tone_db{};
  };

  void run(float* l, float* r, int n);
  void updateToneFilters();
  /** The Tone gains (dB, within ±`range_db`) a band-energy picture asks
   * for: what lies outside the reference's range, taken off. */
  static std::array<float, kToneBands> toneWanted(
      const std::array<double, kToneBands>& band_ms, float range_db);

  double sr_ = 44100.0;
  std::atomic<int> lookahead_{0};
  std::atomic<Mode> mode_{Mode::Live};

  // Filters, per channel where the signal passes through them.
  std::array<Biquad, 2> hpf_;
  std::array<std::array<Biquad, kToneBands>, 2> tone_;
  std::array<std::array<Biquad, 2>, 2> k_in_, k_out_;
  std::array<Biquad, 2> sidechain_hpf_;
  ToneBands bands_;  // the measuring bands

  // One-pole coefficients at the prepared rate.
  float c_gate_ = 0, c_loud_ = 0, c_band_ = 0, c_rms_ = 0, c_out_ = 0;
  float c_fast_att_ = 0, c_fast_rel_ = 0, c_slow_att_ = 0, c_slow_rel_ = 0;

  Adaptive live_;
  Adaptive set_aside_;
  double gate_ms_ = 0.0;
  double set_aside_gate_ms_ = 0.0;
  bool heard_ = false;  // the last block counted something over the gate
  std::array<float, kToneBands> tone_applied_db_{};
  bool tone_dirty_ = true;
  float level_gain_ = 1.0f;  // last block's end, for the ramp

  // The measurement of one bounce pass.
  double measure_loud_ = 0.0;
  std::array<double, kToneBands> measure_band_{};
  int64_t measure_count_ = 0;

  // Glue.
  double rms_ms_ = 0.0;
  float fast_db_ = 0.0f, slow_db_ = 0.0f;

  // Limiter.
  LookaheadGain limiter_;
  std::array<std::array<float, LookaheadGain::kMaxWindow>, 2> delay_{};
  int delay_write_ = 0;

  double out_ms_ = 0.0;
  std::atomic<float> out_lufs_{-120.0f};
  std::atomic<float> level_shown_db_{0.0f};
  std::array<std::atomic<float>, kToneBands> tone_shown_db_{};
  std::atomic<float> glue_shown_db_{0.0f};
  std::atomic<float> limit_shown_db_{0.0f};
  std::atomic<float> trim_ceiling_{kCeiling};
};

}  // namespace celestrian::dsp
