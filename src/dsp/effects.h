#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <vector>

namespace celestrian::dsp {

/**
 * The DSP of the four built-in effects (docs/session_view.md effects
 * bar). Slot identity, order, the parameters' keys and RANGES, and the
 * scope are the chain's (fx_chain.h); nothing here knows about slots.
 *
 * A parameter is a public atomic, read by a mono path (process) and a
 * stereo path (processStereo) that keeps its own DSP state per channel.
 * The DSP trusts it to be in range: every writer goes through the
 * slot's parameter table (fx_chain.cc), which clamps. Where a value out
 * of range would break the DSP and not only sound wrong — a reverb size
 * past its pre-delay line, an echo tone past fully open — the DSP holds
 * it to its range as well. process /
 * processStereo run on the audio thread (no allocation, no locks);
 * prepare runs on the MESSAGE thread and must precede the first enable.
 *
 * NO DIAL CLICKS: every parameter reaches the DSP through a Smoothed
 * glide, so a drag (or a jump from the UI or an undo) never steps the
 * signal. A smoother seeds at the first value it sees, so the first
 * block after prepare runs AT the parameter — a freshly enabled effect
 * does not fade in from zero.
 */

/** A signal past this (+120 dBFS) is a fault, not audio. */
inline constexpr float kSampleFault = 1.0e6f;

/** `x`, or silence where it is no audio: NaN, ±Inf, or past
 * kSampleFault. One comparison catches all three. */
inline float soundOrSilence(float x) {
  return std::abs(x) <= kSampleFault ? x : 0.0f;
}

/** soundOrSilence over `n` samples in place. A NaN that enters a
 * recursive filter never leaves it, so samples are checked where they
 * come from outside the engine (a file, a hosted plugin), where a rack
 * takes them in, and last of all before the device. Null is skipped.
 * Any thread. */
inline void silenceFaults(float* x, int n) {
  if (x == nullptr) return;
  for (int i = 0; i < n; ++i) x[i] = soundOrSilence(x[i]);
}

/** A one-pole parameter glide (see NO DIAL CLICKS). Stepped once per
 * sample, or once per chunk of samples when it was prepared at the
 * chunk rate. In double: a float glide toward a large target (a delay
 * of 96 000 samples) stalls short of it once a step rounds away, so it
 * would never land. Audio thread after prepare. */
class Smoothed {
 public:
  /** `rate` steps per second; `ms` is the time constant. Unseeds. */
  void prepare(double rate, double ms) {
    coeff_ = std::exp(-1.0 / (ms * 0.001 * rate));
    seeded_ = false;
  }
  /** The next value on the way to `target`. */
  inline double next(double target) {
    if (!seeded_) {
      value_ = target;
      seeded_ = true;
      return value_;
    }
    value_ = target + coeff_ * (value_ - target);
    // Land exactly, so a settled glide is the parameter bit for bit.
    if (std::abs(value_ - target) <= 1.0e-9 * (1.0 + std::abs(target)))
      value_ = target;
    return value_;
  }
  double value() const { return value_; }
  bool seeded() const { return seeded_; }

 private:
  double value_ = 0.0;
  double coeff_ = 0.0;
  bool seeded_ = false;
};

/** RBJ biquad (Audio EQ Cookbook), transposed direct form II. A
 * frequency past 0.45 of the rate is held there: the recipes are
 * unstable at and over Nyquist, and a file or a headset may run at
 * 8 kHz. */
class Biquad {
 public:
  void setLowShelf(double sr, double f0, double gainDb);
  void setPeaking(double sr, double f0, double q, double gainDb);
  void setHighShelf(double sr, double f0, double gainDb);
  void setLowPass(double sr, double f0, double q);
  void setHighPass(double sr, double f0, double q);
  /** Raw transfer-function terms (a0 normalizes), for a filter the
   * cookbook has no recipe for (finish.cc's K-weighting). */
  void setCoefficients(double b0, double b1, double b2, double a0, double a1,
                       double a2) {
    set(b0, b1, b2, a0, a1, a2);
  }
  /** H(e^jw) at `w` radians per sample: what the filter does to a
   * sinusoid there (message thread: analysis, not audio). */
  std::complex<double> response(double w) const;
  void reset() { z1_ = z2_ = 0.0; }
  inline float processSample(float x) {
    const double y = b0_ * x + z1_;
    z1_ = b1_ * x - a1_ * y + z2_;
    z2_ = b2_ * x - a2_ * y;
    return (float)y;
  }

 private:
  /** The terms shared by the two shelf recipes (cookbook notation:
   * A = 10^(dB/40), cw = cos ω0, sq = 2√A·α at slope S). */
  struct ShelfTerms {
    double A, cw, sq;
  };
  static ShelfTerms shelfTerms(double sample_rate, double f0, double gain_db);

  void set(double b0, double b1, double b2, double a0, double a1, double a2);
  double b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
  double z1_ = 0, z2_ = 0;
};

/** Tone EQ: low-cut, low shelf @120 Hz, a sweepable mid peak, high
 * shelf @6 kHz. `mid_freq` and `low_cut` are 0…1 dial POSITIONS (the
 * dial is logarithmic in Hz — see midFreqHz / lowCutHz); `low_cut` 0 is
 * off. */
class FxEQ {
 public:
  std::atomic<float> low_db{0.0f}, mid_db{0.0f}, high_db{0.0f};
  std::atomic<float> mid_freq{0.5f};  // 0…1 → 200 Hz … 5 kHz (1 kHz at 0.5)
  std::atomic<float> low_cut{0.0f};  // 0…1 → off, then 20 … 400 Hz

  /** The mid band's centre for a dial position. */
  static double midFreqHz(double position);
  /** The low-cut corner for a dial position (≤ 20 Hz is off). */
  static double lowCutHz(double position);

  void prepare(double sampleRate);
  void process(float* x, int n) { run(x, nullptr, n); }
  void processStereo(float* l, float* r, int n) { run(l, r, n); }
  /** Kept for callers that changed a band: the glide picks every change
   * up by itself. */
  void markDirty() {}

 private:
  void run(float* l, float* r, int n);
  void updateCoeffs();
  double sr_ = 44100.0;
  // Glides, stepped once per coefficient chunk.
  Smoothed low_s_, mid_s_, high_s_, freq_s_, cut_s_;
  bool cut_live_ = false;           // the low-cut is in the path
  std::array<float, 5> applied_{};  // the glides the filters were set for
  std::array<Biquad, 2> cut_, low_, mid_, high_;  // [channel]
};

/** Compressor: one AMOUNT dial and a CHARACTER — Gentle (0), Punch (1),
 * Squash (2) — that sets ratio, knee, attack, release and detector.
 * Soft knee; automatic makeup so turning it up evens the level out
 * rather than making it louder; `gain_db` is a plain output trim. */
class FxCompressor {
 public:
  /** The threshold at full amount, dB (amount 0 = 0 dBFS). */
  static constexpr float kAmountRangeDb = 36.0f;
  static constexpr int kCharacters = 3;

  std::atomic<float> amount{0.5f};
  std::atomic<float> character{1.0f};  // rounded to 0…2
  std::atomic<float> gain_db{0.0f};

  void prepare(double sampleRate);
  void process(float* x, int n) { run(x, nullptr, n); }
  /** Stereo-linked: one detector from both channels, same gain to both. */
  void processStereo(float* l, float* r, int n) { run(l, r, n); }

  /** Live gain reduction in dB (≥ 0), for the UI's GR meter. */
  float currentGainReductionDb() const { return gr_db_.load(); }

  /** The ratio a character sets. */
  static float ratioOf(int character);
  /** The automatic makeup, dB, for a threshold and ratio: half the
   * reduction the hard-kneed curve applies to a full-scale signal (so
   * amount 0 has none). */
  static float autoMakeupDb(float threshold_db, float ratio) {
    return 0.5f * -threshold_db * (1.0f - 1.0f / ratio);
  }

  /** The static curve's reduction for a level, dB ≥ 0 (tests, UI). */
  static float staticReductionDb(float level_db, float threshold_db,
                                 float ratio, float knee_db);

 private:
  void run(float* l, float* r, int n);

  double sr_ = 44100.0;
  float rms_ms_ = 0.0f;    // the RMS detector's mean square
  float gr_state_ = 0.0f;  // the smoothed reduction, dB
  // Glides, stepped once per chunk: the derived curve, so a character
  // switch slides instead of jumping.
  Smoothed thr_s_, ratio_s_, knee_s_, rms_s_, att_s_, rel_s_, out_s_;
  std::atomic<float> gr_db_{0.0f};
};

/** Echo: a preallocated line read with cubic interpolation. `time_s` is
 * the free time; `sync` > 0 locks it to a fraction of the loop (Q —
 * kSyncFractions), when the loop exists. Repeats darken (`tone` sets
 * how much) and saturate gently; `ping_pong` 1 bounces them L↔R.
 * The delay GLIDES to a new time like tape, never jumps. */
class FxEcho {
 public:
  /** The delay line's length: the longest delay it can play. A synced
   * time longer than this halves until it fits (still on the grid). */
  static constexpr double kLineSeconds = 2.0;
  /** `sync` n > 0 is this fraction of Q: 1/2, 1/2T, 1/4, 1/4T, 1/8.,
   * 1/8, 1/8T, 1/16 (Q is one bar). */
  static constexpr std::array<double, 9> kSyncFractions = {
      0.0,      1.0 / 2, 1.0 / 3,  1.0 / 4, 1.0 / 6,
      3.0 / 16, 1.0 / 8, 1.0 / 12, 1.0 / 16};

  std::atomic<float> time_s{0.35f};
  std::atomic<float> sync{0.0f};  // rounded; 0 = free
  std::atomic<float> feedback{0.35f};
  std::atomic<float> mix{0.35f};
  std::atomic<float> tone{0.5f};       // 0 dark … 1 bright repeats
  std::atomic<float> ping_pong{0.0f};  // 0 / 1

  void prepare(double sampleRate);  // message thread: allocates the lines
  /** Audio thread, before process: the loop's length in samples (0 =
   * no loop yet). */
  void setQuantum(int64_t samples) { quantum_ = samples; }
  void process(float* x, int n) { run(x, nullptr, n); }
  void processStereo(float* l, float* r, int n) { run(l, r, n); }

  /** True while the echo's two sides differ: ping-pong is on, or is
   * gliding off, or the two lines still hold repeats that are not each
   * other's. A mono pass stays stereo for as long (EchoSlot::
   * wantsStereo), so what ping-pong bounced rings out on the side it was
   * on and the switch never clicks. A mono pass writes the right line as
   * the left's twin, so the next stereo pass finds nothing old in it.
   * Audio-thread safe. */
  bool sidesDiffer() const {
    return ping_pong.load() >= 0.5f || sides_differ_.load();
  }

  /** The delay the echo is heading for, in samples, for `quantum` —
   * the synced time when sync is on and the loop exists, else the free
   * time; always inside the line. */
  double targetDelaySamples(int64_t quantum) const;

 private:
  void run(float* l, float* r, int n);
  float readAt(const std::vector<float>& line, double delay) const;

  double sr_ = 44100.0;
  int64_t quantum_ = 0;
  std::vector<float> line_;    // sized in prepare; empty = not ready
  std::vector<float> line_r_;  // right-channel twin line
  int write_ = 0;
  // The stereo samples still to run before the two lines count as
  // twins: a whole line's length from the last sample written to them
  // that differed (run).
  int twin_countdown_ = 0;
  std::atomic<bool> sides_differ_{false};
  Smoothed delay_s_, fb_s_, mix_s_;  // per sample (delay: the tape glide)
  Smoothed tone_s_, pp_s_;           // per chunk
  // Per channel: the repeats' tone (one-pole low-pass, on the write
  // path) and the rumble guard (one-pole high-pass, on the feedback).
  std::array<float, 2> lp_z_{}, hp_x_{}, hp_y_{};
};

/** Reverb: an 8-line feedback delay network with input diffusion,
 * gently modulated lines (no metallic ring), a pre-delay that grows
 * with size, and low/high cuts on the wet signal only. `size` sets the
 * decay (≈0.4 … 8 s), `tone` how bright the tail is, `mix` the
 * equal-power dry/wet crossfade. */
class FxReverb {
 public:
  static constexpr int kLines = 8;
  static constexpr int kDiffusers = 4;

  std::atomic<float> size{0.5f};
  std::atomic<float> tone{0.5f};
  std::atomic<float> mix{0.3f};

  /** The decay time (RT60, s) for a size. */
  static double decaySeconds(double size);

  void prepare(double sampleRate);
  void process(float* x, int n) { run(x, nullptr, n); }
  void processStereo(float* l, float* r, int n) { run(l, r, n); }
  /** Kept for callers that changed a dial: the glide picks it up. */
  void markDirty() {}

 private:
  void run(float* l, float* r, int n);
  void updateChunk();
  void updateSize(float size_now);
  void updateTone(float tone_now);
  /** A delay line: a buffer and its write head. */
  struct Line {
    std::vector<float> buf;
    int write = 0;
    inline void push(float x) {
      buf[(size_t)write] = x;
      if (++write >= (int)buf.size()) write = 0;
    }
    /** The sample `d` behind the newest (≥ 1), linear between taps. */
    inline float tap(float d) const {
      const int size = (int)buf.size();
      const int i = (int)d;
      const float f = d - (float)i;
      int a = write - i;
      if (a < 0) a += size;
      int b = a - 1;
      if (b < 0) b += size;
      return buf[(size_t)a] * (1.0f - f) + buf[(size_t)b] * f;
    }
  };

  double sr_ = 44100.0;
  Line pre_;
  std::array<Line, kDiffusers> diff_;
  std::array<int, kDiffusers> diff_len_{};
  std::array<Line, kLines> lines_;
  std::array<float, kLines> len_{};   // each line's nominal delay, samples
  std::array<float, kLines> gain_{};  // its decay per pass
  std::array<float, kLines> damp_z_{};
  // The modulation: a rotating phasor per line.
  std::array<float, kLines> mod_c_{}, mod_s_{}, mod_rc_{}, mod_rs_{};
  float mod_depth_ = 0.0f;
  int mod_renorm_ = 0;
  float damp_coeff_ = 0.0f;
  std::array<std::array<Biquad, 2>, 2> wet_filters_;  // [channel][hp, lp]
  Smoothed size_s_, tone_s_, mix_s_;                  // per chunk
  Smoothed pre_s_;  // per sample: the pre-delay glides
  float pre_target_ = 1.0f;
  float tone_applied_ = -1.0f;  // the tone the filters were set for
  float size_applied_ = -1.0f;  // the size the decay was set for
  // The dry/wet gains at the last chunk's end: each chunk ramps from
  // them to its own, so a mix move never steps.
  float dry_prev_ = 1.0f, wet_prev_ = 0.0f;
};

}  // namespace celestrian::dsp
