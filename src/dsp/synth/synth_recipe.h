#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace celestrian::dsp::synth {

/**
 * THE RECIPE (docs/synth.md §3): one sound, as a flat POD — the deep
 * parameters, the eight macros over them, the voice mode and the output
 * trim. The audio thread receives recipes whole (RecipeMailbox).
 *
 * kParams is the ONE statement of a deep parameter: its JSON key, range,
 * default and unit. The compiler, the macros and the guide read it.
 */

enum class Unit : uint8_t {
  Linear,
  Log,   // a frequency or a time: glides on a log scale
  Whole  // a whole number or a choice (kChoices names those)
};

enum ParamId : uint8_t {
  kOscAShape,
  kOscAPw,
  kSubLevel,
  kSubShape,
  kSubOctave,
  kOscBMode,
  kOscBMix,
  kOscBShape,
  kOscBSemi,
  kOscBDetune,
  kFmRatio,
  kFmDepth,
  kFmDecay,
  kTextureMode,
  kTextureLevel,
  kFilterMode,
  kFilterCutoff,
  kFilterRes,
  kFilterKeytrack,
  kHpf,
  kPreFilterDrive,
  kAmpAttack,
  kAmpDecay,
  kAmpSustain,
  kAmpRelease,
  kModAttack,
  kModDecay,
  kModSustain,
  kModRelease,
  kModToCutoff,
  kModToPitch,
  kModToFm,
  kVelToAmp,
  kVelToCutoff,
  kVelToFm,
  kVoiceSlop,
  kPitchDrift,
  kStereoSpread,
  kGlide,
  kLfoSync,
  kLfoRate,
  kLfoWave,
  kLfoTarget,
  kLfoDepth,
  kTapeWow,
  kTapeDrive,
  kLofiBandwidth,
  kLofiCrush,
  kChorusMix,
  kChorusRate,
  kBendRange,
  kTouchToCutoff,
  kTouchToLfo,
  kWheelToVibrato,
  kWheelToLfo,
  kParamCount
};

struct ParamInfo {
  const char* key;
  float min, max, def;
  Unit unit;
};

inline constexpr std::array<ParamInfo, kParamCount> kParams = {{
    {"osc_a_shape", 0.0f, 1.0f, 0.5f, Unit::Linear},
    {"osc_a_pw", 0.1f, 0.9f, 0.5f, Unit::Linear},
    {"sub_level", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"sub_shape", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"sub_octave", -2.0f, -1.0f, -1.0f, Unit::Whole},
    {"osc_b_mode", 0.0f, 1.0f, 0.0f, Unit::Whole},
    {"osc_b_mix", 0.0f, 1.0f, 0.4f, Unit::Linear},
    {"osc_b_shape", 0.0f, 1.0f, 0.66f, Unit::Linear},
    {"osc_b_semi", -24.0f, 24.0f, 0.0f, Unit::Whole},
    {"osc_b_detune_cents", -35.0f, 35.0f, 6.0f, Unit::Linear},
    {"fm_ratio", 0.5f, 14.0f, 1.0f, Unit::Linear},
    {"fm_depth", 0.0f, 1.0f, 0.2f, Unit::Linear},
    {"fm_decay_ms", 10.0f, 4000.0f, 300.0f, Unit::Log},
    {"texture_mode", 0.0f, 2.0f, 1.0f, Unit::Whole},
    {"texture_level", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"filter_mode", 0.0f, 2.0f, 0.0f, Unit::Whole},
    {"filter_cutoff_hz", 35.0f, 16000.0f, 2400.0f, Unit::Log},
    {"filter_res", 0.0f, 0.9f, 0.1f, Unit::Linear},
    {"filter_keytrack", 0.0f, 1.0f, 0.4f, Unit::Linear},
    {"hpf_hz", 20.0f, 600.0f, 40.0f, Unit::Log},
    {"pre_filter_drive", 0.0f, 1.0f, 0.1f, Unit::Linear},
    {"amp_attack_ms", 1.0f, 2000.0f, 3.0f, Unit::Log},
    {"amp_decay_ms", 15.0f, 4000.0f, 600.0f, Unit::Log},
    {"amp_sustain", 0.0f, 1.0f, 0.6f, Unit::Linear},
    {"amp_release_ms", 10.0f, 4500.0f, 250.0f, Unit::Log},
    {"mod_attack_ms", 1.0f, 2000.0f, 2.0f, Unit::Log},
    {"mod_decay_ms", 15.0f, 4000.0f, 300.0f, Unit::Log},
    {"mod_sustain", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"mod_release_ms", 10.0f, 4500.0f, 200.0f, Unit::Log},
    {"mod_to_cutoff_oct", -4.0f, 6.0f, 0.0f, Unit::Linear},
    {"mod_to_pitch_semi", -12.0f, 24.0f, 0.0f, Unit::Linear},
    {"mod_to_fm", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"vel_to_amp", 0.0f, 1.0f, 0.7f, Unit::Linear},
    {"vel_to_cutoff", 0.0f, 1.0f, 0.4f, Unit::Linear},
    {"vel_to_fm", 0.0f, 1.0f, 0.5f, Unit::Linear},
    {"voice_slop", 0.0f, 1.0f, 0.15f, Unit::Linear},
    {"pitch_drift_cents", 0.0f, 25.0f, 3.0f, Unit::Linear},
    {"stereo_spread", 0.0f, 1.0f, 0.3f, Unit::Linear},
    {"glide_ms", 0.0f, 1000.0f, 40.0f, Unit::Linear},
    {"lfo1_sync", 0.0f, 8.0f, 3.0f, Unit::Whole},
    {"lfo1_rate_hz", 0.1f, 12.0f, 4.0f, Unit::Log},
    {"lfo1_wave", 0.0f, 3.0f, 0.0f, Unit::Whole},
    {"lfo1_target", 0.0f, 4.0f, 0.0f, Unit::Whole},
    {"lfo1_depth", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"tape_wow", 0.0f, 1.0f, 0.1f, Unit::Linear},
    {"tape_drive", 0.0f, 1.0f, 0.1f, Unit::Linear},
    {"lofi_bandwidth", 0.0f, 1.0f, 1.0f, Unit::Linear},
    {"lofi_crush", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"chorus_mix", 0.0f, 1.0f, 0.0f, Unit::Linear},
    {"chorus_rate_hz", 0.1f, 5.0f, 0.6f, Unit::Log},
    {"bend_range_semi", 1.0f, 12.0f, 2.0f, Unit::Whole},
    {"touch_to_cutoff_oct", 0.0f, 3.0f, 0.8f, Unit::Linear},
    {"touch_to_lfo", 0.0f, 1.0f, 0.2f, Unit::Linear},
    {"wheel_to_vibrato", 0.0f, 1.0f, 0.5f, Unit::Linear},
    {"wheel_to_lfo", 0.0f, 1.0f, 0.0f, Unit::Linear},
}};

/** The names of a choice parameter's values, from its minimum up. */
struct ChoiceInfo {
  ParamId param;
  int count;
  std::array<const char*, 9> names;
};
inline constexpr std::array<ChoiceInfo, 6> kChoices = {{
    {kOscBMode, 2, {"analog", "fm"}},
    {kTextureMode, 3, {"vinyl", "pink", "chiff"}},
    {kFilterMode, 3, {"lp24", "lp12", "bp12"}},
    {kLfoSync,
     9,
     {"free", "1/1", "1/2", "1/3", "1/4", "1/6", "1/8", "1/12", "1/16"}},
    {kLfoWave, 4, {"sine", "tri", "random", "ramp"}},
    {kLfoTarget, 5, {"filter", "autopan", "tremolo", "vibrato", "pwm"}},
}};
/** The cycles of LFO 1 per Q, by lfo1_sync (0 = free). */
inline constexpr std::array<int, 9> kLfoCyclesPerQ = {0, 1, 2,  3, 4,
                                                      6, 8, 12, 16};

inline constexpr int kMacroCount = 8;
inline constexpr int kMacroTargets = 4;

enum class Curve : uint8_t {
  Linear,  // even travel
  Exp,     // slow near the default, fast at the end
  Oct      // even travel, with lo / hi in OCTAVES of the base value
};

/** One parameter a macro moves. `lo` and `hi` are the offsets from the
 * recipe's base at the knob's two ends. */
struct MacroTarget {
  ParamId param = kParamCount;  // kParamCount = unused
  float lo = 0.0f, hi = 0.0f;
  Curve curve = Curve::Linear;
};

/** A knob. At `default_value` it adds NOTHING, whatever its curves: the
 * recipe's base is exactly what the sound is until a knob moves. */
struct MacroDef {
  char label[16] = {};
  float default_value = 0.5f;
  int target_count = 0;
  std::array<MacroTarget, kMacroTargets> targets{};
};

struct SynthRecipe {
  char name[48] = {};
  std::array<float, kParamCount> base{};
  std::array<MacroDef, kMacroCount> macros{};
  bool mono = false;
  float trim_db = 0.0f;  // −24…+24, the levelling gain (calibrate.h)
};
static_assert(std::is_trivially_copyable_v<SynthRecipe>);

template <size_t N>
inline void copyText(char (&dst)[N], const char* src) {
  std::strncpy(dst, src, N - 1);
  dst[N - 1] = 0;
}

inline float clampParam(int p, float v) {
  const ParamInfo& info = kParams[(size_t)p];
  if (!(v > info.min)) return info.min;  // NaN lands here too
  return v < info.max ? v : info.max;
}

/** The parameters a recipe gives with its knobs at `macros` — every one
 * inside its range. */
void effectiveParams(const SynthRecipe& recipe,
                     const std::array<float, kMacroCount>& macros,
                     std::array<float, kParamCount>& out);

/** Every parameter at its default, the universal macro labels, no
 * targets. */
SynthRecipe defaultRecipe();

}  // namespace celestrian::dsp::synth
