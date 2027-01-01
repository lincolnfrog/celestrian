#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace celestrian::dsp::synth {

/** The control rate: everything slower than audio (glides, LFOs, filter
 * targets) is worked out on this fixed grid of samples, counted from the
 * engine's first — never from a block's top — so a render does not
 * depend on how the device cuts its blocks. */
inline constexpr int kControlSamples = 16;

/** sin(2πx) for x in [0, 1): a 9th-order odd fit, ~1e-6 off. */
inline float sinTurn(float x) {
  x = x < 0.25f ? x : x < 0.75f ? 0.5f - x : x - 1.0f;  // to [−¼, ¼]
  const float t = x * 6.283185307f;
  const float t2 = t * t;
  return t * (1.0f + t2 * (-1.0f / 6 + t2 * (1.0f / 120 + t2 * (-1.0f / 5040 +
                                                                t2 / 362880))));
}
inline float wrapTurn(float x) { return x - std::floor(x); }

/** A tanh that lands on ±1 at ±3 and stays. */
inline float softClip(float x) {
  x = std::clamp(x, -3.0f, 3.0f);
  const float x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float dbToGain(float db) { return std::pow(10.0f, db * 0.05f); }

/** A small deterministic noise source. */
struct Noise {
  uint32_t s = 0x9E3779B9u;
  uint32_t bits() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
  }
  /** −1 … 1. */
  float next() { return (float)(int32_t)bits() * (1.0f / 2147483648.0f); }
};

/** The splitmix64 finisher: the arp's position-keyed randomness. */
inline uint64_t mix64(uint64_t x) {
  x += 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}

}  // namespace celestrian::dsp::synth
