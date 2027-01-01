#pragma once

#include <array>
#include <vector>

#include "../effects.h"
#include "synth_math.h"

namespace celestrian::dsp::synth {

/** The character bus's dials, already gliding (SynthEngine's control
 * tick), held for kControlSamples at a time. */
struct FxControl {
  float drive = 0, bandwidth = 1, crush = 0, chorus = 0, chorus_rate = 0.6f;
  float trim = 1;              // the recipe's levelling and the output dial
  float pan_l = 1, pan_r = 1;  // auto-pan and tremolo
};

/**
 * The character bus over the summed voices (docs/synth.md §4.4): tape
 * drive → lo-fi bandwidth and crush → BBD chorus → trim → a soft ceiling
 * at −1 dBFS. No reverb and no delay: the rack downstream has those.
 * Audio thread after prepare.
 */
class SynthFx {
 public:
  static constexpr float kCeiling = 0.891f;  // −1 dBFS

  void prepare(double sample_rate);  // message thread: allocates the line
  void reset();
  /** `n` ≤ what is left of the control tick; `fresh` on its first
   * samples, when the filters move to `c`. */
  void process(float* l, float* r, int n, const FxControl& c, bool fresh);

 private:
  struct Side {
    float warm = 0, lp1 = 0, lp2 = 0, held = 0, wet_lp = 0;
    float dc_x = 0, dc_y = 0;
  };
  float tap(const std::vector<float>& line, float delay) const;

  double sr_ = 48000.0;
  std::array<Side, 2> side_{};
  std::array<std::vector<float>, 2> line_;
  int write_ = 0;
  float lfo_ = 0.0f;
  float hold_phase_ = 1.0f;
  FxControl now_{};  // ramps to the tick's control
  float now_bias_ = 0;
  bool seeded_ = false;
  // Derived per tick.
  float drive_gain_ = 1, drive_makeup_ = 1, warm_coeff_ = 0, top_coeff_ = 1;
  float bias_ = 0;
};

}  // namespace celestrian::dsp::synth
