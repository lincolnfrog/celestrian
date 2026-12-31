#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "qtime.h"

namespace celestrian {

/**
 * ONE BIT PER STEP: a gate row, or the steps a program reaches. Plain
 * words, so the audio thread copies and tests one without the heap. A
 * literal names the first 64 steps; `all()` is every step a song can
 * hold.
 */
struct StepMask {
  static constexpr int kSteps = 256;
  static constexpr int kWords = kSteps / 64;
  uint64_t words[kWords] = {};

  constexpr StepMask() = default;
  constexpr StepMask(uint64_t first) : words{first} {}  // implicit: a literal

  static constexpr StepMask all() {
    StepMask m;
    for (auto& w : m.words) w = ~0ull;
    return m;
  }
  /** Steps [0, count). */
  static constexpr StepMask below(int count) {
    StepMask m;
    for (int i = 0; i < count && i < kSteps; ++i) m.set(i, true);
    return m;
  }
  constexpr bool test(int i) const {
    return i >= 0 && i < kSteps && ((words[i / 64] >> (i % 64)) & 1ull) != 0;
  }
  constexpr void set(int i, bool on) {
    if (i < 0 || i >= kSteps) return;
    const uint64_t bit = 1ull << (i % 64);
    if (on)
      words[i / 64] |= bit;
    else
      words[i / 64] &= ~bit;
  }
  constexpr bool none() const {
    for (const auto w : words) {
      if (w != 0) return false;
    }
    return true;
  }
  friend constexpr StepMask operator&(const StepMask& a, const StepMask& b) {
    StepMask m;
    for (int i = 0; i < kWords; ++i) m.words[i] = a.words[i] & b.words[i];
    return m;
  }
  friend constexpr bool operator==(const StepMask& a, const StepMask& b) {
    for (int i = 0; i < kWords; ++i) {
      if (a.words[i] != b.words[i]) return false;
    }
    return true;
  }
};

/**
 * The SEQUENCER's core type (docs/sequencer.md — the fractal per-stack
 * Sequence): an ordered list of STEPS, each a whole span of the stack's
 * timeline, plus per-child GATE rows saying which children sound during
 * which steps, plus the SUCCESSOR GRAPH and its SEED (§6, §14) that
 * turn the step list into a PROGRAM.
 *
 * Semantics (sequencer.md §0/§9/§14):
 *  - Gates are MUTE-SHAPED (S1): a gated-off child keeps its clock; an
 *    entrance lands exactly in phase. Nothing here transforms time.
 *  - Steps advance by a SUCCESSOR FUNCTION: each step names weighted
 *    successors (`Step::next`; empty = the loop successor (i+1) mod n,
 *    S3). The PROGRAM is the walk from step 0 — a list of VISITS, each
 *    a step with a length — and the program is what the timeline IS:
 *    positions, gates, cues and the period all read through it.
 *  - The walk is PURE: draws come from a counter hash of the SEED and
 *    the visit index, so (sequence, seed) unrolls to one program every
 *    time (I6 — the audio thread derives "which step at t" from
 *    snapshot + clock alone). Re-roll = a new seed = a new edit.
 *  - PERIODIC vs RADIO: when every visited step has exactly one
 *    successor and the walk returns to step 0, the program is the loop
 *    and `total` is its period (a plain song is this with the default
 *    successors). Otherwise the sequence is a RADIO — it has no
 *    period, so it is legal on the ROOT only (S12, composition.md §3)
 *    — and the program is the walk unrolled to the HORIZON
 *    (kMaxVisits visits), after which it repeats; the horizon total is
 *    what the frame folds on.
 *  - An ACTIVE sequence sets the stack's effective period to `total`
 *    (the period law, §2) — visits CONCATENATE, they never LCM.
 *  - Absent uuid in `gates` = inherit ON everywhere (a track added
 *    after the sequence was written sounds until told otherwise).
 *  - The gate envelope below is a PURE function of position, so render
 *    output never depends on block boundaries. The node applies it
 *    through its pre-fx gate (AudioNode::gateEndpoints).
 *
 * Threading: an immutable heap object behind one atomic pointer on
 * StackNode (the one-pointer discipline, AudioNode::fxChain);
 * finalize() before publishing.
 */
struct Sequence {
  static constexpr int kMaxSteps = StepMask::kSteps;
  /** The radio HORIZON: how many visits a period-less program unrolls
   * before it repeats (sequencer.md §14). A periodic program closes
   * within kMaxSteps visits, so it never reaches the horizon. */
  static constexpr int kMaxVisits = 256;
  static_assert(kMaxVisits >= kMaxSteps, "a periodic program must fit");

  struct Successor {
    int to = 0;      // a step index
    int weight = 1;  // relative chance (>= 1)
  };
  struct Step {
    int64_t len = 0;  // samples (whole-Q by UI construction; engine
                      // accepts free lengths — S10: permitted, badged)
    juce::String name;
    // CUE (S11, sequencer.md §3): a cued step's children start from
    // their own top on every entrance — the re-base is
    // StackNode::childContext's. Here it only makes the visit's edges
    // hard cuts in the envelope below (S20).
    bool cue = false;
    // The successor graph (§6): empty = the loop successor (i+1) mod n.
    std::vector<Successor> next;
    // PER-STEP FADES (S13, §15): musical ramp lengths in samples. A
    // gate run that STARTS on this step ramps in over fade_in; one that
    // ENDS on it ramps out over fade_out. 0 = the anti-pop micro-fade
    // only (the ramp is never shorter than that).
    int64_t fade_in = 0;
    int64_t fade_out = 0;
  };
  struct GateRow {
    juce::String uuid;      // a DIRECT child of the owning stack
    StepMask mask = StepMask::all();  // bit i set = sounds during step i
  };

  std::vector<Step> steps;
  std::vector<GateRow> gates;
  uint32_t seed = 0;  // the radio's performance — data (§6)
  // THE GRID (sequencer.md "Storage"): while the island has no Q, the
  // samples per Q the song's lengths are written in — 0 once the island's
  // Q is the song's. A song set on an island with no Q is written in the
  // island's pre-Q grid (AudioEngine::songGrid); one kept through a revert
  // to no Q keeps the Q it was written in; the first take re-lands it
  // (rescaleLengths) on that take's Q.
  int64_t grid = 0;

  // Derived facts, computed once by finalize() on the message thread
  // before the object is published (the audio thread never writes).
  int64_t total = 0;                     // Σ visit lengths (the program)
  int visit_count = 0;                   // program length in visits
  int visit_step[kMaxVisits] = {0};      // visit k plays this step
  int64_t bounds[kMaxVisits + 1] = {0};  // bounds[k] = start of visit k
  int first_visit[kMaxSteps] = {0};      // per step: first visit, −1 = none
  StepMask reachable;                    // bit i = step i is in the program
  bool any_cue = false;                  // some VISIT is cued (audio-thread
                                         // fast-path guard; a cued step the
                                         // program never visits is not a cue)
  bool radio = false;                    // period-less (root only, S12)

  /** Compute the program, total, bounds and the derived flags. Call
   * exactly once, before publish. */
  void finalize() {
    const int n = numSteps();
    total = 0;
    visit_count = 0;
    reachable = {};
    any_cue = false;
    radio = false;
    for (int i = 0; i < kMaxSteps; ++i) first_visit[i] = -1;
    bounds[0] = 0;
    if (n <= 0) return;
    // THE WALK (§14): from step 0, one visit per iteration. It stops
    // early only when it is deterministic so far AND returns to step
    // 0 — the loop closed, the program is periodic. Any draw, or a
    // deterministic return to a step other than 0 (an intro that is
    // never replayed), makes the program period-less: the walk runs
    // to the horizon and the sequence is a radio.
    //
    // `any_cue` is set per VISIT, never from the step list: a cued step
    // the program does not reach must not set it, otherwise the
    // constant-gain fast paths in gainAt / cornerDistance switch off
    // and an all-on mask reaches runAround with no off or cued visit to
    // stop at — a run whose ramp edges sit at an arbitrary visit.
    bool deterministic = true;
    int step = 0;
    while (visit_count < kMaxVisits) {
      const int k = visit_count++;
      visit_step[k] = step;
      bounds[k] = total;
      total += steps[(size_t)step].len > 0 ? steps[(size_t)step].len : 0;
      reachable.set(step, true);
      if (steps[(size_t)step].cue) any_cue = true;
      if (first_visit[step] < 0) first_visit[step] = k;
      bool branched = false;
      const int next = successorOf(step, k, branched);
      if (branched) deterministic = false;
      if (deterministic && next == 0) break;  // periodic: the loop closed
      if (deterministic && first_visit[next] >= 0) radio = true;  // an intro
      step = next;
    }
    bounds[visit_count] = total;
    if (!deterministic) radio = true;
  }

  /** Drop every explicit successor (the sequence becomes the plain
   * loop) and re-finalize — how a radio is demoted where it is not
   * legal (a nested stack, S12). */
  void linearize() {
    for (auto& st : steps) st.next.clear();
    finalize();
  }

  /** One length from `from` samples per Q to `to`: the rounding law of
   * every rescale (rescaleLengths, rescalePosition). */
  static int64_t rescaled(int64_t v, int64_t to, int64_t from) {
    return (int64_t)std::llround((double)v * (double)to / (double)from);
  }

  /** SEQUENCES TRACK Q: carry every step length and fade (musical too,
   * S13) from `from` samples per Q to `to`, each rounded on its own, and
   * re-finalize. A step is "5Q", not a sample count. */
  void rescaleLengths(int64_t to, int64_t from) {
    for (auto& st : steps) {
      st.len = rescaled(st.len, to, from);
      st.fade_in = rescaled(st.fade_in, to, from);
      st.fade_out = rescaled(st.fade_out, to, from);
    }
    finalize();
  }

  /** Where position `p` of this song's timeline (a map bound, a top)
   * lands once rescaleLengths(to, from) has run: in the same visit, its
   * offset into the visit rescaled — so a visit boundary lands on the
   * landed boundary — and past the song's end, at its distance from the
   * landed end rescaled. */
  int64_t rescalePosition(int64_t p, int64_t to, int64_t from) const {
    int64_t landed = 0;  // where visit k starts once landed
    for (int k = 0; k < visit_count; ++k) {
      const int64_t landed_len = rescaled(bounds[k + 1] - bounds[k], to, from);
      if (p < bounds[k + 1]) {
        return landed + std::min(rescaled(p - bounds[k], to, from), landed_len);
      }
      landed += landed_len;
    }
    return landed + rescaled(p - total, to, from);
  }

  /** Whether the walk from step 0 is a plain 0,1,…,n−1 loop (no
   * explicit successor changes the order). */
  bool isPlainLoop() const {
    const int n = numSteps();
    if (visit_count != n) return false;
    for (int k = 0; k < n; ++k) {
      if (visit_step[k] != k) return false;
    }
    return !radio;
  }

  /** Do two songs hold the same AUTHORED facts — steps (length, name,
   * cue, fades, successors in their order), gate rows in their order,
   * seed, and the grid their lengths are written in? The program is
   * derived from those (finalize) and is not compared. A gate row speaks
   * for the song's steps alone: mask bits past the last step do not
   * count. Null is no song, the same only as null. */
  static bool sameSong(const Sequence* a, const Sequence* b) {
    if (a == nullptr || b == nullptr) return a == b;
    if (a->seed != b->seed || a->grid != b->grid ||
        a->steps.size() != b->steps.size() ||
        a->gates.size() != b->gates.size()) {
      return false;
    }
    const auto same_step = [](const Step& x, const Step& y) {
      return x.len == y.len && x.name == y.name && x.cue == y.cue &&
             x.fade_in == y.fade_in && x.fade_out == y.fade_out &&
             std::equal(x.next.begin(), x.next.end(), y.next.begin(),
                        y.next.end(),
                        [](const Successor& s, const Successor& t) {
                          return s.to == t.to && s.weight == t.weight;
                        });
    };
    const int step_count = (int)a->steps.size();
    const StepMask in_song = StepMask::below(step_count);
    const auto same_row = [in_song](const GateRow& x, const GateRow& y) {
      return x.uuid == y.uuid && (x.mask & in_song) == (y.mask & in_song);
    };
    return std::equal(a->steps.begin(), a->steps.end(), b->steps.begin(),
                      same_step) &&
           std::equal(a->gates.begin(), a->gates.end(), b->gates.begin(),
                      same_row);
  }

  // --- WRITING A SONG (Sequencer Record, sequencer.md §17): the last step
  // of a plain loop is live, and its length follows the clock. Each of
  // these leaves the song finalized. ---

  /** Where the last step starts: the live step while the song is written. */
  int64_t lastStart() const {
    return steps.empty() ? 0 : total - steps.back().len;
  }

  /** The length of the last step. */
  void setLastLength(int64_t len) {
    steps.back().len = len;
    finalize();
  }

  /** Make `p` a step boundary and answer the index of the step that starts
   * there; the new step has the gates of the one it cuts. Past the last
   * step's start that one closes at `p` and a new last step opens,
   * `open_len` long. −1, nothing changed, when the song holds no more
   * steps or `p` lies before its top. */
  int openStepAt(int64_t p, int64_t open_len) {
    if (steps.empty() || p < 0) return -1;
    const int last = numSteps() - 1;
    int cut = last;
    if (p < lastStart()) cut = visitAt(p);
    const int64_t start = bounds[cut];
    if (start == p) return cut;
    if (numSteps() >= kMaxSteps) return -1;
    Step next;
    Step& before = steps[(size_t)cut];
    if (cut == last) {
      next.len = open_len;
    } else {
      // A step cut in two ends as it did, on its second part.
      next.len = before.len - (p - start);
      next.fade_out = before.fade_out;
      before.fade_out = 0;
    }
    before.len = p - start;
    steps.insert(steps.begin() + cut + 1, std::move(next));
    for (auto& row : gates) {
      for (int i = kMaxSteps - 1; i > cut + 1; --i) {
        row.mask.set(i, row.mask.test(i - 1));
      }
      row.mask.set(cut + 1, row.mask.test(cut));
    }
    finalize();
    return cut + 1;
  }

  /** The gate row of `uuid`, added all-on when it has none. */
  GateRow& rowOf(const juce::String& uuid) {
    for (auto& row : gates) {
      if (row.uuid == uuid) return row;
    }
    gates.push_back({uuid, StepMask::all()});
    return gates.back();
  }

  /** Do steps `a` and `b` have the same gates on every row? */
  bool sameGates(int a, int b) const {
    return std::all_of(gates.begin(), gates.end(), [a, b](const GateRow& row) {
      return row.mask.test(a) == row.mask.test(b);
    });
  }

  // --- THE SUCCESSOR FUNCTION (§6, §14) ---

  /** The counter hash behind every draw: lowbias32 over the seed and
   * the visit index. Integer-only so the JS mirror
   * (ui/js/sequence_program.js) reproduces it bit for bit. */
  static uint32_t mix32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
  }
  static uint32_t draw(uint32_t seed, int visit) {
    return mix32(seed ^ mix32((uint32_t)visit * 0x9e3779b9u + 0x7f4a7c15u));
  }

  /** The step the walk moves to from `step` at visit `visit`. Sets
   * `branched` when a draw decided it (more than one candidate). Out-
   * of-range or non-positive-weight entries are ignored; no valid
   * entry = the loop successor. */
  int successorOf(int step, int visit, bool& branched) const {
    const int n = numSteps();
    branched = false;
    if (n <= 0) return 0;
    // Candidates: explicit entries, merged by target (a target listed
    // twice adds its weights).
    int cand_to[kMaxSteps];
    int64_t cand_weight[kMaxSteps];
    int cand_count = 0;
    int64_t weight_sum = 0;
    for (const auto& s : steps[(size_t)step].next) {
      if (s.to < 0 || s.to >= n || s.weight <= 0) continue;
      int c = 0;
      while (c < cand_count && cand_to[c] != s.to) ++c;
      if (c == cand_count) {
        cand_to[cand_count] = s.to;
        cand_weight[cand_count] = 0;
        ++cand_count;
      }
      cand_weight[c] += s.weight;
      weight_sum += s.weight;
    }
    if (cand_count == 0) return (step + 1) % n;
    if (cand_count == 1) return cand_to[0];
    branched = true;
    int64_t r = (int64_t)((uint64_t)draw(seed, visit) % (uint64_t)weight_sum);
    for (int c = 0; c < cand_count; ++c) {
      if (r < cand_weight[c]) return cand_to[c];
      r -= cand_weight[c];
    }
    return cand_to[cand_count - 1];
  }

  // --- LOOKUPS (audio-thread safe: no allocation, O(log visits)) ---

  int numSteps() const {
    return (int)(steps.size() > (size_t)kMaxSteps ? kMaxSteps : steps.size());
  }

  /** Visit index at folded position `rel` ∈ [0, total). Binary search
   * over the visit bounds. */
  int visitAt(int64_t rel) const {
    if (visit_count <= 0) return 0;
    int lo = 0, hi = visit_count - 1;
    while (lo < hi) {
      const int mid = (lo + hi + 1) / 2;
      if (bounds[mid] <= rel) lo = mid;
      else hi = mid - 1;
    }
    return lo;
  }

  /** Step index at folded position `rel` ∈ [0, total). */
  int stepAt(int64_t rel) const { return visit_step[visitAt(rel)]; }

  /** Whether step i is CUED (bounds-checked; out of range = false). */
  bool cueAt(int i) const {
    return i >= 0 && i < numSteps() && steps[(size_t)i].cue;
  }

  /** Whether visit k plays a cued step (bounds-checked). */
  bool cueOfVisit(int k) const {
    return k >= 0 && k < visit_count && cueAt(visit_step[k]);
  }

  /** The length of visit k in samples (0 out of range). */
  int64_t visitLen(int k) const {
    return (k >= 0 && k < visit_count) ? bounds[k + 1] - bounds[k] : 0;
  }

  /** Whether step i appears in the program (an unreachable step never
   * sounds and cannot be auditioned). */
  bool reachableStep(int i) const {
    return i >= 0 && i < numSteps() && reachable.test(i);
  }

  /** S20: the boundary between ADJACENT visits a -> b (b = (a+1) mod
   * visits, the wrap included) is a HARD CUT when either side is cued:
   * the child clock jumps there (re-base in or out), so the gate
   * envelope must dip through zero (the anti-pop fade) even for a child
   * gated ON across it. */
  bool cutBetween(int a, int b) const {
    return cueOfVisit(a) || cueOfVisit(b);
  }

  /** THE CUE MAP (sequencer.md §3): song position -> content position.
   * Identity on plain visits; a cued visit selects the song TOP span
   * [0, len). `rel` is folded internally. */
  int64_t songToContent(int64_t rel) const {
    rel = fold(rel);
    const int k = visitAt(rel);
    return cueOfVisit(k) ? rel - bounds[k] : rel;
  }

  /** The gate bitmask for a child uuid (absent = all ON). Linear scan
   * over a handful of rows; juce::String comparison allocates nothing. */
  StepMask maskFor(const juce::String& uuid) const {
    for (const auto& row : gates) {
      if (row.uuid == uuid) return row.mask;
    }
    return StepMask::all();
  }

  /** Whether step i is gated ON under `mask`. */
  bool on(const StepMask& mask, int step) const { return mask.test(step); }

  /** Whether visit k is gated ON under `mask`. */
  bool onVisit(const StepMask& mask, int k) const {
    return k >= 0 && k < visit_count && on(mask, visit_step[k]);
  }

  /** Fold an arbitrary position onto the program cycle (0 when there
   * is no program). */
  int64_t fold(int64_t rel) const {
    return total > 0 ? timing::posMod(rel, total) : 0;
  }

  // --- THE GATE ENVELOPE (S7: fades, never hard cuts; S13: per-step
  // musical fades) ---
  //
  // For a child with gate mask m, the dry-signal gain at folded
  // position `rel` is a PURE piecewise-linear function of the program:
  // 0 across off-visits, 1 across on-runs, with a linear ramp at each
  // run edge — the anti-pop `fade`, or the step's own fade_in (at the
  // run's first step) / fade_out (at its last step) when longer. When
  // the two ramps do not fit the run they shrink proportionally so they
  // meet. Contiguous on-visits merge into one run, INCLUDING across the
  // wrap (S3: the program loops). Because this is schedule-derived —
  // not integrator state — identical (state, t) yields identical output
  // regardless of block splits (I6).

  /** The on-run of mask `m` around visit `k` (which must be on): its
   * first/last visits, start and length — wrapping, broken at cue
   * seams (S20). */
  struct Run {
    int first = 0;
    int last = 0;
    int64_t start = 0;
    int64_t len = 0;
  };
  Run runAround(const StepMask& m, int k) const {
    const int n = visit_count;
    Run r;
    // Both walks are bounded by n − 1 steps as a defensive invariant:
    // the callers' fast paths guarantee an off or cued visit exists, but
    // this runs on the audio thread and must terminate regardless.
    r.first = k;
    for (int guard = 1; guard < n; ++guard) {
      const int prev = (r.first + n - 1) % n;
      if (!onVisit(m, prev) || cutBetween(prev, r.first)) break;
      r.first = prev;
    }
    r.last = k;
    for (int guard = 1; guard < n; ++guard) {
      const int next = (r.last + 1) % n;
      if (!onVisit(m, next) || cutBetween(r.last, next)) break;
      r.last = next;
    }
    r.start = bounds[r.first];
    for (int v = r.first;; v = (v + 1) % n) {
      r.len += bounds[v + 1] - bounds[v];
      if (v == r.last) break;
    }
    return r;
  }

  /** The run's two ramp lengths: max(anti-pop, the step's fade), then
   * shrunk proportionally so f_in + f_out ≤ run length. */
  void rampsOf(const Run& r, int64_t fade, int64_t& f_in,
               int64_t& f_out) const {
    const int64_t in = steps[(size_t)visit_step[r.first]].fade_in;
    const int64_t out = steps[(size_t)visit_step[r.last]].fade_out;
    f_in = in > fade ? in : fade;
    f_out = out > fade ? out : fade;
    if (f_in < 0) f_in = 0;
    if (f_out < 0) f_out = 0;
    const int64_t sum = f_in + f_out;
    if (sum > r.len && sum > 0) {
      f_in = f_in * r.len / sum;
      f_out = r.len - f_in;
    }
  }

  /** Gain ∈ [0, 1] for mask `m` at position `rel` (folded internally). */
  float gainAt(const StepMask& m, int64_t rel, int64_t fade) const {
    const int n = visit_count;
    if (n <= 0 || total <= 0) return 1.0f;
    rel = fold(rel);
    // All reachable steps on: constant 1 — UNLESS a cued step exists
    // (S20): its edges are hard cuts the envelope must still dip
    // through.
    if ((m & reachable) == reachable && !any_cue) return 1.0f;
    if ((m & reachable).none()) return 0.0f;  // all off: constant silence
    const int k = visitAt(rel);
    if (!onVisit(m, k)) return 0.0f;
    const Run r = runAround(m, k);
    int64_t f_in = 0, f_out = 0;
    rampsOf(r, fade, f_in, f_out);
    const int64_t din = fold(rel - r.start);  // distance into run
    const int64_t dout = r.len - din;         // distance to run end
    float g = 1.0f;
    if (f_in > 0 && din < f_in) g = (float)din / (float)f_in;
    if (f_out > 0 && dout < f_out) {
      const float go = (float)dout / (float)f_out;
      if (go < g) g = go;
    }
    return g;
  }

  /**
   * Samples from folded `rel` to the NEXT envelope corner for mask
   * `m`: every visit boundary (the cue re-base and the step lookup are
   * per visit, so no run may straddle one), plus — inside an on-run —
   * the two ramp corners. Render splits blocks here so each run has
   * constant-slope gain: the (g0, g1) endpoints the parent hands each
   * child are then exact. O(log visits) plus the run walk.
   */
  int64_t cornerDistance(int64_t rel, int64_t fade, const StepMask& m) const {
    const int n = visit_count;
    if (n <= 0 || total <= 0) return 1;
    rel = fold(rel);
    const int k = visitAt(rel);
    int64_t best = bounds[k + 1] - rel;  // the next visit boundary
    if (best <= 0) best = 1;
    const bool constant =
        ((m & reachable) == reachable && !any_cue) || (m & reachable).none();
    if (constant || !onVisit(m, k)) return best;
    const Run r = runAround(m, k);
    int64_t f_in = 0, f_out = 0;
    rampsOf(r, fade, f_in, f_out);
    auto consider = [&](int64_t c) {
      c = fold(c);
      int64_t d = c - rel;
      if (d <= 0) d += total;
      if (d < best) best = d;
    };
    consider(r.start + f_in);
    consider(r.start + r.len - f_out);
    return best > 0 ? best : 1;
  }

  /** The gate fade length (S7: ~10 ms anti-pop). */
  static int64_t fadeSamples(double sample_rate) {
    return (int64_t)(sample_rate * 0.010);
  }

  // --- THE WIRE FORMAT, one shape for the bridge, the session and a
  // template:
  //   {steps: [{name, <len>, cue?, next?: [{to, w}], <fadeIn>?,
  //             <fadeOut>?}], seed?, gates?: {child uuid: [0/1 per step]}}
  // The dialects differ in how a length is spelled (StepKeys) and what
  // it counts: the bridge sends samples, the files Q. (A template keys
  // its gates by child index instead and reads them itself.)

  /** The longest a step or a fade is read as: kMaxVisits of them still
   * sum far inside an int64_t. */
  static constexpr double kMaxLengthSamples = 1.0e12;

  /** A length field in samples: 0 when it is absent, not finite or past
   * kMaxLengthSamples — so a step of such a length is dropped, or
   * refused, as one without a length is. */
  static int64_t samplesFromVar(const juce::var& v) {
    const double d = (double)v;
    return std::abs(d) <= kMaxLengthSamples ? (int64_t)d : 0;
  }

  static juce::var successorsVar(const Step& st) {
    juce::Array<juce::var> next;
    for (const auto& s : st.next) {
      auto* o = new juce::DynamicObject();
      o->setProperty("to", s.to);
      o->setProperty("w", s.weight);
      next.add(juce::var(o));
    }
    return next;
  }

  /** A step's `next` array into `st.next`. Answers how many entries it
   * left out: a target outside [0, step_count), or a weight below 1. */
  static int readSuccessors(const juce::var& step_var, Step& st,
                            int step_count = kMaxSteps) {
    st.next.clear();
    int left_out = 0;
    if (auto* next = step_var.getProperty("next", juce::var()).getArray()) {
      for (const auto& next_var : *next) {
        Successor successor;
        // Judged as doubles: one past an int's range has no int to read.
        const double to = (double)next_var.getProperty("to", -1);
        const double weight = (double)next_var.getProperty("w", 1);
        const auto fits = [](double v) { return std::abs(v) <= 2147483647.0; };
        successor.to = fits(to) ? (int)to : -1;
        successor.weight = fits(weight) ? (int)weight : 0;
        if (successor.to < 0 || successor.to >= step_count ||
            successor.weight <= 0) {
          ++left_out;
          continue;
        }
        st.next.push_back(successor);
      }
    }
    return left_out;
  }

  /** A gate row's bits — [0/1 per step] — as its mask. */
  static StepMask maskFromBits(const juce::var& bits) {
    StepMask mask;
    if (auto* list = bits.getArray()) {
      for (int i = 0; i < list->size() && i < kMaxSteps; ++i) {
        if ((bool)(*list)[i]) mask.set(i, true);
      }
    }
    return mask;
  }

  /** The keys a dialect spells a step's three lengths with. */
  struct StepKeys {
    const char* len;
    const char* fade_in;
    const char* fade_out;
  };
  static constexpr StepKeys kSampleKeys{"len", "fadeIn", "fadeOut"};
  static constexpr StepKeys kQKeys{"lenQ", "fadeInQ", "fadeOutQ"};

  /** What fromVar could not take from a payload. A LOAD keeps the rest,
   * so a file from another build still opens; an EDIT refuses a payload
   * that lost anything, with `what` as its reason. */
  struct Dropped {
    int steps_past_limit = 0;      // beyond kMaxSteps
    int steps_without_length = 0;  // a length of 0 or less
    int successors = 0;  // naming no step of the payload, or weight < 1
    bool any() const {
      return steps_past_limit + steps_without_length + successors > 0;
    }
    juce::String what() const {
      if (steps_past_limit > 0)
        return "more than " + juce::String(kMaxSteps) + " steps";
      if (steps_without_length > 0) return "non-positive step length";
      if (successors > 0) return "successor out of range";
      return {};
    }
  };

  /** THE ONE READER of the wire format. `to_samples(var)` turns a length
   * field into samples (an absent field arrives void and must read as
   * 0). Answers the finalized sequence — null when `block` is no object
   * or no step survives (no song) — and counts in `dropped` everything
   * it left out. Fades are never negative; one longer than its run
   * shrinks at render (rampsOf). Step lengths are not judged against Q:
   * steps concatenate, they never LCM, so a free length is legal (S10). */
  template <typename ToSamples>
  static std::unique_ptr<Sequence> fromVar(const juce::var& block,
                                           const StepKeys& keys,
                                           ToSamples&& to_samples,
                                           Dropped& dropped) {
    auto* object = block.getDynamicObject();
    if (object == nullptr) return nullptr;
    auto seq = std::make_unique<Sequence>();
    if (auto* steps = object->getProperty("steps").getArray()) {
      const int listed = steps->size();
      for (const auto& step_var : *steps) {
        if ((int)seq->steps.size() >= kMaxSteps) {
          ++dropped.steps_past_limit;
          continue;
        }
        Step step;
        step.len = to_samples(step_var.getProperty(keys.len, {}));
        step.name = step_var.getProperty("name", {}).toString();
        step.cue = (bool)step_var.getProperty("cue", false);
        step.fade_in = std::max<int64_t>(
            0, to_samples(step_var.getProperty(keys.fade_in, {})));
        step.fade_out = std::max<int64_t>(
            0, to_samples(step_var.getProperty(keys.fade_out, {})));
        dropped.successors +=
            readSuccessors(step_var, step, std::min(listed, (int)kMaxSteps));
        if (step.len <= 0) {
          ++dropped.steps_without_length;
          continue;
        }
        seq->steps.push_back(std::move(step));
      }
    }
    const double seed = (double)object->getProperty("seed");
    seq->seed =
        std::abs(seed) <= kMaxLengthSamples ? (uint32_t)(int64_t)seed : 0;
    if (auto* gates = object->getProperty("gates").getDynamicObject()) {
      for (const auto& gate : gates->getProperties()) {
        seq->gates.push_back({gate.name.toString(), maskFromBits(gate.value)});
      }
    }
    if (seq->steps.empty()) return nullptr;
    seq->finalize();
    return seq;
  }
};

}  // namespace celestrian
