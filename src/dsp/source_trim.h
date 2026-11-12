#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <vector>

#include "finish.h"

namespace celestrian::dsp {

/**
 * THE SOURCE TRIM (docs/master_bus.md §3): on a stack whose rack holds
 * an enabled Finish, a peak is caught on the child that causes it,
 * before the children sum. This file is the two halves the stack's
 * render puts together: the per-sample SOLVE (who is to blame, and by
 * how much each must come down) and the per-child SLOT (the child's
 * render slab, its delay line and its gain envelope).
 *
 * Audio thread throughout, bar TrimSlot's construction and prepare.
 */

/** The most children one stack trims: past it the stack sums untrimmed
 * (StackNode::renderChildren). */
inline constexpr int kMaxTrimChildren = 64;

/**
 * One sample, one channel. `x[k]` is child k's sample, `sum` their sum
 * (|sum| > ceiling: the caller found the overshoot). Lowers `target[k]`
 * — never raises it — to the gain child k needs so the sum fits under
 * `ceiling`, floored at `floor_gain` (the trim's depth).
 *
 * BLAME is a child's push toward the peak: its sample times the sum's
 * sign. A child pushing the other way is left alone. THE TRIM COMES
 * FROM THE TOP: the pushes are capped at one common level L — the
 * biggest comes down first, to the second; then both, and so on —
 * with L chosen so the capped pushes add up to exactly the room there
 * is (water-filling).
 */
inline void solveSourceTrim(const float* x, int count, float sum,
                            float ceiling, float floor_gain, float* target) {
  const float sign = sum > 0.0f ? 1.0f : -1.0f;
  std::array<float, kMaxTrimChildren> push;
  int pushers = 0;
  float room = ceiling;  // what the pushes may add up to
  for (int k = 0; k < count; ++k) {
    const float p = x[k] * sign;
    if (p > 0.0f)
      push[(size_t)pushers++] = p;
    else
      room -= p;  // an opposing child makes room
  }
  // Biggest first.
  std::sort(push.begin(), push.begin() + pushers, std::greater<float>());
  // Cap the top j at L: the rest (smaller than L) stay whole.
  float rest = 0.0f;
  for (int k = 0; k < pushers; ++k) rest += push[(size_t)k];
  float cap = 0.0f;
  for (int j = 1; j <= pushers; ++j) {
    rest -= push[(size_t)(j - 1)];
    cap = (room - rest) / (float)j;
    const float next = j < pushers ? push[(size_t)j] : 0.0f;
    if (cap >= next) break;  // the uncapped rest really are under the cap
  }
  cap = std::max(cap, 0.0f);
  for (int k = 0; k < count; ++k) {
    const float p = x[k] * sign;
    if (p <= cap) continue;
    target[k] = std::min(target[k], std::max(cap / p, floor_gain));
  }
}

/** One child's place in its parent's trim: where it renders (the slab),
 * and the lookahead that turns per-sample targets into a clean gain. */
struct TrimSlot {
  /** Message thread. `block` samples per channel, two channels. */
  explicit TrimSlot(int block) : slab((size_t)block * 2, 0.0f), block_(block) {}

  float* channel(int ch) { return slab.data() + (size_t)ch * (size_t)block_; }

  /** A new occupant, or the trim coming on: silence in the line, unity
   * on the envelope. */
  void reset(const void* who, int window, double sample_rate) {
    occupant = who;
    gain.prepare(window, kReleaseSeconds, sample_rate);
    for (auto& line : delay) line.fill(0.0f);
    write = 0;
    shown_db = 0.0f;
  }

  /** The delayed sample of `ch` (call BEFORE push for this sample). */
  float delayed(int ch) const {
    return delay[(size_t)ch][(size_t)((write - gain.delay()) & kMask)];
  }
  void push(float l, float r) {
    delay[0][(size_t)write] = l;
    delay[1][(size_t)write] = r;
    write = (write + 1) & kMask;
  }

  static constexpr double kReleaseSeconds = 0.060;
  static constexpr int kMask = LookaheadGain::kMaxWindow - 1;

  std::vector<float> slab;
  LookaheadGain gain;
  std::array<std::array<float, LookaheadGain::kMaxWindow>, 2> delay{};
  int write = 0;
  const void* occupant = nullptr;  // the child this state belongs to
  float shown_db = 0.0f;           // its reduction, held for the readout

 private:
  int block_;
};

}  // namespace celestrian::dsp
