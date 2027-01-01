#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <vector>

namespace celestrian::dsp::synth {

/**
 * THE KEYBOARD'S KNOBS, FADERS AND PADS on the synth (docs/synth.md §7):
 * which control turns or presses what, and how a control that is not
 * where its dial is takes hold of it. No knowledge of the engine: what it
 * turns is behind ControlSurface.
 *
 * Two halves. takes() is the audio thread's (and the only thing here that
 * is): it says of each live event whether the map wants it, so that a
 * knob never reaches a take. The rest is the message thread's.
 */

/** Something a control can be bound to. A dial has a place, 0 … 1; a
 * button is pressed. */
struct ControlTarget {
  const char* key;  // a dial's is the slot parameter it turns
  bool button;
};
inline constexpr int kSoundPads = 8;
/** All of them. ui/js/synth_schema.js lists the same keys. */
const std::vector<ControlTarget>& controlTargets();
/** The index of `key`, or −1. */
int controlTargetNamed(const juce::String& key);

/** Where a message comes from. */
struct ControlSource {
  bool note = false;  // a pad's note, else a CC
  int channel = 0;    // 1 … 16; 0 = any
  int number = 0;
  bool operator==(const ControlSource&) const = default;
  bool matches(const ControlSource& s) const {
    return note == s.note && number == s.number &&
           (channel == 0 || s.channel == 0 || channel == s.channel);
  }
  /** "CC 74", "Pad 36". */
  juce::String label() const;
};

/** What a CC's value says. An endless encoder in one of the relative
 * modes sends how far it was turned, about a resting value. */
enum class EncoderMode { Absolute, Around64, Around0, Around16, Count };

struct ControlBinding {
  ControlSource source;
  int target = -1;
  EncoderMode mode = EncoderMode::Absolute;

  // Where the hand is.
  int last = -1;       // the last raw value
  int running = 0;     // how many times it has come in a row
  int ruled_out = 0;   // a bit per mode that one of its values was not of
  float hand = -1.0f;  // an absolute control's place, 0 … 1; −1 unknown
  float left = -1.0f;  // where the dial was after this control moved it
  float fine = 0.0f;   // a relative one's place between a dial's steps
};

/** What the map turns: the synth of the track that has the keys. Places
 * are 0 … 1 of a dial's range. */
struct ControlSurface {
  virtual ~ControlSurface() = default;
  virtual float place(int target) const = 0;
  virtual void turnTo(int target, float place) = 0;
  virtual void press(int target) = 0;
};

class ControlMap {
 public:
  /** SOFT TAKEOVER: an absolute control holds a dial once it comes this
   * near it, or passes it. */
  static constexpr float kNear = 3.0f / 127.0f;
  /** Clicks of an endless encoder over a dial's whole range. */
  static constexpr float kClicks = 96.0f;

  /** Starts with the factory map. */
  ControlMap();

  // ===== Audio thread =====

  /** True when this event is a mapped control's, or the one being
   * learned: it is the map's, and not the instrument's or a take's.
   * Never while the keys play something other than a synth. */
  bool takes(const juce::uint8* bytes, int size) const;

  // ===== Message thread =====

  /** Whether the keys are on a synth now. */
  void setLive(bool live) { live_.store(live); }
  /** One event takes() took. True when the map itself changed: a control
   * learned, or an encoder's mode found out. `surface` may be null. */
  bool handle(const juce::uint8* bytes, int size, ControlSurface* surface);

  /** The next control moved is bound to `target` (−1: to nothing, stop
   * waiting). A control has one target and a target one control. */
  void learn(int target);
  int learning() const { return learning_target_; }
  /** False when nothing was bound to it. */
  bool clear(int target);
  /** The factory map: Arturia's KeyLab mkII as it comes, whose knobs and
   * faders are also the MIDI standard's sound controllers. */
  void reset();

  const std::vector<ControlBinding>& bindings() const { return bindings_; }
  const ControlBinding* bindingOf(int target) const;
  /** Where an absolute control stands when it does not hold its dial —
   * the place it must be brought to the dial from — or nothing. */
  std::optional<float> waiting(const ControlBinding& binding,
                               const ControlSurface& surface) const;

  /** The map as JSON, and back; anything unreadable in it is skipped.
   * False, and nothing changed, when it is not a map at all. */
  juce::var toVar() const;
  bool fromVar(const juce::var& json);

 private:
  void bind(ControlBinding binding);
  void publishRoutes();
  /** Notes what a run of values says about an encoder. True when that
   * changed the binding's mode. */
  static bool findMode(ControlBinding& b, int value);
  static bool holds(const ControlBinding& b, float place);

  std::vector<ControlBinding> bindings_;
  int learning_target_ = -1;

  // The audio thread's view: a bit per (note?, channel, number).
  static constexpr int kWords = 2 * 16 * 128 / 64;
  std::array<std::atomic<uint64_t>, (size_t)kWords> routes_{};
  std::atomic<bool> live_{false};
  enum { kNotLearning, kLearnCc, kLearnAny };
  std::atomic<int> learning_{kNotLearning};
};

}  // namespace celestrian::dsp::synth
