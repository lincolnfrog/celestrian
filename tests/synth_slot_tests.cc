#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include "../src/audio_engine.h"
#include "../src/bridge_dispatch.h"
#include "../src/dsp/synth/materials.h"
#include "../src/dsp/synth_slot.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::EngineRig;
using test_utils::RigInput;

namespace {

/** A rig with one track, `keys`, that has the synth and the live MIDI. */
struct SynthRig : EngineRig {
  SynthRig() {
    keys = addTrack();
    engine.addSynthToChain(keys);
    engine.setMidiArmed(keys, true);
    drive(BLOCK * 4);
  }
  juce::String addTrack() { return test_utils::addNode(engine, "clip"); }
  juce::var node(const juce::String& id) {
    return test_utils::findVar(engine.getGraphState(), id);
  }
  juce::var slotVar(const juce::String& id) {
    const juce::var chain = node(id)["effects"]["chain"];
    for (const auto& entry : *chain.getArray())
      if (entry["type"].toString() == "synth") return entry;
    return {};
  }
  juce::String slot() { return slotVar(keys)["slot"].toString(); }
  dsp::SynthSlot& synth() { return *engine.synthSlotFor(keys, slot()); }
  void param(const char* key, double value) {
    engine.setSlotParam(keys, slot(), key, value);
  }
  void on(int note, int velocity = 100) {
    engine.handleIncomingMidiMessage(
        nullptr, juce::MidiMessage::noteOn(1, note, (juce::uint8)velocity));
  }
  void off(int note) {
    engine.handleIncomingMidiMessage(nullptr,
                                     juce::MidiMessage::noteOff(1, note));
  }
  std::vector<float> samples(int64_t n) {
    return hear(n, RigInput::Silence).left;
  }
  /** The peak of the next `samples`, the input silent. */
  float peak(int64_t samples) {
    const Heard heard = hear(samples, RigInput::Silence);
    float p = 0.0f;
    for (float x : heard.left) p = std::max(p, std::abs(x));
    return p;
  }

  juce::String keys;
};

constexpr float kSounding = 0.01f;
constexpr float kSilent = 1.0e-4f;
constexpr int64_t kSecond = 44100;

}  // namespace

/**
 * The synth on a track (docs/synth.md §9): the slot in the engine, from
 * the live keys to the bounce. The sound itself is synth_dsp_tests.cc's,
 * the arpeggiator synth_arp_tests.cc's.
 */
class SynthSlotTests : public juce::UnitTest {
 public:
  SynthSlotTests() : juce::UnitTest("Synth slot", "Synth") {}

  void runTest() override {
    beginTest("adding the synth makes the track a MIDI track; undo takes it");
    {
      SynthRig rig;
      expect(rig.node(rig.keys)["contentKind"].toString() == "midi");
      const juce::var chain = rig.node(rig.keys)["effects"]["chain"];
      expect(chain[0]["type"].toString() == "synth", "it heads the chain");
      expect((bool)chain[0]["enabled"], "switched on");
      expect(!rig.engine.addSynthToChain(rig.keys), "one instrument a track");
      expect(!rig.engine.addSynthToChain("nobody"), "no such node");
      const juce::String group = test_utils::addNode(rig.engine, "stack");
      expect(!rig.engine.addSynthToChain(group), "not over a group's mix");
      expect(rig.engine.undo(), "the group");

      expect(rig.engine.undo());
      expect(rig.slotVar(rig.keys).isVoid(), "gone");
      expect(rig.engine.redo());
      expect(!rig.slotVar(rig.keys).isVoid(), "back");
      expect(rig.engine.removeChainSlot(rig.keys, rig.slot()), "removed");
      expect(rig.slotVar(rig.keys).isVoid());
      expect(rig.engine.undo());
      expect(!rig.slotVar(rig.keys).isVoid());
    }

    beginTest("the keys play it, velocity and all, and it falls silent");
    {
      SynthRig rig;
      expectLessThan(rig.peak(kSecond / 4), kSilent, "silent at rest");
      rig.on(57, 40);
      const float soft = rig.peak(kSecond / 2);
      rig.off(57);
      rig.peak(kSecond * 3);
      rig.on(57, 120);
      const float hard = rig.peak(kSecond / 2);
      rig.off(57);
      expectGreaterThan(soft, kSounding);
      expectGreaterThan(hard, soft * 1.2f);
      rig.peak(kSecond * 5);
      expectLessThan(rig.peak(kSecond / 4), kSounding, "and rests again");
    }

    beginTest("a take is the notes as played: it loops, saves and bounces");
    {
      SynthRig rig;
      auto& engine = rig.engine;
      const int64_t D = 40960;
      engine.startRecordingInNode(rig.keys);
      rig.drive(2048, nullptr, RigInput::Silence);
      rig.on(48);
      rig.on(55);
      rig.drive(D / 2, nullptr, RigInput::Silence);
      rig.off(48);
      rig.off(55);
      rig.drive(D / 2 - 2048, nullptr, RigInput::Silence);
      engine.stopRecordingInNode(rig.keys);
      rig.settle();
      expectEquals((int)rig.node(rig.keys)["midiEvents"], 4);
      expectGreaterThan(rig.peak(D), kSounding, "the loop plays it back");

      auto dir = test_utils::freshTempDir("synth_slot");
      const juce::File wav = dir.getChildFile("keys.wav");
      expect(engine.bounce(rig.keys, wav.getFullPathName()));
      const auto audio = test_utils::readWav(wav);
      expectGreaterThan(audio.getMagnitude(0, audio.getNumSamples()), kSounding,
                        "the bounce holds it");

      // The arp plays the RECORDED notes: the take stays what was played.
      rig.param("arp_on", 1);
      rig.param("arp_latch", 1);
      expectGreaterThan(rig.peak(D * 2), kSounding);
      expectEquals((int)rig.node(rig.keys)["midiEvents"], 4);
      expect(engine.bounce(rig.keys, wav.getFullPathName()));
      const auto arped = test_utils::readWav(wav);
      expectLessThan((double)arped.getNumSamples(), (double)(D + 7 * kSecond),
                     "a latched arp does not run on into the bounce's tail");
    }

    beginTest("a bounce has none of what the hands left sounding, or latched");
    {
      SynthRig rig;
      auto& engine = rig.engine;
      const int64_t D = 40960;
      engine.startRecordingInNode(rig.keys);
      rig.drive(D / 2, nullptr, RigInput::Silence);
      rig.on(48);
      rig.drive(D / 4, nullptr, RigInput::Silence);
      rig.off(48);
      rig.drive(D / 4, nullptr, RigInput::Silence);
      engine.stopRecordingInNode(rig.keys);
      rig.settle();
      const auto wav =
          test_utils::freshTempDir("synth_bounce").getChildFile("a.wav");
      for (bool arp : {false, true}) {
        for (bool finish : {false, true}) {
          rig.param("arp_on", arp);
          rig.param("arp_latch", arp);
          // The master's Finish, whose bounce hears the span twice.
          const juce::var root = engine.getGraphState();
          juce::String target = rig.keys;
          for (const auto& entry : *root["effects"]["chain"].getArray())
            if (finish && entry["type"].toString() == "finish") {
              target = root["id"].toString();
              expect(engine.setSlotEnabled(target, entry["slot"], true));
            }
          expect(!finish || target != rig.keys, "the master has a Finish");
          rig.on(72);
          rig.drive(kSecond, nullptr, RigInput::Silence);
          expect(engine.bounce(target, wav.getFullPathName()));
          rig.off(72);
          const auto audio = test_utils::readWav(wav);
          expectLessThan(audio.getMagnitude(0, (int)D / 4), kSilent,
                         "its silent top");
          expectGreaterThan(audio.getMagnitude((int)D / 2, (int)D / 4),
                            kSounding);
          expectLessThan((double)audio.getNumSamples(),
                         (double)(D + 2 * kSecond),
                         "the latched chord ends with the take");
        }
      }
    }

    beginTest("a synth cannot be put over a take on its way in");
    {
      EngineRig rig;
      const auto id = test_utils::addNode(rig.engine, "clip");
      rig.engine.startRecordingInNode(id);
      rig.drive(4096);
      expect(!rig.engine.addSynthToChain(id));
    }

    beginTest("save and load bring back the recipe, its dials and the arp");
    {
      SynthRig rig;
      auto& engine = rig.engine;
      const auto edit = [&](auto fn) {
        return engine.editSynth(rig.keys, rig.slot(), fn);
      };
      expect(edit([](auto& s) { return s.loadMaterial(3); }));
      expect(!edit([](auto& s) { return s.loadMaterial(99); }));
      expect(edit([](auto& s) {
        s.mutate();
        return true;
      }));
      rig.param("m2", 0.81);
      rig.param("arp_on", 1);
      rig.param("arp_div", 6);
      rig.param("arp_swing", 0.62);
      rig.param("level", -3.5);
      const juce::String recipe =
          juce::JSON::toString(dsp::synth::recipeToVar(rig.synth().bank()));

      auto dir = test_utils::freshTempDir("synth_session");
      expect(engine.saveSession(dir.getFullPathName()));
      EngineRig loaded;
      expect(loaded.engine.loadSession(dir.getFullPathName()));
      const juce::var chain = test_utils::findVar(loaded.engine.getGraphState(),
                                                  rig.keys)["effects"]["chain"];
      expect(chain[0]["type"].toString() == "synth");
      expectWithinAbsoluteError((float)chain[0]["m2"], 0.81f, 1e-4f);
      expectWithinAbsoluteError((float)chain[0]["arp_swing"], 0.62f, 1e-4f);
      expectWithinAbsoluteError((float)chain[0]["level"], -3.5f, 1e-4f);
      expectEquals((int)chain[0]["arp_div"], 6);
      auto* again =
          loaded.engine.synthSlotFor(rig.keys, chain[0]["slot"].toString());
      expect(again != nullptr);
      if (again != nullptr)
        expectEquals(
            juce::JSON::toString(dsp::synth::recipeToVar(again->bank())),
            recipe, "the very recipe");
    }

    beginTest("a recipe read out loads back whole, the arp with it");
    {
      SynthRig rig;
      rig.param("arp_on", 1);
      rig.param("arp_div", 5);
      rig.param("arp_pat", 4);
      rig.param("arp_swing", 0.61);
      rig.param("arp_loop", 2);
      rig.param("arp_seed", 77);
      rig.synth().mutate();
      const juce::String text =
          juce::JSON::toString(rig.synth().recipeOut(), true);
      expect((bool)rig.slotVar(rig.keys)["synth"]["mutated"]);
      SynthRig other;
      auto read = dsp::synth::compileRecipe(text);
      expect(read.ok && read.warnings.isEmpty(),
             read.warnings.joinIntoString("; "));
      other.synth().loadBank(std::move(read.bank));
      expectEquals(juce::JSON::toString(other.synth().recipeOut(), true), text);
      other.synth().loadMaterial(0);
      expect(!(bool)other.slotVar(other.keys)["synth"]["mutated"]);
    }

    beginTest("the way back through the recipes keeps where the knobs stood");
    {
      SynthRig rig;
      auto& s = rig.synth();
      s.setParam("m0", 0.9);
      expect(s.loadMaterial(4));
      expect(!s.stepHistory(1), "nothing ahead");
      expect(s.stepHistory(-1));
      expectWithinAbsoluteError(s.engine.dials.macro[0].load(), 0.9f, 1e-6f);
      expect(!s.stepHistory(-1), "nothing behind");
      expect(s.stepHistory(1));
      expect(juce::String::fromUTF8(s.activeRecipe().name) ==
             juce::String::fromUTF8(dsp::synth::material(4).name));
      for (int i = 0; i < 40; ++i) s.mutate();
      int back = 0;
      while (s.stepHistory(-1)) ++back;
      expectEquals(back, dsp::SynthSlot::kHistory - 1, "sixteen kept");
    }

    beginTest(
        "a latched arp plays on: past any tail, and when the keys "
        "go to another track");
    {
      SynthRig rig;
      rig.param("arp_on", 1);
      rig.param("arp_latch", 1);
      rig.on(48);
      rig.on(52);
      rig.drive(kSecond, nullptr, RigInput::Silence);
      rig.off(48);
      rig.off(52);
      rig.drive(kSecond * 6, nullptr, RigInput::Silence);
      expectGreaterThan(rig.peak(kSecond * 2), kSounding, "six seconds on");

      const juce::String other = rig.addTrack();
      rig.engine.setMidiArmed(other, true);
      rig.drive(kSecond * 6, nullptr, RigInput::Silence);
      expectGreaterThan(rig.peak(kSecond * 2), kSounding, "still going");

      rig.param("arp_latch", 0);
      rig.drive(kSecond * 6, nullptr, RigInput::Silence);
      expectLessThan(rig.peak(kSecond), kSounding, "until it is let go");
    }

    beginTest("a held key goes up here when the keys go to another track");
    {
      SynthRig rig;
      rig.on(60);
      expectGreaterThan(rig.peak(kSecond / 2), kSounding);
      const juce::String other = rig.addTrack();
      rig.engine.setMidiArmed(other, true);
      rig.drive(kSecond * 5, nullptr, RigInput::Silence);
      expectLessThan(rig.peak(kSecond / 4), kSilent, "no note left hanging");
      expectEquals(rig.synth().engine.voiceCount(), 0);
    }

    beginTest("a mute fades the keys out, and forgets the ones under it");
    {
      SynthRig rig;
      rig.on(48);
      expectGreaterThan(rig.peak(kSecond / 2), kSounding);
      const auto kinks = [&](const std::vector<float>& x) {
        float k = 0.0f;
        for (size_t i = 2; i < x.size(); ++i)
          k = std::max(k, std::abs(x[i] - 2.0f * x[i - 1] + x[i - 2]));
        return k;
      };
      const float before = kinks(rig.samples(kSecond / 2));
      std::vector<float> edge = rig.samples(512);
      rig.engine.toggleMute(rig.keys);
      const auto faded = rig.samples(kSecond / 4);
      edge.insert(edge.end(), faded.begin(), faded.end());
      const float worst = kinks(edge);
      expectLessThan(worst, 3.0f * before, "no click");
      expectLessThan(std::abs(edge.back()), kSilent);
    }

    beginTest("a mute silences it for good; off and on starts from silence");
    {
      SynthRig rig;
      rig.on(60);
      expectGreaterThan(rig.peak(kSecond / 2), kSounding);
      rig.engine.toggleMute(rig.keys);
      rig.drive(kSecond, nullptr, RigInput::Silence);
      expectLessThan(rig.peak(kSecond / 4), kSilent, "muted");
      rig.engine.toggleMute(rig.keys);
      rig.drive(kSecond / 2, nullptr, RigInput::Silence);
      expectLessThan(rig.peak(kSecond / 4), kSilent,
                     "the note went with the mute");
      rig.off(60);
      rig.on(62);
      expectGreaterThan(rig.peak(kSecond / 2), kSounding, "and it plays again");

      expect(rig.engine.setSlotEnabled(rig.keys, rig.slot(), false));
      rig.drive(kSecond / 2, nullptr, RigInput::Silence);
      rig.off(62);  // unheard: the slot is off
      rig.drive(kSecond / 2, nullptr, RigInput::Silence);
      expect(rig.engine.setSlotEnabled(rig.keys, rig.slot(), true));
      expectLessThan(rig.peak(kSecond), kSilent, "nothing comes back");
    }
  }
};

static SynthSlotTests synthSlotTests;

}  // namespace celestrian
