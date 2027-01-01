#include "synth_fx.h"

#include <algorithm>
#include <cmath>

namespace celestrian::dsp::synth {

namespace {
constexpr float kTwoPi = 6.2831853f;
/** The level the voices are levelled to on this bus, as a peak: what
 * the drive's makeup is worked out for. */
constexpr float kNominalPeak = 0.35f;
constexpr float kDriveBias = 0.12f;  // the asymmetry: even harmonics
}  // namespace

void SynthFx::prepare(double sample_rate) {
  sr_ = sample_rate;
  for (auto& line : line_) line.assign((size_t)(0.02 * sample_rate) + 8, 0.0f);
  reset();
}

void SynthFx::reset() {
  side_ = {};
  for (auto& line : line_) std::fill(line.begin(), line.end(), 0.0f);
  write_ = 0;
  lfo_ = 0.0f;
  hold_phase_ = 1.0f;
  seeded_ = false;
}

float SynthFx::tap(const std::vector<float>& line, float delay) const {
  const int size = (int)line.size();
  const int whole = (int)delay;
  const float f = delay - (float)whole;
  int a = write_ - whole;
  if (a < 0) a += size;
  int b = a - 1;
  if (b < 0) b += size;
  return lerp(line[(size_t)a], line[(size_t)b], f);
}

void SynthFx::process(float* l, float* r, int n, const FxControl& c,
                      bool fresh) {
  if (line_[0].empty()) return;
  const float sr = (float)sr_;
  if (fresh || !seeded_) {
    drive_gain_ = 1.0f + 5.0f * c.drive * c.drive + 1.5f * c.drive;
    // The bloom and the flattened peaks add loudness of their own.
    drive_makeup_ = kNominalPeak / softClip(kNominalPeak * drive_gain_) *
                    (1.0f - 0.28f * c.drive);
    warm_coeff_ = 1.0f - std::exp(-kTwoPi * 260.0f / sr);
    // 2.4 kHz … 16 kHz; drive rounds the top off a little more.
    const float top = 2400.0f * std::pow(16000.0f / 2400.0f, c.bandwidth) *
                      (1.0f - 0.35f * c.drive);
    top_coeff_ =
        1.0f - std::exp(-kTwoPi * std::min(top * 1.55f, 0.45f * sr) / sr);
    // Full by a third of the dial, and none with it at zero.
    bias_ = kDriveBias * std::min(1.0f, 3.0f * c.drive);
  }
  if (!seeded_) {
    // Where the glides below are heading, so the first note starts there.
    now_ = c;
    now_.drive = drive_gain_;
    now_.trim = c.trim * drive_makeup_;
    now_bias_ = bias_;
    seeded_ = true;
  }
  const auto glide = [&](float& v, float to) {
    v += (to - v) * (1.0f / kControlSamples);
  };
  const float hold_step = std::min(1.0f, lerp(26000.0f, 9000.0f, c.crush) / sr);
  const float steps = std::exp2(lerp(11.0f, 6.0f, c.crush));
  float* io[2] = {l, r};
  for (int i = 0; i < n; ++i) {
    glide(now_.drive, drive_gain_);
    glide(now_bias_, bias_);
    const float bias_out = softClip(now_bias_);
    glide(now_.crush, c.crush);
    glide(now_.chorus, c.chorus);
    glide(now_.trim, c.trim * drive_makeup_);
    glide(now_.pan_l, c.pan_l);
    glide(now_.pan_r, c.pan_r);
    const float amount = c.drive;
    hold_phase_ += hold_step;
    const bool take = hold_phase_ >= 1.0f;
    if (take) hold_phase_ -= 1.0f;
    lfo_ = wrapTurn(lfo_ + c.chorus_rate / sr);

    for (int ch = 0; ch < 2; ++ch) {
      Side& s = side_[(size_t)ch];
      float x = io[ch][i];
      // Tape drive, with a low-mid bloom that grows with it.
      s.warm += (x - s.warm) * warm_coeff_;
      x += 0.35f * amount * s.warm;
      x = softClip(x * now_.drive + now_bias_) - bias_out;
      // Lo-fi: two poles down, then the held and stepped converter.
      s.lp1 += (x - s.lp1) * top_coeff_;
      s.lp2 += (s.lp1 - s.lp2) * top_coeff_;
      x = s.lp2;
      if (take) s.held = std::round(x * steps) / steps;
      x = lerp(x, s.held, now_.crush);
      line_[(size_t)ch][(size_t)write_] = x;
      io[ch][i] = x;
    }
    // BBD chorus: two taps a quarter turn apart, one per side, over the
    // sum — the width comes from the taps, so a mono patch opens up.
    const float base = 0.0075f * sr, swing = 0.0024f * sr;
    for (int ch = 0; ch < 2; ++ch) {
      Side& s = side_[(size_t)ch];
      const float at =
          base + swing * sinTurn(wrapTurn(lfo_ + (ch == 0 ? 0.0f : 0.25f)));
      const float wet = 0.5f * (tap(line_[0], at) + tap(line_[1], at));
      s.wet_lp += (wet - s.wet_lp) * std::min(1.0f, kTwoPi * 6000.0f / sr);
      float y = io[ch][i] * (1.0f - 0.35f * now_.chorus) +
                0.75f * now_.chorus * s.wet_lp;
      y *= now_.trim * (ch == 0 ? now_.pan_l : now_.pan_r);
      // The drive's asymmetry leaves DC; an 8 Hz corner takes it out.
      const float out = y - s.dc_x + (1.0f - kTwoPi * 8.0f / sr) * s.dc_y;
      s.dc_x = y;
      s.dc_y = out;
      // The ceiling: untouched below −6 dBFS, bends in above.
      constexpr float knee = 0.5f;
      const float a = std::abs(out);
      io[ch][i] = a <= knee
                      ? out
                      : std::copysign(
                            knee + (kCeiling - knee) *
                                       softClip((a - knee) / (kCeiling - knee)),
                            out);
    }
    if (++write_ >= (int)line_[0].size()) write_ = 0;
  }
}

}  // namespace celestrian::dsp::synth
