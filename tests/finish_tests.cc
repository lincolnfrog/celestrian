/**
 * FINISH tests (docs/master_bus.md): the automatic master bus processor.
 *
 * Each stage is held to its defining promise — the lookahead smoother
 * never answers above the target it was fed; the limiter holds the
 * ceiling; Level brings a quiet mix and a loud one to the same target
 * and does not move in silence; Tone leans against a tilt and stays in
 * range; Glue follows the amount — then the source trim: the solver's
 * blame (the biggest contributor comes down first, an opposing child is
 * left alone), and a real stack trimming the child that causes a peak
 * and not the one beside it. Last, through the engine: the root's
 * Finish delay joins the recording compensation, a bounce measures
 * first and renders held, and the slot survives a save.
 */

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "../src/audio_engine.h"
#include "../src/clip_node.h"
#include "../src/dsp/finish.h"
#include "../src/dsp/fx_chain.h"
#include "../src/dsp/source_trim.h"
#include "../src/session_io.h"
#include "../src/stack_node.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::addNode;
using test_utils::committedClip;
using test_utils::contextFor;
using test_utils::EngineRig;
using test_utils::findVar;
using test_utils::NodeContext;
using test_utils::readWav;
using test_utils::RigInput;
using test_utils::rootId;

namespace {

const double SR = 44100.0;

/** `n` samples of noise at `gain`, darkened toward a mix's slope (a
 * one-pole low-pass on white), the same every run. */
std::vector<float> mixNoise(int n, float gain, int seed = 7) {
  juce::Random random(seed);
  std::vector<float> x((size_t)n);
  float low = 0.0f;
  for (auto& v : x) {
    const float white = random.nextFloat() * 2.0f - 1.0f;
    low += 0.08f * (white - low);
    v = gain * (0.25f * white + 3.0f * low);
  }
  return x;
}

float dbOf(float linear) { return 20.0f * std::log10(std::max(linear, 1e-9f)); }

float rmsOf(const float* x, int n) {
  double acc = 0.0;
  for (int i = 0; i < n; ++i) acc += (double)x[i] * x[i];
  return (float)std::sqrt(acc / std::max(1, n));
}

/** Runs `x` through `finish` in blocks, in place. */
void runMono(dsp::FxFinish& finish, std::vector<float>& x, int block = 512) {
  for (size_t at = 0; at < x.size(); at += (size_t)block) {
    finish.process(x.data() + at, (int)std::min<size_t>((size_t)block, x.size() - at));
  }
}

juce::String slotIdOf(AudioEngine& e, const juce::String& uuid,
                      const juce::String& type) {
  const juce::var chain = findVar(e.getGraphState(), uuid)
                              .getProperty("effects", juce::var())
                              .getProperty("chain", juce::var());
  if (auto* entries = chain.getArray())
    for (const auto& entry : *entries)
      if (entry.getProperty("type", "").toString() == type)
        return entry.getProperty("slot", "").toString();
  return {};
}

juce::File writeStereo(const juce::File& dir, const juce::String& name,
                       const std::vector<float>& mono) {
  const juce::File file = dir.getChildFile(name);
  file.deleteFile();
  juce::AudioBuffer<float> audio(2, (int)mono.size());
  audio.copyFrom(0, 0, mono.data(), (int)mono.size());
  audio.copyFrom(1, 0, mono.data(), (int)mono.size());
  juce::WavAudioFormat fmt;
  std::unique_ptr<juce::FileOutputStream> stream(file.createOutputStream());
  std::unique_ptr<juce::AudioFormatWriter> writer(
      fmt.createWriterFor(stream.get(), SR, 2, 32, {}, 0));
  stream.release();
  writer->writeFromAudioSampleBuffer(audio, 0, (int)mono.size());
  return file;
}

}  // namespace

class FinishTests : public juce::UnitTest {
 public:
  FinishTests() : juce::UnitTest("Finish", "DSP") {}

  void runTest() override {
    beginTest("Lookahead gain: never above the delayed sample's target");
    {
      dsp::LookaheadGain gain;
      gain.prepare(45, 0.05, SR);
      expectEquals(gain.delay(), 44);
      expect(gain.idle(), "idle at rest");
      juce::Random random(3);
      const int n = 20000;
      std::vector<float> target((size_t)n, 1.0f), out((size_t)n);
      // Sparse dips of every depth, some back to back.
      for (int i = 0; i < n; ++i) {
        if (random.nextFloat() < 0.01f) target[(size_t)i] = 0.2f + 0.8f * random.nextFloat();
        if (i > 9000 && i < 9100) target[(size_t)i] = 0.5f + 0.004f * (float)(i - 9000);
      }
      for (int i = 0; i < n; ++i) out[(size_t)i] = gain.step(target[(size_t)i]);
      int broken = 0;
      float worst_step = 0.0f;
      for (int i = gain.delay(); i < n; ++i) {
        if (out[(size_t)i] > target[(size_t)(i - gain.delay())] + 1e-6f) ++broken;
        worst_step = std::max(worst_step,
                              std::abs(out[(size_t)i] - out[(size_t)(i - 1)]));
      }
      expectEquals(broken, 0, "answer ≤ the target of the sample it is for");
      expect(worst_step < 0.8f / 44.0f + 1e-4f,
             "every reduction is ramped into (no gain step)");

      // Left alone it returns to exactly unity.
      for (int i = 0; i < (int)SR; ++i) gain.step(1.0f);
      expect(gain.idle() && gain.step(1.0f) == 1.0f, "back to exact unity");
    }

    beginTest("Limiter: the ceiling holds, whatever arrives");
    {
      dsp::FxFinish finish;
      finish.prepare(SR);
      std::vector<float> x = mixNoise((int)SR * 3, 0.2f);
      // Spikes far over full scale.
      for (size_t i = 5000; i < x.size(); i += 7001) x[i] = (i % 2 ? 6.0f : -6.0f);
      runMono(finish, x);
      float peak = 0.0f;
      for (float v : x) peak = std::max(peak, std::abs(v));
      expect(peak <= dsp::FxFinish::kCeiling + 1e-6f,
             "no sample over the ceiling (peak " + juce::String(peak) + ")");
      expect(finish.limitReductionDb() >= 0.0f);
    }

    beginTest("Latency: an impulse comes out the lookahead later");
    {
      dsp::FxFinish finish;
      finish.prepare(SR);
      const int delay = finish.lookaheadSamples();
      expectEquals(delay, dsp::FxFinish::lookaheadWindow(SR) - 1);
      expect(delay >= 40 && delay <= 48, "about 1 ms at 44.1k");
      std::vector<float> x(2048, 0.0f);
      x[100] = 0.25f;
      runMono(finish, x);
      const auto at = std::max_element(x.begin(), x.end()) - x.begin();
      expectEquals((int)at, 100 + delay, "the impulse, delayed by the lookahead");
    }

    beginTest("Level: a quiet mix and a loud one land on the same target");
    {
      const auto settledLufs = [](float gain, float target) {
        dsp::FxFinish finish;
        finish.prepare(SR);
        finish.target_lufs.store(target);
        std::vector<float> x = mixNoise((int)SR * 20, gain);
        runMono(finish, x);
        return finish.outputLufs();
      };
      const float quiet = settledLufs(0.05f, -16.0f);
      const float loud = settledLufs(0.5f, -16.0f);
      expectWithinAbsoluteError(quiet, -16.0f, 1.5f, "the quiet mix at target");
      expectWithinAbsoluteError(loud, -16.0f, 1.5f, "the loud mix at target");
      expectWithinAbsoluteError(quiet, loud, 1.0f,
                                "20 dB apart going in, one level coming out");
      const float lower = settledLufs(0.5f, -18.0f);
      expectWithinAbsoluteError(loud - lower, 2.0f, 0.7f,
                                "the target moves the output by its own amount");
    }

    beginTest("Level: silence moves nothing; the gain stays in range");
    {
      dsp::FxFinish finish;
      finish.prepare(SR);
      std::vector<float> x = mixNoise((int)SR * 10, 0.05f);
      runMono(finish, x);
      const float held = finish.levelDb();
      expect(std::abs(held) > 0.5f, "the follower moved for the mix");
      std::vector<float> silence((size_t)SR * 10, 0.0f);
      runMono(finish, silence);
      // (The gate takes a quarter second to close: a tenth of a dB.)
      expectWithinAbsoluteError(finish.levelDb(), held, 0.15f,
                                "ten seconds of silence: the gain is where it was");

      // A whisper asks for more than the range gives.
      dsp::FxFinish whisper;
      whisper.prepare(SR);
      std::vector<float> faint = mixNoise((int)SR * 30, 0.004f);
      runMono(whisper, faint);
      expect(whisper.levelDb() <= 12.0f + 1e-3f, "the boost stops at +12 dB");
      expect(whisper.levelDb() > 11.0f, "and reaches it for a whisper");
    }

    beginTest("Tone: leans against a tilt, in range; nothing at amount 0");
    {
      const auto toneAfter = [](float amount, bool bright) {
        dsp::FxFinish finish;
        finish.prepare(SR);
        finish.amount.store(amount);
        juce::Random random(11);
        std::vector<float> x((size_t)SR * 40);
        // White, or all lows: two poles at 70 Hz fall 12 dB an octave,
        // far steeper than the slope Tone steers toward.
        float low = 0.0f, lower = 0.0f;
        for (auto& v : x) {
          const float white = random.nextFloat() * 2.0f - 1.0f;
          low += 0.01f * (white - low);
          lower += 0.01f * (low - lower);
          v = bright ? 0.05f * white : 4.0f * lower;
        }
        runMono(finish, x);
        std::array<float, dsp::FxFinish::kToneBands> tone;
        for (int b = 0; b < dsp::FxFinish::kToneBands; ++b)
          tone[(size_t)b] = finish.toneDb(b);
        return tone;
      };
      const auto bright = toneAfter(1.0f, true);
      expect(bright[4] < -0.5f, "white noise: the air comes down");
      expect(bright[0] > 0.5f, "white noise: the sub comes up");
      const auto dark = toneAfter(1.0f, false);
      expect(dark[0] < -0.5f || dark[1] < -0.5f, "all lows: the lows come down");
      for (float g : bright) expect(std::abs(g) <= 3.0f + 1e-3f, "within ±3 dB");
      for (float g : dark) expect(std::abs(g) <= 3.0f + 1e-3f, "within ±3 dB");
      const auto half = toneAfter(0.5f, true);
      for (float g : half) expect(std::abs(g) <= 1.5f + 1e-3f, "amount scales the range");
      const auto none = toneAfter(0.0f, true);
      for (float g : none) expectEquals(g, 0.0f, "amount 0: Tone is flat");
    }

    beginTest("Glue: follows the amount, and is off at 0");
    {
      const auto glueOn = [](float amount) {
        dsp::FxFinish finish;
        finish.prepare(SR);
        finish.amount.store(amount);
        // Loud bursts over a quiet bed: something to glue.
        std::vector<float> x = mixNoise((int)SR * 12, 0.02f);
        for (size_t i = 0; i < x.size(); ++i)
          if ((i / 11025) % 4 == 0) x[i] *= 6.0f;
        float deepest = 0.0f;
        for (size_t at = 0; at < x.size(); at += 512) {
          finish.process(x.data() + at, (int)std::min<size_t>(512, x.size() - at));
          if (at > x.size() / 2) deepest = std::max(deepest, finish.glueReductionDb());
        }
        return deepest;
      };
      expectEquals(glueOn(0.0f), 0.0f, "amount 0: no reduction");
      const float half = glueOn(0.5f), full = glueOn(1.0f);
      expect(half > 0.5f, "amount 0.5 reduces (" + juce::String(half) + " dB)");
      // (Tone works harder at amount 1 too, and takes a little of the
      // level Glue sees: the gap is real but not wide.)
      expect(full > half + 0.15f,
             "amount 1 reduces more (half " + juce::String(half, 2) + " dB, full " +
                 juce::String(full, 2) + " dB)");
      expect(full < 9.0f, "glue, not a squash");
    }

    beginTest("Mono and stereo agree on the same signal");
    {
      dsp::FxFinish mono, stereo;
      mono.prepare(SR);
      stereo.prepare(SR);
      std::vector<float> m = mixNoise((int)SR * 4, 0.05f);
      std::vector<float> l = m, r = m;
      runMono(mono, m);
      for (size_t at = 0; at < l.size(); at += 512) {
        const int n = (int)std::min<size_t>(512, l.size() - at);
        stereo.processStereo(l.data() + at, r.data() + at, n);
      }
      float worst = 0.0f;
      for (size_t i = 0; i < m.size(); ++i)
        worst = std::max({worst, std::abs(m[i] - l[i]), std::abs(l[i] - r[i])});
      expect(worst < 1e-5f, "one signal, one answer (worst " + juce::String(worst) + ")");
    }

    beginTest("Measure, freeze, restore: the bounce's three verbs");
    {
      dsp::FxFinish finish;
      finish.prepare(SR);
      std::vector<float> live = mixNoise((int)SR * 10, 0.05f);
      runMono(finish, live);
      const float live_level = finish.levelDb();

      // Measure a mix 20 dB hotter.
      finish.beginMeasure();
      std::vector<float> hot = mixNoise((int)SR * 3, 0.5f, 9);
      runMono(finish, hot);
      finish.freezeFromMeasure();
      std::vector<float> one(512, 0.0f);
      runMono(finish, one);
      const float frozen = finish.levelDb();
      expectWithinAbsoluteError(frozen, live_level - 20.0f, 1.5f,
                                "held where the measured mix asks");
      // Frozen: nothing it hears moves it.
      std::vector<float> other = mixNoise((int)SR * 5, 0.05f, 5);
      runMono(finish, other);
      expectEquals(finish.levelDb(), frozen, "frozen: the gain does not ride");

      finish.endFreeze();
      runMono(finish, one);
      expectWithinAbsoluteError(finish.levelDb(), live_level, 0.05f,
                                "the live follower is back where it was");
    }

    beginTest("Source trim solve: the cause comes down, from the top");
    {
      const auto solved = [](std::vector<float> x, float ceiling, float floor) {
        std::vector<float> target(x.size(), 1.0f);
        float sum = 0.0f;
        for (float v : x) sum += v;
        dsp::solveSourceTrim(x.data(), (int)x.size(), sum, ceiling, floor,
                             target.data());
        return target;
      };
      const auto fitted = [](const std::vector<float>& x, const std::vector<float>& g) {
        float sum = 0.0f;
        for (size_t k = 0; k < x.size(); ++k) sum += x[k] * g[k];
        return sum;
      };
      // A lone kick over two quiet tracks takes the whole trim.
      std::vector<float> x = {0.9f, 0.2f, 0.1f};
      auto g = solved(x, 1.0f, 0.0f);
      expectWithinAbsoluteError(g[0], 0.7f / 0.9f, 1e-5f, "the kick comes down");
      expect(g[1] == 1.0f && g[2] == 1.0f, "the others are untouched");
      expectWithinAbsoluteError(fitted(x, g), 1.0f, 1e-5f, "the sum fits exactly");

      // Two equal pushers share it.
      x = {0.7f, 0.7f, 0.1f};
      g = solved(x, 1.0f, 0.0f);
      expectWithinAbsoluteError(g[0], 0.45f / 0.7f, 1e-5f);
      expectWithinAbsoluteError(g[1], g[0], 1e-6f, "equal blame, equal trim");
      expectEquals(g[2], 1.0f);

      // The bigger comes down to the smaller first, then both.
      x = {1.0f, 0.6f};
      g = solved(x, 1.5f, 0.0f);
      expectWithinAbsoluteError(g[0], 0.9f, 1e-5f, "only the bigger, while it is bigger");
      expectEquals(g[1], 1.0f);
      g = solved(x, 1.0f, 0.0f);
      expectWithinAbsoluteError(g[0] * 1.0f, 0.5f, 1e-5f, "then both, to one level");
      expectWithinAbsoluteError(g[1] * 0.6f, 0.5f, 1e-5f);

      // A child pushing the other way is left alone and makes room.
      x = {1.0f, -0.3f, 0.5f};
      g = solved(x, 1.0f, 0.0f);
      expectWithinAbsoluteError(g[0], 0.8f, 1e-5f);
      expect(g[1] == 1.0f && g[2] == 1.0f);
      expectWithinAbsoluteError(fitted(x, g), 1.0f, 1e-5f);

      // A negative peak is the same problem mirrored.
      x = {-0.9f, -0.2f, -0.1f};
      g = solved(x, 1.0f, 0.0f);
      expectWithinAbsoluteError(g[0], 0.7f / 0.9f, 1e-5f);

      // The depth is a floor: past it the limiter takes over.
      x = {2.0f, 0.1f};
      g = solved(x, 1.0f, 0.7f);
      expectEquals(g[0], 0.7f, "no deeper than the trim's depth");
    }

    beginTest("Stack: the kick is trimmed, the pad beside it is not");
    {
      const int64_t len = 22050;
      // A quiet pad, and a kick of short hard hits.
      const auto pad = [](int64_t i) {
        return 0.03f * (float)std::sin(2.0 * 3.14159265358979 * 220.0 * (double)i / SR);
      };
      const auto kick = [](int64_t i) {
        const int64_t into = i % 5512;
        return into < 24 ? 0.9f * (float)std::cos(0.2 * (double)into) : 0.0f;
      };
      const auto build = [&](StackNode& stack) {
        stack.addChild(committedClip("Kick", SR, len, kick));
        stack.addChild(committedClip("Pad", SR, len, pad));
        stack.fxChain()->prepare(SR);
      };
      const auto finishOf = [](StackNode& stack) {
        return dynamic_cast<dsp::FinishSlot*>(stack.fxChain()->slots()[4].get());
      };
      // Plays `seconds` in blocks; answers the last second's peak.
      const auto play = [&](StackNode& stack, double seconds, float* kick_trim,
                            float* pad_trim) {
        const int block = 512;
        std::vector<float> l((size_t)block), r((size_t)block);
        float* outs[] = {l.data(), r.data()};
        float peak = 0.0f, k_trim = 0.0f, p_trim = 0.0f;
        const int64_t total = (int64_t)(seconds * SR);
        for (int64_t at = 0; at < total; at += block) {
          std::fill(l.begin(), l.end(), 0.0f);
          std::fill(r.begin(), r.end(), 0.0f);
          NodeContext nc = contextFor(stack, block, at);
          nc.ctx.is_playing = true;
          stack.process(nullptr, outs, 0, 2, nc.ctx);
          if (at >= total - (int64_t)SR) {
            for (float v : l) peak = std::max(peak, std::abs(v));
            k_trim = std::max(k_trim, stack.getChild(0)->source_trim_db.load());
            p_trim = std::max(p_trim, stack.getChild(1)->source_trim_db.load());
          }
        }
        if (kick_trim != nullptr) *kick_trim = k_trim;
        if (pad_trim != nullptr) *pad_trim = p_trim;
        return peak;
      };

      StackNode stack("Mix");
      build(stack);
      auto* finish = finishOf(stack);
      expect(finish != nullptr, "the default rack ends in Finish");
      finish->setParam("amount", 1.0);
      finish->enabled.store(true);
      float kick_trim = 0.0f, pad_trim = 0.0f;
      const float peak = play(stack, 12.0, &kick_trim, &pad_trim);
      expect(kick_trim > 1.0f,
             "the kick is trimmed (" + juce::String(kick_trim) + " dB)");
      expect(kick_trim <= dsp::FxFinish::kTrimDepthDb + 0.01f,
             "no deeper than the trim's depth");
      expectEquals(pad_trim, 0.0f, "the pad is not touched");
      expect(peak <= dsp::FxFinish::kCeiling + 1e-6f, "and the ceiling holds");
      expect(finish->source_trim_live.load(), "the slot knows the trim runs");
      expectEquals(finish->latencySamples(), 2 * finish->finish.lookaheadSamples(),
                   "a stack's Finish delays twice: the trim, then the limiter");

      // Amount 0: the children are delayed alike and nobody is trimmed.
      finish->setParam("amount", 0.0);
      play(stack, 3.0, &kick_trim, &pad_trim);
      expectEquals(kick_trim, 0.0f, "amount 0: no trim");

      // Off: the readouts clear and the stack is what it was without it.
      finish->setParam("amount", 1.0);
      play(stack, 3.0, &kick_trim, nullptr);
      expect(kick_trim > 1.0f, "trimming again");
      finish->enabled.store(false);
      play(stack, 0.1, nullptr, nullptr);
      expectEquals(stack.getChild(0)->source_trim_db.load(), 0.0f,
                   "Finish off: the kick's readout clears");
      StackNode plain("Plain");
      build(plain);
      const auto a = test_utils::renderBlock(stack, 512, 4096);
      const auto b = test_utils::renderBlock(plain, 512, 4096);
      expect(a.left == b.left && a.right == b.right,
             "Finish off: bit for bit the stack without it");

      // On a clip there are no children: one lookahead, no trim.
      auto clip = committedClip("Solo", SR, len, pad);
      clip->fxChain()->prepare(SR);
      auto* clip_finish =
          dynamic_cast<dsp::FinishSlot*>(clip->fxChain()->slots()[4].get());
      clip_finish->enabled.store(true);
      test_utils::renderBlock(*clip, 512, 0);
      expectEquals(clip->fxChain()->finishLatencySamples(),
                   clip_finish->finish.lookaheadSamples(),
                   "a clip's Finish delays once");
    }

    beginTest("Slot: params clamp, meters publish, never saved");
    {
      auto chain = dsp::FxChain::makeDefault();
      chain->prepare(SR);
      auto* slot = chain->slots()[4].get();
      expectEquals(juce::String(slot->typeId()), juce::String("finish"));
      expect(chain->liveFinish() == nullptr, "off by default");
      expectEquals(chain->finishLatencySamples(), 0, "off: no delay");
      expect(slot->setParam("amount", 7.0) && slot->setParam("target", -40.0));
      expect(!slot->setParam("ratio", 2.0), "unknown key refused");
      slot->enabled.store(true);
      expect(chain->liveFinish() == slot, "on: the chain finds it");
      const auto polled = chain->getMetadata()[4];
      expectEquals((double)polled.getProperty("amount", -1.0), 1.0, "amount clamps to 1");
      expectEquals((double)polled.getProperty("target", 0.0), -18.0, "target clamps to −18");
      const juce::var meter = polled.getProperty("meter", juce::var());
      expect(meter.isObject(), "the poll carries the meter");
      expect(meter.getProperty("tone", juce::var()).isArray() &&
                 meter.getProperty("tone", juce::var()).size() ==
                     dsp::FxFinish::kToneBands,
             "five tone gains");
      expect(meter.hasProperty("lufs") && meter.hasProperty("level") &&
                 meter.hasProperty("gr") && meter.hasProperty("limit") &&
                 meter.hasProperty("latency"));
      const auto saved = chain->getMetadata(/*include_persistent_state=*/true)[4];
      expect(!saved.hasProperty("meter"), "the save format carries no meter");
      expect(saved.hasProperty("amount") && saved.hasProperty("target"));
    }

    beginTest("Session: Finish round-trips; an older rack gains it, off");
    {
      StackNode root("Root", /*island_root=*/true);
      auto group = std::make_unique<StackNode>("Drums");
      group->fxChain()->prepare(SR);
      auto* slot = group->fxChain()->slots()[4].get();
      const juce::String slot_uuid = slot->slotUuid();
      slot->setParam("amount", 0.8);
      slot->setParam("target", -11.0);
      slot->enabled.store(true);
      root.addChild(std::move(group));
      auto trip = test_utils::roundTrip(root, SR, "finish_session");
      expect(trip.loaded.ok && trip.loaded.children.size() == 1, "loaded");
      if (trip.loaded.children.size() == 1) {
        const auto meta = trip.loaded.children[0]->fxChain()->getMetadata();
        expectEquals(meta.size(), 5);
        expectEquals(meta[4].getProperty("type", "").toString(), juce::String("finish"));
        expect((bool)meta[4].getProperty("enabled", false), "enabled restored");
        expectWithinAbsoluteError((double)meta[4].getProperty("amount", 0.0), 0.8, 1e-6);
        expectWithinAbsoluteError((double)meta[4].getProperty("target", 0.0), -11.0, 1e-6);
        expectEquals(meta[4].getProperty("slot", "").toString(), slot_uuid,
                     "slot identity persisted");
      }

      // A bundle from before Finish: the group's rack is the old four.
      const juce::File json_file = trip.dir.getChildFile("session.json");
      const juce::var bundle = juce::JSON::parse(json_file.loadFileAsString());
      const juce::var record =
          bundle.getProperty("root", {}).getProperty("nodes", {})[0];
      auto* rack = record.getProperty("effects", {}).getArray();
      expect(rack != nullptr && rack->size() == 5, "the saved rack");
      if (rack != nullptr && rack->size() == 5) {
        rack->remove(4);
        json_file.replaceWithText(juce::JSON::toString(bundle, true));
        const auto old = session_io::load(trip.dir, SR);
        expect(old.children.size() == 1, "the older bundle loads");
        if (old.children.size() == 1) {
          const auto meta = old.children[0]->fxChain()->getMetadata();
          expectEquals(meta.size(), 5, "the rack gains the slot");
          expectEquals(meta[4].getProperty("type", "").toString(),
                       juce::String("finish"), "at its tail");
          expect(!(bool)meta[4].getProperty("enabled", true), "off");
        }
      }
    }

    beginTest("Engine: the root's Finish delay joins the recording compensation");
    {
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      const auto compensation = [&] {
        return (int)(double)engine.getGraphState()
            .getProperty("perf", juce::var())
            .getProperty("latencyCompensationSamples", -1.0);
      };
      const int before = compensation();
      addNode(engine, "clip");
      const juce::String finish = slotIdOf(engine, rootId(engine), "finish");
      expect(finish.isNotEmpty(), "the master rack carries Finish");
      engine.setSlotEnabled(rootId(engine), finish, true);
      rig.drive(1024, nullptr, RigInput::Silence);
      const int window = dsp::FxFinish::lookaheadWindow(SR) - 1;
      expectEquals(compensation(), before + 2 * window,
                   "the master bus's 2 ms is part of where a take lands");
      engine.setSlotEnabled(rootId(engine), finish, false);
      expectEquals(compensation(), before, "off: the device's alone");
    }

    beginTest("Engine: a bounce measures first, renders held, starts on its top");
    {
      const juce::File dir = test_utils::freshTempDir("finish_bounce");
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      // One second: 1000 samples of silence, then a steady quiet mix.
      const int64_t D = 44100;
      const int lead = 1000;
      std::vector<float> content = mixNoise((int)D, 0.01f);
      std::fill(content.begin(), content.begin() + lead, 0.0f);
      const juce::String clip = addNode(engine, "clip");
      expect(engine.importAudio(clip, writeStereo(dir, "mix.wav", content).getFullPathName(), 0),
             "imported");
      rig.drive(1024, nullptr, RigInput::Silence);
      const juce::String root = rootId(engine);
      const juce::String finish = slotIdOf(engine, root, "finish");
      engine.setSlotEnabled(root, finish, true);

      const auto bounce = [&](const char* name) {
        const juce::File wav = dir.getChildFile(name);
        expect(engine.bounce(root, wav.getFullPathName()), "bounced");
        return readWav(wav);
      };
      const juce::AudioBuffer<float> file = bounce("a.wav");
      expect(file.getNumSamples() >= (int)D, "the file covers the span");
      expect(file.getNumSamples() < (int)D + 44100, "and little more");
      expect(file.getMagnitude(0, 0, file.getNumSamples()) <=
                 dsp::FxFinish::kCeiling + 1e-6f,
             "under the ceiling");

      // The head is trimmed: the mix starts where the take's does.
      const float body_rms = rmsOf(file.getReadPointer(0) + 4000, 8000);
      expect(body_rms > 0.01f, "the render carries the mix, lifted");
      int first = 0;
      while (first < file.getNumSamples() &&
             std::abs(file.getSample(0, first)) < 0.05f * body_rms)
        ++first;
      expect(std::abs(first - lead) <= 12,
             "the mix starts at the take's sample " + juce::String(lead) +
                 " (found " + juce::String(first) + ")");

      // Held, not ridden: the mix is as loud at the start as at the end
      // — a follower starting from unity would still be climbing.
      const float early = rmsOf(file.getReadPointer(0) + lead + 500, 6000);
      const float late = rmsOf(file.getReadPointer(0) + (int)D - 7000, 6000);
      expectWithinAbsoluteError(dbOf(early), dbOf(late), 0.8f,
                                "one level across the file");
      expect(dbOf(early) > dbOf(rmsOf(content.data() + lead + 500, 6000)) + 6.0f,
             "and it is the measured level, from the first sample");

      // The same again: the bounce left the live state as it found it.
      const juce::AudioBuffer<float> again = bounce("b.wav");
      expectEquals(again.getNumSamples(), file.getNumSamples());
      float worst = 0.0f;
      const int common = std::min(again.getNumSamples(), file.getNumSamples());
      for (int i = 0; i < common; ++i)
        worst = std::max(worst, std::abs(again.getSample(0, i) - file.getSample(0, i)));
      expect(worst < 1e-3f, "a second bounce is the first (worst " +
                                juce::String(worst) + ")");

      // What was heard is what was bounced: the live follower, given
      // time, plays the loop at the bounced level.
      if (!engine.isPlaying()) engine.togglePlayback();
      rig.drive(D * 14, nullptr, RigInput::Silence);
      const EngineRig::Heard heard = rig.hear(D, RigInput::Silence);
      const float live_db = dbOf(rmsOf(heard.left.data(), (int)D));
      const float file_db = dbOf(rmsOf(file.getReadPointer(0), (int)D));
      expectWithinAbsoluteError(live_db, file_db, 1.5f,
                                "live and bounced agree on the level");
    }
  }
};

static FinishTests finishTests;

}  // namespace celestrian
