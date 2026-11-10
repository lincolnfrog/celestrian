// The mic-alignment estimator (docs/mic_align.md §3): GCC-PHAT over the
// loudest frames of a kit's take. See mic_align.h for the contract.

#include "mic_align.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

#include "fft.h"

namespace celestrian::dsp::mic_align {

namespace {

using cd = std::complex<double>;

int nextPow2(int64_t v) {
  int n = 2;
  while (n < v) n <<= 1;
  return n;
}

/** Hann window of length n. */
std::vector<double> hann(int n) {
  std::vector<double> w((size_t)n);
  const double pi = 3.14159265358979323846;
  for (int i = 0; i < n; ++i) {
    w[(size_t)i] = 0.5 - 0.5 * std::cos(2.0 * pi * ((double)i + 0.5) / n);
  }
  return w;
}

/** The frames to vote: the `max_frames` loudest of hop N/2 over [0, n),
 * each above the quiet floor on the summed energy of every mic. */
std::vector<int64_t> pickFrames(const std::vector<const float*>& mics,
                                int64_t n, int N, int max_frames) {
  const int hop = N / 2;
  struct Frame {
    int64_t start;
    double energy;
  };
  std::vector<Frame> frames;
  const double quiet = std::pow(10.0, kQuietDbfs / 20.0);
  for (int64_t start = 0; start < n; start += hop) {
    const int64_t len = std::min<int64_t>(N, n - start);
    double e = 0.0;
    for (const float* m : mics) {
      for (int64_t i = 0; i < len; ++i) {
        const double v = m[start + i];
        e += v * v;
      }
    }
    const double rms = std::sqrt(e / ((double)len * (double)mics.size()));
    if (rms >= quiet) frames.push_back({start, e});
    if (start + N >= n) break;
  }
  std::sort(frames.begin(), frames.end(),
            [](const Frame& a, const Frame& b) { return a.energy > b.energy; });
  if ((int)frames.size() > max_frames) frames.resize((size_t)max_frames);
  std::vector<int64_t> out;
  for (const Frame& f : frames) out.push_back(f.start);
  std::sort(out.begin(), out.end());
  return out;
}

/** The whitened cross-spectrum → correlation → peak, for one pair whose
 * accumulated G = Σ X_a · conj(X_b) is given. */
Estimate judge(std::vector<cd> G, const Fft& fft, const Params& p) {
  const int N = fft.size();
  const double bin_hz = p.sample_rate / (double)N;
  // PHAT in band: unit magnitude inside [low, high], zero outside. Both
  // halves of the spectrum: bin k and N − k mirror the same frequency.
  for (int k = 0; k < N; ++k) {
    const int kk = k <= N / 2 ? k : N - k;
    const double hz = kk * bin_hz;
    const double mag = std::abs(G[(size_t)k]);
    if (hz < p.band_low_hz || hz > p.band_high_hz || mag < 1e-12) {
      G[(size_t)k] = 0.0;
    } else {
      G[(size_t)k] /= mag;
    }
  }
  fft.inverse(G.data());
  // The correlation at lag τ sits at index τ (τ ≥ 0) and N + τ (τ < 0).
  const int64_t Lmax = std::min<int64_t>(
      (int64_t)std::llround(p.max_lag_ms * 1e-3 * p.sample_rate), N / 2 - 1);
  const auto R = [&](int64_t tau) {
    return G[(size_t)((tau % N + N) % N)].real();
  };
  Estimate e;
  double best = -1.0;
  int64_t best_tau = 0;
  for (int64_t tau = -Lmax; tau <= Lmax; ++tau) {
    const double v = std::abs(R(tau));
    if (v > best) {
      best = v;
      best_tau = tau;
    }
  }
  if (best <= 0.0) return e;  // all zero: nothing in band
  e.lag = best_tau;
  e.polarity = R(best_tau) < 0.0;
  // Parabolic refinement through the three samples about the peak (on
  // the signed correlation, so a negative peak refines the same way).
  {
    const double s = e.polarity ? -1.0 : 1.0;
    const double y0 = s * R(best_tau - 1), y1 = s * R(best_tau),
                 y2 = s * R(best_tau + 1);
    const double denom = y0 - 2.0 * y1 + y2;
    e.fractional = std::abs(denom) > 1e-12
                       ? std::clamp(0.5 * (y0 - y2) / denom, -0.5, 0.5)
                       : 0.0;
  }
  // The thresholds: the next peak outside ±1 ms, and the RMS floor over
  // the window with that neighbourhood cut out.
  const int64_t guard = std::max<int64_t>(1, (int64_t)std::llround(1e-3 * p.sample_rate));
  double second = 0.0, sumsq = 0.0;
  int64_t count = 0;
  for (int64_t tau = -Lmax; tau <= Lmax; ++tau) {
    if (std::llabs(tau - best_tau) <= guard) continue;
    const double v = std::abs(R(tau));
    second = std::max(second, v);
    sumsq += v * v;
    ++count;
  }
  const double floor = count > 0 ? std::sqrt(sumsq / (double)count) : 0.0;
  e.peak_ratio = second > 0.0 ? best / second : 1e9;
  e.peak_to_floor = floor > 0.0 ? best / floor : 1e9;
  e.accepted = e.peak_ratio >= kMinPeakRatio && e.peak_to_floor >= kMinPeakToFloor;
  return e;
}

}  // namespace

int frameLengthFor(const Params& p) {
  const int64_t Lmax = (int64_t)std::llround(
      std::clamp(p.max_lag_ms, 0.0, kCeilingMaxLagMs) * 1e-3 * p.sample_rate);
  return nextPow2(std::max<int64_t>(kMinFrame, 4 * Lmax));
}

KitResult alignKit(const std::vector<const float*>& mics, int64_t n,
                   int reference, const Params& params_in) {
  KitResult out;
  const int M = (int)mics.size();
  if (M < 2 || n <= 0 || M > kMaxMics) return out;
  Params p = params_in;
  p.max_lag_ms = std::clamp(p.max_lag_ms, 0.1, kCeilingMaxLagMs);
  const int N = frameLengthFor(p);
  const Fft fft(N);
  const std::vector<double> window = hann(N);
  const std::vector<int64_t> frames = pickFrames(mics, n, N, p.max_frames);
  out.members.assign((size_t)M, Estimate{});
  if (frames.empty()) {
    out.reference = reference;
    return out;
  }

  // The pairs to accumulate: against the given reference, or all.
  std::vector<std::pair<int, int>> pairs;
  if (reference >= 0 && reference < M) {
    for (int m = 0; m < M; ++m) {
      if (m != reference) pairs.push_back({m, reference});
    }
  } else {
    for (int a = 0; a < M; ++a) {
      for (int b = a + 1; b < M; ++b) pairs.push_back({a, b});
    }
  }
  std::vector<std::vector<cd>> G(pairs.size(), std::vector<cd>((size_t)N, 0.0));
  std::vector<std::vector<cd>> X((size_t)M, std::vector<cd>((size_t)N));
  for (const int64_t start : frames) {
    const int64_t len = std::min<int64_t>(N, n - start);
    for (int m = 0; m < M; ++m) {
      std::vector<cd>& x = X[(size_t)m];
      for (int i = 0; i < N; ++i) {
        x[(size_t)i] = i < len ? (double)mics[(size_t)m][start + i] * window[(size_t)i] : 0.0;
      }
      fft.forward(x.data());
    }
    for (size_t k = 0; k < pairs.size(); ++k) {
      const std::vector<cd>& a = X[(size_t)pairs[k].first];
      const std::vector<cd>& b = X[(size_t)pairs[k].second];
      std::vector<cd>& g = G[k];
      for (int i = 0; i < N; ++i) g[(size_t)i] += a[(size_t)i] * std::conj(b[(size_t)i]);
    }
  }
  std::vector<Estimate> est(pairs.size());
  for (size_t k = 0; k < pairs.size(); ++k) est[k] = judge(std::move(G[k]), fft, p);

  if (reference >= 0 && reference < M) {
    out.reference = reference;
    out.members[(size_t)reference].accepted = true;
    for (size_t k = 0; k < pairs.size(); ++k) out.members[(size_t)pairs[k].first] = est[k];
    return out;
  }

  // The pairwise matrix: lag(a, b) = −lag(b, a), the same polarity.
  const auto lagOf = [&](int a, int b) -> Estimate {
    for (size_t k = 0; k < pairs.size(); ++k) {
      if (pairs[k].first == a && pairs[k].second == b) return est[k];
      if (pairs[k].first == b && pairs[k].second == a) {
        Estimate e = est[k];
        e.lag = -e.lag;
        e.fractional = -e.fractional;
        return e;
      }
    }
    return Estimate{};
  };
  // The reference: the mic the most others align to with confidence;
  // among equals, the earliest arrival (the most negative mean lag
  // against the others — the one nearest the kit).
  int best_ref = 0;
  int best_count = -1;
  double best_mean = 0.0;
  for (int r = 0; r < M; ++r) {
    int count = 0;
    double sum = 0.0;
    for (int m = 0; m < M; ++m) {
      if (m == r) continue;
      const Estimate e = lagOf(r, m);
      if (!e.accepted) continue;
      ++count;
      sum += (double)e.lag;
    }
    const double mean = count > 0 ? sum / count : 0.0;
    if (count > best_count || (count == best_count && mean < best_mean)) {
      best_ref = r;
      best_count = count;
      best_mean = mean;
    }
  }
  out.reference = best_ref;
  for (int m = 0; m < M; ++m) {
    out.members[(size_t)m] = m == best_ref ? Estimate{0, 0.0, false, 1e9, 1e9, true}
                                           : lagOf(m, best_ref);
  }
  return out;
}

Estimate estimateLag(const float* x, const float* y, int64_t n,
                     const Params& params) {
  const KitResult kit = alignKit({x, y}, n, 1, params);
  return kit.members.empty() ? Estimate{} : kit.members[0];
}

}  // namespace celestrian::dsp::mic_align
