#include "calibrate.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "../effects.h"
#include "synth_engine.h"

namespace celestrian::dsp::synth {

float measureLoudness(const SynthRecipe& recipe) {
  constexpr double kRate = 48000.0;
  constexpr int kBlock = 480;   // 10 ms
  constexpr int kBlocks = 120;  // 1.2 s
  constexpr int kWindow = 40;   // 400 ms
  auto engine = std::make_unique<SynthEngine>();
  for (int m = 0; m < kMacroCount; ++m)
    engine->dials.macro[(size_t)m].store(
        recipe.macros[(size_t)m].default_value);
  engine->setRecipe(recipe);
  engine->prepare(kRate);

  // A mono sound may be a bass or a lead, and a lead's low cut makes it
  // faint down where a bass plays: it is heard in both places, and the
  // louder counts.
  juce::MidiBuffer strike, higher;
  if (recipe.mono) {
    strike.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)90), 0);
    higher.addEvent(juce::MidiMessage::noteOff(1, 36), 0);
    higher.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)90), 1);
  } else {
    for (int note : {48, 51, 55, 58})
      strike.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8)90), 0);
  }
  // BS.1770's K weighting, near enough: the head's shelf, the low cut.
  std::array<Biquad, 2> shelf, cut;
  for (int c = 0; c < 2; ++c) {
    shelf[(size_t)c].setHighShelf(kRate, 1680.0, 4.0);
    cut[(size_t)c].setHighPass(kRate, 38.0, 0.5);
  }
  std::vector<float> l((size_t)kBlock), r((size_t)kBlock);
  std::vector<double> power((size_t)kBlocks);
  const juce::MidiBuffer none;
  double window = 0.0, loudest = 0.0;
  for (int b = 0; b < kBlocks; ++b) {
    engine->process(l.data(), r.data(), kBlock,
                    b == 0             ? strike
                    : b == kBlocks / 2 ? higher
                                       : none,
                    {});
    double sum = 0.0;
    for (int i = 0; i < kBlock; ++i) {
      const float x =
          cut[0].processSample(shelf[0].processSample(l[(size_t)i]));
      const float y =
          cut[1].processSample(shelf[1].processSample(r[(size_t)i]));
      sum += (double)x * x + (double)y * y;
    }
    power[(size_t)b] = sum / kBlock;
    window += power[(size_t)b];
    if (b >= kWindow) window -= power[(size_t)(b - kWindow)];
    loudest = std::max(loudest, window / kWindow);
  }
  return (float)(-0.691 + 10.0 * std::log10(loudest + 1.0e-12));
}

float calibratedTrimDb(SynthRecipe recipe) {
  // Measured well down, so the ceiling never colours the answer.
  recipe.trim_db = -12.0f;
  const float at = measureLoudness(recipe);
  if (at < -80.0f) return 0.0f;  // silence has no level to match
  return std::clamp(-12.0f + kReferenceLufs - at, -24.0f, 24.0f);
}

}  // namespace celestrian::dsp::synth
