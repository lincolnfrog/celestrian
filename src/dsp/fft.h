#pragma once

/**
 * A small complex FFT for message-thread analysis (the mic-alignment
 * estimator, docs/mic_align.md §3): iterative radix-2 over a power-of-two
 * size, with the bit-reversal and twiddle tables built once per size.
 * Not for the audio thread — it allocates at construction and is tuned
 * for clarity, not throughput (a few hundred microseconds per 8192
 * points, which the estimator's frame budget was sized for).
 *
 * The chirp decoder (src/headless/chirp_codec.h) keeps its own one-off
 * transform: it is the test instrument, and stays independent of the
 * code under test.
 */

#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

namespace celestrian::dsp {

class Fft {
 public:
  /** `n` must be a power of two ≥ 2. */
  explicit Fft(int n) : n_(n), rev_((size_t)n), tw_((size_t)n / 2) {
    int bits = 0;
    while ((1 << bits) < n) ++bits;
    for (int i = 0; i < n; ++i) {
      int r = 0;
      for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
      rev_[(size_t)i] = r;
    }
    const double pi = 3.14159265358979323846;
    for (int k = 0; k < n / 2; ++k) {
      const double a = -2.0 * pi * (double)k / (double)n;
      tw_[(size_t)k] = {std::cos(a), std::sin(a)};
    }
  }

  int size() const { return n_; }

  /** In place, unnormalized: X[k] = Σ x[j] e^{−2πi jk/n}. */
  void forward(std::complex<double>* a) const { transform(a, false); }
  /** In place, normalized by 1/n: the exact inverse of forward(). */
  void inverse(std::complex<double>* a) const {
    transform(a, true);
    const double s = 1.0 / (double)n_;
    for (int i = 0; i < n_; ++i) a[i] *= s;
  }

 private:
  void transform(std::complex<double>* a, bool inv) const {
    for (int i = 0; i < n_; ++i) {
      const int r = rev_[(size_t)i];
      if (r > i) std::swap(a[i], a[r]);
    }
    for (int len = 2; len <= n_; len <<= 1) {
      const int step = n_ / len;  // twiddle stride for this stage
      const int half = len / 2;
      for (int i = 0; i < n_; i += len) {
        for (int j = 0; j < half; ++j) {
          std::complex<double> w = tw_[(size_t)(j * step)];
          if (inv) w = std::conj(w);
          const std::complex<double> u = a[i + j];
          const std::complex<double> v = a[i + j + half] * w;
          a[i + j] = u + v;
          a[i + j + half] = u - v;
        }
      }
    }
  }

  int n_;
  std::vector<int> rev_;
  std::vector<std::complex<double>> tw_;
};

}  // namespace celestrian::dsp
