/**
 * LOUDNESS tests (docs/mastering.md §2): the offline meter is held to
 * the standard by the EBU's own conformance signals, synthesized here —
 *
 *   EBU Tech 3341 cases 1–5: steady and stepped 1 kHz tones whose
 *     integrated loudness must read −23.0 ±0.1 LUFS (−33.0 for case 2):
 *     the K-weighting's calibration, the absolute gate and the
 *     relative gate;
 *   EBU Tech 3342 cases 1–3: two-level tones whose loudness range must
 *     read 10, 5 and 20 LU, ±1;
 *   EBU Tech 3341 cases 15–18: sines sampled OFF their crests, whose
 *     true peak must read −6.0 dBTP (+0.2 / −0.4) though no sample is
 *     that high;
 *
 * then what the report reads beside loudness (DC, clipping, silence,
 * the mono fold, the balance), and the three-tier verdict's rules on
 * readings built by hand. The meter is also checked against an
 * independent one (ffmpeg's ebur128) by hand: docs/mastering.md §2.
 */

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <cmath>
#include <vector>

#include "../src/dsp/loudness.h"
#include "../src/master_report.h"
#include "test_utils.h"

namespace celestrian {

namespace {

const double kTwoPi = 6.283185307179586;

float gainOf(float db) { return std::pow(10.0f, db / 20.0f); }

/** Feeds `seconds` of a 1 kHz sine at `dbfs` (peak) on both channels,
 * carrying the phase on so consecutive calls join without a click. */
void tone(dsp::LoudnessMeter& meter, double sr, double seconds, float dbfs,
          double& phase, bool stereo = true) {
  const int n = (int)std::lround(seconds * sr);
  std::vector<float> x((size_t)n);
  const float a = gainOf(dbfs);
  const double step = kTwoPi * 1000.0 / sr;
  for (auto& v : x) {
    v = a * (float)std::sin(phase);
    phase += step;
  }
  meter.process(x.data(), stereo ? x.data() : nullptr, n);
}

/** The reading of a run of (seconds, dBFS) tone segments. */
dsp::LoudnessReading toneRun(double sr,
                             std::initializer_list<std::pair<double, float>> run,
                             bool stereo = true) {
  dsp::LoudnessMeter meter(sr);
  double phase = 0.0;
  for (const auto& [seconds, dbfs] : run) tone(meter, sr, seconds, dbfs, phase, stereo);
  return meter.read();
}

/** A sine at `rate_fraction` of the rate, `phase_degrees` off a zero
 * crossing, amplitude 0.5: its crests fall between the samples. It
 * fades in and out over 10 ms: a tone that STARTS at full height is a
 * step, and the signal between the samples really does overshoot a
 * step — the case is about the steady tone. */
dsp::LoudnessReading offCrestSine(double sr, double rate_fraction,
                                  double phase_degrees) {
  dsp::LoudnessMeter meter(sr);
  const int n = (int)sr;  // one second
  const int fade = (int)(0.010 * sr);
  std::vector<float> x((size_t)n);
  for (int i = 0; i < n; ++i) {
    const float edge = std::min(1.0f, (float)std::min(i, n - 1 - i) / (float)fade);
    x[(size_t)i] = edge * 0.5f *
                   (float)std::sin(kTwoPi * rate_fraction * (double)i +
                                   phase_degrees * kTwoPi / 360.0);
  }
  meter.process(x.data(), x.data(), n);
  return meter.read();
}

/** Seconds of many sines whose power follows the HOUSE balance — the
 * 4.5 dB/octave slope, each band moved onto the reference
 * (ToneBands::kReferenceDb) — every component under `tilt_below_hz`
 * raised by `tilt_db`: a mix on the balance, or one with its low end
 * pushed. `on_reference` false leaves it on the plain slope. */
std::vector<float> balancedMix(double sr, double seconds, float tilt_db = 0.0f,
                               double tilt_below_hz = 0.0,
                               bool on_reference = true) {
  const int n = (int)(seconds * sr);
  const int count = 160;
  const double low = 30.0, high = 18000.0;
  // ToneBands' crossovers (loudness.cc kBandEdgeHz).
  const std::array<double, 4> edges = {80.0, 300.0, 2000.0, 7000.0};
  std::vector<float> x((size_t)n, 0.0f);
  juce::Random random(21);
  for (int j = 0; j < count; ++j) {
    const double f = low * std::pow(high / low, (double)j / (count - 1));
    // Log-spaced components: power ∝ f^-1.5 × the slice's width (∝ f).
    double amp = std::sqrt(std::pow(f, -1.5) * f);
    if (on_reference) {
      size_t band = 0;
      while (band < edges.size() && f >= edges[band]) ++band;
      amp *= gainOf(dsp::ToneBands::kReferenceDb[band]);
    }
    if (f < tilt_below_hz) amp *= gainOf(tilt_db);
    const double phase = kTwoPi * random.nextDouble();
    const double step = kTwoPi * f / sr;
    for (int i = 0; i < n; ++i)
      x[(size_t)i] += (float)(amp * std::sin(phase + step * (double)i));
  }
  float peak = 0.0f;
  for (float v : x) peak = std::max(peak, std::abs(v));
  for (float& v : x) v *= 0.25f / peak;
  return x;
}

bool hasCode(const std::vector<master_report::Finding>& findings,
             const char* code) {
  for (const auto& f : findings)
    if (f.code == code) return true;
  return false;
}

/** A reading a good master would give: nothing to say about it. */
dsp::LoudnessReading goodReading() {
  dsp::LoudnessReading r;
  r.sample_rate = 44100.0;
  r.channels = 2;
  r.frames = 44100 * 180;
  r.integrated = -14.0f;
  r.momentary_max = -10.0f;
  r.short_term_max = -11.5f;
  r.range = 6.0f;
  r.true_peak = -1.5f;
  r.sample_peak = -1.8f;
  r.balance_read = true;
  return r;
}

}  // namespace

class LoudnessTests : public juce::UnitTest {
 public:
  LoudnessTests() : juce::UnitTest("Loudness", "DSP") {}

  void runTest() override {
    const double sr = 48000.0;

    beginTest("EBU Tech 3341 cases 1-2: a 1 kHz tone reads its own level");
    {
      const auto one = toneRun(sr, {{20.0, -23.0f}});
      expectWithinAbsoluteError(one.integrated, -23.0f, 0.1f, "case 1: integrated");
      expectWithinAbsoluteError(one.momentary_max, -23.0f, 0.1f, "case 1: momentary");
      expectWithinAbsoluteError(one.short_term_max, -23.0f, 0.1f, "case 1: short-term");
      const auto two = toneRun(sr, {{20.0, -33.0f}});
      expectWithinAbsoluteError(two.integrated, -33.0f, 0.1f, "case 2: integrated");
      // The calibration holds at the other common rate.
      const auto cd = toneRun(44100.0, {{20.0, -23.0f}});
      expectWithinAbsoluteError(cd.integrated, -23.0f, 0.1f, "44.1 kHz");
      // A mono piece is the pair it is heard as.
      const auto mono = toneRun(sr, {{20.0, -23.0f}}, /*stereo=*/false);
      expectWithinAbsoluteError(mono.integrated, -23.0f, 0.1f, "mono, as a pair");
      expectEquals(mono.channels, 1);
    }

    beginTest("EBU Tech 3341 cases 3-5: the gates");
    {
      // 3: quieter ends fall under the relative gate.
      const auto three =
          toneRun(sr, {{10.0, -36.0f}, {60.0, -23.0f}, {10.0, -36.0f}});
      expectWithinAbsoluteError(three.integrated, -23.0f, 0.1f, "case 3");
      // 4: and the near-silent ends under the absolute one.
      const auto four = toneRun(sr, {{10.0, -72.0f},
                                     {10.0, -36.0f},
                                     {60.0, -23.0f},
                                     {10.0, -36.0f},
                                     {10.0, -72.0f}});
      expectWithinAbsoluteError(four.integrated, -23.0f, 0.1f, "case 4");
      // 5: two levels that both count average, in power, to −23.
      const auto five =
          toneRun(sr, {{20.0, -26.0f}, {20.1, -20.0f}, {20.0, -26.0f}});
      expectWithinAbsoluteError(five.integrated, -23.0f, 0.1f, "case 5");
    }

    beginTest("EBU Tech 3342 cases 1-3: the loudness range");
    {
      expectWithinAbsoluteError(
          toneRun(sr, {{20.0, -20.0f}, {20.0, -30.0f}}).range, 10.0f, 1.0f, "case 1");
      expectWithinAbsoluteError(
          toneRun(sr, {{20.0, -20.0f}, {20.0, -15.0f}}).range, 5.0f, 1.0f, "case 2");
      expectWithinAbsoluteError(
          toneRun(sr, {{20.0, -40.0f}, {20.0, -20.0f}}).range, 20.0f, 1.0f, "case 3");
      expectWithinAbsoluteError(toneRun(sr, {{20.0, -23.0f}}).range, 0.0f, 0.2f,
                                "a steady tone has no range");
    }

    beginTest("EBU Tech 3341 cases 15-18: true peak between the samples");
    {
      const auto within = [this](const dsp::LoudnessReading& r, const char* what) {
        expect(r.true_peak <= -6.0f + 0.2f && r.true_peak >= -6.0f - 0.4f,
               juce::String(what) + ": true peak " + juce::String(r.true_peak, 2));
      };
      within(offCrestSine(sr, 0.25, 0.0), "fs/4 at 0 degrees");
      const auto quarter = offCrestSine(sr, 0.25, 45.0);
      within(quarter, "fs/4 at 45 degrees");
      expectWithinAbsoluteError(quarter.sample_peak, -9.03f, 0.05f,
                                "…where no sample is over −9 dBFS");
      within(offCrestSine(sr, 1.0 / 6.0, 60.0), "fs/6 at 60 degrees");
      within(offCrestSine(sr, 0.125, 67.5), "fs/8 at 67.5 degrees");
      within(offCrestSine(44100.0, 0.25, 45.0), "fs/4 at 45 degrees, 44.1 kHz");

      expectEquals(dsp::LoudnessMeter(48000.0).oversampling(), 4);
      expectEquals(dsp::LoudnessMeter(96000.0).oversampling(), 2);
      expectEquals(dsp::LoudnessMeter(192000.0).oversampling(), 1);
    }

    beginTest("The reading does not depend on how the audio is fed");
    {
      const std::vector<float> mix = balancedMix(sr, 3.0);
      dsp::LoudnessMeter whole(sr), pieces(sr);
      whole.process(mix.data(), mix.data(), (int)mix.size());
      for (size_t at = 0; at < mix.size();) {
        const int n = (int)std::min<size_t>(1 + (at * 7) % 977, mix.size() - at);
        pieces.process(mix.data() + at, mix.data() + at, n);
        at += (size_t)n;
      }
      const auto a = whole.read(), b = pieces.read();
      expectEquals(a.integrated, b.integrated, "integrated");
      expectEquals(a.true_peak, b.true_peak, "true peak");
      expectEquals(a.range, b.range, "range");
      expectEquals(a.low_end_db, b.low_end_db, "balance");
      // Reading twice changes nothing: read() is a look, not a step.
      expectEquals(whole.read().true_peak, a.true_peak);
    }

    beginTest("Faults: DC, clipping, silence at the ends");
    {
      dsp::LoudnessMeter meter(sr);
      const int second = (int)sr;
      std::vector<float> silence((size_t)second, 0.0f);
      meter.process(silence.data(), silence.data(), second);  // 1 s of nothing
      std::vector<float> x((size_t)second * 2);
      for (size_t i = 0; i < x.size(); ++i)
        x[i] = 0.01f + 0.2f * (float)std::sin(kTwoPi * 440.0 * (double)i / sr);
      // Two clipped stretches (5 and 3 samples) and one lone full-scale
      // sample, which is a peak, not a clip.
      for (size_t i = 1000; i < 1005; ++i) x[i] = 1.0f;
      for (size_t i = 5000; i < 5003; ++i) x[i] = -1.0f;
      x[9000] = 1.0f;
      meter.process(x.data(), x.data(), (int)x.size());
      meter.process(silence.data(), silence.data(), second);
      meter.process(silence.data(), silence.data(), second);  // 2 s of nothing
      const auto r = meter.read();
      expectEquals((int)r.clipped, 4, "two stretches, on each of two channels");
      expectWithinAbsoluteError(r.dc, 0.005f, 0.001f,
                                "the offset, averaged over the whole piece");
      expectWithinAbsoluteError(r.head_silence, 1.0, 0.001, "head");
      expectWithinAbsoluteError(r.tail_silence, 2.0, 0.001, "tail");
      expectWithinAbsoluteError(r.sample_peak, 0.0f, 0.01f, "full scale");

      // Nothing at all.
      dsp::LoudnessMeter empty(sr);
      empty.process(silence.data(), silence.data(), second);
      const auto none = empty.read();
      expectEquals(none.integrated, dsp::kSilenceLufs, "silence has no loudness");
      expectWithinAbsoluteError(none.head_silence, 1.0, 0.001);
      // Too short for one 400 ms block.
      dsp::LoudnessMeter brief(sr);
      brief.process(x.data(), x.data(), 4800);
      expectEquals(brief.read().integrated, dsp::kSilenceLufs, "under 400 ms: unread");
    }

    beginTest("The mono fold: what one speaker loses");
    {
      const std::vector<float> mix = balancedMix(sr, 2.0);
      std::vector<float> silent(mix.size(), 0.0f), flipped(mix.size());
      for (size_t i = 0; i < mix.size(); ++i) flipped[i] = -mix[i];
      const auto read = [&](const float* l, const float* r) {
        dsp::LoudnessMeter meter(sr);
        meter.process(l, r, (int)mix.size());
        return meter.read().mono_loss;
      };
      expectWithinAbsoluteError(read(mix.data(), mix.data()), 0.0f, 0.05f,
                                "the same on both sides: nothing lost");
      expectWithinAbsoluteError(read(mix.data(), silent.data()), 3.01f, 0.1f,
                                "one side only: half the power");
      expect(read(mix.data(), flipped.data()) > 30.0f,
             "sides out of phase: it all cancels");
    }

    beginTest("The balance: a mix on the reference reads flat; the plain slope reads brighter; a pushed low end reads pushed");
    {
      const auto read = [&](const std::vector<float>& x) {
        dsp::LoudnessMeter meter(sr);
        meter.process(x.data(), x.data(), (int)x.size());
        return meter.read();
      };
      const auto flat = read(balancedMix(sr, 4.0));
      expect(flat.balance_read, "there are mids to anchor on");
      for (int b = 0; b < dsp::ToneBands::kCount; ++b) {
        expectWithinAbsoluteError(flat.band_db[(size_t)b], 0.0f, 1.0f,
                                  juce::String(dsp::ToneBands::name(b)) + " on the reference");
      }
      expectWithinAbsoluteError(flat.low_end_db, 0.0f, 1.0f, "low end on the reference");
      expectEquals(master_report::judge(flat).tier, juce::String("good"),
                   "a mix on the reference has nothing said about its balance");

      // The 4.5 dB/octave slope the house balance is built from is
      // BRIGHTER than the reference: each band reads off by exactly
      // what moved it (presence about 4 dB up, the top over 5).
      const auto slope = read(balancedMix(sr, 4.0, 0.0f, 0.0, /*on_reference=*/false));
      for (int b = 0; b < dsp::ToneBands::kCount; ++b) {
        expectWithinAbsoluteError(slope.band_db[(size_t)b],
                                  -dsp::ToneBands::kReferenceDb[(size_t)b], 1.0f,
                                  juce::String(dsp::ToneBands::name(b)) + " on the plain slope");
      }
      expect(hasCode(master_report::judge(slope).warnings, "air-high"),
             "…and its top is over the reference's brightest song");

      // Everything under 200 Hz raised 6 dB. (The low end runs to
      // 300 Hz, so its top third is untouched: a little under 6.)
      const auto heavy = read(balancedMix(sr, 4.0, 6.0f, 200.0));
      expect(heavy.low_end_db > 4.0f && heavy.low_end_db < 6.5f,
             "6 dB more low end reads as about that (" +
                 juce::String(heavy.low_end_db, 2) + " dB)");
      expectWithinAbsoluteError(heavy.band_db[0], 6.0f, 1.0f, "the deep bass, all of it");
      expectWithinAbsoluteError(heavy.band_db[3], 0.0f, 1.0f, "presence untouched");
      const auto verdict = master_report::judge(heavy);
      expect(hasCode(verdict.warnings, "sub-heavy") && hasCode(verdict.warnings, "bass-heavy"),
             "…and the verdict says so, band by band");
      expect(hasCode(verdict.warnings, "car"), "…and what a car will do with it");

      // A lone tone has no balance to speak of in the other bands, and
      // a sub-only signal has no mids to anchor on.
      dsp::LoudnessMeter rumble(sr);
      std::vector<float> low((size_t)sr * 2);
      for (size_t i = 0; i < low.size(); ++i)
        low[i] = 0.3f * (float)std::sin(kTwoPi * 40.0 * (double)i / sr);
      rumble.process(low.data(), low.data(), (int)low.size());
      expect(!rumble.read().balance_read, "no mids: the balance is not read");
    }

    beginTest("Verdict: a good master says nothing; each fault and warning has its rule");
    {
      using master_report::judge;
      const auto good = judge(goodReading());
      expectEquals(good.tier, juce::String("good"));
      expect(good.faults.empty() && good.warnings.empty());
      expectEquals((int)good.services.size(), 3);
      expectEquals(good.services[0].text, juce::String("Spotify (-14 LUFS): played as is"));
      expectEquals(good.services[1].text,
                   juce::String("Apple Music (-16 LUFS): turned down 2.0 dB"));

      // FAULTS.
      auto r = goodReading();
      r.clipped = 2;
      expect(hasCode(judge(r).faults, "clipped") && judge(r).tier == "fault",
             "clipped samples are the fault");
      r = goodReading();
      r.dc = 0.01f;
      expect(hasCode(judge(r).faults, "dc"));
      r = goodReading();
      r.sample_rate = 22050.0;
      expect(hasCode(judge(r).faults, "rate"));
      master_report::FileFacts eight_bit;
      eight_bit.bit_depth = 8;
      expect(hasCode(judge(goodReading(), eight_bit).faults, "depth"));

      // WARNINGS: a true peak over full scale. The reference's own
      // peaks run to +0.4 dBTP, so it is no fault.
      r = goodReading();
      r.true_peak = 0.3f;
      expect(hasCode(judge(r).warnings, "clip-peak") && judge(r).tier == "warn",
             "a true peak over full scale warns");
      expect(judge(r).faults.empty(), "…and is no fault");
      expect(!hasCode(judge(r).warnings, "peak"), "…and is not said twice");

      // WARNINGS: the streaming ceiling, by how loud the master is.
      r = goodReading();
      r.true_peak = -0.5f;
      expect(hasCode(judge(r).warnings, "peak") && judge(r).tier == "warn",
             "over -1 dBTP at -14 LUFS warns");
      r = goodReading();
      r.integrated = -9.0f;
      r.true_peak = -1.5f;
      r.range = 6.0f;
      expect(hasCode(judge(r).warnings, "peak"),
             "a louder master is held to -2 dBTP (Spotify's advice)");
      r.true_peak = -2.1f;
      expect(!hasCode(judge(r).warnings, "peak"));

      // WARNINGS: the balance. A band warns OUTSIDE the range the
      // reference's own songs span, either side; the reference's own
      // extreme is inside it.
      using master_report::kReferenceRange;
      const char* const over_codes[] = {"sub-heavy", "bass-heavy", "",
                                        "presence-high", "air-high"};
      const char* const under_codes[] = {"sub-thin", "bass-thin", "",
                                         "presence-low", "air-low"};
      for (int b = 0; b < dsp::ToneBands::kCount; ++b) {
        if (b == dsp::ToneBands::kMid) continue;
        const auto range = kReferenceRange[(size_t)b];
        const juce::String band = dsp::ToneBands::name(b);
        r = goodReading();
        r.band_db[(size_t)b] = range.high;
        expect(judge(r).tier == "good", band + ": the reference's highest song is inside");
        r.band_db[(size_t)b] = range.high + 1.0f;
        expect(hasCode(judge(r).warnings, over_codes[b]), band + " over the range");
        r.band_db[(size_t)b] = range.low;
        expect(judge(r).tier == "good", band + ": the reference's lowest song is inside");
        r.band_db[(size_t)b] = range.low - 1.0f;
        expect(hasCode(judge(r).warnings, under_codes[b]), band + " under the range");
      }
      // The sentence says how far outside, and of what.
      r = goodReading();
      r.band_db[1] = kReferenceRange[1].high + 2.5f;
      expectEquals(judge(r).warnings.front().text,
                   juce::String("Bass (80-300 Hz) is 2.5 dB over the reference's heaviest song"));
      r = goodReading();
      r.band_db[3] = kReferenceRange[3].low - 1.5f;
      expectEquals(judge(r).warnings.front().text,
                   juce::String("Presence (2-7 kHz) is 1.5 dB under the reference's softest "
                                "song: detail will be hard to hear"));
      // The mids are the anchor; an unread balance warns of nothing.
      r = goodReading();
      r.band_db[2] = 9.0f;
      r.low_end_db = 9.0f;
      expect(judge(r).tier == "good", "neither the mids nor the summed low end is judged");
      r.band_db[0] = 20.0f;
      r.balance_read = false;
      expect(judge(r).tier == "good", "an unread balance warns of nothing");

      // WARNINGS: dynamics. The range, too, is the reference's.
      r = goodReading();
      r.true_peak = -1.5f;
      r.integrated = -8.0f;  // peaks 6.5 dB over the loudness
      expect(hasCode(judge(r).warnings, "squashed"));
      r = goodReading();
      r.range = master_report::kWideRangeLu;
      expect(judge(r).tier == "good", "the reference's widest song is inside");
      r.range = master_report::kWideRangeLu + 1.0f;
      expect(hasCode(judge(r).warnings, "wide-range") && hasCode(judge(r).warnings, "car"));

      // The CAR's line: what a cabin and road noise make of a finding,
      // and silent when no finding is the car's.
      const auto carLine = [&](const dsp::LoudnessReading& reading) {
        for (const auto& w : judge(reading).warnings)
          if (w.car) return w.text;
        return juce::String();
      };
      expectEquals(carLine(goodReading()), juce::String());
      r = goodReading();
      r.band_db[0] = kReferenceRange[0].high + 1.0f;
      expectEquals(carLine(r), juce::String("In a car: the deep bass will boom"));
      r.band_db[1] = kReferenceRange[1].high + 1.0f;
      expectEquals(carLine(r), juce::String("In a car: the deep bass will boom"),
                   "one phrase for the low end, the deeper one");
      r = goodReading();
      r.band_db[1] = kReferenceRange[1].high + 1.0f;
      expectEquals(carLine(r), juce::String("In a car: the bass will dominate"));
      r = goodReading();
      r.band_db[3] = kReferenceRange[3].low - 1.0f;
      expectEquals(carLine(r), juce::String("In a car: detail will sit under the road noise"));
      r = goodReading();
      r.band_db[4] = kReferenceRange[4].low - 1.0f;
      expect(hasCode(judge(r).warnings, "air-low") && carLine(r).isEmpty(),
             "a dull top is not the car's to say");
      r = goodReading();
      r.mono_loss = 4.0f;
      expect(hasCode(judge(r).warnings, "mono"));
      r = goodReading();
      r.head_silence = 1.2;
      expect(hasCode(judge(r).warnings, "head-silence"));

      // The car's line is one line, flagged, whatever its causes.
      r = goodReading();
      r.band_db[1] = kReferenceRange[1].high + 2.0f;
      r.range = master_report::kWideRangeLu + 2.0f;
      int car_lines = 0;
      for (const auto& w : judge(r).warnings) {
        if (w.car) {
          ++car_lines;
          expect(w.text.startsWith("In a car: "));
          expect(w.text.contains("bass") && w.text.contains("quiet"));
        }
      }
      expectEquals(car_lines, 1);

      // Unread.
      r = goodReading();
      r.integrated = dsp::kSilenceLufs;
      expectEquals(judge(r).tier, juce::String("unread"));
      expect(judge(r).services.empty(), "nothing to say of a level that was not read");
    }

    beginTest("Services: what each does to the level");
    {
      using master_report::judge;
      // Spotify's own example: −20 LUFS with a −5 dBTP peak is lifted
      // only to −16, leaving 1 dB of headroom.
      auto r = goodReading();
      r.integrated = -20.0f;
      r.true_peak = -5.0f;
      auto v = judge(r);
      expectWithinAbsoluteError(v.services[0].change, 4.0f, 0.01f, "Spotify lifts 4 dB");
      expectEquals(v.services[0].text, juce::String("Spotify (-14 LUFS): turned up 4.0 dB"));
      expectEquals(v.services[1].text,
                   juce::String("Apple Music (-16 LUFS): may be turned up, at most 4.0 dB"),
                   "what Apple does with a quiet track is not known: it says may");
      expectEquals(v.services[2].change, 0.0f, "YouTube does not lift");
      expect(v.services[2].text.contains("played as is, 6.0 dB quieter"));
      // A loud master is turned down everywhere.
      r = goodReading();
      r.integrated = -9.0f;
      r.true_peak = -2.5f;
      v = judge(r);
      expectWithinAbsoluteError(v.services[0].change, -5.0f, 0.01f);
      expectWithinAbsoluteError(v.services[1].change, -7.0f, 0.01f);
      expectEquals(v.services[2].text, juce::String("YouTube (-14 LUFS): turned down 5.0 dB"));
    }

    beginTest("The report: a file is read; its facts ride along; a folder is its audio");
    {
      const juce::File dir = test_utils::freshTempDir("loudness_report");
      const std::vector<float> mix = balancedMix(44100.0, 2.0);
      const auto write = [&](const char* name, int bits) {
        const juce::File file = dir.getChildFile(name);
        juce::AudioBuffer<float> audio(2, (int)mix.size());
        audio.copyFrom(0, 0, mix.data(), (int)mix.size());
        audio.copyFrom(1, 0, mix.data(), (int)mix.size());
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::FileOutputStream> stream(file.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer(
            fmt.createWriterFor(stream.get(), 44100.0, 2, bits, {}, 0));
        stream.release();
        writer->writeFromAudioSampleBuffer(audio, 0, (int)mix.size());
        return file;
      };
      const juce::File wav = write("b_mix.wav", 24);
      write("a_mix.wav", 16);
      dir.getChildFile("notes.txt").replaceWithText("not audio");

      const juce::var report = master_report::reportOfFile(wav);
      expect(report.isObject() && (bool)report.getProperty("ok", false), "read");
      expectEquals(report.getProperty("name", "").toString(), juce::String("b_mix.wav"));
      expectEquals((int)report.getProperty("bitDepth", 0), 24);
      expect(report.getProperty("format", "").toString().contains("24-bit") &&
                 report.getProperty("format", "").toString().contains("44.1 kHz stereo"),
             report.getProperty("format", "").toString());
      expectWithinAbsoluteError((double)report.getProperty("seconds", 0.0), 2.0, 0.01);
      for (const char* key : {"integrated", "truePeak", "samplePeak", "range",
                              "peakToLoudness", "monoLoss", "lowEnd", "tier",
                              "faults", "warnings", "services", "bands",
                              "headSilence", "tailSilence", "clipped", "dc"}) {
        expect(report.hasProperty(key), juce::String("the report carries ") + key);
      }
      expectEquals(report.getProperty("bands", juce::var()).size(), 5);
      // The file and the same audio in memory read alike.
      juce::AudioBuffer<float> audio(2, (int)mix.size());
      audio.copyFrom(0, 0, mix.data(), (int)mix.size());
      audio.copyFrom(1, 0, mix.data(), (int)mix.size());
      const juce::var direct = master_report::reportOfBuffer(
          audio, 0, (int)mix.size(), 44100.0, {});
      expectWithinAbsoluteError((double)report.getProperty("integrated", 0.0),
                                (double)direct.getProperty("integrated", 1.0), 0.05,
                                "24-bit file vs the floats it was written from");

      expect(!master_report::reportOfFile(dir.getChildFile("missing.wav")).isObject(),
             "a missing file answers false");
      expect(!master_report::reportOfFile(dir.getChildFile("notes.txt")).isObject(),
             "so does a file that is not audio");

      const juce::StringArray found = master_report::audioFilesIn({dir});
      expectEquals(found.size(), 2, "the folder's audio, not its notes");
      expect(found[0].endsWith("a_mix.wav") && found[1].endsWith("b_mix.wav"), "sorted");
      expectEquals(master_report::audioFilesIn({wav, dir}).size(), 2, "no file twice");

      const juce::String text = master_report::toText(report);
      expect(text.contains("b_mix.wav") && text.contains("LUFS") &&
                 text.contains("Spotify"),
             "the terminal form names the file, the loudness and the services");
    }
  }
};

static LoudnessTests loudnessTests;

/**
 * THE CAR CHECK and the report's engine side (docs/mastering.md §2,
 * §2a): the listening mode leads with the bass, lays a road under the
 * music, cannot clip, and touches nothing while off; through the
 * engine it is heard and never metered, bounced or saved; a bounce
 * leaves its own report behind.
 */
class CarCheckTests : public juce::UnitTest {
 public:
  CarCheckTests() : juce::UnitTest("Car check and report", "DSP") {}

  /** `seconds` through `car` (switched on, past its ramp) of a sine at
   * `hz`, both channels; answers the gain it left the sine with — read
   * by correlation, so the road under it does not count. */
  static float gainAt(double hz, double sr) {
    dsp::CarCheck car;
    car.prepare(sr);
    const int n = (int)sr * 2;
    std::vector<float> l((size_t)n), r((size_t)n), ref((size_t)n);
    for (int i = 0; i < n; ++i)
      ref[(size_t)i] = (float)std::sin(kTwoPi * hz * (double)i / sr);
    for (int i = 0; i < n; ++i) l[(size_t)i] = r[(size_t)i] = 0.25f * ref[(size_t)i];
    float* outs[] = {l.data(), r.data()};
    car.process(outs, 2, n, true);
    // The second second: the ramp and the filters have settled. The
    // cabin shifts the phase, so the gain is read off both quadratures.
    double in_phase = 0.0, quadrature = 0.0;
    const int from = (int)sr;
    for (int i = from; i < n; ++i) {
      in_phase += (double)l[(size_t)i] * ref[(size_t)i];
      quadrature += (double)l[(size_t)i] * std::cos(kTwoPi * hz * (double)i / sr);
    }
    const double count = (double)(n - from);
    return (float)(2.0 * std::hypot(in_phase, quadrature) / count / 0.25);
  }

  void runTest() override {
    const double sr = 48000.0;

    beginTest("Off, not one sample is touched; on, it ramps in");
    {
      dsp::CarCheck car;
      car.prepare(sr);
      std::vector<float> l(4096), r(4096);
      for (size_t i = 0; i < l.size(); ++i) {
        l[i] = 0.3f * (float)std::sin(0.02 * (double)i);
        r[i] = 0.2f * (float)std::cos(0.031 * (double)i);
      }
      const std::vector<float> l0 = l, r0 = r;
      float* outs[] = {l.data(), r.data()};
      car.process(outs, 2, (int)l.size(), false);
      expect(l == l0 && r == r0, "off: bit for bit what came in");
      expect(!car.sounding());

      car.process(outs, 2, (int)l.size(), true);
      expect(car.sounding());
      expectWithinAbsoluteError(l[0], l0[0], 0.01f, "the first sample is still the dry one");
      expect(std::abs(l[4000] - l0[4000]) > 0.01f, "by the end of the ramp it is the car");

      // Off again: it fades out, then leaves the signal alone.
      std::vector<float> a = l0, b = r0;
      float* fade[] = {a.data(), b.data()};
      car.process(fade, 2, (int)a.size(), false);
      expect(!car.sounding(), "faded out within the block");
      std::vector<float> c = l0, d = r0;
      float* after[] = {c.data(), d.data()};
      car.process(after, 2, (int)c.size(), false);
      expect(c == l0 && d == r0, "and then nothing is touched again");
    }

    beginTest("The cabin: the bass leads; nothing is pushed up");
    {
      const float low = gainAt(45.0, sr), high = gainAt(2000.0, sr);
      const float lead_db = 20.0f * std::log10(low / high);
      expect(lead_db > 5.5f && lead_db < dsp::CarCheck::kCabinLiftDb + 0.3f,
             "the low end stands " + juce::String(lead_db, 1) + " dB over the rest");
      expect(low <= 1.02f, "the lows are left where they were (gain " +
                               juce::String(low, 3) + ")");
      expectWithinAbsoluteError(
          20.0f * std::log10(high), -dsp::CarCheck::kCabinLiftDb, 0.3f,
          "everything above comes down by the lift");

      // Even a full-scale square cannot leave the range.
      dsp::CarCheck car;
      car.prepare(sr);
      std::vector<float> l(48000), r(48000);
      for (size_t i = 0; i < l.size(); ++i) l[i] = r[i] = (i / 400) % 2 ? 1.0f : -1.0f;
      float* outs[] = {l.data(), r.data()};
      car.process(outs, 2, (int)l.size(), true);
      float peak = 0.0f;
      for (float v : l) peak = std::max(peak, std::abs(v));
      expect(peak <= 1.0f, "never over full scale");
    }

    beginTest("The road: a rumble and a wash under the music, each side its own");
    {
      for (double rate : {44100.0, 96000.0}) {
        dsp::CarCheck car;
        car.prepare(rate);
        const int n = (int)rate * 6;
        std::vector<float> l((size_t)n, 0.0f), r((size_t)n, 0.0f);
        float* outs[] = {l.data(), r.data()};
        car.process(outs, 2, n, true);
        const int from = (int)rate;  // past the ramp
        double power = 0.0, cross = 0.0;
        for (int i = from; i < n; ++i) {
          power += (double)l[(size_t)i] * l[(size_t)i];
          cross += (double)l[(size_t)i] * r[(size_t)i];
        }
        const float rms = (float)std::sqrt(power / (double)(n - from));
        const float want = std::hypot(dsp::CarCheck::kRumbleRms, dsp::CarCheck::kWashRms);
        expectWithinAbsoluteError(20.0f * std::log10(rms / want), 0.0f, 1.5f,
                                  "the road's level holds at " + juce::String(rate) +
                                      " Hz (rms " + juce::String(rms, 4) + ")");
        expect(std::abs(cross / power) < 0.2, "left and right roads are not one road");
        dsp::LoudnessMeter meter(rate);
        meter.process(l.data() + from, r.data() + from, n - from);
        const float lufs = meter.read().integrated;
        expect(lufs > -45.0f && lufs < -28.0f,
               "the road alone reads " + juce::String(lufs, 1) + " LUFS");
      }
    }

    beginTest("Engine: the car is heard, never metered; the switch is published");
    {
      test_utils::EngineRig rig;
      AudioEngine& engine = rig.engine;
      const auto flag = [&] {
        return (bool)engine.getGraphState().getProperty("carCheck", juce::var());
      };
      expect(engine.getGraphState().hasProperty("carCheck") && !flag(), "off at first");
      const auto quiet = rig.hear(4096, test_utils::RigInput::Silence);
      float peak = 0.0f;
      for (float v : quiet.left) peak = std::max(peak, std::abs(v));
      expectEquals(peak, 0.0f, "an empty session is silent");

      engine.setCarCheck(true);
      expect(flag(), "on");
      const auto road = rig.hear(48000, test_utils::RigInput::Silence);
      peak = 0.0f;
      for (float v : road.left) peak = std::max(peak, std::abs(v));
      expect(peak > 0.01f, "the road is heard on an empty session");
      expectEquals((double)engine.getGraphState().getProperty("masterVuL", 1.0), 0.0,
                   "the master meter reads the master: nothing");
      engine.setCarCheck(false);
      rig.drive(8192, nullptr, test_utils::RigInput::Silence);  // the fade out
      const auto after = rig.hear(4096, test_utils::RigInput::Silence);
      peak = 0.0f;
      for (float v : after.left) peak = std::max(peak, std::abs(v));
      expectEquals(peak, 0.0f, "off: silent again");
    }

    beginTest("Engine: a bounce leaves its report; the car is never in the file");
    {
      const juce::File dir = test_utils::freshTempDir("report_bounce");
      test_utils::EngineRig rig;
      AudioEngine& engine = rig.engine;
      expect(!engine.lastBounceReport().isObject(), "no bounce yet: false");

      // One second of a mix on the balance, as a take.
      const std::vector<float> mix = balancedMix(44100.0, 1.0);
      const juce::File source = dir.getChildFile("mix.wav");
      {
        juce::AudioBuffer<float> audio(2, (int)mix.size());
        audio.copyFrom(0, 0, mix.data(), (int)mix.size());
        audio.copyFrom(1, 0, mix.data(), (int)mix.size());
        juce::WavAudioFormat fmt;
        std::unique_ptr<juce::FileOutputStream> stream(source.createOutputStream());
        std::unique_ptr<juce::AudioFormatWriter> writer(
            fmt.createWriterFor(stream.get(), 44100.0, 2, 32, {}, 0));
        stream.release();
        writer->writeFromAudioSampleBuffer(audio, 0, (int)mix.size());
      }
      const juce::String clip = test_utils::addNode(engine, "clip");
      expect(engine.importAudio(clip, source.getFullPathName(), 0), "imported");
      rig.drive(1024, nullptr, test_utils::RigInput::Silence);

      const juce::String root = test_utils::rootId(engine);
      const juce::File plain = dir.getChildFile("plain.wav");
      expect(engine.bounce(root, plain.getFullPathName()), "bounced");
      const juce::var report = engine.lastBounceReport();
      expect(report.isObject() && (bool)report.getProperty("ok", false), "a report");
      expectEquals(report.getProperty("name", "").toString(), juce::String("plain.wav"));
      expectEquals(report.getProperty("path", "").toString(), plain.getFullPathName());
      expect(report.getProperty("format", "").toString().contains("32-bit float"));
      expect((double)report.getProperty("integrated", 0.0) < -5.0 &&
                 (double)report.getProperty("integrated", -200.0) > -60.0,
             "the mix has a loudness");
      // The report is of the file as written.
      const juce::var of_file = master_report::reportOfFile(plain);
      expectWithinAbsoluteError((double)report.getProperty("integrated", 0.0),
                                (double)of_file.getProperty("integrated", 1.0), 0.05);
      expectWithinAbsoluteError((double)report.getProperty("truePeak", 0.0),
                                (double)of_file.getProperty("truePeak", 1.0), 0.05);

      // The car on: the same file, sample for sample.
      engine.setCarCheck(true);
      rig.drive(8192, nullptr, test_utils::RigInput::Silence);
      const juce::File with_car = dir.getChildFile("car.wav");
      expect(engine.bounce(root, with_car.getFullPathName()), "bounced under the car");
      const auto a = test_utils::readWav(plain), b = test_utils::readWav(with_car);
      expectEquals(a.getNumSamples(), b.getNumSamples());
      bool same = a.getNumSamples() == b.getNumSamples();
      for (int ch = 0; same && ch < 2; ++ch) {
        for (int i = 0; same && i < a.getNumSamples(); ++i)
          same = a.getSample(ch, i) == b.getSample(ch, i);
      }
      expect(same, "a bounce never holds the car");
      expectEquals(engine.lastBounceReport().getProperty("name", "").toString(),
                   juce::String("car.wav"), "the report is the latest bounce's");
    }
  }
};

static CarCheckTests carCheckTests;

}  // namespace celestrian
