#include "fx_chain.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string_view>

#include "synth_slot.h"

namespace celestrian::dsp {

namespace {
// Spectrum display range: log-spaced bins between these bounds (capped
// under Nyquist), normalized over the top kSpectrumRangeDb decibels.
constexpr double kSpectrumMinHz = 40.0;
constexpr double kSpectrumMaxHz = 16000.0;
constexpr double kNyquistFraction = 0.45;
constexpr double kSpectrumFloor = 1.0e-9;
constexpr double kSpectrumRangeDb = 60.0;

// ===== THE BUILT-IN PARAMETERS =====
//
// One row per parameter, and the only place one is declared: the key the
// bridge, the save format and the UI schema (ui/js/effect_schema.js)
// name it by, the atomic it lives in, and the range setParam clamps to.
// fillParams publishes a slot's rows in table order. The UI's schema
// mirrors the keys and ranges, and ui/js/tests/effect_contract.test.mjs
// parses these rows to hold it to them: keep a row on one line, its
// range as literals.
template <typename Fx>
struct Param {
  const char* key;
  std::atomic<float> Fx::*value;
  float min, max;
};

// `freq` and `lowcut` are 0…1 dial positions on log scales
// (FxEQ::midFreqHz / lowCutHz); `lowcut` 0 is off.
constexpr Param<FxEQ> kEqParams[] = {
    {"lowcut", &FxEQ::low_cut, 0.0f, 1.0f},
    {"low", &FxEQ::low_db, -12.0f, 12.0f},
    {"mid", &FxEQ::mid_db, -12.0f, 12.0f},
    {"freq", &FxEQ::mid_freq, 0.0f, 1.0f},
    {"high", &FxEQ::high_db, -12.0f, 12.0f},
};

// `character` is a choice (0 Gentle, 1 Punch, 2 Squash); `gain` is an
// output trim on top of the automatic makeup.
constexpr Param<FxCompressor> kCompressorParams[] = {
    {"amount", &FxCompressor::amount, 0.0f, 1.0f},
    {"character", &FxCompressor::character, 0.0f, 2.0f},
    {"gain", &FxCompressor::gain_db, -12.0f, 12.0f},
};

// `sync` 0 is free time; n > 0 is FxEcho::kSyncFractions[n] of Q.
// `pingpong` is a switch (0 / 1).
constexpr Param<FxEcho> kEchoParams[] = {
    {"time", &FxEcho::time_s, 0.05f, 2.0f},
    {"sync", &FxEcho::sync, 0.0f, 8.0f},
    {"feedback", &FxEcho::feedback, 0.0f, 0.9f},
    {"tone", &FxEcho::tone, 0.0f, 1.0f},
    {"pingpong", &FxEcho::ping_pong, 0.0f, 1.0f},
    {"mix", &FxEcho::mix, 0.0f, 1.0f},
};

constexpr Param<FxReverb> kReverbParams[] = {
    {"size", &FxReverb::size, 0.0f, 1.0f},
    {"tone", &FxReverb::tone, 0.0f, 1.0f},
    {"mix", &FxReverb::mix, 0.0f, 1.0f},
};

// `target` is the loudness Finish brings the output to, LUFS.
constexpr Param<FxFinish> kFinishParams[] = {
    {"amount", &FxFinish::amount, 0.0f, 1.0f},
    {"target", &FxFinish::target_lufs, -18.0f, -9.0f},
};

template <typename Fx, std::size_t N>
constexpr float maxOf(const Param<Fx> (&table)[N], std::string_view key) {
  for (const auto& p : table)
    if (key == p.key) return p.max;
  return 0.0f;
}
// A `time` past the echo's delay line would be cut to the line unheard.
static_assert(maxOf(kEchoParams, "time") <= FxEcho::kLineSeconds);
// Every `sync` value names a fraction.
static_assert(maxOf(kEchoParams, "sync") ==
              (float)(FxEcho::kSyncFractions.size() - 1));
static_assert(maxOf(kCompressorParams, "character") ==
              (float)(FxCompressor::kCharacters - 1));

/** Stores `value`, clamped to its row's range, in the parameter `key`
 * names; false when the table has no such key or `value` is no number. */
template <typename Fx, std::size_t N>
bool setFromTable(const Param<Fx> (&table)[N], Fx& fx, const juce::String& key,
                  double value) {
  // jlimit passes a NaN through, and one in a dial poisons the DSP.
  if (!std::isfinite(value)) return false;
  for (const auto& p : table) {
    if (key != p.key) continue;
    (fx.*p.value)
        .store((float)juce::jlimit((double)p.min, (double)p.max, value));
    return true;
  }
  return false;
}

template <typename Fx, std::size_t N>
void fillFromTable(const Param<Fx> (&table)[N], const Fx& fx,
                   juce::DynamicObject& out) {
  for (const auto& p : table) out.setProperty(p.key, (fx.*p.value).load());
}
}  // namespace

bool EqSlot::setParam(const juce::String& key, double value) {
  return setFromTable(kEqParams, eq, key, value);
}

void EqSlot::fillParams(juce::DynamicObject& out) const {
  fillFromTable(kEqParams, eq, out);
}

bool CompressorSlot::setParam(const juce::String& key, double value) {
  // A session saved before the one-dial compressor (keys threshold,
  // ratio, attack, release, makeup):
  //  - threshold → the amount that puts the threshold there;
  //  - ratio → the nearest character (2:1 Gentle, 4:1 Punch, 10:1
  //    Squash, split at the geometric midpoints);
  //  - makeup → the trim that keeps the saved output level: the old
  //    makeup was all the gain there was, so the automatic makeup the
  //    new curve adds is taken back off it. Recomputed whenever any of
  //    the three lands, so the keys' order does not matter. The trim
  //    reaches ±12 dB and is held there: a saved level that needs more
  //    is not kept. The deepest case comes back 4.2 dB louder: a
  //    threshold of −36 dB at 10:1 with no makeup, whose automatic
  //    makeup is 16.2 dB;
  //  - attack and release have no dial any more (dropped).
  if (!std::isfinite(value)) return false;
  const bool legacy = key == "threshold" || key == "ratio" || key == "makeup";
  if (key == "threshold") {
    setFromTable(kCompressorParams, compressor, "amount",
                 -value / FxCompressor::kAmountRangeDb);
  } else if (key == "ratio") {
    const double r = juce::jmax(1.0, value);
    setFromTable(kCompressorParams, compressor, "character",
                 r < std::sqrt(2.0 * 4.0) ? 0.0 : r < std::sqrt(4.0 * 10.0) ? 1.0 : 2.0);
  } else if (key == "makeup") {
    legacy_makeup_db_ = value;
    has_legacy_makeup_ = true;
  }
  if (legacy) {
    if (has_legacy_makeup_) {
      const float threshold =
          -FxCompressor::kAmountRangeDb * compressor.amount.load();
      const float ratio = FxCompressor::ratioOf(
          (int)std::lround(compressor.character.load()));
      setFromTable(kCompressorParams, compressor, "gain",
                   legacy_makeup_db_ -
                       FxCompressor::autoMakeupDb(threshold, ratio));
    }
    return true;
  }
  return setFromTable(kCompressorParams, compressor, key, value);
}

void CompressorSlot::fillParams(juce::DynamicObject& out) const {
  fillFromTable(kCompressorParams, compressor, out);
}

bool EchoSlot::setParam(const juce::String& key, double value) {
  return setFromTable(kEchoParams, echo, key, value);
}

void EchoSlot::fillParams(juce::DynamicObject& out) const {
  fillFromTable(kEchoParams, echo, out);
}

bool ReverbSlot::setParam(const juce::String& key, double value) {
  // A session saved before `tone`: its damping is tone's opposite.
  if (key == "damp") return setParam("tone", 1.0 - value);
  return setFromTable(kReverbParams, reverb, key, value);
}

void ReverbSlot::fillParams(juce::DynamicObject& out) const {
  fillFromTable(kReverbParams, reverb, out);
}

bool FinishSlot::setParam(const juce::String& key, double value) {
  return setFromTable(kFinishParams, finish, key, value);
}

void FinishSlot::fillParams(juce::DynamicObject& out) const {
  fillFromTable(kFinishParams, finish, out);
}

void FinishSlot::fillMeters(juce::DynamicObject& out) const {
  juce::DynamicObject::Ptr meter = new juce::DynamicObject();
  meter->setProperty("lufs", finish.outputLufs());
  meter->setProperty("level", finish.levelDb());
  juce::Array<juce::var> tone;
  for (int b = 0; b < FxFinish::kToneBands; ++b) tone.add(finish.toneDb(b));
  meter->setProperty("tone", tone);
  meter->setProperty("gr", finish.glueReductionDb());
  meter->setProperty("limit", finish.limitReductionDb());
  meter->setProperty("latency", latencySamples());
  out.setProperty("meter", juce::var(meter.get()));
}

// ===== Chain =====

std::unique_ptr<FxChain> FxChain::makeDefault() {
  std::vector<std::shared_ptr<FxSlot>> slots;
  slots.reserve(kBuiltInTypes.size());
  for (const char* type : kBuiltInTypes) slots.push_back(makeBuiltIn(type));
  return makeFromSlots(std::move(slots));
}

std::unique_ptr<FxChain> FxChain::makeFromSlots(
    std::vector<std::shared_ptr<FxSlot>> slots) {
  // Every chain is built here, so this is where the chain-head rule
  // holds: a slot upstream of an instrument would process silence and
  // be overwritten.
  std::stable_partition(slots.begin(), slots.end(),
                        [](const auto& s) { return s->isInstrument(); });
  return std::unique_ptr<FxChain>(new FxChain(std::move(slots)));
}

std::shared_ptr<FxSlot> FxChain::makeBuiltIn(const juce::String& type_id) {
  if (type_id == "eq") return std::make_shared<EqSlot>();
  if (type_id == "compressor") return std::make_shared<CompressorSlot>();
  if (type_id == "echo") return std::make_shared<EchoSlot>();
  if (type_id == "reverb") return std::make_shared<ReverbSlot>();
  if (type_id == "finish") return std::make_shared<FinishSlot>();
  if (type_id == "synth") return std::make_shared<SynthSlot>();
  return nullptr;
}

FxSlot* FxChain::findSlot(const juce::String& slot_uuid) const {
  for (const auto& slot : slots_)
    if (slot->slotUuid() == slot_uuid) return slot.get();
  return nullptr;
}

int FxChain::indexOfSlot(const juce::String& slot_uuid) const {
  for (size_t i = 0; i < slots_.size(); ++i)
    if (slots_[i]->slotUuid() == slot_uuid) return (int)i;
  return -1;
}

FxChain::FxChain(std::vector<std::shared_ptr<FxSlot>> slots)
    : slots_(std::move(slots)) {
  for (const auto& slot : slots_) {
    if ((finish_ = dynamic_cast<FinishSlot*>(slot.get())) != nullptr) break;
  }
  // Before publication: the audio thread reads the scratch's size and
  // data, so both are final by the time a chain can be run. Sized for
  // the block ceiling; a larger block skips the slots that need it
  // (run, fail-silent).
  if (std::any_of(slots_.begin(), slots_.end(),
                  [](const auto& s) { return s->mayWantStereo(); })) {
    promotion_scratch_.assign((size_t)kMaxBlockSamples, 0.0f);
  }
}

void FxChain::prepare(double sample_rate) {
  for (const auto& slot : slots_) slot->prepare(sample_rate);
}

void FxChain::followRate(double sample_rate) {
  for (const auto& slot : slots_) slot->followRate(sample_rate);
}

bool FxChain::run(float* l, float* r, int sample_count, bool stereo_in,
                  const juce::MidiBuffer* live_midi, const BlockClock& clock) {
  bool stereo = stereo_in;
  bool internal_right = false;  // r is the chain's own scratch
  float* right = stereo ? r : nullptr;
  bool checked = false;
  for (const auto& slot : slots_) {
    if (!slot->enabled.load()) continue;
    if (!checked) {
      // What the rack takes in is audio (silenceFaults).
      silenceFaults(l, sample_count);
      silenceFaults(right, sample_count);
      checked = true;
    }
    slot->setClock(clock);
    if (!stereo && slot->wantsStereo()) {
      // Q-V1 promotion at the first enabled VST3 slot: duplicate the
      // mono signal into the right channel and go stereo from here.
      if (r != nullptr) {
        right = r;
      } else if ((int)promotion_scratch_.size() >= sample_count) {
        right = promotion_scratch_.data();
        internal_right = true;
      } else {
        continue;  // no usable right buffer: skip the slot, fail silent
      }
      juce::FloatVectorOperations::copy(right, l, sample_count);
      stereo = true;
    }
    if (stereo) {
      if (live_midi != nullptr)
        slot->processStereoMidi(l, right, sample_count, *live_midi);
      else
        slot->processStereo(l, right, sample_count);
    } else {
      slot->process(l, sample_count);
    }
  }
  if (internal_right) {
    // Mono caller: fold the promoted pair back down, equal halves.
    juce::FloatVectorOperations::multiply(l, 0.5f, sample_count);
    juce::FloatVectorOperations::addWithMultiply(l, right, 0.5f,
                                                 sample_count);
    return false;
  }
  return stereo;
}

bool FxChain::hasEnabledInstrument() const {
  for (const auto& slot : slots_)
    if (slot->enabled.load() && slot->isInstrument()) return true;
  return false;
}

bool FxChain::hasSelfGeneratingInstrument() const {
  for (const auto& slot : slots_)
    if (slot->enabled.load() && slot->isInstrument() &&
        slot->isSelfGenerating())
      return true;
  return false;
}

bool FxChain::hasInstrumentSlot() const {
  return firstInstrumentSlot() != nullptr;
}

FxSlot* FxChain::firstInstrumentSlot() const {
  for (const auto& slot : slots_)
    if (slot->isInstrument()) return slot.get();
  return nullptr;
}

bool FxChain::anyEnabled() const {
  for (const auto& slot : slots_)
    if (slot->enabled.load()) return true;
  return false;
}

int FxChain::enabledCount() const {
  int count = 0;
  for (const auto& slot : slots_)
    if (slot->enabled.load()) ++count;
  return count;
}

juce::var FxChain::getMetadata(bool include_persistent_state) const {
  juce::Array<juce::var> chain;
  for (const auto& slot : slots_) {
    juce::DynamicObject::Ptr o = new juce::DynamicObject();
    o->setProperty("slot", slot->slotUuid());
    o->setProperty("type", slot->typeId());
    o->setProperty("enabled", slot->enabled.load());
    slot->fillParams(*o);
    if (include_persistent_state)
      slot->fillPersistentExtras(*o);
    else
      slot->fillMeters(*o);
    chain.add(juce::var(o.get()));
  }
  return juce::var(chain);
}

float FxChain::compressorGainReductionDb() const {
  for (const auto& slot : slots_) {
    if (auto* comp = dynamic_cast<const CompressorSlot*>(slot.get()))
      return comp->compressor.currentGainReductionDb();
  }
  return 0.0f;
}

int FxChain::totalLatencySamples() const {
  int total = 0;
  for (const auto& slot : slots_)
    if (slot->enabled.load()) total += slot->latencySamples();
  return total;
}

// ===== Scope =====

void FxScope::prepare(double sample_rate) {
  prepared_sample_rate_ = sample_rate;
  if (!ring_.empty()) return;  // sized once: the audio thread writes it
  ring_ = std::vector<std::atomic<float>>((size_t)kScopeSize);
  write_.store(0);
}

void FxScope::followRate(double sample_rate) {
  if (!ring_.empty()) prepared_sample_rate_ = sample_rate;
}

void FxScope::capture(const float* left, const float* right,
                      int sample_count) {
  // Copy + peak only — analysis happens on the message thread at poll
  // time (metadataVar). GATED on a panel watching: no watcher, no copy.
  if (!scope_on_.load() || ring_.empty()) return;
  float peak = 0.0f;
  int w = write_.load();
  for (int i = 0; i < sample_count; ++i) {
    const float sample =
        soundOrSilence(right ? 0.5f * (left[i] + right[i]) : left[i]);
    ring_[(size_t)w].store(sample, std::memory_order_relaxed);
    w = (w + 1) & (kScopeSize - 1);
    const float a = std::abs(sample);
    if (a > peak) peak = a;
  }
  write_.store(w);
  in_peak_.store(peak);
}

juce::var FxScope::metadataVar(float gr) const {
  // Published only while a panel WATCHES (setEffectScope): closed
  // panels pay nothing, and an open panel gets live data even before
  // any slot is enabled (line up the threshold first, then commit).
  if (!scope_on_.load() || ring_.empty() || prepared_sample_rate_ <= 0)
    return juce::var();
  juce::Array<juce::var> spectrum;
  const double sr = prepared_sample_rate_;
  const double low_hz = kSpectrumMinHz;
  const double high_hz = juce::jmin(kSpectrumMaxHz, sr * kNyquistFraction);
  for (int b = 0; b < kSpectrumBins; ++b) {
    const double f =
        low_hz * std::pow(high_hz / low_hz, (double)b / (kSpectrumBins - 1));
    // Goertzel over the ring. Ring order doesn't matter for the
    // magnitude of quasi-steady content; the seam only smears
    // transients — fine for a visualization.
    const double w = 2.0 * juce::MathConstants<double>::pi * f / sr;
    const double coeff = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < kScopeSize; ++i) {
      const double s0 =
          (double)ring_[(size_t)i].load(std::memory_order_relaxed) +
          coeff * s1 - s2;
      s2 = s1;
      s1 = s0;
    }
    // The power is a difference of near-equal numbers at a quiet bin, and
    // rounding can leave it just below zero.
    const double power = std::max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2);
    const double magnitude = std::sqrt(power) / (kScopeSize / 2.0);
    const double db = 20.0 * std::log10(magnitude + kSpectrumFloor);
    spectrum.add(
        juce::jlimit(0.0, 1.0, (db + kSpectrumRangeDb) / kSpectrumRangeDb));
  }
  juce::DynamicObject::Ptr scope = new juce::DynamicObject();
  scope->setProperty("spectrum", spectrum);
  scope->setProperty("peak", in_peak_.load());
  scope->setProperty("gr", gr);
  return juce::var(scope.get());
}

}  // namespace celestrian::dsp
