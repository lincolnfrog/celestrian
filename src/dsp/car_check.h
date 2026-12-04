#pragma once

#include <array>
#include <cmath>
#include <cstdint>

#include "effects.h"

namespace celestrian::dsp {

/**
 * THE CAR CHECK (docs/mastering.md §2a): a LISTENING mode on the
 * monitor path — the master as a car will play it, on headphones.
 *
 *   - THE CABIN: a small closed space lifts the low end by itself. The
 *     lows are left where they are and everything above them is brought
 *     DOWN by the same amount, so the bass leads as it does in a car
 *     and nothing is pushed toward full scale. (It plays quieter than
 *     the master for that reason: turn the monitors up, as one does in
 *     a car.)
 *   - THE ROAD: a steady rumble with a wash of noise over it, under the
 *     music, the way tyre and wind noise sit under a car stereo. What
 *     it covers is what will not be heard there.
 *
 * It is never in a file: the engine runs it on the device's output
 * after the graph, the fades and the meters (audio_callback.cc), and a
 * bounce renders the graph directly. Off, it does not touch a sample.
 * It comes and goes over a short ramp. Every figure here is a first
 * tuning, to be set by ear against a real car.
 *
 * prepare: message thread, no callback running (the device is
 * starting). process: audio thread, no heap, no locks.
 */
class CarCheck {
 public:
  /** How far the cabin lifts the low end over the rest, dB. */
  static constexpr float kCabinLiftDb = 8.0f;
  static constexpr double kCabinCornerHz = 90.0;
  /** The road's two parts, RMS per channel (linear, re full scale): the
   * rumble under `kRumbleHz`, and the wash rolling off above
   * `kWashHz`. About −31 and −42 dBFS. */
  static constexpr float kRumbleRms = 0.028f;
  static constexpr float kWashRms = 0.008f;
  static constexpr double kRumbleHz = 110.0;
  static constexpr double kWashHz = 1000.0;
  static constexpr double kRampSeconds = 0.030;

  CarCheck() { prepare(44100.0); }

  void prepare(double sample_rate) {
    trim_ = std::pow(10.0f, -kCabinLiftDb / 20.0f);
    for (auto& side : sides_) {
      side.cabin.setLowShelf(sample_rate, kCabinCornerHz, kCabinLiftDb);
      side.rumble.setLowPass(sample_rate, kRumbleHz, 0.70710678);
      side.cabin.reset();
      side.rumble.reset();
      side.wash = 0.0f;
    }
    // The noise source is white, uniform in [−1, 1): power 1/3. What a
    // filter keeps of it sets the gain that lands each part on its RMS.
    const double white = 1.0 / 3.0;
    // A 2-pole Butterworth passes an equivalent 1.11 × its corner.
    const double rumble_kept = white * 2.0 * 1.11 * kRumbleHz / sample_rate;
    rumble_gain_ = kRumbleRms / (float)std::sqrt(rumble_kept);
    wash_k_ = (float)(1.0 - std::exp(-2.0 * 3.14159265358979 * kWashHz /
                                     sample_rate));
    const double wash_kept = white * wash_k_ / (2.0 - wash_k_);
    wash_gain_ = kWashRms / (float)std::sqrt(wash_kept);
    ramp_step_ = (float)(1.0 / (kRampSeconds * sample_rate));
    mix_ = 0.0f;
  }

  /** Whether the mode is, or is still fading, in the signal. */
  bool sounding() const { return mix_ > 0.0f; }

  /** In place on the device's first two channels. `on` is the switch;
   * the mix ramps toward it. */
  void process(float* const* out, int channels, int n, bool on) {
    if (!on && mix_ <= 0.0f) return;  // off: not one sample is touched
    const int used = channels < 2 ? channels : 2;
    for (int i = 0; i < n; ++i) {
      mix_ += on ? ramp_step_ : -ramp_step_;
      mix_ = mix_ < 0.0f ? 0.0f : mix_ > 1.0f ? 1.0f : mix_;
      for (int ch = 0; ch < used; ++ch) {
        if (out[ch] == nullptr) continue;
        Side& side = sides_[(size_t)ch];
        const float dry = out[ch][i];
        const float white = noise(side.seed);
        side.wash += wash_k_ * (white - side.wash);
        const float road = rumble_gain_ * side.rumble.processSample(white) +
                           wash_gain_ * side.wash;
        float car = trim_ * side.cabin.processSample(dry) + road;
        car = car < -1.0f ? -1.0f : car > 1.0f ? 1.0f : car;
        out[ch][i] = dry + mix_ * (car - dry);
      }
    }
    if (!on && mix_ <= 0.0f) {
      // Gone: the next time starts from rest.
      for (auto& side : sides_) {
        side.cabin.reset();
        side.rumble.reset();
        side.wash = 0.0f;
      }
    }
  }

 private:
  struct Side {
    Biquad cabin, rumble;
    float wash = 0.0f;
    uint32_t seed;
  };

  /** White noise in [−1, 1) (xorshift: cheap, and a road is not a
   * cipher). */
  static float noise(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return (float)(int32_t)s * (1.0f / 2147483648.0f);
  }

  // Each side its own road: the same noise on both would sit in the
  // middle of the head, where no road is.
  std::array<Side, 2> sides_{{{Biquad(), Biquad(), 0.0f, 0x9e3779b9u},
                              {Biquad(), Biquad(), 0.0f, 0x7f4a7c15u}}};
  float trim_ = 1.0f;
  float rumble_gain_ = 0.0f, wash_gain_ = 0.0f, wash_k_ = 0.0f;
  float ramp_step_ = 0.0f;
  float mix_ = 0.0f;
};

}  // namespace celestrian::dsp
