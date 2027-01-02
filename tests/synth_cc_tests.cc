// The keyboard's knobs, faders and pads on the synth (docs/synth.md §7):
// a control takes hold of a dial and never jumps it, an endless encoder
// is found out, a control learned is remembered, and nothing the map
// owns reaches a take.

#include <juce_audio_basics/juce_audio_basics.h>

#include <map>
#include <vector>

#include "../src/audio_engine.h"
#include "../src/clip_node.h"
#include "../src/dsp/synth/cc_map.h"
#include "../src/dsp/synth_slot.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::EngineRig;
using test_utils::RigInput;

namespace {
using namespace dsp::synth;
using juce::MidiMessage;

struct Hands {
  struct Surface : ControlSurface {
    std::map<int, float> dials;
    std::vector<int> pressed;
    int steps = 0;  // of a dial that goes in steps
    float place(int t) const override {
      return dials.count(t) != 0 ? dials.at(t) : 0.5f;
    }
    void turnTo(int t, float p) override {
      dials[t] = steps > 0 ? std::round(p * (float)steps) / (float)steps : p;
    }
    void press(int t) override { pressed.push_back(t); }
  } surface;
  ControlMap map;

  Hands() { map.setLive(true); }
  bool send(const MidiMessage& m) {
    if (!map.takes(m.getRawData(), m.getRawDataSize())) return false;
    map.handle(m.getRawData(), m.getRawDataSize(), &surface);
    return true;
  }
  bool cc(int number, int value, int channel = 1) {
    return send(MidiMessage::controllerEvent(channel, number, value));
  }
  bool on(int note, int channel) {
    return send(MidiMessage::noteOn(channel, note, (juce::uint8)100));
  }
  bool off(int note, int channel) {
    return send(MidiMessage::noteOff(channel, note));
  }
  float dial(const char* key) const {
    return surface.place(controlTargetNamed(key));
  }
};
}  // namespace

class SynthCcTests : public juce::UnitTest {
 public:
  SynthCcTests() : juce::UnitTest("Synth controls", "Synth") {}

  void runTest() override {
    beginTest("a control takes hold of its dial, and never jumps it");
    {
      Hands h;  // m0 at 0.5, on CC 74
      h.cc(74, 10);
      h.cc(74, 40);
      expectEquals(h.dial("m0"), 0.5f, "below it: nothing");
      const auto* b = h.map.bindingOf(controlTargetNamed("m0"));
      const auto at = h.map.waiting(*b, h.surface);
      expect(at.has_value());
      expectWithinAbsoluteError(at.value_or(0.0f), 40.0f / 127.0f, 1e-6f);
      h.cc(74, 62);  // near enough
      expectWithinAbsoluteError(h.dial("m0"), 62.0f / 127.0f, 1e-6f);
      expect(!h.map.waiting(*b, h.surface).has_value(), "held now");
      h.cc(74, 100);
      expectWithinAbsoluteError(h.dial("m0"), 100.0f / 127.0f, 1e-6f);

      // Another sound moves the dial away: it waits again, and a throw
      // right past the dial takes it.
      h.surface.dials[controlTargetNamed("m0")] = 0.3f;
      h.cc(74, 98);
      expectEquals(h.dial("m0"), 0.3f);
      h.cc(74, 20);
      expectWithinAbsoluteError(h.dial("m0"), 20.0f / 127.0f, 1e-6f);
    }

    beginTest("a dial that goes in steps stays held between them");
    {
      Hands h;
      h.surface.steps = 4;
      h.cc(73, 64);
      for (int v = 65; v <= 127; ++v) h.cc(73, v);
      expectEquals(h.dial("arp_div"), 1.0f);
      for (int v = 126; v >= 0; --v) h.cc(73, v);
      expectEquals(h.dial("arp_div"), 0.0f);
    }

    beginTest("an endless encoder is found out, whatever it rests on");
    struct Relative {
      int up, down;
    };
    for (const auto [up, down] :
         {Relative{65, 63}, Relative{1, 127}, Relative{17, 15}}) {
      Hands h;
      h.surface.dials[controlTargetNamed("m0")] = 0.9f;
      h.cc(74, up);
      h.cc(74, up);  // twice running: no knob with a place does that
      const float from = h.dial("m0");
      expect(from > 0.9f && from < 0.95f, juce::String(from));
      for (int i = 0; i < 100; ++i) h.cc(74, up);
      expectEquals(h.dial("m0"), 1.0f, "it stops at the end");
      h.cc(74, down);
      expect(h.dial("m0") < 1.0f && h.dial("m0") > 0.95f, "and comes back");
      expect(
          !h.map.waiting(*h.map.bindingOf(controlTargetNamed("m0")), h.surface)
               .has_value());
    }

    beginTest("an encoder turned down first is found out too");
    {
      Hands h;
      for (int i = 0; i < 10; ++i) h.cc(74, 127);
      expect(h.dial("m0") < 0.5f && h.dial("m0") > 0.4f,
             juce::String(h.dial("m0")));
    }

    beginTest("a fader whose every move is heard twice is still a fader");
    {
      Hands h;
      for (int v = 30; v <= 127; ++v)
        for (int twice = 0; twice < 2; ++twice) h.cc(74, v);
      for (int v = 126; v >= 8; --v)
        for (int twice = 0; twice < 2; ++twice) h.cc(74, v);
      expectWithinAbsoluteError(h.dial("m0"), 8.0f / 127.0f, 1e-6f);
      const auto* b = h.map.bindingOf(controlTargetNamed("m0"));
      expect(b->mode == EncoderMode::Absolute);
    }

    beginTest("a knob that moved on another track's synth takes hold again");
    {
      Hands h;
      const int m0 = controlTargetNamed("m0");
      h.surface.dials[m0] = 0.8f;
      for (int v = 95; v <= 102; ++v) h.cc(74, v);
      const float held = h.dial("m0");
      h.surface.dials[m0] = 0.2f;  // the other track's
      h.cc(74, 60);
      h.cc(74, 40);
      expectEquals(h.dial("m0"), 0.2f);
      h.surface.dials[m0] = held;  // and back
      const auto* b = h.map.bindingOf(m0);
      expect(h.map.waiting(*b, h.surface).has_value());
      h.cc(74, 41);
      expectEquals(h.dial("m0"), held, "no jump");

      // Nor does an encoder that turns out to be a fader jump it.
      Hands e;
      e.surface.dials[m0] = 0.8f;
      for (int i = 0; i < 4; ++i) e.cc(74, 65);
      const float turned = e.dial("m0");
      expect(turned > 0.8f);
      e.cc(74, 20);
      expectEquals(e.dial("m0"), turned);
    }

    beginTest("a button learned from a CC answers the next press");
    {
      Hands h;
      h.map.learn(controlTargetNamed("mutate"));
      h.cc(22, 30);
      expect(h.map.learning() >= 0, "not a press yet");
      h.cc(22, 127);
      expectEquals(h.map.learning(), -1);
      expect(h.surface.pressed.empty());
      h.cc(22, 0);
      h.cc(22, 127);
      expectEquals((int)h.surface.pressed.size(), 1);
    }

    beginTest("a knob swept across its range is never mistaken for one");
    {
      Hands h;
      for (int v = 0; v <= 127; ++v) h.cc(74, v);
      for (int i = 0; i < 5; ++i) h.cc(74, 127);  // against its end
      expectEquals(h.dial("m0"), 1.0f);
      for (int v = 126; v >= 0; --v) h.cc(74, v);
      for (int i = 0; i < 5; ++i) h.cc(74, 0);
      expectEquals(h.dial("m0"), 0.0f);
    }

    beginTest("a slow encoder steps a dial of names");
    {
      Hands h;
      h.surface.steps = 4;
      for (int i = 0; i < 60; ++i) h.cc(73, 65);
      expectEquals(h.dial("arp_div"), 1.0f);
    }

    beginTest("pads press once, on their own channel");
    {
      Hands h;
      expect(h.on(44, 10) && h.off(44, 10), "the map's, both ways");
      expect(h.on(44, 10));
      expectEquals((int)h.surface.pressed.size(), 2);
      expectEquals(h.surface.pressed[0], controlTargetNamed("arp_on"));
      expect(!h.on(44, 1), "that key on the keyboard is a note");
    }

    beginTest("the player's own controls are never the map's");
    {
      Hands h;
      for (int target : {controlTargetNamed("m0"), -1}) {
        h.map.learn(target);
        expect(!h.cc(1, 80) && !h.cc(64, 127) && !h.cc(123, 0));
        expect(!h.send(MidiMessage::pitchWheel(1, 9000)));
        expect(!h.send(MidiMessage::channelPressureChange(1, 50)));
        expect(!h.on(60, 1), "a dial is not learned from a key");
      }
      expect(!h.cc(20, 5), "nor a CC nothing is bound to");
      h.map.setLive(false);
      expect(!h.cc(74, 5), "nor any, with the keys on something else");
    }

    beginTest("learned: one control to a target, one target to a control");
    {
      Hands h;
      const int m0 = controlTargetNamed("m0"), m1 = controlTargetNamed("m1");
      h.map.learn(m0);
      expect(h.cc(20, 64, 3));
      expectEquals(h.map.learning(), -1);
      expectEquals(h.dial("m0"), 0.5f, "teaching it does not turn it");
      expect(!h.cc(74, 1), "its old one is free");
      h.cc(20, 65, 3);
      expectWithinAbsoluteError(h.dial("m0"), 65.0f / 127.0f, 1e-6f);
      expect(!h.cc(20, 65, 4), "on the channel it was learned on");
      h.map.learn(m1);
      h.cc(20, 60, 3);
      expect(h.map.bindingOf(m0) == nullptr);
      expect(h.map.bindingOf(m1) != nullptr);

      const int mutate = controlTargetNamed("mutate");
      h.map.learn(mutate);
      h.on(51, 10);
      h.on(51, 10);
      expectEquals((int)h.surface.pressed.size(), 1);
      expect(h.map.clear(mutate));
      expect(!h.map.clear(mutate));

      ControlMap back;
      expect(
          back.fromVar(juce::JSON::parse(juce::JSON::toString(h.map.toVar()))));
      expectEquals(juce::JSON::toString(back.toVar()),
                   juce::JSON::toString(h.map.toVar()));
      expect(!back.fromVar(juce::JSON::parse("[1,2]")));
      expect(back.bindingOf(m1) != nullptr, "what is no map changes nothing");
      back.fromVar(juce::JSON::parse(
          R"({"schema":"celestrian.synth_controls.v1","controls":[
              {"target":"nope","cc":3},{"target":"m0","cc":500},
              {"target":"m0","cc":64},{"target":"m0","note":60},7,
              {"target":"m2","cc":9}]})"));
      expectEquals((int)back.bindings().size(), 1);
    }

    beginTest("on a track: the dials move, and the take hears only the notes");
    {
      struct Rig : EngineRig {
        void send(const MidiMessage& m) {
          engine.handleIncomingMidiMessage(nullptr, m);
        }
      } rig;
      auto& engine = rig.engine;
      const juce::String keys = test_utils::addNode(engine, "clip");
      engine.addSynthToChain(keys);
      engine.setMidiArmed(keys, true);
      const auto file =
          juce::File::getSpecialLocation(juce::File::tempDirectory)
              .getChildFile("celestrian_test_controls.json");
      file.deleteFile();
      engine.setControlMapFile(file);
      engine.pumpControls();
      rig.drive(EngineRig::BLOCK * 4);
      const auto slot = [&] {
        const juce::var node =
            test_utils::findVar(engine.getGraphState(), keys);
        return (*node["effects"]["chain"].getArray())[0];
      };

      engine.startRecordingInNode(keys);
      rig.send(MidiMessage::noteOn(1, 60, (juce::uint8)100));
      for (int v = 50; v < 90; ++v) {
        rig.send(MidiMessage::controllerEvent(1, 74, v));
        rig.send(MidiMessage::controllerEvent(1, 1, v));
        rig.drive(256, nullptr, RigInput::Silence);
      }
      rig.send(MidiMessage::noteOn(10, 45, (juce::uint8)100));  // latch
      rig.send(MidiMessage::noteOff(10, 45));
      rig.send(MidiMessage::noteOff(1, 60));
      rig.drive(20480, nullptr, RigInput::Silence);
      engine.stopRecordingInNode(keys);
      rig.settle();
      expectWithinAbsoluteError((float)slot()["m0"], 89.0f / 127.0f, 1e-5f);
      expectEquals((float)slot()["arp_latch"], 1.0f);

      auto* clip = dynamic_cast<ClipNode*>(engine.findNodeByUuidForTest(keys));
      expect(clip != nullptr);
      const MidiSequence* seq =
          clip == nullptr ? nullptr : &clip->midiSequence();
      expect(seq != nullptr && seq->count() > 0, "there is a take");
      int wheel = 0;
      for (int i = 0; seq != nullptr && i < seq->count(); ++i) {
        const auto& e = (*seq)[i];
        if ((e.bytes[0] & 0xF0) == 0xB0) {
          expectEquals((int)e.bytes[1], 1, "a control reached the take");
          ++wheel;
        } else {
          expectEquals((int)e.bytes[1], 60, "a pad reached the take");
        }
      }
      expect(wheel > 10, "the mod wheel is played, and recorded");

      // The keys leave the synth: from that moment its knobs are the
      // other track's to record. (The pump has not run in between.)
      const auto plain = test_utils::addNode(engine, "clip");
      const auto turn = [&](const juce::String& id) {
        engine.setMidiArmed(id, true);
        rig.send(MidiMessage::controllerEvent(1, 74, 3));
        rig.drive(EngineRig::BLOCK, nullptr, RigInput::Silence);
      };
      turn(plain);  // taken, it would have let go of the dial
      turn(keys);
      expectWithinAbsoluteError((float)slot()["m0"], 3.0f / 127.0f, 1e-5f);

      // Learned on the page, remembered by the next launch.
      expect(!engine.setSynthLearn("nope"));
      expect(engine.setSynthLearn("m3"));
      expectEquals(
          engine.getGraphState()["synthControls"]["learning"].toString(),
          juce::String("m3"));
      rig.send(MidiMessage::controllerEvent(1, 21, 5));
      rig.drive(EngineRig::BLOCK, nullptr, RigInput::Silence);
      const juce::var controls = engine.getGraphState()["synthControls"];
      expectEquals(controls["learning"].toString(), juce::String());
      expectEquals(controls["bindings"]["m3"].toString(),
                   juce::String("CC 21"));
      expect(controls["waiting"].hasProperty("m3"));
      AudioEngine next;
      next.setControlMapFile(file);
      expectEquals(
          next.getGraphState()["synthControls"]["bindings"]["m3"].toString(),
          juce::String("CC 21"));
      next.resetSynthControls();
      expectEquals(
          next.getGraphState()["synthControls"]["bindings"]["m3"].toString(),
          juce::String("CC 77"));
      file.deleteFile();
    }

    beginTest("the pads: sounds, or a recipe's variations, and mono");
    {
      dsp::SynthSlot slot;
      expect(!slot.activeRecipe().mono);
      slot.setMono(true);
      expect(slot.activeRecipe().mono);
      slot.setPlace("arp_div", 0.49f);
      expectEquals(slot.place("arp_div"), 0.5f, "to the nearest name");
      expectEquals(slot.place("no such dial"), -1.0f);
      // Every dial of the map is one of the slot's.
      for (const auto& t : controlTargets())
        if (!t.button) expect(slot.place(t.key) >= 0.0f, t.key);
    }
  }
};

static SynthCcTests synth_cc_tests;

}  // namespace celestrian
