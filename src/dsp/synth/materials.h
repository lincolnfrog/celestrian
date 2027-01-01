#pragma once

#include <cstdint>

#include "synth_recipe.h"

namespace celestrian::dsp::synth {

/** THE MATERIALS (docs/synth.md §5): eight dry, levelled starting
 * sounds. */
inline constexpr int kMaterialCount = 8;
const char* materialName(int index);
/** Material `index` (clamped). */
SynthRecipe material(int index);

/** The eight universal knobs (docs/synth.md §3.3) over `recipe`'s base;
 * `character` and `motion` have a material's own say. */
void setUniversalMacros(SynthRecipe& recipe);

/** A neighbour of `recipe`: its timbre moved by up to `amount` of each
 * range. Pitch, voicing and the knobs stay, and the result is not yet
 * levelled (calibratedTrimDb). The same seed gives the same sound. */
SynthRecipe mutateRecipe(const SynthRecipe& recipe, uint64_t seed,
                         float amount = 0.12f);

}  // namespace celestrian::dsp::synth
