/**
 * SEQUENCER RECORD (docs/sequencer.md §17, station.md §3): performing on
 * a stack's pads writes its song. Driven through the real engine with the
 * ramp input of scenario_utils.h, so what is heard is checked sample by
 * sample — first of all the mode's one promise, that a song played from
 * its top is the performance again.
 */

#include <juce_core/juce_core.h>

#include <functional>
#include <map>
#include <vector>

#include "../src/audio_engine.h"
#include "../src/live_song.h"
#include "../src/sequence.h"
#include "../src/stack_node.h"
#include "scenario_utils.h"
#include "test_utils.h"

namespace celestrian {

using scenario::BLOCK;
using scenario::GATE_FADE;
using scenario::Island;
using scenario::posmod;
using scenario::seqPayload;

namespace {
constexpr int64_t Q = 20000;

using Samples = std::vector<std::pair<int64_t, float>>;

StackNode* stackOf(Island& is, const juce::String& id = "") {
  return dynamic_cast<StackNode*>(is.nodePtr(id.isEmpty() ? is.rootId() : id));
}

/** Drive with the host polling after every block, as the app runs: the
 * live step grows in the poll. */
void play(Island& is, int64_t span, Samples* out = nullptr) {
  while (span > 0) {
    const int64_t n = std::min<int64_t>(span, BLOCK);
    is.drive(n, out);
    is.engine.tick();
    span -= n;
  }
}

/** Where the stack's clock stands from its song's top. */
int64_t place(Island& is, const juce::String& id = "") {
  const StackNode* stack = stackOf(is, id);
  const int64_t zero =
      stack->isAnchored() ? stack->origin_samples.load() : is.zero();
  return is.clock - zero;
}

/** Drive until the song position is `to`. */
void playTo(Island& is, int64_t to, Samples* out = nullptr,
            const juce::String& id = "") {
  play(is, to - place(is, id), out);
}

/** The gates of `child` over the steps, as a string of 1s and 0s. */
juce::String gates(Island& is, const juce::String& child,
                   const juce::String& id = "") {
  const Sequence* song = stackOf(is, id)->sequencePtr();
  juce::String out;
  if (song == nullptr) return out;
  for (int i = 0; i < song->numSteps(); ++i)
    out << (song->on(song->maskFor(child), i) ? "1" : "0");
  return out;
}

/** The lengths of the steps, in Qs. */
juce::String lengths(Island& is, const juce::String& id = "") {
  const Sequence* song = stackOf(is, id)->sequencePtr();
  juce::StringArray out;
  if (song != nullptr)
    for (const auto& step : song->steps)
      out.add(step.len % Q == 0 ? juce::String(step.len / Q)
                                : juce::String(step.len) + "smp");
  return out.joinIntoString(" ");
}

/** Record a take of `len` starting at the next bar line, polling. */
juce::String take(Island& is, int64_t len, Samples* out = nullptr,
                  const juce::String& parent = "") {
  const juce::String id = is.createClip(parent);
  is.engine.startRecordingInNode(id);
  while (!is.bprop(id, "isRecording")) play(is, BLOCK, out);
  const int64_t live = is.iprop(id, "duration");
  const bool first = is.Q() <= 0;
  is.captured[id] = is.clock - live;
  play(is, len - live - (first ? 0 : BLOCK), out);
  is.engine.stopRecordingInNode(id, /*free=*/true);
  while (is.anyHot()) play(is, BLOCK, out);
  return id;
}
}  // namespace

class SongRecordTests : public juce::UnitTest {
 public:
  SongRecordTests() : juce::UnitTest("Sequencer Record", "SongRecord") {}

  /** THE PROMISE: play the song from its top and compare every sample to
   * what was heard at the same place as it was performed. A take sounds
   * on the replay where it was being recorded, so its own samples are
   * added there. */
  void expectReplays(Island& is, const Samples& performed, int64_t top,
                     const std::vector<juce::String>& takes,
                     const juce::String& label, int64_t at_least = 20 * Q) {
    is.refresh();
    const std::map<juce::String, Island::ClipFacts> clips = is.cache;
    expect(is.engine.playSequence(is.rootId()), label + ": plays from the top");
    const int64_t base = is.clock;
    expectEquals(place(is), (int64_t)0, label + ": the top");
    std::map<int64_t, float> heard;
    for (const auto& [t, v] : performed) heard[t - top] = v;
    const int64_t length = stackOf(is)->sequencePtr()->total;
    Samples out;
    play(is, length, &out);
    int bad = 0, compared = 0;
    for (const auto& [t, v] : out) {
      const int64_t p = t - base;
      const auto it = heard.find(p);
      // The song wraps where the performance stopped: the ramp out of the
      // last bar line, and the start-up fade, are the replay's own.
      if (it == heard.end() || p < BLOCK || p >= length - GATE_FADE) continue;
      float want = it->second;
      bool skip = false;
      for (const auto& id : takes) {
        const auto& clip = clips.at(id);
        const int64_t began = clip.captured - top;
        if (p >= began && p < began + clip.dur + BLOCK) {
          // The gate opens on the take's own first sample: its ramp.
          if (p < began + GATE_FADE || p >= began + clip.dur - BLOCK) {
            skip = true;
          } else {
            want += scenario::rampAt(clip.captured + (p - began));
          }
        }
      }
      if (skip) continue;
      ++compared;
      if (std::abs(want - v) > 3.0e-7f && bad++ < 3)
        logMessage(label + ": at " + juce::String((double)p / Q, 4) +
                   "Q want " + juce::String(want, 7) + " got " +
                   juce::String(v, 7));
    }
    expect(compared > at_least,
           label + ": compared " + juce::String(compared) + " samples");
    expectEquals(bad, 0, label);
  }

  void runTest() override {
    beginTest(
        "StepMask: bits past 64 hold, and a plain number reads as the "
        "low 64");
    {
      StepMask mask = uint64_t{0b101};
      expect(mask.test(0) && !mask.test(1) && mask.test(2), "the low bits");
      expect(!mask.test(200), "the rest are off");
      mask.set(200, true);
      expect(mask.test(200) && !mask.test(199), "one far bit");
      expect(StepMask::all().test(255), "all of them");
      expect(StepMask::below(70).test(69) && !StepMask::below(70).test(70),
             "below n");
      expect(StepMask{}.none() && !mask.none(), "none");
    }

    beginTest(
        "openStepAt: cuts the step that is live there, lengthens a song "
        "that ends before it, and opens nothing twice");
    {
      Sequence song;
      song.steps.resize(1);
      song.steps[0].len = 4 * Q;
      song.gates.push_back({"a", uint64_t{0}});
      song.finalize();
      expectEquals(song.openStepAt(2 * Q, Q), 1, "a second step");
      expectEquals(song.steps[0].len, 2 * Q, "the first ends there");
      expect(!song.on(song.maskFor("a"), 1), "it takes the gates over");
      expectEquals(song.openStepAt(2 * Q, Q), 1, "the same step");
      expectEquals(song.numSteps(), 2, "nothing opened");
      expectEquals(song.openStepAt(9 * Q, Q), 2, "past the end");
      expectEquals(song.steps[1].len, 7 * Q, "the last step reaches it");
      expectEquals(song.openStepAt(-Q, Q), -1, "never above the top");
    }

    beginTest(
        "a stack with nothing in it waits: the first take starts the "
        "song, each later take opens a step it is on from");
    {
      Island is;
      const juce::String root = is.rootId();
      expect(is.engine.setSequenceRecord(root, true), "Record on");
      expect(stackOf(is)->songRecord() == SongRecord::WAITING, "waiting");
      expect((bool)is.state().getProperty("songWaiting", false), "published");
      const juce::String c1 = take(is, Q);
      expect(stackOf(is)->songRecord() == SongRecord::WRITING, "writing");
      expect(stackOf(is)->activeSequence() == nullptr, "the song is not on");
      expectEquals(is.cycle(), Q, "the island is still the jam");
      expectEquals(is.state()["sequence"]["live"].toString(),
                   juce::String("writing"), "published");
      const int64_t top = is.origin(c1);
      expectEquals(stackOf(is)->origin_samples.load(), top,
                   "the song's top is the first take's");
      const juce::String c2 = take(is, 4 * Q);
      const int64_t began = (is.captured[c2] - top) / Q;
      expectEquals(gates(is, c1), juce::String("11"), "the first plays on");
      expectEquals(gates(is, c2), juce::String("01"), "on from its take");
      expectEquals((int64_t)stackOf(is)->sequencePtr()->steps[0].len, began * Q,
                   "the first step ends where the take began");
      // The live step is whole bars, the one in progress included.
      const int64_t total = stackOf(is)->sequencePtr()->total;
      expectEquals(total % Q, (int64_t)0, "whole bars");
      expect(total > place(is) && total - place(is) <= Q, "to the bar ahead");
    }

    beginTest(
        "a pad lands on the next bar line; the presses before one line "
        "are one step, and one pressed back is none");
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      const juce::String c1 = take(is, Q);
      const juce::String c2 = take(is, 2 * Q);
      const juce::String c3 = take(is, 2 * Q);
      const int steps = stackOf(is)->sequencePtr()->numSteps();
      playTo(is, 12 * Q + 700);
      expect(is.engine.pressPad(is.rootId(), c2, false), "pressed");
      expect(is.engine.pressPad(is.rootId(), c1, false), "and another");
      expectEquals(stackOf(is)->sequencePtr()->numSteps(), steps + 1,
                   "one step");
      expectEquals(stackOf(is)->sequencePtr()->lastStart(), 13 * Q,
                   "on the bar line ahead");
      const juce::var landing = is.state()["sequence"]["landing"];
      expectEquals(landing.size(), 2, "two are about to switch");
      Samples out;
      play(is, 2 * Q, &out);
      is.refresh();
      int bad = 0;
      for (const auto& [t, v] : out) {
        const int64_t from_line = (t - (is.clock - place(is))) - 13 * Q;
        if (std::abs(from_line) <= GATE_FADE) continue;
        const float want =
            is.loopVal(c3, t) +
            (from_line < 0 ? is.loopVal(c1, t) + is.loopVal(c2, t) : 0.0f);
        if (std::abs(v - want) > 3.0e-7f) ++bad;
      }
      expectEquals(bad, 0, "both go silent on the line, not before");
      expectEquals(is.state()["sequence"]["landing"].size(), 0, "landed");

      const int now = stackOf(is)->sequencePtr()->numSteps();
      expect(!is.engine.pressPad(is.rootId(), c1, false),
             "it is off: no press");
      expect(is.engine.pressPad(is.rootId(), c1, true), "on");
      expect(is.engine.pressPad(is.rootId(), c1, false), "and back");
      expectEquals(stackOf(is)->sequencePtr()->numSteps(), now, "no step");
      expect(!is.engine.pressPad(is.rootId(), "nobody", false),
             "no such child");
    }

    beginTest(
        "THE PROMISE: a performed song plays back from its top as it was "
        "performed, and says so again after save and load");
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      Samples live;
      const juce::String c1 = take(is, Q, &live);
      const juce::String c2 = take(is, 4 * Q, &live);
      const juce::String c3 = take(is, 3 * Q, &live);
      const auto at = [&](int64_t bar, const juce::String& child, bool on) {
        playTo(is, bar * Q - 7000, &live);
        expect(is.engine.pressPad(is.rootId(), child, on), "pressed");
      };
      at(20, c1, false);
      at(23, c2, false);
      at(23, c1, true);
      at(25, c3, false);
      at(26, c2, true);
      at(29, c1, false);
      at(29, c3, true);
      playTo(is, 33 * Q - 3000, &live);
      const int64_t top = is.clock - place(is);
      expect(is.engine.setSequenceRecord(is.rootId(), false), "Record off");
      expectEquals(stackOf(is)->sequencePtr()->total, 33 * Q,
                   "ends on the bar line ahead");
      expect(!is.engine.setSequenceRecord(is.rootId(), false), "already off");
      expectReplays(is, live, top, {c1, c2, c3}, "from its top");
      expect(stackOf(is)->activeSequence() != nullptr, "the song is on");
      expectEquals(is.cycle(), 33 * Q, "and is the island's cycle");

      const juce::File dir =
          juce::File::getSpecialLocation(juce::File::tempDirectory)
              .getNonexistentChildFile("song_record", "");
      const juce::String before = lengths(is) + "|" + gates(is, c1) + "|" +
                                  gates(is, c2) + "|" + gates(is, c3);
      expect(is.engine.saveSession(dir.getFullPathName()), "saved");
      expect(is.engine.loadSession(dir.getFullPathName()), "loaded");
      expectEquals(lengths(is) + "|" + gates(is, c1) + "|" + gates(is, c2) +
                       "|" + gates(is, c3),
                   before, "the same song");
      dir.deleteRecursively();
    }

    beginTest(
        "Record off goes on sounding as it did; play from the top, a "
        "pause or an edit ends that");
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      const juce::String c1 = take(is, Q);
      const juce::String c2 = take(is, 2 * Q);
      playTo(is, 9 * Q + 100);
      is.engine.pressPad(is.rootId(), c1, false);
      playTo(is, 12 * Q + 100);
      is.engine.setSequenceRecord(is.rootId(), false);
      expect(stackOf(is)->songRecord() == SongRecord::HOLDING, "holding");
      Samples out;
      play(is, 6 * Q, &out);
      is.refresh();
      int bad = 0;
      for (const auto& [t, v] : out)
        if (std::abs(v - is.loopVal(c2, t)) > 2.0e-7f) ++bad;
      expectEquals(bad, 0, "the last step plays on, past the song's end");
      expectEquals(lengths(is).getTrailingIntValue(), 3, "but writes no more");
      expect(!is.engine.pressPad(is.rootId(), c1, true), "pads are off");
      is.engine.togglePlayback();
      expect(stackOf(is)->songRecord() == SongRecord::OFF, "a pause ends it");
      expect(stackOf(is)->activeSequence() != nullptr, "the song is back");
    }

    beginTest(
        "Record on again writes on from the song's end, with the loops "
        "where they stood and what sounds unbroken");
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      Samples live;
      const juce::String c1 = take(is, Q, &live);
      const juce::String c2 = take(is, 4 * Q, &live);
      playTo(is, 10 * Q + 100, &live);
      is.engine.pressPad(is.rootId(), c1, false);
      playTo(is, 13 * Q + 100, &live);
      is.engine.setSequenceRecord(is.rootId(), false);
      const int64_t length = stackOf(is)->sequencePtr()->total;
      expectEquals(length, 14 * Q, "14 bars");
      play(is, 5 * Q + 300);  // holding, off the song's end
      const int64_t phase = posmod(is.clock - is.origin(c2), 4 * Q);
      expect(is.engine.setSequenceRecord(is.rootId(), true), "on again");
      expectEquals(posmod(is.engine.transportClock() - is.origin(c2), 4 * Q),
                   phase, "nothing moved in the room");
      is.clock = is.engine.transportClock();
      expect(place(is) >= length - Q && place(is) < length + 4 * Q,
             "at the song's end, " + juce::String((double)place(is) / Q));
      const int steps = stackOf(is)->sequencePtr()->numSteps();
      Samples more;
      playTo(is, 22 * Q - 5000, &more);
      expect(is.engine.pressPad(is.rootId(), c1, true), "a pad");
      playTo(is, 25 * Q - 5000, &more);
      expectEquals(stackOf(is)->sequencePtr()->numSteps(), steps + 1,
                   "going on opened no step of its own");
      const int64_t top = is.clock - place(is);
      is.engine.setSequenceRecord(is.rootId(), false);
      // Everything from the second stretch replays as it was heard.
      expectReplays(is, more, top, {}, "the second stretch", 8 * Q);
    }

    beginTest(
        "Record over a finished song goes on from its end, from the "
        "gates sounding as it is switched on");
    {
      Island is;
      const juce::String c1 = is.record(Q);
      const juce::String c2 = is.record(2 * Q);
      is.engine.setSequence(
          is.rootId(), seqPayload({{4 * Q}, {4 * Q}},
                                  {{c1, {true, false}}, {c2, {false, true}}}));
      is.driveToCycleTop();
      is.drive(Q);
      const int64_t zero = is.zero();
      expect(is.engine.setSequenceRecord(is.rootId(), true), "Record on");
      is.clock = is.engine.transportClock();
      expect(place(is) >= 7 * Q && place(is) <= 9 * Q, "at the song's end");
      expectEquals(posmod(is.clock - zero, 2 * Q), Q, "loops where they were");
      Samples out;
      play(is, 100, &out);
      is.refresh();
      expect(std::abs(out.back().second - is.loopVal(c1, out.back().first)) <
                 3.0e-7f,
             "still the first step's sound");
    }

    beginTest(
        "Record over loops with no song starts one at the phrase top, "
        "everything on");
    {
      Island is;
      const juce::String c1 = is.record(Q);
      const juce::String c2 = is.record(4 * Q);
      is.driveToCycleTop();
      is.drive(2 * Q + 500);
      const int64_t before = is.engine.transportClock();
      expect(is.engine.setSequenceRecord(is.rootId(), true), "Record on");
      is.clock = is.engine.transportClock();
      expectEquals(posmod(is.clock - before, 4 * Q), (int64_t)0,
                   "nothing moved");
      expectEquals(gates(is, c1) + gates(is, c2), juce::String("11"),
                   "one step, all on");
      expectEquals(place(is), 2 * Q + 500, "from the phrase's top");
      expect(is.engine.canUndo(), "the new song is an undo step");
      is.engine.undo();
      expect(stackOf(is)->sequencePtr() == nullptr, "undone: no song");
      expect(stackOf(is)->songRecord() == SongRecord::OFF, "and not writing");
    }

    beginTest(
        "undo takes a take and its step back together, and a press by "
        "itself; the performance goes on");
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      const juce::String c1 = take(is, Q);
      const juce::String c2 = take(is, 2 * Q);
      playTo(is, 9 * Q + 100);
      is.engine.pressPad(is.rootId(), c1, false);
      play(is, 2 * Q);
      is.engine.undo();
      expectEquals(gates(is, c1), juce::String("11"), "the press undone");
      expect(stackOf(is)->songRecord() == SongRecord::WRITING, "still writing");
      Samples out;
      play(is, 2 * Q, &out);
      is.refresh();
      expect(std::abs(out.back().second - is.loopVal(c1, out.back().first) -
                      is.loopVal(c2, out.back().first)) < 3.0e-7f,
             "it sounds again");
      is.engine.redo();
      expectEquals(gates(is, c1), juce::String("110"), "redone");
      is.engine.undo();
      is.engine.undo();
      expectEquals(is.dur(c2), (int64_t)0, "the take is gone");
      expectEquals(stackOf(is)->sequencePtr()->numSteps(), 1, "with its step");
      is.engine.undo();  // the empty clip it was recorded into
      is.engine.undo();
      expect(stackOf(is)->sequencePtr() == nullptr, "the song with the first");
      expect(stackOf(is)->songRecord() == SongRecord::WAITING,
             "waiting for a first take again");
      is.engine.redo();
      expect(stackOf(is)->songRecord() == SongRecord::WRITING, "and back");
      expectEquals(gates(is, c1), juce::String("1"), "with its song");
      is.engine.redo();
      is.engine.redo();
      expectEquals(gates(is, c2), juce::String("01"), "and the second take");
    }

    beginTest("undoing a press after the performance leaves the song's end");
    {
      Island is;
      const juce::String c1 = is.record(Q);
      const juce::String c2 = is.record(2 * Q);
      is.driveToCycleTop();
      is.engine.setSequenceRecord(is.rootId(), true);
      playTo(is, 4 * Q + 100);
      is.engine.pressPad(is.rootId(), c1, false);
      playTo(is, 12 * Q - 100);
      is.engine.setSequenceRecord(is.rootId(), false);
      expectEquals(lengths(is), juce::String("5 7"), "two steps, 12 bars");
      is.engine.undo();
      expectEquals(lengths(is), juce::String("12"), "one step, 12 bars");
      is.engine.redo();
      expectEquals(lengths(is), juce::String("5 7"), "and back");
      juce::ignoreUnused(c2);
    }

    beginTest(
        "a pad pressed under a live take lands; the take still opens "
        "its step where it began");
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      Samples live;
      const juce::String c1 = take(is, Q, &live);
      const juce::String c2 = take(is, 2 * Q, &live);
      const juce::String c3 = is.createClip();
      is.engine.startRecordingInNode(c3);
      while (!is.bprop(c3, "isRecording")) play(is, BLOCK, &live);
      is.captured[c3] = is.clock - is.iprop(c3, "duration");
      const int64_t top = is.clock - place(is);
      const int64_t began = is.captured[c3] - top;
      playTo(is, began + Q + 900, &live);
      expect(is.engine.pressPad(is.rootId(), c1, false), "a pad, mid-take");
      expect(!is.engine.setSequenceRecord(is.rootId(), false),
             "Record stays on under a take");
      playTo(is, began + 4 * Q - BLOCK, &live);
      is.engine.stopRecordingInNode(c3, true);
      while (is.anyHot()) play(is, BLOCK, &live);
      expectEquals(is.dur(c3), 4 * Q, "the take's length is its own");
      const Sequence* song = stackOf(is)->sequencePtr();
      expectEquals(song->bounds[2], began, "a step where the take began");
      expectEquals(song->bounds[3], began + 2 * Q, "and one for the pad");
      expectEquals(gates(is, c3), juce::String("0011"), "on from its take");
      expectEquals(gates(is, c1), juce::String("1110"), "the pad stands");
      playTo(is, began + 9 * Q, &live);
      is.engine.setSequenceRecord(is.rootId(), false);
      expectReplays(is, live, top, {c1, c2, c3}, "from its top", 10 * Q);
    }

    beginTest(
        "the same performance in other block sizes writes and sounds "
        "the same");
    {
      const auto perform = [&](int block, Samples& out) {
        Island is;
        const juce::String c1 = is.record(Q);
        const juce::String c2 = is.record(2 * Q);
        is.driveToCycleTop();
        is.engine.setSequenceRecord(is.rootId(), true);
        is.clock = is.engine.transportClock();
        const int64_t top = is.clock - place(is);
        const auto to = [&](int64_t p) {
          while (is.clock - top < p) {
            is.drive(std::min<int64_t>(block, p - (is.clock - top)), &out);
            is.engine.tick();
          }
        };
        to(3 * Q + 5000);
        is.engine.pressPad(is.rootId(), c1, false);
        to(5 * Q + 5000);
        is.engine.pressPad(is.rootId(), c1, true);
        is.engine.pressPad(is.rootId(), c2, false);
        to(8 * Q);
        for (auto& [t, v] : out) t -= top;
        return lengths(is) + "|" + gates(is, c1) + "|" + gates(is, c2);
      };
      Samples a, b;
      expectEquals(perform(BLOCK, a), perform(37, b), "the same song");
      int bad = 0;
      for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        if (a[i].first != b[i].first ||
            std::abs(a[i].second - b[i].second) > 1.0e-6f)
          ++bad;
      expectEquals(bad, 0, "the same sound");
    }

    beginTest(
        "a group's own song is written while the rest of the island "
        "plays on");
    {
      Island is;
      const juce::String out_clip = is.record(Q);
      const juce::String group = is.createStack();
      const juce::String g1 = is.record(2 * Q, group);
      const juce::String g2 = is.record(4 * Q, group);
      expect(is.engine.setSequenceRecord(group, true), "Record on the group");
      is.clock = is.engine.transportClock();
      playTo(is, 9 * Q + 100, nullptr, group);
      expect(is.engine.pressPad(group, g1, false), "a pad");
      expect(!is.engine.pressPad(group, out_clip, false), "not its child");
      playTo(is, 11 * Q, nullptr, group);
      Samples out;
      play(is, 4 * Q, &out);
      is.refresh();
      int bad = 0;
      for (const auto& [t, v] : out)
        if (std::abs(v - is.loopVal(out_clip, t) - is.loopVal(g2, t)) > 3.0e-7f)
          ++bad;
      expectEquals(bad, 0, "only its own child went silent");
      expectEquals(gates(is, g1, group), juce::String("10"), "two steps");
      expectEquals(stackOf(is, group)->sequencePtr()->bounds[1], 10 * Q,
                   "on the group's bar line");
      expect(is.engine.setSequenceRecord(group, false), "off");
      expect(is.engine.playSequence(group), "from the top");
      is.clock = is.engine.transportClock();
      expectEquals(place(is, group), (int64_t)0, "at the group's own top");
    }

    beginTest(
        "what would move the song under the performer is refused while "
        "it is written; mute and the fader are not part of it");
    {
      Island is;
      const juce::String c1 = is.record(Q);
      const juce::String c2 = is.record(4 * Q);
      const juce::String group = is.createStack();
      is.record(2 * Q, group);
      const juce::String root = is.rootId();
      is.engine.setSequenceRecord(root, true);
      expect(!is.engine.setSequenceRecord(group, true), "one song at a time");
      expect(!is.engine.setSequence(root, seqPayload({{Q}, {Q}})), "the grid");
      expect(!is.engine.seekTransport(Q), "a seek");
      expect(!is.engine.toggleSequence(root), "bypass");
      expect(!is.engine.auditionStep(root, 0), "a step loop");
      is.window(root, 0, 2 * Q);
      expectEquals(is.iprop(root, "loopEnd"), (int64_t)0, "a loop region");
      const int steps = stackOf(is)->sequencePtr()->numSteps();
      is.engine.toggleMute(c2);
      is.engine.toggleSolo(c1);
      expectEquals(stackOf(is)->sequencePtr()->numSteps(), steps,
                   "a mute writes nothing");
      is.engine.toggleMute(c2);
      is.engine.toggleSolo(c1);
      is.engine.setSequenceRecord(root, false);
      expect(is.engine.setSequence(root, seqPayload({{Q}, {Q}})),
             "once it is off the grid takes edits");
      expect(stackOf(is)->activeSequence() != nullptr ||
                 stackOf(is)->songRecord() == SongRecord::HOLDING,
             "the song stands");

      is.engine.setSequence(root,
                            seqPayload({{Q, false, {1}}, {Q, false, {0}}}));
      if (const Sequence* song = stackOf(is)->sequencePtr();
          song != nullptr && !song->isPlainLoop())
        expect(!is.engine.setSequenceRecord(root, true), "a song with arrows");
      is.engine.setSequence(root, juce::var());
      is.window(root, 0, 2 * Q);
      expect(!is.engine.setSequenceRecord(root, true), "under a loop region");
    }

    beginTest(
        "a one-shot recorded under Record sounds once, where it was "
        "played");
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      const juce::String c1 = take(is, Q);
      const juce::String c2 = take(is, 2 * Q);
      is.engine.setPeriodSource(c2, PeriodSource::CONTEXT_CYCLE);
      Samples out;
      play(is, 8 * Q, &out);
      is.refresh();
      int bad = 0;
      for (const auto& [t, v] : out)
        if (std::abs(v - is.loopVal(c1, t)) > 2.0e-7f) ++bad;
      expect(is.sprop(c2, "periodSource") == "context", "it is a one-shot");
      expectEquals(bad, 0, "it does not come round");
    }

    beginTest("a song past 64 steps holds, up to 256");
    {
      Island is;
      const juce::String c1 = is.record(Q);
      is.record(Q);
      is.engine.setSequenceRecord(is.rootId(), true);
      is.clock = is.engine.transportClock();
      bool on = true;
      for (int i = 0; i < 260; ++i) {
        const int64_t next = (place(is) / Q + 1) * Q + 600;
        playTo(is, next);
        on = !on;
        const bool pressed = is.engine.pressPad(is.rootId(), c1, on);
        if (!pressed) break;
      }
      expectEquals(stackOf(is)->sequencePtr()->numSteps(), Sequence::kMaxSteps,
                   "as many as it holds");
      expectEquals(gates(is, c1).substring(98, 102), juce::String("1010"),
                   "each with its own gates");
      expect(stackOf(is)->sequencePtr()->isPlainLoop(), "a song that loops");
    }

    beginTest(
        "deleting the performing group, or its last track, leaves "
        "nothing on air");
    {
      Island is;
      is.record(Q);
      const juce::String group = is.createStack();
      const juce::String g1 = is.record(2 * Q, group);
      is.engine.setSequenceRecord(group, true);
      is.engine.deleteNode(group);
      play(is, Q);
      is.engine.undo();
      play(is, Q);
      expect(stackOf(is, group)->songRecord() == SongRecord::OFF,
             "it came back off");
      expect(stackOf(is, group)->liveGates() == nullptr, "with no gates");
      expect(is.dur(g1) > 0, "its track stands");
      expect(is.engine.setSequenceRecord(is.rootId(), true),
             "another song can be written");
    }

    beginTest("Q stands while a song is written, and ends one that is held");
    {
      Island is;
      const juce::String c1 = is.record(Q);
      const juce::String c2 = is.record(4 * Q);
      is.driveToCycleTop();
      is.engine.setSequenceRecord(is.rootId(), true);
      playTo(is, 2 * Q + 500);
      const juce::String written = lengths(is);
      expect(!is.engine.setDefiner(c2), "no hand-off of Q");
      expect(!is.engine.setLoopBars(4), "no new bar count");
      expectEquals(is.Q(), Q, "Q stands");
      expectEquals(lengths(is), written, "and the song with it");
      is.engine.setSequenceRecord(is.rootId(), false);
      expect(stackOf(is)->songRecord() == SongRecord::HOLDING, "held");
      expect(is.engine.setDefiner(c2), "the hand-off goes through");
      expect(stackOf(is)->songRecord() == SongRecord::OFF, "and ends it");
      juce::ignoreUnused(c1);
    }
    {
      Island is;
      is.engine.setSequenceRecord(is.rootId(), true);
      const juce::String c1 = take(is, 4 * Q);
      expect(!is.engine.setLoopPoints(c1, 0, 2 * Q), "the first loop's trim");
      expectEquals(is.Q(), 4 * Q, "Q stands");
    }

    beginTest("undoing what the song stands on ends the performance");
    {
      // The bypass Record lifted.
      Island is;
      is.record(Q);
      is.record(4 * Q);
      is.engine.setSequence(is.rootId(), seqPayload({{4 * Q}, {4 * Q}}));
      is.engine.toggleSequence(is.rootId());
      is.engine.setSequenceRecord(is.rootId(), true);
      play(is, Q);
      expect(is.engine.undo(), "the bypass comes back");
      expect(stackOf(is)->isSequenceBypassed(), "bypassed");
      expect(stackOf(is)->songRecord() == SongRecord::OFF, "nothing written");
      expect(stackOf(is)->liveGates() == nullptr, "nothing on air");
    }
    {
      // The Q the song was resumed in.
      Island is;
      is.record(Q);
      const juce::String c2 = is.record(4 * Q);
      is.engine.setSequence(is.rootId(), seqPayload({{4 * Q}, {4 * Q}}));
      expect(is.engine.setDefiner(c2), "Q is the longer loop");
      is.engine.setSequenceRecord(is.rootId(), true);
      play(is, Q);
      expect(is.engine.undo(), "the hand-off comes back");
      expectEquals(is.Q(), Q, "the old Q");
      expect(stackOf(is)->songRecord() == SongRecord::OFF, "nothing written");
    }

    beginTest("a take sounds though its empty track's pad was pressed off");
    {
      Island is;
      const juce::String c1 = is.record(Q);
      const juce::String c2 = is.createClip();
      is.driveToCycleTop();
      is.engine.setSequenceRecord(is.rootId(), true);
      playTo(is, Q + 600);
      expect(is.engine.pressPad(is.rootId(), c2, false), "off, while empty");
      playTo(is, 4 * Q + 600);
      is.engine.startRecordingInNode(c2);
      play(is, 2 * Q);
      is.engine.stopRecordingInNode(c2);
      while (is.anyHot()) play(is, BLOCK);
      expectEquals(gates(is, c2), juce::String("001"), "on from its take");
      expectEquals(gates(is, c1), juce::String("111"), "the other plays on");
    }

    beginTest("a full song that ends in a cued step takes no more");
    {
      Island is;
      is.record(Q);
      const auto songOf = [](int steps) {
        std::vector<scenario::StepSpec> out((size_t)steps, {Q});
        out.back().cue = true;
        return seqPayload(out);
      };
      is.engine.setSequence(is.rootId(), songOf(Sequence::kMaxSteps));
      expect(!is.engine.setSequenceRecord(is.rootId(), true), "full");
      expect(stackOf(is)->songRecord() == SongRecord::OFF, "it stays off");
      is.engine.setSequence(is.rootId(), songOf(Sequence::kMaxSteps - 1));
      expect(is.engine.setSequenceRecord(is.rootId(), true), "one step left");
      expect(!stackOf(is)->sequencePtr()->steps.back().cue,
             "played on in a step of its own");
    }

    beginTest(
        "a first group take that snaps back keeps the song: each track "
        "wears the loop");
    {
      Island is;
      is.record(Q);
      is.record(4 * Q);
      const juce::String group = is.createStack();
      const juce::String g1 = is.createClip(group);
      const juce::String g2 = is.createClip(group);
      is.engine.setSequenceRecord(group, true);
      is.engine.startRecordingInNode(group);
      while (!is.bprop(g1, "isRecording")) play(is, BLOCK);
      play(is, 5 * Q + Q * 3 / 10);
      is.engine.stopRecordingInNode(group);
      while (is.anyHot()) play(is, BLOCK);
      play(is, BLOCK);
      expect(stackOf(is, group)->songRecord() == SongRecord::WRITING,
             "the take started the song");
      expectEquals((int)stackOf(is, group)->storedMap().n, 0, "no region");
      for (const auto& id : {g1, g2})
        expectEquals(is.nodePtr(id)->getLoopEnd(), 4 * Q, "the track's loop");
    }

    beginTest("a song above the one being written is refused");
    {
      Island is;
      is.record(Q);
      const juce::String group = is.createStack();
      is.record(2 * Q, group);
      is.engine.setSequenceRecord(group, true);
      play(is, Q);
      const juce::var above = seqPayload({{4 * Q}, {4 * Q}});
      expect(!is.engine.setSequence(is.rootId(), above), "while it is written");
      is.engine.setSequenceRecord(group, false);
      expect(is.engine.setSequence(is.rootId(), above), "held: it is taken");
    }
  }
};

static SongRecordTests song_record_tests;

}  // namespace celestrian
