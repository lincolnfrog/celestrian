#pragma once

/**
 * THE MIC-ALIGNMENT ESTIMATOR (docs/mic_align.md §3): how much later
 * each mic of a kit heard the same performance than a reference mic,
 * and whether its polarity is flipped. Pure functions over sample
 * spans — no engine types, no graph — so the unit tests feed them
 * synthetic signals and the verb (engine/align.cc) only gathers and
 * applies. Message thread only: it allocates freely and is sized for a
 * fraction of a second over a whole kit.
 *
 * The method is GCC-PHAT, the standard time-difference-of-arrival
 * estimator: the cross-power spectrum of two mics is accumulated over
 * the loudest frames of the take, WHITENED (every bin to unit magnitude
 * inside the band — level and spectral tilt between mics then count for
 * nothing), and inverse-transformed into a correlation whose peak is
 * the lag. A flipped mic correlates NEGATIVELY at its true lag, which
 * is the polarity. Two thresholds judge the peak against the rest of
 * the correlation; a mic that fails them is SKIPPED, never aligned to
 * nonsense (two passes that share nothing, a tom mic that only ever
 * hears bleed).
 *
 * Conventions: a LAG of +d means x arrived d samples AFTER y
 * (x[t] ≈ ±y[t − d]); the align fact a verb stores for x against the
 * reference y is that lag — the content is pulled d samples earlier.
 */

#include <cstdint>
#include <vector>

namespace celestrian::dsp::mic_align {

/** The constants the thresholds and the frame budget are named by. */
inline constexpr double kDefaultMaxLagMs = 30.0;   // ≈ 10 m of air
inline constexpr double kCeilingMaxLagMs = 100.0;  // ≈ 34 m: the verb's cap
inline constexpr double kBandLowHz = 80.0;
inline constexpr double kBandHighHz = 8000.0;
inline constexpr int kMinFrame = 8192;
inline constexpr int kMaxFrames = 64;  // the loudest frames vote
inline constexpr double kQuietDbfs = -60.0;
/** The peak must stand this far over the next peak (outside ±1 ms) … */
inline constexpr double kMinPeakRatio = 2.0;
/** … and this far over the correlation's RMS floor. */
inline constexpr double kMinPeakToFloor = 6.0;
inline constexpr int kMaxMics = 16;

struct Params {
  double sample_rate = 48000.0;
  double max_lag_ms = kDefaultMaxLagMs;
  double band_low_hz = kBandLowHz;
  double band_high_hz = kBandHighHz;
  int max_frames = kMaxFrames;
};

/** One pair's answer. `lag` is the whole-sample lag, `fractional` the
 * sub-sample refinement (lag + fractional is the parabolic peak),
 * `polarity` the sign at the peak, the two ratios the thresholds were
 * judged on, `accepted` whether both passed. */
struct Estimate {
  int64_t lag = 0;
  double fractional = 0.0;
  bool polarity = false;
  double peak_ratio = 0.0;
  double peak_to_floor = 0.0;
  bool accepted = false;
};

/** The lag of `x` relative to `y` (both `n` samples, mono). */
Estimate estimateLag(const float* x, const float* y, int64_t n,
                     const Params& params);

/** The kit's answer: `reference` is the index that keeps align 0 — the
 * caller's, or when it passed −1 the mic chosen here (the one the most
 * others align to with confidence; ties to the earliest arrival); each
 * member's estimate is against it (the reference's own is zero,
 * accepted). */
struct KitResult {
  int reference = -1;
  std::vector<Estimate> members;
};

/** `mics`: one mono span per mic, all `n` samples; at most kMaxMics.
 * `reference` −1 = choose. */
KitResult alignKit(const std::vector<const float*>& mics, int64_t n,
                   int reference, const Params& params);

/** The frame length the estimator uses for `params` (a power of two):
 * the smallest ≥ kMinFrame that keeps every lag inside the window free
 * of circular aliasing. Exposed for the tests. */
int frameLengthFor(const Params& params);

}  // namespace celestrian::dsp::mic_align
