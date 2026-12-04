/**
 * MIC ALIGNMENT (docs/mic_align.md). Pins:
 *
 *   (a) the estimator (dsp/mic_align.h) on synthetic kits: a noise take
 *       heard through delays of 0 / 97 / 613 samples, one mic flipped,
 *       gives exactly those lags and that polarity; the automatic
 *       reference is the earliest mic; a 40 dB level difference changes
 *       nothing (PHAT); uncorrelated takes are SKIPPED; a sub-sample
 *       delay rounds and reports its fraction; a lag past the window is
 *       not accepted; the frame length law;
 *   (b) the render reads content[posMod(inner + align, D)] sample-exact,
 *       wraps at the loop's end, flips under polarity, reads silence past
 *       a one-shot's edges, and reads unaligned under a group's bypass;
 *   (c) the verbs through the engine: a 3-mic group recorded from three
 *       delayed inputs aligns to the measured delays as ONE undoable edit
 *       (the report, the published facts, undo / redo, the identity
 *       second run), toggleAlign, setAlign and the cap, the refusals
 *       (root, a clip, no aligned mic, a re-timed member), and the
 *       alignment surviving a new take of the kit (owner, 2026-11-04);
 *   (d) the facts round-trip through the session format, and a track
 *       template carries them in milliseconds.
 */

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../src/audio_engine.h"
#include "../src/clip_node.h"
#include "../src/dsp/mic_align.h"
#include "../src/session_io.h"
#include "../src/stack_node.h"
#include "../src/track_template.h"
#include "test_utils.h"

namespace celestrian {

namespace {

namespace ma = dsp::mic_align;

/** Deterministic white noise at clock `t`: a hash, so a delayed copy is
 * exactly the same sequence shifted. */
float noiseAt(int64_t t) {
  uint64_t x = (uint64_t)t * 0x9E3779B97F4A7C15ull + 0x632BE59BD9B4E019ull;
  x ^= x >> 31;
  x *= 0xBF58476D1CE4E5B9ull;
  x ^= x >> 29;
  return (float)((double)(x >> 11) / 9007199254740992.0) * 2.0f - 1.0f;
}

/** `n` samples of noise heard `delay` samples late, at `gain`. */
std::vector<float> delayedNoise(int64_t n, int64_t delay, float gain = 1.0f,
                                int64_t seed = 0) {
  std::vector<float> v((size_t)n);
  for (int64_t i = 0; i < n; ++i) v[(size_t)i] = gain * noiseAt(i - delay + seed * 1000003);
  return v;
}

/** A band-limited "take": many sines below 6 kHz, so a FRACTIONAL delay
 * is well defined — the signal at time t − d for any real d. */
std::vector<float> bandLimited(int64_t n, double sample_rate, double delay) {
  std::vector<float> v((size_t)n, 0.0f);
  const double pi = 3.14159265358979323846;
  for (int k = 0; k < 160; ++k) {
    const double f = 120.0 + 36.0 * k + 7.0 * std::sin(k * 1.7);  // ≤ ~5.9 kHz
    const double ph = 2.0 * pi * std::fmod(k * 0.618, 1.0);
    for (int64_t i = 0; i < n; ++i) {
      v[(size_t)i] += (float)(std::sin(2.0 * pi * f * ((double)i - delay) / sample_rate + ph) / 12.0);
    }
  }
  return v;
}

/** The engine fed `channels` inputs, channel c hearing the kit's noise
 * `delays[c]` samples late (negated where `flip[c]`): three mics on one
 * performance. */
struct KitRig {
  static constexpr int BLOCK = 512;
  std::unique_ptr<AudioEngine> owner = std::make_unique<AudioEngine>();
  AudioEngine& engine = *owner;
  std::vector<int64_t> delays;
  std::vector<bool> flip;
  int64_t clock = 0;

  KitRig(std::vector<int64_t> d, std::vector<bool> f) : delays(std::move(d)), flip(std::move(f)) {}

  void drive(int64_t total) {
    const int channels = (int)delays.size();
    std::vector<std::vector<float>> in((size_t)channels, std::vector<float>((size_t)BLOCK));
    std::vector<float*> ins((size_t)channels);
    for (int c = 0; c < channels; ++c) ins[(size_t)c] = in[(size_t)c].data();
    std::vector<float> l((size_t)BLOCK), r((size_t)BLOCK);
    float* outs[] = {l.data(), r.data()};
    for (int64_t remaining = total; remaining > 0;) {
      const int n = (int)std::min<int64_t>(remaining, BLOCK);
      for (int c = 0; c < channels; ++c) {
        for (int i = 0; i < n; ++i) {
          const float v = noiseAt(clock + i - delays[(size_t)c]);
          in[(size_t)c][(size_t)i] = flip[(size_t)c] ? -v : v;
        }
      }
      engine.audioDeviceIOCallbackWithContext(ins.data(), channels, outs, 2, n, {});
      clock += n;
      remaining -= n;
    }
  }
  void settle() {
    for (int i = 0; i < 4000 && engine.hasActiveTake(); ++i) drive(BLOCK);
    engine.getGraphState();
  }
  /** A group of `channels` mics, mic c on input c, recorded as one take
   * of `len` samples (the island's first take). Answers the group's uuid
   * and the mics'. */
  juce::String recordKit(int64_t len, juce::StringArray& mics) {
    const juce::String group = test_utils::addNode(engine, "stack");
    for (size_t c = 0; c < delays.size(); ++c) {
      engine.createNode("clip", group);
    }
    test_utils::clipIdsUnder(test_utils::findVar(engine.getGraphState(), group), mics);
    for (int c = 0; c < mics.size(); ++c) engine.setNodeInput(mics[c], c);
    engine.startRecordingInNode(group);
    drive(len);
    engine.stopRecordingInNode(group);
    drive(BLOCK);
    settle();
    return group;
  }
  double prop(const juce::String& id, const char* key) {
    return test_utils::deepProp(engine, id, key);
  }
  bool bprop(const juce::String& id, const char* key) {
    return test_utils::deepBool(engine, id, key);
  }
};

}  // namespace

class MicAlignTests : public juce::UnitTest {
 public:
  MicAlignTests() : juce::UnitTest("Mic alignment (docs/mic_align.md)", "MicAlign") {}

  void runTest() override {
    const double rate = 48000.0;
    ma::Params params;
    params.sample_rate = rate;

    beginTest("(a) the estimator: delays of 0 / 97 / 613, one mic flipped, "
              "40 dB apart — exact lags, the polarity, the earliest reference");
    {
      const int64_t n = 65536;
      const auto m0 = delayedNoise(n, 0);
      const auto m1 = delayedNoise(n, 97, 0.01f);      // −40 dB
      const auto m2 = delayedNoise(n, 613, -0.7f);     // flipped
      const ma::KitResult kit = ma::alignKit({m0.data(), m1.data(), m2.data()}, n, -1, params);
      expectEquals(kit.reference, 0, "the earliest mic is the reference");
      expectEquals((int)kit.members.size(), 3, "three members");
      expect(kit.members[0].accepted && kit.members[0].lag == 0, "the reference is 0, accepted");
      expectEquals((int)kit.members[1].lag, 97, "mic 1 heard the kit 97 samples late");
      expect(kit.members[1].accepted, "mic 1 accepted");
      expect(!kit.members[1].polarity, "mic 1 in polarity");
      expectEquals((int)kit.members[2].lag, 613, "mic 2 heard the kit 613 samples late");
      expect(kit.members[2].accepted, "mic 2 accepted");
      expect(kit.members[2].polarity, "mic 2 flipped");
      expect(kit.members[1].peak_ratio >= ma::kMinPeakRatio &&
                 kit.members[1].peak_to_floor >= ma::kMinPeakToFloor,
             "the thresholds pass on a clean delay");
      // The pair form, both ways round.
      expectEquals((int)ma::estimateLag(m1.data(), m0.data(), n, params).lag, 97, "x late by 97");
      expectEquals((int)ma::estimateLag(m0.data(), m1.data(), n, params).lag, -97, "y late: −97");
      // A chosen reference: the lags re-express against it.
      const ma::KitResult vs2 = ma::alignKit({m0.data(), m1.data(), m2.data()}, n, 2, params);
      expectEquals(vs2.reference, 2, "the chosen reference");
      expectEquals((int)vs2.members[0].lag, -613, "mic 0 is 613 early against mic 2");
      expect(vs2.members[0].polarity, "…and flipped relative to it");
      expectEquals((int)vs2.members[1].lag, 97 - 613, "mic 1 against mic 2");
    }

    beginTest("(a) uncorrelated takes are skipped; a sub-sample delay rounds "
              "and reports its fraction; a lag past the window is not accepted; "
              "the frame length");
    {
      const int64_t n = 65536;
      const auto a = delayedNoise(n, 0, 1.0f, 1);
      const auto b = delayedNoise(n, 0, 1.0f, 2);
      const ma::Estimate e = ma::estimateLag(a.data(), b.data(), n, params);
      expect(!e.accepted, "two different passes share no peak");

      const auto s0 = bandLimited(n, rate, 0.0);
      const auto s1 = bandLimited(n, rate, 100.4);
      const ma::Estimate f = ma::estimateLag(s1.data(), s0.data(), n, params);
      expect(f.accepted, "a band-limited take correlates");
      expectEquals((int)f.lag, 100, "100.4 rounds to 100");
      expect(std::abs(f.fractional - 0.4) < 0.2,
             "the fraction is reported (" + juce::String(f.fractional) + ")");

      const auto base = delayedNoise(n, 0);
      const auto far = delayedNoise(n, 2000);  // 41.7 ms: past the 30 ms window
      const ma::Estimate g = ma::estimateLag(far.data(), base.data(), n, params);
      expect(!g.accepted || g.lag != 2000, "a lag past the window is never 2000");
      ma::Params wide = params;
      wide.max_lag_ms = 60.0;
      const ma::Estimate h = ma::estimateLag(far.data(), base.data(), n, wide);
      expect(h.accepted && h.lag == 2000, "widened, the window finds it");

      expectEquals(ma::frameLengthFor(params), 8192, "30 ms at 48 kHz: 8192");
      ma::Params hundred = params;
      hundred.max_lag_ms = 100.0;
      expectEquals(ma::frameLengthFor(hundred), 32768, "100 ms: 4 × 4800 → 32768");
    }

    beginTest("(b) the render: content[posMod(inner + align, D)], the wrap, "
              "the polarity, a one-shot's silent edges, the group's bypass");
    {
      const int64_t D = 4000;
      const auto fill = [](int64_t i) { return 0.1f + 0.8f * (float)i / 4000.0f; };
      auto clip = test_utils::loadedClip("Mic", rate, 0, D, fill);
      clip->setAlign(150);
      const int n = 512;
      // At the loop's head, and across its wrap.
      for (const int64_t pos : {int64_t{0}, int64_t{3700}}) {
        const auto out = test_utils::renderBlock(*clip, n, pos);
        int wrong = 0;
        for (int k = 0; k < n; ++k) {
          const int64_t read = (pos + k + 150) % D;
          if (std::abs(out.left[(size_t)k] - fill(read)) > 1e-6f) ++wrong;
        }
        expectEquals(wrong, 0, "aligned read at " + juce::String(pos));
      }
      clip->setAlign(-150);
      {
        const auto out = test_utils::renderBlock(*clip, n, 0);
        int wrong = 0;
        for (int k = 0; k < n; ++k) {
          const int64_t read = ((k - 150) % D + D) % D;
          if (std::abs(out.left[(size_t)k] - fill(read)) > 1e-6f) ++wrong;
        }
        expectEquals(wrong, 0, "a negative align reads the loop's tail first");
      }
      clip->setAlign(150);
      clip->setPolarity(true);
      {
        const auto out = test_utils::renderBlock(*clip, n, 0);
        int wrong = 0;
        for (int k = 0; k < n; ++k) {
          if (std::abs(out.left[(size_t)k] + fill((k + 150) % D)) > 1e-6f) ++wrong;
        }
        expectEquals(wrong, 0, "polarity flips the aligned content");
      }
      clip->setPolarity(false);
      // A one-shot in a 2D cycle: the read past D is silence, and the
      // rest is silence as before.
      {
        clip->period_from_context_.store(true);
        test_utils::NodeContext nc = test_utils::contextFor(*clip, n, 3584);
        nc.ctx.is_playing = true;
        nc.ctx.context_cycle = 2 * D;
        std::vector<float> l((size_t)n), r((size_t)n);
        float* outs[] = {l.data(), r.data()};
        clip->process(nullptr, outs, 0, 2, nc.ctx);
        int wrong = 0;
        for (int k = 0; k < n; ++k) {
          const int64_t h = 3584 + k;
          const float want = h + 150 < D ? fill(h + 150) : 0.0f;
          if (std::abs(l[(size_t)k] - want) > 1e-6f) ++wrong;
        }
        expectEquals(wrong, 0, "a one-shot reads silence past its content");
        clip->period_from_context_.store(false);
      }
      // Under a group's bypass the member reads unaligned; the fact stays.
      {
        StackNode root("Root", /*island_root=*/true);
        ClipNode* mic = clip.get();
        root.addChild(std::move(clip));
        root.setAlignBypassed(true);
        const auto out = test_utils::renderBlock(root, n, 0);
        int wrong = 0;
        for (int k = 0; k < n; ++k) {
          if (std::abs(out.left[(size_t)k] - fill(k)) > 1e-6f) ++wrong;
        }
        expectEquals(wrong, 0, "bypassed: the plain law");
        expectEquals((int)mic->align(), 150, "the fact is kept under the bypass");
        root.setAlignBypassed(false);
        const auto on = test_utils::renderBlock(root, n, 0);
        wrong = 0;
        for (int k = 0; k < n; ++k) {
          if (std::abs(on.left[(size_t)k] - fill((k + 150) % D)) > 1e-6f) ++wrong;
        }
        expectEquals(wrong, 0, "in force again: the aligned read");
      }
    }

    beginTest("(c) the verbs: a 3-mic kit aligns to its measured delays as one "
              "undoable edit; the identity; the bypass; setAlign; the refusals; "
              "a new take keeps the alignment");
    {
      KitRig rig({0, 97, 613}, {false, false, true});
      AudioEngine& engine = rig.engine;
      juce::StringArray mics;
      const juce::String group = rig.recordKit(65536, mics);
      expectEquals(mics.size(), 3, "three mics recorded");
      const juce::String root = engine.getGraphState().getProperty("id", "").toString();
      for (const auto& m : mics) {
        expect(rig.prop(m, "duration") > 0 && !rig.bprop(m, "isRecording"), "mic committed");
        expectEquals(rig.prop(m, "align"), 0.0, "unaligned at first");
      }
      // Nothing aligned yet: the bypass has nothing to bypass.
      expect(!engine.toggleAlign(group), "toggleAlign refused with no aligned mic");
      // The refusals that need no measurement.
      expect(!engine.alignMics(root, "", 0, nullptr), "alignMics refused for the root");
      expect(!engine.alignMics(mics[0], "", 0, nullptr), "alignMics refused for a clip");
      expect(!engine.alignMics(group, "no-such-mic", 0, nullptr), "a reference that is not a mic");

      AudioEngine::AlignReport report;
      expect(engine.alignMics(group, "", 0, &report), "alignMics ran");
      expect(report.applied, "…and applied");
      expectEquals(report.reference, mics[0], "the earliest mic is the reference");
      expectEquals((int)report.members.size(), 3, "three members reported");
      expectEquals(rig.prop(mics[0], "align"), 0.0, "the reference keeps 0");
      expectEquals(rig.prop(mics[1], "align"), 97.0, "mic 1 pulled 97 samples");
      expectEquals(rig.prop(mics[2], "align"), 613.0, "mic 2 pulled 613 samples");
      expect(!rig.bprop(mics[1], "polarity") && rig.bprop(mics[2], "polarity"),
             "mic 2's polarity flipped, mic 1's not");
      expect(!report.members[1].skipped && !report.members[2].skipped, "none skipped");
      // Origins and durations did not move: still one take.
      expectEquals(rig.prop(mics[1], "origin"), rig.prop(mics[0], "origin"), "origins agree");
      expectEquals(rig.prop(mics[1], "retime"), 0.0, "no re-time counted");

      // The aligned renders coincide: mic 1 and mic 2 now sound as mic 0.
      {
        auto* m0 = engine.findNodeByUuidForTest(mics[0]);
        auto* m1 = engine.findNodeByUuidForTest(mics[1]);
        auto* m2 = engine.findNodeByUuidForTest(mics[2]);
        const int64_t origin = (int64_t)rig.prop(mics[0], "origin");
        const auto a = test_utils::renderBlock(*m0, 512, origin);
        const auto b = test_utils::renderBlock(*m1, 512, origin);
        const auto c = test_utils::renderBlock(*m2, 512, origin);
        int wrong = 0;
        for (int k = 0; k < 512; ++k) {
          if (std::abs(a.left[(size_t)k] - b.left[(size_t)k]) > 1e-5f) ++wrong;
          if (std::abs(a.left[(size_t)k] - c.left[(size_t)k]) > 1e-5f) ++wrong;
        }
        expectEquals(wrong, 0, "the three mics render the same samples once aligned");
        expect(test_utils::peakOf(a.left) > 0.1f, "…and they are not silent");
      }

      // IDENTITY: a second run measures the same and records nothing.
      const juce::var facts = test_utils::graphFacts(engine);
      AudioEngine::AlignReport again;
      expect(engine.alignMics(group, "", 0, &again), "the second run ran");
      expect(!again.applied, "…and applied nothing");
      expectEquals(test_utils::firstDifference(facts, test_utils::graphFacts(engine)),
                   juce::String(), "the graph is as it was");

      // Undo returns the kit unaligned; redo re-aligns it.
      expect(engine.undo(), "undo");
      expectEquals(rig.prop(mics[1], "align"), 0.0, "undone: mic 1 unaligned");
      expect(!rig.bprop(mics[2], "polarity"), "undone: mic 2 in polarity");
      expect(engine.redo(), "redo");
      expectEquals(rig.prop(mics[2], "align"), 613.0, "redone: mic 2 aligned");
      expect(rig.bprop(mics[2], "polarity"), "redone: mic 2 flipped");

      // The bypass: the facts stay, the render reads unaligned.
      expect(engine.toggleAlign(group), "toggleAlign");
      expect(rig.bprop(group, "alignBypass"), "published bypassed");
      expectEquals(rig.prop(mics[1], "align"), 97.0, "the fact stays under the bypass");
      {
        auto* m0 = engine.findNodeByUuidForTest(mics[0]);
        auto* m1 = engine.findNodeByUuidForTest(mics[1]);
        auto* stack = dynamic_cast<StackNode*>(engine.findNodeByUuidForTest(group));
        expect(stack != nullptr && stack->alignBypassed(), "the stack holds the bypass");
        // Rendered through the group (the bypass rides the context):
        // mic 1 no longer matches mic 0 at the same heard sample.
        const int64_t origin = (int64_t)rig.prop(mics[0], "origin");
        const auto a = test_utils::renderBlock(*m0, 512, origin);
        test_utils::renderBlock(*stack, 512, origin);  // the group renders both
        const auto raw = test_utils::renderBlock(*m1, 512, origin);  // standalone: in force
        int same = 0;
        for (int k = 0; k < 512; ++k) {
          if (std::abs(a.left[(size_t)k] - raw.left[(size_t)k]) <= 1e-5f) ++same;
        }
        expectEquals(same, 512, "standalone, mic 1 is still aligned (the bypass is the group's)");
      }
      expect(engine.toggleAlign(group), "toggleAlign back");
      expect(!rig.bprop(group, "alignBypass"), "in force again");
      expect(engine.undo() && rig.bprop(group, "alignBypass"), "undo re-bypasses");
      expect(engine.redo() && !rig.bprop(group, "alignBypass"), "redo");

      // setAlign: by hand, the cap, the identity.
      expect(engine.setAlign(mics[1], 100, true), "setAlign by hand");
      expectEquals(rig.prop(mics[1], "align"), 100.0, "set");
      expect(rig.bprop(mics[1], "polarity"), "and flipped");
      expect(!engine.setAlign(mics[1], 100, true), "the values it has: identity");
      expect(!engine.setAlign(mics[1], 100000, false), "past the 100 ms cap");
      expect(!engine.setAlign(root, 10, false), "the root is not a track");
      expect(!engine.setAlign(group, 10, false), "a group is not a track");
      expect(engine.undo(), "undo the hand edit");
      expectEquals(rig.prop(mics[1], "align"), 97.0, "back to the measured value");

      // A re-timed member is no longer one take: refused, and back.
      expect(engine.setTiming(mics[1], 1000), "re-time mic 1");
      expect(!engine.alignMics(group, "", 0, nullptr), "refused: not one take");
      expect(engine.undo(), "undo the re-time");
      expect(engine.alignMics(group, "", 0, &again) && !again.applied, "one take again, already aligned");

      // A chosen reference re-expresses every mic against it.
      expect(engine.alignMics(group, mics[2], 0, &report) && report.applied, "align to mic 2");
      expectEquals(rig.prop(mics[2], "align"), 0.0, "mic 2 is the reference now");
      expectEquals(rig.prop(mics[0], "align"), -613.0, "mic 0 pulled 613 later");
      expect(rig.bprop(mics[0], "polarity"), "mic 0 flipped relative to mic 2");
      expectEquals(rig.prop(mics[1], "align"), 97.0 - 613.0, "mic 1 against mic 2");
      expect(engine.undo(), "undo: back to mic 0 as reference");
      expectEquals(rig.prop(mics[2], "align"), 613.0, "mic 2 aligned again");

      // A NEW TAKE of the kit keeps the alignment (owner, 2026-11-04: the
      // room has not changed).
      expect(engine.newTake(group), "a new take of the kit");
      for (int i = 0; i < 4000 && !rig.bprop(mics[0], "isRecording"); ++i) rig.drive(512);
      rig.drive(65536);
      rig.settle();
      expectEquals(rig.prop(mics[0], "takes"), 2.0, "two takes");
      expectEquals(rig.prop(mics[1], "align"), 97.0, "the alignment stands on the new take");
      expect(rig.bprop(mics[2], "polarity"), "…polarity too");
    }

    beginTest("(d) the session round trip and the track template carry the facts");
    {
      const int64_t Q = 48000;
      StackNode root("SessionRoot", /*island_root=*/true);
      root.setQuantum(Q, 0);
      auto kit = std::make_unique<StackNode>("Kit");
      kit->setAlignBypassed(true);
      auto a = test_utils::loadedClip("Snare top", rate, 0, Q, 0.2f);
      auto b = test_utils::loadedClip("Snare bottom", rate, 0, Q, 0.3f);
      b->setAlign(14);
      b->setPolarity(true);
      auto c = test_utils::loadedClip("Room", rate, 0, Q, 0.1f);
      c->setAlign(-476);
      kit->addChild(std::move(a));
      kit->addChild(std::move(b));
      kit->addChild(std::move(c));
      // The template, before the kit moves into the root.
      const juce::var tpl = track_templates::capture(*kit, Q);
      root.addChild(std::move(kit));

      auto trip = test_utils::roundTrip(root, rate, "mic_align_roundtrip");
      expect(trip.loaded.ok, "load ok");
      expectEquals(trip.loaded.children.size(), (size_t)1, "the kit");
      auto* loaded_kit = dynamic_cast<StackNode*>(trip.loaded.children[0].get());
      expect(loaded_kit != nullptr && loaded_kit->alignBypassed(), "the bypass round-trips");
      if (loaded_kit != nullptr) {
        auto* la = dynamic_cast<ClipNode*>(loaded_kit->getChild(0));
        auto* lb = dynamic_cast<ClipNode*>(loaded_kit->getChild(1));
        auto* lc = dynamic_cast<ClipNode*>(loaded_kit->getChild(2));
        expect(la && la->align() == 0 && !la->polarity(), "the reference: nothing written, nothing read");
        expect(lb && lb->align() == 14 && lb->polarity(), "snare bottom: 14 samples, flipped");
        expect(lc && lc->align() == -476 && !lc->polarity(), "room: −476 samples");
      }

      // The template: milliseconds, landed at another rate.
      expect(tpl.getProperty("alignBypass", false), "the template carries the bypass");
      auto* kids = tpl.getProperty("children", juce::var()).getArray();
      expect(kids != nullptr && kids->size() == 3, "three mics in the template");
      if (kids != nullptr && kids->size() == 3) {
        expect(!(*kids)[0].hasProperty("alignMs"), "the reference writes no alignMs");
        expect(std::abs((double)(*kids)[1].getProperty("alignMs", 0.0) - 14000.0 / 48000.0) < 1e-9,
               "snare bottom: 0.2917 ms");
        expect((bool)(*kids)[1].getProperty("polarity", false), "…flipped");
      }
      auto built = track_templates::build(tpl, 44100.0);
      auto* built_kit = dynamic_cast<StackNode*>(built.get());
      expect(built_kit != nullptr && built_kit->alignBypassed(), "built: the bypass");
      if (built_kit != nullptr) {
        auto* bb = dynamic_cast<ClipNode*>(built_kit->getChild(1));
        auto* bc = dynamic_cast<ClipNode*>(built_kit->getChild(2));
        expect(bb && bb->align() == 13 && bb->polarity(), "14 @ 48k lands as 13 @ 44.1k, flipped");
        expect(bc && bc->align() == -437, "−476 @ 48k lands as −437 @ 44.1k");
      }
    }
  }
};

static MicAlignTests mic_align_tests;

}  // namespace celestrian
