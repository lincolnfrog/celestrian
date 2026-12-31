/**
 * FINISH tests (docs/master_bus.md): the automatic master bus processor.
 *
 * Each stage is held to its defining promise — the lookahead smoother
 * never answers above the target it was fed; the limiter holds the
 * ceiling; Level brings a quiet mix and a loud one to the same target
 * and does not move in silence; Tone corrects what the report would
 * warn about — a band outside the reference's range — and nothing
 * else; Glue follows the amount — then the source trim: the solver's
 * blame (the biggest contributor comes down first, an opposing child is
 * left alone), and a real stack trimming the child that causes a peak
 * and not the one beside it. Last, through the engine: the root's
 * Finish delay joins the recording compensation, a bounce measures
 * first and renders held, and the slot survives a save.
 */

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "../src/audio_engine.h"
#include "../src/clip_node.h"
#include "../src/dsp/finish.h"
#include "../src/dsp/fx_chain.h"
#include "../src/dsp/source_trim.h"
#include "../src/master_report.h"
#include "../src/session_io.h"
#include "../src/stack_node.h"
#include "stub_plugin_instance.h"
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

/** Seconds of FIVE TONES, one in the middle of each of ToneBands' bands,
 * at the levels the reference's median song has there
 * (ToneBands::kReferenceShapeDb), each moved by `offset_db`; a band
 * marked `kNoTone` has no tone at all. A mix whose balance is the
 * reference's, or is off it by exactly what is asked. */
constexpr float kNoTone = -1000.0f;
std::vector<float> referenceTones(double seconds,
                                  const std::array<float, 5>& offset_db,
                                  float gain = 0.08f) {
  const std::array<double, 5> hz = {45.0, 155.0, 775.0, 3700.0, 11000.0};
  const int n = (int)(seconds * SR);
  std::vector<float> x((size_t)n, 0.0f);
  for (size_t b = 0; b < hz.size(); ++b) {
    if (offset_db[b] <= kNoTone) continue;
    const double amp =
        gain * std::pow(10.0, (double)(dsp::ToneBands::kReferenceShapeDb[b] +
                                       offset_db[b]) / 20.0);
    const double step = juce::MathConstants<double>::twoPi * hz[b] / SR;
    for (int i = 0; i < n; ++i)
      x[(size_t)i] += (float)(amp * std::sin(0.7 * (double)b + step * (double)i));
  }
  return x;
}

/** What the offline report reads of `n` samples of a mono piece. */
dsp::LoudnessReading reportReads(const float* x, int n) {
  dsp::LoudnessMeter meter(SR);
  meter.process(x, nullptr, n);
  return meter.read();
}

bool warnsOf(const dsp::LoudnessReading& reading, const char* code) {
  for (const auto& w : master_report::judge(reading).warnings)
    if (w.code == code) return true;
  return false;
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

    beginTest("Tone: what the report warns about is what Tone corrects");
    {
      using Gains = std::array<float, dsp::FxFinish::kToneBands>;
      const auto settled = [](dsp::FxFinish& finish) {
        Gains tone;
        for (int b = 0; b < dsp::FxFinish::kToneBands; ++b)
          tone[(size_t)b] = finish.toneDb(b);
        return tone;
      };
      // The gains Tone settles on for a mix off the reference by
      // `offset_db`, 40 s in.
      const auto toneFor = [&](const std::array<float, 5>& offset_db, float amount) {
        dsp::FxFinish finish;
        finish.prepare(SR);
        finish.amount.store(amount);
        std::vector<float> x = referenceTones(40.0, offset_db);
        runMono(finish, x);
        return settled(finish);
      };
      const auto bandName = [](int b) { return juce::String(dsp::ToneBands::name(b)); };
      const auto expectFlat = [&](const Gains& tone, const juce::String& what) {
        for (int b = 0; b < dsp::FxFinish::kToneBands; ++b)
          expectEquals(tone[(size_t)b], 0.0f, what + ": " + bandName(b) + " is left alone");
      };

      // THE REFERENCE'S OWN BALANCE passes as it is, at any amount.
      expectFlat(toneFor({0, 0, 0, 0, 0}, 1.0f), "the reference's shape");

      // INSIDE THE RANGE the reference's songs span, nothing is touched:
      // bass 5 dB under its median song and mids 2.5 dB over are both
      // things a song of the reference does.
      {
        const std::array<float, 5> inside = {0, -5, 2.5f, 0, 0};
        const std::vector<float> mix = referenceTones(4.0, inside);
        const auto reading = reportReads(mix.data(), (int)mix.size());
        expect(reading.balance_read, "a mix to read");
        for (int b = 0; b < dsp::ToneBands::kCount; ++b)
          expectEquals(dsp::ToneBands::outsideDb(b, reading.band_db[(size_t)b]), 0.0f,
                       "the report finds " + bandName(b) + " inside");
        expectFlat(toneFor(inside, 1.0f), "inside the range");
      }

      // OUTSIDE IT, Tone takes off what the report states: a bass 4 dB
      // up reads about 2 dB over the reference's heaviest song, and
      // what the report reads is what comes off. No other band moves.
      {
        const std::array<float, 5> heavy = {0, 4, 0, 0, 0};
        const std::vector<float> mix = referenceTones(4.0, heavy);
        const auto reading = reportReads(mix.data(), (int)mix.size());
        const float over = dsp::ToneBands::outsideDb(1, reading.band_db[1]);
        expect(over > 1.5f && over < 2.6f,
               "the report: bass about 2 dB over (" + juce::String(over, 2) + ")");
        expect(warnsOf(reading, "bass-heavy"), "…and it warns");

        const Gains full = toneFor(heavy, 1.0f);
        expectWithinAbsoluteError(full[1], -over, 0.3f,
                                  "Tone takes off what the report states");
        for (int b : {0, 2, 3, 4})
          expectEquals(full[(size_t)b], 0.0f, bandName(b) + " does not move");
        // The amount is how far Tone may go: ±3 dB at 1, ±1.5 at 0.5.
        const Gains half = toneFor(heavy, 0.5f);
        expectWithinAbsoluteError(half[1], -1.5f, 0.01f, "amount 0.5: 1.5 dB at most");
        expectFlat(toneFor(heavy, 0.0f), "amount 0");
      }

      // A DULL TOP, 8 dB down, is 3.8 dB under the reference's darkest
      // song: Tone lifts it as far as its range goes, and no further.
      {
        const Gains dull = toneFor({0, 0, 0, 0, -8}, 1.0f);
        expectWithinAbsoluteError(dull[4], 3.0f, 0.01f, "lifted to the end of the range");
        for (int b : {0, 1, 2, 3})
          expectEquals(dull[(size_t)b], 0.0f, bandName(b) + " does not move");
      }

      // AN ABSENT BAND is not unbalanced: a mix with no top at all gets
      // no lift there (there is nothing to lift but the noise).
      expectFlat(toneFor({0, 0, 0, 0, kNoTone}, 1.0f), "no top at all");

      // NO MIX, NO TONE: fewer than three bands is a tone, a kick on its
      // own, a noise — the report says nothing of its balance, and Tone
      // does nothing to it.
      expectFlat(toneFor({kNoTone, kNoTone, 0, kNoTone, kNoTone}, 1.0f), "a lone tone");
      expectFlat(toneFor({0, 0, kNoTone, kNoTone, kNoTone}, 1.0f), "a kick-like pair");
      {
        dsp::FxFinish finish;
        finish.prepare(SR);
        finish.amount.store(1.0f);
        juce::Random random(11);
        std::vector<float> white((size_t)SR * 20);
        for (auto& v : white) v = 0.05f * (random.nextFloat() * 2.0f - 1.0f);
        runMono(finish, white);
        expectFlat(settled(finish), "white noise");
      }

      // END TO END: the mix the report warned about, through Finish,
      // comes out a mix whose bass is back at the edge of the
      // reference's range. (Read from the settled tail of the output.)
      {
        dsp::FxFinish finish;
        finish.prepare(SR);
        finish.amount.store(1.0f);
        std::vector<float> x = referenceTones(40.0, {0, 4, 0, 0, 0});
        const auto before = reportReads(x.data(), (int)x.size());
        runMono(finish, x);
        const int tail = (int)SR * 8;
        const auto after = reportReads(x.data() + x.size() - (size_t)tail, tail);
        expect(after.balance_read, "the output is a mix to read");
        const float was = dsp::ToneBands::outsideDb(1, before.band_db[1]);
        const float is = dsp::ToneBands::outsideDb(1, after.band_db[1]);
        expect(was > 1.5f, "before: " + juce::String(was, 2) + " dB over");
        expect(std::abs(is) < 0.4f,
               "after: at the edge of the range (" + juce::String(is, 2) + " dB)");
      }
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
      expectEquals(clip->fxChain()->totalLatencySamples(),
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
      expectEquals(chain->totalLatencySamples(), 0, "off: no delay");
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

    beginTest(
        "Engine: a master plugin's delay joins it too, and comes off a "
        "bounce's head");
    {
      const juce::File dir = test_utils::freshTempDir("master_latency");
      EngineRig rig;
      AudioEngine& engine = rig.engine;
      const auto compensation = [&] {
        return (int)(double)engine.getGraphState()
            .getProperty("perf", juce::var())
            .getProperty("latencyCompensationSamples", -1.0);
      };
      // The stub delays nothing it says it delays: what is measured here
      // is what the engine takes off for it.
      const std::vector<float> content = mixNoise(22050, 0.1f);
      const juce::String clip = addNode(engine, "clip");
      expect(
          engine.importAudio(
              clip, writeStereo(dir, "mix.wav", content).getFullPathName(), 0),
          "imported");
      rig.drive(1024, nullptr, RigInput::Silence);
      const int before = compensation();
      const auto bounce = [&](const char* name) {
        const juce::File wav = dir.getChildFile(name);
        expect(engine.bounce(rootId(engine), wav.getFullPathName()), "bounced");
        return readWav(wav);
      };
      const juce::AudioBuffer<float> plain = bounce("plain.wav");

      auto* root = engine.findNodeByUuidForTest(rootId(engine));
      auto slots = root->fxChain()->slots();
      auto plugin = test_utils::makeStubGainSlot(1.0f);
      auto* slot = plugin.get();
      slots.push_back(std::move(plugin));
      std::unique_ptr<dsp::FxChain> old(root->exchangeFxChain(
          dsp::FxChain::makeFromSlots(std::move(slots)).release()));
      root->fxChain()->prepare(SR);
      expectEquals(compensation(), before, "off: the device's alone");
      slot->enabled.store(true);
      const int delay = test_utils::StubPluginInstance::kLatency;
      expectEquals(compensation(), before + delay, "on: the plugin's too");

      const juce::AudioBuffer<float> file = bounce("late.wav");
      float worst = 0.0f;
      for (int i = 0; i < 20000; ++i)
        worst = std::max(worst, std::abs(file.getSample(0, i) -
                                         plain.getSample(0, i + delay)));
      expect(worst < 1e-6f, "the file starts the delay in (worst " +
                                juce::String(worst) + ")");
    }

    beginTest("Engine: a bounce does not depend on what played before it");
    {
      const juce::File dir = test_utils::freshTempDir("finish_fresh");
      const std::vector<float> loud = mixNoise(44100, 0.6f, 3);
      const std::vector<float> quiet = mixNoise(44100, 0.02f, 9);
      const juce::File loud_wav = writeStereo(dir, "loud.wav", loud);
      const juce::File quiet_wav = writeStereo(dir, "quiet.wav", quiet);
      // The quiet stem alone through the master, after `played` seconds
      // of the loud mix.
      const auto stem = [&](int played, const char* name) {
        EngineRig rig;
        AudioEngine& engine = rig.engine;
        const juce::String a = addNode(engine, "clip");
        const juce::String b = addNode(engine, "clip");
        expect(engine.importAudio(a, loud_wav.getFullPathName(), 0) &&
                   engine.importAudio(b, quiet_wav.getFullPathName(), 0),
               "imported");
        rig.drive(1024, nullptr, RigInput::Silence);
        const juce::String root = rootId(engine);
        engine.setSlotEnabled(root, slotIdOf(engine, root, "finish"), true);
        if (played > 0) {
          if (!engine.isPlaying()) engine.togglePlayback();
          rig.drive((int64_t)SR * played, nullptr, RigInput::Silence);
          engine.togglePlayback();
          rig.drive(1024, nullptr, RigInput::Silence);
        }
        engine.toggleMute(a);
        const juce::File wav = dir.getChildFile(name);
        expect(engine.bounce(root, wav.getFullPathName()), "bounced");
        return readWav(wav);
      };
      const juce::AudioBuffer<float> fresh = stem(0, "fresh.wav");
      const juce::AudioBuffer<float> after = stem(12, "after.wav");
      const int common = std::min(fresh.getNumSamples(), after.getNumSamples());
      expect(common >= 44100, "the whole loop");
      expect(rmsOf(fresh.getReadPointer(0), 44100) > 1e-3f,
             "with the stem in it");
      float worst = 0.0f;
      for (int i = 0; i < 44100; ++i)
        worst = std::max(
            worst, std::abs(after.getSample(0, i) - fresh.getSample(0, i)));
      expect(worst < 1e-4f,
             "the same file (worst " + juce::String(worst, 6) + ")");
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
