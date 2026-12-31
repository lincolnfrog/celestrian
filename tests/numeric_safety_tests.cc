/**
 * NUMBERS THAT ARE NOT AUDIO, and numbers that do not fit.
 *
 * A NaN that enters a recursive filter never leaves it, and a double past
 * an int64_t's range has no integer to convert to, so each way in is
 * held to one answer: a parameter, gain, pan or position that is not a
 * finite number is refused and changes nothing; a sample that is not
 * audio (a file's, a hosted plugin's) is silence, and the sound goes on
 * after it. Beside them, the sizes and rates at the edge: a rack at an
 * 8 kHz rate, the densest MIDI block, radio weights that sum to 2^32.
 */

#include <juce_core/juce_core.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <vector>

#include "../src/audio_engine.h"
#include "../src/bridge_dispatch.h"
#include "../src/dsp/effects.h"
#include "../src/dsp/fx_chain.h"
#include "../src/dsp/loudness.h"
#include "../src/master_report.h"
#include "../src/midi_sequence.h"
#include "../src/plugin_host_service.h"
#include "../src/project_manager.h"
#include "../src/sequence.h"
#include "stub_plugin_instance.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::addNode;
using test_utils::EngineRig;
using test_utils::findVar;
using test_utils::freshTempDir;
using test_utils::RigInput;
using test_utils::rootId;

namespace {

const float kNaN = std::numeric_limits<float>::quiet_NaN();
const float kInf = std::numeric_limits<float>::infinity();

bool allFinite(const std::vector<float>& x) {
  for (const float v : x)
    if (!std::isfinite(v)) return false;
  return true;
}

float peakOf(const std::vector<float>& x, size_t from = 0) {
  float peak = 0.0f;
  for (size_t i = from; i < x.size(); ++i)
    peak = std::max(peak, std::abs(x[i]));
  return peak;
}

}  // namespace

class NumericSafetyTests : public juce::UnitTest {
 public:
  NumericSafetyTests() : juce::UnitTest("Numeric safety", "DSP") {}

  void runTest() override {
    beginTest("a rack parameter that is not a finite number is refused");
    {
      // Each built-in with one of its keys and a value it takes.
      const std::vector<std::tuple<const char*, const char*, double>> rows = {
          {"eq", "low", 3.0},        {"compressor", "amount", 0.4},
          {"echo", "feedback", 0.4}, {"reverb", "mix", 0.4},
          {"finish", "amount", 0.4},
      };
      for (const auto& [type, key, value] : rows) {
        const auto slot = dsp::FxChain::makeBuiltIn(type);
        expect(slot != nullptr, type);
        if (slot == nullptr) continue;
        expect(slot->setParam(key, value),
               juce::String(type) + " takes " + key);
        const auto facts = [&] {
          std::vector<std::shared_ptr<dsp::FxSlot>> slots{slot};
          return juce::JSON::toString(
              dsp::FxChain::makeFromSlots(std::move(slots))->getMetadata());
        };
        const juce::String before = facts();
        for (const double bad : {(double)kNaN, (double)kInf, -(double)kInf})
          expect(!slot->setParam(key, bad), juce::String(type) + " refuses");
        expectEquals(facts(), before, juce::String(type) + " is unchanged");
      }
    }

    beginTest("a rack takes in a fault as silence and plays on");
    {
      auto chain = dsp::FxChain::makeDefault();
      chain->prepare(44100.0);
      for (const auto& slot : chain->slots()) slot->enabled.store(true);
      std::vector<float> l(4096), r(4096);
      const auto tone = [](std::vector<float>& x) {
        for (size_t i = 0; i < x.size(); ++i)
          x[i] = 0.3f * std::sin(0.05f * (float)i);
      };
      tone(l);
      tone(r);
      l[100] = kNaN;
      r[100] = kInf;
      l[200] = -kInf;
      r[200] = 1.0e30f;
      chain->run(l.data(), r.data(), 4096, true);
      expect(allFinite(l) && allFinite(r),
             "the block with the faults is finite");
      tone(l);
      tone(r);
      chain->run(l.data(), r.data(), 4096, true);
      expect(allFinite(l) && allFinite(r), "so is the next");
      expect(peakOf(l, 2048) > 0.05f && peakOf(l) <= 1.0f,
             "and it carries the tone");
    }

    beginTest("a hosted plugin's fault does not reach the slot after it");
    {
      struct FaultyStub : test_utils::StubPluginInstance {
        bool faulty = false;
        void processBlock(juce::AudioBuffer<float>& buffer,
                          juce::MidiBuffer& midi) override {
          StubPluginInstance::processBlock(buffer, midi);
          if (faulty) buffer.setSample(0, 7, kNaN);
        }
      };
      auto plugin = std::make_shared<dsp::Vst3Slot>(
          std::make_unique<FaultyStub>(), "Faulty-uid", "Faulty",
          "/stub/F.vst3");
      auto* stub = static_cast<FaultyStub*>(plugin->instance());
      auto chain = dsp::FxChain::makeFromSlots(
          {plugin, dsp::FxChain::makeBuiltIn("reverb")});
      chain->prepare(44100.0);
      for (const auto& slot : chain->slots()) slot->enabled.store(true);
      std::vector<float> l(512, 0.2f), r(512, 0.2f);
      stub->faulty = true;
      chain->run(l.data(), r.data(), 512, true);
      expect(allFinite(l) && allFinite(r), "the faulty block");
      stub->faulty = false;
      for (int i = 0; i < 8; ++i) {
        std::fill(l.begin(), l.end(), 0.2f);
        std::fill(r.begin(), r.end(), 0.2f);
        chain->run(l.data(), r.data(), 512, true);
      }
      expect(allFinite(l) && allFinite(r), "the reverb rings on, finite");
      expect(peakOf(l) > 0.01f, "with the sound in it");
    }

    beginTest("at 8 kHz every filter stays stable, and the report is finite");
    {
      const double sr = 8000.0;
      const int n = (int)sr * 6;
      juce::Random random(5);
      std::vector<float> l((size_t)n), r((size_t)n);
      for (int i = 0; i < n; ++i)
        l[(size_t)i] = r[(size_t)i] = 0.2f * (random.nextFloat() * 2.0f - 1.0f);

      const juce::File dir = freshTempDir("numeric_8k");
      juce::AudioBuffer<float> audio(2, n);
      audio.copyFrom(0, 0, l.data(), n);
      audio.copyFrom(1, 0, r.data(), n);
      const juce::File file = dir.getChildFile("low.wav");
      {
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::FileOutputStream> stream(
            file.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer(
            fmt.createWriterFor(stream.get(), sr, 2, 32, {}, 0));
        stream.release();
        writer->writeFromAudioSampleBuffer(audio, 0, n);
      }
      const juce::var report = master_report::reportOfFile(file);
      expect((bool)report.getProperty("ok", false), "read");
      const double integrated = report.getProperty("integrated", kNaN);
      expect(
          std::isfinite(integrated) && integrated > -40.0 && integrated < 0.0,
          "a plausible loudness (" + juce::String(integrated) + ")");
      // Each band, as the report publishes it, is a number a mix can have.
      const juce::var bands = report.getProperty("bands", juce::var());
      expect(bands.isArray() && bands.size() > 0, "the bands are read");
      for (int b = 0; b < bands.size(); ++b) {
        const double db = bands[b].isObject()
                              ? (double)bands[b].getProperty("db", kNaN)
                              : (double)bands[b];
        expect(std::isfinite(db) && std::abs(db) < 200.0,
               "band " + juce::String(b) + ": " + juce::String(db));
      }

      auto chain = dsp::FxChain::makeDefault();
      chain->prepare(sr);
      for (const auto& slot : chain->slots()) slot->enabled.store(true);
      for (int at = 0; at + 512 <= n; at += 512)
        chain->run(l.data() + at, r.data() + at, 512, true);
      expect(allFinite(l) && allFinite(r) && peakOf(l) <= 1.0f,
             "the whole rack holds at 8 kHz (peak " + juce::String(peakOf(l)) +
                 ")");
    }

    beginTest(
        "a float file's faults read as silence: in the report, and as "
        "an import");
    {
      const juce::File dir = freshTempDir("numeric_nan_wav");
      const int n = 44100 * 2;
      juce::AudioBuffer<float> audio(1, n);
      for (int i = 0; i < n; ++i)
        audio.setSample(0, i, 0.3f * std::sin(0.05f * (float)i));
      audio.setSample(0, 500, kNaN);
      audio.setSample(0, 600, kInf);
      const juce::File file = dir.getChildFile("bad.wav");
      {
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::FileOutputStream> stream(
            file.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer(
            fmt.createWriterFor(stream.get(), 44100.0, 1, 32, {}, 0));
        stream.release();
        writer->writeFromAudioSampleBuffer(audio, 0, n);
      }
      const double integrated =
          master_report::reportOfFile(file).getProperty("integrated", kNaN);
      expect(std::isfinite(integrated) && integrated > -30.0,
             "the report reads the tone (" + juce::String(integrated) + ")");

      EngineRig rig;
      const juce::String clip = addNode(rig.engine, "clip");
      expect(rig.engine.importAudio(clip, file.getFullPathName(), 0),
             "imported");
      if (!rig.engine.isPlaying()) rig.engine.togglePlayback();
      const EngineRig::Heard heard = rig.hear(n, RigInput::Silence);
      expect(allFinite(heard.left) && allFinite(heard.right),
             "it plays finite");
      expect(peakOf(heard.left, (size_t)n / 2) > 0.1f, "and it plays");
    }

    beginTest("the bridge refuses numbers it cannot take, and changes nothing");
    {
      auto engine_owner = std::make_unique<AudioEngine>();
      AudioEngine& engine = *engine_owner;
      ProjectManager projects{engine};
      projects.setRootForTest(freshTempDir("numeric_projects"));
      PluginHostService plugins(freshTempDir("numeric_plugins"));
      std::map<juce::String, bridge::Handler> table;
      for (auto& method : bridge::engineMethods({engine, projects, plugins}))
        table[method.name] = std::move(method.handler);
      const auto call = [&](const char* name,
                            const juce::Array<juce::var>& args) {
        juce::var answer;
        table.at(name)(args, [&](juce::var v) { answer = std::move(v); });
        return answer;
      };
      const juce::String clip = call("createNode", {"clip"}).toString();
      call("startRecordingInNode", {clip});
      test_utils::driveEngine(engine, 8192, 512);
      call("stopRecordingInNode", {clip});
      test_utils::driveEngine(engine, 1024, 512);
      const juce::String slot = findVar(engine.getGraphState(), clip)
                                    .getProperty("effects", {})
                                    .getProperty("chain", {})[0]
                                    .getProperty("slot", "")
                                    .toString();
      expect(slot.isNotEmpty(), "a rack");
      const juce::var before = test_utils::graphFacts(engine);

      // What a page can send: its NaN and Infinity become null in JSON;
      // the others arrive as they are.
      const juce::var absent;
      for (const juce::var& bad :
           {absent, juce::var((double)kNaN), juce::var((double)kInf),
            juce::var("loud")}) {
        call("setNodeGain", {clip, bad});
        call("setNodePan", {clip, bad});
        call("setSlotParam", {clip, slot, "low", bad});
        expect(!(bool)call("setLoopPoints", {clip, bad, 4096}), "loop start");
        expect(!(bool)call("setLoopPoints", {clip, 0, bad}), "loop end");
        expect(!(bool)call("setTiming", {clip, bad}), "timing");
        expect(!(bool)call("importAudio", {clip, "/nowhere.wav", bad}),
               "import");
        juce::Array<juce::var> segment{juce::var(0), bad};
        juce::Array<juce::var> segments{juce::var(segment)};
        expect(!(bool)call("setSegments", {clip, juce::var(segments)}),
               "segments");
      }
      // Past what an int64_t holds: no conversion is attempted.
      expect(!(bool)call("setLoopPoints", {clip, 1.0e300, 1.0e301}),
             "a huge window");
      expect(!(bool)call("setTiming", {clip, -1.0e300}), "a huge origin");
      // The direct verbs hold the same line.
      engine.setNodeGain(clip, kNaN);
      engine.setNodePan(clip, -kInf);
      expect(!engine.setAlign(clip, std::numeric_limits<int64_t>::min(), false),
             "INT64_MIN is no alignment");
      expectEquals(
          test_utils::firstDifference(before, test_utils::graphFacts(engine)),
          juce::String(), "nothing changed");
      const auto heard = findVar(engine.getGraphState(), clip);
      expectEquals((double)heard.getProperty("gain", -1.0), 1.0, "gain stands");
      expectEquals((double)heard.getProperty("pan", -1.0), 0.0, "pan stands");
    }

    beginTest(
        "a song's lengths and weights that do not fit are left out; "
        "weights that sum to 2^32 still choose");
    {
      Sequence seq;
      seq.steps.resize(3);
      for (auto& step : seq.steps) step.len = 1000;
      // Two weights at 2^31 − 1 and one of 2: 2^32 as a uint32_t is 0.
      seq.steps[0].next = {{0, 2147483647}, {1, 2147483647}, {2, 2}};
      seq.steps[1].next = {{0, 1}};
      seq.steps[2].next = {{0, 1}};
      seq.finalize();
      expectEquals(seq.visit_count, Sequence::kMaxVisits,
                   "it walks to the horizon");

      expectEquals(Sequence::samplesFromVar(1.0e300), (int64_t)0, "too long");
      expectEquals(Sequence::samplesFromVar((double)kNaN), (int64_t)0,
                   "no number");
      expectEquals(Sequence::samplesFromVar(48000.0), (int64_t)48000,
                   "a length");
    }

    beginTest(
        "a hosted instrument's MIDI scratch holds the densest block a "
        "clip can send");
    {
      struct CountingSynth : test_utils::StubSynthInstance {
        int events = 0;
        void processBlock(juce::AudioBuffer<float>& buffer,
                          juce::MidiBuffer& midi) override {
          events = midi.getNumEvents();
          data = midi.data.begin();
          StubSynthInstance::processBlock(buffer, midi);
        }
        const juce::uint8* data = nullptr;
      };
      dsp::Vst3Slot slot(std::make_unique<CountingSynth>(), "Count-uid",
                         "Count", "/stub/C.vst3", /*is_instrument=*/true);
      auto* stub = static_cast<CountingSynth*>(slot.instance());
      slot.prepare(44100.0);
      std::vector<float> l(512), r(512);
      juce::MidiBuffer midi;
      midi.addEvent(juce::MidiMessage::noteOn(1, 60, 1.0f), 0);
      slot.processStereoMidi(l.data(), r.data(), 512, midi);
      const juce::uint8* reserved = stub->data;
      midi.clear();
      for (int i = 0; i < kMaxRenderMidiEvents; ++i)
        midi.addEvent(juce::MidiMessage::noteOn(1, i % 128, 1.0f),
                      i * 512 / kMaxRenderMidiEvents);
      slot.processStereoMidi(l.data(), r.data(), 512, midi);
      expectEquals(stub->events, kMaxRenderMidiEvents, "every event arrives");
      expect(stub->data == reserved, "in the storage reserved at prepare");
    }
  }
};

static NumericSafetyTests numericSafetyTests;

}  // namespace celestrian
