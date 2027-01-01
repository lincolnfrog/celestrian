#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "effects.h"
#include "finish.h"
#include "synth/clock_context.h"

namespace celestrian {

/** THE BLOCK CEILING (performance.md §1): the largest block the graph
 * renders without touching the heap. Every per-block scratch — a clip's
 * pair, a stack's mix and accumulator, a chain's promotion buffer, a
 * hosted plugin's prepare — is sized for it up front, on the message
 * thread; device blocks do not exceed it. */
inline constexpr int kMaxBlockSamples = 8192;

}  // namespace celestrian

namespace celestrian::dsp {

/**
 * The per-node effect chain (docs/vst3.md §3): an ordered vector of
 * SLOTS. A slot wraps one of the four built-in effects (effects.h) or a
 * hosted plugin (vst3_slot.h) as a peer.
 *
 * PUBLICATION (performance.md §1): a node reaches its chain through ONE
 * atomic pointer. The MESSAGE thread builds a successor that shares the
 * untouched slot objects (shared_ptr — their DSP state survives a
 * reorder and dies with the last chain holding them), publishes it with
 * one exchange (AudioNode::exchangeFxChain) and retires the predecessor
 * through the engine reclaimer. The audio thread loads the pointer and
 * only READS the slot vector; parameter and enable changes are
 * slot-internal atomics, so a dial drag never republishes.
 *
 * A slot is addressed by its stable, persisted SLOT UUID — never by
 * index or type.
 */

/** One slot: a stable identity + enable flag around a processor.
 * `enabled` is a public atomic to match the effects.h house style.
 * Slots live in shared_ptrs (chains share them); a holder outside the
 * chains takes its own share through weak_from_this. */
class FxSlot : public std::enable_shared_from_this<FxSlot> {
 public:
  FxSlot() : slot_uuid_(juce::Uuid().toString()) {}
  virtual ~FxSlot() = default;

  const juce::String& slotUuid() const { return slot_uuid_; }
  /** Restore a persisted uuid on load (message thread, pre-publish). */
  void setSlotUuid(const juce::String& uuid) { slot_uuid_ = uuid; }

  /** The type id the save format and UI schema key on ("eq",
   * "compressor", "echo", "reverb", "vst3"). */
  virtual const char* typeId() const = 0;

  /** Message thread, before the first enable: the slot's FIRST prepare
   * allocates what process reads, at `sample_rate`. A slot that has
   * been prepared is left alone whatever rate is asked, so the call is
   * safe on a published chain — the audio thread never sees a prepared
   * slot's buffers move. A change of rate is followRate's. */
  void prepare(double sample_rate) {
    if (prepared_sample_rate_ > 0.0) return;
    prepared_sample_rate_ = sample_rate;
    doPrepare(sample_rate);
  }

  /** Message thread, and ONLY while no callback can run the slot (the
   * device is starting, or the slot's node is not in the graph): a slot
   * prepared at another rate re-prepares at this one, reallocating its
   * buffers. A slot never prepared stays so — its first enable
   * prepares it. */
  void followRate(double sample_rate) {
    if (prepared_sample_rate_ <= 0.0 || prepared_sample_rate_ == sample_rate)
      return;
    prepared_sample_rate_ = sample_rate;
    doPrepare(sample_rate);
  }

  // Audio thread: in-place, allocation-free.
  virtual void process(float* x, int sample_count) = 0;
  virtual void processStereo(float* l, float* r, int sample_count) = 0;
  /** Stereo pass WITH live MIDI (docs/vst3.md §8). Built-ins ignore the
   * events; VST3 slots feed them to processBlock. Only ever called on
   * the stereo path — instruments wantsStereo(), so the chain promotes
   * before any MIDI consumer runs. */
  virtual void processStereoMidi(float* l, float* r, int sample_count,
                                 const juce::MidiBuffer& midi) {
    juce::ignoreUnused(midi);
    processStereo(l, r, sample_count);
  }

  /** Message thread. False for an unknown key; the value is clamped to
   * the parameter's range (a built-in's is its row in fx_chain.cc). */
  virtual bool setParam(const juce::String& key, double value) = 0;

  /** Adds this slot's parameter properties to `out` (metadata/save). */
  virtual void fillParams(juce::DynamicObject& out) const = 0;

  /** Adds SAVE-ONLY properties (a VST3 slot's base64 state blob —
   * docs/vst3.md §6). Not part of the 20 Hz metadata poll. */
  virtual void fillPersistentExtras(juce::DynamicObject& out) const {
    juce::ignoreUnused(out);
  }

  /** Message thread, before the record's parameters are replayed: takes
   * back what fillPersistentExtras wrote. */
  virtual void restorePersistentExtras(const juce::DynamicObject& in) {
    juce::ignoreUnused(in);
  }

  /** Adds LIVE READOUTS to the slot's published entry (the 20 Hz poll
   * only — never the save format): Finish's `meter`. */
  virtual void fillMeters(juce::DynamicObject& out) const {
    juce::ignoreUnused(out);
  }

  /** Audio thread, before each process call: the loop's length (Q) in
   * samples at the device rate, 0 while there is none. A slot that
   * locks to the loop (the echo's sync) keeps it. */
  virtual void setQuantum(int64_t samples) { juce::ignoreUnused(samples); }
  /** The same moment's whole clock, for a slot that keeps to the grid
   * and not only to its length (the synth's arp). */
  virtual void setClock(const BlockClock& clock) { setQuantum(clock.quantum); }

  /** Reported processing latency (docs/vst3.md §3.4). Echo, EQ,
   * compressor and reverb are 0; Finish reports its lookahead; VST3
   * slots forward the plugin's report. */
  virtual int latencySamples() const { return 0; }

  /** True for slots that want a stereo pass (VST3, Q-V1; the reverb,
   * whose tail is wide; the echo while ping-pong is on): the chain
   * PROMOTES a mono signal to stereo at the first enabled such slot.
   * Audio-thread safe; it may follow a parameter. */
  virtual bool wantsStereo() const { return false; }
  /** True for a slot that can EVER want stereo — what sizes the chain's
   * promotion scratch when the chain is built. */
  virtual bool mayWantStereo() const { return wantsStereo(); }

  /** True for instrument slots (VST3 synths): they GENERATE the signal
   * (processBlock overwrites the buffer) and consume live MIDI, so the
   * chain keeps them at its head (FxChain::makeFromSlots). */
  virtual bool isInstrument() const { return false; }

  /** Audio thread: an instrument that will go on sounding with no more
   * MIDI — a latched arp, a held chord. Its clip keeps rendering past
   * the release tail for as long. A hosted plugin cannot say. */
  virtual bool isSelfGenerating() const { return false; }

  /** Message thread: the slot is being switched on, or put back on a
   * chain. It heard nothing while it was away. */
  virtual void switchedOn() {}

  std::atomic<bool> enabled{false};

 private:
  virtual void doPrepare(double sample_rate) = 0;

  juce::String slot_uuid_;
  double prepared_sample_rate_ = 0.0;
};

/** The four built-in slots: identity and parameter shells around the
 * effects.h DSP classes. */
class EqSlot : public FxSlot {
 public:
  FxEQ eq;
  const char* typeId() const override { return "eq"; }
  void process(float* x, int n) override { eq.process(x, n); }
  void processStereo(float* l, float* r, int n) override {
    eq.processStereo(l, r, n);
  }
  bool setParam(const juce::String& key, double value) override;
  void fillParams(juce::DynamicObject& out) const override;

 private:
  void doPrepare(double sample_rate) override { eq.prepare(sample_rate); }
};

class CompressorSlot : public FxSlot {
 public:
  FxCompressor compressor;
  const char* typeId() const override { return "compressor"; }
  void process(float* x, int n) override { compressor.process(x, n); }
  void processStereo(float* l, float* r, int n) override {
    compressor.processStereo(l, r, n);
  }
  bool setParam(const juce::String& key, double value) override;
  void fillParams(juce::DynamicObject& out) const override;

 private:
  void doPrepare(double sample_rate) override {
    compressor.prepare(sample_rate);
  }
  // A legacy session's makeup (setParam), kept so the trim can be
  // recomputed as its threshold and ratio land in any order.
  double legacy_makeup_db_ = 0.0;
  bool has_legacy_makeup_ = false;
};

class EchoSlot : public FxSlot {
 public:
  FxEcho echo;
  const char* typeId() const override { return "echo"; }
  void setQuantum(int64_t samples) override { echo.setQuantum(samples); }
  /** Ping-pong needs two sides: a mono pass promotes here while it is
   * on, and stays stereo after it is switched off until what it bounced
   * has rung out (FxEcho::sidesDiffer). */
  bool wantsStereo() const override { return echo.sidesDiffer(); }
  bool mayWantStereo() const override { return true; }
  void process(float* x, int n) override { echo.process(x, n); }
  void processStereo(float* l, float* r, int n) override {
    echo.processStereo(l, r, n);
  }
  bool setParam(const juce::String& key, double value) override;
  void fillParams(juce::DynamicObject& out) const override;

 private:
  void doPrepare(double sample_rate) override { echo.prepare(sample_rate); }
};

class ReverbSlot : public FxSlot {
 public:
  FxReverb reverb;
  const char* typeId() const override { return "reverb"; }
  /** The tail is wide: a mono pass promotes here. */
  bool wantsStereo() const override { return true; }
  void process(float* x, int n) override { reverb.process(x, n); }
  void processStereo(float* l, float* r, int n) override {
    reverb.processStereo(l, r, n);
  }
  bool setParam(const juce::String& key, double value) override;
  void fillParams(juce::DynamicObject& out) const override;

 private:
  void doPrepare(double sample_rate) override { reverb.prepare(sample_rate); }
};

/** FINISH (docs/master_bus.md): the automatic master bus processor, a
 * rack slot like the others — on any node, the root's being the master
 * bus. On a STACK its source trim runs before the children sum
 * (StackNode::renderChildren), outside this slot's process. */
class FinishSlot : public FxSlot {
 public:
  FxFinish finish;
  /** Whether the hosting stack's render is running the source trim for
   * this slot — written by that render, each run. The trim adds its
   * own lookahead to what the slot reports. */
  std::atomic<bool> source_trim_live{false};

  const char* typeId() const override { return "finish"; }
  void process(float* x, int n) override { finish.process(x, n); }
  void processStereo(float* l, float* r, int n) override {
    finish.processStereo(l, r, n);
  }
  bool setParam(const juce::String& key, double value) override;
  void fillParams(juce::DynamicObject& out) const override;
  void fillMeters(juce::DynamicObject& out) const override;
  /** The limiter's lookahead, and the source trim's when it runs.
   * Audio-thread safe. */
  int latencySamples() const override {
    return finish.lookaheadSamples() * (source_trim_live.load() ? 2 : 1);
  }

 private:
  void doPrepare(double sample_rate) override { finish.prepare(sample_rate); }
};

/** The chain: an IMMUTABLE ordered slot vector — a structure change
 * builds a successor with the static builders (PUBLICATION, above). */
class FxChain {
 public:
  /** The built-in type ids, canonical signal order — the ONE list the
   * default chain, the loader, and the UI schema key on. */
  static constexpr std::array<const char*, 5> kBuiltInTypes = {
      "eq", "compressor", "echo", "reverb", "finish"};

  /** A fresh default chain: the built-ins, canonical order, all
   * disabled (audibly transparent). */
  static std::unique_ptr<FxChain> makeDefault();

  /** A chain over existing slots (successor build / loader). Instrument
   * slots are moved to the HEAD (stable): they overwrite the buffer, so
   * nothing may sit upstream of them (docs/vst3.md §8). */
  static std::unique_ptr<FxChain> makeFromSlots(
      std::vector<std::shared_ptr<FxSlot>> slots);

  /** A fresh built-in slot by type id — kBuiltInTypes, or "synth",
   * which no default rack has; null for an unknown id. */
  static std::shared_ptr<FxSlot> makeBuiltIn(const juce::String& type_id);

  const std::vector<std::shared_ptr<FxSlot>>& slots() const { return slots_; }
  FxSlot* findSlot(const juce::String& slot_uuid) const;
  int indexOfSlot(const juce::String& slot_uuid) const;

  /** Message thread: every slot's first prepare (FxSlot::prepare) —
   * safe on a published chain. */
  void prepare(double sample_rate);
  /** Message thread, no callback able to run the chain: every prepared
   * slot moves to `sample_rate` (FxSlot::followRate). */
  void followRate(double sample_rate);

  /**
   * Audio thread: run every ENABLED slot in order, in place.
   *
   * The canonical fx pass with the Q-V1 stereo promotion: `stereo_in`
   * says whether (l, r) already carry two live channels. On a MONO
   * pass, the first enabled wantsStereo() slot promotes — the mono
   * signal is duplicated into `r` and the rest of the chain runs
   * stereo. When the caller has no right buffer (`r` null — a mono
   * output device), promotion runs through the chain's internal
   * scratch and the result FOLDS back to mono (equal halves) before
   * returning. Returns whether the CALLER's buffers now hold stereo.
   * A promotion-needing slot with no usable scratch is skipped
   * (fail-silent, the unprepared-echo discipline).
   *
   * `live_midi`: the block's live events for MIDI-consuming slots —
   * null on every path except a MIDI-armed node's fx pass.
   * `clock`: the island's Q and position (FxSlot::setClock).
   */
  bool run(float* l, float* r, int sample_count, bool stereo_in,
           const juce::MidiBuffer* live_midi = nullptr,
           const BlockClock& clock = {});

  // Thin wrappers over run() for the pure-built-in paths and the DSP
  // tests.
  void process(float* x, int sample_count) { run(x, nullptr, sample_count, false); }
  void processStereo(float* l, float* r, int sample_count) {
    run(l, r, sample_count, true);
  }

  bool anyEnabled() const;
  int enabledCount() const;
  /** An ENABLED instrument slot exists — the live play-through
   * precondition (docs/vst3.md §8). Audio-thread safe. */
  bool hasEnabledInstrument() const;
  /** An ENABLED instrument is sounding by itself (FxSlot::
   * isSelfGenerating). Audio-thread safe. */
  bool hasSelfGeneratingInstrument() const;
  /** ANY instrument slot (enabled or not, live or placeholder) — what
   * makes a clip a MIDI track: its takes record notes, not audio
   * (docs/vst3.md §8). Message thread (arm-time decision). */
  bool hasInstrumentSlot() const;
  /** THE instrument slot — the first one in signal order, whose state
   * a MIDI take's undo entry carries (docs/vst3.md §8.4); null without
   * one. Message thread. */
  FxSlot* firstInstrumentSlot() const;

  /** The chain array for metadata AND the save format (docs/vst3.md
   * §6): [{slot, type, enabled, ...params}] in signal order. Pass
   * include_persistent_state=true at SAVE time only — it adds the
   * VST3 state blobs (base64), which the 20 Hz poll must not carry. */
  juce::var getMetadata(bool include_persistent_state = false) const;

  /** Live GR of the first compressor slot (the scope's `gr` display);
   * 0 when the chain has none. */
  float compressorGainReductionDb() const;

  /** Sum of enabled slots' reported latency (docs/vst3.md §3.4 —
   * report-only; no compensation is applied). */
  int totalLatencySamples() const;

  /** The chain's Finish slot when it is ENABLED, else null (the first,
   * should a chain ever hold two). Audio-thread safe. */
  FinishSlot* liveFinish() const {
    return finish_ != nullptr && finish_->enabled.load() ? finish_ : nullptr;
  }
  /** The delay an enabled Finish puts on this chain's output, samples
   * (docs/master_bus.md §4); 0 without one. Audio-thread safe. */
  int finishLatencySamples() const {
    const FinishSlot* f = liveFinish();
    return f != nullptr ? f->latencySamples() : 0;
  }

 private:
  explicit FxChain(std::vector<std::shared_ptr<FxSlot>> slots);

  const std::vector<std::shared_ptr<FxSlot>> slots_;
  FinishSlot* finish_ = nullptr;  // into slots_; found at construction
  // Promotion scratch (right channel for the fold-back path): sized
  // when the chain is built, if any slot wants stereo, and written only
  // by the audio thread from then on. Empty on an all-built-in chain.
  std::vector<float> promotion_scratch_;
};

/**
 * Pre-chain signal telemetry (the scope, docs/session_view.md effects
 * bar): a STABLE per-node object, so chain swaps never disturb it.
 * The audio thread only COPIES the chain's input into a
 * small ring (single writer, atomic index); all analysis (the 24-bin
 * Goertzel spectrum) runs on the MESSAGE thread at poll time inside
 * metadataVar. GATED on the UI's panel being open (setEffectScope):
 * when nobody is looking, the audio thread doesn't even copy.
 */
class FxScope {
 public:
  static constexpr int kScopeSize = 2048;   // power of two
  static constexpr int kSpectrumBins = 24;  // log-spaced 40 Hz..16 kHz

  /** Message thread. Sizes the ring once (before the first setActive)
   * and records the rate the spectrum is read at; safe on a live node. */
  void prepare(double sample_rate);
  /** Message thread: a prepared scope reads its spectrum at the
   * device's new rate. The ring does not depend on the rate. */
  void followRate(double sample_rate);

  /** Audio thread. `right` may be null (mono); when present the ring
   * records the L/R mean. No-op unless a panel is watching. */
  void capture(const float* left, const float* right, int sample_count);

  void setActive(bool on) { scope_on_.store(on); }
  bool watching() const { return scope_on_.load(); }

  /** {spectrum, peak, gr} for the metadata blob, or void() when not
   * watching / not prepared. `gr` is passed in by the caller (it lives
   * on the chain's compressor slot). Message thread. */
  juce::var metadataVar(float gr) const;

 private:
  double prepared_sample_rate_ = 0.0;
  std::atomic<bool> scope_on_{false};
  std::vector<float> ring_;  // sized in prepare; empty = not ready
  std::atomic<int> write_{0};
  std::atomic<float> in_peak_{0.0f};
};

}  // namespace celestrian::dsp
