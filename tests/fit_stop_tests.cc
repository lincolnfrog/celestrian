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
 *   - a take shorter than the cycle runs on to the next divisor;
 *   - unless it stopped just past one (owner ruling 2026-12-26): then it
 *     snaps back to the divisor it passed.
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

    beginTest(
        "a stop just past a divisor of the cycle snaps back to it: tail "
        "kept, the frame stays, one undo takes both");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      // 2.05Q over 4Q: a late press for 2Q, not a request for 4Q.
      const juce::String id = recordExactly(*engine, 2 * Q + Q / 20);
      ClipNode* clip = test_utils::clipOf(*engine, id);
      expectEquals(clip->getIntrinsicDuration(), 3 * Q,
                   "the tail is kept: recorded on to the next whole Q");
      expectEquals(clip->getLoopStart(), (int64_t)0, "the loop starts at 0");
      expectEquals(clip->getLoopEnd(), 2 * Q, "the loop is the 2Q passed");
      expectEquals(frameOf(*engine), 4 * Q, "the frame stays 4Q");

      expect(engine->undo(), "undo");
      expect(test_utils::clipOf(*engine, id) == nullptr ||
                 test_utils::clipOf(*engine, id)->getIntrinsicDuration() == 0,
             "one undo removes the take");
    }

    beginTest(
        "a second stop while PendingStop commits on the next block and "
        "snaps back to fit the frame");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      const int64_t frame_before = frameOf(*engine);
      const juce::String id = test_utils::addNode(*engine, "clip");
      engine->startRecordingInNode(id);
      for (int i = 0; i < 4000; ++i) {
        ClipNode* clip = test_utils::clipOf(*engine, id);
        if (clip != nullptr && clip->isRecording() && !clip->isPendingStart())
          break;
        driveEngine(*engine, 64, 64);
      }
      // 2.3Q over 4Q: first stop queues PendingStop targeting 4Q.
      driveEngine(*engine, 2 * Q + Q * 3 / 10, 64);
      engine->stopRecordingInNode(id);
      driveEngine(*engine, 64, 64);  // enters PendingStop
      ClipNode* clip = test_utils::clipOf(*engine, id);
      expect(clip != nullptr && clip->isAwaitingStop(), "in PendingStop");
      const int64_t len_before = clip->live_duration_samples.load();

      // Second stop commits on the very next block and snaps back to 2Q.
      engine->stopRecordingInNode(id);
      driveEngine(*engine, 64, 64);
      expect(test_utils::isClipCommitted(*engine, id),
             "committed on next block");
      driveEngine(*engine, 256, 64);  // reconcileTakes runs
      clip = test_utils::clipOf(*engine, id);
      expectEquals(clip->getIntrinsicDuration(), len_before,
                   "raw tail preserved at block top");
      expectEquals(clip->getLoopStart(), (int64_t)0);
      expectEquals(clip->getLoopEnd(), 2 * Q,
                   "snapped back to largest divisor <= L");
      expectEquals(frameOf(*engine), frame_before, "the frame stays 4Q");
    }

    beginTest(
        "a second stop before one full Q stays on-grid instead of committing "
        "an off-grid loop");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      const int64_t frame_before = frameOf(*engine);
      const juce::String id = test_utils::addNode(*engine, "clip");
      engine->startRecordingInNode(id);
      for (int i = 0; i < 4000; ++i) {
        ClipNode* clip = test_utils::clipOf(*engine, id);
        if (clip != nullptr && clip->isRecording() && !clip->isPendingStart())
          break;
        driveEngine(*engine, 64, 64);
      }
      // 0.7Q over 4Q: double-stop must not commit an off-grid 0.7Q take.
      driveEngine(*engine, Q * 7 / 10, 64);
      engine->stopRecordingInNode(id);
      driveEngine(*engine, 64, 64);
      engine->stopRecordingInNode(id);
      for (int i = 0; i < 4000 && !test_utils::isClipCommitted(*engine, id);
           ++i) {
        driveEngine(*engine, 64, 64);
      }
      driveEngine(*engine, 256, 64);
      ClipNode* clip = test_utils::clipOf(*engine, id);
      expectEquals(clip->getIntrinsicDuration(), Q, "landed cleanly on 1Q");
      expectEquals(clip->getLoopEnd(), (int64_t)0, "no loop needed");
      expectEquals(frameOf(*engine), frame_before, "the frame stays 4Q");
    }

    beginTest(
        "a multi-mic group snap-back loops the group, not individual clips");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      const int64_t frame_before = frameOf(*engine);
      const juce::String grp = test_utils::addNode(*engine, "stack");
      const juce::String c1 = test_utils::addNode(*engine, "clip", grp);
      const juce::String c2 = test_utils::addNode(*engine, "clip", grp);
      engine->startRecordingInNode(grp);
      for (int i = 0; i < 4000; ++i) {
        ClipNode* clip = test_utils::clipOf(*engine, c1);
        if (clip != nullptr && clip->isRecording() && !clip->isPendingStart())
          break;
        driveEngine(*engine, 64, 64);
      }
      // 5.3Q over 4Q: snaps back to 4Q.
      driveEngine(*engine, 5 * Q + Q * 3 / 10, 64);
      engine->stopRecordingInNode(grp);
      for (int i = 0; i < 4000 && !test_utils::isClipCommitted(*engine, c1);
           ++i) {
        driveEngine(*engine, 64, 64);
      }
      driveEngine(*engine, 256, 64);
      AudioNode* group_node = engine->findNodeByUuidForTest(grp);
      expect(group_node != nullptr);
      expectEquals(group_node->getLoopStart(), (int64_t)0);
      expectEquals(group_node->getLoopEnd(), 4 * Q, "group wears the loop");
      expectEquals(test_utils::clipOf(*engine, c1)->getLoopEnd(), (int64_t)0,
                   "child 1 has no separate loop");
      expectEquals(test_utils::clipOf(*engine, c2)->getLoopEnd(), (int64_t)0,
                   "child 2 has no separate loop");
      expectEquals(frameOf(*engine), frame_before, "the frame stays 4Q");
    }

    beginTest(
        "Auto-Pocket still runs on a take that snapped back (machine-authored "
        "loop is refined, not treated as a user edit)");
    {
      int64_t Q = 0;
      auto engine = fourQFrame(*this, Q);
      const juce::String id = test_utils::addNode(*engine, "clip");
      // Ask Pocket for a 4Q loop on a 6Q take (5.3Q -> commits 6Q, snaps
      // back to [0, 4Q)). Even if the silent take causes Pocket to refuse
      // or pick, startAutoPocket MUST run and publish a Pocket verdict
      // instead of skipping because storedMap().n > 0.
      engine->setPocket(id, true, 4);
      engine->startRecordingInNode(id);
      for (int i = 0; i < 4000; ++i) {
        ClipNode* clip = test_utils::clipOf(*engine, id);
        if (clip != nullptr && clip->isRecording() && !clip->isPendingStart())
          break;
        driveEngine(*engine, 64, 64);
      }
      // Feed a rhythmic pulse every Q so Pocket has real onsets to measure.
      const int64_t target = 5 * Q + Q * 3 / 10;
      for (int64_t done = 0; done < target; done += 64) {
        const bool hit = (done % Q) < 64;
        std::vector<float> buf(64, hit ? 0.8f : 0.0f);
        const float* in[1] = {buf.data()};
        float out0[64] = {};
        float* out[1] = {out0};
        engine->audioDeviceIOCallbackWithContext(in, 1, out, 1, 64, {});
      }
      engine->stopRecordingInNode(id);
      for (int i = 0; i < 4000 && !test_utils::isClipCommitted(*engine, id);
           ++i) {
        driveEngine(*engine, 64, 64);
      }
      driveEngine(*engine, 256, 64);  // reconcileTakes + startAutoPocket
      ClipNode* clip = test_utils::clipOf(*engine, id);
      expectEquals(clip->getLoopEnd(), 4 * Q, "snapped back initially");
      engine->finishPocketJobsForTest();
      expect(clip->pocketVerdict().isNotEmpty(),
             "Auto-Pocket ran despite the snap-back loop");
    }
  }
};

static FitStopTests fitStopTests;

}  // namespace celestrian
