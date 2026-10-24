/**
 * THE GRAFT (design_language.md Q13 FOR GROUPS): a new track recorded
 * INSIDE the group that defines Q is no second thing. The group stays
 * the definer — no lock, a hand-off stands — and the new track records
 * ONE PASS of the group's loop in the group's own frame: the group's
 * length, the group's origin, content index = the group's inner
 * position, silence wherever the pass did not play. So it lines up with
 * the group's take as if it had been played in concert, and the group's
 * window goes on re-defining Q over every member. A sole defining track
 * inside a group grafts too: its trim moves up onto the group (the
 * hoist), which changes nothing heard.
 *
 * Driven through the real engine with the scenario harness's ramp input
 * (tests/scenario_utils.h): every committed sample encodes its capture
 * clock, so each render is checked against the analytic law.
 *
 * Q = 20000 samples ("NQ" = N × Q samples of content).
 */

#include <juce_core/juce_core.h>

#include <vector>

#include "../src/audio_engine.h"
#include "../src/clip_node.h"
#include "../src/stack_node.h"
#include "scenario_utils.h"
#include "stub_plugin_instance.h"
#include "test_utils.h"

namespace celestrian {

using scenario::BLOCK;
using scenario::Island;
using scenario::posmod;
using scenario::rampAt;

namespace {

constexpr int64_t Q = 20000;

juce::String definerId(Island& is) {
  return is.state().getProperty("definerId", "").toString();
}

juce::String designation(Island& is) {
  auto* root = dynamic_cast<StackNode*>(is.nodePtr(is.rootId()));
  return root != nullptr ? root->definerDesignation() : juce::String("?");
}

/** What a graft holds at content index d: one pass recorded through the
 * window [ws, ws + P) of a group whose origin was O, its capture begun
 * at clock cs — the input heard at that inner position, silence outside
 * the window. */
struct GraftContent {
  int64_t O = 0, ws = 0, P = 0, cs = 0;
  float at(int64_t d) const {
    if (d < ws || d >= ws + P) return 0.0f;
    const int64_t anchor = posmod(cs - O - ws, P);  // the heard phase at the start
    return rampAt(cs + posmod(d - ws - anchor, P));
  }
};

/** Arm through `armed` and wait for `graft` to capture; answers the
 * capture's first clock (the published length is the live write head). */
int64_t armAndCapture(Island& is, const juce::String& armed,
                      const juce::String& graft, bool& ok) {
  ok = is.engine.startRecordingInNode(armed);
  is.waitFor([&] { return is.bprop(graft, "isRecording"); });
  return is.clock - is.iprop(graft, "duration");
}

/** Drive `span` samples from the next cycle top and answer what sounded. */
std::vector<float> hearFromTop(Island& is, int64_t span) {
  is.driveToCycleTop();
  std::vector<std::pair<int64_t, float>> out;
  is.drive(span, &out);
  std::vector<float> samples;
  for (const auto& [t, v] : out) samples.push_back(v);
  return samples;
}

}  // namespace

class GraftTests : public juce::UnitTest {
 public:
  GraftTests() : juce::UnitTest("The graft (Q13 for groups)", "Graft") {}

  /** The published graph is `want` (graphFacts), or the first difference
   * is reported. */
  void expectGraph(Island& is, const juce::var& want, const juce::String& what) {
    const juce::String diff =
        test_utils::firstDifference(want, test_utils::graphFacts(is.engine));
    expect(diff.isEmpty(), what + (diff.isEmpty() ? "" : " - " + diff));
  }

  void runTest() override {
    // ------------------------------------------------------------------
    beginTest("a graft into the windowed two-mic definer: no lock; one pass "
              "in the group's frame - its length, its origin, silent outside "
              "the window; the group still defines Q; undo and redo are exact");
    {
      Island is;
      const juce::String g = is.recordGroup(2, 4 * Q);
      const juce::StringArray mics = is.childIds(g);
      is.window(g, Q, 3 * Q);
      expectEquals(is.Q(), 2 * Q, "premise: the group's window is Q");
      expectEquals(definerId(is), g, "premise: the group defines Q");
      const juce::String n = is.createClip(g);
      const juce::var before = test_utils::graphFacts(is.engine);

      bool armed = false;
      const int64_t cs = armAndCapture(is, n, n, armed);
      expect(armed, "the empty track inside the group arms");
      expectEquals(is.iprop(g, "loopStart"), Q, "no lock: the window stands");
      expectEquals(is.iprop(g, "loopEnd"), 3 * Q, "...");
      for (const auto& m : mics) expectEquals(is.dur(m), 4 * Q, "no collapse");
      is.settle();  // one pass: the cap finishes the take

      const int64_t O = is.origin(g);
      expectEquals(is.dur(n), 4 * Q, "the graft is the group's length");
      expectEquals(is.origin(n), O, "and starts where the group does");
      expectEquals(is.Q(), 2 * Q, "Q does not change at the graft's commit");
      expectEquals(definerId(is), g, "the group still defines Q: one take");
      const juce::var after = test_utils::graphFacts(is.engine);

      const GraftContent graft{O, Q, 2 * Q, cs};
      expectEquals(is.mismatches(8 * Q,
                                 [&](int64_t t) {
                                   const int64_t inner = Q + posmod(t - O - Q, 2 * Q);
                                   float s = graft.at(inner);
                                   for (const auto& m : mics) s += is.windowVal(m, t, Q, 2 * Q);
                                   return s;
                                 }),
                   0, "through the group's window the graft plays what was heard");

      expect(is.engine.undo(), "undo the graft");
      expectGraph(is, before, "undo: the graph before the arm");
      expect(is.engine.redo(), "redo the graft");
      expectGraph(is, after, "redo: the graph after the take");

      // THE WINDOW STAYS FREE: widened, it re-defines Q over every member,
      // and the graft is silent in the new part.
      is.window(g, 0, 4 * Q);
      expectEquals(is.Q(), 4 * Q, "the wider window re-defines Q");
      const int64_t O2 = is.origin(g);
      for (const auto& m : mics) expectEquals(is.origin(m), O2, "the mics move with the group");
      expectEquals(is.origin(n), O2, "and so does the graft");
      expectEquals(definerId(is), g, "the group defines Q");
      expectEquals(is.mismatches(8 * Q,
                                 [&](int64_t t) {
                                   float s = graft.at(posmod(t - O2, 4 * Q));
                                   for (const auto& m : mics) s += is.loopVal(m, t);
                                   return s;
                                 }),
                   0, "the graft is silent where the window grew past its pass");

      is.window(g, 2 * Q, 3 * Q);
      expectEquals(is.Q(), Q, "a re-trim moves Q");
      for (const auto& id : {mics[0], mics[1], n}) {
        expectEquals(is.origin(id), is.origin(g), "every member re-anchors together");
      }

      // A REAL SECOND THING locks the group, cutting every member.
      const int64_t O3 = is.origin(g);
      is.record(Q);
      for (const auto& id : {mics[0], mics[1], n}) {
        expectEquals(is.dur(id), Q, "the lock cuts every member to the window");
        expectEquals(is.origin(id), O3 + 2 * Q, "at the window's top");
      }
      expect(!(is.iprop(g, "loopEnd") > is.iprop(g, "loopStart")), "the window consumed");
      expectEquals(definerId(is), juce::String(), "two things: Q is locked");
    }

    // ------------------------------------------------------------------
    beginTest("a graft into a whole definer group, armed with the group's "
              "record button: one pass of the loop from the group's top, at "
              "its length and origin; undo and redo are exact");
    {
      Island is;
      const juce::String g = is.recordGroup(2, 2 * Q);
      const juce::StringArray mics = is.childIds(g);
      expectEquals(definerId(is), g, "premise: the group defines Q");
      const juce::String n = is.createClip(g);
      const juce::var before = test_utils::graphFacts(is.engine);
      is.drive(Q / 2 + 300);  // mid-loop: the pass still starts at the top

      bool armed = false;
      const int64_t cs = armAndCapture(is, g, n, armed);
      expect(armed, "the group's record button arms its empty track");
      is.settle();
      const int64_t O = is.origin(g);
      expectEquals(posmod(cs - O, 2 * Q), (int64_t)0, "the pass starts at the group's top");
      expectEquals(is.dur(n), 2 * Q, "the group's length");
      expectEquals(is.origin(n), O, "the group's origin");
      expectEquals(is.Q(), 2 * Q, "Q stands");
      expectEquals(definerId(is), g, "the group still defines Q");
      const juce::var after = test_utils::graphFacts(is.engine);
      expectEquals(is.mismatches(4 * Q,
                                 [&](int64_t t) {
                                   float s = rampAt(cs + posmod(t - O, 2 * Q));
                                   for (const auto& m : mics) s += is.loopVal(m, t);
                                   return s;
                                 }),
                   0, "the graft loops with the mics");
      expect(is.engine.undo(), "undo");
      expectGraph(is, before, "undo: the graph before the arm");
      expect(is.engine.redo(), "redo");
      expectGraph(is, after, "redo: the graph after the take");
    }

    // ------------------------------------------------------------------
    beginTest("a graft through a BYPASSED window records one pass of the "
              "whole loop from the next Q line - it wraps - and the window, "
              "switched on, plays its stretch of it");
    {
      Island is;
      const juce::String g = is.recordGroup(2, 4 * Q);
      const juce::StringArray mics = is.childIds(g);
      is.window(g, Q, 2 * Q);
      expect(is.engine.toggleLoopWindow(g), "the window bypassed");
      expectEquals(definerId(is), g, "premise: the group defines Q");
      expectEquals(is.Q(), Q, "premise: Q is the window's");
      const juce::String n = is.createClip(g);
      // The next Q line is the group's inner 2Q (island phase 1Q).
      is.driveToPhase(Q);
      bool armed = false;
      const int64_t cs = armAndCapture(is, n, n, armed);
      expect(armed, "armed");
      is.settle();
      const int64_t O = is.origin(g);
      expectEquals(posmod(cs - O, 4 * Q), 2 * Q, "the pass began at the group's inner 2Q");
      expectEquals(is.dur(n), 4 * Q, "the group's whole loop");
      expectEquals(is.origin(n), O, "in the group's frame");
      const GraftContent graft{O, 0, 4 * Q, cs};
      expectEquals(is.mismatches(8 * Q,
                                 [&](int64_t t) {
                                   float s = graft.at(posmod(t - O, 4 * Q));
                                   for (const auto& m : mics) s += is.loopVal(m, t);
                                   return s;
                                 }),
                   0, "bypassed: the whole pass, wrapped at the loop's top");
      expect(is.engine.toggleLoopWindow(g), "the window switched on");
      expectEquals(is.mismatches(4 * Q,
                                 [&](int64_t t) {
                                   const int64_t inner = Q + posmod(t - O - Q, Q);
                                   float s = graft.at(inner);
                                   for (const auto& m : mics) s += is.windowVal(m, t, Q, Q);
                                   return s;
                                 }),
                   0, "the window plays its stretch of the graft with the mics");
    }

    // ------------------------------------------------------------------
    beginTest("two empty tracks grafted at once (the island's record "
              "button): both in the group's frame, one take with the mics");
    {
      Island is;
      const juce::String g = is.recordGroup(2, 4 * Q);
      is.window(g, Q, 3 * Q);
      const juce::String a = is.createClip(g);
      const juce::String b = is.createClip(g);
      bool armed = false;
      armAndCapture(is, is.rootId(), a, armed);
      expect(armed, "the island's record button arms every empty track - both "
                    "in the group");
      is.settle();
      for (const auto& id : {a, b}) {
        expectEquals(is.dur(id), 4 * Q, "the group's length");
        expectEquals(is.origin(id), is.origin(g), "the group's origin");
      }
      expectEquals(definerId(is), g, "four tracks, one take: the group defines Q");
      expectEquals(is.iprop(g, "loopStart"), Q, "the window stays the group's");
    }

    // ------------------------------------------------------------------
    beginTest("NOT a graft: a target in a nested group, a target outside the "
              "group, a definer beside other content, a group with a song - "
              "each arm locks as before");
    {
      // A target in a nested sub-group.
      {
        Island is;
        const juce::String g = is.recordGroup(2, 4 * Q);
        const juce::StringArray mics = is.childIds(g);
        is.window(g, Q, 3 * Q);
        const juce::String h = is.createStack(g);
        const juce::String n = is.createClip(h);
        expect(is.engine.startRecordingInNode(n), "armed");
        for (const auto& m : mics) expectEquals(is.dur(m), 2 * Q, "nested: the group locks");
        expect(!(is.iprop(g, "loopEnd") > is.iprop(g, "loopStart")), "its window consumed");
        is.engine.stopRecordingInNode(n);
      }
      // A target outside the group, armed with one inside it.
      {
        Island is;
        const juce::String g = is.recordGroup(2, 4 * Q);
        const juce::StringArray mics = is.childIds(g);
        is.window(g, Q, 3 * Q);
        is.createClip(g);
        is.createClip();
        expect(is.engine.startRecordingInNode(is.rootId()), "armed");
        for (const auto& m : mics) expectEquals(is.dur(m), 2 * Q, "outside: the group locks");
        is.engine.stopRecordingInNode(is.rootId());
      }
      // A definer beside other content (a hand-off with company).
      {
        Island is;
        is.record(Q);
        const juce::String g = is.recordGroup(2, 4 * Q);
        const juce::StringArray mics = is.childIds(g);
        expect(is.engine.setDefiner(g), "Q handed to the group");
        is.window(g, Q, 3 * Q);
        expectEquals(definerId(is), g, "premise: the group defines Q");
        const juce::String n = is.createClip(g);
        expect(is.engine.startRecordingInNode(n), "armed");
        for (const auto& m : mics) expectEquals(is.dur(m), 2 * Q, "with company: the group locks");
        expectEquals(designation(is), juce::String(), "and the hand-off ends");
        is.engine.stopRecordingInNode(n);
      }
      // A group with an active song.
      {
        Island is;
        const juce::String g = is.recordGroup(2, 4 * Q);
        const juce::StringArray mics = is.childIds(g);
        expect(is.engine.setSequence(g, scenario::seqPayload({{4 * Q}})), "a song on the group");
        expectEquals(definerId(is), g, "premise: the group defines Q");
        const juce::String n = is.createClip(g);
        is.recordInto(n, Q);
        expect(!(is.origin(n) == is.origin(g) && is.dur(n) == 4 * Q),
               "a song: the take is an ordinary one, not in the group's frame");
        expectEquals(definerId(is), juce::String(), "and Q locks");
      }
    }

    // ------------------------------------------------------------------
    beginTest("a graft cancelled before it captures leaves the island as it "
              "found it");
    {
      Island is;
      const juce::String g = is.recordGroup(2, 4 * Q);
      is.window(g, Q, 3 * Q);
      const juce::String n = is.createClip(g);
      const juce::var before = test_utils::graphFacts(is.engine);
      expect(is.engine.startRecordingInNode(n), "armed");
      is.engine.stopRecordingInNode(n);
      is.settle();
      expectGraph(is, before, "cancelled: nothing changed");
      expectEquals(definerId(is), g, "the group defines Q");
    }

    // ------------------------------------------------------------------
    beginTest("a graft keeps a hand-off: the designated group stays "
              "designated");
    {
      Island is;
      const juce::String keys = is.record(Q);
      const juce::String g = is.recordGroup(2, 4 * Q);
      expect(is.engine.setDefiner(g), "Q handed to the group");
      expect(is.engine.deleteNode(keys), "its company deleted");
      expectEquals(definerId(is), g, "premise: the group defines Q");
      const juce::String n = is.createClip(g);
      bool armed = false;
      armAndCapture(is, n, n, armed);
      expect(armed, "armed");
      expectEquals(designation(is), g, "the hand-off stands at the arm");
      is.settle();
      expectEquals(designation(is), g, "and after the take");
      expectEquals(is.origin(n), is.origin(g), "the graft is in the group's frame");
      expectEquals(definerId(is), g, "the group defines Q");
      expect(is.engine.undo(), "undo the graft");
      expectEquals(designation(is), g, "undo: still designated");
    }

    // ------------------------------------------------------------------
    beginTest("a graft into a windowed sole track's group: its trim moves "
              "onto the group (the hoist) and nothing heard changes; the "
              "graft lands in that frame; one undo step takes both back");
    {
      Island is;
      const juce::String g = is.createStack();
      const juce::String c = is.record(4 * Q, g);
      is.window(c, Q, 3 * Q);
      expectEquals(is.Q(), 2 * Q, "premise: the track's trim is Q");
      expectEquals(definerId(is), c, "premise: the sole track defines Q");
      const int64_t Oc = is.origin(c);
      const juce::String n = is.createClip(g);
      const std::vector<float> reference = hearFromTop(is, 4 * Q);
      const juce::var before = test_utils::graphFacts(is.engine);

      bool armed = false;
      const int64_t cs = armAndCapture(is, n, n, armed);
      expect(armed, "armed");
      expectEquals(is.dur(c), 4 * Q, "no lock: the track whole under its trim");
      is.settle();

      expectEquals(is.iprop(g, "loopStart"), Q, "the trim is the group's now");
      expectEquals(is.iprop(g, "loopEnd"), 3 * Q, "...");
      expect(!(is.iprop(c, "loopEnd") > is.iprop(c, "loopStart")), "the track whole");
      expectEquals(is.origin(c), Oc, "the track never moved");
      expectEquals(is.origin(g), Oc, "the group at the track's origin");
      expectEquals(is.origin(n), Oc, "the graft in that frame");
      expectEquals(is.dur(n), 4 * Q, "at the track's length");
      expectEquals(is.iprop(g, "loopTop"), Q, "the track's top (its region start) with it");
      expectEquals(is.Q(), 2 * Q, "Q stands");
      expectEquals(definerId(is), g, "the group defines Q: one take");
      const juce::var after = test_utils::graphFacts(is.engine);

      const GraftContent graft{Oc, Q, 2 * Q, cs};
      expectEquals(is.mismatches(8 * Q,
                                 [&](int64_t t) {
                                   const int64_t inner = Q + posmod(t - Oc - Q, 2 * Q);
                                   return graft.at(inner) + is.windowVal(c, t, Q, 2 * Q);
                                 }),
                   0, "the track plays its trim, the graft what was heard");

      // THE HOIST IS NEUTRAL: with the graft muted, the island sounds
      // sample for sample as it did before the arm.
      expect(is.engine.toggleMute(n), "the graft muted");
      is.drive(4 * BLOCK);  // past the mute's ramp
      const std::vector<float> hoisted = hearFromTop(is, 4 * Q);
      expect(hoisted == reference, "bit-identical to the render before the hoist");
      expect(is.engine.undo(), "the mute undone");

      expect(is.engine.undo(), "ONE undo: the graft and its hoist");
      expectGraph(is, before, "undo: the graph before the arm");
      expectEquals(definerId(is), c, "the track defines Q again");
      expect(is.engine.redo(), "redo");
      expectGraph(is, after, "redo: the graph after the take");
    }

    // ------------------------------------------------------------------
    beginTest("a graft into a whole sole track's group, the track re-timed "
              "against it: the group anchors at the track's origin, the "
              "graft lands there; undo and redo are exact");
    {
      Island is;
      const juce::String g = is.createStack();
      const juce::String c = is.record(2 * Q, g);
      const juce::String k = is.record(2 * Q);  // company: the track may be re-timed
      expect(is.engine.setTiming(c, Q / 2, (int64_t)(Q / 2)),
             "the track re-timed inside its group, its top stored");
      expect(is.engine.deleteNode(k), "the company deleted");
      expectEquals(definerId(is), c, "premise: the sole track defines Q");
      const int64_t Oc = is.origin(c);
      expect(Oc != is.origin(g), "premise: the track sits off its group's origin");
      const juce::String n = is.createClip(g);
      const juce::var before = test_utils::graphFacts(is.engine);

      bool armed = false;
      const int64_t cs = armAndCapture(is, n, n, armed);
      expect(armed, "armed");
      is.settle();
      expectEquals(posmod(cs - Oc, 2 * Q), (int64_t)0, "one pass from the track's top");
      expectEquals(is.origin(g), Oc, "the group anchored at the track's origin");
      expectEquals(is.origin(c), Oc, "the track never moved");
      expectEquals(is.origin(n), Oc, "the graft at the track's origin");
      expectEquals(is.dur(n), 2 * Q, "at its length");
      expectEquals(is.iprop(g, "loopTop"), Q / 2, "the track's top rides the hoist");
      expectEquals(definerId(is), g, "the group defines Q");
      const juce::var after = test_utils::graphFacts(is.engine);
      expectEquals(is.mismatches(4 * Q,
                                 [&](int64_t t) {
                                   return rampAt(cs + posmod(t - Oc, 2 * Q)) + is.loopVal(c, t);
                                 }),
                   0, "the graft loops with the track");
      expect(is.engine.undo(), "undo");
      expectGraph(is, before, "undo: the graph before the arm");
      expect(is.engine.redo(), "redo");
      expectGraph(is, after, "redo: the graph after the take");
    }

    // ------------------------------------------------------------------
    beginTest("a hand-off to the sole track follows its graft up to the group");
    {
      Island is;
      const juce::String keys = is.record(Q);
      const juce::String g = is.createStack();
      const juce::String c = is.record(4 * Q, g);
      expect(is.engine.setDefiner(c), "Q handed to the track");
      expect(is.engine.deleteNode(keys), "its company deleted");
      is.window(c, Q, 3 * Q);
      expectEquals(definerId(is), c, "premise: the track defines Q");
      const juce::String n = is.createClip(g);
      bool armed = false;
      armAndCapture(is, n, n, armed);
      expect(armed, "armed");
      is.settle();
      expectEquals(designation(is), g, "the designation follows the take to its group");
      expectEquals(definerId(is), g, "the group defines Q");
      expect(is.engine.undo(), "undo");
      expectEquals(designation(is), c, "undo: the track designated again");
      expectEquals(definerId(is), c, "and defining Q");
    }

    // ------------------------------------------------------------------
    beginTest("a MIDI graft: its notes land at the group's inner positions, "
              "and a note held over the end closes at the end seam");
    {
      Island is;
      const juce::String g = is.recordGroup(2, 4 * Q);
      is.window(g, Q, 3 * Q);
      const juce::String n = is.createClip(g);
      is.engine.addPluginSlotToChain(n, test_utils::makeStubSynthSlot(), -1);
      expect(is.sprop(n, "contentKind") == "midi", "premise: an instrument track");
      bool armed = false;
      const int64_t cs = armAndCapture(is, n, n, armed);
      expect(armed, "armed");
      const auto at = [&](int64_t heard) { is.drive(cs + heard - is.clock); };
      at(Q / 2);
      is.engine.handleIncomingMidiMessage(nullptr, juce::MidiMessage::noteOn(1, 60, (juce::uint8)100));
      at(Q);
      is.engine.handleIncomingMidiMessage(nullptr, juce::MidiMessage::noteOff(1, 60));
      at(2 * Q - 4 * BLOCK);
      is.engine.handleIncomingMidiMessage(nullptr, juce::MidiMessage::noteOn(1, 62, (juce::uint8)90));
      is.settle();
      expectEquals(is.dur(n), 4 * Q, "the group's length");
      expectEquals(is.origin(n), is.origin(g), "the group's origin");
      auto* clip = dynamic_cast<ClipNode*>(is.nodePtr(n));
      expect(clip != nullptr, "a clip");
      if (clip == nullptr) return;
      const std::vector<MidiEvent> events = clip->midiSequence().snapshot();
      expectEquals((int)events.size(), 4, "two notes, each with its release");
      if (events.size() != 4) return;
      for (const auto& e : events) {
        expect(e.pos >= Q && e.pos < 3 * Q, "every event inside the window's inner span");
      }
      expect(events[0].isNoteOn() && events[0].note() == 60, "the first note");
      expect(std::abs(events[0].pos - (Q + Q / 2)) <= BLOCK,
             "at its inner position: the window's start + Q/2 (" +
                 juce::String(events[0].pos) + ")");
      expect(events[1].isNoteOff() && events[1].note() == 60, "its release");
      expect(std::abs(events[1].pos - 2 * Q) <= BLOCK, "at the window's start + Q");
      expect(events[2].isNoteOn() && events[2].note() == 62, "the held note");
      expect(events[3].isNoteOff() && events[3].note() == 62, "closed by the end seam");
      expectEquals(events[3].pos, 3 * Q - 1, "at the pass's last sample");
    }
  }
};

static GraftTests graft_tests;

}  // namespace celestrian
