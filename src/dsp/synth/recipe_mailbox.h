#pragma once

#include <array>
#include <atomic>

#include "synth_recipe.h"

namespace celestrian::dsp::synth {

/**
 * One recipe handed from the message thread to the audio thread, whole
 * and lock-free: a triple buffer. The writer fills its own copy and
 * swaps it with the middle one; the reader swaps the middle one for its
 * own when it is new. Neither ever waits, nothing is allocated, and
 * nothing needs retiring, so the core stays free of the engine's
 * reclaimer (docs/synth.md §2). One writer, one reader.
 */
class RecipeMailbox {
 public:
  RecipeMailbox() { slots_.fill(defaultRecipe()); }

  /** Message thread. */
  void post(const SynthRecipe& recipe) {
    slots_[(size_t)back_] = recipe;
    back_ = middle_.exchange(back_ | kNew, std::memory_order_acq_rel) & 3;
  }

  /** Audio thread: takes the newest recipe; true when there was one. */
  bool take() {
    if ((middle_.load(std::memory_order_relaxed) & kNew) == 0) return false;
    front_ = middle_.exchange(front_, std::memory_order_acq_rel) & 3;
    return true;
  }
  /** Audio thread: the recipe last taken. */
  const SynthRecipe& current() const { return slots_[(size_t)front_]; }

 private:
  static constexpr int kNew = 4;
  std::array<SynthRecipe, 3> slots_;
  int back_ = 0;                // the writer's
  std::atomic<int> middle_{1};  // an index, plus kNew when unread
  int front_ = 2;               // the reader's
};

}  // namespace celestrian::dsp::synth
