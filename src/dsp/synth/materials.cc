#include "materials.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

#include "synth_math.h"

namespace celestrian::dsp::synth {

namespace {
constexpr const char* kNames[kMaterialCount] = {
    "Dusty Rhodes", "Rubber Bass", "Analog Keys", "Tape Pad",
    "Wood Pluck",   "Smoke Brass", "Glass Bell",  "Lo-Fi Lead"};

/** calibratedTrimDb of each, kept as numbers so a load costs nothing;
 * the "materials are level" test holds them to it. */
constexpr float kTrims[kMaterialCount] = {-7.02f, -0.61f, -4.03f, -6.13f,
                                          -2.54f, -4.53f, -6.50f, -1.37f};

enum { kFmMode = 1, kLp24 = 0, kLp12 = 1, kVinyl = 0, kPink = 1, kChiff = 2 };
enum { kSine = 0, kTri = 1, kRandom = 2, kRamp = 3 };
enum { kToFilter = 0, kToPan = 1, kToTremolo = 2, kToPitch = 3, kToPw = 4 };
enum { kQ1 = 1, kQ2 = 2, kQ4 = 4, kQ6 = 5, kQ8 = 6 };

void setMacro(SynthRecipe& r, int index, const char* label, float def,
              std::initializer_list<MacroTarget> targets) {
  MacroDef& m = r.macros[(size_t)index];
  m = {};
  copyText(m.label, label);
  m.default_value = def;
  m.target_count = std::min((int)targets.size(), kMacroTargets);
  std::copy_n(targets.begin(), m.target_count, m.targets.begin());
}

using Values = std::initializer_list<std::pair<ParamId, float>>;
constexpr Curve Oct = Curve::Oct, Exp = Curve::Exp;

SynthRecipe make(int index, bool mono, Values values,
                 std::initializer_list<MacroTarget> character) {
  SynthRecipe r = defaultRecipe();
  copyText(r.name, kNames[index]);
  r.mono = mono;
  r.trim_db = kTrims[index];
  for (const auto& [param, value] : values)
    r.base[param] = clampParam(param, value);
  setUniversalMacros(r);
  // Never the FM ratio: between its whole numbers it is out of tune.
  setMacro(r, 6, "char", 0.5f, character);
  return r;
}
}  // namespace

const char* materialName(int index) {
  return kNames[std::clamp(index, 0, kMaterialCount - 1)];
}

void setUniversalMacros(SynthRecipe& r) {
  setMacro(r, 0, "tone", 0.5f,
           {{kFilterCutoff, -2.4f, 2.4f, Oct}, {kLofiBandwidth, -0.2f, 0.25f}});
  setMacro(r, 1, "snap", 0.5f,
           {{kAmpAttack, 6.5f, -1.5f, Oct},
            {kModAttack, 5.0f, -1.0f, Oct},
            {kModToCutoff, -0.6f, 2.2f},
            {kModDecay, 0.8f, -1.3f, Oct}});
  setMacro(r, 2, "tail", 0.5f,
           {{kAmpDecay, -2.6f, 1.6f, Oct},
            {kAmpSustain, -0.45f, 0.4f},
            {kAmpRelease, -2.5f, 3.2f, Oct}});
  setMacro(r, 3, "weight", 0.5f,
           {{kSubLevel, -0.4f, 0.55f},
            {kHpf, 2.4f, -2.0f, Oct},
            {kPreFilterDrive, 0.0f, 0.15f}});
  setMacro(r, 4, "grit", 0.3f,
           {{kTapeDrive, -0.3f, 0.7f},
            {kPreFilterDrive, -0.1f, 0.45f},
            {kLofiCrush, 0.0f, 0.55f, Exp},
            {kLofiBandwidth, 0.05f, -0.25f}});
  setMacro(r, 5, "alive", 0.4f,
           {{kTapeWow, -0.3f, 0.65f},
            {kPitchDrift, -8.0f, 14.0f},
            {kVoiceSlop, -0.3f, 0.6f},
            {kStereoSpread, -0.4f, 0.5f}});
  setMacro(r, 7, "motion", 0.3f, {{kLfoDepth, -1.0f, 0.75f}});
}

SynthRecipe material(int index) {
  switch (std::clamp(index, 0, kMaterialCount - 1)) {
    case 0:  // a tine over a round body; digs in with velocity
      return make(0, false, {{kOscAShape, 0.3f},      {kSubLevel, 0.05f},
                             {kOscBMode, kFmMode},    {kOscBMix, 0.62f},
                             {kOscBDetune, 2.0f},     {kFmRatio, 7.0f},
                             {kFmDepth, 0.2f},        {kFmDecay, 600.0f},
                             {kTextureMode, kChiff},  {kTextureLevel, 0.10f},
                             {kFilterMode, kLp12},    {kFilterCutoff, 2300.0f},
                             {kFilterRes, 0.08f},     {kFilterKeytrack, 0.5f},
                             {kHpf, 75.0f},           {kPreFilterDrive, 0.28f},
                             {kAmpAttack, 2.0f},      {kAmpDecay, 3600.0f},
                             {kAmpSustain, 0.0f},     {kAmpRelease, 260.0f},
                             {kVelToAmp, 0.85f},      {kVelToCutoff, 0.45f},
                             {kVelToFm, 0.9f},        {kVoiceSlop, 0.2f},
                             {kPitchDrift, 2.5f},     {kStereoSpread, 0.35f},
                             {kLfoSync, kQ4},         {kLfoWave, kSine},
                             {kLfoTarget, kToPan},    {kLfoDepth, 0.22f},
                             {kTapeWow, 0.12f},       {kTapeDrive, 0.28f},
                             {kLofiBandwidth, 0.72f}, {kChorusMix, 0.12f}},
                  {{kFmDepth, -0.16f, 0.26f},
                   {kFmDecay, -1.2f, 1.0f, Oct},
                   {kPreFilterDrive, -0.2f, 0.45f},
                   {kOscBMix, 0.1f, -0.15f}});
    case 1:  // a knock at the front, a round low body, out of the way
      return make(1, true, {{kOscAShape, 0.62f},   {kSubLevel, 0.6f},
                            {kSubShape, 0.2f},     {kOscBMix, 0.25f},
                            {kOscBShape, 0.9f},    {kOscBDetune, 5.0f},
                            {kFilterMode, kLp24},  {kFilterCutoff, 380.0f},
                            {kFilterRes, 0.28f},   {kFilterKeytrack, 0.55f},
                            {kHpf, 26.0f},         {kPreFilterDrive, 0.4f},
                            {kAmpAttack, 2.0f},    {kAmpDecay, 700.0f},
                            {kAmpSustain, 0.65f},  {kAmpRelease, 90.0f},
                            {kModDecay, 190.0f},   {kModToCutoff, 2.2f},
                            {kModToPitch, 1.2f},   {kVelToAmp, 0.5f},
                            {kVelToCutoff, 0.45f}, {kVoiceSlop, 0.05f},
                            {kPitchDrift, 2.0f},   {kStereoSpread, 0.0f},
                            {kGlide, 70.0f},       {kLfoSync, kQ8},
                            {kLfoWave, kRamp},     {kLfoTarget, kToFilter},
                            {kLfoDepth, 0.0f},     {kTapeWow, 0.03f},
                            {kTapeDrive, 0.3f},    {kLofiBandwidth, 0.7f}},
                  {{kOscAShape, -0.5f, 0.3f},
                   {kFilterRes, -0.2f, 0.35f},
                   {kFilterCutoff, -0.7f, 1.3f, Oct},
                   {kOscBMix, -0.2f, 0.35f}});
    case 2:  // the polysynth chord: saw and triangle, a slow chorus
      return make(2, false, {{kOscAShape, 0.62f},      {kSubLevel, 0.22f},
                             {kOscBMix, 0.45f},        {kOscBShape, 0.5f},
                             {kOscBDetune, 7.0f},      {kFilterMode, kLp24},
                             {kFilterCutoff, 1150.0f}, {kFilterRes, 0.16f},
                             {kFilterKeytrack, 0.45f}, {kHpf, 95.0f},
                             {kPreFilterDrive, 0.12f}, {kAmpAttack, 4.0f},
                             {kAmpDecay, 900.0f},      {kAmpSustain, 0.6f},
                             {kAmpRelease, 320.0f},    {kModDecay, 480.0f},
                             {kModSustain, 0.25f},     {kModToCutoff, 1.5f},
                             {kVelToCutoff, 0.6f},     {kVoiceSlop, 0.35f},
                             {kPitchDrift, 5.0f},      {kStereoSpread, 0.5f},
                             {kLfoSync, 0.0f},         {kLfoRate, 4.6f},
                             {kLfoTarget, kToPitch},   {kLfoDepth, 0.05f},
                             {kTapeWow, 0.1f},         {kTapeDrive, 0.18f},
                             {kLofiBandwidth, 0.85f},  {kChorusMix, 0.45f},
                             {kChorusRate, 0.55f}},
                  {{kOscAShape, -0.35f, 0.25f},
                   {kChorusMix, -0.35f, 0.45f},
                   {kOscBDetune, -5.0f, 10.0f},
                   {kFilterCutoff, -0.5f, 0.5f, Oct}});
    case 3:  // hollow, slow, worn; a fifth waits inside the knob
      return make(3, false, {{kOscAShape, 0.95f},     {kOscAPw, 0.38f},
                             {kOscBMix, 0.4f},        {kOscBShape, 0.3f},
                             {kOscBSemi, 7.0f},       {kOscBDetune, -8.0f},
                             {kTextureMode, kPink},   {kTextureLevel, 0.05f},
                             {kFilterMode, kLp12},    {kFilterCutoff, 780.0f},
                             {kFilterRes, 0.12f},     {kFilterKeytrack, 0.35f},
                             {kHpf, 140.0f},          {kAmpAttack, 420.0f},
                             {kAmpDecay, 1800.0f},    {kAmpSustain, 0.85f},
                             {kAmpRelease, 1500.0f},  {kModAttack, 900.0f},
                             {kModDecay, 2500.0f},    {kModSustain, 0.6f},
                             {kModRelease, 1500.0f},  {kModToCutoff, 0.9f},
                             {kVelToAmp, 0.4f},       {kVelToCutoff, 0.35f},
                             {kVoiceSlop, 0.45f},     {kPitchDrift, 8.0f},
                             {kStereoSpread, 0.7f},   {kLfoSync, kQ1},
                             {kLfoTarget, kToFilter}, {kLfoDepth, 0.15f},
                             {kTapeWow, 0.38f},       {kTapeDrive, 0.3f},
                             {kLofiBandwidth, 0.6f},  {kChorusMix, 0.4f},
                             {kChorusRate, 0.35f}},
                  {{kOscBMix, -0.35f, 0.3f},
                   {kOscAShape, -0.55f, 0.0f},
                   {kTextureLevel, -0.03f, 0.12f}});
    case 4:  // struck wood: the arp's best friend
      return make(4, false, {{kOscAShape, 0.3f},       {kSubLevel, 0.1f},
                             {kOscBMode, kFmMode},     {kOscBMix, 0.7f},
                             {kFmRatio, 3.0f},         {kFmDepth, 0.24f},
                             {kFmDecay, 70.0f},        {kTextureMode, kChiff},
                             {kTextureLevel, 0.22f},   {kFilterMode, kLp12},
                             {kFilterCutoff, 1500.0f}, {kFilterRes, 0.3f},
                             {kFilterKeytrack, 0.6f},  {kHpf, 85.0f},
                             {kPreFilterDrive, 0.15f}, {kAmpAttack, 1.0f},
                             {kAmpDecay, 520.0f},      {kAmpSustain, 0.0f},
                             {kAmpRelease, 200.0f},    {kModDecay, 130.0f},
                             {kModToCutoff, 1.3f},     {kVelToAmp, 0.8f},
                             {kVelToCutoff, 0.6f},     {kVelToFm, 0.8f},
                             {kVoiceSlop, 0.2f},       {kStereoSpread, 0.5f},
                             {kLfoSync, kQ4},          {kLfoWave, kTri},
                             {kLfoTarget, kToFilter},  {kLfoDepth, 0.1f},
                             {kTapeWow, 0.08f},        {kTapeDrive, 0.2f},
                             {kLofiBandwidth, 0.78f}},
                  {{kOscAShape, -0.3f, 0.4f},
                   {kFmDepth, -0.18f, 0.28f},
                   {kFmDecay, -1.0f, 1.6f, Oct},
                   {kTextureLevel, 0.1f, -0.15f}});
    case 5:  // a section behind frosted glass, opening slowly
      return make(5, false, {{kOscAShape, 0.66f},      {kSubLevel, 0.12f},
                             {kOscBMix, 0.5f},         {kOscBShape, 0.66f},
                             {kOscBDetune, 13.0f},     {kTextureMode, kChiff},
                             {kTextureLevel, 0.06f},   {kFilterMode, kLp24},
                             {kFilterCutoff, 520.0f},  {kFilterRes, 0.12f},
                             {kFilterKeytrack, 0.5f},  {kHpf, 90.0f},
                             {kPreFilterDrive, 0.35f}, {kAmpAttack, 55.0f},
                             {kAmpDecay, 1200.0f},     {kAmpSustain, 0.8f},
                             {kAmpRelease, 340.0f},    {kModAttack, 160.0f},
                             {kModDecay, 1100.0f},     {kModSustain, 0.55f},
                             {kModRelease, 400.0f},    {kModToCutoff, 2.1f},
                             {kVelToAmp, 0.6f},        {kVelToCutoff, 0.6f},
                             {kVoiceSlop, 0.4f},       {kPitchDrift, 6.0f},
                             {kStereoSpread, 0.45f},   {kLfoSync, kQ2},
                             {kLfoTarget, kToFilter},  {kLfoDepth, 0.08f},
                             {kTapeWow, 0.18f},        {kTapeDrive, 0.4f},
                             {kLofiBandwidth, 0.7f},   {kChorusMix, 0.15f}},
                  {{kPreFilterDrive, -0.3f, 0.45f},
                   {kFilterRes, -0.1f, 0.25f},
                   {kOscBDetune, -8.0f, 12.0f},
                   {kFilterCutoff, -0.5f, 0.8f, Oct}});
    case 6:  // a vibraphone in the next room, on an old record
      return make(6, false, {{kOscAShape, 0.0f},       {kOscBMode, kFmMode},
                             {kOscBMix, 0.7f},         {kOscBDetune, 3.0f},
                             {kFmRatio, 4.0f},         {kFmDepth, 0.14f},
                             {kFmDecay, 900.0f},       {kTextureMode, kVinyl},
                             {kTextureLevel, 0.05f},   {kFilterMode, kLp12},
                             {kFilterCutoff, 3200.0f}, {kFilterRes, 0.05f},
                             {kFilterKeytrack, 0.4f},  {kHpf, 130.0f},
                             {kPreFilterDrive, 0.05f}, {kAmpAttack, 2.0f},
                             {kAmpDecay, 2800.0f},     {kAmpSustain, 0.0f},
                             {kAmpRelease, 900.0f},    {kVelToAmp, 0.8f},
                             {kVelToCutoff, 0.35f},    {kVelToFm, 0.8f},
                             {kVoiceSlop, 0.15f},      {kPitchDrift, 4.0f},
                             {kStereoSpread, 0.6f},    {kLfoSync, kQ6},
                             {kLfoTarget, kToPan},     {kLfoDepth, 0.25f},
                             {kTapeWow, 0.25f},        {kTapeDrive, 0.15f},
                             {kLofiBandwidth, 0.7f},   {kChorusMix, 0.2f}},
                  {{kFmDepth, -0.12f, 0.26f},
                   {kFmDecay, -1.2f, 1.0f, Oct},
                   {kTapeWow, -0.1f, 0.25f}});
    default:  // one voice, sung through a cheap speaker
      return make(7, true, {{kOscAShape, 0.78f},      {kOscAPw, 0.42f},
                            {kOscBMix, 0.3f},         {kOscBShape, 0.35f},
                            {kOscBDetune, -6.0f},     {kTextureMode, kPink},
                            {kTextureLevel, 0.03f},   {kFilterMode, kLp24},
                            {kFilterCutoff, 1300.0f}, {kFilterRes, 0.3f},
                            {kFilterKeytrack, 0.7f},  {kHpf, 120.0f},
                            {kPreFilterDrive, 0.35f}, {kAmpAttack, 14.0f},
                            {kAmpDecay, 700.0f},      {kAmpSustain, 0.75f},
                            {kAmpRelease, 220.0f},    {kModAttack, 20.0f},
                            {kModDecay, 420.0f},      {kModSustain, 0.4f},
                            {kModToCutoff, 1.1f},     {kVelToAmp, 0.5f},
                            {kVelToCutoff, 0.4f},     {kPitchDrift, 5.0f},
                            {kStereoSpread, 0.0f},    {kGlide, 90.0f},
                            {kLfoSync, 0.0f},         {kLfoRate, 5.1f},
                            {kLfoTarget, kToPitch},   {kLfoDepth, 0.12f},
                            {kTapeWow, 0.22f},        {kTapeDrive, 0.38f},
                            {kLofiBandwidth, 0.55f},  {kLofiCrush, 0.12f},
                            {kChorusMix, 0.1f},       {kWheelToVibrato, 0.7f},
                            {kTouchToLfo, 0.5f}},
                  {{kOscAShape, -0.5f, 0.2f},
                   {kFilterRes, -0.15f, 0.3f},
                   {kLofiCrush, -0.1f, 0.3f},
                   {kPreFilterDrive, -0.25f, 0.4f}});
  }
}

SynthRecipe mutateRecipe(const SynthRecipe& recipe, uint64_t seed,
                         float amount) {
  // Timbre only. Resonance has its own ceiling, well short of singing.
  static constexpr std::pair<ParamId, float> kSafe[] = {
      {kOscAShape, 1.0f},      {kOscAPw, 0.9f},          {kOscBMix, 1.0f},
      {kOscBShape, 1.0f},      {kOscBDetune, 35.0f},     {kFmDepth, 0.8f},
      {kFmDecay, 4000.0f},     {kFilterCutoff, 9000.0f}, {kFilterRes, 0.65f},
      {kModDecay, 4000.0f},    {kModToCutoff, 4.0f},     {kAmpDecay, 4000.0f},
      {kAmpRelease, 3000.0f},  {kSubLevel, 1.0f},        {kTapeDrive, 0.9f},
      {kPreFilterDrive, 0.9f}, {kChorusMix, 1.0f},       {kTextureLevel, 0.5f},
      {kLofiBandwidth, 1.0f},  {kTapeWow, 0.8f}};
  SynthRecipe out = recipe;
  for (const auto& [param, ceiling] : kSafe) {
    const ParamInfo& info = kParams[param];
    const uint64_t h = mix64(seed * 1315423911ull + param);
    const float turn = (float)(h >> 40) / 8388608.0f - 1.0f;  // −1 … 1
    float v = recipe.base[param];
    if (info.unit == Unit::Log)
      v *= std::exp2(turn * amount * std::log2(info.max / info.min));
    else
      v += turn * amount * (info.max - info.min);
    // A recipe already past the ceiling is not pulled down to it.
    out.base[param] =
        clampParam(param, std::min(v, std::max(ceiling, recipe.base[param])));
  }
  return out;
}

}  // namespace celestrian::dsp::synth
