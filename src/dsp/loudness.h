#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "effects.h"

namespace celestrian::dsp {

/**
 * LOUDNESS: the parts Finish (finish.h, live) and the report
 * (docs/mastering.md §2, offline) measure with, so both hear a signal
 * the same way —
 *   - the K-weighting pair of ITU-R BS.1770;
 *   - ToneBands, the five broad bands, THE REFERENCE they are judged
 *     against, and the one reading of a balance both use;
 *   - LoudnessMeter, the OFFLINE analyser: the standard exactly
 *     (integrated loudness, true peak, loudness range), not Finish's
 *     running approximation.
 */

/** The K-weighting pair of BS.1770 at any rate (the analog prototypes,
 * bilinear-transformed): a +4 dB shelf near 1.7 kHz, then a high-pass
 * near 38 Hz. Sets coefficients; state is left alone. */
void setKWeighting(std::array<Biquad, 2>& k, double sample_rate);

/** BS.1770 loudness of a K-weighted mean square summed over channels;
 * `kSilenceLufs` for none. */
inline constexpr float kSilenceLufs = -120.0f;
float msToLufs(double mean_square);
double lufsToMs(float lufs);

/** The lowest and the highest a band reads, dB (ToneBands::Balance). */
struct BandRange {
  float low, high;
};

/**
 * THE FIVE BROAD BANDS — sub, low, mid, presence, air — split from a
 * mono signal by a tree of four 24 dB/octave crossovers (Linkwitz-
 * Riley: steep enough that a pushed low end is read as low end and not
 * as mids) — and THE REFERENCE they are judged against (mastering.md
 * §2a, ruled 2026-11-19: Random Access Memories is the gold standard
 * for all Celestrian music).
 *
 * ONE READING, TWO USERS (mastering.md Q-M24). `balanceOf` reads a
 * piece's tonal shape against the reference's median song, and
 * `outsideDb` says how far a band lies outside the range the
 * reference's own songs span. The report WARNS about what lies outside
 * (master_report); Finish's Tone CORRECTS what lies outside (finish.h).
 * Inside the range neither says nor does anything: no song of the
 * reference is warned about, and none is re-equalized.
 *
 * split(), balanceOf() and outsideDb() are audio-thread safe.
 */
class ToneBands {
 public:
  static constexpr int kCount = 5;

  /** THE REFERENCE'S SHAPE: where each band sits among the five on the
   * reference's median song, dB of its share of the power (a common
   * constant is of no account) — fitted so that each band's MEDIAN
   * reading over the album's 13 songs is 0 (the 24-bit / 88.2 kHz
   * release, read by LoudnessMeter, 2026-11-19). A piece with these
   * band levels reads 0 in every band. Sub, low, mid, presence, air. */
  static constexpr std::array<float, kCount> kReferenceShapeDb = {
      6.9f, 6.4f, 3.7f, -6.3f, -10.8f};

  /** THE REFERENCE'S RANGE: the lowest and the highest each band reads
   * over its 13 songs (Balance::db; measured 2026-11-19). Eight
   * different songs set these ten limits. Inside it a band is fine. */
  static constexpr std::array<BandRange, kCount> kReferenceRange = {{
      {-1.8f, 1.5f},  // sub: under 80 Hz
      {-7.4f, 1.5f},  // low: 80–300 Hz
      {-2.9f, 3.5f},  // mid: 300 Hz–2 kHz
      {-5.2f, 2.3f},  // presence: 2–7 kHz
      {-4.2f, 3.0f},  // air: over 7 kHz
  }};

  /** A band within this of the strongest (each set against the
   * reference) is THERE; three must be for a balance to be read. It
   * sits above what a lone tone leaves in the band next door through
   * the crossover's skirt (21 to 27 dB down), so a skirt is never
   * taken for a band. */
  static constexpr float kThereSpanDb = 18.0f;

  /**
   * A piece's tonal balance: its SHAPE against the reference's median
   * song, dB per band. No band is the yardstick: each band's share of
   * the power is set against where the reference has it
   * (`kReferenceShapeDb`), and the piece's overall offset is taken out
   * as the average of those figures WITH THE HIGHEST AND THE LOWEST
   * LEFT OUT. So one odd band reads as itself and moves no other: mids
   * scooped 6 dB read −6 there and 0 elsewhere, and a top that is
   * missing reads far down without lifting the rest. (A single-band
   * yardstick — the mids, until 2026-11-19 — read that scoop as nothing
   * in the mids and +6 in all four others. The share of the total
   * power, or loudness, as the yardstick is the bass by another name:
   * most of a mix's power sits under 300 Hz, so too much bass reads as
   * too little of everything else.)
   *
   * A band is THERE when it is within `kThereSpanDb` of the strongest;
   * the average is over the bands that are there, and `read` is false
   * when fewer than three are: that is no mix (a test tone, a rumble, a
   * kick on its own), nothing is said of its balance, and `db` is 0.
   */
  struct Balance {
    std::array<float, kCount> db{};
    std::array<bool, kCount> there{};
    bool read = false;
  };
  /** The balance of a piece whose bands hold `energy` (any one unit:
   * sums or means of the band samples' squares). */
  static Balance balanceOf(const std::array<double, kCount>& energy);

  /** How far a reading of `db` in band `b` lies OUTSIDE the reference's
   * range: positive over its highest song, negative under its lowest,
   * 0 inside. What the report states in a warning, and what Tone takes
   * off. */
  static float outsideDb(int b, float db);

  void prepare(double sample_rate);
  void reset();

  /** One sample in, the five band samples out. */
  inline std::array<float, kCount> split(float x) {
    // Each crossover takes its band off the bottom of what is left.
    std::array<float, kCount> band;
    float rest = x;
    for (size_t b = 0; b < cross_.size(); ++b) {
      Crossover& c = cross_[b];
      band[b] = c.low[1].processSample(c.low[0].processSample(rest));
      rest = c.high[1].processSample(c.high[0].processSample(rest));
    }
    band[kCount - 1] = rest;
    return band;
  }

  static const char* name(int b);

 private:
  /** One 24 dB/octave crossover: two Butterworth sections a side. */
  struct Crossover {
    std::array<Biquad, 2> low, high;
  };
  std::array<Crossover, kCount - 1> cross_;
};

/** What the meter read of one piece of audio. Levels are dB; a level
 * that could not be read (too short, silent) is `kSilenceLufs`. */
struct LoudnessReading {
  double sample_rate = 0.0;
  int channels = 0;
  int64_t frames = 0;

  // BS.1770-4 / EBU R 128.
  float integrated = kSilenceLufs;     // LUFS, gated (−70 abs, −10 LU rel)
  float momentary_max = kSilenceLufs;  // LUFS, 400 ms
  float short_term_max = kSilenceLufs; // LUFS, 3 s
  float range = 0.0f;                  // LRA, LU (EBU Tech 3342)
  float true_peak = kSilenceLufs;      // dBTP, oversampled
  float sample_peak = kSilenceLufs;    // dBFS

  // Faults.
  float dc = 0.0f;         // the larger channel mean, linear
  int64_t clipped = 0;     // runs of 3+ samples at full scale
  double head_silence = 0.0, tail_silence = 0.0;  // seconds under −60 dBFS

  // How the same audio reads from ONE speaker: stereo − mono, LU ≥ 0.
  float mono_loss = 0.0f;

  // Tonal balance (ToneBands::Balance): the SHAPE of the piece against
  // the reference's median song, dB per band, read from the audio that
  // passes the loudness gates. `balance_read` is false when fewer than
  // three bands are there — no mix, and nothing is said of its balance.
  std::array<float, ToneBands::kCount> band_db{};
  bool balance_read = false;

  /** Seconds of audio. */
  double seconds() const {
    return sample_rate > 0.0 ? (double)frames / sample_rate : 0.0;
  }
  /** Peak-to-loudness ratio, dB: how far the peaks stand over the
   * loudness — the room punch lives in. 0 when unread. */
  float peakToLoudness() const {
    return integrated > kSilenceLufs && true_peak > kSilenceLufs
               ? true_peak - integrated
               : 0.0f;
  }
};

/**
 * THE OFFLINE METER. Feed it a whole piece in any block sizes, then
 * read(). Mono is one channel (`r` null), read as the pair it is heard
 * as. Message thread or a test: it allocates as the piece grows.
 */
class LoudnessMeter {
 public:
  explicit LoudnessMeter(double sample_rate);

  void process(const float* l, const float* r, int n);
  LoudnessReading read() const;

  /** The true-peak oversampling in use at this rate (4, 2 or 1). */
  int oversampling() const { return oversample_; }

 private:
  static constexpr int kPhaseTaps = 12;  // per phase, as BS.1770 Annex 2
  static constexpr int kPeakBlock = 16;  // the true-peak skip unit

  void finishHop();
  void truePeakBlock(int ch, const float* x, int n);

  double sr_;
  int hop_;  // 100 ms in samples
  bool stereo_seen_ = false;
  int64_t frames_ = 0;

  // K-weighted power, per 100 ms hop.
  std::array<std::array<Biquad, 2>, 2> k_;
  std::array<Biquad, 2> k_mid_;
  double hop_power_ = 0.0, hop_mid_power_ = 0.0;
  int hop_fill_ = 0;
  std::vector<double> hops_;      // mean K-weighted power (both channels)
  std::vector<double> mid_hops_;  // …of the mono fold, as a pair

  // Bands, per hop.
  Biquad band_hpf_;
  ToneBands bands_;
  std::array<double, ToneBands::kCount> hop_bands_{};
  std::vector<std::array<double, ToneBands::kCount>> band_hops_;

  // Peaks.
  int oversample_ = 4;
  std::vector<float> phases_;  // oversample_ × kPhaseTaps
  float phase_gain_ = 1.0f;    // the most a phase can lift a sample
  std::array<std::array<float, kPhaseTaps - 1 + kPeakBlock>, 2> peak_line_{};
  std::array<int, 2> peak_fill_{};
  float true_peak_ = 0.0f, sample_peak_ = 0.0f;

  // Faults.
  std::array<double, 2> dc_sum_{};
  std::array<int, 2> clip_run_{};
  int64_t clipped_ = 0;
  int64_t first_sound_ = -1, last_sound_ = -1;
};

}  // namespace celestrian::dsp
