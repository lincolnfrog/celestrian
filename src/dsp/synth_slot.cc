#include "synth_slot.h"

#include <algorithm>
#include <cmath>

#include "synth/calibrate.h"
#include "synth/materials.h"

namespace celestrian::dsp {

namespace {
using synth::SynthDials;

// ===== THE SYNTH'S PARAMETERS =====
//
// One row per dial, as fx_chain.cc's tables: the key, the atomic, the
// range. ui/js/effect_schema.js mirrors the keys and the ranges, and
// effect_contract.test.mjs holds it to these rows: keep a row on one
// line, its range as literals. The eight macros are m0 … m7, 0 … 1.
struct Dial {
  const char* key;
  std::atomic<float> SynthDials::*value;
  float min, max;
  bool whole = false;  // a name or a count
};
constexpr Dial kSynthParams[] = {
    {"level", &SynthDials::level_db, -24.0f, 12.0f},
    {"arp_on", &SynthDials::arp_on, 0.0f, 1.0f},
    {"arp_latch", &SynthDials::arp_latch, 0.0f, 1.0f},
    {"arp_div", &SynthDials::arp_div, 0.0f, 8.0f, true},
    {"arp_pat", &SynthDials::arp_pat, 0.0f, 5.0f, true},
    {"arp_gate", &SynthDials::arp_gate, 0.1f, 1.25f},
    {"arp_density", &SynthDials::arp_density, 0.15f, 1.0f},
    {"arp_swing", &SynthDials::arp_swing, 0.5f, 0.7f},
    {"arp_rotate", &SynthDials::arp_rotate, 0.0f, 31.0f, true},
    {"arp_octaves", &SynthDials::arp_octaves, 1.0f, 3.0f, true},
    {"arp_mutate", &SynthDials::arp_mutate, 0.0f, 1.0f},
    {"arp_loop", &SynthDials::arp_loop, 0.0f, 2.0f, true},
    {"arp_seed", &SynthDials::arp_seed, 0.0f, 65535.0f, true},
};

/** The macro `key` names (m0 … m7), or −1. */
int macroOf(const juce::String& key) {
  if (key.length() != 2 || key[0] != 'm') return -1;
  const int m = (int)(key[1] - '0');
  return m >= 0 && m < synth::kMacroCount ? m : -1;
}
}  // namespace

SynthSlot::SynthSlot() {
  Entry first;
  first.bank.recipe = synth::material(0);
  first.macros = defaultMacros(first.bank.recipe);
  history_.push_back(std::move(first));
  apply();
}

// ===== Audio thread =====

void SynthSlot::processStereo(float* l, float* r, int n) {
  processStereoMidi(l, r, n, no_midi_);
}

void SynthSlot::processStereoMidi(float* l, float* r, int n,
                                  const juce::MidiBuffer& midi) {
  if (silence_due_.exchange(false)) engine.reset();
  engine.process(l, r, n, midi, clock_);
}

// ===== Parameters and the save format =====

bool SynthSlot::setParam(const juce::String& key, double value) {
  if (!std::isfinite(value)) return false;
  if (const int m = macroOf(key); m >= 0) {
    engine.dials.macro[(size_t)m].store(juce::jlimit(0.0f, 1.0f, (float)value));
    return true;
  }
  for (const auto& p : kSynthParams) {
    if (key != p.key) continue;
    (engine.dials.*p.value).store(juce::jlimit(p.min, p.max, (float)value));
    return true;
  }
  return false;
}

void SynthSlot::fillParams(juce::DynamicObject& out) const {
  for (int m = 0; m < synth::kMacroCount; ++m)
    out.setProperty("m" + juce::String(m),
                    engine.dials.macro[(size_t)m].load());
  for (const auto& p : kSynthParams)
    out.setProperty(p.key, (engine.dials.*p.value).load());
  out.setProperty("variation", variation());
  out.setProperty("name", juce::String::fromUTF8(activeRecipe().name));
  out.setProperty("isInstrument", true);
}

void SynthSlot::fillMeters(juce::DynamicObject& out) const {
  juce::Array<juce::var> labels, defaults, variations;
  for (const auto& m : activeRecipe().macros) {
    labels.add(juce::String::fromUTF8(m.label));
    defaults.add(m.default_value);
  }
  for (const auto& v : bank().variations) variations.add(v.name);
  auto* o = new juce::DynamicObject();
  o->setProperty("labels", labels);
  o->setProperty("defaults", defaults);
  o->setProperty("variations", variations);
  o->setProperty("back", at_ > 0);
  o->setProperty("forward", at_ + 1 < (int)history_.size());
  o->setProperty("mutated", bank().mutated);
  o->setProperty("mono", activeRecipe().mono);
  o->setProperty("voices", engine.voiceCount());
  o->setProperty("step", engine.arpStep());
  out.setProperty("synth", juce::var(o));
}

void SynthSlot::fillPersistentExtras(juce::DynamicObject& out) const {
  out.setProperty("recipe", synth::recipeToVar(bank()));
}

void SynthSlot::restorePersistentExtras(const juce::DynamicObject& in) {
  auto read = synth::compileRecipe(in.getProperty("recipe"));
  if (!read.ok) return;  // no recipe in the record: the first Material
  Entry entry;
  entry.bank = std::move(read.bank);
  const int count = (int)entry.bank.variations.size();
  entry.variation =
      in.hasProperty("variation")
          ? juce::jlimit(-1, count - 1, (int)in.getProperty("variation"))
          : -1;
  entry.macros = defaultMacros(entry.bank.recipe);
  history_.clear();
  history_.push_back(std::move(entry));
  at_ = 0;
  apply();
}

// ===== The dials by place =====

float SynthSlot::place(const juce::String& key) const {
  if (const int m = macroOf(key); m >= 0)
    return engine.dials.macro[(size_t)m].load();
  for (const auto& p : kSynthParams)
    if (key == p.key)
      return ((engine.dials.*p.value).load() - p.min) / (p.max - p.min);
  return -1.0f;
}

void SynthSlot::setPlace(const juce::String& key, float place) {
  float value = juce::jlimit(0.0f, 1.0f, place);
  for (const auto& p : kSynthParams) {
    if (key != p.key) continue;
    value = p.min + value * (p.max - p.min);
    if (p.whole) value = std::round(value);
  }
  setParam(key, value);
}

void SynthSlot::reseed() {
  setParam("arp_seed", 1 + juce::Random::getSystemRandom().nextInt(65535));
}

// ===== The recipe =====

const synth::SynthRecipe& SynthSlot::activeRecipe() const {
  const Entry& e = now();
  return e.variation >= 0 && e.variation < (int)e.bank.variations.size()
             ? e.bank.variations[(size_t)e.variation].recipe
             : e.bank.recipe;
}

juce::var SynthSlot::recipeOut() const {
  juce::var out = synth::recipeToVar(bank());
  out.getDynamicObject()->setProperty("arp", synth::arpToVar(engine.dials));
  return out;
}

std::array<float, synth::kMacroCount> SynthSlot::defaultMacros(
    const synth::SynthRecipe& recipe) {
  std::array<float, synth::kMacroCount> out;
  for (size_t m = 0; m < out.size(); ++m)
    out[m] = recipe.macros[m].default_value;
  return out;
}

void SynthSlot::keepMacros() {
  for (size_t m = 0; m < now().macros.size(); ++m)
    now().macros[m] = engine.dials.macro[m].load();
}

void SynthSlot::apply() {
  for (size_t m = 0; m < now().macros.size(); ++m)
    engine.dials.macro[m].store(now().macros[m]);
  engine.setRecipe(activeRecipe());
}

void SynthSlot::push(Entry entry) {
  keepMacros();
  history_.resize((size_t)at_ + 1);  // what was stepped back from goes
  history_.push_back(std::move(entry));
  if ((int)history_.size() > kHistory) history_.erase(history_.begin());
  at_ = (int)history_.size() - 1;
  apply();
}

bool SynthSlot::loadMaterial(int index) {
  if (index < 0 || index >= synth::kMaterialCount) return false;
  synth::RecipeBank bank;
  bank.recipe = synth::material(index);
  loadBank(std::move(bank));
  return true;
}

void SynthSlot::loadBank(synth::RecipeBank bank) {
  for (const auto& [key, value] : bank.arp) setParam(key, value);
  Entry entry;
  entry.macros = defaultMacros(bank.recipe);
  entry.bank = std::move(bank);
  push(std::move(entry));
}

bool SynthSlot::selectVariation(int index) {
  if (index < -1 || index >= (int)bank().variations.size() ||
      index == variation())
    return false;
  now().variation = index;
  engine.setRecipe(activeRecipe());  // the knobs stay where they are
  return true;
}

void SynthSlot::setMono(bool mono) {
  now().bank.recipe.mono = mono;
  for (auto& v : now().bank.variations) v.recipe.mono = mono;
  engine.setRecipe(activeRecipe());
}

void SynthSlot::mutate() {
  Entry entry;
  entry.bank.recipe = synth::mutateRecipe(
      activeRecipe(), (uint64_t)juce::Random::getSystemRandom().nextInt64());
  entry.bank.mutated = true;
  auto& recipe = entry.bank.recipe;
  recipe.trim_db = synth::calibratedTrimDb(recipe);
  for (size_t m = 0; m < entry.macros.size(); ++m)
    entry.macros[m] = engine.dials.macro[m].load();
  push(std::move(entry));
}

bool SynthSlot::stepHistory(int delta) {
  const int to = at_ + delta;
  if (delta == 0 || to < 0 || to >= (int)history_.size()) return false;
  keepMacros();
  at_ = to;
  apply();
  return true;
}

}  // namespace celestrian::dsp
