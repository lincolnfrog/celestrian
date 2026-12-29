// The Q-locked arpeggiator (docs/synth.md §6): its grid never drifts, its
// rhythm and its random phrase are the clock's alone, and what it holds
// comes and goes with the keys.

#include <juce_audio_basics/juce_audio_basics.h>

#include <memory>
#include <set>
#include <vector>

#include "../src/dsp/synth/materials.h"
#include "../src/dsp/synth/q_arp.h"
#include "../src/dsp/synth/synth_engine.h"

namespace {
using namespace celestrian::dsp;
using namespace celestrian::dsp::synth;

struct Strike {
  int64_t at;
  int note;
  float velocity;  // 0 = off
  bool operator==(const Strike&) const = default;
};

/** The arp alone, run a sample-exact event at a time. */
struct ArpRig {
  QArp arp;
  ArpSettings s;
  ArpGrid grid;
  int64_t now = 0;
  std::vector<Strike> out;

  ArpRig(int64_t q, int division, int64_t zero = 0) {
    s.division = division;
    grid = {zero, q, division, 0.5};
    now = zero;
  }
  auto sink() {
    return [this](int note, float v) { out.push_back({now, note, v}); };
  }
  void on(int note, float v = 0.7f) {
    arp.noteOn(note, v, s, grid, now, sink());
  }
  void off(int note) { arp.noteOff(note, s); }
  void runTo(int64_t end) {
    while (now < end) {
      arp.run(s, grid, now, sink());
      const int64_t step = arp.untilNext(grid, now, end - now);
      arp.advance(step);
      now += step;
    }
  }
  std::vector<Strike> ons(int64_t from = INT64_MIN) const {
    std::vector<Strike> v;
    for (const auto& x : out)
      if (x.velocity > 0.0f && x.at >= from) v.push_back(x);
    return v;
  }
  int sounding() const {
    std::multiset<int> live;
    for (const auto& x : out) {
      if (x.velocity > 0.0f)
        live.insert(x.note);
      else if (auto it = live.find(x.note); it != live.end())
        live.erase(it);
    }
    return (int)live.size();
  }
};
}  // namespace

class SynthArpTests : public juce::UnitTest {
 public:
  SynthArpTests() : UnitTest("Synth Arp", "Synth") {}

  void runTest() override {
    beginTest("the grid has no drift, whatever Q divides by");
    for (int n : {3, 12, 16, 24}) {
      const int64_t q = 91337, zero = 4711;
      const ArpGrid grid{zero, q, n, 0.62};
      for (int64_t bar :
           {(int64_t)-3, (int64_t)0, (int64_t)1, (int64_t)100000}) {
        expect(grid.at(bar * n) == zero + bar * q);
        // Every bar is the first, moved: swing included.
        for (int s = 0; s < n; ++s)
          expect(grid.at(bar * n + s) - bar * q == grid.at(s));
        const int64_t t = grid.at(bar * n + 1);
        expect(grid.firstFrom(t) == bar * n + 1);
        expect(grid.firstFrom(t + 1) == bar * n + 2);
      }
    }

    beginTest("swing delays the bar's odd steps by its ratio");
    {
      const ArpGrid straight{0, 96000, 16, 0.5}, swung{0, 96000, 16, 0.6};
      for (int k = 0; k < 64; ++k)
        expect(swung.at(k) - straight.at(k) == (k % 2 == 1 ? 1200 : 0));
      // Three steps to the bar have no pairs to swing.
      const ArpGrid three{0, 96000, 3, 0.7};
      for (int k = 0; k < 12; ++k) expect(three.at(k) == k * 32000);
    }

    beginTest("density is the Euclidean rhythm");
    {
      const auto steps = [](int hits, int n) {
        juce::String s;
        for (int k = 0; k < n; ++k)
          s << (ArpGrid::fires(k, n, hits, 0) ? "x" : ".");
        return s;
      };
      expectEquals(steps(3, 8), juce::String("x..x..x."));
      expectEquals(steps(5, 16), juce::String("x...x..x..x..x.."));
      expectEquals(steps(16, 16), juce::String("xxxxxxxxxxxxxxxx"));
    }

    beginTest("Up plays the chord from its root, on the steps");
    {
      ArpRig rig(96000, 8);
      rig.now = 5000;  // past the grace, between steps
      rig.on(67);
      rig.on(60);
      rig.on(64);
      rig.runTo(96000);
      const auto ons = rig.ons();
      expectEquals((int)ons.size(), 7);
      const int want[] = {60, 64, 67, 60, 64, 67, 60};
      for (int i = 0; i < 7; ++i) {
        expectEquals(ons[(size_t)i].note, want[i]);
        expect(ons[(size_t)i].at == 12000 * (i + 1));
      }
      rig.off(60);
      rig.off(64);
      rig.off(67);
      const auto before = rig.ons().size();
      rig.runTo(300000);
      expect(rig.ons().size() == before);
      expectEquals(rig.sounding(), 0);
    }

    beginTest("octaves, Down, UpDown and as played");
    {
      const auto phrase = [](ArpPattern pattern, int octaves) {
        ArpRig rig(96000, 8);
        rig.s.pattern = pattern;
        rig.s.octaves = octaves;
        rig.now = 5000;
        for (int note : {64, 60, 67}) rig.on(note);
        rig.runTo(96001);
        juce::String s;
        for (const auto& x : rig.ons()) s << x.note << " ";
        return s.trim();
      };
      expectEquals(phrase(ArpPattern::Up, 2),
                   juce::String("60 64 67 72 76 79 60 64"));
      expectEquals(phrase(ArpPattern::Down, 1),
                   juce::String("67 64 60 67 64 60 67 64"));
      expectEquals(phrase(ArpPattern::UpDown, 1),
                   juce::String("60 64 67 64 60 64 67 64"));
      expectEquals(phrase(ArpPattern::Played, 1),
                   juce::String("64 60 67 64 60 67 64 60"));
    }

    beginTest("a chord a moment late still makes its step");
    {
      ArpRig rig(96000, 8);
      rig.now = 12000 + 2000;  // a sixth of a step late
      rig.on(60);
      expectEquals((int)rig.ons().size(), 1);
      ArpRig late(96000, 8);
      late.now = 12000 + 4000;  // a third: it waits
      late.on(60);
      expectEquals((int)late.ons().size(), 0);
    }

    beginTest("a rolled chord joins the stab it just missed");
    {
      ArpRig rig(96000, 8);
      rig.s.pattern = ArpPattern::Chord;
      rig.now = 12100;
      rig.on(60);
      rig.runTo(12700);
      rig.on(63);
      rig.runTo(13300);
      rig.on(67);
      expectEquals((int)rig.ons().size(), 3);
      rig.runTo(23999);
      expectEquals(rig.sounding(), 0);  // and ends with it
      rig.runTo(24001);
      expectEquals(rig.sounding(), 3);
    }

    beginTest("a note on the step itself strikes once");
    {
      ArpRig rig(96000, 8);
      rig.now = 12000;
      rig.on(60);
      rig.runTo(12010);
      expectEquals((int)rig.ons().size(), 1);
    }

    beginTest("Turing: the phrase comes round, and only its seed moves it");
    {
      const auto phrase = [](int64_t from, uint64_t seed, double mutate) {
        ArpRig rig(91337, 16, 77);
        rig.s.pattern = ArpPattern::Turing;
        rig.s.octaves = 2;
        rig.s.loop_qs = 2;
        rig.s.seed = seed;
        rig.s.mutate = mutate;
        rig.now = from + 5000;
        for (int note : {48, 51, 55, 58}) rig.on(note);
        rig.runTo(from + 91337 * 2 + 77);
        auto ons = rig.ons();
        for (auto& x : ons) x.at -= from;
        return ons;
      };
      const auto first = phrase(77, 9, 0.0);
      expect(first.size() > 25);
      expect(first == phrase(77 + 91337 * 2, 9, 0.0));
      expect(first == phrase(77 + 91337 * 40, 9, 0.0));
      expect(first != phrase(77, 10, 0.0));
      const auto stray = phrase(77, 9, 0.3), next = phrase(77 + 182674, 9, 0.3);
      int same = 0;
      for (size_t i = 0; i < std::min(first.size(), stray.size()); ++i)
        same += first[i].note == stray[i].note ? 1 : 0;
      expect(same > (int)first.size() / 2 && same < (int)first.size());
      expect(stray != next);
    }

    beginTest("a chord too late for its step starts from its root");
    for (bool latch : {false, true}) {
      ArpRig rig(96000, 8);
      rig.s.latch = latch;
      for (int n : {48, 52, 55}) rig.on(n);
      rig.runTo(12000 + 1000);  // the root, the third
      for (int n : {48, 52, 55}) rig.off(n);
      rig.runTo(12000 + 6000);  // half a step late: past the grace
      for (int n : {60, 64, 67}) rig.on(n);
      const int64_t from = rig.now;
      rig.runTo(5 * 12000);
      const auto ons = rig.ons(from);
      expectEquals((int)ons.size(), 3);
      expect(ons[0].at == 24000 && ons[0].note == 60, "its root");
      expectEquals(ons[1].note, 64);
      expectEquals(ons[2].note, 67);
    }

    beginTest("latch keeps the chord; the next one replaces it");
    {
      ArpRig rig(96000, 8);
      rig.s.latch = true;
      rig.now = 5000;
      rig.on(60);
      rig.on(64);
      rig.off(60);
      rig.off(64);
      rig.runTo(96000);
      expect(rig.ons().size() == 7);
      rig.on(48);
      rig.runTo(192000);
      for (const auto& x : rig.ons(96001)) expectEquals(x.note, 48);
      rig.on(52);  // 48 is still down: it adds
      rig.off(48);
      rig.s.latch = false;
      rig.arp.unlatch();
      const int64_t from = rig.now + 1;
      rig.runTo(288000);
      expect(!rig.ons(from).empty());
      for (const auto& x : rig.ons(from)) expectEquals(x.note, 52);
    }

    testEngine();
  }

 private:
  struct EngineRig {
    std::unique_ptr<SynthEngine> engine = std::make_unique<SynthEngine>();
    std::vector<float> l = std::vector<float>(480), r = l;
    BlockClock clock{96000, 0, 0, true};
    juce::MidiBuffer next;
    EngineRig() {
      engine->setRecipe(material(4));
      engine->prepare(48000.0);
      engine->dials.arp_on.store(1.0f);
    }
    float run(int blocks) {
      float peak = 0.0f;
      for (int b = 0; b < blocks; ++b) {
        engine->process(l.data(), r.data(), 480, next, clock);
        next.clear();
        if (clock.is_playing) clock.island_pos += 480;
        for (float x : l) peak = std::max(peak, std::abs(x));
      }
      return peak;
    }
    void on(int note) {
      next.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8)100), 0);
    }
    void off(int note) {
      next.addEvent(juce::MidiMessage::noteOff(1, note), 0);
    }
  };

  void testEngine() {
    beginTest("a latched chord plays on, playing or stopped");
    {
      EngineRig rig;
      rig.engine->dials.arp_latch.store(1.0f);
      rig.on(60);
      rig.run(1);
      rig.off(60);
      rig.run(700);  // seven seconds with no event
      expect(rig.engine->isSounding());
      expect(rig.run(100) > 0.01f);
      rig.clock.is_playing = false;
      expect(rig.run(100) > 0.01f && rig.engine->isSounding());
      rig.engine->dials.arp_latch.store(0.0f);
      rig.run(500);
      expect(!rig.engine->isSounding());
    }

    beginTest("all notes off empties a latched arp");
    {
      EngineRig rig;
      rig.engine->dials.arp_latch.store(1.0f);
      rig.on(60);
      rig.run(100);
      rig.next.addEvent(juce::MidiMessage::allNotesOff(1), 0);
      rig.next.addEvent(juce::MidiMessage::allSoundOff(1), 0);
      rig.run(20);
      expect(!rig.engine->isSounding());
      expect(rig.run(300) == 0.0f);
    }

    beginTest("a take's release leaves a finger's note in the arp");
    {
      EngineRig rig;
      rig.on(60);  // the finger
      rig.on(60);  // the take, on the same key
      rig.on(64);
      rig.run(10);
      rig.off(60);
      rig.off(64);
      rig.run(300);
      expect(rig.engine->isSounding());
      rig.off(60);
      rig.run(400);
      expect(!rig.engine->isSounding());
    }

    beginTest("the arp switch takes and gives back a held chord");
    {
      EngineRig rig;
      rig.engine->dials.arp_on.store(0.0f);
      rig.on(60);
      rig.on(64);
      rig.run(10);
      expectEquals(rig.engine->voiceCount(), 2);
      expectEquals(rig.engine->arpStep(), -1);
      rig.engine->dials.arp_on.store(1.0f);
      rig.run(300);
      expect(rig.engine->arpStep() >= 0 && rig.engine->isSounding());
      rig.engine->dials.arp_on.store(0.0f);
      rig.run(5);
      expect(rig.engine->voiceCount() >= 2);
      rig.off(60);
      rig.off(64);
      rig.run(400);
      expect(!rig.engine->isSounding());
    }

    beginTest("the pedal holds an arpeggio's chord");
    {
      EngineRig rig;
      rig.next.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
      rig.on(60);
      rig.run(2);
      rig.off(60);
      rig.run(400);
      expect(rig.engine->isSounding());
      rig.next.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 0);
      rig.run(400);
      expect(!rig.engine->isSounding());
    }
  }
};

static SynthArpTests synth_arp_tests;
