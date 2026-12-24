/**
 * THE FITTING STOP (owner ruling 2026-12-22; timing::fitStopTarget, its
 * golden cases fit_stop_cases): a plain take lands on a length that fits
 * the frame it was performed against, so a stop never widens the frame
 * by accident. Field report: a 25.3Q bass over a 20Q drum loop committed
 * 26Q and the frame went to 260Q.
 *
 * End to end, through the engine:
 *   - a stop just past the cycle SNAPS BACK: the take keeps its tail
 *     (records on to the next whole Q) and loops the cycle; the frame
 *     stays; ONE undo removes the take and its loop;
 *   - a stop nearer the next multiple runs ON to it, no loop;
 *   - a take shorter than the cycle runs on to the next divisor.
 */

#include <juce_core/juce_core.h>

#include <memory>

#include "../src/audio_engine.h"
#include "test_utils.h"

namespace celestrian {

namespace {

using test_utils::driveEngine;
using test_utils::rootId;

constexpr int64_t kQ = 4096;

/** Arm a new clip, drive until it is CAPTURING (the arm waits for the
 * cycle's next boundary), drive exactly `length` more, stop, drive until
 * it commits; answers its uuid. */
juce::String recordExactly(AudioEngine& engine, int64_t length) {
  const juce::String id = test_utils::addNode(engine, "clip");
  engine.startRecordingInNode(id);
  for (int i = 0; i < 4000; ++i) {
    ClipNode* clip = test_utils::clipOf(engine, id);
    if (clip != nullptr && clip->isRecording() && !clip->isPendingStart())
      break;
    driveEngine(engine, 64, 64);
  }
  driveEngine(engine, length, 64);
  engine.stopRecordingInNode(id);
  for (int i = 0; i < 4000 && !test_utils::isClipCommitted(engine, id); ++i) {
    driveEngine(engine, 64, 64);
  }
  driveEngine(engine, 256, 64);  // the settle (reconcileTakes) runs
  return id;
}

int64_t frameOf(AudioEngine& engine) {
  return engine.findNodeByUuidForTest(rootId(engine))->getEffectivePeriod();
}

/** A 1Q definer and a 4Q loop: the frame every case records against.
 * Q is what the definer captured (a block past kQ); answers it. */
std::unique_ptr<AudioEngine> fourQFrame(juce::UnitTest& t, int64_t& Q) {
  auto engine = std::make_unique<AudioEngine>();
  recordExactly(*engine, kQ);  // the definer: Q
  Q = test_utils::rootProp(*engine, "quantum");
  t.expect(Q >= kQ && Q < kQ + 256, "Q is the definer's length");
  recordExactly(*engine, 4 * Q - Q / 3);  // 3.67Q over a 1Q cycle -> 4Q
  t.expectEquals(frameOf(*engine), 4 * Q, "the frame is 4Q");
  return engine;
}

}  // namespace

class FitStopTests : public juce::UnitTest {
 public:
  FitStopTests() : juce::UnitTest("Fitting stop", "Audio Engine") {}

  void runTest() override {
    beginTest(
        "a stop just past the cycle snaps back: tail kept, loop = "
        "the cycle, the frame stays, one undo takes both");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      const int64_t frame_before = frameOf(*engine);
      // 5.3Q over 4Q: 1.3Q past the cycle, 2.7Q short of 8Q.
      const juce::String id = recordExactly(*engine, 5 * Q + Q * 3 / 10);
      ClipNode* clip = test_utils::clipOf(*engine, id);
      expect(clip != nullptr && clip->getIntrinsicDuration() > 0, "committed");
      expectEquals(clip->getIntrinsicDuration(), 6 * Q,
                   "the tail is kept: recorded on to the next whole Q");
      expectEquals(clip->getLoopStart(), (int64_t)0, "the loop starts at 0");
      expectEquals(clip->getLoopEnd(), 4 * Q, "the loop is the cycle");
      expectEquals(frameOf(*engine), frame_before, "the frame stays 4Q");

      expect(engine->undo(), "undo");
      expect(test_utils::clipOf(*engine, id) == nullptr ||
                 test_utils::clipOf(*engine, id)->getIntrinsicDuration() == 0,
             "one undo removes the take");
      expectEquals(frameOf(*engine), frame_before, "the frame as before");
      expect(engine->redo(), "redo");
      clip = test_utils::clipOf(*engine, id);
      expect(clip != nullptr && clip->getLoopEnd() == 4 * Q,
             "redo brings the take back with its loop");
    }

    beginTest("a stop nearer the next multiple runs on to it, no loop");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      // 7Q over 4Q: 3Q past 4Q, 1Q short of 8Q.
      const juce::String id = recordExactly(*engine, 7 * Q);
      ClipNode* clip = test_utils::clipOf(*engine, id);
      expectEquals(clip->getIntrinsicDuration(), 8 * Q, "ran on to 8Q");
      expectEquals(clip->getLoopEnd(), (int64_t)0, "no loop");
      expectEquals(frameOf(*engine), 8 * Q, "the frame is 8Q: it fits");
    }

    beginTest("a take shorter than the cycle runs on to the next divisor");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      // 2.5Q over 4Q: the divisors are 1, 2, 4 -> 4Q.
      const juce::String id = recordExactly(*engine, 2 * Q + Q / 2);
      ClipNode* clip = test_utils::clipOf(*engine, id);
      expectEquals(clip->getIntrinsicDuration(), 4 * Q, "ran on to 4Q");
      expectEquals(clip->getLoopEnd(), (int64_t)0, "no loop");
      expectEquals(frameOf(*engine), 4 * Q, "the frame stays 4Q");
    }
  }
};

static FitStopTests fitStopTests;

}  // namespace celestrian
