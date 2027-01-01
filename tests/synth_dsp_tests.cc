// The synth's sound engine (docs/synth.md §3–§5): every Material sounds
// and stays inside its bounds, no gesture clicks, notes never leak, and
// no recipe — however wrong — breaks the audio.

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <vector>

#include "../src/dsp/synth/calibrate.h"
#include "../src/dsp/synth/materials.h"
#include "../src/dsp/synth/recipe_compiler.h"
#include "../src/dsp/synth/synth_engine.h"
#include "test_utils.h"

namespace {
using namespace celestrian::dsp;
using namespace celestrian::dsp::synth;
using juce::MidiMessage;

juce::uint8 vel(int v) { return (juce::uint8)v; }

struct Rig {
  std::unique_ptr<SynthEngine> engine = std::make_unique<SynthEngine>();
  std::vector<float> l, r;
  juce::MidiBuffer next;
  BlockClock clock;

  explicit Rig(const SynthRecipe& recipe, double rate = 48000.0) {
    for (int m = 0; m < kMacroCount; ++m)
      engine->dials.macro[(size_t)m].store(
          recipe.macros[(size_t)m].default_value);
    engine->setRecipe(recipe);
    engine->prepare(rate);
  }
  void on(int note, int velocity = 90, int at = 0) {
    next.addEvent(MidiMessage::noteOn(1, note, vel(velocity)), at);
  }
  void off(int note, int at = 0) {
    next.addEvent(MidiMessage::noteOff(1, note), at);
  }
  /** Appends `n` samples in blocks of `block`. */
  void run(int n, int block = 256,
           const std::function<void(int)>& before = nullptr) {
    for (int done = 0; done < n;) {
      const int now = std::min(block, n - done);
      if (before) before(done);
      const size_t at = l.size();
      l.resize(at + (size_t)now);
      r.resize(at + (size_t)now);
      juce::MidiBuffer part;
      part.addEvents(next, 0, now, 0);
      juce::MidiBuffer rest;
      rest.addEvents(next, now, -1, -now);
      next = rest;
      engine->process(l.data() + at, r.data() + at, now, part, clock);
      if (clock.is_playing) clock.island_pos += now;
      done += now;
    }
  }
  float peak(size_t from = 0) const {
    float p = 0.0f;
    for (size_t i = from; i < l.size(); ++i)
      p = std::max({p, std::abs(l[i]), std::abs(r[i])});
    return p;
  }
  bool finite() const {
    for (size_t i = 0; i < l.size(); ++i)
      if (!std::isfinite(l[i]) || !std::isfinite(r[i])) return false;
    return true;
  }
  /** The largest jump of the signal's slope in [from, to): what a click
   * is, whatever the wave under it. */
  float kink(size_t from, size_t to) const {
    float worst = 0.0f;
    for (size_t i = std::max<size_t>(2, from); i < std::min(to, l.size()); ++i)
      worst = std::max(worst, std::abs(l[i] - 2.0f * l[i - 1] + l[i - 2]));
    return worst;
  }
};

/** A pure, dark tone: any click stands out of it. */
SynthRecipe pureTone() {
  SynthRecipe r = defaultRecipe();
  r.base[kOscAShape] = 0.0f;
  r.base[kOscBMix] = 0.0f;
  r.base[kOscBShape] = 0.0f;
  r.base[kPreFilterDrive] = 0.0f;
  r.base[kTapeDrive] = 0.0f;
  r.base[kVelToCutoff] = 0.0f;
  r.base[kAmpSustain] = 0.9f;
  setUniversalMacros(r);
  // The crush holds and rounds samples: it is made of kinks.
  r.macros[4].targets[2].param = kParamCount;
  return r;
}
}  // namespace

class SynthDspTests : public juce::UnitTest {
 public:
  SynthDspTests() : UnitTest("Synth DSP", "Synth") {}

  void runTest() override {
    beginTest("every Material is finite, free of DC and under the ceiling");
    for (int m = 0; m < kMaterialCount; ++m) {
      for (double rate : {44100.0, 48000.0}) {
        for (int note : {24, 48, 72}) {
          Rig rig(material(m), rate);
          rig.on(note, 110);
          rig.run((int)(rate * 0.5));
          const juce::String who =
              juce::String(materialName(m)) + " note " + juce::String(note);
          expect(rig.finite(), who);
          expect(rig.peak() > 0.005f, who + " is silent");
          expect(rig.peak() <= SynthFx::kCeiling + 1.0e-3f, who);
          double sum = 0.0;
          for (float x : rig.l) sum += x;
          expect(std::abs(sum / (double)rig.l.size()) < 0.01, who + " has DC");
        }
      }
    }

    beginTest("the Materials are level with each other");
    for (int m = 0; m < kMaterialCount; ++m)
      expectWithinAbsoluteError(measureLoudness(material(m)), kReferenceLufs,
                                0.5f, materialName(m));

    beginTest("ten hard fingers stay under the ceiling");
    {
      Rig rig(material(2));
      for (int i = 0; i < 10; ++i) rig.on(36 + i * 4, 127);
      rig.run(24000);
      expect(rig.finite() && rig.peak() <= SynthFx::kCeiling + 1.0e-3f);
    }

    beginTest("the grit dials keep the level");
    {
      SynthRecipe clean = material(2);
      clean.base[kTapeDrive] = 0.0f;
      SynthRecipe driven = clean;
      driven.base[kTapeDrive] = 1.0f;
      expectWithinAbsoluteError(measureLoudness(driven), measureLoudness(clean),
                                1.5f);
    }

    beginTest("a macro at its default adds nothing");
    for (int m = 0; m < kMaterialCount; ++m) {
      const SynthRecipe r = material(m);
      std::array<float, kMacroCount> macros;
      for (int k = 0; k < kMacroCount; ++k)
        macros[(size_t)k] = r.macros[(size_t)k].default_value;
      std::array<float, kParamCount> out;
      effectiveParams(r, macros, out);
      expect(out == r.base, materialName(m));
    }

    beginTest("the output stage starts where it means to be");
    {
      // Drive, its bias and its makeup glide: begun from the wrong place,
      // the first note after a load is another sound.
      FxControl c;
      c.drive = 0.8f;
      c.trim = 0.5f;
      const auto first = [&](int silence) {
        SynthFx fx;
        fx.prepare(48000.0);
        std::vector<float> l((size_t)silence + 64), r;
        for (int i = 0; i < 64; ++i)
          l[(size_t)(silence + i)] = 0.3f * std::sin(0.1f * (float)i);
        r = l;
        for (int at = 0; at < (int)l.size(); at += 32)
          fx.process(l.data() + at, r.data() + at, 32, c, at == 0);
        return std::vector<float>(l.end() - 64, l.end());
      };
      const auto fresh = first(0), settled = first(32 * 200);
      for (size_t i = 0; i < 64; ++i)
        expectWithinAbsoluteError(fresh[i], settled[i], 1.0e-3f);
    }

    beginTest("a sound chosen in silence starts at its own level");
    {
      SynthRecipe loud = pureTone(), soft = pureTone();
      loud.trim_db = 24.0f;
      soft.trim_db = -24.0f;
      for (int late : {0, 5}) {  // on the control tick, and inside one
        Rig rig(loud), fresh(soft);
        rig.on(48);
        rig.off(48, 4800);
        rig.run(48000 * 4);
        rig.engine->setRecipe(soft);
        rig.run(48000);  // long past every glide
        fresh.run(48000);
        const size_t at = rig.l.size(), from = fresh.l.size();
        rig.on(48, 127, late);
        fresh.on(48, 127, late);
        rig.run(48);
        fresh.run(48);
        expectLessThan(rig.peak(at), 3.0f * fresh.peak(from) + 1.0e-6f);
      }
    }

    beginTest("no FM ratio is on a knob");
    for (int m = 0; m < kMaterialCount; ++m) {
      const SynthRecipe r = material(m);
      for (const auto& macro : r.macros)
        for (int t = 0; t < macro.target_count; ++t)
          expect(macro.targets[(size_t)t].param != kFmRatio, materialName(m));
    }

    beginTest("no dial and no recipe change clicks");
    {
      // The yardstick: the same held notes with nothing touched.
      const auto kinkOf = [&](const std::function<void(Rig&, int)>& act) {
        Rig rig(pureTone());
        rig.on(48);
        rig.on(55);
        rig.run(12000);
        rig.run(24000, 128, [&](int at) { act(rig, at); });
        expect(rig.finite());
        return rig.kink(12000, 36000);
      };
      const float still = kinkOf([](Rig&, int) {});
      for (int m = 0; m < kMacroCount; ++m) {
        const float moved = kinkOf([m](Rig& rig, int at) {
          if (at == 1280) rig.engine->dials.macro[(size_t)m].store(1.0f);
          if (at == 12800) rig.engine->dials.macro[(size_t)m].store(0.0f);
        });
        // Grit makes harmonics and tone lets them through: a rounder or
        // a brighter wave bends more, so the bound is loose there; a
        // click is far past either.
        expect(moved < std::max(still * 6.0f, 0.012f),
               juce::String("macro ") + juce::String(m) + ": " +
                   juce::String(moved, 5) + " against " +
                   juce::String(still, 5));
      }
      SynthRecipe other = pureTone();
      other.base[kFilterMode] = 1.0f;
      other.base[kSubLevel] = 0.6f;
      other.base[kSubOctave] = -2.0f;
      other.base[kLfoTarget] = 1.0f;
      other.base[kLfoDepth] = 0.4f;
      const float swapped = kinkOf([&](Rig& rig, int at) {
        if (at == 1280) rig.engine->setRecipe(other);
      });
      expect(swapped < std::max(still * 6.0f, 0.012f),
             "recipe swap: " + juce::String(swapped, 5));
    }

    beginTest("sixteen notes on twelve voices: no click, none left behind");
    {
      Rig rig(pureTone());
      for (int i = 0; i < 16; ++i) {
        rig.on(48 + i);
        rig.run(1500);
      }
      const float worst = rig.kink(1500, rig.l.size());
      expect(worst < 0.03f, juce::String(worst, 5));
      expect(rig.engine->voiceCount() == SynthEngine::kMaxVoices);
      for (int i = 0; i < 16; ++i) rig.off(48 + i);
      rig.run(96000);
      expectEquals(rig.engine->voiceCount(), 0);
      expect(!rig.engine->isSounding());
    }

    beginTest("sixteen notes at once, let go before they strike");
    {
      Rig rig(pureTone());
      for (int i = 0; i < 16; ++i) rig.on(48 + i);
      rig.run(32);
      for (int i = 0; i < 16; ++i) rig.off(48 + i);
      rig.run(96000);
      expectEquals(rig.engine->voiceCount(), 0);
    }

    beginTest("mono: the last key wins, slides, and hands back");
    {
      SynthRecipe r = pureTone();
      r.mono = true;
      r.base[kGlide] = 30.0f;
      r.base[kPitchDrift] = r.base[kVoiceSlop] = r.base[kTapeWow] = 0.0f;
      Rig rig(r);
      const auto pitch = [&](size_t from) {
        int crossings = 0;
        for (size_t i = from + 1; i < rig.l.size(); ++i)
          crossings += rig.l[i - 1] < 0.0f && rig.l[i] >= 0.0f ? 1 : 0;
        return crossings * 48000.0 / (double)(rig.l.size() - from);
      };
      rig.on(57);  // 220 Hz
      rig.run(24000);
      expectEquals(rig.engine->voiceCount(), 1);
      rig.on(69);
      rig.run(48000);
      expectWithinAbsoluteError(pitch(48000), 440.0, 4.0);
      expect(rig.kink(23000, 30000) < 0.01f);
      rig.off(69);
      rig.run(48000);
      expectWithinAbsoluteError(pitch(96000), 220.0, 4.0);
      rig.off(57);
      rig.run(48000);
      expectEquals(rig.engine->voiceCount(), 0);
    }

    beginTest("the pedal holds what the fingers let go");
    {
      Rig rig(pureTone());
      rig.next.addEvent(MidiMessage::controllerEvent(1, 64, 127), 0);
      rig.on(60);
      rig.off(60, 100);
      rig.run(48000);
      expectEquals(rig.engine->voiceCount(), 1);
      rig.next.addEvent(MidiMessage::controllerEvent(1, 64, 0), 0);
      rig.run(48000);
      expectEquals(rig.engine->voiceCount(), 0);
    }

    beginTest("a finger and a take on one key: it ends with the last");
    {
      Rig rig(pureTone());
      rig.on(60);
      rig.on(60, 80, 50);
      rig.off(60, 200);
      rig.run(24000);
      expectEquals(rig.engine->voiceCount(), 1);
      rig.off(60);
      rig.run(48000);
      expectEquals(rig.engine->voiceCount(), 0);
    }

    beginTest("all sound off is silence, at once and without a click");
    {
      Rig rig(pureTone());
      rig.on(60);
      rig.run(12000);
      rig.next.addEvent(MidiMessage::allNotesOff(1), 0);
      rig.next.addEvent(MidiMessage::allSoundOff(1), 0);
      rig.run(9600);
      expect(rig.kink(11990, 21600) < 0.01f);
      expect(rig.peak(12000 + 4800) < 1.0e-3f);
      expectEquals(rig.engine->voiceCount(), 0);
    }

    beginTest("the same events give the same samples, however blocks fall");
    for (int m : {0, 3, 7}) {
      const auto render = [&](int block) {
        Rig rig(material(m));
        rig.clock = {91337, 500000, 1234, true};
        rig.engine->dials.arp_on.store(m == 0 ? 1.0f : 0.0f);
        rig.on(48, 90, 77);
        rig.on(55, 90, 1301);
        rig.off(48, 20011);
        rig.on(60, 100, 20500);
        rig.run(48000, block);
        return rig;
      };
      const Rig a = render(512), again = render(512), b = render(37);
      expect(a.l == again.l && a.r == again.r, "repeat");
      expect(a.l == b.l && a.r == b.r, "blocks of 37");
    }

    beginTest("mutate stays near, stays in range, keeps the voicing");
    {
      const SynthRecipe from = material(0);
      for (int seed = 1; seed <= 200; ++seed) {
        const SynthRecipe to = mutateRecipe(from, (uint64_t)seed);
        for (int p = 0; p < kParamCount; ++p)
          expect(to.base[(size_t)p] == clampParam(p, to.base[(size_t)p]));
        expect(to.base[kOscBSemi] == from.base[kOscBSemi]);
        expect(to.base[kSubOctave] == from.base[kSubOctave]);
        expect(to.base[kFmRatio] == from.base[kFmRatio]);
        expect(to.mono == from.mono);
        expect(to.base[kFilterRes] <= 0.65f);
      }
      expect(mutateRecipe(from, 5).base == mutateRecipe(from, 5).base);
      expect(mutateRecipe(from, 5).base != mutateRecipe(from, 6).base);
      SynthRecipe levelled = mutateRecipe(from, 9);
      levelled.trim_db = calibratedTrimDb(levelled);
      expectWithinAbsoluteError(measureLoudness(levelled), kReferenceLufs,
                                0.5f);
    }

    testCompiler();
  }

 private:
  void testCompiler() {
    beginTest("a recipe reads: names, clamps, warnings, variations");
    {
      const auto out = compileRecipe(juce::String(R"({
        "schema": "celestrian.synth_recipe.v1",
        "name": "Dusty Midnight Rhodes", "material": "dusty rhodes",
        "voice_mode": "mono", "trim_db": -1.5,
        "base": { "osc_b_mode": "fm", "filter_mode": "lp24",
                  "filter_cutoff_hz": 99999, "sparkle": 3,
                  "lfo1_sync": "1/6", "amp_decay_ms": 700 },
        "macros": [ { "label": "bark", "default": 0.4, "targets": [
            { "param": "fm_depth", "lo": -0.18, "hi": 0.45 },
            { "param": "filter_mode", "lo": 0, "hi": 1 } ] } ],
        "arp": { "enabled": true, "division": "1/16", "pattern": "chord",
                 "swing": 0.6 },
        "variations": [ { "name": "Dry", "trim_db": 0,
                          "base_overrides": { "amp_decay_ms": 200 } } ]
      })"));
      expect(out.ok, out.error);
      const SynthRecipe& r = out.bank.recipe;
      expectEquals(juce::String(r.name), juce::String("Dusty Midnight Rhodes"));
      expect(r.mono);
      expectEquals(r.trim_db, -1.5f);
      expectEquals(r.base[kFilterCutoff], 16000.0f);
      expectEquals(r.base[kFilterMode], 0.0f);
      expectEquals(r.base[kLfoSync], 5.0f);
      // Unsaid: from the material.
      expectEquals(r.base[kFmRatio], material(0).base[kFmRatio]);
      expectEquals(juce::String(r.macros[0].label), juce::String("bark"));
      expectEquals(r.macros[0].target_count, 1);
      expectEquals(juce::String(r.macros[1].label), juce::String("snap"));
      expectEquals((int)out.bank.arp.size(), 4);
      expectEquals((int)out.bank.variations.size(), 1);
      expectEquals(out.bank.variations[0].recipe.base[kAmpDecay], 200.0f);
      expectEquals(out.warnings.size(), 3, out.warnings.joinIntoString(" | "));
    }

    beginTest("a recipe with no trim is levelled");
    {
      const auto out = compileRecipe(juce::String(
          R"({"base": {"filter_cutoff_hz": 200, "sub_level": 1}})"));
      expect(out.ok);
      expectWithinAbsoluteError(measureLoudness(out.bank.recipe),
                                kReferenceLufs, 0.5f);
    }

    beginTest("a bank written out reads back the same");
    for (int m = 0; m < kMaterialCount; ++m) {
      RecipeBank bank;
      bank.recipe = material(m);
      bank.variations.push_back({"Other", mutateRecipe(material(m), 3)});
      bank.notes = "a note";
      const juce::String text = juce::JSON::toString(recipeToVar(bank));
      const auto back = compileRecipe(text);
      expect(back.ok, back.error);
      expectEquals(back.warnings.size(), 0,
                   back.warnings.joinIntoString(" | "));
      expectEquals(juce::JSON::toString(recipeToVar(back.bank)), text,
                   materialName(m));
    }

    beginTest("the example in docs/synth.md is a recipe, to the letter");
    {
      const auto doc = celestrian::test_utils::findSharedFile("docs/synth.md");
      const auto example = doc.loadFileAsString()
                               .fromFirstOccurrenceOf("### 8.1", false, false)
                               .fromFirstOccurrenceOf("```json", false, false)
                               .upToFirstOccurrenceOf("```", false, false);
      const CompileResult read = compileRecipe(example);
      expect(read.ok, read.error);
      expect(read.warnings.isEmpty(), read.warnings.joinIntoString("; "));
      expectEquals((int)read.bank.variations.size(), 2);
    }

    beginTest("what is not a recipe fails and says why");
    for (const char* text :
         {"", "{", "[1, 2]", "\"hello\"", "{\"base\": {\"sub_level\": }}",
          R"({"schema": "celestrian.synth_recipe.v9"})"}) {
      const auto out = compileRecipe(juce::String(text));
      expect(!out.ok && out.error.isNotEmpty(), text);
    }

    beginTest("fuzz: no recipe, however wild, breaks the audio");
    {
      auto random = getRandom();
      for (int round = 0; round < 60; ++round) {
        auto* base = new juce::DynamicObject();
        for (const auto& p : kParams) {
          const int kind = random.nextInt(8);
          const float at = random.nextFloat();
          base->setProperty(
              p.key, kind == 0   ? juce::var(1.0e9)
                     : kind == 1 ? juce::var(-1.0e9)
                     : kind == 2
                         ? juce::var(std::numeric_limits<double>::quiet_NaN())
                     : kind == 3 ? juce::var("junk")
                     : kind == 4 ? juce::var(at < 0.5f ? p.min : p.max)
                                 : juce::var(p.min + at * (p.max - p.min)));
        }
        auto* o = new juce::DynamicObject();
        const juce::var json(o);
        o->setProperty("base", juce::var(base));
        o->setProperty("trim_db", round % 2 == 0 ? 1.0e9 : -3.0);
        o->setProperty("voice_mode", round % 3 == 0 ? "mono" : "poly");
        if (round % 5 == 0) o->setProperty("macros", "none");
        const auto out = compileRecipe(json);
        expect(out.ok, out.error);
        Rig rig(out.bank.recipe);
        for (int m = 0; m < kMacroCount; ++m)
          rig.engine->dials.macro[(size_t)m].store(random.nextFloat());
        for (int i = 0; i < 6; ++i)
          rig.on(random.nextInt(128), 1 + random.nextInt(127), i * 500);
        rig.next.addEvent(MidiMessage::pitchWheel(1, 16383), 2000);
        rig.next.addEvent(MidiMessage::controllerEvent(1, 1, 127), 3000);
        rig.run(12000);
        expect(rig.finite() && rig.peak() <= SynthFx::kCeiling + 0.2f,
               "round " + juce::String(round) + " peak " +
                   juce::String(rig.peak()));
      }
    }
  }
};

static SynthDspTests synth_dsp_tests;
