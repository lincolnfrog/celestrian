#include "finish.h"

#include <algorithm>
#include <cmath>

namespace celestrian::dsp {

namespace {
// --- HPF: subsonic hygiene ---
constexpr double kHpfHz = 28.0;
constexpr double kButterworthQ = 0.70710678;

// --- Level ---
// The gate: under this K-weighted momentary loudness nothing is
// measured and nothing adapts (silence must not pull the gain up).
constexpr float kGateLufs = -60.0f;
// …and nothing counts that is this far under the mix's own loudness
// (BS.1770's relative gate): the gaps between hits are not the mix.
constexpr double kRelativeGate = 0.1;  // −10 LU, as a power ratio
constexpr double kGateSeconds = 0.1;   // the gate's (momentary) reading
constexpr double kLoudSeconds = 3.0;   // the follower's (short-term) reading
constexpr float kLevelRangeDb = 12.0f;
constexpr double kLevelFallSeconds = 1.5;
constexpr double kLevelRiseSeconds = 4.0;
// A reading is used once this much of its mass is real signal.
constexpr double kLoudReady = 0.05;

// --- Tone ---
// The measuring crossovers between the five bands, Hz.
constexpr std::array<double, FxFinish::kToneBands - 1> kBandEdgeHz = {
    80.0, 300.0, 2000.0, 7000.0};
// The correcting filters: a shelf at each end, a wide bell per middle
// band (centre = the band's geometric middle).
constexpr double kToneSubShelfHz = 80.0;
constexpr double kToneLowHz = 155.0, kToneLowQ = 0.9;
constexpr double kToneMidHz = 775.0, kToneMidQ = 0.5;
constexpr double kTonePresenceHz = 3700.0, kTonePresenceQ = 0.8;
constexpr double kToneAirShelfHz = 7000.0;
// The balance Tone steers toward: power falling this fast with
// frequency (S ∝ f^-1.5 is −4.5 dB per octave).
constexpr double kTargetSlopeExponent = -1.5;
constexpr double kTargetLowHz = 30.0, kTargetHighHz = 18000.0;
constexpr int kTargetPoints = 400;
constexpr float kToneRangeDb = 3.0f;
// Half of a deviation is corrected: toward the slope, not onto it.
constexpr float kToneCorrection = 0.5f;
// A band this far under its share is ABSENT, not unbalanced: no boost.
constexpr float kToneAbsentDb = -24.0f;
constexpr double kBandSeconds = 8.0;
constexpr double kToneSeconds = 4.0;
constexpr double kToneReady = 0.1;
constexpr float kToneRecalcDb = 0.05f;

// --- Glue ---
constexpr double kSidechainHpfHz = 90.0;
constexpr double kRmsSeconds = 0.010;
// Per-channel RMS, dBFS. The working level puts a mix's average about
// here, so the average sits in the knee and the loud passages over it.
constexpr float kGlueThresholdDb = -20.0f;
constexpr float kGlueKneeDb = 6.0f;
constexpr float kGlueRatioSpan = 1.5f;  // ratio = 1 + span × amount
constexpr double kFastAttack = 0.030, kFastRelease = 0.100;
constexpr double kSlowAttack = 0.600, kSlowRelease = 1.500;

// --- Limiter ---
constexpr double kLimiterReleaseSeconds = 0.080;

// --- Readouts ---
constexpr double kOutSeconds = 1.0;
constexpr float kShownFallDbPerSecond = 12.0f;
constexpr float kSilenceLufs = -120.0f;

constexpr double kTinyPower = 1.0e-12;

float dbToGain(float db) { return std::exp(db * 0.11512925f); }

/** BS.1770 loudness of a K-weighted mean square summed over channels. */
float msToLufs(double ms) {
  return ms > kTinyPower ? -0.691f + 10.0f * (float)std::log10(ms)
                         : kSilenceLufs;
}

double lufsToMs(float lufs) { return std::pow(10.0, (lufs + 0.691) / 10.0); }

float onePole(double seconds, double sample_rate) {
  return (float)(1.0 - std::exp(-1.0 / (seconds * sample_rate)));
}

/** The K-weighting pair of BS.1770 at any rate (the analog prototypes,
 * bilinear-transformed): a +4 dB shelf near 1.7 kHz, then a high-pass
 * near 38 Hz. */
void setKWeighting(std::array<Biquad, 2>& k, double sr) {
  const double pi = juce::MathConstants<double>::pi;
  {
    const double f0 = 1681.974450955533, gain_db = 3.999843853973347;
    const double q = 0.7071752369554196;
    const double K = std::tan(pi * f0 / sr);
    const double Vh = std::pow(10.0, gain_db / 20.0);
    const double Vb = std::pow(Vh, 0.4996667741545416);
    k[0].setCoefficients(Vh + Vb * K / q + K * K, 2.0 * (K * K - Vh),
                         Vh - Vb * K / q + K * K, 1.0 + K / q + K * K,
                         2.0 * (K * K - 1.0), 1.0 - K / q + K * K);
  }
  {
    const double f0 = 38.13547087602444, q = 0.5003270373238773;
    const double K = std::tan(pi * f0 / sr);
    const double a0 = 1.0 + K / q + K * K;
    // The standard leaves this numerator unnormalized (1, −2, 1).
    k[1].setCoefficients(a0, -2.0 * a0, a0, a0, 2.0 * (K * K - 1.0),
                         1.0 - K / q + K * K);
  }
}
}  // namespace

// ===== LookaheadGain =====

void LookaheadGain::prepare(int window, double release_seconds,
                            double sample_rate) {
  window_ = juce::jlimit(2, kMaxWindow, window);
  release_ = onePole(release_seconds, sample_rate);
  reset();
}

void LookaheadGain::reset() {
  targets_.fill(1.0f);
  box_.fill(1.0f);
  write_ = 0;
  held_ = 1.0f;
  hold_left_ = 0;
  released_ = 1.0f;
  box_sum_ = (double)window_;
  ones_run_ = window_;
}

float LookaheadGain::step(float target) {
  targets_[(size_t)write_] = target;
  // THE SLIDING MINIMUM: a new minimum is held for a window; when the
  // held one ages out, the window is rescanned (rare).
  if (target <= held_) {
    held_ = target;
    hold_left_ = window_;
  } else if (--hold_left_ <= 0) {
    float least = target;
    int age_of_least = 0;
    for (int age = 1; age < window_; ++age) {
      int at = write_ - age;
      if (at < 0) at += window_;
      // Strictly less: of equal minima the NEWEST holds longest.
      if (targets_[(size_t)at] < least) {
        least = targets_[(size_t)at];
        age_of_least = age;
      }
    }
    held_ = least;
    hold_left_ = window_ - age_of_least;
  }

  // THE RELEASE: toward unity, never above the window's minimum.
  // (The approach stalls short of 1 in float; within a hundredth of a
  // dB it is called unity, and the boxcar ramps the last step.)
  released_ += (1.0f - released_) * release_;
  if (released_ > 0.999f) released_ = 1.0f;
  if (released_ > held_) released_ = held_;

  // THE BOXCAR over the window: every reduction is ramped into, and
  // each of the window's entries is ≤ the delayed sample's target.
  box_sum_ += (double)released_ - (double)box_[(size_t)write_];
  box_[(size_t)write_] = released_;
  if (++write_ >= window_) write_ = 0;

  ones_run_ = released_ >= 1.0f ? std::min(ones_run_ + 1, window_) : 0;
  if (ones_run_ >= window_) {
    box_sum_ = (double)window_;  // exact again: the sum cannot drift
    return 1.0f;
  }
  return (float)(box_sum_ / (double)window_);
}

// ===== Finish =====

int FxFinish::lookaheadWindow(double sample_rate) {
  return juce::jlimit(2, LookaheadGain::kMaxWindow,
                      (int)std::lround(kLookaheadSeconds * sample_rate) + 1);
}

void FxFinish::prepare(double sample_rate) {
  sr_ = sample_rate;
  for (int ch = 0; ch < 2; ++ch) {
    hpf_[(size_t)ch].setHighPass(sr_, kHpfHz, kButterworthQ);
    hpf_[(size_t)ch].reset();
    sidechain_hpf_[(size_t)ch].setHighPass(sr_, kSidechainHpfHz, kButterworthQ);
    sidechain_hpf_[(size_t)ch].reset();
    setKWeighting(k_in_[(size_t)ch], sr_);
    setKWeighting(k_out_[(size_t)ch], sr_);
    for (auto& f : k_in_[(size_t)ch]) f.reset();
    for (auto& f : k_out_[(size_t)ch]) f.reset();
    for (auto& f : tone_[(size_t)ch]) f.reset();
  }
  for (size_t b = 0; b < band_lp_.size(); ++b) {
    band_lp_[b].setLowPass(sr_, kBandEdgeHz[b], kButterworthQ);
    band_lp_[b].reset();
  }

  // THE TARGET BALANCE: the share of power each measuring band holds of
  // a signal on the target slope, through the bands as they really are
  // at this rate (their leakage included) — so a signal on the slope
  // reads as balanced by construction.
  {
    std::array<double, kToneBands> share{};
    const double high = std::min(kTargetHighHz, 0.45 * sr_);
    for (int j = 0; j < kTargetPoints; ++j) {
      const double f = kTargetLowHz *
                       std::pow(high / kTargetLowHz,
                                (double)j / (double)(kTargetPoints - 1));
      const double w = 2.0 * juce::MathConstants<double>::pi * f / sr_;
      // Log-spaced points: each stands for a slice of width ∝ f.
      const double power = std::pow(f, kTargetSlopeExponent) * f;
      std::array<std::complex<double>, kToneBands - 1> lp;
      for (size_t b = 0; b < lp.size(); ++b) lp[b] = band_lp_[b].response(w);
      share[0] += power * std::norm(lp[0]);
      for (size_t b = 1; b < lp.size(); ++b)
        share[b] += power * std::norm(lp[b] - lp[b - 1]);
      share[kToneBands - 1] += power * std::norm(1.0 - lp[lp.size() - 1]);
    }
    double total = 0.0;
    for (double s : share) total += s;
    for (size_t b = 0; b < share.size(); ++b) band_target_[b] = share[b] / total;
  }

  c_gate_ = onePole(kGateSeconds, sr_);
  c_loud_ = onePole(kLoudSeconds, sr_);
  c_band_ = onePole(kBandSeconds, sr_);
  c_rms_ = onePole(kRmsSeconds, sr_);
  c_out_ = onePole(kOutSeconds, sr_);
  c_fast_att_ = onePole(kFastAttack, sr_);
  c_fast_rel_ = onePole(kFastRelease, sr_);
  c_slow_att_ = onePole(kSlowAttack, sr_);
  c_slow_rel_ = onePole(kSlowRelease, sr_);

  live_ = Adaptive();
  set_aside_ = Adaptive();
  mode_.store(Mode::Live);
  gate_ms_ = 0.0;
  heard_ = false;
  tone_applied_db_.fill(0.0f);
  tone_dirty_ = true;
  level_gain_ = 1.0f;
  rms_ms_ = 0.0;
  fast_db_ = slow_db_ = 0.0f;
  out_ms_ = 0.0;

  for (auto& line : delay_) line.fill(0.0f);
  delay_write_ = 0;
  limiter_.prepare(lookaheadWindow(sr_), kLimiterReleaseSeconds, sr_);
  // Last: a nonzero lookahead is what says "prepared" to run().
  lookahead_.store(limiter_.delay());
}

void FxFinish::updateToneFilters() {
  for (int ch = 0; ch < 2; ++ch) {
    auto& t = tone_[(size_t)ch];
    t[0].setLowShelf(sr_, kToneSubShelfHz, live_.tone_db[0]);
    t[1].setPeaking(sr_, kToneLowHz, kToneLowQ, live_.tone_db[1]);
    t[2].setPeaking(sr_, kToneMidHz, kToneMidQ, live_.tone_db[2]);
    t[3].setPeaking(sr_, kTonePresenceHz, kTonePresenceQ, live_.tone_db[3]);
    t[4].setHighShelf(sr_, kToneAirShelfHz, live_.tone_db[4]);
  }
  tone_applied_db_ = live_.tone_db;
  tone_dirty_ = false;
}

std::array<float, FxFinish::kToneBands> FxFinish::toneWanted(
    const std::array<double, kToneBands>& band_ms, float range_db) const {
  std::array<float, kToneBands> want{};
  double total = 0.0;
  for (double e : band_ms) total += e;
  if (total <= kTinyPower || range_db <= 0.0f) return want;
  for (size_t b = 0; b < want.size(); ++b) {
    const double share = band_ms[b] / total;
    const float deviation_db =
        10.0f * (float)std::log10(std::max(share, 1.0e-12) / band_target_[b]);
    if (deviation_db < kToneAbsentDb) continue;
    want[b] = juce::jlimit(-range_db, range_db, -kToneCorrection * deviation_db);
  }
  return want;
}

void FxFinish::run(float* l, float* r, int n) {
  const int delay = lookahead_.load();
  if (delay <= 0 || n <= 0) return;  // enabled before prepare: fail silent
  const bool stereo = r != nullptr;
  const Mode mode = mode_.load();
  const bool adapting = mode != Mode::Frozen;
  const float amt = amount.load();
  const float makeup = dbToGain(target_lufs.load() - kWorkingLufs);
  const float glue_slope = 1.0f / (1.0f + kGlueRatioSpan * amt) - 1.0f;  // ≤ 0
  const double gate_ms = lufsToMs(kGateLufs);

  // The followers move only while the mix is being heard (the last
  // block counted something): in silence every gain stays where it is.
  const bool following = adapting && heard_;
  heard_ = false;

  // --- LEVEL, once per block: the gain steps toward what the reading
  // asks, falling faster than it rises; the block ramps to it.
  if (following && 1.0 - live_.loud_weight > kLoudReady) {
    const float lufs = msToLufs(live_.loud_ms / (1.0 - live_.loud_weight));
    const float want =
        juce::jlimit(-kLevelRangeDb, kLevelRangeDb, kWorkingLufs - lufs);
    const double seconds =
        want < live_.level_db ? kLevelFallSeconds : kLevelRiseSeconds;
    live_.level_db += (want - live_.level_db) *
                      (float)(1.0 - std::exp(-(double)n / (seconds * sr_)));
  }
  const float level_end = dbToGain(live_.level_db);
  const float level_step = (level_end - level_gain_) / (float)n;
  float level = level_gain_;

  // --- TONE, once per block.
  if (following && 1.0 - live_.band_weight > kToneReady) {
    const auto want = toneWanted(live_.band_ms, kToneRangeDb * amt);
    const float k = (float)(1.0 - std::exp(-(double)n / (kToneSeconds * sr_)));
    for (size_t b = 0; b < want.size(); ++b)
      live_.tone_db[b] += (want[b] - live_.tone_db[b]) * k;
  }
  for (size_t b = 0; b < tone_applied_db_.size() && !tone_dirty_; ++b) {
    if (std::abs(live_.tone_db[b] - tone_applied_db_[b]) > kToneRecalcDb)
      tone_dirty_ = true;
  }
  if (tone_dirty_) updateToneFilters();

  float glue_deepest_db = 0.0f;  // ≤ 0
  float limit_least = 1.0f;
  float glue_db = 0.0f;
  constexpr int kDelayMask = LookaheadGain::kMaxWindow - 1;

  for (int i = 0; i < n; ++i) {
    float xl = hpf_[0].processSample(l[i]);
    float xr = stereo ? hpf_[1].processSample(r[i]) : xl;

    // THE INPUT'S LOUDNESS (K-weighted, both channels' power; a mono
    // signal counts as the pair it will be heard as).
    const float kl = k_in_[0][1].processSample(k_in_[0][0].processSample(xl));
    const float kr =
        stereo ? k_in_[1][1].processSample(k_in_[1][0].processSample(xr)) : kl;
    const double power = (double)kl * kl + (double)kr * kr;
    gate_ms_ += c_gate_ * (power - gate_ms_);

    // The measuring bands run always (their state is continuous); what
    // they read counts only over the gate.
    const float mid = 0.5f * (xl + xr);
    std::array<float, kToneBands - 1> lp;
    for (size_t b = 0; b < lp.size(); ++b) lp[b] = band_lp_[b].processSample(mid);
    // THE GATE: over the absolute floor, the mix's ungated loudness is
    // read (`open_ms`); what is within the relative gate of THAT is what
    // Level and Tone measure. Silence closes both, so nothing drifts;
    // a passage that stays quiet pulls `open_ms` down and reopens.
    bool counted = false;
    if (adapting && gate_ms_ > gate_ms) {
      live_.open_ms += c_loud_ * (power - live_.open_ms);
      live_.open_weight *= 1.0 - c_loud_;
      counted = gate_ms_ * (1.0 - live_.open_weight) >
                kRelativeGate * live_.open_ms;
    }
    if (counted) {
      heard_ = true;
      std::array<float, kToneBands> band;
      band[0] = lp[0];
      for (size_t b = 1; b < lp.size(); ++b) band[b] = lp[b] - lp[b - 1];
      band[kToneBands - 1] = mid - lp[lp.size() - 1];
      live_.loud_ms += c_loud_ * (power - live_.loud_ms);
      live_.loud_weight *= 1.0 - c_loud_;
      for (size_t b = 0; b < band.size(); ++b) {
        const double e = (double)band[b] * band[b];
        live_.band_ms[b] += c_band_ * (e - live_.band_ms[b]);
        if (mode == Mode::Measure) measure_band_[b] += e;
      }
      live_.band_weight *= 1.0 - c_band_;
      if (mode == Mode::Measure) {
        measure_loud_ += power;
        ++measure_count_;
      }
    }

    // LEVEL.
    level += level_step;
    xl *= level;
    xr *= level;

    // TONE.
    for (size_t b = 0; b < (size_t)kToneBands; ++b) {
      xl = tone_[0][b].processSample(xl);
      if (stereo) xr = tone_[1][b].processSample(xr);
    }
    if (!stereo) xr = xl;

    // GLUE: one detector for both channels, the lows kept out of it.
    const float sl = sidechain_hpf_[0].processSample(xl);
    const float sr = stereo ? sidechain_hpf_[1].processSample(xr) : sl;
    rms_ms_ += c_rms_ * (0.5 * ((double)sl * sl + (double)sr * sr) - rms_ms_);
    const float over =
        10.0f * (float)std::log10(rms_ms_ + kTinyPower) - kGlueThresholdDb;
    float want_db = 0.0f;
    if (2.0f * over >= kGlueKneeDb) {
      want_db = glue_slope * over;
    } else if (2.0f * over > -kGlueKneeDb) {
      const float into = over + 0.5f * kGlueKneeDb;
      want_db = glue_slope * into * into / (2.0f * kGlueKneeDb);
    }
    // Two followers, the deeper one heard: a transient recovers on the
    // fast one, a sustained passage is held by the slow one (no pump).
    fast_db_ += (want_db - fast_db_) * (want_db < fast_db_ ? c_fast_att_ : c_fast_rel_);
    slow_db_ += (want_db - slow_db_) * (want_db < slow_db_ ? c_slow_att_ : c_slow_rel_);
    glue_db = std::min(fast_db_, slow_db_);
    if (glue_db < glue_deepest_db) glue_deepest_db = glue_db;

    // MAKEUP.
    const float post = dbToGain(glue_db) * makeup;
    xl *= post;
    xr *= post;

    // LIMITER: the delayed sample under the smoothed gain; the clamp is
    // the last word (a rounding of the smoother, never a peak).
    const float peak = std::max(std::abs(xl), std::abs(xr));
    const float g = limiter_.step(peak > kCeiling ? kCeiling / peak : 1.0f);
    if (g < limit_least) limit_least = g;
    const int read = (delay_write_ - delay) & kDelayMask;
    const float yl =
        juce::jlimit(-kCeiling, kCeiling, delay_[0][(size_t)read] * g);
    const float yr =
        juce::jlimit(-kCeiling, kCeiling, delay_[1][(size_t)read] * g);
    delay_[0][(size_t)delay_write_] = xl;
    delay_[1][(size_t)delay_write_] = xr;
    delay_write_ = (delay_write_ + 1) & kDelayMask;

    // THE OUTPUT'S LOUDNESS, for the readout.
    const float ol = k_out_[0][1].processSample(k_out_[0][0].processSample(yl));
    const float orr =
        stereo ? k_out_[1][1].processSample(k_out_[1][0].processSample(yr)) : ol;
    out_ms_ += c_out_ * ((double)ol * ol + (double)orr * orr - out_ms_);

    l[i] = yl;
    if (stereo) r[i] = yr;
  }
  level_gain_ = level_end;

  // --- Readouts: reductions fall slowly, so a poll sees a transient.
  const float fall = kShownFallDbPerSecond * (float)n / (float)sr_;
  glue_shown_db_.store(std::max(-glue_deepest_db, glue_shown_db_.load() - fall));
  const float limit_db =
      limit_least < 1.0f ? -20.0f * std::log10(limit_least) : 0.0f;
  limit_shown_db_.store(std::max(limit_db, limit_shown_db_.load() - fall));
  out_lufs_.store(msToLufs(out_ms_));
  level_shown_db_.store(live_.level_db);
  for (size_t b = 0; b < tone_shown_db_.size(); ++b)
    tone_shown_db_[b].store(live_.tone_db[b]);
  trim_ceiling_.store(kCeiling /
                      std::max(1.0e-3f, level_end * makeup * dbToGain(glue_db)));
}

void FxFinish::beginMeasure() {
  set_aside_ = live_;
  measure_loud_ = 0.0;
  measure_band_.fill(0.0);
  measure_count_ = 0;
  mode_.store(Mode::Measure);
}

void FxFinish::freezeFromMeasure() {
  if (measure_count_ > 0) {
    const float lufs = msToLufs(measure_loud_ / (double)measure_count_);
    live_.level_db =
        juce::jlimit(-kLevelRangeDb, kLevelRangeDb, kWorkingLufs - lufs);
    live_.tone_db = toneWanted(measure_band_, kToneRangeDb * amount.load());
  }
  // The file's first sample is at the held gain: nothing ramps in.
  level_gain_ = dbToGain(live_.level_db);
  tone_dirty_ = true;
  mode_.store(Mode::Frozen);
}

void FxFinish::endFreeze() {
  live_ = set_aside_;
  tone_dirty_ = true;
  mode_.store(Mode::Live);
}

}  // namespace celestrian::dsp
