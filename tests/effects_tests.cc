#include <juce_core/juce_core.h>

#include <cmath>
#include <limits>
#include <vector>

#include "../src/clip_node.h"
#include "../src/dsp/effects.h"
#include "../src/dsp/fx_chain.h"
#include "../src/stack_node.h"
#include "test_utils.h"

namespace celestrian {

using test_utils::committedClip;
using test_utils::makeSine;
using test_utils::peakOf;
using test_utils::contextFor;
using test_utils::NodeContext;

/**
 * Built-in effects (src/dsp/effects.h): canonical-behavior tests.
 * Each effect is checked for its DEFINING audible property plus the
 * disabled-is-identity contract, on the mono path and — where the
 * stereo path promises the same numbers — on processStereo too; the
 * rack is checked in the real clip/stack process paths. The laws only
 * the stereo path has are in effects_stereo_tests.cc.
 */
class EffectsTests : public juce::UnitTest {
 public:
  EffectsTests() : juce::UnitTest("Effects", "DSP") {}

  /** RMS of a sine processed through fn, after a settle period. */
  template <typename Fn>
  static float sineRms(double freq, double sr, int n, Fn&& fn) {
    std::vector<float> x = makeSine(freq, sr, n);
    fn(x.data(), n);
    double acc = 0.0;
    const int settle = n / 2;
    for (int i = settle; i < n; ++i) acc += x[(size_t)i] * x[(size_t)i];
    return (float)std::sqrt(acc / (n - settle));
  }

  void runTest() override {
    const double sr = 44100.0;

    beginTest("EQ: shelves boost their bands, flat is identity");
    {
      dsp::FxEQ eq;
      eq.prepare(sr);
      // Flat EQ ≈ identity
      const float flat =
          sineRms(1000.0, sr, 8192, [&](float* x, int n) { eq.process(x, n); });
      expectWithinAbsoluteError(flat, 0.707f, 0.02f, "flat EQ passes through");

      // +12 dB low shelf: a 60 Hz sine gains ~4×
      eq.low_db.store(12.0f);
      eq.markDirty();
      eq.prepare(sr);  // reset state between measurements
      eq.markDirty();
      const float low =
          sineRms(60.0, sr, 16384, [&](float* x, int n) { eq.process(x, n); });
      expectGreaterThan(low, 0.707f * 3.0f, "low shelf boosts 60 Hz");

      // …while 6 kHz is nearly untouched by the low shelf
      eq.prepare(sr);
      eq.markDirty();
      const float hi =
          sineRms(6000.0, sr, 8192, [&](float* x, int n) { eq.process(x, n); });
      expectWithinAbsoluteError(hi, 0.707f, 0.05f,
                                "low shelf leaves highs alone");
    }

    beginTest("EQ: the low-cut removes lows only when on; the mid sweeps");
    {
      // Off (the default) leaves 40 Hz alone; on at 400 Hz it cuts it.
      const auto rmsAt = [&](double hz, float cut, float freq, float mid) {
        dsp::FxEQ eq;
        eq.low_cut.store(cut);
        eq.mid_freq.store(freq);
        eq.mid_db.store(mid);
        eq.prepare(sr);
        return sineRms(hz, sr, 16384, [&](float* x, int n) { eq.process(x, n); });
      };
      expectWithinAbsoluteError(rmsAt(40.0, 0.0f, 0.5f, 0.0f), 0.707f, 0.01f,
                                "low-cut off passes 40 Hz");
      expectLessThan(rmsAt(40.0, 1.0f, 0.5f, 0.0f), 0.707f * 0.05f,
                     "low-cut at 400 Hz removes 40 Hz");
      expectWithinAbsoluteError(rmsAt(4000.0, 1.0f, 0.5f, 0.0f), 0.707f, 0.02f,
                                "…and leaves 4 kHz alone");
      // The dial is logarithmic: 0 / 0.5 / 1 → 200 Hz / 1 kHz / 5 kHz.
      expectWithinAbsoluteError(dsp::FxEQ::midFreqHz(0.5), 1000.0, 0.01);
      expectWithinAbsoluteError(dsp::FxEQ::midFreqHz(0.0), 200.0, 0.01);
      expectWithinAbsoluteError(dsp::FxEQ::midFreqHz(1.0), 5000.0, 0.01);
      expectEquals(dsp::FxEQ::lowCutHz(0.0), 0.0, "low-cut 0 is off");
      // +12 dB at the swept centre: 3 kHz lifts when the mid sits there,
      // not when it sits at 1 kHz.
      const double pos3k = std::log(3000.0 / 200.0) / std::log(25.0);
      expectGreaterThan(rmsAt(3000.0, 0.0f, (float)pos3k, 12.0f), 0.707f * 3.5f,
                        "the swept mid boosts 3 kHz");
      expectLessThan(rmsAt(3000.0, 0.0f, 0.5f, 12.0f), 0.707f * 2.5f,
                     "a 1 kHz mid boosts 3 kHz less");
    }

    beginTest("Every dial glides: a jump in a parameter never steps the "
              "signal");
    {
      // A steady 200 Hz sine; mid-way the dial jumps. The largest
      // sample-to-sample change must stay near the sine's own slope
      // (a click would be a step far above it).
      const auto worstStep = [&](auto& fx, auto&& jump) {
        std::vector<float> x = makeSine(200.0, sr, 8192, 0.5f);
        fx.process(x.data(), 4096);
        jump();
        fx.process(x.data() + 4096, 4096);
        float worst = 0.0f;
        for (size_t i = 4000; i < 4400; ++i)
          worst = std::max(worst, std::abs(x[i + 1] - x[i]));
        return worst;
      };
      // The sine's own largest step: 0.5 · 2π · 200 / sr ≈ 0.0142.
      const float slope = 0.5f * 2.0f * 3.14159265f * 200.0f / (float)sr;
      {
        dsp::FxEQ eq;
        eq.prepare(sr);
        expectLessThan(worstStep(eq, [&] { eq.low_db.store(12.0f); }),
                       slope * 4.5f, "EQ gain jump glides");
      }
      {
        dsp::FxCompressor comp;
        comp.amount.store(0.0f);
        comp.prepare(sr);
        expectLessThan(worstStep(comp, [&] { comp.gain_db.store(12.0f); }),
                       slope * 2.0f, "compressor trim jump glides");
      }
      {
        dsp::FxEcho echo;
        echo.mix.store(0.0f);
        echo.prepare(sr);
        expectLessThan(worstStep(echo, [&] { echo.mix.store(1.0f); }),
                       slope * 2.5f, "echo mix jump glides");
      }
      {
        dsp::FxReverb rv;
        rv.mix.store(0.0f);
        rv.prepare(sr);
        expectLessThan(worstStep(rv, [&] { rv.mix.store(1.0f); }),
                       slope * 2.0f, "reverb mix jump glides");
      }
    }

    beginTest("Compressor: more amount, more reduction; characters differ; "
              "auto makeup evens the level");
    {
      const auto run = [&](float amount, int character, float amp) {
        dsp::FxCompressor comp;
        comp.amount.store(amount);
        comp.character.store((float)character);
        comp.prepare(sr);
        std::vector<float> x = makeSine(440.0, sr, 32768, amp);
        comp.process(x.data(), (int)x.size());
        return std::make_pair(peakOf(x, x.size() / 2, x.size()),
                              comp.currentGainReductionDb());
      };
      // Amount 0 is (near) transparent, also for a loud signal.
      expectWithinAbsoluteError(run(0.0f, 1, 0.5f).first, 0.5f, 0.02f,
                                "amount 0 leaves the level alone");
      // More amount: more gain reduction.
      const float gr_half = run(0.5f, 1, 1.0f).second;
      const float gr_full = run(1.0f, 1, 1.0f).second;
      expectGreaterThan(gr_half, 3.0f, "amount 0.5 compresses a loud sine");
      expectGreaterThan(gr_full, gr_half, "amount 1 compresses harder");
      // Squash reduces more than Gentle at the same amount.
      expectGreaterThan(run(0.5f, 2, 1.0f).second, run(0.5f, 0, 1.0f).second,
                        "Squash grabs more than Gentle");
      // The levelling the dial is for: 12 dB of input difference comes
      // out as clearly less.
      const float loud = run(1.0f, 1, 1.0f).first;
      const float quiet = run(1.0f, 1, 0.25f).first;
      expectLessThan(20.0f * std::log10(loud / quiet), 8.0f,
                     "a 12 dB input spread comes out narrower");
      // Auto makeup: a typical −6 dB peak at amount 0.5 comes out
      // within a few dB of where it went in, not 9 dB down.
      const float typical = run(0.5f, 1, 0.5f).first;
      expectGreaterThan(typical, 0.5f * 0.7f, "auto makeup restores level");
      expectLessThan(typical, 0.5f * 1.1f, "…without boosting it");
      // The static curve: zero below the knee, the full slope above it.
      expectEquals(dsp::FxCompressor::staticReductionDb(-40.0f, -20.0f, 4.0f, 6.0f),
                   0.0f);
      expectWithinAbsoluteError(
          dsp::FxCompressor::staticReductionDb(0.0f, -20.0f, 4.0f, 6.0f), 15.0f,
          1e-4f);
    }

    beginTest("Echo: repeats land at the delay, darken, and bounce when "
              "ping-pong is on");
    {
      // Energy of |x| in a window around a position.
      const auto energyNear = [](const std::vector<float>& x, int at) {
        float e = 0.0f;
        for (int i = std::max(0, at - 8); i < std::min((int)x.size(), at + 64);
             ++i)
          e += std::abs(x[(size_t)i]);
        return e;
      };
      for (const bool stereo : {false, true}) {
        const juce::String path = stereo ? " (stereo L)" : " (mono)";
        dsp::FxEcho echo;
        echo.time_s.store(0.1f);  // 4410 samples
        echo.feedback.store(0.5f);
        echo.mix.store(0.8f);
        echo.tone.store(1.0f);
        echo.prepare(sr);
        std::vector<float> x(16384, 0.0f), right(16384, 0.0f);
        x[0] = 1.0f;
        if (stereo) {
          echo.processStereo(x.data(), right.data(), (int)x.size());
          expectWithinAbsoluteError(peakOf(right), 0.0f, 1.0e-6f,
                                    "R stays silent: its line is its own");
        } else {
          echo.process(x.data(), (int)x.size());
        }
        expectWithinAbsoluteError(x[0], 1.0f, 0.001f, "dry passes through" + path);
        expectWithinAbsoluteError(peakOf(x, 100, 4400), 0.0f, 1e-3f,
                                  "nothing before the first repeat" + path);
        // Bright tone: the first tap is exact; the feedback passes the
        // rumble guard.
        const float first = x[4410];
        const float second = x[8820];
        expectWithinAbsoluteError(first, 0.8f, 0.02f, "first repeat ≈ mix" + path);
        expectWithinAbsoluteError(second / first, 0.5f, 0.02f,
                                  "second ≈ first · feedback" + path);
      }
      // Darker tone: the repeats lose their top. A 6 kHz burst repeats
      // much quieter at tone 0 than at tone 1.
      const auto burstRepeat = [&](float tone) {
        dsp::FxEcho echo;
        echo.time_s.store(0.1f);
        echo.mix.store(1.0f);
        echo.feedback.store(0.0f);
        echo.tone.store(tone);
        echo.prepare(sr);
        std::vector<float> x = makeSine(6000.0, sr, 8192, 0.5f);
        std::fill(x.begin() + 2048, x.end(), 0.0f);
        echo.process(x.data(), (int)x.size());
        return peakOf(x, 4410 + 512, 4410 + 1536);
      };
      expectLessThan(burstRepeat(0.0f), burstRepeat(1.0f) * 0.5f,
                     "tone 0 darkens the repeats");
      // Ping-pong: an L impulse's first repeat is on L, its second on R.
      {
        dsp::FxEcho echo;
        echo.time_s.store(0.1f);
        echo.feedback.store(0.5f);
        echo.mix.store(1.0f);
        echo.tone.store(1.0f);
        echo.ping_pong.store(1.0f);
        echo.prepare(sr);
        std::vector<float> l(16384, 0.0f), r(16384, 0.0f);
        l[0] = 1.0f;
        echo.processStereo(l.data(), r.data(), (int)l.size());
        expectGreaterThan(energyNear(l, 4410), 10.0f * energyNear(r, 4410),
                          "first repeat on the left");
        expectGreaterThan(energyNear(r, 8820), 10.0f * energyNear(l, 8820),
                          "second repeat on the right");
      }
    }

    beginTest("Echo: a glide to a long delay lands exactly; an unprepared "
              "echo still answers its delay");
    {
      for (const double rate : {44100.0, 96000.0}) {
        dsp::FxEcho echo;
        echo.time_s.store(0.1f);
        echo.prepare(rate);
        std::vector<float> x(4096, 0.0f);
        echo.process(x.data(), 64);  // seeds the glide at 0.1 s
        echo.time_s.store(2.0f);
        // An impulse long after the glide has settled: its repeat must
        // land on the exact sample (a float glide stalled 20–90 short).
        for (int k = 0; k < (int)(rate * 3.0 / 4096); ++k)
          echo.process(x.data(), 4096);
        std::vector<float> y((size_t)(rate * 2.0) + 64, 0.0f);
        y[0] = 1.0f;
        echo.mix.store(1.0f);
        echo.feedback.store(0.0f);
        echo.tone.store(1.0f);
        for (int k = 0; k < 64; ++k) echo.process(x.data(), 4096);  // settle
        y[0] = 1.0f;
        echo.process(y.data(), (int)y.size());
        const size_t at = (size_t)(rate * 2.0);
        expectGreaterThan(y[at], 0.99f,
                          "the repeat lands on the 2 s sample at " +
                              juce::String(rate));
      }
      dsp::FxEcho unprepared;
      unprepared.sync.store(1.0f);
      expectEquals(unprepared.targetDelaySamples(352800), 88200.0,
                   "unprepared: halves down to the 2 s bound and stops");
    }

    beginTest("A mono pass promotes to stereo at the reverb, and at the "
              "echo once ping-pong is on");
    {
      auto chain = dsp::FxChain::makeDefault();
      chain->prepare(sr);
      auto* echo = chain->slots()[2].get();
      echo->enabled.store(true);
      echo->setParam("time", 0.05);
      echo->setParam("feedback", 0.5);
      std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
      l[0] = 1.0f;
      expect(!chain->run(l.data(), r.data(), 4096, false),
             "echo without ping-pong stays mono");
      echo->setParam("pingpong", 1.0);
      expect(chain->run(l.data(), r.data(), 4096, false),
             "ping-pong promotes the mono pass");
      echo->setParam("pingpong", 0.0);
      echo->enabled.store(false);
      chain->slots()[3]->enabled.store(true);
      expect(chain->run(l.data(), r.data(), 4096, false),
             "the reverb promotes the mono pass");
      // A mono caller with no right buffer: promoted through the chain's
      // scratch and folded back — the reverb still sounds.
      std::vector<float> m(8192, 0.0f);
      m[0] = 1.0f;
      expect(!chain->run(m.data(), nullptr, 8192, false), "folded back to mono");
      expectGreaterThan(peakOf(m, 2000, 8192), 1e-3f, "the tail is there");
    }

    beginTest("Echo: ping-pong switched off on a mono pass rings out on "
              "both sides and never steps; switched on again, nothing old "
              "comes back");
    {
      const int block = 512;
      const int burst = 8192;
      const float two_pi = 6.28318531f;
      /** A mono track's pass through a chain whose echo bounces, fed
       * `input` and then silence, block by block. `right` is what the
       * track's right side hears: the chain's right buffer while the
       * pass is stereo, the left when it is mono. */
      struct MonoPass {
        std::unique_ptr<dsp::FxChain> chain;
        dsp::FxSlot* echo = nullptr;
        std::vector<float> input;
        std::vector<float> left, right;
        int fed = 0;
        /** Runs `blocks` blocks; whether the last came back stereo. */
        bool run(int blocks, int block_samples) {
          bool stereo = false;
          for (int k = 0; k < blocks; ++k) {
            std::vector<float> l((size_t)block_samples, 0.0f);
            std::vector<float> r((size_t)block_samples, 0.0f);
            for (int i = 0; i < block_samples; ++i) {
              if (fed + i < (int)input.size()) l[(size_t)i] = input[(size_t)(fed + i)];
            }
            fed += block_samples;
            stereo = chain->run(l.data(), r.data(), block_samples, false);
            left.insert(left.end(), l.begin(), l.end());
            const std::vector<float>& side = stereo ? r : l;
            right.insert(right.end(), side.begin(), side.end());
          }
          return stereo;
        }
      };
      const auto bouncing = [&](std::vector<float> input) {
        MonoPass pass;
        pass.chain = dsp::FxChain::makeDefault();
        pass.chain->prepare(sr);
        pass.echo = pass.chain->slots()[2].get();
        pass.echo->enabled.store(true);
        pass.echo->setParam("time", 0.05);  // 2205 samples
        pass.echo->setParam("feedback", 0.5);
        pass.echo->setParam("mix", 1.0);
        pass.echo->setParam("tone", 1.0);
        pass.echo->setParam("pingpong", 1.0);
        pass.input = std::move(input);
        return pass;
      };
      const auto hann = [&](int i) {
        return 0.5f - 0.5f * std::cos(two_pi * (float)i / (float)burst);
      };

      // A slow swell, 186 ms long: it steps nowhere, and its first repeat
      // sounds on the left alone (the rumble guard keeps so slow a swell
      // out of the feedback, so the right has next to nothing of it).
      {
        std::vector<float> swell((size_t)burst);
        for (int i = 0; i < burst; ++i) swell[(size_t)i] = 0.5f * hann(i);
        MonoPass pass = bouncing(swell);
        expect(pass.run(12, block), "ping-pong promotes the mono pass");
        const size_t switched_at = pass.right.size();
        expectGreaterThan(
            std::abs(pass.left[switched_at - 1] - pass.right[switched_at - 1]),
            0.3f, "the two sides differ when the switch is thrown");
        pass.echo->setParam("pingpong", 0.0);
        expect(pass.run(1, block),
               "switched off, the pass stays stereo while its sides differ");
        // Until what ping-pong bounced has rung out, and the line it rang
        // in has played through: then the pass is mono again.
        int blocks = 1;
        while (blocks < 600 && pass.run(1, block)) ++blocks;
        expect(blocks < 600, "...and is mono again once they do not (" +
                                 juce::String(blocks) + " blocks on)");
        pass.run(8, block);
        // The swell's own steepest step is 0.0002; the ping-pong blend
        // glides in steps of a few thousandths. A side cut over to the
        // other steps by what they differ by.
        float worst = 0.0f;
        for (size_t i = switched_at - 64; i + 1 < pass.right.size(); ++i) {
          worst = std::max(worst, std::abs(pass.right[i + 1] - pass.right[i]));
        }
        expectLessThan(worst, 0.03f,
                       "the right side never steps, at the switch or after");
      }

      // Three seconds of 200 Hz, which the feedback carries: its repeats
      // fill the right line from end to end. Then silence.
      {
        const int sounding = 260;  // blocks
        MonoPass pass =
            bouncing(makeSine(200.0, sr, sounding * block, 0.5f));
        pass.run(sounding, block);
        expectGreaterThan(peakOf(pass.right, (size_t)((sounding - 4) * block),
                                 (size_t)(sounding * block)),
                          0.1f, "the repeats ring on the right");
        pass.echo->setParam("pingpong", 0.0);
        int blocks = 0;
        while (blocks < 600 && pass.run(1, block)) ++blocks;
        expect(blocks < 600, "the pass is mono once the repeats have rung out");
        // A second of silence on the mono pass, then ping-pong again.
        pass.run((int)(sr / block), block);
        const size_t again_at = pass.right.size();
        pass.echo->setParam("pingpong", 1.0);
        expect(pass.run(1, block), "ping-pong promotes the pass again");
        pass.run((int)(3.0 * sr / block), block);
        expectLessThan(peakOf(pass.right, again_at, pass.right.size()), 1.0e-4f,
                       "nothing old sounds on the right");
        expectLessThan(peakOf(pass.left, again_at, pass.left.size()), 1.0e-4f,
                       "...nor on the left");
      }

      // A tone past fully open is fully open: the repeats' filter stays
      // a filter.
      {
        const auto repeats = [&](float tone) {
          dsp::FxEcho echo;
          echo.time_s.store(0.05f);
          echo.feedback.store(0.8f);
          echo.mix.store(1.0f);
          echo.tone.store(tone);
          echo.prepare(sr);
          std::vector<float> x = makeSine(1000.0, sr, 32768, 0.5f);
          std::fill(x.begin() + 2048, x.end(), 0.0f);
          echo.process(x.data(), (int)x.size());
          return x;
        };
        const std::vector<float> open = repeats(1.0f);
        const std::vector<float> past = repeats(5.0f);
        expect(past == open, "tone 5 sounds as tone 1 does");
        expect(std::isfinite(peakOf(past)) && peakOf(past) < 2.0f,
               "...and its repeats stay bounded");
      }
    }

    beginTest("Echo: sync locks the delay to a fraction of the loop");
    {
      dsp::FxEcho echo;
      echo.prepare(sr);
      echo.time_s.store(0.3f);
      const int64_t q = 88200;  // a 2 s loop
      expectWithinAbsoluteError(echo.targetDelaySamples(q), 0.3 * sr, 0.1,
                                "free time when off");
      echo.sync.store(3.0f);  // 1/4
      expectEquals(echo.targetDelaySamples(q), 22050.0, "1/4 of the loop");
      echo.sync.store(5.0f);  // dotted 1/8
      expectEquals(echo.targetDelaySamples(q), 88200.0 * 3.0 / 16.0);
      expectWithinAbsoluteError(echo.targetDelaySamples(0), 0.3 * sr, 0.1,
                                "no loop yet: the free time");
      echo.sync.store(1.0f);  // 1/2 of an 8 s loop = 4 s: past the line
      expectEquals(echo.targetDelaySamples(352800), 88200.0,
                   "too long for the line: halves, still on the grid");
      // In a chain the loop reaches the echo through run().
      auto chain = dsp::FxChain::makeDefault();
      chain->prepare(sr);
      auto* slot = dynamic_cast<dsp::EchoSlot*>(chain->slots()[2].get());
      slot->enabled.store(true);
      slot->setParam("sync", 6.0);  // 1/8
      slot->setParam("mix", 1.0);
      slot->setParam("feedback", 0.0);
      slot->setParam("tone", 1.0);
      std::vector<float> x(16384, 0.0f);
      x[0] = 1.0f;
      chain->run(x.data(), nullptr, (int)x.size(), false, nullptr, {44100});
      // 1/8 of a 1 s loop: 5512.5 samples.
      expectGreaterThan(peakOf(x, 5500, 5530), 0.3f, "the repeat lands at Q/8");
      expectLessThan(peakOf(x, 100, 5490), 1e-3f, "and nowhere before");
    }

    beginTest("Reverb: an impulse grows a tail that decays (mono; stereo, "
              "on both channels)");
    {
      const auto expectTail = [this](const std::vector<float>& x,
                                     const juce::String& channel) {
        const float early = peakOf(x, 2000, 12000);
        const float late = peakOf(x, 30000, 44100);
        expectGreaterThan(early, 0.001f, channel + " tail exists");
        expectLessThan(late, early, channel + " tail decays");
      };
      std::vector<float> impulse(44100, 0.0f);
      impulse[0] = 1.0f;

      dsp::FxReverb mono_reverb;
      mono_reverb.prepare(sr);
      mono_reverb.mix.store(0.5f);
      std::vector<float> x = impulse;
      mono_reverb.process(x.data(), (int)x.size());
      expectTail(x, "mono");

      dsp::FxReverb stereo_reverb;
      stereo_reverb.prepare(sr);
      stereo_reverb.mix.store(0.5f);
      std::vector<float> left = impulse, right = impulse;
      stereo_reverb.processStereo(left.data(), right.data(), (int)left.size());
      expectTail(left, "L");
      expectTail(right, "R");
    }

    beginTest("Reverb: size lengthens the tail, tone brightens it; the "
              "wet path has no lows");
    {
      const auto tailEnergy = [&](float size, float tone, int from, int to) {
        dsp::FxReverb rv;
        rv.size.store(size);
        rv.tone.store(tone);
        rv.mix.store(1.0f);
        rv.prepare(sr);
        std::vector<float> x(88200, 0.0f);
        x[0] = 1.0f;
        rv.process(x.data(), (int)x.size());
        double e = 0.0;
        for (int i = from; i < to; ++i) e += (double)x[(size_t)i] * x[(size_t)i];
        return e;
      };
      expectGreaterThan(tailEnergy(1.0f, 0.5f, 44100, 88200),
                        10.0 * tailEnergy(0.2f, 0.5f, 44100, 88200),
                        "a big room still rings after a second");
      expectWithinAbsoluteError(dsp::FxReverb::decaySeconds(0.0), 0.4, 1e-9);
      expectWithinAbsoluteError(dsp::FxReverb::decaySeconds(1.0), 8.0, 1e-9);
      // Tone: a 7 kHz tone's tail is quieter when dark.
      const auto toneTail = [&](float tone, double hz) {
        dsp::FxReverb rv;
        rv.tone.store(tone);
        rv.mix.store(1.0f);
        rv.prepare(sr);
        std::vector<float> x = makeSine(hz, sr, 44100, 0.5f);
        std::fill(x.begin() + 8820, x.end(), 0.0f);
        rv.process(x.data(), (int)x.size());
        return peakOf(x, 13230, 22050);
      };
      expectLessThan(toneTail(0.0f, 7000.0), 0.5f * toneTail(1.0f, 7000.0),
                     "dark tone softens the highs");
      // The wet low-cut: a 40 Hz tone barely reaches the tail.
      expectLessThan(toneTail(0.5f, 40.0), 0.2f * toneTail(0.5f, 800.0),
                     "40 Hz is kept out of the tail");
    }

    beginTest("Reverb: mix law is unity-preserving (no +6 dB dry boost)");
    {
      // An equal-power crossfade: mix 0 is bit-exact dry, and a steady
      // signal at any mix never comes out much hotter than unity (the
      // wet level sits a few dB under the dry).
      {
        dsp::FxReverb rv;
        rv.mix.store(0.0f);
        rv.prepare(sr);  // prepare applies (and snaps) the law
        std::vector<float> x(4096), ref(4096);
        for (size_t i = 0; i < x.size(); ++i)
          ref[i] = x[i] = (float)std::sin(0.02 * (double)i);
        rv.process(x.data(), (int)x.size());
        float max_err = 0.0f;
        for (size_t i = 0; i < x.size(); ++i)
          max_err = std::max(max_err, std::abs(x[i] - ref[i]));
        expectLessThan(max_err, 1e-4f, "mix 0 passes dry through at unity");
      }
      for (const float mix : {0.3f, 0.5f, 1.0f}) {
        dsp::FxReverb rv;
        rv.mix.store(mix);
        rv.prepare(sr);
        // Broadband noise: a reverb's level for one pure tone depends on
        // where it falls between the network's modes; noise reads them
        // all (the wet level is calibrated on noise, kWetGain).
        juce::Random rng(7);
        std::vector<float> x(88200);
        for (auto& v : x) v = (rng.nextFloat() * 2.0f - 1.0f) * 0.5f;
        double dry = 0.0, wet = 0.0;
        for (size_t i = x.size() / 2; i < x.size(); ++i) dry += x[i] * x[i];
        rv.process(x.data(), (int)x.size());
        for (size_t i = x.size() / 2; i < x.size(); ++i) wet += x[i] * x[i];
        const float ratio = (float)std::sqrt(wet / dry);
        expectLessThan(ratio, 1.15f,
                       "mix " + juce::String(mix) + " does not boost");
        expectGreaterThan(ratio, 0.4f,
                          "mix " + juce::String(mix) + " still sounds");
      }
    }

    beginTest("Chain: disabled is bit-identical passthrough, mono and "
              "stereo; default order; slot params reject and clamp");
    {
      auto chain = dsp::FxChain::makeDefault();
      chain->prepare(sr);
      std::vector<float> x(4096), ref(4096), right(4096);
      for (size_t i = 0; i < x.size(); ++i) {
        ref[i] = x[i] = (float)std::sin(0.01 * (double)i);
        right[i] = (float)std::cos(0.017 * (double)i);
      }
      chain->process(x.data(), (int)x.size());
      expect(x == ref, "all-disabled chain is identity");
      const std::vector<float> right_ref = right;
      chain->processStereo(x.data(), right.data(), (int)x.size());
      expect(x == ref, "all-disabled chain leaves L untouched");
      expect(right == right_ref, "all-disabled chain leaves R untouched");

      // Default chain: the built-ins in canonical signal order.
      expectEquals((int)chain->slots().size(), 5);
      for (size_t i = 0; i < dsp::FxChain::kBuiltInTypes.size(); ++i) {
        expectEquals(juce::String(chain->slots()[i]->typeId()),
                     juce::String(dsp::FxChain::kBuiltInTypes[i]));
      }

      auto* echo_slot = chain->slots()[2].get();
      echo_slot->enabled.store(true);
      expect(echo_slot->setParam("mix", 0.5));
      expect(dsp::FxChain::makeBuiltIn("chorus") == nullptr,
             "unknown type has no factory");
      expect(!echo_slot->setParam("flutter", 1.0), "unknown param rejected");
      // The trim may cut as well as raise, and clamps at ±12.
      auto* comp_slot = chain->slots()[1].get();
      expect(comp_slot->setParam("gain", -6.0));
      auto* comp = dynamic_cast<dsp::CompressorSlot*>(comp_slot);
      expectWithinAbsoluteError(comp->compressor.gain_db.load(), -6.0f,
                                0.001f, "negative trim accepted");
      comp_slot->setParam("gain", -40.0);
      expectWithinAbsoluteError(comp->compressor.gain_db.load(), -12.0f,
                                0.001f, "trim clamps at -12");
      // A value past a bound is accepted and lands on the bound.
      expect(comp_slot->setParam("character", 999.0), "valid param accepted");
      expectWithinAbsoluteError(comp->compressor.character.load(), 2.0f,
                                0.001f, "character clamps to 2");
      // A session saved before the one-dial compressor still loads at
      // its saved level: threshold → amount, ratio → the nearest
      // character, makeup → the trim minus the new automatic makeup.
      // The keys may land in any order.
      for (const bool makeup_first : {false, true}) {
        dsp::CompressorSlot old;
        if (makeup_first) expect(old.setParam("makeup", 6.0));
        expect(old.setParam("threshold", -18.0));
        expect(old.setParam("ratio", 8.0));
        if (!makeup_first) expect(old.setParam("makeup", 6.0));
        expect(!old.setParam("attack", 10.0), "old attack has no dial");
        expectWithinAbsoluteError(old.compressor.amount.load(), 0.5f, 0.001f,
                                  "old threshold −18 dB → amount 0.5");
        expectWithinAbsoluteError(old.compressor.character.load(), 2.0f,
                                  0.001f, "old 8:1 → Squash");
        // Squash at −18 dB: auto makeup 0.5 · 18 · (1 − 1/10) = 8.1 dB,
        // so the trim is 6 − 8.1 and the total stays the saved +6.
        expectWithinAbsoluteError(old.compressor.gain_db.load(), 6.0f - 8.1f,
                                  0.001f, "old makeup keeps the level");
      }
      {
        // The trim reaches ±12 dB and no further. The deepest old
        // setting, −36 dB at 10:1 with no makeup, has an automatic
        // makeup of 0.5 · 36 · (1 − 1/10) = 16.2 dB: the trim is held at
        // −12, and the session loads 4.2 dB louder than it was saved.
        dsp::CompressorSlot deep;
        expect(deep.setParam("threshold", -36.0));
        expect(deep.setParam("ratio", 10.0));
        expect(deep.setParam("makeup", 0.0));
        expectWithinAbsoluteError(
            dsp::FxCompressor::autoMakeupDb(-36.0f, 10.0f), 16.2f, 0.001f,
            "the deepest old setting's automatic makeup");
        expectWithinAbsoluteError(deep.compressor.gain_db.load(), -12.0f,
                                  0.001f,
                                  "a level the trim cannot keep is held at "
                                  "the trim's edge");
      }
      {
        dsp::CompressorSlot old;
        old.setParam("ratio", 2.5);
        expectWithinAbsoluteError(old.compressor.character.load(), 0.0f,
                                  0.001f, "old 2.5:1 → Gentle");
        old.setParam("ratio", 4.0);
        expectWithinAbsoluteError(old.compressor.character.load(), 1.0f,
                                  0.001f, "old 4:1 → Punch");
      }
      auto* verb = dynamic_cast<dsp::ReverbSlot*>(chain->slots()[3].get());
      expect(verb->setParam("damp", 0.8));
      expectWithinAbsoluteError(verb->reverb.tone.load(), 0.2f, 0.001f,
                                "old damping → tone");
      auto* echo = dynamic_cast<dsp::EchoSlot*>(echo_slot);
      expect(echo_slot->setParam("time", 99.0));
      expectWithinAbsoluteError(echo->echo.time_s.load(), 2.0f, 0.001f,
                                "echo time clamps to 2.0");
      expect(echo_slot->setParam("feedback", 5.0));
      expectWithinAbsoluteError(echo->echo.feedback.load(), 0.9f, 0.001f,
                                "echo feedback clamps to 0.9");
      expectEquals(chain->enabledCount(), 1);
      auto meta = chain->getMetadata();
      expect((bool)meta[2].getProperty("enabled", false));
      expectEquals(meta[2].getProperty("type", "").toString(),
                   juce::String("echo"));
      expect(meta[2].getProperty("slot", "").toString().isNotEmpty(),
             "slot uuid published");
    }

    beginTest("Chain: slot lookup by uuid; state survives a reorder");
    {
      auto chain = dsp::FxChain::makeDefault();
      chain->prepare(sr);
      auto* echo_slot = chain->slots()[2].get();
      const juce::String echo_uuid = echo_slot->slotUuid();
      echo_slot->setParam("time", 0.05);
      expect(chain->findSlot(echo_uuid) == echo_slot, "findSlot by uuid");
      expectEquals(chain->indexOfSlot(echo_uuid), 2);
      expect(chain->findSlot("nope") == nullptr, "unknown uuid is null");

      // Successor sharing the slots, echo moved to the head: the SAME
      // slot object (and so its DSP state + params) rides along.
      auto slots = chain->slots();
      auto moved = slots[2];
      slots.erase(slots.begin() + 2);
      slots.insert(slots.begin(), std::move(moved));
      auto successor = dsp::FxChain::makeFromSlots(std::move(slots));
      expectEquals(successor->indexOfSlot(echo_uuid), 0, juce::String("moved"));
      expect(successor->findSlot(echo_uuid) == echo_slot,
             "the reorder shares the slot object");
      auto meta = successor->getMetadata();
      expectWithinAbsoluteError((double)meta[0].getProperty("time", 0.0), 0.05,
                                1e-6, "param rode the reorder");
    }

    beginTest("Scope telemetry: gated on a watcher; spectrum discriminates");
    {
      auto chain = dsp::FxChain::makeDefault();
      dsp::FxScope scope_obj;
      chain->prepare(sr);
      scope_obj.prepare(sr);
      auto* comp_slot = chain->slots()[1].get();
      comp_slot->setParam("amount", 20.0 / 36.0);  // threshold −20 dB
      comp_slot->setParam("character", 2.0);       // Squash: 1 ms attack
      comp_slot->enabled.store(true);

      // Feed a loud LOW sine (100 Hz) through capture + chain (the node
      // fx pass: AudioNode::fxProcess).
      std::vector<float> x = makeSine(100.0, sr, 4096);

      // NO WATCHER: processing captures nothing, publishes nothing
      scope_obj.capture(x.data(), nullptr, 2048);
      chain->process(x.data(), 2048);
      expect(scope_obj.metadataVar(0.0f).isVoid(),
             "no scope without a watcher");

      // Panel opens (setEffectScope): capture + telemetry live even
      // with ZERO enabled slots (line up the threshold, then commit).
      scope_obj.setActive(true);
      expect(scope_obj.watching());
      x = makeSine(100.0, sr, 4096);
      scope_obj.capture(x.data(), nullptr, 2048);
      chain->process(x.data(), 2048);
      scope_obj.capture(x.data() + 2048, nullptr, 2048);
      chain->process(x.data() + 2048, 2048);

      auto scope = scope_obj.metadataVar(chain->compressorGainReductionDb());
      expect(scope.isObject(), "scope published while watched");
      auto* spec = scope.getProperty("spectrum", {}).getArray();
      expect(spec != nullptr && spec->size() == dsp::FxScope::kSpectrumBins,
             "24 spectrum bins");
      // Low bins outweigh high bins for a 100 Hz tone
      const double lowE = (double)(*spec)[2] + (double)(*spec)[3];
      const double highE = (double)(*spec)[20] + (double)(*spec)[21];
      expectGreaterThan(lowE, highE + 0.2, "spectrum sees the low tone");
      expectGreaterThan((double)scope.getProperty("peak", 0.0), 0.5,
                        "pre-chain peak published");
      // 0 dBFS into thr -20/ratio 4 -> ~15 dB of reduction
      const double gr = (double)scope.getProperty("gr", 0.0);
      expect(gr > 8.0 && gr < 22.0,
             "gain reduction ~15 dB, got " + juce::String(gr));
    }

    beginTest("Scope: the spectrum is read at the rate the scope follows");
    {
      // A full-scale tone exactly on one bin's frequency AT 48 kHz, in a
      // scope prepared at 44.1 kHz: read at that rate the bin misses
      // the tone by several analysis widths; once the scope follows the
      // device to 48 kHz the bin is full.
      const int bin = 13;
      const double device_rate = 48000.0;
      const double low_hz = 40.0, high_hz = 16000.0;  // the display range
      const double tone_hz =
          low_hz * std::pow(high_hz / low_hz,
                            (double)bin / (dsp::FxScope::kSpectrumBins - 1));
      dsp::FxScope scope;
      scope.prepare(44100.0);
      scope.setActive(true);
      std::vector<float> x =
          makeSine(tone_hz, device_rate, (int)dsp::FxScope::kScopeSize);
      scope.capture(x.data(), nullptr, (int)x.size());
      const auto binLevel = [&] {
        const juce::var spectrum =
            scope.metadataVar(0.0f).getProperty("spectrum", juce::var());
        return (double)spectrum[bin];
      };

      const double at_prepared_rate = binLevel();
      scope.followRate(device_rate);
      const double at_device_rate = binLevel();
      expectGreaterThan(at_device_rate, 0.95,
                        "at the device's rate the bin holds the tone");
      expectLessThan(at_prepared_rate, at_device_rate - 0.1,
                     "read at the rate it was prepared at, it did not");

      // What is no number never reaches the picture.
      std::vector<float> broken(x.size(),
                                std::numeric_limits<float>::quiet_NaN());
      scope.capture(broken.data(), nullptr, (int)broken.size());
      const juce::var dark =
          scope.metadataVar(0.0f).getProperty("spectrum", {});
      for (int b = 0; b < dsp::FxScope::kSpectrumBins; ++b)
        expectEquals((double)dark[b], 0.0, "a faulty rack draws nothing");

      // A scope nobody prepared has no ring to read and stays so.
      dsp::FxScope unprepared;
      unprepared.setActive(true);
      unprepared.followRate(device_rate);
      expect(unprepared.metadataVar(0.0f).isVoid(),
             "following a rate prepares nothing");
    }

    // An impulse-then-silence take of 8820 samples (0.2 s).
    const auto impulseClip = [sr](const char* name) {
      return committedClip(name, sr, 8820,
                           [](int64_t i) { return i == 0 ? 1.0f : 0.0f; });
    };

    beginTest("Clip playback runs its chain (echo audible in the output)");
    {
      const auto clip_owner = impulseClip("FxClip");
      ClipNode& clip = *clip_owner;

      clip.fxChain()->prepare(sr);
      auto* clip_echo = clip.fxChain()->slots()[2].get();
      clip_echo->setParam("time", 0.05);  // 2205 samples
      clip_echo->setParam("mix", 0.8);
      clip_echo->setParam("feedback", 0.0);
      clip_echo->setParam("tone", 1.0);  // undarkened: exact taps
      clip_echo->enabled.store(true);

      std::vector<float> out(8820, 0.0f);
      float* outs[] = {out.data()};
      NodeContext play = contextFor(clip, (int)out.size(), 0);
      play.ctx.is_playing = true;
      clip.process(nullptr, outs, 0, 1, play.ctx);

      expectWithinAbsoluteError(out[0], 1.0f, 0.01f, "dry impulse");
      expectWithinAbsoluteError(out[2205], 0.8f, 0.01f,
                                "clip chain produced the echo");
    }

    beginTest("Stack chain shapes the SUMMED group");
    {
      StackNode stack("FxStack");
      stack.addChild(impulseClip("Child"));

      stack.fxChain()->prepare(sr);
      auto* stack_echo = stack.fxChain()->slots()[2].get();
      stack_echo->setParam("time", 0.05);
      stack_echo->setParam("mix", 0.8);
      stack_echo->setParam("feedback", 0.0);
      stack_echo->setParam("tone", 1.0);  // undarkened: exact taps
      stack_echo->enabled.store(true);

      std::vector<float> out(8820, 0.0f);
      float* outs[] = {out.data()};
      NodeContext play = contextFor(stack, (int)out.size(), 0);
      play.ctx.is_playing = true;
      stack.process(nullptr, outs, 0, 1, play.ctx);

      expectWithinAbsoluteError(out[0], 1.0f, 0.01f, "dry impulse via stack");
      expectWithinAbsoluteError(out[2205], 0.8f, 0.01f,
                                "stack chain produced the echo");
    }
  }
};

static EffectsTests effectsTests;

}  // namespace celestrian
