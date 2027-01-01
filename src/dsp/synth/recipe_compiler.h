#pragma once

#include <juce_core/juce_core.h>

#include <vector>

#include "synth_engine.h"
#include "synth_recipe.h"

namespace celestrian::dsp::synth {

inline constexpr const char* kRecipeSchema = "celestrian.synth_recipe.v1";
inline constexpr int kMaxVariations = 8;

/** A recipe file, compiled: a sound, up to eight variations of it, and
 * the arp dials it asks for. Message thread. */
struct RecipeBank {
  SynthRecipe recipe = defaultRecipe();
  struct Variation {
    juce::String name;
    SynthRecipe recipe;
  };
  std::vector<Variation> variations;
  /** The slot's own dial keys (`arp_on`, …) and values. */
  std::vector<std::pair<juce::String, float>> arp;
  juce::String notes;
  bool mutated = false;  // no longer the sound its name says
};

struct CompileResult {
  bool ok = false;
  juce::String error;  // when not ok
  juce::StringArray warnings;
  RecipeBank bank;
};

/** Reads a `synth_recipe_v1` object (docs/synth.md §8.1). Everything is
 * optional: `material` names the built-in sound the rest is laid over,
 * absent it is the neutral init sound. Numbers are clamped and unknown
 * keys skipped, each with a warning; only something that is not a recipe
 * at all fails. A sound with no `trim_db` is levelled here, which
 * renders about a second offline. */
CompileResult compileRecipe(const juce::var& json);
CompileResult compileRecipe(const juce::String& text);

/** The bank as the same JSON, complete: compileRecipe gives it back. */
juce::var recipeToVar(const RecipeBank& bank);
/** The arp dials as a recipe's `arp` section. */
juce::var arpToVar(const SynthDials& dials);

/** The parameter `key` names, or kParamCount. */
ParamId paramNamed(const juce::String& key);

}  // namespace celestrian::dsp::synth
