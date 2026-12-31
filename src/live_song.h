#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace celestrian {

/** Where a stack stands with SEQUENCER RECORD (station.md §3,
 * sequencer.md §17). WAITING: Record is on and the stack holds nothing
 * yet, so its first take starts the song. WRITING: the song's last step
 * is live and open-ended. HOLDING: Record is off and the last step goes
 * on sounding, until something else is asked for. */
enum class SongRecord : int { OFF, WAITING, WRITING, HOLDING };

/**
 * THE GATES ON AIR: which children of a stack sound while its song is
 * being written, or held on its last step. The stack plays as the jam —
 * no song, no period of its own — and these gates alone decide what is
 * heard: each child's `before` until `from`, its `after` from there on.
 *
 * The edges are the song's own (Sequence's envelope): the anti-pop fade
 * ends a run over the samples before the line and starts one over the
 * samples after it, so what is heard is what the written song plays back.
 * Pure in the clock, like every gate envelope (I6).
 *
 * Immutable behind one atomic pointer on StackNode, retired through the
 * reclaimer.
 */
struct LiveGates {
  struct Row {
    juce::String uuid;  // a DIRECT child of the owning stack
    bool before = true;
    bool after = true;
  };
  int64_t from = 0;       // the stack's received clock: where `after` lands
  std::vector<Row> rows;  // absent = on throughout

  const Row* rowFor(const juce::String& uuid) const {
    for (const auto& row : rows) {
      if (row.uuid == uuid) return &row;
    }
    return nullptr;
  }

  /** Whether `uuid` sounds at clock `t`, ramps aside. */
  bool onAt(const juce::String& uuid, int64_t t) const {
    const Row* row = rowFor(uuid);
    return row == nullptr || (t < from ? row->before : row->after);
  }

  /** The dry gain of `row` (null = on throughout) at clock `t`. */
  float gainAt(const Row* row, int64_t t, int64_t fade) const {
    if (row == nullptr || (row->before && row->after)) return 1.0f;
    if (!row->before && !row->after) return 0.0f;
    if (row->before) {  // off at the line: out over the fade before it
      if (t >= from) return 0.0f;
      return fade > 0 ? std::min(1.0f, (float)(from - t) / (float)fade) : 1.0f;
    }
    if (t < from) return 0.0f;  // on at the line: in over the fade after it
    return fade > 0 ? std::min(1.0f, (float)(t - from) / (float)fade) : 1.0f;
  }

  /** Samples from `t` to the next corner of any row's envelope;
   * INT64_MAX past the last. */
  int64_t cornerDistance(int64_t t, int64_t fade) const {
    for (const int64_t corner : {from - fade, from, from + fade}) {
      if (t < corner) return corner - t;
    }
    return INT64_MAX;
  }
};

/** The cycle a one-shot recorded under Record rests against: a song being
 * written has no end yet, so the shot sounds once (Q-S19). Far past any
 * performance, and far inside an int64_t. */
constexpr int64_t kOpenEndedCycle = int64_t{1} << 50;

}  // namespace celestrian
