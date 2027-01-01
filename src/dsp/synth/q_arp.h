#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "clock_context.h"
#include "synth_math.h"

namespace celestrian::dsp::synth {

/** Steps per Q, by the `arp_div` dial. */
inline constexpr std::array<int, 9> kArpDivisions = {2,  3,  4,  6, 8,
                                                     12, 16, 24, 32};
enum class ArpPattern { Up, Down, UpDown, Played, Chord, Turing, Count };

/** The arp's dials, as one block reads them. */
struct ArpSettings {
  int division = 8;  // steps per Q
  ArpPattern pattern = ArpPattern::Up;
  double gate = 0.65;    // 0.10 … 1.25 of a step
  double density = 1.0;  // 0.15 … 1
  double swing = 0.5;    // 0.50 … 0.70
  int rotate = 0;        // steps, 0 … division − 1
  int octaves = 1;       // 1 … 3
  double mutate = 0.0;   // 0 … 1
  int loop_qs = 1;       // Turing's phrase: 1, 2 or 4 Q
  uint64_t seed = 1;
  bool latch = false;
};

/** THE STEP GRID (docs/synth.md §6.1): integer arithmetic on the
 * island's clock, so step k + N is step k one Q later to the sample. */
struct ArpGrid {
  int64_t zero = 0;
  int64_t q = 1;
  int n = 8;
  double swing = 0.5;

  static int64_t floorDiv(int64_t a, int64_t b) {
    const int64_t d = a / b;
    return a % b != 0 && (a < 0) != (b < 0) ? d - 1 : d;
  }
  static int posMod(int64_t a, int b) {
    const int m = (int)(a % b);
    return m < 0 ? m + b : m;
  }
  /** The sample step `k` falls on. Swing delays the odd steps OF THE
   * BAR — counted within Q, so the downbeat never moves — and leaves a
   * division with an odd number of steps straight. */
  int64_t at(int64_t k) const {
    int64_t t = zero + floorDiv(k * q, n);
    if (n % 2 == 0 && posMod(k, n) % 2 == 1)
      t += std::llround((swing - 0.5) * 2.0 * (double)q / n);
    return t;
  }
  /** The first step at or after `t`. */
  int64_t firstFrom(int64_t t) const {
    int64_t k = floorDiv((t - zero) * n, q) - 1;
    while (at(k) < t) ++k;
    return k;
  }
  /** The Euclidean rhythm E(hits, n), turned by `rotate`: whether step
   * k sounds. */
  static bool fires(int64_t k, int n, int hits, int rotate) {
    return (posMod(k + rotate, n) * hits) % n < hits;
  }
};

/**
 * The Q-locked arpeggiator (docs/synth.md §6). It holds the pool of
 * notes and turns the clock into strikes; the engine asks it for the
 * next moment something happens and calls it there. What a step plays
 * depends on its place on the grid and on the first step since the
 * chord went down, so a looped take plays the same phrase every pass.
 * Audio thread; no allocation.
 */
class QArp {
 public:
  static constexpr int kMaxPool = 32;
  static constexpr int kMaxOut = 128;
  /** The grid before the first take: a bar at 90 BPM. */
  static int64_t fallbackQuantum(double sample_rate) {
    return (int64_t)(sample_rate * 8.0 / 3.0 + 0.5);
  }

  void reset();

  /** `sink(note, velocity)`: velocity 0 is a note-off. */
  template <typename Sink>
  void noteOn(int note, float velocity, const ArpSettings& s,
              const ArpGrid& grid, int64_t now, Sink&& sink);
  void noteOff(int note, const ArpSettings& s);
  /** Latch went off: only what is physically held stays. */
  void unlatch();
  /** Stops everything the arp has sounding; the pool stays. */
  template <typename Sink>
  void silence(Sink&& sink);

  bool hasPool() const { return pool_count_ > 0; }
  /** Samples from `now` to the next note-off or step AFTER it: 1 …
   * `limit`. */
  int64_t untilNext(const ArpGrid& grid, int64_t now, int64_t limit) const;
  /** Everything due exactly at `now`. */
  template <typename Sink>
  void run(const ArpSettings& s, const ArpGrid& grid, int64_t now, Sink&& sink);
  void advance(int64_t samples) {
    for (int i = 0; i < out_count_; ++i) out_[(size_t)i].left -= samples;
  }

  /** The step of the bar that last came round, 0 … N − 1 (telemetry). */
  int lastStep() const { return last_step_; }

 private:
  struct Held {
    int note;
    float velocity;
  };
  struct Sounding {
    int note;
    int64_t left;
  };
  static int hitsOf(const ArpSettings& s) {
    return std::clamp((int)std::lround(s.density * s.division), 1, s.division);
  }
  /** How many steps have sounded before k, counted from the grid's 0. */
  static int64_t hitIndex(const ArpSettings& s, int64_t k);
  template <typename Sink>
  void fire(const ArpSettings& s, const ArpGrid& grid, int64_t k, Sink&& sink);
  template <typename Sink>
  void strike(int note, float velocity, int64_t gate, Sink&& sink);
  int expand(const ArpSettings& s, std::array<Held, kMaxPool * 3>& seq) const;
  static int64_t gateSamples(const ArpSettings& s, const ArpGrid& g) {
    return std::max<int64_t>(64, (int64_t)((double)g.q / g.n * s.gate));
  }

  std::array<Held, kMaxPool> pool_{};  // in the order they were played
  int pool_count_ = 0;
  std::array<bool, 128> held_{};
  std::array<Sounding, kMaxOut> out_{};
  int out_count_ = 0;
  int64_t anchor_ = 0;  // hitIndex of the chord's first step
  bool anchored_ = false;
  int64_t chord_step_ = 0;  // the last step a Chord struck
  bool chord_struck_ = false;
  int last_step_ = -1;
};

// ===== The templates =====

template <typename Sink>
void QArp::strike(int note, float velocity, int64_t gate, Sink&& sink) {
  for (int i = 0; i < out_count_; ++i) {
    if (out_[(size_t)i].note != note) continue;
    sink(note, 0.0f);
    out_[(size_t)i] = out_[(size_t)--out_count_];
    break;
  }
  if (out_count_ >= kMaxOut) return;
  out_[(size_t)out_count_++] = {note, gate};
  sink(note, velocity);
}

template <typename Sink>
void QArp::silence(Sink&& sink) {
  for (int i = 0; i < out_count_; ++i) sink(out_[(size_t)i].note, 0.0f);
  out_count_ = 0;
}

template <typename Sink>
void QArp::fire(const ArpSettings& s, const ArpGrid& grid, int64_t k,
                Sink&& sink) {
  last_step_ = ArpGrid::posMod(k, s.division);
  if (pool_count_ == 0 || !ArpGrid::fires(k, s.division, hitsOf(s), s.rotate))
    return;
  if (!anchored_) {
    anchor_ = hitIndex(s, k);
    anchored_ = true;
  }
  std::array<Held, kMaxPool * 3> seq;
  const int len = expand(s, seq);
  const int64_t gate = gateSamples(s, grid);
  // The bar's own accent: the downbeat leans in, the offbeats sit back.
  const float accent = last_step_ == 0       ? 1.10f
                       : last_step_ % 2 == 1 ? 0.88f
                                             : 1.0f;
  const auto play = [&](const Held& h, float scale) {
    strike(h.note, std::clamp(h.velocity * scale, 0.02f, 1.0f), gate, sink);
  };
  if (s.pattern == ArpPattern::Chord) {
    // Not more than a voice each: the chord as held, spans added above.
    for (int i = 0; i < len; ++i) play(seq[(size_t)i], accent);
    chord_step_ = k;
    chord_struck_ = true;
    return;
  }
  int64_t pick = hitIndex(s, k) - anchor_;
  float scale = accent;
  if (s.pattern == ArpPattern::Turing) {
    const int64_t loop = (int64_t)s.loop_qs * s.division;
    const int64_t cycle = ArpGrid::floorDiv(k, loop);
    const uint64_t idx = (uint64_t)(k - cycle * loop);
    uint64_t h = mix64(s.seed * 0x100000001B3ull ^ idx);
    // Mutate: some steps of some passes stray, by their place alone.
    const uint64_t stray = mix64(h ^ (uint64_t)cycle);
    if ((double)(stray >> 32) / 4294967296.0 < s.mutate) h = mix64(stray);
    pick = (int64_t)(h % (uint64_t)len);
    scale *= 0.90f + 0.18f * (float)((h >> 40) & 0xFF) / 255.0f;
  } else if (s.mutate > 0.0) {
    const uint64_t h = mix64(s.seed ^ (uint64_t)k * 0x9E3779B97F4A7C15ull);
    if ((double)(h >> 32) / 4294967296.0 < s.mutate)
      pick = (int64_t)(h & 0xFFFF);
  }
  int at;
  if (s.pattern == ArpPattern::UpDown && len > 2) {
    at = ArpGrid::posMod(pick, 2 * len - 2);
    if (at >= len) at = 2 * len - 2 - at;
  } else {
    at = ArpGrid::posMod(pick, len);
  }
  play(seq[(size_t)at], scale);
}

template <typename Sink>
void QArp::noteOn(int note, float velocity, const ArpSettings& s,
                  const ArpGrid& grid, int64_t now, Sink&& sink) {
  if (s.latch && pool_count_ > 0) {
    bool any = false;
    for (int i = 0; i < pool_count_; ++i)
      any = any || held_[(size_t)pool_[(size_t)i].note];
    if (!any) pool_count_ = 0;  // every finger was up: a new chord
  }
  const bool was_empty = pool_count_ == 0;
  // A new chord starts from its root on its first step, late or not.
  if (was_empty) anchored_ = chord_struck_ = false;
  held_[(size_t)note] = true;
  for (int i = 0; i < pool_count_; ++i) {
    if (pool_[(size_t)i].note != note) continue;
    pool_[(size_t)i].velocity = velocity;
    return;
  }
  if (pool_count_ >= kMaxPool) return;
  pool_[(size_t)pool_count_++] = {note, velocity};

  // THE GRACE (docs/synth.md §6.3): a chord that lands up to a quarter
  // step late still plays the step it was meant for.
  const int64_t last = grid.firstFrom(now) - 1;  // strictly before now
  const int64_t late = now - grid.at(last);
  if ((double)late > 0.25 * (double)grid.q / grid.n) return;
  if (was_empty) {
    if (out_count_ == 0) fire(s, grid, last, sink);
  } else if (s.pattern == ArpPattern::Chord && chord_struck_ &&
             chord_step_ == last) {
    // The rest of a rolled chord joins the stab it missed by a moment.
    const int64_t gate = gateSamples(s, grid) - late;
    if (gate > 0) strike(note, velocity, gate, sink);
  }
}

template <typename Sink>
void QArp::run(const ArpSettings& s, const ArpGrid& grid, int64_t now,
               Sink&& sink) {
  for (int i = 0; i < out_count_;) {
    if (out_[(size_t)i].left > 0) {
      ++i;
      continue;
    }
    sink(out_[(size_t)i].note, 0.0f);
    out_[(size_t)i] = out_[(size_t)--out_count_];
  }
  const int64_t k = grid.firstFrom(now);
  if (grid.at(k) == now) fire(s, grid, k, sink);
}

}  // namespace celestrian::dsp::synth
