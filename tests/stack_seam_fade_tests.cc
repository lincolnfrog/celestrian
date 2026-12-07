/**
 * THE STACK SEAM FADE (docs/kernel.md §2, "A stack's seams";
 * timing::seamWindowAt): where a group's map jumps — a splice between
 * two of its segments, and the wrap — every member's clock steps
 * together. Each member blends its DRY content across the seam by the
 * clip seam fade's rule, judged over the group's domain: the outgoing
 * runs on after the seam (Tail), else the incoming leads in before it
 * (Lead), else a dip.
 *
 * Pinned here against an independent oracle: each treatment's exact
 * samples, a wrap that runs off the domain's end into its start is no
 * seam, every member of a group and a member under a plain inner stack
 * hear the same fade, block size never changes a sample, the switch off
 * is the bare law, and a splice cut mid-cycle in a sine does not step.
 * The rest of the suite runs with the switch off (tests/test_runner.cc).
 */

#include <juce_core/juce_core.h>

#include <cmath>
#include <functional>
#include <vector>

#include "../src/clip_node.h"
#include "../src/stack_node.h"
#include "scenario_utils.h"
#include "test_utils.h"

namespace celestrian {

using scenario::posmod;
using test_utils::contextFor;
using test_utils::NodeContext;

namespace {

struct SeamFadesOn {
  bool was = ClipNode::seam_fades_enabled.load();
  SeamFadesOn() { ClipNode::seam_fades_enabled.store(true); }
  ~SeamFadesOn() { ClipNode::seam_fades_enabled.store(was); }
};

/** The oracle's raised-cosine ramp, written out independently. */
float ramp(int64_t j, int64_t len) {
  const double pi = 3.14159265358979323846;
  return (float)(0.5 - 0.5 * std::cos(pi * ((double)j + 0.5) / (double)len));
}

timing::TimeMap mapOf(std::initializer_list<std::pair<int64_t, int64_t>> segs) {
  timing::TimeMap m;
  for (const auto& [a, b] : segs) m.segs[m.n++] = {a, b};
  return m;
}

/** Render [t0, t0 + n) of `root` (its own island) in blocks of `block`,
 * render pass only, left channel. */
std::vector<float> renderRange(AudioNode& root, int64_t t0, int n, int block) {
  std::vector<float> out((size_t)n, 0.0f);
  std::vector<float> l((size_t)block), r((size_t)block);
  for (int i = 0; i < n; i += block) {
    const int len = std::min(block, n - i);
    std::fill(l.begin(), l.end(), 0.0f);
    std::fill(r.begin(), r.end(), 0.0f);
    float* outs[] = {l.data(), r.data()};
    NodeContext nc = contextFor(root, len, t0 + i);
    nc.ctx.is_playing = true;
    static_cast<const AudioNode&>(root).render(outs, 2, nc.ctx);
    std::copy(l.begin(), l.begin() + len, out.begin() + i);
  }
  return out;
}

}  // namespace

class StackSeamFadeTests : public juce::UnitTest {
 public:
  StackSeamFadeTests()
      : juce::UnitTest("Stack seam fade (kernel section 2)", "SeamFade") {}

  static constexpr int N = 4000;  // the take: every member's length
  const int64_t F = ClipNode::seamFadeSamples(ProcessContext{}.sample_rate);

  static float rampAt(int64_t p) { return (float)(posmod(p, N) + 1) / N; }

  /** A group holding one ramp take (a mic) at origin 0. */
  static std::unique_ptr<StackNode> group(float scale = 1.0f) {
    auto stack = std::make_unique<StackNode>("Kit");
    stack->addChild(test_utils::committedClip(
        "mic", ProcessContext{}.sample_rate, N,
        [scale](int64_t i) { return scale * rampAt(i); }));
    return stack;
  }

  void expectMatches(const std::vector<float>& got,
                     const std::vector<float>& want, const juce::String& what) {
    float worst = 0.0f;
    size_t at = 0;
    for (size_t i = 0; i < got.size(); ++i) {
      const float e = std::abs(got[i] - want[i]);
      if (e > worst) worst = e, at = i;
    }
    expect(worst < 1e-5f, what + " (worst " + juce::String(worst) +
                              " at t=" + juce::String((int64_t)at) + ")");
  }

  /** What a member plays at inner position p with no group seam: the
   * take, through the member's OWN wrap — a fresh loop, whose take is
   * exactly the loop, dips there (kernel.md §2, treatment 3) whatever
   * clock reaches it. */
  float memberAt(int64_t p) const {
    const int64_t half = F / 2;
    p = posmod(p, N);
    float g = 1.0f;
    if (p >= N - half) g = 1.0f - ramp(p - (N - half), half);
    if (p < half) g = ramp(p, half);
    return g * rampAt(p);
  }

  /** The oracle: the map's plain read, then `fadeAt(h, plain)` where a
   * window applies. */
  std::vector<float> oracle(
      const timing::TimeMap& m, int n,
      const std::function<float(int64_t, float)>& fadeAt) {
    const int64_t P = m.period(), a0 = m.mapOffset(0);
    std::vector<float> want((size_t)n);
    for (int64_t t = 0; t < n; ++t) {
      const int64_t h = posmod(t - a0, P);
      want[(size_t)t] = fadeAt(h, memberAt(m.mapOffset(h)));
    }
    return want;
  }

  void runTest() override {
    SeamFadesOn on;
    const int T = 3 * N;

    // Splice 1999 → 2500 and wrap 2999 → 1000: the take runs on past
    // both cuts, so both seams cross into the outgoing's tail after
    // the seam, the incoming landing on time.
    const timing::TimeMap spliced = mapOf({{1000, 2000}, {2500, 3000}});
    auto splicedFade = [&](int64_t h, float v) {
      if (h < F) return ramp(h, F) * v + (1.0f - ramp(h, F)) * rampAt(3000 + h);
      if (h >= 1000 && h < 1000 + F) {
        const int64_t j = h - 1000;
        return ramp(j, F) * v + (1.0f - ramp(j, F)) * rampAt(2000 + j);
      }
      return v;
    };

    beginTest("a group's splice and wrap cross into the outgoing tail");
    {
      auto kit = group();
      kit->setMap(spliced);
      expectMatches(renderRange(*kit, 0, T, 64),
                    oracle(spliced, T, splicedFade),
                    "both seams faded after the cut, the law elsewhere");
    }

    beginTest("a region ending at the take's end crosses in before the wrap");
    {
      const timing::TimeMap m = mapOf({{1000, 2000}, {2500, N}});
      const int64_t P = m.period();
      auto kit = group();
      kit->setMap(m);
      expectMatches(renderRange(*kit, 0, T, 64),
                    oracle(m, T,
                           [&](int64_t h, float v) {
                             if (h >= P - F) {  // no tail past N: the lead-in
                               const int64_t j = h - (P - F);
                               return (1.0f - ramp(j, F)) * v +
                                      ramp(j, F) * rampAt(1000 - F + j);
                             }
                             if (h >= 1000 && h < 1000 + F) {
                               const int64_t j = h - 1000;
                               return ramp(j, F) * v +
                                      (1.0f - ramp(j, F)) * rampAt(2000 + j);
                             }
                             return v;
                           }),
                    "the wrap leads in, the splice tails");
    }

    // (The member's own wrap dips over the same samples as the group's
    // dip out, so there the two multiply: deeper, never a step.)
    beginTest("neither side extends: the wrap dips");
    {
      const timing::TimeMap m = mapOf({{100, N}});
      const int64_t P = m.period(), half = F / 2;
      auto kit = group();
      kit->setMap(m);
      expectMatches(renderRange(*kit, 0, T, 64),
                    oracle(m, T,
                           [&](int64_t h, float v) {
                             if (h >= P - half)
                               return (1.0f - ramp(h - (P - half), half)) * v;
                             if (h < half) return ramp(h, half) * v;
                             return v;
                           }),
                    "half out before the wrap, half in after");
    }

    beginTest("a wrap from the take's end to its start is no seam");
    {
      const timing::TimeMap m = mapOf({{0, 1000}, {3000, N}});
      auto kit = group();
      kit->setMap(m);
      expectMatches(renderRange(*kit, 0, T, 64),
                    oracle(m, T,
                           [&](int64_t h, float v) {
                             if (h >= 1000 && h < 1000 + F) {
                               const int64_t j = h - 1000;
                               return ramp(j, F) * v +
                                      (1.0f - ramp(j, F)) * rampAt(1000 + j);
                             }
                             return v;  // the wrap: the member's own dip
                           }),
                    "only the splice fades");
    }

    beginTest("pure in t: the block size never changes a sample");
    {
      auto kit = group();
      kit->setMap(spliced);
      const auto want = renderRange(*kit, 0, T, 64);
      for (int block : {1, 37, 176, 500, 4096}) {
        expectMatches(renderRange(*kit, 0, T, block), want,
                      "blocks of " + juce::String(block));
      }
    }

    beginTest(
        "every member of the group fades, and through a plain inner "
        "stack");
    {
      auto kit = group();
      kit->addChild(test_utils::committedClip(
          "mic2", ProcessContext{}.sample_rate, N,
          [](int64_t i) { return -0.5f * rampAt(i); }));
      auto inner = std::make_unique<StackNode>("Toms");
      inner->addChild(test_utils::committedClip(
          "mic3", ProcessContext{}.sample_rate, N,
          [](int64_t i) { return 0.25f * rampAt(i); }));
      kit->addChild(std::move(inner));
      kit->setMap(spliced);
      auto want = oracle(spliced, T, splicedFade);
      for (float& v : want) v *= 1.0f - 0.5f + 0.25f;
      expectMatches(renderRange(*kit, 0, T, 64), want,
                    "the sum of three faded members");
    }

    beginTest("the switch off is the bare law");
    {
      ClipNode::seam_fades_enabled.store(false);
      auto kit = group();
      kit->setMap(spliced);
      const auto got = renderRange(*kit, 0, T, 64);
      ClipNode::seam_fades_enabled.store(true);
      expectMatches(got, oracle(spliced, T, [](int64_t, float v) { return v; }),
                    "hard cuts");
    }

    beginTest("no pop: a group spliced mid-cycle steps no more than it swings");
    {
      // A sine whose period does not divide the cuts: each seam joins
      // two unrelated phases.
      const double w = 2.0 * 3.14159265358979323846 / 97.0;
      auto sine = [w](int64_t i) { return (float)std::sin(w * (double)i); };
      auto kit = std::make_unique<StackNode>("Kit");
      kit->addChild(test_utils::committedClip(
          "mic", ProcessContext{}.sample_rate, N, sine));
      kit->setMap(mapOf({{1000, 2030}, {2511, 3000}}));
      auto worstStep = [](const std::vector<float>& v) {
        float worst = 0.0f;
        for (size_t i = 1; i < v.size(); ++i)
          worst = std::max(worst, std::abs(v[i] - v[i - 1]));
        return worst;
      };
      const float swing = (float)(2.0 * std::sin(w / 2.0));  // a sine's step
      const float faded = worstStep(renderRange(*kit, 0, T, 64));
      ClipNode::seam_fades_enabled.store(false);
      const float popped = worstStep(renderRange(*kit, 0, T, 64));
      ClipNode::seam_fades_enabled.store(true);
      expect(popped > 0.4f,
             "the bare seams step (" + juce::String(popped) + ")");
      expect(faded < 1.5f * swing, "the faded seams step " +
                                       juce::String(faded) +
                                       " - within the "
                                       "sine's own " +
                                       juce::String(swing) + " (x1.5)");
    }

    beginTest(
        "through a mapped inner stack the ghost is re-mapped: no pop, "
        "pure in t");
    {
      const double w = 2.0 * 3.14159265358979323846 / 89.0;
      auto sine = [w](int64_t i) { return (float)std::sin(w * (double)i); };
      auto kit = std::make_unique<StackNode>("Kit");
      auto inner = std::make_unique<StackNode>("Toms");
      inner->addChild(test_utils::committedClip(
          "mic", ProcessContext{}.sample_rate, N, sine));
      inner->setMap(mapOf({{0, 3700}}));  // the group's domain is 3700
      kit->addChild(std::move(inner));
      kit->setMap(mapOf({{1000, 2030}, {2511, 3000}}));
      auto worstStep = [](const std::vector<float>& v) {
        float worst = 0.0f;
        for (size_t i = 1; i < v.size(); ++i)
          worst = std::max(worst, std::abs(v[i] - v[i - 1]));
        return worst;
      };
      const float swing = (float)(2.0 * std::sin(w / 2.0));
      const auto got = renderRange(*kit, 0, T, 64);
      expect(worstStep(got) < 1.5f * swing,
             "the faded seams step " + juce::String(worstStep(got)));
      for (int block : {1, 50, 333}) {
        expectMatches(renderRange(*kit, 0, T, block), got,
                      "blocks of " + juce::String(block));
      }
    }
  }
};

static StackSeamFadeTests stackSeamFadeTests;

}  // namespace celestrian
