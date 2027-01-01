#include "synth_recipe.h"

#include <algorithm>
#include <cmath>

namespace celestrian::dsp::synth {

void effectiveParams(const SynthRecipe& recipe,
                     const std::array<float, kMacroCount>& macros,
                     std::array<float, kParamCount>& out) {
  std::array<float, kParamCount> add{};
  std::array<float, kParamCount> oct{};
  for (int m = 0; m < kMacroCount; ++m) {
    const MacroDef& def = recipe.macros[(size_t)m];
    // −1 at the knob's low end, 0 at its default, +1 at its high end.
    const float d = std::clamp(def.default_value, 0.0f, 1.0f);
    const float v = std::clamp(macros[(size_t)m], 0.0f, 1.0f);
    const float x = v < d ? (v - d) / d : v > d ? (v - d) / (1.0f - d) : 0.0f;
    if (x == 0.0f) continue;
    for (int t = 0; t < std::min(def.target_count, kMacroTargets); ++t) {
      const MacroTarget& target = def.targets[(size_t)t];
      if (target.param >= kParamCount) continue;
      const float a = std::abs(x);
      const float travel = target.curve == Curve::Exp ? a * a : a;
      const float offset = travel * (x < 0.0f ? target.lo : target.hi);
      (target.curve == Curve::Oct ? oct : add)[target.param] += offset;
    }
  }
  for (int p = 0; p < kParamCount; ++p) {
    float v = recipe.base[(size_t)p] + add[(size_t)p];
    if (oct[(size_t)p] != 0.0f) v *= std::exp2(oct[(size_t)p]);
    if (kParams[(size_t)p].unit == Unit::Whole) v = std::round(v);
    out[(size_t)p] = clampParam(p, v);
  }
}

SynthRecipe defaultRecipe() {
  static constexpr const char* kLabels[kMacroCount] = {
      "tone", "snap", "tail", "weight", "grit", "alive", "char", "motion"};
  SynthRecipe r;
  copyText(r.name, "Init");
  for (int p = 0; p < kParamCount; ++p)
    r.base[(size_t)p] = kParams[(size_t)p].def;
  for (int m = 0; m < kMacroCount; ++m)
    copyText(r.macros[(size_t)m].label, kLabels[m]);
  return r;
}

}  // namespace celestrian::dsp::synth
