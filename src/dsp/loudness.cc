#include "loudness.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace celestrian::dsp {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kTinyPower = 1.0e-12;
constexpr double kButterworthQ = 0.70710678;

// --- ToneBands ---
// The crossovers between the five bands, Hz.
constexpr std::array<double, ToneBands::kCount - 1> kBandEdgeHz = {
    80.0, 300.0, 2000.0, 7000.0};
// The scaffold of the balance the bands are judged against: power
// falling this fast with frequency (S ∝ f^-1.5 is −4.5 dB per octave).
// ToneBands::kReferenceDb then moves each band onto the reference.
constexpr double kTargetSlopeExponent = -1.5;
constexpr double kTargetLowHz = 30.0, kTargetHighHz = 18000.0;
constexpr int kTargetPoints = 400;

// --- LoudnessMeter (BS.1770-4, EBU Tech 3342) ---
constexpr double kHopSeconds = 0.1;  // 400 ms blocks at 75 % overlap
constexpr int kBlockHops = 4;        // momentary: 400 ms
constexpr int kShortHops = 30;       // short-term: 3 s
constexpr float kAbsoluteGateLufs = -70.0f;
constexpr double kRelativeGate = 0.1;        // −10 LU: integrated
constexpr double kRangeRelativeGate = 0.01;  // −20 LU: loudness range
constexpr double kRangeLow = 0.10, kRangeHigh = 0.95;
// The bands are read above this (subsonics and DC are not "bass").
constexpr double kBandHpfHz = 20.0;
// A sample at or over this is full scale; three in a row is a clip.
constexpr float kFullScale = 0.9999f;
constexpr int kClipRun = 3;
// Sound, for the head and tail: over −60 dBFS.
constexpr float kSoundFloor = 0.001f;
// The oversampling window (Kaiser): about 50 dB of stopband.
constexpr double kKaiserBeta = 5.0;

float linearToDb(float x) {
  return x > 1.0e-6f ? 20.0f * std::log10(x) : kSilenceLufs;
}

/** Modified Bessel function of the first kind, order 0. */
double besselI0(double x) {
  double sum = 1.0, term = 1.0;
  for (int k = 1; k < 32; ++k) {
    term *= (x / (2.0 * k)) * (x / (2.0 * k));
    sum += term;
    if (term < 1.0e-12 * sum) break;
  }
  return sum;
}
}  // namespace

void setKWeighting(std::array<Biquad, 2>& k, double sr) {
  {
    const double f0 = 1681.974450955533, gain_db = 3.999843853973347;
    const double q = 0.7071752369554196;
    const double K = std::tan(kPi * f0 / sr);
    const double Vh = std::pow(10.0, gain_db / 20.0);
    const double Vb = std::pow(Vh, 0.4996667741545416);
    k[0].setCoefficients(Vh + Vb * K / q + K * K, 2.0 * (K * K - Vh),
                         Vh - Vb * K / q + K * K, 1.0 + K / q + K * K,
                         2.0 * (K * K - 1.0), 1.0 - K / q + K * K);
  }
  {
    const double f0 = 38.13547087602444, q = 0.5003270373238773;
    const double K = std::tan(kPi * f0 / sr);
    const double a0 = 1.0 + K / q + K * K;
    // The standard leaves this numerator unnormalized (1, −2, 1).
    k[1].setCoefficients(a0, -2.0 * a0, a0, a0, 2.0 * (K * K - 1.0),
                         1.0 - K / q + K * K);
  }
}

float msToLufs(double ms) {
  return ms > kTinyPower ? -0.691f + 10.0f * (float)std::log10(ms)
                         : kSilenceLufs;
}

double lufsToMs(float lufs) { return std::pow(10.0, (lufs + 0.691) / 10.0); }

// ===== ToneBands =====

const char* ToneBands::name(int b) {
  static constexpr const char* kNames[kCount] = {"sub", "low", "mid",
                                                 "presence", "air"};
  return b >= 0 && b < kCount ? kNames[b] : "";
}

void ToneBands::reset() {
  for (auto& c : cross_) {
    for (auto& f : c.low) f.reset();
    for (auto& f : c.high) f.reset();
  }
}

void ToneBands::prepare(double sample_rate) {
  for (size_t b = 0; b < cross_.size(); ++b) {
    for (auto& f : cross_[b].low)
      f.setLowPass(sample_rate, kBandEdgeHz[b], kButterworthQ);
    for (auto& f : cross_[b].high)
      f.setHighPass(sample_rate, kBandEdgeHz[b], kButterworthQ);
  }
  reset();
  std::array<double, kCount> share{};
  const double high = std::min(kTargetHighHz, 0.45 * sample_rate);
  for (int j = 0; j < kTargetPoints; ++j) {
    const double f =
        kTargetLowHz *
        std::pow(high / kTargetLowHz, (double)j / (double)(kTargetPoints - 1));
    const double w = 2.0 * kPi * f / sample_rate;
    // Log-spaced points: each stands for a slice of width ∝ f.
    const double power = std::pow(f, kTargetSlopeExponent) * f;
    // The tree, as split() walks it.
    std::complex<double> rest = 1.0;
    for (size_t b = 0; b < cross_.size(); ++b) {
      const Crossover& c = cross_[b];
      share[b] += power * std::norm(rest * c.low[0].response(w) *
                                    c.low[1].response(w));
      rest *= c.high[0].response(w) * c.high[1].response(w);
    }
    share[kCount - 1] += power * std::norm(rest);
  }
  // From the slope onto the reference: each band by where the
  // reference's median song sits against the slope.
  for (size_t b = 0; b < share.size(); ++b)
    share[b] *= std::pow(10.0, (double)kReferenceDb[b] / 10.0);
  double total = 0.0;
  for (double s : share) total += s;
  for (size_t b = 0; b < share.size(); ++b) target_[b] = share[b] / total;
}

// ===== LoudnessMeter =====

float LoudnessMeter::referenceShapeDb(int band) {
  // Sub, low, mid, presence, air. MEASURED — see the header.
  static constexpr std::array<float, ToneBands::kCount> kShape = {
      6.9f, 6.4f, 3.7f, -6.3f, -10.8f};
  return band >= 0 && band < ToneBands::kCount ? kShape[(size_t)band] : 0.0f;
}

LoudnessMeter::LoudnessMeter(double sample_rate)
    : sr_(sample_rate),
      hop_(std::max(1, (int)std::lround(kHopSeconds * sample_rate))) {
  for (auto& pair : k_) setKWeighting(pair, sr_);
  setKWeighting(k_mid_, sr_);
  band_hpf_.setHighPass(sr_, kBandHpfHz, kButterworthQ);
  bands_.prepare(sr_);

  // TRUE PEAK (BS.1770 Annex 2): the signal between the samples, read
  // by oversampling — 4× at ordinary rates, less where the rate already
  // is. A windowed-sinc interpolator in polyphase form: phase p holds
  // the taps that make the p-th new sample between two old ones.
  oversample_ = sr_ < 80000.0 ? 4 : sr_ < 160000.0 ? 2 : 1;
  const int total = oversample_ * kPhaseTaps;
  phases_.assign((size_t)total, 0.0f);
  const double centre = 0.5 * (double)(total - 1);
  const double i0_beta = besselI0(kKaiserBeta);
  phase_gain_ = 0.0f;
  for (int p = 0; p < oversample_; ++p) {
    std::array<double, kPhaseTaps> taps{};
    double sum = 0.0;
    for (int k = 0; k < kPhaseTaps; ++k) {
      const double n = (double)(p + oversample_ * k);
      const double t = (n - centre) / (double)oversample_;
      const double sinc = std::abs(t) < 1.0e-9 ? 1.0 : std::sin(kPi * t) / (kPi * t);
      const double u = 2.0 * n / (double)(total - 1) - 1.0;
      const double window =
          besselI0(kKaiserBeta * std::sqrt(std::max(0.0, 1.0 - u * u))) / i0_beta;
      taps[(size_t)k] = sinc * window;
      sum += taps[(size_t)k];
    }
    // Each phase passes DC at unity: a steady level reads as itself.
    float reach = 0.0f;
    for (int k = 0; k < kPhaseTaps; ++k) {
      const float h = (float)(taps[(size_t)k] / sum);
      phases_[(size_t)(p * kPhaseTaps + k)] = h;
      reach += std::abs(h);
    }
    phase_gain_ = std::max(phase_gain_, reach);
  }
}

void LoudnessMeter::finishHop() {
  hops_.push_back(hop_power_ / (double)hop_);
  mid_hops_.push_back(hop_mid_power_ / (double)hop_);
  std::array<double, ToneBands::kCount> bands = hop_bands_;
  for (double& e : bands) e /= (double)hop_;
  band_hops_.push_back(bands);
  hop_power_ = hop_mid_power_ = 0.0;
  hop_bands_.fill(0.0);
  hop_fill_ = 0;
}

void LoudnessMeter::truePeakBlock(int ch, const float* line, int n) {
  // `line` holds kPhaseTaps − 1 samples of history, then `n` new ones.
  // No phase can lift a sample by more than `phase_gain_`: a stretch
  // whose own peak cannot reach the peak already found is skipped —
  // most of a piece, since the loudest moments are few.
  juce::ignoreUnused(ch);
  float local = 0.0f;
  for (int i = 0; i < kPhaseTaps - 1 + n; ++i)
    local = std::max(local, std::abs(line[i]));
  if (local * phase_gain_ <= true_peak_) return;
  for (int i = 0; i < n; ++i) {
    const float* newest = line + (kPhaseTaps - 1) + i;
    for (int p = 0; p < oversample_; ++p) {
      const float* h = phases_.data() + (size_t)(p * kPhaseTaps);
      float y = 0.0f;
      for (int k = 0; k < kPhaseTaps; ++k) y += h[k] * newest[-k];
      true_peak_ = std::max(true_peak_, std::abs(y));
    }
  }
}

void LoudnessMeter::process(const float* l, const float* r, int n) {
  if (l == nullptr || n <= 0) return;
  const bool stereo = r != nullptr;
  stereo_seen_ = stereo_seen_ || stereo;
  for (int i = 0; i < n; ++i) {
    const float xl = l[i];
    const float xr = stereo ? r[i] : xl;

    // Loudness: K-weighted power of both channels; a mono piece is the
    // pair it is heard as.
    const float kl = k_[0][1].processSample(k_[0][0].processSample(xl));
    const float kr =
        stereo ? k_[1][1].processSample(k_[1][0].processSample(xr)) : kl;
    hop_power_ += (double)kl * kl + (double)kr * kr;
    const float mid = 0.5f * (xl + xr);
    const float km = k_mid_[1].processSample(k_mid_[0].processSample(mid));
    hop_mid_power_ += 2.0 * (double)km * km;

    // Balance.
    const auto band = bands_.split(band_hpf_.processSample(mid));
    for (size_t b = 0; b < band.size(); ++b)
      hop_bands_[b] += (double)band[b] * band[b];
    if (++hop_fill_ >= hop_) finishHop();

    // Peaks and faults, per channel.
    const float pair[2] = {xl, xr};
    for (int ch = 0; ch < (stereo ? 2 : 1); ++ch) {
      const float x = pair[ch];
      const float a = std::abs(x);
      sample_peak_ = std::max(sample_peak_, a);
      dc_sum_[(size_t)ch] += x;
      if (a >= kFullScale) {
        if (++clip_run_[(size_t)ch] == kClipRun) ++clipped_;
      } else {
        clip_run_[(size_t)ch] = 0;
      }
      if (oversample_ > 1) {
        auto& line = peak_line_[(size_t)ch];
        int& fill = peak_fill_[(size_t)ch];
        line[(size_t)(kPhaseTaps - 1 + fill)] = x;
        if (++fill == kPeakBlock) {
          truePeakBlock(ch, line.data(), kPeakBlock);
          // The block's tail is the next block's history.
          std::copy(line.begin() + kPeakBlock,
                    line.begin() + kPeakBlock + (kPhaseTaps - 1), line.begin());
          fill = 0;
        }
      }
    }
    if (std::max(std::abs(xl), std::abs(xr)) > kSoundFloor) {
      if (first_sound_ < 0) first_sound_ = frames_;
      last_sound_ = frames_;
    }
    ++frames_;
  }
}

LoudnessReading LoudnessMeter::read() const {
  LoudnessReading out;
  out.sample_rate = sr_;
  out.channels = stereo_seen_ ? 2 : 1;
  out.frames = frames_;
  if (frames_ <= 0) return out;

  // --- Peaks. The stretch still in the line is read on a copy.
  {
    LoudnessMeter rest = *this;
    for (int ch = 0; ch < out.channels && oversample_ > 1; ++ch) {
      if (peak_fill_[(size_t)ch] > 0)
        rest.truePeakBlock(ch, peak_line_[(size_t)ch].data(),
                           peak_fill_[(size_t)ch]);
    }
    out.sample_peak = linearToDb(sample_peak_);
    // The samples themselves are part of the signal between them.
    out.true_peak = linearToDb(std::max(rest.true_peak_, sample_peak_));
  }

  // --- Faults.
  for (int ch = 0; ch < out.channels; ++ch) {
    out.dc = std::max(out.dc,
                      (float)std::abs(dc_sum_[(size_t)ch] / (double)frames_));
  }
  out.clipped = clipped_;
  if (first_sound_ < 0) {
    out.head_silence = out.seconds();
  } else {
    out.head_silence = (double)first_sound_ / sr_;
    out.tail_silence = (double)(frames_ - 1 - last_sound_) / sr_;
  }

  // --- Integrated loudness: 400 ms blocks every 100 ms; the absolute
  // gate, then the relative gate 10 LU under what passed it.
  const int hop_count = (int)hops_.size();
  const int block_count = hop_count - kBlockHops + 1;
  if (block_count <= 0) return out;  // under 400 ms: nothing to read
  std::vector<double> blocks((size_t)block_count);
  double momentary = 0.0;
  for (int j = 0; j < block_count; ++j) {
    double sum = 0.0;
    for (int h = 0; h < kBlockHops; ++h) sum += hops_[(size_t)(j + h)];
    blocks[(size_t)j] = sum / kBlockHops;
    momentary = std::max(momentary, blocks[(size_t)j]);
  }
  out.momentary_max = msToLufs(momentary);
  const double absolute = lufsToMs(kAbsoluteGateLufs);
  double passed = 0.0;
  int passed_count = 0;
  for (double p : blocks) {
    if (p > absolute) {
      passed += p;
      ++passed_count;
    }
  }
  if (passed_count == 0) return out;  // silence
  const double gate =
      std::max(absolute, kRelativeGate * passed / (double)passed_count);
  double loud = 0.0, stereo_power = 0.0, mono_power = 0.0;
  std::array<double, ToneBands::kCount> energy{};
  int loud_count = 0;
  for (int j = 0; j < block_count; ++j) {
    if (blocks[(size_t)j] <= gate) continue;
    loud += blocks[(size_t)j];
    ++loud_count;
    // What counts toward the loudness is what the balance and the mono
    // fold are read from.
    for (int h = 0; h < kBlockHops; ++h) {
      stereo_power += hops_[(size_t)(j + h)];
      mono_power += mid_hops_[(size_t)(j + h)];
      for (size_t b = 0; b < energy.size(); ++b)
        energy[b] += band_hops_[(size_t)(j + h)][b];
    }
  }
  if (loud_count == 0) return out;
  out.integrated = msToLufs(loud / (double)loud_count);
  out.mono_loss =
      mono_power > kTinyPower
          ? std::max(0.0f, 10.0f * (float)std::log10(stereo_power / mono_power))
          : 60.0f;

  // --- Balance: the piece's SHAPE against the reference's. Each band
  // against where the reference has it; then the piece's overall
  // offset out, as the average of those figures with the HIGHEST AND
  // THE LOWEST LEFT OUT (the middle three of five) — so no band is the
  // yardstick, and one odd band moves no other.
  double total = 0.0;
  for (double e : energy) total += e;
  if (total > kTinyPower) {
    std::array<double, ToneBands::kCount> off{};
    for (size_t b = 0; b < energy.size(); ++b) {
      off[b] = 10.0 * std::log10(std::max(energy[b] / total, 1.0e-12)) -
               (double)referenceShapeDb((int)b);
    }
    // The bands that are THERE: within reach of the strongest. Fewer
    // than three is not a mix, and has no balance to speak of.
    const double top = *std::max_element(off.begin(), off.end());
    std::array<double, ToneBands::kCount> there{};
    size_t count = 0;
    for (double o : off)
      if (o > top - (double)kBalanceSpanDb) there[count++] = o;
    if (count >= 3) {
      std::sort(there.begin(), there.begin() + (std::ptrdiff_t)count);
      double anchor = 0.0;
      for (size_t i = 1; i + 1 < count; ++i) anchor += there[i];
      anchor /= (double)(count - 2);
      for (size_t b = 0; b < off.size(); ++b)
        out.band_db[b] = (float)juce::jlimit(-40.0, 40.0, off[b] - anchor);
      out.balance_read = true;
    }
  }

  // --- Short-term loudness (3 s, every 100 ms) and the loudness range:
  // its own gates (−70 absolute, 20 LU relative), then the spread
  // between the 10th and the 95th percentile.
  const int short_count = hop_count - kShortHops + 1;
  if (short_count > 0) {
    std::vector<double> shorts((size_t)short_count);
    double window = 0.0;
    for (int h = 0; h < kShortHops; ++h) window += hops_[(size_t)h];
    double short_max = 0.0;
    for (int j = 0; j < short_count; ++j) {
      if (j > 0) {
        window += hops_[(size_t)(j + kShortHops - 1)] - hops_[(size_t)(j - 1)];
      }
      shorts[(size_t)j] = std::max(0.0, window / kShortHops);
      short_max = std::max(short_max, shorts[(size_t)j]);
    }
    out.short_term_max = msToLufs(short_max);
    double sum = 0.0;
    int count = 0;
    for (double p : shorts) {
      if (p > absolute) {
        sum += p;
        ++count;
      }
    }
    if (count > 0) {
      const double range_gate =
          std::max(absolute, kRangeRelativeGate * sum / (double)count);
      std::vector<float> kept;
      kept.reserve((size_t)count);
      for (double p : shorts)
        if (p > range_gate) kept.push_back(msToLufs(p));
      if (kept.size() >= 2) {
        std::sort(kept.begin(), kept.end());
        const auto at = [&](double fraction) {
          return kept[(size_t)((double)(kept.size() - 1) * fraction + 0.5)];
        };
        out.range = at(kRangeHigh) - at(kRangeLow);
      }
    }
  }
  return out;
}

}  // namespace celestrian::dsp
