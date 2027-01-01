#pragma once

#include <vector>

#include "fx_chain.h"
#include "synth/recipe_compiler.h"
#include "synth/synth_engine.h"

namespace celestrian::dsp {

/**
 * The built-in synth as a chain slot (docs/synth.md §9): an INSTRUMENT,
 * so it heads the chain, makes its clip a MIDI track and takes the live
 * MIDI, exactly as a hosted one does. A thin shell: the sound is
 * synth::SynthEngine's; what the slot adds is which recipe is on, the
 * way back through the last sixteen, and the save format.
 *
 * Not one of the default rack's cards (FxChain::kBuiltInTypes): it is
 * added to a track (AudioEngine::addSynthToChain) and can be removed.
 *
 * The recipe verbs are the MESSAGE thread's. A recipe is not an edit: it
 * is a knob, like every parameter, and has its own history instead of a
 * place in the session's undo.
 */
class SynthSlot : public FxSlot {
 public:
  SynthSlot();

  synth::SynthEngine engine;

  const char* typeId() const override { return "synth"; }
  bool isInstrument() const override { return true; }
  bool wantsStereo() const override { return true; }
  bool isSelfGenerating() const override { return engine.isSounding(); }

  void setClock(const BlockClock& clock) override { clock_ = clock; }
  /** Never reached: wantsStereo() makes the chain promote or skip. */
  void process(float* x, int n) override { juce::ignoreUnused(x, n); }
  void processStereo(float* l, float* r, int n) override;
  void processStereoMidi(float* l, float* r, int n,
                         const juce::MidiBuffer& midi) override;
  /** A slot that was off heard no note-offs: it starts from silence. */
  void switchedOn() override { silence_due_.store(true); }

  bool setParam(const juce::String& key, double value) override;
  void fillParams(juce::DynamicObject& out) const override;
  void fillMeters(juce::DynamicObject& out) const override;
  void fillPersistentExtras(juce::DynamicObject& out) const override;
  void restorePersistentExtras(const juce::DynamicObject& in) override;

  // ===== The recipe =====

  static constexpr int kHistory = 16;

  /** Each answers false, and changes nothing, when it cannot be done. */
  bool loadMaterial(int index);
  /** −1 is the recipe itself, 0…7 its variations. */
  bool selectVariation(int index);
  void mutate();
  /** One voice that glides, or twelve: of the recipe on, variations and
   * all. Not a new place in the history. */
  void setMono(bool mono);
  /** Another arp phrase. */
  void reseed();
  /** A dial's place in its range, 0 … 1, and the other way (a dial of
   * names or counts goes to the nearest). −1 for no such dial. */
  float place(const juce::String& key) const;
  void setPlace(const juce::String& key, float place);
  /** Back (−1) or forward (+1) through the recipes that were on. */
  bool stepHistory(int delta);
  /** Puts a compiled bank on: its knobs at their defaults, and the arp
   * dials it names. */
  void loadBank(synth::RecipeBank bank);

  const synth::RecipeBank& bank() const { return now().bank; }
  int variation() const { return now().variation; }
  const synth::SynthRecipe& activeRecipe() const;
  /** The recipe on and the arp as it stands, to read, copy and load. (A
   * session's record keeps the arp as the slot's own parameters.) */
  juce::var recipeOut() const;

 private:
  /** One place in the history: a bank, which of it was on, and where the
   * knobs stood. */
  struct Entry {
    synth::RecipeBank bank;
    int variation = -1;
    std::array<float, synth::kMacroCount> macros{};
  };

  void doPrepare(double sample_rate) override { engine.prepare(sample_rate); }
  const Entry& now() const { return history_[(size_t)at_]; }
  Entry& now() { return history_[(size_t)at_]; }
  void push(Entry entry);
  void keepMacros();
  void apply();
  static std::array<float, synth::kMacroCount> defaultMacros(
      const synth::SynthRecipe& recipe);

  std::vector<Entry> history_;
  int at_ = 0;
  BlockClock clock_;  // audio thread
  juce::MidiBuffer no_midi_;
  std::atomic<bool> silence_due_{false};
};

}  // namespace celestrian::dsp
