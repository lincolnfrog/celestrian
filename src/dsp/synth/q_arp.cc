#include "q_arp.h"

#include <algorithm>

namespace celestrian::dsp::synth {

void QArp::reset() {
  pool_count_ = 0;
  out_count_ = 0;
  held_.fill(false);
  anchored_ = chord_struck_ = false;
  last_step_ = -1;
}

int64_t QArp::hitIndex(const ArpSettings& s, int64_t k) {
  const int hits = hitsOf(s);
  const int64_t bar = ArpGrid::floorDiv(k, s.division);
  const int step = (int)(k - bar * s.division);
  int before = 0;
  for (int i = 0; i < step; ++i)
    before += ArpGrid::fires(i, s.division, hits, s.rotate) ? 1 : 0;
  return bar * hits + before;
}

int QArp::expand(const ArpSettings& s,
                 std::array<Held, kMaxPool * 3>& seq) const {
  std::array<Held, kMaxPool> order;
  std::copy_n(pool_.begin(), pool_count_, order.begin());
  if (s.pattern != ArpPattern::Played) {
    std::sort(order.begin(), order.begin() + pool_count_,
              [](const Held& a, const Held& b) { return a.note < b.note; });
  }
  int len = 0;
  for (int o = 0; o < s.octaves; ++o) {
    for (int i = 0; i < pool_count_; ++i) {
      const Held& h = order[(size_t)i];
      if (h.note + 12 * o <= 127)
        seq[(size_t)len++] = {h.note + 12 * o, h.velocity};
    }
  }
  if (s.pattern == ArpPattern::Down)
    std::reverse(seq.begin(), seq.begin() + len);
  return len;
}

void QArp::noteOff(int note, const ArpSettings& s) {
  held_[(size_t)note] = false;
  if (s.latch) return;
  for (int i = 0; i < pool_count_; ++i) {
    if (pool_[(size_t)i].note != note) continue;
    std::copy(pool_.begin() + i + 1, pool_.begin() + pool_count_,
              pool_.begin() + i);
    --pool_count_;
    return;
  }
}

void QArp::unlatch() {
  int kept = 0;
  for (int i = 0; i < pool_count_; ++i) {
    if (held_[(size_t)pool_[(size_t)i].note])
      pool_[(size_t)kept++] = pool_[(size_t)i];
  }
  pool_count_ = kept;
}

int64_t QArp::untilNext(const ArpGrid& grid, int64_t now, int64_t limit) const {
  int64_t next = limit;
  for (int i = 0; i < out_count_; ++i)
    next = std::min(next, std::max<int64_t>(1, out_[(size_t)i].left));
  return std::min(next, grid.at(grid.firstFrom(now + 1)) - now);
}

}  // namespace celestrian::dsp::synth
