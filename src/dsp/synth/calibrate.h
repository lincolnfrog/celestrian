#pragma once

#include "synth_recipe.h"

namespace celestrian::dsp::synth {

/** Where every sound is levelled to, LUFS: its loudest 400 ms playing
 * the reference — a held C minor 7 at velocity 90, or for a mono sound a
 * low C and then a middle one. Leaves a two-handed chord room under the
 * ceiling. */
inline constexpr float kReferenceLufs = -18.0f;

/** The recipe's loudness on the reference, with its own trim. Renders
 * about a second offline: message thread only. */
float measureLoudness(const SynthRecipe& recipe);

/** The trim_db that brings `recipe` to kReferenceLufs. */
float calibratedTrimDb(SynthRecipe recipe);

}  // namespace celestrian::dsp::synth
