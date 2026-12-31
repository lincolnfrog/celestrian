// Pocket — the measurement (docs/pocket.md §3.1–§3.4, §3.6): what a take
// holds. The choice is pocket_choice.cc; pocket.h is the contract.

#include "pocket.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace celestrian::dsp::pocket {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kNever = std::numeric_limits<double>::infinity();
/** A lead that would cut before the take's start is given this sliced
 * weight, so no seam ever takes it. */
constexpr float kNoSuchCut = 1.0e6f;

double powerOf(double decibels) { return std::pow(10.0, decibels / 10.0); }

int64_t samplesOf(double milliseconds, double sample_rate) {
  return (int64_t)std::llround(milliseconds * sample_rate / 1000.0);
}

double millisecondsOf(int64_t samples, double sample_rate) {
  return (double)samples * 1000.0 / sample_rate;
}

/** The value at `share` of the way through `values` sorted (0 = least). */
template <typename Value>
Value percentileOf(std::vector<Value> values, double share) {
  if (values.empty()) return Value{};
  const size_t index = (size_t)std::clamp<double>(
      std::floor(share * (double)(values.size() - 1)), 0.0,
      (double)(values.size() - 1));
  std::nth_element(values.begin(), values.begin() + (std::ptrdiff_t)index,
                   values.end());
  return values[index];
}

double medianOf(std::vector<double> values) {
  if (values.empty()) return 0.0;
  std::sort(values.begin(), values.end());
  const size_t middle = values.size() / 2;
  return values.size() % 2 == 1 ? values[middle]
                                : 0.5 * (values[middle - 1] + values[middle]);
}

/** A value and how much it counts. */
using Weighted = std::pair<double, double>;

/** The middle of `values` by weight: the least value with half the
 * weight at or under it. */
double weightedMedianOf(std::vector<Weighted> values) {
  if (values.empty()) return 0.0;
  std::sort(values.begin(), values.end());
  double total = 0.0;
  for (const Weighted& value : values) total += value.second;
  double under = 0.0;
  for (const Weighted& value : values) {
    under += value.second;
    if (under >= 0.5 * total) return value.first;
  }
  return values.back().first;
}

/** Milliseconds since the last lap, for StageTimes. */
class StageClock {
 public:
  double lap() {
    const auto now = std::chrono::steady_clock::now();
    const double elapsed =
        std::chrono::duration<double, std::milli>(now - last_).count();
    last_ = now;
    return elapsed;
  }

 private:
  std::chrono::steady_clock::time_point last_ =
      std::chrono::steady_clock::now();
};

// --- The bands ----------------------------------------------------------

/** A second-order section, transposed direct form II. */
struct Biquad {
  double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
  double state1 = 0.0, state2 = 0.0;

  double process(double input) {
    const double output = b0 * input + state1;
    state1 = b1 * input - a1 * output + state2;
    state2 = b2 * input - a2 * output;
    return output;
  }
};

enum class Edge { LOW_PASS, HIGH_PASS };

/** A Butterworth edge at `hertz` (held under the Nyquist rate). */
Biquad butterworth(Edge edge, double hertz, double sample_rate) {
  const double omega =
      2.0 * kPi * std::min(hertz, 0.45 * sample_rate) / sample_rate;
  const double cosine = std::cos(omega);
  const double alpha = std::sin(omega) / std::sqrt(2.0);
  const double scale = 1.0 / (1.0 + alpha);
  Biquad section;
  if (edge == Edge::LOW_PASS) {
    section.b0 = 0.5 * (1.0 - cosine) * scale;
    section.b1 = (1.0 - cosine) * scale;
  } else {
    section.b0 = 0.5 * (1.0 + cosine) * scale;
    section.b1 = -(1.0 + cosine) * scale;
  }
  section.b2 = section.b0;
  section.a1 = -2.0 * cosine * scale;
  section.a2 = (1.0 - alpha) * scale;
  return section;
}

/** The take read every millisecond: frame k holds the samples
 * [frameStart(k), frameStart(k + 1)). */
struct Reading {
  double sample_rate = 0.0;
  int64_t frame_count = 0;
  /** Running sums of each band's mean square per frame (frame_count + 1
   * entries): a mean over any stretch of frames is one subtraction. */
  std::vector<double> energy_sum[kBandCount];
  /** The compressed level, and its rise — the onset strength. */
  std::vector<float> level[kBandCount];
  std::vector<float> rise[kBandCount];
  /** The held level: the level, never falling faster than the band's
   * release. What swells inside a decay stays under it. */
  std::vector<float> held[kBandCount];
  double loud[kBandCount] = {};
  bool empty[kBandCount] = {};

  int64_t frameStart(int64_t frame) const {
    return (int64_t)std::floor((double)frame * sample_rate / kFramesPerSecond);
  }
  int64_t frameOf(int64_t sample) const {
    return std::clamp<int64_t>(
        (int64_t)std::floor((double)sample * kFramesPerSecond / sample_rate),
        0, frame_count);
  }
  /** The mean square of `band` over frames [from, to), clamped to the
   * take; 0 for an empty stretch. */
  double meanEnergy(int band, int64_t from, int64_t to) const {
    from = std::clamp<int64_t>(from, 0, frame_count);
    to = std::clamp<int64_t>(to, 0, frame_count);
    if (to <= from) return 0.0;
    return (energy_sum[band][(size_t)to] - energy_sum[band][(size_t)from]) /
           (double)(to - from);
  }
};

/** The low and mid bands are filtered at a fraction of the sample rate:
 * each is fed the mean of this many samples in a row, since filtering
 * every band at the full rate is the bulk of the measuring time. What
 * folds down into a band read this way lies within the band's width of
 * a multiple of rate / n, and a mean over n samples is null at every
 * one of those: the low band takes it in 30 dB down or more, the mid
 * band — only from the top 2.5 kHz under half the sample rate — 15 dB
 * down or more. */
constexpr int kLowBandStride = 8;
constexpr int kMidBandStride = 2;

/** Splits the take in its three bands and sums each band's mean square
 * per frame. */
Reading readBands(const Take& take, const Tuning& tuning) {
  Reading reading;
  reading.sample_rate = take.sample_rate;
  reading.frame_count = (int64_t)std::floor(
      (double)take.sample_count * kFramesPerSecond / take.sample_rate);
  for (auto& sums : reading.energy_sum) {
    sums.assign((size_t)reading.frame_count + 1, 0.0);
  }
  // A filter's every output waits on its last, so one pass over the take
  // can go no faster than that wait. The take is therefore read as
  // kLanes stretches side by side, each with filters of its own: the
  // processor works the lanes' waits at once. A lane's filters are run
  // in over kRunInMs before its first frame, by which a filter this
  // short has forgotten that it started from rest.
  constexpr int kLanes = 4;
  constexpr double kRunInMs = 100.0;
  /** Whether a step's output is summed into its frame, or only runs the
   * filters in. */
  enum class Step { RUN_IN, COUNTED };
  struct Lane {
    Biquad low_bottom, low, mid_bottom, mid_top, high;
    double low_run = 0.0;
    double mid_run = 0.0;
    double sums[kBandCount] = {};
    int counts[kBandCount] = {};
    // A frame too short to hold one of a band's strides keeps the
    // band's mean square of the frame before.
    double held[kBandCount] = {};
    int64_t sample = 0;
    int64_t frame = 0;
    int64_t last_frame = 0;

    void step(const float* samples, Step step) {
      const bool counted = step == Step::COUNTED;
      // A sample that is no number is silence.
      const double input =
          std::isfinite(samples[sample]) ? (double)samples[sample] : 0.0;
      const double high_output = high.process(input);
      mid_run += input;
      low_run += input;
      if (counted) {
        sums[kHighBand] += high_output * high_output;
        ++counts[kHighBand];
      }
      if (sample % kMidBandStride == kMidBandStride - 1) {
        const double mid_output =
            mid_top.process(mid_bottom.process(mid_run / kMidBandStride));
        mid_run = 0.0;
        if (counted) {
          sums[kMidBand] += mid_output * mid_output;
          ++counts[kMidBand];
        }
      }
      if (sample % kLowBandStride == kLowBandStride - 1) {
        const double low_output =
            low.process(low_bottom.process(low_run / kLowBandStride));
        low_run = 0.0;
        if (counted) {
          sums[kLowBand] += low_output * low_output;
          ++counts[kLowBand];
        }
      }
      ++sample;
    }
  };
  Lane lanes[kLanes];
  std::vector<double> mean_square[kBandCount];
  for (auto& values : mean_square) {
    values.assign((size_t)reading.frame_count, 0.0);
  }
  const int64_t run_in = samplesOf(kRunInMs, take.sample_rate);
  for (int index = 0; index < kLanes; ++index) {
    Lane& lane = lanes[index];
    lane.low_bottom = butterworth(Edge::HIGH_PASS, tuning.low_band_bottom_hz,
                                  take.sample_rate / kLowBandStride);
    lane.low = butterworth(Edge::LOW_PASS, tuning.low_band_top_hz,
                           take.sample_rate / kLowBandStride);
    lane.mid_bottom = butterworth(Edge::HIGH_PASS, tuning.mid_band_bottom_hz,
                                  take.sample_rate / kMidBandStride);
    lane.mid_top = butterworth(Edge::LOW_PASS, tuning.mid_band_top_hz,
                               take.sample_rate / kMidBandStride);
    lane.high = butterworth(Edge::HIGH_PASS, tuning.high_band_bottom_hz,
                            take.sample_rate);
    lane.frame = reading.frame_count * index / kLanes;
    lane.last_frame = reading.frame_count * (index + 1) / kLanes;
    // The run-in starts on a stride of the lowest band, so every lane
    // gathers its strides in step with the take's own.
    const int64_t start = reading.frameStart(lane.frame);
    lane.sample = std::max<int64_t>(0, start - run_in) / kLowBandStride *
                  kLowBandStride;
    while (lane.sample < start) lane.step(take.samples, Step::RUN_IN);
  }
  const auto closeFrame = [&](Lane& lane) {
    for (int band = 0; band < kBandCount; ++band) {
      if (lane.counts[band] > 0) {
        lane.held[band] = lane.sums[band] / (double)lane.counts[band];
      }
      mean_square[band][(size_t)lane.frame] = lane.held[band];
      lane.sums[band] = 0.0;
      lane.counts[band] = 0;
    }
    ++lane.frame;
  };
  while (true) {
    // Every lane with a frame left takes its next one; the samples they
    // all hold are stepped lane by lane, the rest lane after lane.
    int64_t ends[kLanes];
    int64_t together = std::numeric_limits<int64_t>::max();
    int open = 0;
    for (int index = 0; index < kLanes; ++index) {
      Lane& lane = lanes[index];
      if (lane.frame >= lane.last_frame) {
        ends[index] = lane.sample;
        continue;
      }
      ends[index] =
          std::min(reading.frameStart(lane.frame + 1), take.sample_count);
      together = std::min(together, ends[index] - lane.sample);
      ++open;
    }
    if (open == 0) break;
    if (open == kLanes) {
      for (int64_t count = 0; count < together; ++count) {
        for (Lane& lane : lanes) lane.step(take.samples, Step::COUNTED);
      }
    }
    for (int index = 0; index < kLanes; ++index) {
      Lane& lane = lanes[index];
      if (lane.frame >= lane.last_frame) continue;
      while (lane.sample < ends[index]) lane.step(take.samples, Step::COUNTED);
      closeFrame(lane);
    }
  }
  for (int band = 0; band < kBandCount; ++band) {
    for (int64_t frame = 0; frame < reading.frame_count; ++frame) {
      reading.energy_sum[band][(size_t)frame + 1] =
          reading.energy_sum[band][(size_t)frame] +
          mean_square[band][(size_t)frame];
    }
  }
  return reading;
}

int levelWindowFrames(const Tuning& tuning, int band) {
  return std::max(1, (int)std::lround(tuning.level_window_ms[band] *
                                      kFramesPerSecond / 1000.0));
}

/** What the held level falls by in one frame, in the compressed level's
 * units (natural log of a mean square). */
double holdReleasePerFrame(const Tuning& tuning, int band) {
  return tuning.hit_hold_release_db_per_second[band] * std::log(10.0) / 10.0 /
         kFramesPerSecond;
}

/** Each band's level (causal mean square, compressed about its knee),
 * its rise and its held level. False when the take is silent. */
bool readLevels(Reading& reading, const Tuning& tuning) {
  const int64_t frames = reading.frame_count;
  std::vector<float> smoothed[kBandCount];
  double loudest = 0.0;
  for (int band = 0; band < kBandCount; ++band) {
    const int window = levelWindowFrames(tuning, band);
    smoothed[band].resize((size_t)frames);
    for (int64_t frame = 0; frame < frames; ++frame) {
      const int64_t from = std::max<int64_t>(0, frame + 1 - window);
      smoothed[band][(size_t)frame] =
          (float)((reading.energy_sum[band][(size_t)frame + 1] -
                   reading.energy_sum[band][(size_t)from]) /
                  (double)window);
    }
    reading.loud[band] =
        (double)percentileOf(smoothed[band], tuning.loud_percentile);
    loudest = std::max(loudest, reading.loud[band]);
  }
  if (loudest < powerOf(tuning.silence_dbfs)) return false;
  for (int band = 0; band < kBandCount; ++band) {
    reading.level[band].assign((size_t)frames, 0.0f);
    reading.rise[band].assign((size_t)frames, 0.0f);
    reading.held[band].assign((size_t)frames, 0.0f);
    reading.empty[band] =
        reading.loud[band] < loudest * powerOf(tuning.empty_band_db);
    if (reading.empty[band]) continue;
    const double knee = reading.loud[band] * powerOf(tuning.level_knee_db);
    const int window = levelWindowFrames(tuning, band);
    for (int64_t frame = 0; frame < frames; ++frame) {
      reading.level[band][(size_t)frame] =
          (float)std::log1p((double)smoothed[band][(size_t)frame] / knee);
    }
    for (int64_t frame = 0; frame < frames; ++frame) {
      const float before =
          frame >= window ? reading.level[band][(size_t)(frame - window)] : 0.0f;
      reading.rise[band][(size_t)frame] =
          std::max(0.0f, reading.level[band][(size_t)frame] - before);
    }
    const float release = (float)holdReleasePerFrame(tuning, band);
    float held = 0.0f;
    for (int64_t frame = 0; frame < frames; ++frame) {
      held = std::max(reading.level[band][(size_t)frame], held - release);
      reading.held[band][(size_t)frame] = held;
    }
  }
  return true;
}

// --- Hits ---------------------------------------------------------------

/** The hits of one band, by position: the peaks of its rise whose attack
 * lifts the level over the held level it started under, the strongest
 * first where two peak or start within the spacing, each placed where
 * its attack starts. */
std::vector<Hit> findHits(const Reading& reading, int band,
                          const Tuning& tuning) {
  const std::vector<float>& rise = reading.rise[band];
  const int64_t frames = reading.frame_count;
  struct Peak {
    int64_t frame;
    float strength;
  };
  std::vector<Peak> peaks;
  for (int64_t frame = 1; frame + 1 < frames; ++frame) {
    const float value = rise[(size_t)frame];
    if (value >= (float)tuning.hit_minimum_rise &&
        value > rise[(size_t)frame - 1] && value >= rise[(size_t)frame + 1]) {
      peaks.push_back({frame, value});
    }
  }
  std::sort(peaks.begin(), peaks.end(), [](const Peak& a, const Peak& b) {
    return a.strength != b.strength ? a.strength > b.strength
                                    : a.frame < b.frame;
  });
  const int64_t spacing = std::max<int64_t>(
      1, (int64_t)std::lround(tuning.hit_spacing_ms * kFramesPerSecond / 1000.0));
  const int window = levelWindowFrames(tuning, band);
  const int64_t reach = 2 * window + 10;
  const std::vector<float>& level = reading.level[band];
  const std::vector<float>& held = reading.held[band];
  const float release = (float)holdReleasePerFrame(tuning, band);
  // Frames within the spacing of a hit's peak, and of a hit's start.
  std::vector<char> peak_taken((size_t)frames, 0);
  std::vector<char> start_taken((size_t)frames, 0);
  const auto mark = [frames, spacing](std::vector<char>& taken, int64_t frame) {
    const int64_t from = std::max<int64_t>(0, frame - spacing + 1);
    const int64_t to = std::min<int64_t>(frames, frame + spacing);
    std::fill(taken.begin() + from, taken.begin() + to, (char)1);
  };
  std::vector<Hit> hits;
  for (const Peak& peak : peaks) {
    if (peak_taken[(size_t)peak.frame]) continue;
    // The attack starts where the rise first passes its share of the peak.
    const float threshold = (float)tuning.attack_start_share * peak.strength;
    int64_t start = peak.frame;
    const int64_t earliest = std::max<int64_t>(0, peak.frame - reach);
    while (start > earliest && rise[(size_t)start - 1] > threshold) --start;
    if (start_taken[(size_t)start]) continue;
    // The lift: the top the attack reaches, over what the held level
    // would have fallen to by the frame it starts on.
    float top = level[(size_t)peak.frame];
    const int64_t top_until = std::min<int64_t>(frames, peak.frame + window + 1);
    for (int64_t frame = peak.frame; frame < top_until; ++frame) {
      top = std::max(top, level[(size_t)frame]);
    }
    const float under =
        start > 0 ? std::max(0.0f, held[(size_t)start - 1] - release) : 0.0f;
    if (top - under < (float)tuning.hit_minimum_rise) continue;
    mark(peak_taken, peak.frame);
    mark(start_taken, start);
    Hit hit;
    hit.band = band;
    hit.position = reading.frameStart(start);
    hit.strength = peak.strength;
    hits.push_back(hit);
  }
  std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
    return a.position != b.position ? a.position < b.position
                                    : a.strength > b.strength;
  });
  if (!hits.empty()) {
    std::vector<double> strengths;
    for (const Hit& hit : hits) strengths.push_back(hit.strength);
    const double strong =
        percentileOf(strengths, tuning.strong_hit_percentile);
    for (Hit& hit : hits) {
      hit.weight = strong > 0.0 ? std::min(1.0, hit.strength / strong) : 0.0;
    }
  }
  return hits;
}

// --- Cells and their fingerprints ---------------------------------------

/** What the measurement holds per cell beside the report. A cell's
 * window is [c·Q − guard, (c + 1)·Q − guard): a hit within the lean's
 * reach before a Q line counts with the cell that follows. */
struct Cells {
  int count = 0;
  int64_t quantum = 0;
  int64_t guard = 0;  // samples
  double sample_rate = 0.0;
  /** Each cell's hits per band: offsets from its Q line in ms, rising,
   * and each hit's weight beside it. */
  std::vector<std::vector<double>> offsets[kBandCount];
  std::vector<std::vector<double>> weights[kBandCount];
  /** Each cell's fingerprint, at unit length (all zero for a cell with
   * no hits): `width` values per cell, `bins` for each of `lanes` lanes
   * in turn. A band's hits lie in its kRingParts lanes, shared between
   * them by the cosine and the sine of the angle its ring is turned to
   * (readCells): the product of two cells' parts is then the likeness of
   * the band's strokes times the cosine of the angle between the rings. */
  int bins = 0;
  int lanes = 0;
  int width = 0;
  std::vector<float> fingerprints;
  std::vector<char> has_hits;
  std::vector<double> level_db;
  /** Each cell's ring per band (Cell::ring_db) and whether a stroke of
   * it was there to read; the take's two sounds in each band; where each
   * cell stands between them (Cell::sound); and how far its part of the
   * band is turned for it, as a share of a quarter turn. */
  std::vector<double> ring_db[kBandCount];
  std::vector<char> ring_read[kBandCount];
  Sounds sounds[kBandCount];
  std::vector<double> stands[kBandCount];
  std::vector<double> turned[kBandCount];

  const float* fingerprintOf(int cell) const {
    return fingerprints.data() + (size_t)cell * (size_t)width;
  }
};

float dotOf(const float* a, const float* b, int width) {
  float sum = 0.0f;
  for (int index = 0; index < width; ++index) sum += a[index] * b[index];
  return sum;
}

/** Scales `values` to unit length; false (left as they are) when they
 * are all zero. */
bool makeUnit(float* values, int width) {
  const float length = std::sqrt(dotOf(values, values, width));
  if (length <= 0.0f) return false;
  for (int index = 0; index < width; ++index) values[index] /= length;
  return true;
}

/** The lanes a band's hits are shared between by its ring. */
constexpr int kRingParts = 2;

/** The rings of the strokes of `band` that start in samples
 * [from, to), each beside its weight (Tuning::ring_stroke_ms): none for
 * a band that holds nothing to read. `hits` are the band's, by position. */
std::vector<Weighted> ringsOf(const Reading& reading,
                              const std::vector<Hit>& hits, int band,
                              int64_t from, int64_t to, const Tuning& tuning) {
  std::vector<Weighted> rings;
  if (reading.empty[band] || reading.loud[band] <= 0.0) return rings;
  const auto framesOf = [](double milliseconds) {
    return std::max<int64_t>(
        1, std::llround(milliseconds * kFramesPerSecond / 1000.0));
  };
  const int64_t stroke = framesOf(tuning.ring_stroke_ms);
  const int64_t window = framesOf(tuning.ring_window_ms);
  const auto positioned = [](const Hit& hit, int64_t position) {
    return hit.position < position;
  };
  const auto first = std::lower_bound(hits.begin(), hits.end(), from, positioned);
  const auto last = std::lower_bound(first, hits.end(), to, positioned);
  for (auto hit = first; hit != last; ++hit) {
    const int64_t start = reading.frameOf(hit->position);
    const auto next = std::next(hit);
    const int64_t until = next != hits.end() ? reading.frameOf(next->position)
                                             : reading.frame_count;
    if (start + stroke + window > until) continue;
    const double own = reading.meanEnergy(band, start, start + stroke);
    if (own <= 0.0) continue;
    double least = kNever;
    for (int64_t at = start + stroke; at + window <= until; at += window) {
      least = std::min(least, reading.meanEnergy(band, at, at + window));
    }
    // The last stretch before the next stroke, where one that is dying
    // away is quietest, whatever is left over of the windows before it.
    least = std::min(least, reading.meanEnergy(band, until - window, until));
    const double ring = 10.0 * std::log10(std::max(least, 1.0e-30) / own);
    rings.push_back(
        {std::clamp(ring, tuning.ring_floor_db, 0.0), hit->weight});
  }
  return rings;
}

/** The two sounds `rings` hold (Tuning::ring_same_db): parted where the
 * two lots lie closest about their own means, the lower lot the short
 * sound. */
Sounds soundsOf(std::vector<double> rings, const Tuning& tuning) {
  Sounds sounds;
  if (rings.empty()) return sounds;
  std::sort(rings.begin(), rings.end());
  const size_t count = rings.size();
  std::vector<double> sum(count + 1, 0.0);
  std::vector<double> sum_of_squares(count + 1, 0.0);
  for (size_t index = 0; index < count; ++index) {
    sum[index + 1] = sum[index] + rings[index];
    sum_of_squares[index + 1] =
        sum_of_squares[index] + rings[index] * rings[index];
  }
  sounds.short_db = sounds.long_db = sum[count] / (double)count;
  const size_t least = (size_t)std::max(tuning.minimum_place_cells, 1);
  if (count < 2 * least) return sounds;
  /** How far the `size` rings from `from` lie from their mean, squared
   * and summed. */
  const auto spreadOf = [&sum, &sum_of_squares](size_t from, size_t size) {
    const double total = sum[from + size] - sum[from];
    return sum_of_squares[from + size] - sum_of_squares[from] -
           total * total / (double)size;
  };
  size_t parted_at = least;
  double tightest = kNever;
  for (size_t lower = least; lower + least <= count; ++lower) {
    const double spread = spreadOf(0, lower) + spreadOf(lower, count - lower);
    if (spread < tightest) {
      tightest = spread;
      parted_at = lower;
    }
  }
  sounds.short_db = sum[parted_at] / (double)parted_at;
  sounds.long_db = (sum[count] - sum[parted_at]) / (double)(count - parted_at);
  const double apart = sounds.long_db - sounds.short_db;
  if (tuning.ring_apart_db <= 0.0 || apart <= tuning.ring_same_db) return sounds;
  sounds.turn = apart >= tuning.ring_apart_db
                    ? 1.0
                    : (apart - tuning.ring_same_db) /
                          (tuning.ring_apart_db - tuning.ring_same_db);
  return sounds;
}

Cells readCells(const Take& take, const Reading& reading,
                const std::vector<Hit> band_hits[kBandCount],
                const Tuning& tuning) {
  Cells cells;
  cells.count = (int)(take.sample_count / take.quantum);
  cells.quantum = take.quantum;
  cells.sample_rate = take.sample_rate;
  cells.guard = samplesOf(tuning.lean_search_ms, take.sample_rate);
  const double quantum_ms = millisecondsOf(take.quantum, take.sample_rate);
  const int bins =
      std::max(1, (int)std::ceil(quantum_ms / tuning.fingerprint_step_ms));
  cells.bins = bins;
  cells.lanes = kBandCount * kRingParts;
  cells.width = bins * cells.lanes;
  cells.fingerprints.assign((size_t)cells.count * (size_t)cells.width, 0.0f);
  cells.has_hits.assign((size_t)cells.count, 0);
  cells.level_db.assign((size_t)cells.count, 0.0);
  /** The first lane of a band in a cell's fingerprint: the band's hits
   * are laid here, and shared with its second lane once its ring is
   * known. */
  const auto partOf = [&cells, bins](int cell, int band) {
    return cells.fingerprints.data() + (size_t)cell * (size_t)cells.width +
           (size_t)band * (size_t)kRingParts * (size_t)bins;
  };
  const double half_base = 2.0 * tuning.blur_ms;
  const int64_t blur_reach = samplesOf(half_base, take.sample_rate);
  for (int band = 0; band < kBandCount; ++band) {
    cells.offsets[band].assign((size_t)cells.count, {});
    cells.weights[band].assign((size_t)cells.count, {});
    const std::vector<Hit>& hits = band_hits[band];
    for (int cell = 0; cell < cells.count; ++cell) {
      const int64_t line = (int64_t)cell * take.quantum;
      const int64_t window_start = line - cells.guard;
      const int64_t window_end = window_start + take.quantum;
      const auto positioned = [](const Hit& hit, int64_t position) {
        return hit.position < position;
      };
      // The hits of the cell itself.
      auto first = std::lower_bound(hits.begin(), hits.end(), window_start,
                                    positioned);
      auto last =
          std::lower_bound(first, hits.end(), window_end, positioned);
      for (auto hit = first; hit != last; ++hit) {
        cells.offsets[band][(size_t)cell].push_back(
            millisecondsOf(hit->position - line, take.sample_rate));
        cells.weights[band][(size_t)cell].push_back(hit->weight);
      }
      if (first != last) cells.has_hits[(size_t)cell] = 1;
      // The fingerprint: each hit a triangle, those just outside the
      // window reaching into its edge bins.
      float* fingerprint = partOf(cell, band);
      first = std::lower_bound(hits.begin(), hits.end(),
                               window_start - blur_reach, positioned);
      last = std::lower_bound(first, hits.end(), window_end + blur_reach,
                              positioned);
      for (auto hit = first; hit != last; ++hit) {
        const double centre =
            millisecondsOf(hit->position - window_start, take.sample_rate);
        const int from = std::max(
            0, (int)std::floor((centre - half_base) / tuning.fingerprint_step_ms));
        const int to = std::min(
            bins - 1,
            (int)std::ceil((centre + half_base) / tuning.fingerprint_step_ms));
        for (int bin = from; bin <= to; ++bin) {
          const double at = ((double)bin + 0.5) * tuning.fingerprint_step_ms;
          const double height = 1.0 - std::abs(at - centre) / half_base;
          if (height > 0.0) fingerprint[bin] += (float)(hit->weight * height);
        }
      }
    }
    // Each band counts the same over the take: its part of every
    // fingerprint is scaled by its usual length — the middle one among
    // the cells that hold a hit of the band — so eight hats to the cell
    // do not outweigh two kicks.
    std::vector<double> lengths;
    for (int cell = 0; cell < cells.count; ++cell) {
      const float* part = partOf(cell, band);
      const double length = std::sqrt((double)dotOf(part, part, bins));
      if (length > 0.0) lengths.push_back(length);
    }
    const double usual_length = medianOf(lengths);
    if (usual_length <= 0.0) continue;
    for (int cell = 0; cell < cells.count; ++cell) {
      float* part = partOf(cell, band);
      for (int bin = 0; bin < bins; ++bin) part[bin] /= (float)usual_length;
    }
  }
  // Each cell's ring in each band. No part is turned by it here: what
  // the take's two sounds are is read among the cells that stand in a
  // place (turnBySound), and the places are not formed yet.
  for (int band = 0; band < kBandCount; ++band) {
    cells.ring_db[band].assign((size_t)cells.count, 0.0);
    cells.ring_read[band].assign((size_t)cells.count, 0);
    cells.stands[band].assign((size_t)cells.count, 0.0);
    cells.turned[band].assign((size_t)cells.count, 0.0);
    for (int cell = 0; cell < cells.count; ++cell) {
      const int64_t window_start = (int64_t)cell * take.quantum - cells.guard;
      std::vector<Weighted> strokes =
          ringsOf(reading, band_hits[band], band, window_start,
                  window_start + take.quantum, tuning);
      // The mean of the shorter half of the strokes, by weight: what the
      // hand keeps time on, not the crash that rings over a few of them.
      // The stroke that straddles the half counts by its part under it,
      // so a stroke more or less moves the mean by little.
      std::sort(strokes.begin(), strokes.end());
      double weight = 0.0;
      for (const Weighted& stroke : strokes) weight += stroke.second;
      if (weight <= 0.0) continue;
      const double half = 0.5 * weight;
      double sum = 0.0;
      double taken = 0.0;
      for (const Weighted& stroke : strokes) {
        const double part = std::min(stroke.second, half - taken);
        if (part <= 0.0) break;
        sum += stroke.first * part;
        taken += part;
      }
      cells.ring_db[band][(size_t)cell] = sum / half;
      cells.ring_read[band][(size_t)cell] = 1;
    }
  }
  for (int cell = 0; cell < cells.count; ++cell) {
    float* fingerprint =
        cells.fingerprints.data() + (size_t)cell * (size_t)cells.width;
    if (!makeUnit(fingerprint, cells.width)) cells.has_hits[(size_t)cell] = 0;
    const int64_t from = reading.frameOf((int64_t)cell * take.quantum);
    const int64_t to = reading.frameOf((int64_t)(cell + 1) * take.quantum);
    double energy = 0.0;
    for (int band = 0; band < kBandCount; ++band) {
      energy += reading.meanEnergy(band, from, to);
    }
    cells.level_db[(size_t)cell] = 10.0 * std::log10(energy + 1.0e-12);
  }
  return cells;
}

/** Reads the take's two sounds in each band among the cells `place_of`
 * holds in a place (Tuning::ring_same_db), and, where a band holds two,
 * turns each cell's part of it by the sound the cell is on
 * (Tuning::ring_between_share): not at all on the short sound, by the
 * sounds' whole turn on the long one, by a share of it between them. A
 * turn leaves a part's length as it was and shares its hits between the
 * band's two lanes, so cells turned alike are as alike as before. A cell
 * with no stroke to read stands half way, whatever share of the way is
 * between the sounds. True when any band was turned.
 *
 * A take is turned once: every part must lie wholly in its band's first
 * lane, as readCells leaves it, and the second lane is written over. */
bool turnBySound(Cells& cells, const std::vector<int>& place_of,
                 const Tuning& tuning) {
  const double quarter_turn = 1.5707963267948966;
  bool any_turned = false;
  for (int band = 0; band < kBandCount; ++band) {
    std::vector<double> rings;
    for (int cell = 0; cell < cells.count; ++cell) {
      if (cells.ring_read[band][(size_t)cell] && place_of[(size_t)cell] >= 0) {
        rings.push_back(cells.ring_db[band][(size_t)cell]);
      }
    }
    const Sounds sounds = soundsOf(rings, tuning);
    cells.sounds[band] = sounds;
    for (int cell = 0; cell < cells.count; ++cell) {
      if (!cells.ring_read[band][(size_t)cell]) {
        cells.ring_db[band][(size_t)cell] =
            0.5 * (sounds.short_db + sounds.long_db);
      }
    }
    if (sounds.turn <= 0.0) continue;
    any_turned = true;
    const double between = tuning.ring_between_share;
    float* const band_parts = cells.fingerprints.data() +
                              (size_t)band * (size_t)kRingParts * (size_t)cells.bins;
    for (int cell = 0; cell < cells.count; ++cell) {
      const double along = (cells.ring_db[band][(size_t)cell] - sounds.short_db) /
                           (sounds.long_db - sounds.short_db);
      const double way =
          !cells.ring_read[band][(size_t)cell]
              ? 0.5
              : between > 0.0
                    ? std::clamp((along - 0.5 * (1.0 - between)) / between, 0.0,
                                 1.0)
                    : (along >= 0.5 ? 1.0 : 0.0);
      cells.stands[band][(size_t)cell] = way;
      cells.turned[band][(size_t)cell] = way * sounds.turn;
      const double angle = way * sounds.turn * quarter_turn;
      const float cosine = (float)std::cos(angle);
      const float sine = (float)std::sin(angle);
      float* first = band_parts + (size_t)cell * (size_t)cells.width;
      float* second = first + cells.bins;
      for (int bin = 0; bin < cells.bins; ++bin) {
        second[bin] = first[bin] * sine;
        first[bin] *= cosine;
      }
    }
  }
  return any_turned;
}

// --- The pattern --------------------------------------------------------

/** The likeness of cell `a` to cell `b` with each lane of `b` slid
 * `shift` bins along its Q, round its end: the bands' strokes slide,
 * their rings stay. */
float slidLikeness(const Cells& cells, int a, int b, int shift) {
  const float* still = cells.fingerprintOf(a);
  const float* slid = cells.fingerprintOf(b);
  float sum = 0.0f;
  for (int lane = 0; lane < cells.lanes; ++lane) {
    const float* first = still + (size_t)lane * (size_t)cells.bins;
    const float* second = slid + (size_t)lane * (size_t)cells.bins;
    const int unwrapped = cells.bins - shift;
    sum += dotOf(first, second + shift, unwrapped);
    sum += dotOf(first + unwrapped, second, shift);
  }
  return sum;
}

/** The pattern: over the pairs of cells that are both played. Then what
 * chance gives: the same reading with one cell of each pair slid along
 * its Q. */
void findPattern(Measurement& measurement, const Cells& cells,
                 const Tuning& tuning) {
  const int count = measurement.cell_count;
  const auto played = [&cells](int a, int b) {
    return cells.has_hits[(size_t)a] && cells.has_hits[(size_t)b];
  };
  double best = -1.0;
  for (int index = 0; index < kPatternLengthCount; ++index) {
    const int length = tuning.pattern_lengths[index];
    measurement.pattern_likeness[index] = -1.0;
    if (length < 1) continue;
    double sum = 0.0;
    int pairs = 0;
    for (int cell = 0; cell + length < count; ++cell) {
      if (!played(cell, cell + length)) continue;
      sum += measurement.likenessOf(cell, cell + length);
      ++pairs;
    }
    if (pairs < length) continue;
    measurement.pattern_likeness[index] = sum / (double)pairs;
    best = std::max(best, measurement.pattern_likeness[index]);
  }
  measurement.pattern = 1;
  measurement.pattern_mean_likeness = 0.0;
  for (int index = 0; index < kPatternLengthCount; ++index) {
    const double likeness = measurement.pattern_likeness[index];
    if (likeness < 0.0 || likeness < best - tuning.pattern_tolerance) continue;
    if (measurement.pattern_mean_likeness > 0.0 &&
        tuning.pattern_lengths[index] >= measurement.pattern) {
      continue;
    }
    measurement.pattern = tuning.pattern_lengths[index];
    measurement.pattern_mean_likeness = std::max(likeness, 1.0e-12);
  }
  // What chance gives: the same reading — the best of the tried lengths
  // — with one cell of each pair slid along its Q, over many slides. A
  // slide can fall on the playing's own spacing and read high, so the
  // middle reading stands for chance.
  constexpr int kSlideCount = 16;
  constexpr double kSlideTurn = 0.6180339887498949;
  std::vector<double> readings;
  for (int slide = 1; slide <= kSlideCount; ++slide) {
    const double turn = (double)slide * kSlideTurn;
    const int shift =
        (int)std::lround((turn - std::floor(turn)) * (double)cells.bins) %
        cells.bins;
    if (shift == 0) continue;
    double best_slid = -1.0;
    for (int index = 0; index < kPatternLengthCount; ++index) {
      const int length = tuning.pattern_lengths[index];
      if (measurement.pattern_likeness[index] < 0.0) continue;
      double sum = 0.0;
      int pairs = 0;
      for (int cell = 0; cell + length < count; ++cell) {
        if (!played(cell, cell + length)) continue;
        sum += slidLikeness(cells, cell, cell + length, shift);
        ++pairs;
      }
      if (pairs > 0) best_slid = std::max(best_slid, sum / (double)pairs);
    }
    if (best_slid >= 0.0) readings.push_back(best_slid);
  }
  measurement.chance_likeness = medianOf(readings);
}

// --- Places and grooves -------------------------------------------------

/** The usual cell of each place: the sum of its cells' fingerprints, at
 * unit length. */
struct UsualCells {
  int width = 0;
  std::vector<float> values;  // place × width
  std::vector<int> cell_counts;

  const float* of(int place) const {
    return values.data() + (size_t)place * (size_t)width;
  }
};

UsualCells usualCellsOf(const Cells& cells, const std::vector<int>& place_of,
                        int place_count) {
  UsualCells usual;
  usual.width = cells.width;
  usual.values.assign((size_t)place_count * (size_t)cells.width, 0.0f);
  usual.cell_counts.assign((size_t)place_count, 0);
  for (int cell = 0; cell < cells.count; ++cell) {
    const int place = place_of[(size_t)cell];
    if (place < 0) continue;
    float* sum = usual.values.data() + (size_t)place * (size_t)cells.width;
    const float* fingerprint = cells.fingerprintOf(cell);
    for (int index = 0; index < cells.width; ++index) {
      sum[index] += fingerprint[index];
    }
    ++usual.cell_counts[(size_t)place];
  }
  for (int place = 0; place < place_count; ++place) {
    makeUnit(usual.values.data() + (size_t)place * (size_t)cells.width,
             cells.width);
  }
  return usual;
}

/** Renumbers the places in use, in order of their first cell; places of
 * fewer than `minimum` cells are let go. Answers the count. */
int renumberPlaces(std::vector<int>& place_of, int minimum) {
  int highest = -1;
  for (const int place : place_of) highest = std::max(highest, place);
  std::vector<int> sizes((size_t)(highest + 1), 0);
  for (const int place : place_of) {
    if (place >= 0) ++sizes[(size_t)place];
  }
  std::vector<int> renumbered((size_t)(highest + 1), -1);
  int count = 0;
  for (int& place : place_of) {
    if (place < 0) continue;
    if (sizes[(size_t)place] < minimum) {
      place = -1;
      continue;
    }
    if (renumbered[(size_t)place] < 0) renumbered[(size_t)place] = count++;
    place = renumbered[(size_t)place];
  }
  return count;
}

/** Parts in two every place whose cells are of two kinds: its cells are
 * gathered round the two least alike among them, and the halves stand as
 * places of their own when each holds enough cells and their usual cells
 * are less alike than Tuning::same_place_likeness of what two halves
 * taken blindly are. Answers the count of places. */
int splitPlaces(const Cells& cells, const Tuning& tuning,
                std::vector<int>& place_of, int place_count) {
  const int width = cells.width;
  const auto usualOf = [&cells, width](const std::vector<int>& members) {
    std::vector<float> sum((size_t)width, 0.0f);
    for (const int cell : members) {
      const float* fingerprint = cells.fingerprintOf(cell);
      for (int index = 0; index < width; ++index) {
        sum[(size_t)index] += fingerprint[index];
      }
    }
    makeUnit(sum.data(), width);
    return sum;
  };
  int next_place = place_count;
  for (int place = 0; place < place_count; ++place) {
    std::vector<int> members;
    for (int cell = 0; cell < cells.count; ++cell) {
      if (place_of[(size_t)cell] == place) members.push_back(cell);
    }
    if ((int)members.size() < 2 * tuning.minimum_place_cells) continue;
    // The two cells to gather round: the one least like the place's
    // usual cell, and the one least like that one.
    const std::vector<float> whole = usualOf(members);
    const auto leastLike = [&](const float* other) {
      int found = members.front();
      float least = std::numeric_limits<float>::max();
      for (const int cell : members) {
        const float likeness = dotOf(cells.fingerprintOf(cell), other, width);
        if (likeness < least) {
          least = likeness;
          found = cell;
        }
      }
      return found;
    };
    const int first_seed = leastLike(whole.data());
    const int second_seed = leastLike(cells.fingerprintOf(first_seed));
    std::vector<float> first_usual(cells.fingerprintOf(first_seed),
                                   cells.fingerprintOf(first_seed) + width);
    std::vector<float> second_usual(cells.fingerprintOf(second_seed),
                                    cells.fingerprintOf(second_seed) + width);
    std::vector<char> in_second(members.size(), 0);
    std::vector<int> firsts;
    std::vector<int> seconds;
    constexpr int kPasses = 8;
    for (int pass = 0; pass < kPasses; ++pass) {
      bool moved = false;
      firsts.clear();
      seconds.clear();
      for (size_t index = 0; index < members.size(); ++index) {
        const float* fingerprint = cells.fingerprintOf(members[index]);
        const char second =
            dotOf(fingerprint, second_usual.data(), width) >
                    dotOf(fingerprint, first_usual.data(), width)
                ? 1
                : 0;
        moved = moved || second != in_second[index];
        in_second[index] = second;
        (second ? seconds : firsts).push_back(members[index]);
      }
      if (firsts.empty() || seconds.empty()) break;
      first_usual = usualOf(firsts);
      second_usual = usualOf(seconds);
      if (!moved && pass > 0) break;
    }
    if ((int)firsts.size() < tuning.minimum_place_cells ||
        (int)seconds.size() < tuning.minimum_place_cells) {
      continue;
    }
    // Halves taken blindly: by a turn no figure of the playing keeps step
    // with (every other cell would be the two kinds of a two-cell figure).
    constexpr double kBlindTurn = 0.6180339887498949;
    std::vector<int> blind_firsts;
    std::vector<int> blind_seconds;
    for (size_t index = 0; index < members.size(); ++index) {
      const double turn = (double)index * kBlindTurn;
      (turn - std::floor(turn) < 0.5 ? blind_firsts : blind_seconds)
          .push_back(members[index]);
    }
    if (blind_firsts.empty() || blind_seconds.empty()) continue;
    const float blind = dotOf(usualOf(blind_firsts).data(),
                              usualOf(blind_seconds).data(), width);
    const float parted = dotOf(first_usual.data(), second_usual.data(), width);
    if (parted >= (float)tuning.same_place_likeness * blind) continue;
    for (const int cell : seconds) place_of[(size_t)cell] = next_place;
    ++next_place;
  }
  return renumberPlaces(place_of, tuning.minimum_place_cells);
}

/** Gives each cell its place, or −1. First the cells are gathered round
 * the cell with the most peers — two cells are peers at `alike` of how
 * alike cells ever are in this take; then, until nothing moves: places
 * whose usual cells are alike become one, each cell goes to the place
 * whose usual cell it is most alike, a cell under `alike` of how alike
 * cells ever are to their place is left out, and a place whose cells are
 * of two kinds is parted (splitPlaces). */
int formPlaces(const Measurement& measurement, const Cells& cells,
               const Tuning& tuning, std::vector<int>& place_of) {
  const int count = cells.count;
  place_of.assign((size_t)count, -1);
  if (measurement.best_between_cells <= 0.0) return 0;
  const float peers_at =
      (float)(tuning.alike * measurement.best_between_cells);
  std::vector<char> free_cell((size_t)count);
  for (int cell = 0; cell < count; ++cell) {
    free_cell[(size_t)cell] = cells.has_hits[(size_t)cell];
  }
  int place_count = 0;
  while (true) {
    int centre = -1;
    int most = -1;
    for (int cell = 0; cell < count; ++cell) {
      if (!free_cell[(size_t)cell]) continue;
      int peers = 0;
      for (int other = 0; other < count; ++other) {
        if (other != cell && free_cell[(size_t)other] &&
            measurement.likenessOf(cell, other) >= peers_at) {
          ++peers;
        }
      }
      if (peers > most) {
        most = peers;
        centre = cell;
      }
    }
    if (centre < 0 || most + 1 < tuning.minimum_place_cells) break;
    for (int other = 0; other < count; ++other) {
      if (other == centre ||
          (free_cell[(size_t)other] &&
           measurement.likenessOf(centre, other) >= peers_at)) {
        place_of[(size_t)other] = place_count;
        free_cell[(size_t)other] = 0;
      }
    }
    ++place_count;
  }
  constexpr int kRounds = 6;
  for (int round = 0; round < kRounds && place_count > 0; ++round) {
    const std::vector<int> before = place_of;
    UsualCells usual = usualCellsOf(cells, place_of, place_count);
    // The later of two places with like usual cells joins the earlier.
    std::vector<int> joined((size_t)place_count);
    std::iota(joined.begin(), joined.end(), 0);
    for (int later = 1; later < place_count; ++later) {
      for (int earlier = 0; earlier < later; ++earlier) {
        if (joined[(size_t)earlier] != earlier) continue;
        if (dotOf(usual.of(earlier), usual.of(later), usual.width) >=
            (float)tuning.same_place_likeness) {
          joined[(size_t)later] = earlier;
          break;
        }
      }
    }
    for (int& place : place_of) {
      if (place >= 0) place = joined[(size_t)place];
    }
    place_count = renumberPlaces(place_of, 1);
    usual = usualCellsOf(cells, place_of, place_count);
    // Each cell's nearest place, and how alike cells ever are to theirs.
    std::vector<int> nearest((size_t)count, -1);
    std::vector<float> likeness((size_t)count, 0.0f);
    std::vector<float> every;
    for (int cell = 0; cell < count; ++cell) {
      if (!cells.has_hits[(size_t)cell]) continue;
      for (int place = 0; place < place_count; ++place) {
        const float to_place =
            dotOf(cells.fingerprintOf(cell), usual.of(place), usual.width);
        if (nearest[(size_t)cell] < 0 || to_place > likeness[(size_t)cell]) {
          nearest[(size_t)cell] = place;
          likeness[(size_t)cell] = to_place;
        }
      }
      every.push_back(likeness[(size_t)cell]);
    }
    const float member_at = (float)tuning.alike *
                            percentileOf(every, tuning.best_likeness_percentile);
    for (int cell = 0; cell < count; ++cell) {
      place_of[(size_t)cell] =
          nearest[(size_t)cell] >= 0 && likeness[(size_t)cell] >= member_at
              ? nearest[(size_t)cell]
              : -1;
    }
    place_count = renumberPlaces(place_of, tuning.minimum_place_cells);
    place_count = splitPlaces(cells, tuning, place_of, place_count);
    if (place_of == before) break;
  }
  return place_count;
}

/** Joins the places into grooves by what follows what, most played
 * first: two places on one sound by the smaller one's successions, two
 * on different sounds (Tuning::other_sound_turn) by each one's. Answers
 * each place's groove. */
std::vector<int> formGrooves(Measurement& measurement, const Cells& cells,
                             const std::vector<int>& place_of,
                             int place_count, const Tuning& tuning) {
  const int count = measurement.cell_count;
  std::vector<int> sizes((size_t)place_count, 0);
  // Where each place's cells stand between the take's two sounds, per
  // band: the mean of their turns.
  std::vector<double> stands((size_t)place_count * kBandCount, 0.0);
  for (int cell = 0; cell < count; ++cell) {
    const int place = place_of[(size_t)cell];
    if (place < 0) continue;
    for (int band = 0; band < kBandCount; ++band) {
      stands[(size_t)place * kBandCount + (size_t)band] +=
          cells.turned[band][(size_t)cell];
    }
  }
  const auto onOtherSounds = [&stands, &sizes, &tuning](int a, int b) {
    for (int band = 0; band < kBandCount; ++band) {
      const double apart =
          stands[(size_t)a * kBandCount + (size_t)band] / (double)sizes[(size_t)a] -
          stands[(size_t)b * kBandCount + (size_t)band] / (double)sizes[(size_t)b];
      if (std::abs(apart) >= tuning.other_sound_turn) return true;
    }
    return false;
  };
  // A place's successions: its cells followed by a cell of any place,
  // and its cells following one.
  std::vector<int> successions((size_t)place_count, 0);
  std::vector<int> follows((size_t)place_count * (size_t)place_count, 0);
  for (int cell = 0; cell < count; ++cell) {
    const int place = place_of[(size_t)cell];
    if (place < 0) continue;
    ++sizes[(size_t)place];
    const int next = cell + 1 < count ? place_of[(size_t)cell + 1] : -1;
    if (next < 0) continue;
    ++successions[(size_t)place];
    ++successions[(size_t)next];
    if (next != place) {
      ++follows[(size_t)place * (size_t)place_count + (size_t)next];
    }
  }
  std::vector<int> root((size_t)place_count);
  std::iota(root.begin(), root.end(), 0);
  const auto rootOf = [&root](int place) {
    while (root[(size_t)place] != place) place = root[(size_t)place];
    return place;
  };
  for (int a = 0; a < place_count; ++a) {
    for (int b = a + 1; b < place_count; ++b) {
      const int between = follows[(size_t)a * (size_t)place_count + (size_t)b] +
                          follows[(size_t)b * (size_t)place_count + (size_t)a];
      const int smaller = sizes[(size_t)a] <= sizes[(size_t)b] ? a : b;
      const int larger = smaller == a ? b : a;
      const int most = onOtherSounds(a, b)
                           ? std::max(successions[(size_t)smaller],
                                      successions[(size_t)larger])
                           : successions[(size_t)smaller];
      const double needed = tuning.succession_share * (double)most;
      if (between > 0 && (double)between >= needed) {
        const int root_a = rootOf(a);
        const int root_b = rootOf(b);
        if (root_a != root_b) {
          root[(size_t)std::max(root_a, root_b)] = std::min(root_a, root_b);
        }
      }
    }
  }
  struct Gathered {
    int root;
    int cell_count;
    int first_cell;
  };
  std::vector<Gathered> gathered;
  for (int cell = 0; cell < count; ++cell) {
    const int place = place_of[(size_t)cell];
    if (place < 0) continue;
    const int place_root = rootOf(place);
    auto found = std::find_if(
        gathered.begin(), gathered.end(),
        [place_root](const Gathered& one) { return one.root == place_root; });
    if (found == gathered.end()) {
      gathered.push_back({place_root, 1, cell});
    } else {
      ++found->cell_count;
    }
  }
  std::sort(gathered.begin(), gathered.end(),
            [](const Gathered& a, const Gathered& b) {
              return a.cell_count != b.cell_count
                         ? a.cell_count > b.cell_count
                         : a.first_cell < b.first_cell;
            });
  std::vector<int> groove_of_place((size_t)place_count, -1);
  measurement.grooves.clear();
  for (size_t index = 0; index < gathered.size(); ++index) {
    Groove groove;
    groove.cell_count = gathered[index].cell_count;
    groove.first_cell = gathered[index].first_cell;
    measurement.grooves.push_back(groove);
    for (int place = 0; place < place_count; ++place) {
      if (rootOf(place) == gathered[index].root) {
        groove_of_place[(size_t)place] = (int)index;
      }
    }
  }
  return groove_of_place;
}

// --- Tight: the usual places, lean and scatter --------------------------

/** One hit laid on a usual place. */
struct Laid {
  int usual = 0;           // index into the place's usual places
  double deviation = 0.0;  // ms, + is behind
  double hit_weight = 0.0;
};

/** The one shift, within the lean's reach, that best lays a cell's hits
 * on the usual places: the shift under which the most usual weight has a
 * hit of its band beside it — within the usual places' spacing, counting
 * for less the farther off. In whole milliseconds; of two shifts as
 * good, the smaller, then the earlier. */
double leanShiftOf(const Cells& cells, int cell,
                   const std::vector<UsualPlace>& usual, const Tuning& tuning) {
  const int reach = (int)std::floor(tuning.lean_search_ms);
  const double beside = tuning.usual_place_spacing_ms;
  // Only a shift that lays some hit on some usual place can be the best.
  std::vector<char> worth_trying((size_t)(2 * reach + 1), 0);
  worth_trying[(size_t)reach] = 1;
  for (const UsualPlace& place : usual) {
    const std::vector<double>& offsets = cells.offsets[place.band][(size_t)cell];
    auto hit = std::lower_bound(offsets.begin(), offsets.end(),
                                place.offset_ms - (double)reach);
    for (; hit != offsets.end() && *hit <= place.offset_ms + (double)reach;
         ++hit) {
      const int shift = (int)std::lround(*hit - place.offset_ms);
      if (std::abs(shift) <= reach) worth_trying[(size_t)(shift + reach)] = 1;
    }
  }
  const auto scoreAt = [&](int shift) {
    double score = 0.0;
    for (const UsualPlace& place : usual) {
      const std::vector<double>& offsets =
          cells.offsets[place.band][(size_t)cell];
      const double at = place.offset_ms + (double)shift;
      const auto after = std::lower_bound(offsets.begin(), offsets.end(), at);
      double off = beside;
      if (after != offsets.end()) off = std::min(off, *after - at);
      if (after != offsets.begin()) off = std::min(off, at - *(after - 1));
      if (off < beside) score += place.weight * (1.0 - off / beside);
    }
    return score;
  };
  // A shift must lay more than this over a smaller one to be taken for it.
  constexpr double kClearlyMore = 1.0e-9;
  int best_shift = 0;
  double best_score = scoreAt(0);
  for (int distance = 1; distance <= reach; ++distance) {
    for (const int shift : {-distance, distance}) {
      if (!worth_trying[(size_t)(shift + reach)]) continue;
      const double score = scoreAt(shift);
      if (score > best_score + kClearlyMore) {
        best_score = score;
        best_shift = shift;
      }
    }
  }
  return (double)best_shift;
}

/** Lays one cell's hits on a place's usual places, the cell's lean taken
 * out first (leanShiftOf): nearest pairs first, each hit and each usual
 * place once, none farther than the lean's reach from where its place
 * stands with the lean on it — a hit 15 ms behind a cell that leans 30
 * is 15 out, not 45. */
std::vector<Laid> layHits(const Cells& cells, int cell,
                          const std::vector<UsualPlace>& usual,
                          const Tuning& tuning) {
  struct Pair {
    double distance;
    int usual;
    int hit;
    double deviation;
  };
  const double shift = leanShiftOf(cells, cell, usual, tuning);
  std::vector<Laid> laid;
  for (int band = 0; band < kBandCount; ++band) {
    const std::vector<double>& offsets = cells.offsets[band][(size_t)cell];
    const std::vector<double>& weights = cells.weights[band][(size_t)cell];
    std::vector<Pair> pairs;
    for (int index = 0; index < (int)usual.size(); ++index) {
      if (usual[(size_t)index].band != band) continue;
      const double at = usual[(size_t)index].offset_ms;
      const double leaned = at + shift;
      auto first = std::lower_bound(offsets.begin(), offsets.end(),
                                    leaned - tuning.lean_search_ms);
      for (auto hit = first;
           hit != offsets.end() && *hit <= leaned + tuning.lean_search_ms;
           ++hit) {
        pairs.push_back({std::abs(*hit - leaned), index,
                         (int)(hit - offsets.begin()), *hit - at});
      }
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
      if (a.distance != b.distance) return a.distance < b.distance;
      return a.usual != b.usual ? a.usual < b.usual : a.hit < b.hit;
    });
    std::vector<char> hit_laid(offsets.size(), 0);
    std::vector<char> usual_laid(usual.size(), 0);
    for (const Pair& pair : pairs) {
      if (hit_laid[(size_t)pair.hit] || usual_laid[(size_t)pair.usual]) continue;
      hit_laid[(size_t)pair.hit] = 1;
      usual_laid[(size_t)pair.usual] = 1;
      laid.push_back({pair.usual, pair.deviation, weights[(size_t)pair.hit]});
    }
  }
  std::sort(laid.begin(), laid.end(),
            [](const Laid& a, const Laid& b) { return a.usual < b.usual; });
  return laid;
}

/** The usual places of one place: per band, where at least a share of
 * its cells have a hit — the stretch holding the most weight first, then
 * the next outside its spacing. Each then settles on the middle of the
 * hits laid on it; one that fewer than the share of cells play once the
 * hits are laid, or that crowds a heavier one of its band, is let go. */
std::vector<UsualPlace> findUsualPlaces(const Cells& cells,
                                        const std::vector<int>& members,
                                        const Tuning& tuning) {
  std::vector<UsualPlace> usual;
  const int needed = std::max(
      2, (int)std::ceil(tuning.usual_place_share * (double)members.size()));
  const double stretch = 2.0 * tuning.usual_place_spacing_ms;
  /** One hit of one of the place's cells. */
  struct Played {
    double offset;
    double weight;
    int member;
  };
  for (int band = 0; band < kBandCount; ++band) {
    std::vector<Played> hits;
    for (int member = 0; member < (int)members.size(); ++member) {
      const int cell = members[(size_t)member];
      const std::vector<double>& offsets = cells.offsets[band][(size_t)cell];
      const std::vector<double>& weights = cells.weights[band][(size_t)cell];
      for (size_t index = 0; index < offsets.size(); ++index) {
        hits.push_back({offsets[index], weights[index], member});
      }
    }
    std::sort(hits.begin(), hits.end(), [](const Played& a, const Played& b) {
      return a.offset != b.offset ? a.offset < b.offset : a.member < b.member;
    });
    std::vector<char> taken(hits.size(), 0);
    std::vector<int> hits_of(members.size(), 0);
    while (true) {
      // Of the stretches that enough CELLS play in — two hits of one
      // cell are one cell — the one holding the most weight not yet
      // taken: a hit's faint echo beside it never pulls its place.
      double heaviest = 0.0;
      size_t heaviest_from = 0;
      size_t heaviest_to = 0;
      size_t to = 0;
      int cells_inside = 0;
      double weight = 0.0;
      std::fill(hits_of.begin(), hits_of.end(), 0);
      for (size_t from = 0; from < hits.size(); ++from) {
        while (to < hits.size() && hits[to].offset - hits[from].offset <= stretch) {
          if (!taken[to]) {
            if (hits_of[(size_t)hits[to].member]++ == 0) ++cells_inside;
            weight += hits[to].weight;
          }
          ++to;
        }
        if (!taken[from]) {
          if (cells_inside >= needed && weight > heaviest) {
            heaviest = weight;
            heaviest_from = from;
            heaviest_to = to;
          }
          if (--hits_of[(size_t)hits[from].member] == 0) --cells_inside;
          weight -= hits[from].weight;
        }
      }
      if (heaviest <= 0.0) break;
      std::vector<Weighted> held;
      double held_weight = 0.0;
      for (size_t index = heaviest_from; index < heaviest_to; ++index) {
        if (taken[index]) continue;
        held.push_back({hits[index].offset, hits[index].weight});
        held_weight += hits[index].weight;
      }
      UsualPlace place;
      place.band = band;
      place.offset_ms = weightedMedianOf(held);
      place.weight = held_weight / (double)held.size();
      usual.push_back(place);
      for (size_t index = 0; index < hits.size(); ++index) {
        if (std::abs(hits[index].offset - place.offset_ms) <=
            tuning.usual_place_spacing_ms) {
          taken[index] = 1;
        }
      }
    }
  }
  const auto inOrder = [](const UsualPlace& a, const UsualPlace& b) {
    return a.offset_ms != b.offset_ms ? a.offset_ms < b.offset_ms
                                      : a.band < b.band;
  };
  std::sort(usual.begin(), usual.end(), inOrder);
  /** Whether each usual place also moves to the middle of its hits. */
  enum class Settle { MOVE, WEIGH };
  const auto settle = [&](Settle how) {
    std::vector<std::vector<Weighted>> deviations(usual.size());
    std::vector<double> weight_sums(usual.size(), 0.0);
    for (const int cell : members) {
      for (const Laid& one : layHits(cells, cell, usual, tuning)) {
        deviations[(size_t)one.usual].push_back(
            {one.deviation, one.hit_weight});
        weight_sums[(size_t)one.usual] += one.hit_weight;
      }
    }
    for (size_t index = 0; index < usual.size(); ++index) {
      if (how == Settle::MOVE) {
        usual[index].offset_ms += weightedMedianOf(deviations[index]);
      }
      usual[index].share =
          (double)deviations[index].size() / (double)members.size();
      usual[index].weight = deviations[index].empty()
                                ? 0.0
                                : weight_sums[index] /
                                      (double)deviations[index].size();
    }
  };
  settle(Settle::MOVE);
  settle(Settle::WEIGH);
  std::sort(usual.begin(), usual.end(), inOrder);
  std::vector<UsualPlace> kept;
  for (const UsualPlace& place : usual) {
    if ((int)std::lround(place.share * (double)members.size()) < needed) {
      continue;
    }
    // Of two of one band inside the spacing, the one played harder stays.
    const auto heft = [](const UsualPlace& one) { return one.share * one.weight; };
    bool crowded = false;
    for (UsualPlace& other : kept) {
      if (other.band != place.band ||
          std::abs(other.offset_ms - place.offset_ms) >=
              tuning.usual_place_spacing_ms) {
        continue;
      }
      if (heft(place) > heft(other)) other = place;
      crowded = true;
      break;
    }
    if (!crowded) kept.push_back(place);
  }
  if (kept.size() != usual.size()) {
    usual = std::move(kept);
    std::sort(usual.begin(), usual.end(), inOrder);
    settle(Settle::WEIGH);
  }
  return usual;
}

/** A cell's lean, scatter and seam leans against `usual`. Each laid hit
 * counts by its usual place's weight — a backbeat for more than a ghost
 * note; `laid_out` takes each one's (deviation, weight), and
 * `missed_weight` what the usual places left without a hit weigh — each
 * its weight by the share of cells that play it. */
void measureTightness(const Cells& cells, int cell,
                      const std::vector<UsualPlace>& usual,
                      const Tuning& tuning, Cell& out,
                      std::vector<Weighted>& laid_out, double& missed_weight) {
  laid_out.clear();
  missed_weight = 0.0;
  const std::vector<Laid> laid = layHits(cells, cell, usual, tuning);
  const double quantum_ms = millisecondsOf(cells.quantum, cells.sample_rate);
  const double span = std::min(tuning.seam_lean_span_ms, 0.5 * quantum_ms);
  std::vector<Weighted> head;
  std::vector<Weighted> tail;
  std::vector<char> was_laid(usual.size(), 0);
  double laid_weight = 0.0;
  for (const Laid& one : laid) {
    const UsualPlace& place = usual[(size_t)one.usual];
    was_laid[(size_t)one.usual] = 1;
    laid_out.push_back({one.deviation, place.weight});
    laid_weight += place.weight;
    if (place.offset_ms < span) head.push_back({one.deviation, place.weight});
    if (place.offset_ms >= quantum_ms - span) {
      tail.push_back({one.deviation, place.weight});
    }
  }
  out.matched_hits = (int)laid.size();
  for (size_t index = 0; index < usual.size(); ++index) {
    if (was_laid[index]) continue;
    ++out.missed_places;
    missed_weight += usual[index].share * usual[index].weight;
  }
  if (laid.size() < 2 || laid_weight <= 0.0) {
    out.scatter_ms = tuning.unmeasured_scatter_ms;
    return;
  }
  out.lean_ms = weightedMedianOf(laid_out);
  out.head_lean_ms = head.size() >= 2 ? weightedMedianOf(head) : out.lean_ms;
  out.tail_lean_ms = tail.size() >= 2 ? weightedMedianOf(tail) : out.lean_ms;
  // The scatter is a root mean square, so one hit far out counts for
  // more than several a little out. A usual place with no hit in reach
  // counts as a hit at the reach's edge, by the share of cells that
  // play it.
  double squares = 0.0;
  for (const Weighted& one : laid_out) {
    squares += one.second * (one.first - out.lean_ms) * (one.first - out.lean_ms);
  }
  squares += missed_weight * tuning.lean_search_ms * tuning.lean_search_ms;
  out.scatter_ms = std::sqrt(squares / (laid_weight + missed_weight));
}

void measureCells(Measurement& measurement, const Cells& cells,
                  const std::vector<int>& place_of,
                  const std::vector<int>& groove_of_place, int place_count,
                  const Tuning& tuning) {
  const int count = cells.count;
  const UsualCells usual = usualCellsOf(cells, place_of, place_count);
  measurement.places.assign((size_t)place_count, {});
  std::vector<std::vector<int>> members((size_t)place_count);
  for (int cell = 0; cell < count; ++cell) {
    if (place_of[(size_t)cell] >= 0) {
      members[(size_t)place_of[(size_t)cell]].push_back(cell);
    }
  }
  for (int place = 0; place < place_count; ++place) {
    Place& out = measurement.places[(size_t)place];
    out.groove = groove_of_place[(size_t)place];
    out.cell_count = (int)members[(size_t)place].size();
    out.usual = findUsualPlaces(cells, members[(size_t)place], tuning);
    std::vector<double> levels;
    for (const int cell : members[(size_t)place]) {
      levels.push_back(cells.level_db[(size_t)cell]);
    }
    out.level_db = medianOf(levels);
  }
  measurement.place_likeness.assign((size_t)count * (size_t)place_count, 0.0f);
  for (int cell = 0; cell < count; ++cell) {
    if (!cells.has_hits[(size_t)cell]) continue;
    for (int place = 0; place < place_count; ++place) {
      measurement.place_likeness[(size_t)cell * (size_t)place_count +
                                 (size_t)place] =
          dotOf(cells.fingerprintOf(cell), usual.of(place), usual.width);
    }
  }
  measurement.cells.assign((size_t)count, {});
  std::vector<std::vector<Weighted>> laid((size_t)count);
  std::vector<double> missed_weight((size_t)count, 0.0);
  for (int cell = 0; cell < count; ++cell) {
    Cell& out = measurement.cells[(size_t)cell];
    for (int band = 0; band < kBandCount; ++band) {
      out.hit_count += (int)cells.offsets[band][(size_t)cell].size();
      out.ring_db[band] = cells.ring_db[band][(size_t)cell];
      out.sound[band] = cells.stands[band][(size_t)cell];
    }
    out.odd = place_of[(size_t)cell] < 0;
    out.place = place_of[(size_t)cell];
    if (out.odd && cells.has_hits[(size_t)cell]) {
      // An odd cell is measured against the place it is nearest to.
      float best = -1.0f;
      for (int place = 0; place < place_count; ++place) {
        const float likeness =
            dotOf(cells.fingerprintOf(cell), usual.of(place), usual.width);
        if (likeness > best) {
          best = likeness;
          out.place = place;
        }
      }
    }
    out.groove = out.odd || out.place < 0
                     ? -1
                     : groove_of_place[(size_t)out.place];
    if (out.place < 0) {
      out.scatter_ms = tuning.unmeasured_scatter_ms;
      continue;
    }
    out.likeness =
        dotOf(cells.fingerprintOf(cell), usual.of(out.place), usual.width);
    out.level_db = cells.level_db[(size_t)cell] -
                   measurement.places[(size_t)out.place].level_db;
    measureTightness(cells, cell, measurement.places[(size_t)out.place].usual,
                     tuning, out, laid[(size_t)cell],
                     missed_weight[(size_t)cell]);
  }
  // What follows what, over the whole take: how often a cell of one
  // place is followed by a cell of another, and which of those happen
  // often enough to be the playing's own.
  {
    const size_t places = (size_t)place_count;
    std::vector<int> followed(places * places, 0);
    std::vector<int> followers(places, 0);
    std::vector<int> forerunners(places, 0);
    for (int cell = 0; cell + 1 < count; ++cell) {
      const int place = place_of[(size_t)cell];
      const int next = place_of[(size_t)cell + 1];
      if (place < 0 || next < 0) continue;
      ++followed[(size_t)place * places + (size_t)next];
      ++followers[(size_t)place];
      ++forerunners[(size_t)next];
    }
    measurement.usually_follows.assign(places * places, 0);
    measurement.usually_precedes.assign(places * places, 0);
    for (size_t a = 0; a < places; ++a) {
      for (size_t b = 0; b < places; ++b) {
        const int times = followed[a * places + b];
        if (times == 0) continue;
        measurement.usually_follows[a * places + b] =
            (double)times >= tuning.succession_share * (double)followers[a];
        measurement.usually_precedes[b * places + a] =
            (double)times >= tuning.succession_share * (double)forerunners[b];
      }
    }
  }
  // How alike cells ever are to their place; each cell's shortfall.
  {
    std::vector<double> every;
    for (const Cell& cell : measurement.cells) {
      if (!cell.odd) every.push_back(cell.likeness);
    }
    measurement.best_to_place =
        percentileOf(every, tuning.best_likeness_percentile);
    for (Cell& cell : measurement.cells) {
      cell.unlikeness =
          measurement.best_to_place > 0.0
              ? std::clamp(1.0 - cell.likeness / measurement.best_to_place,
                           0.0, 1.0)
              : 1.0;
    }
  }
  // Each groove's middle lean, and its downbeat against the Q line.
  for (size_t index = 0; index < measurement.grooves.size(); ++index) {
    Groove& groove = measurement.grooves[index];
    std::vector<double> leans;
    for (const Cell& cell : measurement.cells) {
      if (cell.groove == (int)index && cell.matched_hits >= 2) {
        leans.push_back(cell.lean_ms);
      }
    }
    groove.middle_lean_ms = medianOf(leans);
    double weighted = 0.0;
    int weight = 0;
    for (const Place& place : measurement.places) {
      if (place.groove != (int)index) continue;
      const UsualPlace* downbeat = nullptr;
      for (const UsualPlace& usual_place : place.usual) {
        if (std::abs(usual_place.offset_ms) > tuning.lean_search_ms) continue;
        if (downbeat == nullptr || usual_place.share > downbeat->share ||
            (usual_place.share == downbeat->share &&
             std::abs(usual_place.offset_ms) < std::abs(downbeat->offset_ms))) {
          downbeat = &usual_place;
        }
      }
      if (downbeat == nullptr) continue;
      weighted += downbeat->offset_ms * (double)place.cell_count;
      weight += place.cell_count;
    }
    groove.has_downbeat = weight > 0;
    groove.line_lean_ms = weight > 0 ? weighted / (double)weight : 0.0;
  }
  for (int cell = 0; cell < count; ++cell) {
    Cell& out = measurement.cells[(size_t)cell];
    const int groove = out.place >= 0
                           ? measurement.places[(size_t)out.place].groove
                           : -1;
    const double middle =
        groove >= 0 ? measurement.grooves[(size_t)groove].middle_lean_ms : 0.0;
    // A cell too thin to measure is taken to sit on its groove's middle.
    if (out.matched_hits < 2) {
      out.lean_ms = middle;
      out.head_lean_ms = middle;
      out.tail_lean_ms = middle;
    }
    for (const Weighted& one : laid[(size_t)cell]) {
      out.spread_sum_ms += one.second * std::abs(one.first - middle);
      out.spread_weight += one.second;
    }
    out.spread_sum_ms += missed_weight[(size_t)cell] * tuning.lean_search_ms;
    out.spread_weight += missed_weight[(size_t)cell];
    out.cost = tuning.lean_weight * std::abs(out.lean_ms - middle) +
               tuning.scatter_weight * out.scatter_ms +
               tuning.level_weight * std::abs(out.level_db) +
               tuning.unlikeness_weight * out.unlikeness;
  }
}

// --- The seams ----------------------------------------------------------

size_t lineIndex(const Measurement& measurement, int line, int lead) {
  return (size_t)line * (size_t)measurement.lead_count + (size_t)lead;
}

/** What every cut a seam could take holds: per Q line and lead. */
void readLines(Measurement& measurement, const Reading& reading,
               const Tuning& tuning) {
  const int lines = measurement.cell_count + 1;
  measurement.lead_count = (int)std::floor(tuning.lead_longest_ms) + 1;
  const size_t cuts = (size_t)lines * (size_t)measurement.lead_count;
  measurement.line_sliced.assign(cuts, 0.0f);
  measurement.line_ringing_db.assign(cuts * kBandCount, 0.0f);
  measurement.line_quiet.assign(cuts, 0.0f);
  const int64_t attack = samplesOf(tuning.attack_ms, measurement.sample_rate);
  const int64_t fade = samplesOf(tuning.fade_ms, measurement.sample_rate);
  const int64_t ringing_frames = std::max<int64_t>(
      1, (int64_t)std::lround(tuning.ringing_window_ms * kFramesPerSecond /
                              1000.0));
  for (int line = 0; line < lines; ++line) {
    for (int lead = 0; lead < measurement.lead_count; ++lead) {
      const size_t at = lineIndex(measurement, line, lead);
      const int64_t cut = (int64_t)line * measurement.quantum -
                          samplesOf((double)lead, measurement.sample_rate);
      if (cut < 0) {
        measurement.line_sliced[at] = kNoSuchCut;
        continue;
      }
      // A hit that starts just before the cut, or inside the fade after
      // it, is sliced.
      auto hit = std::lower_bound(
          measurement.hits.begin(), measurement.hits.end(), cut - attack + 1,
          [](const Hit& one, int64_t position) { return one.position < position; });
      float sliced = 0.0f;
      for (; hit != measurement.hits.end() && hit->position < cut + fade; ++hit) {
        sliced = std::max(sliced, (float)hit->weight);
      }
      measurement.line_sliced[at] = sliced;
      const int64_t frame = reading.frameOf(cut);
      float quiet = 0.0f;
      for (int band = 0; band < kBandCount; ++band) {
        float ringing = 0.0f;
        if (!reading.empty[band]) {
          const double floor_level =
              reading.loud[band] * powerOf(tuning.ringing_floor_db);
          const double level =
              reading.meanEnergy(band, frame - ringing_frames, frame);
          ringing = (float)(10.0 * std::log10(std::max(level, floor_level) /
                                              reading.loud[band]));
          if (reading.frame_count > 0) {
            quiet += reading.level[band][(size_t)std::min(
                frame, reading.frame_count - 1)];
          }
        }
        measurement.line_ringing_db[at * kBandCount + (size_t)band] = ringing;
      }
      measurement.line_quiet[at] = quiet;
    }
  }
}

void readJumps(Measurement& measurement) {
  const int count = measurement.cell_count;
  measurement.jump_cost.assign((size_t)count * (size_t)count, 0.0f);
  for (int from = 0; from < count; ++from) {
    for (int to = 0; to < count; ++to) {
      if (to == from + 1) continue;  // the next cell is no seam
      measurement.jump_cost[(size_t)from * (size_t)count + (size_t)to] =
          (float)judgeSeam(measurement, from, to).cost;
    }
  }
}

/** `value` when it is a number no less than `least`, else `least`. */
double atLeast(double value, double least) {
  return value >= least ? value : least;
}

/** The starting values with those a measurement cannot be made with, or
 * that would turn a cost into a reward, brought into range. */
Tuning inRange(Tuning tuning) {
  constexpr double kLeast = 1.0;
  // Lengths and rates a table or a filter is built from.
  for (double* length :
       {&tuning.low_band_bottom_hz, &tuning.low_band_top_hz,
        &tuning.mid_band_bottom_hz, &tuning.mid_band_top_hz,
        &tuning.high_band_bottom_hz, &tuning.level_window_ms[kLowBand],
        &tuning.level_window_ms[kMidBand], &tuning.level_window_ms[kHighBand],
        &tuning.hit_spacing_ms, &tuning.blur_ms, &tuning.fingerprint_step_ms,
        &tuning.lean_search_ms, &tuning.usual_place_spacing_ms,
        &tuning.ringing_window_ms, &tuning.ring_stroke_ms,
        &tuning.ring_window_ms}) {
    *length = atLeast(*length, kLeast);
  }
  // A ring's floor is at or under the stroke it is measured from.
  tuning.ring_floor_db = -atLeast(-tuning.ring_floor_db, 0.0);
  // A toll or a weight under nothing would pay a pick for what it should
  // cost; a threshold under nothing is met by everything.
  for (double* amount :
       {&tuning.hit_hold_release_db_per_second[kLowBand],
        &tuning.hit_hold_release_db_per_second[kMidBand],
        &tuning.hit_hold_release_db_per_second[kHighBand],
        &tuning.hit_minimum_rise, &tuning.pattern_tolerance,
        &tuning.ring_same_db, &tuning.ring_apart_db,
        &tuning.groove_over_chance,
        &tuning.seam_lean_span_ms,
        &tuning.unmeasured_scatter_ms, &tuning.lean_weight,
        &tuning.scatter_weight, &tuning.level_weight,
        &tuning.unlikeness_weight, &tuning.fade_ms, &tuning.attack_ms,
        &tuning.ringing_step_db, &tuning.lean_step_ms, &tuning.sliced_hit_cost,
        &tuning.ringing_weight, &tuning.lean_step_weight, &tuning.quiet_weight,
        &tuning.jump_unlikeness_weight, &tuning.splice_toll,
        &tuning.company_toll, &tuning.clean_spread_ms,
        &tuning.loop_shortest_seconds, &tuning.loop_longest_seconds}) {
    *amount = atLeast(*amount, 0.0);
  }
  // Shares and percentiles.
  for (double* share :
       {&tuning.loud_percentile, &tuning.attack_start_share,
        &tuning.strong_hit_percentile, &tuning.best_likeness_percentile,
        &tuning.alike, &tuning.same_place_likeness, &tuning.succession_share,
        &tuning.other_sound_turn, &tuning.ring_between_share,
        &tuning.usual_place_share}) {
    *share = std::min(atLeast(*share, 0.0), 1.0);
  }
  tuning.minimum_place_cells = std::max(tuning.minimum_place_cells, 1);
  // The leads are a table per millisecond.
  tuning.lead_longest_ms = std::min(atLeast(tuning.lead_longest_ms, 0.0), 250.0);
  return tuning;
}

}  // namespace

Seam judgeSeam(const Measurement& measurement, int from, int to) {
  const Tuning& tuning = measurement.tuning;
  const int count = measurement.cell_count;
  Seam seam;
  seam.from_cell = from;
  seam.to_cell = to;
  seam.wrap = to <= from;
  // How far the jump lands from the playing's own successions: the
  // landing against the places that usually follow the place left, and
  // the cell left against the places that usually come before the
  // landing's — each by how much less alike the cell is to the nearest
  // of those places than to its own; nothing when its own is one of
  // them. What usually follows is read over the whole take: the cells
  // this jump skips have no say — they are what a splice leaves out.
  const size_t places = measurement.places.size();
  const int from_place = measurement.cells[(size_t)from].place;
  const int to_place = measurement.cells[(size_t)to].place;
  const bool placed =
      from_place >= 0 && to_place >= 0 && measurement.best_to_place > 0.0 &&
      measurement.usually_follows.size() == places * places &&
      measurement.usually_precedes.size() == places * places &&
      measurement.place_likeness.size() == (size_t)count * places;
  // How much less alike `cell` is to the nearest place `usual` marks in
  // the row of `beside` than to its own (0 when the row marks none).
  const auto shortOf = [&](int cell, const std::vector<char>& usual,
                           int beside) {
    double least = kNever;
    for (size_t place = 0; place < places; ++place) {
      if (!usual[(size_t)beside * places + place]) continue;
      const double from_place_short = std::clamp(
          1.0 - (double)measurement.placeLikenessOf(cell, (int)place) /
                    measurement.best_to_place,
          0.0, 1.0);
      least = std::min(
          least, std::max(0.0, from_place_short -
                                   measurement.cells[(size_t)cell].unlikeness));
    }
    return least == kNever ? 0.0 : least;
  };
  if (placed) {
    seam.unlikeness =
        0.5 * (shortOf(to, measurement.usually_follows, from_place) +
               shortOf(from, measurement.usually_precedes, to_place));
  }
  seam.lean_step_ms =
      std::abs(measurement.cells[(size_t)from].tail_lean_ms -
               measurement.cells[(size_t)to].head_lean_ms);
  seam.in_company = measurement.company_cells <= 1 ||
                    (to - (from + 1)) % measurement.company_cells == 0;
  // The cut: the same lead before both lines.
  const int out_line = from + 1;
  const int in_line = to;
  const auto stepAt = [&](size_t out_at, size_t in_at, int band) {
    return std::abs(
        (double)measurement.line_ringing_db[out_at * kBandCount + (size_t)band] -
        (double)measurement.line_ringing_db[in_at * kBandCount + (size_t)band]);
  };
  double least = kNever;
  int chosen = 0;
  for (int lead = 0; lead < measurement.lead_count; ++lead) {
    const size_t out_at = lineIndex(measurement, out_line, lead);
    const size_t in_at = lineIndex(measurement, in_line, lead);
    const double sliced = (double)measurement.line_sliced[out_at] +
                          (double)measurement.line_sliced[in_at];
    double step = 0.0;
    for (int band = 0; band < kBandCount; ++band) {
      step = std::max(step, stepAt(out_at, in_at, band));
    }
    const double cost =
        tuning.sliced_hit_cost * sliced +
        tuning.ringing_weight * std::max(0.0, step - tuning.ringing_step_db) +
        tuning.quiet_weight * ((double)measurement.line_quiet[out_at] +
                               (double)measurement.line_quiet[in_at]);
    if (cost < least) {
      least = cost;
      chosen = lead;
    }
  }
  const size_t out_at = lineIndex(measurement, out_line, chosen);
  const size_t in_at = lineIndex(measurement, in_line, chosen);
  seam.lead_ms = (double)chosen;
  seam.lead = samplesOf((double)chosen, measurement.sample_rate);
  seam.sliced = std::max((double)measurement.line_sliced[out_at],
                         (double)measurement.line_sliced[in_at]);
  for (int band = 0; band < kBandCount; ++band) {
    const double step = stepAt(out_at, in_at, band);
    if (step > seam.ringing_step_db) {
      seam.ringing_step_db = step;
      seam.ringing_band = band;
    }
  }
  seam.cost =
      least + tuning.jump_unlikeness_weight * seam.unlikeness +
      tuning.lean_step_weight *
          std::max(0.0, seam.lean_step_ms - tuning.lean_step_ms) +
      (seam.in_company ? 0.0 : tuning.company_toll);
  return seam;
}

Measurement measure(const Take& take, const Tuning& given, StageTimes* times) {
  StageClock clock;
  StageTimes unused;
  StageTimes& stage = times != nullptr ? *times : unused;
  Measurement measurement;
  measurement.tuning = inRange(given);
  const Tuning& tuning = measurement.tuning;
  measurement.sample_rate = take.sample_rate;
  measurement.quantum = take.quantum;
  measurement.sample_count = take.sample_count;
  measurement.company_cells = std::max(1, take.company_cells);
  // A Q shorter than the reach of a lean on both sides holds no cell.
  if (take.samples == nullptr || take.sample_count <= 0 ||
      !std::isfinite(take.sample_rate) || take.sample_rate <= 0.0 ||
      millisecondsOf(take.quantum, std::max(1.0, take.sample_rate)) <
          4.0 * tuning.lean_search_ms) {
    measurement.refusal = Refusal::NO_QUANTUM;
    return measurement;
  }
  if (take.sample_count % take.quantum != 0) {
    measurement.refusal = Refusal::OFF_THE_GRID;
    return measurement;
  }
  if (take.sample_count / take.quantum > kMaxCells) {
    measurement.cell_count = (int)std::min<int64_t>(
        take.sample_count / take.quantum, std::numeric_limits<int>::max());
    measurement.refusal = Refusal::TOO_MANY_CELLS;
    return measurement;
  }
  Reading reading = readBands(take, tuning);
  stage.bands_ms = clock.lap();
  if (!readLevels(reading, tuning)) {
    measurement.refusal = Refusal::NO_HITS;
    return measurement;
  }
  std::vector<Hit> band_hits[kBandCount];
  for (int band = 0; band < kBandCount; ++band) {
    if (!reading.empty[band]) band_hits[band] = findHits(reading, band, tuning);
    measurement.hits.insert(measurement.hits.end(), band_hits[band].begin(),
                            band_hits[band].end());
  }
  stage.hits_ms = clock.lap();
  if (measurement.hits.empty()) {
    measurement.refusal = Refusal::NO_HITS;
    return measurement;
  }
  std::sort(measurement.hits.begin(), measurement.hits.end(),
            [](const Hit& a, const Hit& b) {
              return a.position != b.position ? a.position < b.position
                                              : a.band < b.band;
            });
  measurement.cell_count = (int)(take.sample_count / take.quantum);
  Cells cells = readCells(take, reading, band_hits, tuning);
  const int count = measurement.cell_count;
  std::vector<int> place_of;
  int place_count = 0;
  // The places are formed by the strokes alone first. Where the cells
  // that stand in one hold two sounds in some band, every cell is turned
  // to its sound and the places are formed once more; a take on one
  // sound is done at the first.
  constexpr int kPasses = 2;
  static_assert(kPasses == 2,
                "turnBySound turns cells readCells left unturned: once");
  stage.pairs_ms = stage.cells_ms = stage.places_ms = 0.0;
  for (int pass = 0; pass < kPasses; ++pass) {
    StageClock pairs_clock;
    measurement.likeness.assign((size_t)count * (size_t)count, 0.0f);
    for (int a = 0; a < count; ++a) {
      for (int b = a; b < count; ++b) {
        const float likeness =
            cells.has_hits[(size_t)a] && cells.has_hits[(size_t)b]
                ? dotOf(cells.fingerprintOf(a), cells.fingerprintOf(b),
                        cells.width)
                : 0.0f;
        measurement.likeness[(size_t)a * (size_t)count + (size_t)b] = likeness;
        measurement.likeness[(size_t)b * (size_t)count + (size_t)a] = likeness;
      }
    }
    stage.pairs_ms += pairs_clock.lap();
    findPattern(measurement, cells, tuning);
    std::vector<float> between;
    for (int cell = 0; cell + measurement.pattern < count; ++cell) {
      if (cells.has_hits[(size_t)cell] &&
          cells.has_hits[(size_t)(cell + measurement.pattern)]) {
        between.push_back(
            measurement.likenessOf(cell, cell + measurement.pattern));
      }
    }
    measurement.best_between_cells =
        (double)percentileOf(between, tuning.best_likeness_percentile);
    stage.cells_ms += clock.lap();
    // A take whose cells are no more alike than chance has them holds no
    // groove, however its cells might be gathered.
    const bool over_chance =
        measurement.pattern_mean_likeness >=
        tuning.groove_over_chance * measurement.chance_likeness;
    place_of.assign((size_t)count, -1);
    place_count =
        over_chance ? formPlaces(measurement, cells, tuning, place_of) : 0;
    stage.places_ms += clock.lap();
    if (place_count == 0) {
      measurement.refusal = Refusal::NO_GROOVE;
      return measurement;
    }
    if (pass + 1 == kPasses) break;
    // The sounds are published as soon as they are read: a take refused
    // at the second forming says which two parted it.
    const bool turned = turnBySound(cells, place_of, tuning);
    for (int band = 0; band < kBandCount; ++band) {
      measurement.sounds[band] = cells.sounds[band];
    }
    if (!turned) break;
  }
  const std::vector<int> groove_of_place =
      formGrooves(measurement, cells, place_of, place_count, tuning);
  stage.places_ms += clock.lap();
  measureCells(measurement, cells, place_of, groove_of_place, place_count,
               tuning);
  stage.tightness_ms = clock.lap();
  readLines(measurement, reading, tuning);
  StageClock jumps_clock;
  readJumps(measurement);
  stage.pairs_ms += jumps_clock.lap();
  stage.seams_ms = clock.lap();
  return measurement;
}

}  // namespace celestrian::dsp::pocket
