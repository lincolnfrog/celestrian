/**
 * THE BAR COUNT (Q23, design_language.md §5): `setLoopBars(n)` says how
 * many Qs the loop that set Q holds, driven through the real engine with
 * the scenario harness's ramp input (tests/scenario_utils.h).
 *
 *   a sole take of 40 000, 4 bars → Q 10 000, nothing heard changes; the
 *   next take lands on a bar and may be one bar long;
 *   a count that does not divide the loop takes the samples left over off
 *   every loop alike, so what lined up still does.
 */

#include <juce_core/juce_core.h>

#include "../src/audio_engine.h"
#include "../src/clip_node.h"
#include "../src/session_io.h"
#include "../src/stack_node.h"
#include "scenario_utils.h"
#include "test_utils.h"

namespace celestrian {

using scenario::Island;
using scenario::posmod;
using scenario::seqPayload;

namespace {
constexpr int64_t L = 40000;

int publishedBars(Island& is) { return (int)is.rootProp("loopBars"); }

std::vector<float> rendered(Island& is, int64_t span) {
  std::vector<std::pair<int64_t, float>> out;
  is.drive(span, &out);
  std::vector<float> samples;
  for (const auto& [clock, value] : out) samples.push_back(value);
  return samples;
}
}  // namespace

class LoopBarsTests : public juce::UnitTest {
 public:
  LoopBarsTests()
      : juce::UnitTest("The bar count (Q23, setLoopBars)", "Definer") {}

  void expectGraph(Island& is, const juce::var& want,
                   const juce::String& label) {
    const juce::String diff =
        test_utils::firstDifference(want, test_utils::graphFacts(is.engine));
    expect(diff.isEmpty(), label + (diff.isEmpty() ? "" : " - " + diff));
  }

  /** Undo gives back `found`; redo gives back what stands now. */
  void expectOneStep(Island& is, const juce::var& found) {
    const juce::var made = test_utils::graphFacts(is.engine);
    is.engine.undo();
    expectGraph(is, found, "undone");
    is.engine.redo();
    expectGraph(is, made, "redone");
  }

  void runTest() override {
    beginTest("a count that divides the loop changes the grid alone");
    {
      Island is;
      const auto a = is.record(L);
      expectEquals(publishedBars(is), 1, "a first take is one bar");
      is.driveToCycleTop();
      const auto before = rendered(is, L);
      const juce::var found = test_utils::graphFacts(is.engine);
      const int64_t zero = is.zero();
      expect(is.engine.setLoopBars(4), "applied");
      expectEquals(is.Q(), L / 4, "Q is a bar");
      expectEquals(is.zero(), zero, "the zero stands");
      expectEquals(publishedBars(is), 4);
      expectEquals(is.dur(a), L, "the take is whole");
      expect(rendered(is, L) == before, "nothing heard changes");
      expectOneStep(is, found);
    }

    beginTest("takes land on bars, and a stop snaps to them");
    {
      Island is;
      const auto a = is.record(L);
      is.engine.setLoopBars(4);
      is.driveToPhase(L / 4);
      const auto b = is.record(L / 4);
      expectEquals(posmod(is.origin(b) - is.origin(a), L), L / 4,
                   "armed at the second bar");
      expectEquals(is.dur(b), L / 4, "one bar long");
      expectEquals(is.cycle(), L, "the first loop still closes the cycle");
      expectEquals(publishedBars(is), 4, "the count outlives the lock");
      is.engine.undo();
      expectEquals(is.Q(), L / 4, "undoing the take keeps the bars");
      expectEquals(publishedBars(is), 4);
    }

    beginTest("set after a second take: every loop stays coherent");
    {
      Island is;
      is.record(L);
      const auto b = is.record(3 * L);
      const juce::var found = test_utils::graphFacts(is.engine);
      expect(is.engine.setLoopBars(4));
      expectEquals(is.Q(), L / 4);
      expectEquals(is.dur(b), 3 * L);
      expectEquals(is.cycle(), 3 * L);
      expectOneStep(is, found);
    }

    beginTest("a count that does not divide shaves every loop alike");
    {
      Island is;
      const auto a = is.record(L);
      const auto b = is.record(3 * L);
      is.drive(7777);
      const juce::var found = test_utils::graphFacts(is.engine);
      expect(is.engine.setLoopBars(7));
      const int64_t to = L - L % 7;
      expectEquals(is.Q(), to / 7, "seven whole bars");
      expectEquals(is.dur(a), to);
      expectEquals(is.dur(b), 3 * to, "still three of the first loop");
      expectEquals(posmod(is.origin(a) - is.zero(), is.Q()), (int64_t)0,
                   "a on the grid");
      expectEquals(posmod(is.origin(b) - is.zero(), is.Q()), (int64_t)0,
                   "b on the grid");
      expectEquals(is.cycle(), 3 * to, "no lcm explosion");
      const auto pass = rendered(is, 3 * to);
      expect(rendered(is, 3 * to) == pass, "the island repeats exactly");
      expectOneStep(is, found);
    }

    beginTest("a seek between the shave and its undo carries the undo along");
    {
      Island is;
      const auto a = is.record(L);
      const auto b = is.record(3 * L);
      const int64_t a_place = is.origin(a) - is.zero();
      const int64_t b_place = is.origin(b) - is.zero();
      expect(is.engine.setLoopBars(7));
      expect(is.engine.seekTransport(1234));
      is.engine.undo();
      expectEquals(is.Q(), L);
      // The zero rode the shave, pinned at the clock: placements come back.
      expectEquals(is.origin(a) - is.zero(), a_place);
      expectEquals(is.origin(b) - is.zero(), b_place);
      expectEquals(is.dur(b), 3 * L);
    }

    beginTest("a song keeps its time, not its Q count");
    {
      Island is;
      is.record(L);
      is.engine.setSequence(is.rootId(), seqPayload({{2 * L}, {L}}));
      const juce::var found = test_utils::graphFacts(is.engine);
      expect(is.engine.setLoopBars(4));
      expectEquals(is.cycle(), 3 * L, "divided: the song stands");
      expectOneStep(is, found);
      expect(is.engine.setLoopBars(7));
      expectEquals(is.cycle(), 3 * (L - L % 7), "shaved with the loops");
      is.engine.undo();
      is.engine.undo();
      expectGraph(is, found, "both undone");
    }

    beginTest("a trim of the definer keeps the count, in whole samples");
    {
      Island is;
      const auto a = is.record(L);
      is.engine.setLoopBars(4);
      const juce::var found = test_utils::graphFacts(is.engine);
      expect(is.engine.setLoopPoints(a, 0, 30003));
      expectEquals(is.Q(), (int64_t)7500);
      expectEquals(is.iprop(a, "loopEnd"), (int64_t)30000,
                   "the end gives up what four bars leave over");
      expectEquals(publishedBars(is), 4);
      expectOneStep(is, found);
      expect(!is.engine.setLoopPoints(a, 0, 3), "no room for four bars");
      is.engine.setLoopPoints(a, 0, 0);
      expectEquals(is.Q(), L / 4, "cleared: the whole take, four bars");
    }

    beginTest("a hand-off starts over at one bar; emptying does too");
    {
      Island is;
      const auto a = is.record(L);
      is.engine.setLoopBars(4);
      const auto b = is.record(3 * L);
      expect(is.engine.setDefiner(b));
      expectEquals(is.Q(), 3 * L);
      expectEquals(publishedBars(is), 1);
      is.engine.undo();
      expectEquals(is.Q(), L / 4);
      expectEquals(publishedBars(is), 4);
      is.engine.deleteNode(b);
      expectEquals(publishedBars(is), 4, "the first loop alone again");
      is.engine.deleteNode(a);
      expectEquals(is.Q(), (int64_t)0);
      expectEquals(publishedBars(is), 1);
      is.record(L);
      expectEquals(is.Q(), L, "a new first take is one bar");
      for (int i = 0; i < 3; ++i) is.engine.undo();  // take, track, delete
      expectEquals(is.Q(), L / 4, "the delete undone");
      expectEquals(publishedBars(is), 4);
    }

    beginTest("the count is the count of the loop that sets Q now");
    {
      Island is;
      const auto a = is.record(L);
      is.engine.setLoopBars(4);
      is.record(L / 4);
      const juce::var found = test_utils::graphFacts(is.engine);
      is.engine.deleteNode(a);
      expectEquals(publishedBars(is), 1, "the one-bar loop is left");
      is.record(L / 4);
      expectEquals(publishedBars(is), 1, "a new take brings no old count back");
      expect(is.engine.setLoopBars(2));
      expectEquals(is.Q(), L / 8, "half of the bar that stood");
      for (int i = 0; i < 4; ++i) is.engine.undo();
      expectGraph(is, found, "all undone");
      expectEquals(publishedBars(is), 4);
    }

    beginTest("a bypassed window is not the loop the count divides");
    {
      Island is;
      is.record(L / 4);
      const auto b = is.record(L);
      is.engine.setLoopPoints(b, 0, L / 2);
      is.engine.toggleLoopWindow(b);
      expect(is.engine.setDefiner(b));
      expectEquals(is.Q(), L);
      expect(!is.engine.setLoopBars(1), "one bar already");
      expect(is.engine.setLoopBars(2));
      expectEquals(is.Q(), L / 2, "Q halves");
    }

    beginTest("a map over a song stays whole bars through a shave");
    {
      Island is;
      is.record(L);
      const auto group = is.createStack();
      is.record(L, group);
      is.engine.setSequence(group, seqPayload({{L}, {L}}));
      expect(is.engine.setSegments(
          group, scenario::mapOf({{6000, 14000}, {46000, 58000}})));
      expect(is.engine.setLoopBars(6));
      const int64_t period = is.nodePtr(group)->storedMap().period();
      expectEquals(period, 3 * is.Q(), "half the loop is three bars");
    }

    beginTest("a session keeps the count");
    {
      Island is;
      is.record(L);
      is.engine.setLoopBars(4);
      is.record(L / 4);
      const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                           .getNonexistentChildFile("loop_bars", ".cel");
      expect(session_io::save(*rootOf(is), 44100.0, dir), "saved");
      const auto loaded = session_io::load(dir, 44100.0, 0);
      expectEquals(loaded.loop_bars, 4);
      expectEquals(loaded.q_samples, L / 4);
      dir.deleteRecursively();
    }

    beginTest("refusals change nothing");
    {
      Island is;
      expect(!is.engine.setLoopBars(4), "no Q yet");
      is.record(L);
      is.engine.setLoopBars(2);
      const auto b = is.record(L / 2);
      const juce::var found = test_utils::graphFacts(is.engine);
      for (const double count : {2.0, 0.0, -1.0, 1.5, 1000.0}) {
        expect(!is.engine.setLoopBars(count), juce::String(count));
      }
      expect(!is.engine.setLoopBars(3), "b would be a bar and a half");
      expectGraph(is, found, "untouched");
      expect(is.engine.setLoopBars(4), "halving Q always fits");
      expectEquals(is.dur(b), L / 2);
      const auto c = is.createClip();
      is.engine.startRecordingInNode(c);
      expect(!is.engine.setLoopBars(8), "a take is live");
    }
  }

 private:
  static StackNode* rootOf(Island& is) {
    return dynamic_cast<StackNode*>(is.nodePtr(is.rootId()));
  }
};

static LoopBarsTests loop_bars_tests;

}  // namespace celestrian
