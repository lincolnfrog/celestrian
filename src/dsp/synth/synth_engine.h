#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>

#include "clock_context.h"
#include "q_arp.h"
#include "recipe_mailbox.h"
#include "synth_fx.h"
#include "synth_voice.h"

namespace celestrian::dsp::synth {

/** The live dials: atomics, written by whoever turns them (the UI, a
 * session load) and read once per block. The slot's parameter table
 * (synth_slot.cc) states their keys and ranges. */
struct SynthDials {
  std::array<std::atomic<float>, kMacroCount> macro{};
  std::atomic<float> level_db{0.0f};
  std::atomic<float> arp_on{0.0f}, arp_latch{0.0f};
  std::atomic<float> arp_div{4.0f};  // an index into kArpDivisions
  std::atomic<float> arp_pat{0.0f};  // ArpPattern
  std::atomic<float> arp_gate{0.65f}, arp_density{1.0f}, arp_swing{0.5f};
  std::atomic<float> arp_rotate{0.0f}, arp_octaves{1.0f}, arp_mutate{0.0f};
  std::atomic<float> arp_loop{0.0f};  // 0, 1, 2 → 1, 2, 4 Q
  std::atomic<float> arp_seed{1.0f};
};

/**
 * The synth (docs/synth.md §2): MIDI and the island's clock in, stereo
 * out. Twelve voices, or one that glides. No knowledge of nodes,
 * chains, sessions or the UI.
 *
 * process() is the audio thread's: no allocation, no lock, no I/O. The
 * render is a function of the events, the clock and what came before —
 * never of the block size (kControlSamples).
 */
class SynthEngine {
 public:
  static constexpr int kMaxVoices = 12;

  SynthEngine();

  SynthDials dials;

  /** Message thread, no process() running. Allocates. */
  void prepare(double sample_rate);
  /** Audio thread, or no process() running: silence, with no key down. */
  void reset();
  /** Message thread: the next block plays `recipe`, gliding there. */
  void setRecipe(const SynthRecipe& recipe) { mailbox_.post(recipe); }

  /** Audio thread. OVERWRITES l and r. */
  void process(float* l, float* r, int n, const juce::MidiBuffer& midi,
               const BlockClock& clock);

  /** Something sounds, or will without another event: a voice, or a
   * chord in the arp. */
  bool isSounding() const { return sounding_.load(std::memory_order_relaxed); }

  // Telemetry for the 20 Hz poll.
  int voiceCount() const {
    return voices_live_.load(std::memory_order_relaxed);
  }
  int arpStep() const { return arp_step_.load(std::memory_order_relaxed); }

 private:
  void handle(const juce::uint8* bytes, int size);
  void keyDown(int note, float velocity);
  void keyUp(int note);
  void releaseKey(int note);
  void setPedal(bool down);
  void soundOff(bool hard);
  void switchArp(bool on);
  void playNote(int note, float velocity);
  void stopNote(int note);
  void tick();
  ArpSettings arpSettings() const;
  bool arpOn() const { return arp_on_; }

  double sr_ = 48000.0;
  RecipeMailbox mailbox_;
  std::array<SynthVoice, kMaxVoices> voices_;
  VoiceControl control_;
  SynthFx fx_;
  FxControl fx_control_;
  QArp arp_;
  ArpSettings arp_settings_;
  ArpGrid grid_;
  bool arp_on_ = false;

  // The glide: every parameter toward its target, one-pole per tick.
  std::array<float, kParamCount> target_{}, glide_{};
  std::array<float, kMacroCount> macro_seen_{};
  bool targets_stale_ = true, seeded_ = false;
  std::array<float, 5> lfo_to_{};  // the depth on each LFO target
  VoiceMix mix_target_;
  float trim_ = 1.0f;
  float bend_ = 0, wheel_ = 0, touch_ = 0;        // as played
  float bend_s_ = 0, wheel_s_ = 0, touch_s_ = 0;  // gliding
  float lfo_phase_ = 0, lfo_value_ = 0;
  int64_t lfo_cycle_ = 0;  // LFO 1's turns, running free
  float vibrato_phase_ = 0, wow_phase_ = 0, flutter_phase_ = 0;

  int64_t now_ = 0;  // the clock at the sample being made
  int tick_at_ = 0;  // samples into the control tick

  // The keys: how many hold each note (a finger and a take can both),
  // and which the pedal is keeping.
  std::array<uint8_t, 128> down_{};
  std::array<float, 128> down_velocity_{};
  std::array<bool, 128> pedalled_{};
  bool pedal_ = false;
  bool mono_ = false;
  std::array<int, 128> mono_stack_{};  // the last key played wins
  int mono_count_ = 0;
  uint32_t strikes_ = 0;
  int quiet_ = 0;  // samples since the last voice ended

  std::atomic<bool> sounding_{false};
  std::atomic<int> voices_live_{0}, arp_step_{-1};
};

}  // namespace celestrian::dsp::synth
