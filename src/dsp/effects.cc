#include "effects.h"

#include <cmath>

namespace celestrian::dsp {

namespace {
constexpr double kPi = juce::MathConstants<double>::pi;

// Every glide's time constant, ms (NO DIAL CLICKS, effects.h).
constexpr double kGlideMs = 30.0;
// Parameters that only move filter coefficients are stepped once per
// chunk of this many samples, not per sample.
constexpr int kChunk = 16;

// EQ band placement. The mid band sweeps kMidFreqLowHz…kMidFreqHighHz
// on a log dial whose centre is kMidPeakHz; the low-cut sweeps
// kLowCutLowHz…kLowCutHighHz above off.
constexpr double kLowShelfHz = 120.0;
constexpr double kMidPeakHz = 1000.0;
constexpr double kMidFreqLowHz = 200.0;
constexpr double kMidFreqHighHz = 5000.0;
constexpr double kMidQ = 0.7;
constexpr double kHighShelfHz = 6000.0;
constexpr double kShelfSlope = 0.9;
constexpr double kLowCutLowHz = 20.0;
constexpr double kLowCutHighHz = 400.0;
constexpr double kButterworthQ = 0.7071067811865476;

// Below this a detector is treated as silence — log10 of a true 0 is
// -inf and the gain computer has nothing to act on anyway.
constexpr float kEnvelopeFloor = 1.0e-6f;

// Slack past FxEcho::kLineSeconds, so the read head (and its
// interpolation taps) never catch the write head at the longest delay.
constexpr int kEchoLineSlackSamples = 64;
// The shortest delay the interpolating read takes, samples.
constexpr double kEchoMinDelay = 3.0;
// How long the delay takes to glide to a new time (the tape sweep), ms.
constexpr double kEchoGlideMs = 120.0;
// The repeats' rumble guard: a one-pole high-pass on the feedback.
constexpr double kEchoHighPassHz = 80.0;
// The echo's two lines are twins once what is written to them differs by
// no more than this (−100 dB) for a whole line's length: a mono pass may
// then take the place of the stereo one unheard (FxEcho::sidesDiffer).
constexpr float kEchoTwinFloor = 1.0e-5f;

/** A soft clip that is near-transparent at ordinary levels and bends
 * toward ±kEchoSaturation: the echo's feedback warms and saturates
 * instead of running away. (A rational tanh, clamped where it peaks.) */
constexpr float kEchoSaturation = 2.0f;
inline float softClip(float x) {
  x = juce::jlimit(-3.0f, 3.0f, x / kEchoSaturation);
  const float x2 = x * x;
  return kEchoSaturation * x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/** The pole of a one-pole low-pass at `hz` (clamped below Nyquist). */
inline float onePole(double hz, double sr) {
  return (float)std::exp(-2.0 * kPi * std::min(hz, 0.45 * sr) / sr);
}

/** ω0 of the cookbook recipes, held below Nyquist (Biquad). */
inline double omegaOf(double f0, double sr) {
  return 2.0 * kPi * std::min(f0, 0.45 * sr) / sr;
}

}  // namespace

// ===== Biquad (RBJ Audio EQ Cookbook) =====

void Biquad::set(double b0, double b1, double b2, double a0, double a1,
                 double a2) {
  b0_ = b0 / a0;
  b1_ = b1 / a0;
  b2_ = b2 / a0;
  a1_ = a1 / a0;
  a2_ = a2 / a0;
}

// Cookbook variable names kept on purpose (A, w0, cw, sw, alpha) so the
// formulas can be checked line-by-line against the RBJ reference.
Biquad::ShelfTerms Biquad::shelfTerms(double sample_rate, double f0,
                                      double gain_db) {
  const double A = std::pow(10.0, gain_db / 40.0);
  const double w0 = omegaOf(f0, sample_rate);
  const double cw = std::cos(w0), sw = std::sin(w0);
  const double alpha =
      sw / 2.0 * std::sqrt((A + 1.0 / A) * (1.0 / kShelfSlope - 1.0) + 2.0);
  return {A, cw, 2.0 * std::sqrt(A) * alpha};
}

void Biquad::setLowShelf(double sr, double f0, double gainDb) {
  const auto [A, cw, sq] = shelfTerms(sr, f0, gainDb);
  set(A * ((A + 1) - (A - 1) * cw + sq), 2 * A * ((A - 1) - (A + 1) * cw),
      A * ((A + 1) - (A - 1) * cw - sq), (A + 1) + (A - 1) * cw + sq,
      -2 * ((A - 1) + (A + 1) * cw), (A + 1) + (A - 1) * cw - sq);
}

void Biquad::setPeaking(double sr, double f0, double q, double gainDb) {
  const double A = std::pow(10.0, gainDb / 40.0);
  const double w0 = omegaOf(f0, sr);
  const double cw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * q);
  set(1 + alpha * A, -2 * cw, 1 - alpha * A, 1 + alpha / A, -2 * cw,
      1 - alpha / A);
}

void Biquad::setHighShelf(double sr, double f0, double gainDb) {
  const auto [A, cw, sq] = shelfTerms(sr, f0, gainDb);
  set(A * ((A + 1) + (A - 1) * cw + sq), -2 * A * ((A - 1) + (A + 1) * cw),
      A * ((A + 1) + (A - 1) * cw - sq), (A + 1) - (A - 1) * cw + sq,
      2 * ((A - 1) - (A + 1) * cw), (A + 1) - (A - 1) * cw - sq);
}

void Biquad::setLowPass(double sr, double f0, double q) {
  const double w0 = omegaOf(f0, sr);
  const double cw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * q);
  set((1 - cw) / 2, 1 - cw, (1 - cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}

void Biquad::setHighPass(double sr, double f0, double q) {
  const double w0 = omegaOf(f0, sr);
  const double cw = std::cos(w0);
  const double alpha = std::sin(w0) / (2.0 * q);
  set((1 + cw) / 2, -(1 + cw), (1 + cw) / 2, 1 + alpha, -2 * cw, 1 - alpha);
}

std::complex<double> Biquad::response(double w) const {
  const std::complex<double> z1 = std::polar(1.0, -w);
  const std::complex<double> z2 = std::polar(1.0, -2.0 * w);
  return (b0_ + b1_ * z1 + b2_ * z2) / (1.0 + a1_ * z1 + a2_ * z2);
}

// ===== EQ =====

double FxEQ::midFreqHz(double position) {
  return kMidFreqLowHz * std::pow(kMidFreqHighHz / kMidFreqLowHz,
                                  juce::jlimit(0.0, 1.0, position));
}

double FxEQ::lowCutHz(double position) {
  if (position <= 0.0) return 0.0;
  return kLowCutLowHz *
         std::pow(kLowCutHighHz / kLowCutLowHz, juce::jmin(1.0, position));
}

void FxEQ::prepare(double sampleRate) {
  sr_ = sampleRate;
  for (Smoothed* s : {&low_s_, &mid_s_, &high_s_, &freq_s_, &cut_s_})
    s->prepare(sr_ / kChunk, kGlideMs);
  for (int ch = 0; ch < 2; ++ch) {
    cut_[(size_t)ch].reset();
    low_[(size_t)ch].reset();
    mid_[(size_t)ch].reset();
    high_[(size_t)ch].reset();
  }
  cut_live_ = false;
  applied_.fill(-1.0e9f);  // the first chunk sets every coefficient
}

void FxEQ::updateCoeffs() {
  const float low = low_s_.next(low_db.load());
  const float mid = mid_s_.next(mid_db.load());
  const float high = high_s_.next(high_db.load());
  const float freq = freq_s_.next(mid_freq.load());
  const float cut = cut_s_.next(low_cut.load());
  // Settled and unchanged: the coefficients already say this.
  const std::array<float, 5> now = {low, mid, high, freq, cut};
  if (now == applied_) return;
  applied_ = now;
  // The low-cut joins the path the moment its dial leaves off (at
  // 20 Hz: inaudible), and leaves it once the glide is back at off.
  const bool cut_live = cut > 0.0f;
  if (cut_live && !cut_live_) {
    cut_[0].reset();
    cut_[1].reset();
  }
  cut_live_ = cut_live;
  for (int ch = 0; ch < 2; ++ch) {
    if (cut_live_)
      cut_[(size_t)ch].setHighPass(sr_, juce::jmax(kLowCutLowHz, lowCutHz(cut)),
                                   kButterworthQ);
    low_[(size_t)ch].setLowShelf(sr_, kLowShelfHz, low);
    mid_[(size_t)ch].setPeaking(sr_, midFreqHz(freq), kMidQ, mid);
    high_[(size_t)ch].setHighShelf(sr_, kHighShelfHz, high);
  }
}

void FxEQ::run(float* l, float* r, int n) {
  for (int start = 0; start < n; start += kChunk) {
    const int end = std::min(n, start + kChunk);
    updateCoeffs();  // cheap, allocation-free
    for (int ch = 0; ch < (r != nullptr ? 2 : 1); ++ch) {
      float* x = ch == 0 ? l : r;
      Biquad& cut = cut_[(size_t)ch];
      Biquad& low = low_[(size_t)ch];
      Biquad& mid = mid_[(size_t)ch];
      Biquad& high = high_[(size_t)ch];
      for (int i = start; i < end; ++i) {
        float v = x[i];
        if (cut_live_) v = cut.processSample(v);
        x[i] = high.processSample(mid.processSample(low.processSample(v)));
      }
    }
  }
}

// ===== Compressor =====

namespace {
/** What a CHARACTER sets (FxCompressor). `rms` 1 = an RMS detector
 * (smooth, levelling), 0 = peak (fast, catches transients). */
struct Character {
  float ratio, knee_db, rms, attack_ms, release_ms;
};
constexpr std::array<Character, FxCompressor::kCharacters> kCharacterTable = {{
    {2.0f, 12.0f, 1.0f, 25.0f, 300.0f},  // Gentle: levels, barely heard
    {4.0f, 6.0f, 0.0f, 12.0f, 120.0f},   // Punch: lets the attack through
    {10.0f, 3.0f, 0.0f, 1.0f, 60.0f},    // Squash: grabs everything
}};
// The RMS detector's averaging time, ms.
constexpr double kRmsWindowMs = 15.0;
}  // namespace

float FxCompressor::ratioOf(int character) {
  return kCharacterTable[(size_t)juce::jlimit(0, kCharacters - 1, character)]
      .ratio;
}

float FxCompressor::staticReductionDb(float level_db, float threshold_db,
                                      float ratio, float knee_db) {
  const float over = level_db - threshold_db;
  const float slope = 1.0f - 1.0f / ratio;
  if (2.0f * over <= -knee_db) return 0.0f;
  if (knee_db > 0.0f && 2.0f * std::abs(over) < knee_db) {
    const float t = over + knee_db / 2.0f;
    return slope * t * t / (2.0f * knee_db);
  }
  return slope * over;
}

void FxCompressor::prepare(double sampleRate) {
  sr_ = sampleRate;
  rms_ms_ = 0.0f;
  gr_state_ = 0.0f;
  for (Smoothed* s : {&thr_s_, &ratio_s_, &knee_s_, &rms_s_, &att_s_, &rel_s_})
    s->prepare(sr_ / kChunk, kGlideMs);
  out_s_.prepare(sr_, kGlideMs);  // per sample: a gain step would zipper
}

void FxCompressor::run(float* l, float* r, int n) {
  const int which =
      juce::jlimit(0, kCharacters - 1, (int)std::lround(character.load()));
  const Character& c = kCharacterTable[(size_t)which];
  const float c_rms = (float)std::exp(-1.0 / (kRmsWindowMs * 0.001 * sr_));
  float max_gr = 0.0f;  // deepest reduction this block → GR meter
  for (int start = 0; start < n; start += kChunk) {
    const int end = std::min(n, start + kChunk);
    const float thr =
        thr_s_.next(-kAmountRangeDb * juce::jlimit(0.0f, 1.0f, amount.load()));
    const float ratio = ratio_s_.next(c.ratio);
    const float knee = knee_s_.next(c.knee_db);
    const float rms = rms_s_.next(c.rms);
    const float att =
        (float)std::exp(-1.0 / (att_s_.next(c.attack_ms) * 0.001 * sr_));
    const float rel =
        (float)std::exp(-1.0 / (rel_s_.next(c.release_ms) * 0.001 * sr_));
    // Auto makeup + the trim: the target moves per chunk, the gain
    // itself glides per sample.
    const float out_target = autoMakeupDb(thr, ratio) + gain_db.load();
    for (int i = start; i < end; ++i) {
      const float out_db = (float)out_s_.next(out_target);
      // Stereo-linked: one detector from the louder channel (peak) or
      // the pair's power (RMS), one gain to both — per-channel gains
      // would pull the image toward the quieter side on every hit.
      const float a = std::abs(l[i]);
      const float b = r != nullptr ? std::abs(r[i]) : a;
      rms_ms_ = c_rms * rms_ms_ + (1.0f - c_rms) * 0.5f * (a * a + b * b);
      const float detector =
          rms * std::sqrt(rms_ms_) + (1.0f - rms) * juce::jmax(a, b);
      const float want = detector <= kEnvelopeFloor
                             ? 0.0f
                             : staticReductionDb(20.0f * std::log10(detector),
                                                 thr, ratio, knee);
      // The reduction itself is what glides: attack into it, release
      // out of it (smooth in dB, so the release sounds even).
      const float k = want > gr_state_ ? att : rel;
      gr_state_ = want + k * (gr_state_ - want);
      if (gr_state_ > max_gr) max_gr = gr_state_;
      const float gain = std::pow(10.0f, (out_db - gr_state_) / 20.0f);
      l[i] *= gain;
      if (r != nullptr) r[i] *= gain;
    }
  }
  gr_db_.store(max_gr);
}

// ===== Echo =====

void FxEcho::prepare(double sampleRate) {
  sr_ = sampleRate;
  const int line_length =
      (int)(kLineSeconds * sampleRate) + kEchoLineSlackSamples;
  line_.assign((size_t)line_length, 0.0f);  // message thread only
  line_r_.assign((size_t)line_length, 0.0f);
  write_ = 0;
  twin_countdown_ = 0;
  sides_differ_.store(false);
  delay_s_.prepare(sr_, kEchoGlideMs);
  fb_s_.prepare(sr_, kGlideMs);
  mix_s_.prepare(sr_, kGlideMs);
  tone_s_.prepare(sr_ / kChunk, kGlideMs);
  pp_s_.prepare(sr_ / kChunk, kGlideMs);
  lp_z_ = {};
  hp_x_ = {};
  hp_y_ = {};
}

double FxEcho::targetDelaySamples(int64_t quantum) const {
  // The longest delay the line plays: kLineSeconds (the UI halves at
  // the same bound), or less if the line is shorter — and never under
  // the shortest, so the halving below always ends (also unprepared).
  const double max_line = line_.empty()
                              ? kLineSeconds * sr_
                              : (double)line_.size() - kEchoLineSlackSamples;
  const double longest =
      juce::jmax(kEchoMinDelay, std::min(kLineSeconds * sr_, max_line));
  const int s = juce::jlimit(0, (int)kSyncFractions.size() - 1,
                             (int)std::lround(sync.load()));
  double d = (double)time_s.load() * sr_;
  if (s > 0 && quantum > 0) {
    d = (double)quantum * kSyncFractions[(size_t)s];
    while (d > longest) d *= 0.5;  // still on the grid
  }
  return juce::jlimit(kEchoMinDelay, longest, d);
}

float FxEcho::readAt(const std::vector<float>& line, double delay) const {
  // Cubic (Catmull-Rom) between the four taps around write_ − delay.
  const int size = (int)line.size();
  const double pos = (double)write_ - delay;
  const double base = std::floor(pos);
  const float f = (float)(pos - base);
  int i0 = (int)base % size;
  if (i0 < 0) i0 += size;
  const auto at = [&](int k) {
    int j = i0 + k;
    if (j < 0)
      j += size;
    else if (j >= size)
      j -= size;
    return line[(size_t)j];
  };
  const float ym1 = at(-1), y0 = at(0), y1 = at(1), y2 = at(2);
  const float c1 = 0.5f * (y1 - ym1);
  const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
  const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
  return ((c3 * f + c2) * f + c1) * f + y0;
}

void FxEcho::run(float* l, float* r, int n) {
  const int line_length = (int)line_.size();
  if (line_length == 0) return;  // enabled before prepare: fail silent
  if ((int)line_r_.size() != line_length) return;
  const double target_delay = targetDelaySamples(quantum_);
  const float fb_target = feedback.load();
  const float mix_target = mix.load();
  const float hp = onePole(kEchoHighPassHz, sr_);
  for (int start = 0; start < n; start += kChunk) {
    const int end = std::min(n, start + kChunk);
    // Tone: the repeats' low-pass, ~1.2 kHz (dark) … ~19 kHz (bright),
    // easing fully open at 1 so the brightest setting is unfiltered.
    // Held to 0 … 1 here: past 1 the pole would leave the unit circle.
    const float t = (float)tone_s_.next(juce::jlimit(0.0f, 1.0f, tone.load()));
    const float lp =
        onePole(1200.0 * std::pow(16.0, t), sr_) * (1.0f - std::pow(t, 8.0f));
    // A mono pass has no sides to bounce between. The chain keeps the
    // pass stereo while the sides differ (sidesDiffer), so by the time a
    // pass is mono the blend has glided to 0 — and from there switching
    // ping-pong on glides in.
    const double pp_glide =
        pp_s_.next(r != nullptr && ping_pong.load() >= 0.5f ? 1.0 : 0.0);
    const float pp = r != nullptr ? (float)pp_glide : 0.0f;
    for (int i = start; i < end; ++i) {
      const double d = delay_s_.next(target_delay);
      const float fb = fb_s_.next(fb_target);
      const float wet = mix_s_.next(mix_target);
      const float dl = readAt(line_, d);
      const float dr = r != nullptr ? readAt(line_r_, d) : 0.0f;
      // PING-PONG (pp 1): the input enters on the left, and each line
      // feeds the other, so repeats alternate sides. pp 0 is two plain
      // echoes. The blend glides, so the switch never clicks.
      const float in_l = l[i];
      const float in_r = r != nullptr ? r[i] : 0.0f;
      const float src[2] = {
          r != nullptr ? (1.0f - pp) * in_l + pp * 0.5f * (in_l + in_r) : in_l,
          (1.0f - pp) * in_r};
      const float back[2] = {(1.0f - pp) * dl + pp * dr,
                             (1.0f - pp) * dr + pp * dl};
      for (int ch = 0; ch < (r != nullptr ? 2 : 1); ++ch) {
        // The feedback is rumble-guarded (so lows never pile up over
        // the repeats) and saturated; the write path darkens — so each
        // pass is a little darker and thinner than the last.
        float& hx = hp_x_[(size_t)ch];
        float& hy = hp_y_[(size_t)ch];
        hy = hp * (hy + back[ch] - hx);
        hx = back[ch];
        const float v = src[ch] + softClip(fb * hy);
        float& z = lp_z_[(size_t)ch];
        z = v + lp * (z - v);
        (ch == 0 ? line_ : line_r_)[(size_t)write_] = z;
      }
      if (r == nullptr) {
        // A mono pass: the right line is the left's twin.
        line_r_[(size_t)write_] = lp_z_[0];
      } else if (pp > 0.0f ||
                 std::abs(lp_z_[0] - lp_z_[1]) > kEchoTwinFloor) {
        twin_countdown_ = line_length;
      } else if (twin_countdown_ > 0) {
        --twin_countdown_;
      }
      l[i] = in_l + wet * dl;
      if (r != nullptr) r[i] = in_r + wet * dr;
      if (++write_ >= line_length) write_ = 0;
    }
  }
  if (r == nullptr) {
    // A mono pass leaves the right side's filters as the left's, too.
    lp_z_[1] = lp_z_[0];
    hp_x_[1] = hp_x_[0];
    hp_y_[1] = hp_y_[0];
    twin_countdown_ = 0;
  }
  sides_differ_.store(twin_countdown_ > 0);
}

// ===== Reverb =====

namespace {
// The network's lines, ms: mutually prime-ish lengths, so their echoes
// never line up into a pitch.
constexpr std::array<double, FxReverb::kLines> kLineMs = {
    29.7, 37.1, 41.1, 43.7, 53.3, 59.9, 67.1, 73.7};
// Each line's modulation rate, Hz (slow: a shimmer, not a chorus).
constexpr std::array<double, FxReverb::kLines> kModHz = {
    0.31, 0.43, 0.53, 0.61, 0.71, 0.83, 0.97, 1.07};
// The modulation's depth, ms.
constexpr double kModDepthMs = 0.3;
// The input diffusers: Schroeder all-passes, ms, and their gain.
constexpr std::array<double, FxReverb::kDiffusers> kDiffuserMs = {4.77, 3.59,
                                                                  12.73, 9.31};
constexpr float kDiffuserGain = 0.65f;
// Pre-delay: kPreDelayMinMs at size 0 … +kPreDelaySpanMs at size 1.
constexpr double kPreDelayMinMs = 5.0;
constexpr double kPreDelaySpanMs = 35.0;
// The wet signal's fixed low-cut, Hz: the tail never muddies the bass.
constexpr double kWetLowCutHz = 150.0;
// The wet level: a steady noise comes back about 3 dB under the dry at
// the default size, so mix 0.5 sits near the dry level.
constexpr float kWetGain = 0.85f;
// The sign patterns the lines are fed with and read out to L / R: rows
// of a Walsh-Hadamard matrix, orthogonal to each other and to all-ones,
// so the two sides decorrelate and neither starts with a polarity bias.
constexpr std::array<float, FxReverb::kLines> kInSign = {1,  1,  1,  1,
                                                         -1, -1, -1, -1};
constexpr std::array<float, FxReverb::kLines> kOutL = {1, -1, 1, -1,
                                                       1, -1, 1, -1};
constexpr std::array<float, FxReverb::kLines> kOutR = {1, 1, -1, -1,
                                                       1, 1, -1, -1};
}  // namespace

double FxReverb::decaySeconds(double size) {
  return 0.4 * std::pow(20.0, juce::jlimit(0.0, 1.0, size));
}

void FxReverb::prepare(double sampleRate) {
  sr_ = sampleRate;
  const auto samples = [&](double ms) { return ms * 0.001 * sr_; };
  mod_depth_ = (float)samples(kModDepthMs);
  pre_.buf.assign((size_t)samples(kPreDelayMinMs + kPreDelaySpanMs) + 8, 0.0f);
  pre_.write = 0;
  for (int k = 0; k < kDiffusers; ++k) {
    diff_len_[(size_t)k] =
        juce::jmax(1, (int)std::lround(samples(kDiffuserMs[(size_t)k])));
    diff_[(size_t)k].buf.assign((size_t)diff_len_[(size_t)k] + 2, 0.0f);
    diff_[(size_t)k].write = 0;
  }
  for (int i = 0; i < kLines; ++i) {
    len_[(size_t)i] = (float)std::round(samples(kLineMs[(size_t)i]));
    lines_[(size_t)i].buf.assign(
        (size_t)(len_[(size_t)i] + 2.0f * mod_depth_) + 8, 0.0f);
    lines_[(size_t)i].write = 0;
    const double w = 2.0 * kPi * kModHz[(size_t)i] / sr_;
    // Start the phasors spread around the circle.
    const double phase = 2.0 * kPi * i / kLines;
    mod_c_[(size_t)i] = (float)std::cos(phase);
    mod_s_[(size_t)i] = (float)std::sin(phase);
    mod_rc_[(size_t)i] = (float)std::cos(w);
    mod_rs_[(size_t)i] = (float)std::sin(w);
  }
  damp_z_ = {};
  mod_renorm_ = 0;
  for (auto& ch : wet_filters_)
    for (auto& f : ch) f.reset();
  size_s_.prepare(sr_ / kChunk, kGlideMs);
  tone_s_.prepare(sr_ / kChunk, kGlideMs);
  mix_s_.prepare(sr_ / kChunk, kGlideMs);
  pre_s_.prepare(sr_, kGlideMs * 3.0);
  tone_applied_ = -1.0f;
  size_applied_ = -1.0f;
  dry_prev_ = 1.0f;
  wet_prev_ = 0.0f;
}

void FxReverb::updateChunk() {
  const float size_now = size_s_.next(size.load());
  if (size_now != size_applied_) {
    size_applied_ = size_now;
    updateSize(size_now);
  }
  const float tone_now = tone_s_.next(tone.load());
  if (tone_now != tone_applied_) {
    tone_applied_ = tone_now;
    updateTone(tone_now);
  }
}

void FxReverb::updateSize(float size_now) {
  size_now = juce::jlimit(0.0f, 1.0f, size_now);  // pre_ is sized for 1
  const double rt60 = decaySeconds(size_now);
  for (int i = 0; i < kLines; ++i) {
    // −60 dB after rt60: each pass through a line of `len` samples
    // loses 60·len/(rt60·sr) dB (the modulation's average included).
    const double pass = len_[(size_t)i] + mod_depth_;
    gain_[(size_t)i] = (float)std::pow(10.0, -3.0 * pass / (rt60 * sr_));
  }
  pre_target_ = (float)juce::jmax(
      1.0, (kPreDelayMinMs + kPreDelaySpanMs * size_now) * 0.001 * sr_);
}

void FxReverb::updateTone(float tone_now) {
  // In the loop: how fast the highs die (2.5 … ~14 kHz).
  damp_coeff_ = onePole(2500.0 * std::pow(2.0, 2.5 * tone_now), sr_);
  // On the wet output: the low-cut, and a top cut (4 … ~18 kHz).
  const double top =
      juce::jmin(0.45 * sr_, 4000.0 * std::pow(2.0, 2.2 * tone_now));
  for (auto& ch : wet_filters_) {
    ch[0].setHighPass(sr_, kWetLowCutHz, kButterworthQ);
    ch[1].setLowPass(sr_, top, kButterworthQ);
  }
}

void FxReverb::run(float* l, float* r, int n) {
  if (lines_[0].buf.empty()) return;  // enabled before prepare
  juce::ScopedNoDenormals no_denormals;
  const float out_scale = kWetGain / std::sqrt((float)kLines);
  for (int start = 0; start < n; start += kChunk) {
    const int end = std::min(n, start + kChunk);
    updateChunk();
    // MIX LAW: an equal-power crossfade, unity-preserving — dry cos(θ),
    // wet sin(θ) with θ = mix·π/2 (mix 0 = bit-exact dry, mix 1 = fully
    // wet). Ramped across the chunk from the last chunk's gains.
    const bool first = !mix_s_.seeded();
    const float theta =
        (float)mix_s_.next(juce::jlimit(0.0f, 1.0f, mix.load())) *
        juce::MathConstants<float>::halfPi;
    const float dry1 = std::cos(theta), wet1 = std::sin(theta);
    if (first) {
      dry_prev_ = dry1;
      wet_prev_ = wet1;
    }
    const float span = (float)(end - start);
    for (int i = start; i < end; ++i) {
      const float t = (float)(i - start + 1) / span;
      const float dry = dry_prev_ + (dry1 - dry_prev_) * t;
      const float wetg = wet_prev_ + (wet1 - wet_prev_) * t;
      const float in_l = l[i];
      const float in_r = r != nullptr ? r[i] : in_l;
      // Pre-delay, then the diffusers smear the onset into a cloud.
      float x = pre_.tap(pre_s_.next(pre_target_));
      pre_.push(0.5f * (in_l + in_r));
      for (int k = 0; k < kDiffusers; ++k) {
        Line& ap = diff_[(size_t)k];
        const float delayed = ap.tap((float)diff_len_[(size_t)k]);
        const float w = x + kDiffuserGain * delayed;
        x = delayed - kDiffuserGain * w;
        ap.push(w);
      }
      // The network: read each line (modulated), damp it, scale it by
      // its decay, mix through a Householder reflection, write back.
      std::array<float, kLines> y{};
      float sum = 0.0f, out_l = 0.0f, out_r = 0.0f;
      for (int j = 0; j < kLines; ++j) {
        const size_t s = (size_t)j;
        const float c = mod_c_[s], sn = mod_s_[s];
        mod_c_[s] = c * mod_rc_[s] - sn * mod_rs_[s];
        mod_s_[s] = c * mod_rs_[s] + sn * mod_rc_[s];
        const float tap = lines_[s].tap(len_[s] + mod_depth_ * (1.0f + c));
        out_l += kOutL[s] * tap;
        out_r += kOutR[s] * tap;
        damp_z_[s] = tap + damp_coeff_ * (damp_z_[s] - tap);
        y[s] = gain_[s] * damp_z_[s];
        sum += y[s];
      }
      const float reflect = sum * (2.0f / kLines);
      for (int j = 0; j < kLines; ++j) {
        const size_t s = (size_t)j;
        lines_[s].push(y[s] - reflect + kInSign[s] * x);
      }
      out_l = wet_filters_[0][1].processSample(
          wet_filters_[0][0].processSample(out_l * out_scale));
      out_r = wet_filters_[1][1].processSample(
          wet_filters_[1][0].processSample(out_r * out_scale));
      if (r != nullptr) {
        l[i] = dry * in_l + wetg * out_l;
        r[i] = dry * in_r + wetg * out_r;
      } else {
        // Mono: the left read-out alone — all eight lines (a fold of L
        // and R would cancel half of them). The chain promotes a mono
        // pass to stereo at the reverb, so this is the bare-DSP path.
        l[i] = dry * in_l + wetg * out_l;
      }
    }
    dry_prev_ = dry1;
    wet_prev_ = wet1;
    // The phasors drift off the unit circle in float: pull them back.
    if (++mod_renorm_ >= 64) {
      mod_renorm_ = 0;
      for (int j = 0; j < kLines; ++j) {
        const size_t s = (size_t)j;
        const float m =
            1.0f / std::sqrt(mod_c_[s] * mod_c_[s] + mod_s_[s] * mod_s_[s]);
        mod_c_[s] *= m;
        mod_s_[s] *= m;
      }
    }
  }
}

}  // namespace celestrian::dsp
