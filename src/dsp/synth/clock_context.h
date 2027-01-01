#pragma once

#include <cstdint>

namespace celestrian::dsp {

/** What a clock-locked slot knows about time (docs/synth.md §6.1): the
 * island's Q and zero, and where this block starts on the island's own
 * line, which no loop above ever folds. Samples at the device rate. */
struct BlockClock {
  int64_t quantum = 0;  // Q; 0 = no loop yet
  int64_t island_pos = 0;
  int64_t island_zero = 0;
  bool is_playing = false;
};

}  // namespace celestrian::dsp
