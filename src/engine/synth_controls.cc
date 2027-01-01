// AudioEngine — THE KEYBOARD'S KNOBS, FADERS AND PADS (message thread
// only; docs/synth.md §7): what dsp::synth::ControlMap says of the events
// the audio thread took out of the live MIDI, done to the synth of the
// armed track.

#include "../audio_engine.h"
#include "../dsp/synth_slot.h"
#include "engine_internal.h"

namespace {
using celestrian::dsp::SynthSlot;
namespace synth = celestrian::dsp::synth;

/** A synth on a track, as the control map turns it. */
struct SynthSurface : synth::ControlSurface {
  explicit SynthSurface(SynthSlot& s) : slot(s) {}

  static juce::String keyOf(int target) {
    return synth::controlTargets()[(size_t)target].key;
  }
  float place(int target) const override { return slot.place(keyOf(target)); }
  void turnTo(int target, float place) override {
    slot.setPlace(keyOf(target), place);
    touched = true;
  }
  void press(int target) override { touched |= pressed(keyOf(target)); }

  /** True when the press did something. */
  bool pressed(const juce::String& key) {
    if (key.startsWith("sound")) {
      // A recipe's variations take the pads from the built-in sounds.
      const int i = key.getTrailingIntValue() - 1;
      return slot.bank().variations.empty() ? slot.loadMaterial(i)
                                            : slot.selectVariation(i);
    }
    if (key == "back" || key == "forward")
      return slot.stepHistory(key == "back" ? -1 : 1);
    if (key == "arp_on" || key == "arp_latch")
      slot.setPlace(key, slot.place(key) >= 0.5f ? 0.0f : 1.0f);
    else if (key == "reseed")
      slot.reseed();
    else if (key == "mutate")
      slot.mutate();
    else if (key == "mono")
      slot.setMono(!slot.activeRecipe().mono);
    return true;
  }

  SynthSlot& slot;
  bool touched = false;
};
}  // namespace

std::pair<celestrian::AudioNode*, SynthSlot*> AudioEngine::armedSynth() const {
  std::pair<celestrian::AudioNode*, SynthSlot*> found{nullptr, nullptr};
  celestrian::engine_internal::forEachNode(
      *root_node, [&](celestrian::AudioNode& node) {
        if (!node.midi_armed.load()) return;
        for (const auto& slot : node.fxChain()->slots())
          if (auto* s = dynamic_cast<SynthSlot*>(slot.get()))
            found = {&node, s};
      });
  return found;
}

void AudioEngine::noteControlsLive() {
  control_map_.setLive(armedSynth().second != nullptr);
}

void AudioEngine::pumpControls() {
  auto* slot = armedSynth().second;
  control_map_.setLive(slot != nullptr);
  std::optional<SynthSurface> surface;
  if (slot != nullptr) surface.emplace(*slot);
  bool map_changed = false;
  control_queue_.drain([&](const juce::uint8* bytes, int size) {
    map_changed |=
        control_map_.handle(bytes, size, surface ? &*surface : nullptr);
  });
  if (surface && surface->touched) markSessionDirty();
  if (map_changed) saveControlMap();
}

bool AudioEngine::setSynthLearn(const juce::String& target) {
  const int at = synth::controlTargetNamed(target);
  control_map_.learn(at);
  return at >= 0 || target.isEmpty();
}

bool AudioEngine::clearSynthControl(const juce::String& target) {
  if (!control_map_.clear(synth::controlTargetNamed(target))) return false;
  saveControlMap();
  return true;
}

void AudioEngine::resetSynthControls() {
  control_map_.learn(-1);
  control_map_.reset();
  saveControlMap();
}

void AudioEngine::setControlMapFile(const juce::File& file) {
  control_map_file_ = file;
  if (file.existsAsFile())
    control_map_.fromVar(juce::JSON::parse(file.loadFileAsString()));
}

void AudioEngine::saveControlMap() const {
  if (control_map_file_ == juce::File()) return;  // tests keep none
  control_map_file_.getParentDirectory().createDirectory();
  control_map_file_.replaceWithText(juce::JSON::toString(control_map_.toVar()));
}

juce::var AudioEngine::synthControlsVar() const {
  // {learning, bindings: {target: "CC 74"}, waiting: {dial: 0 … 1}}
  const int learning = control_map_.learning();
  auto* bound = new juce::DynamicObject();
  auto* waiting = new juce::DynamicObject();
  auto* o = new juce::DynamicObject();
  const juce::var result(o);
  o->setProperty(
      "learning",
      learning < 0
          ? juce::String()
          : juce::String(synth::controlTargets()[(size_t)learning].key));
  o->setProperty("bindings", juce::var(bound));
  o->setProperty("waiting", juce::var(waiting));
  auto* slot = armedSynth().second;
  for (const auto& b : control_map_.bindings()) {
    const char* key = synth::controlTargets()[(size_t)b.target].key;
    bound->setProperty(key, b.source.label());
    if (slot == nullptr) continue;
    if (const auto at = control_map_.waiting(b, SynthSurface(*slot)))
      waiting->setProperty(key, *at);
  }
  return result;
}
