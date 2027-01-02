// AudioEngine — BOUNCE (Q19, docs/bounce.md): the live render, offline.
// One effective cycle of the island root (or one effective period of
// any node) rendered through AudioNode::process with the same context
// the callback builds (engine_internal::renderContext), then the effect
// tail, written as a stereo float WAV at the device rate. Message thread
// only; the device callback is detached for the render.

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <memory>

#include "../audio_engine.h"
#include "../clip_node.h"
#include "../dsp/synth_slot.h"
#include "../graph_snapshot.h"
#include "../heard_index.h"
#include "../master_report.h"
#include "../stack_node.h"
#include "../timing.h"
#include "engine_internal.h"

namespace {

constexpr int kBounceBlock = 512;
/** The tail floor: a block whose peak stays under −90 dBFS is quiet. */
constexpr float kTailFloor = 3.1623e-5f;
constexpr double kTailQuietSeconds = 0.5;
constexpr double kTailCapSeconds = 10.0;

float blockPeak(const juce::AudioBuffer<float>& buffer, int start, int n) {
  float peak = 0.0f;
  for (int ch = 0; ch < buffer.getNumChannels(); ++ch) {
    peak = std::max(peak, buffer.getMagnitude(ch, start, n));
  }
  return peak;
}

/** The snapshot entry of `node`, or -1. */
int entryOf(const celestrian::GraphSnapshot& snap,
            const celestrian::AudioNode& node) {
  for (size_t i = 0; i < snap.entries.size(); ++i) {
    if (snap.entries[i].node == &node) return (int)i;
  }
  return -1;
}

/** Every ENABLED Finish in the racks of `target` and the nodes beneath
 * it: the ones a bounce of `target` runs (docs/master_bus.md §5). */
std::vector<celestrian::dsp::FinishSlot*> finishesUnder(
    celestrian::AudioNode& target) {
  std::vector<celestrian::dsp::FinishSlot*> found;
  celestrian::engine_internal::forEachNode(
      target, [&found](celestrian::AudioNode& node) {
        if (auto* f = node.fxChain()->liveFinish()) found.push_back(f);
      });
  return found;
}

/** `length` samples of `audio` from `start`, as a stereo float WAV. Writes
 * through a sibling TemporaryFile so a failed/full-disk write never destroys
 * an existing file at `file`. */
bool writeStereoWav(const juce::File& file, double sample_rate,
                    const juce::AudioBuffer<float>& audio, int start,
                    int length) {
  if (file.isDirectory()) return false;
  file.getParentDirectory().createDirectory();
  juce::TemporaryFile tmp(file);
  {
    juce::WavAudioFormat fmt;
    std::unique_ptr<juce::FileOutputStream> stream(
        tmp.getFile().createOutputStream());
    if (stream == nullptr || !stream->openedOk()) return false;
    // 32-bit float: the render, losslessly.
    std::unique_ptr<juce::AudioFormatWriter> writer(
        fmt.createWriterFor(stream.get(), sample_rate, 2, 32, {}, 0));
    if (writer == nullptr) return false;
    stream.release();  // the writer owns the stream now
    if (!writer->writeFromAudioSampleBuffer(audio, start, length)) return false;
    if (!writer->flush()) return false;
  }
  return tmp.overwriteTargetFileWithTemporary();
}

}  // namespace

bool AudioEngine::bounce(const juce::String& uuid,
                         const juce::String& wav_path,
                         std::optional<int64_t> start) {
  const auto refuse = [](const juce::String& why) {
    juce::Logger::writeToLog("AudioEngine: bounce refused - " + why);
    return false;
  };
  // The render runs the racks on the message thread, which has not the
  // audio callback's guard: a decaying tail would crawl through denormals.
  const juce::ScopedNoDenormals no_denormals;
  // Refused mid-take: the render advances every leaf's control phase on
  // its own clock, which would corrupt a take's placement.
  if (root_node->hasActiveTake() || root_node->isArmedOrRecording()) {
    return refuse("a take is live");
  }
  celestrian::AudioNode* target = findNodeByUuid(uuid);
  if (target == nullptr) return refuse("no node " + uuid);
  // The file is of the SONG: gates held on its last step yield to it, and
  // one still being written has no end to render to.
  if (celestrian::StackNode* live = performer()) {
    if (live->songRecord() == celestrian::SongRecord::WRITING) {
      return refuse("a song is being written (switch Record off first)");
    }
    if (live->songRecord() == celestrian::SongRecord::HOLDING) {
      endLiveSong(*live);
    }
  }

  // THE SPAN (docs/bounce.md): the root spans one EFFECTIVE island cycle
  // (Q19 — the cycle the transport wraps on); any other node its own
  // period by the period law, judged against the island Q (a drifting
  // member extends nothing).
  const bool is_root = target == root_node.get();
  const int64_t span =
      is_root ? (islandCommittedClipCount() > 0 ? calculateEffectiveCycleLength()
                                                : 0)
              : celestrian::period_law::ownPeriodOf(*target, nullptr,
                                                    root_node->getQuantum());
  if (span <= 0) return refuse(uuid + " has no committed content");
  // The render buffer is sized from the span: a saturated or merely huge
  // period would overflow an int or exhaust memory on the message thread.
  if (span > celestrian::ClipNode::kMaxTakeSamples) {
    return refuse(uuid + " spans " + juce::String(span) +
                  " samples, past the take ceiling");
  }

  // THE START (docs/bounce.md): the caller's, when it names one — the
  // app passes the start the view shows. Else the node's FRAME TOP, its
  // frame origin + a0 (the island zero under an unanchored stack), plus,
  // for a clip or an anchored group, its ↺ top's heard offset: a loop
  // reads as starting at its top, not at the splice where the recording
  // wraps. The root wears no ↺.
  const celestrian::timing::TimeMap map = target->activeTimeMap();
  int64_t top = celestrian::heard::frameOriginOf(*target, rootScope()) +
                (map.active() ? map.mapOffset(0) : 0);
  if (!is_root && target->isAnchored()) {
    const int64_t t = target->effectiveTop();
    top += std::max<int64_t>(0, map.active() ? map.heardOffsetOf(t) : t);
  }
  if (start.has_value()) top = *start;

  // The device falls silent for the render: removeAudioCallback returns
  // only once no callback is in flight, so the graph's DSP scratch
  // (echo lines, plugin state) is advanced by exactly one renderer at a
  // time. Live effect tails are perturbed by the render (accepted).
  if (device_callback_registered_) device_manager.removeAudioCallback(this);

  // The built-in synth starts from silence: a chord the hands left in its
  // arp, or a note still ringing, is no part of what was recorded.
  celestrian::engine_internal::forEachNode(
      *target, [](celestrian::AudioNode& node) {
        for (const auto& slot : node.fxChain()->slots())
          if (auto* synth =
                  dynamic_cast<celestrian::dsp::SynthSlot*>(slot.get()))
            synth->engine.reset();
      });

  // A private snapshot keeps the render's structure independent of any
  // republish while it runs.
  std::unique_ptr<celestrian::GraphSnapshot> snap(
      celestrian::buildGraphSnapshot(*root_node));
  const int self = entryOf(*snap, *target);
  jassert(self >= 0);

  const double sample_rate = cached_sample_rate_.load();
  const int64_t tail_cap = (int64_t)std::llround(kTailCapSeconds * sample_rate);
  const int64_t quiet_needed =
      (int64_t)std::llround(kTailQuietSeconds * sample_rate);
  // One block of the target at `clock`, into `outs`.
  auto renderInto = [&](float* const* outs, int n, int64_t clock,
                        bool content_silent) {
    celestrian::ProcessContext pc = celestrian::engine_internal::renderContext(
        *root_node, *snap, sample_rate, n, clock, /*is_playing=*/true);
    pc.self = self;
    pc.content_silent = content_silent;
    target->process(nullptr, outs, 0, 2, pc);
  };

  // THE MEASURING PASS (docs/master_bus.md §5): a Finish in the render
  // first hears the whole span — unheard, into scratch — so the file is
  // rendered with its Level and Tone held at what the span IS, not
  // ridden. The racks then ring out, unheard, so the file's render
  // starts from the silence it always started from.
  const std::vector<celestrian::dsp::FinishSlot*> finishes =
      finishesUnder(*target);
  if (!finishes.empty()) {
    juce::AudioBuffer<float> scratch(2, kBounceBlock);
    float* outs[2] = {scratch.getWritePointer(0), scratch.getWritePointer(1)};
    for (auto* f : finishes) f->finish.beginMeasure();
    int64_t clock = top;
    for (int64_t remaining = span; remaining > 0;) {
      const int n = (int)std::min<int64_t>(remaining, kBounceBlock);
      scratch.clear();
      renderInto(outs, n, clock, /*content_silent=*/false);
      clock += n;
      remaining -= n;
    }
    for (auto* f : finishes) f->finish.freezeFromMeasure();
    for (int64_t rung = 0, quiet = 0;
         rung < tail_cap && quiet < quiet_needed; rung += kBounceBlock) {
      scratch.clear();
      renderInto(outs, kBounceBlock, clock, /*content_silent=*/true);
      clock += kBounceBlock;
      quiet = blockPeak(scratch, 0, kBounceBlock) >= kTailFloor
                  ? 0
                  : quiet + kBounceBlock;
    }
  }
  // THE TARGET'S OWN RACK DELAY (Finish, a latent plugin) comes off the
  // file's head (§4): the render runs that much longer and the file
  // starts that much in, so a bounced loop still starts on its top.
  const int head = target->fxChain()->totalLatencySamples();

  juce::AudioBuffer<float> audio(2, (int)(span + head + tail_cap));
  audio.clear();

  // The render's own clock starts at the start: the monotonic transport
  // is untouched, so musical time never advances for the UI.
  int64_t clock = top;
  int64_t written = 0;
  auto renderBlock = [&](int n, bool content_silent) {
    float* outs[2] = {audio.getWritePointer(0, (int)written),
                      audio.getWritePointer(1, (int)written)};
    renderInto(outs, n, clock, content_silent);
    clock += n;
    written += n;
  };

  // The span, in whole blocks with a partial last one so the tail
  // begins exactly at the span's end; then the head's worth more, the
  // content already silent, which brings the span's last samples out.
  for (int64_t remaining = span; remaining > 0;) {
    const int n = (int)std::min<int64_t>(remaining, kBounceBlock);
    renderBlock(n, /*content_silent=*/false);
    remaining -= n;
  }
  for (int64_t remaining = head; remaining > 0;) {
    const int n = (int)std::min<int64_t>(remaining, kBounceBlock);
    renderBlock(n, /*content_silent=*/true);
    remaining -= n;
  }
  // From here on the buffer is read `head` in: `span` is the file's.
  const int64_t body = span + head;

  // THE TAIL: content silent, racks ringing. Rendering continues until
  // the peak has stayed under the floor for kTailQuietSeconds (or the
  // cap); the file keeps the tail through its FIRST block under the
  // floor, so a ringing tail ends below the floor and a node with
  // nothing ringing ends exactly at its span.
  int64_t kept = body;
  int64_t quiet_run = 0;
  bool close_pending = false;
  while (written - body < tail_cap && quiet_run < quiet_needed) {
    const int n = (int)std::min<int64_t>(tail_cap - (written - body),
                                         kBounceBlock);
    const int64_t block_start = written;
    renderBlock(n, /*content_silent=*/true);
    if (blockPeak(audio, (int)block_start, n) >= kTailFloor) {
      quiet_run = 0;
      kept = written;
      close_pending = true;
    } else {
      quiet_run += n;
      if (close_pending) {
        kept = written;
        close_pending = false;
      }
    }
  }
  if (written - body >= tail_cap) kept = written;  // capped: keep it all

  // Every Finish goes back to following, as the bounce found it.
  for (auto* f : finishes) f->finish.endFreeze();

  if (device_callback_registered_) device_manager.addAudioCallback(this);

  const juce::File file(wav_path);
  const bool ok =
      writeStereoWav(file, sample_rate, audio, head, (int)(kept - head));
  // THE REPORT (docs/mastering.md §2): the file as written, read by the
  // offline meter — what the page shows once the bounce answers.
  if (ok) {
    celestrian::master_report::FileFacts facts;
    facts.name = file.getFileName();
    facts.path = file.getFullPathName();
    facts.bit_depth = 32;
    facts.format = "WAV 32-bit float " +
                   juce::String(sample_rate / 1000.0, 1) + " kHz stereo";
    last_bounce_report_ = celestrian::master_report::reportOfBuffer(
        audio, head, (int)(kept - head), sample_rate, facts);
  }
  juce::Logger::writeToLog(
      "AudioEngine: bounce of " + uuid + " -> " + file.getFullPathName() +
      (ok ? " (" + juce::String(span) + " span + " + juce::String(kept - body) +
                " tail samples @ " + juce::String(sample_rate) + ")"
          : " FAILED to write"));
  return ok;
}
