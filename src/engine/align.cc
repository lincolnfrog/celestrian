// AudioEngine — MIC ALIGNMENT (docs/mic_align.md): the verbs. alignMics
// gathers a group's direct audio mics, hands their committed takes to
// the estimator (dsp/mic_align.h) and applies the answer as ONE Align
// edit; setAlign sets one mic by hand; toggleAlign flips a group's
// bypass. Message thread only: the takes it reads are committed and
// immutable, so no device callback is detached — the verb is refused
// under a live take, whose buffer is still being written.

#include "../audio_engine.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "../clip_node.h"
#include "../dsp/mic_align.h"
#include "../stack_node.h"
#include "engine_internal.h"

namespace {

using celestrian::ClipNode;
using celestrian::StackNode;

}  // namespace

using celestrian::Edit;

namespace {

/** The group's MICS: its direct clip children holding an audio take,
 * in tree order. A nested stack is not a mic (align it on its own). */
std::vector<ClipNode*> micsOf(StackNode& stack) {
  std::vector<ClipNode*> mics;
  for (const auto& child : stack.ownedChildren()) {
    auto* clip = dynamic_cast<ClipNode*>(child.get());
    if (clip == nullptr || clip->getIntrinsicDuration() <= 0) continue;
    if (clip->contentKind() == ClipNode::ContentKind::Midi) continue;
    mics.push_back(clip);
  }
  return mics;
}

/** Any direct mic of `stack` holds an alignment. */
bool anyAligned(StackNode& stack) {
  for (ClipNode* mic : micsOf(stack)) {
    if (mic->align() != 0 || mic->polarity()) return true;
  }
  return false;
}

}  // namespace

bool AudioEngine::alignMics(const juce::String& group_uuid,
                            const juce::String& reference_uuid,
                            double max_lag_ms, AlignReport* report) {
  const auto refuse = [](const juce::String& why) {
    juce::Logger::writeToLog("AudioEngine::alignMics refused - " + why);
    return false;
  };
  auto* stack = dynamic_cast<StackNode*>(findNodeByUuid(group_uuid));
  if (stack == nullptr || stack == root_node.get()) {
    return refuse(group_uuid + " is not a group");
  }
  // The takes it measures must be whole: a live take's buffer is still
  // being written, and an edit is refused under one anyway.
  if (root_node->hasActiveTake() || root_node->isArmedOrRecording()) {
    return refuse("a take is live");
  }
  const std::vector<ClipNode*> mics = micsOf(*stack);
  if (mics.size() < 2) {
    return refuse("fewer than two mics with audio takes in " +
                  stack->getName());
  }
  if ((int)mics.size() > celestrian::dsp::mic_align::kMaxMics) {
    return refuse("more than " +
                  juce::String(celestrian::dsp::mic_align::kMaxMics) + " mics");
  }
  // ONE PERFORMANCE: the mics' content is compared at equal heard time,
  // which is equal content index only when they share one origin and
  // one duration (the one-take shape, docs/mic_align.md §3). A re-timed
  // member has moved its origin and fails here.
  const int64_t origin = mics[0]->origin_samples.load();
  const int64_t D = mics[0]->getIntrinsicDuration();
  for (ClipNode* mic : mics) {
    if (mic->origin_samples.load() != origin ||
        mic->getIntrinsicDuration() != D) {
      return refuse("the mics are not one take of " + stack->getName() +
                    " (one origin, one duration)");
    }
  }
  int reference = -1;
  if (reference_uuid.isNotEmpty()) {
    for (size_t i = 0; i < mics.size(); ++i) {
      if (mics[i]->getUuid() == reference_uuid) reference = (int)i;
    }
    if (reference < 0) {
      return refuse(reference_uuid + " is not a mic of " + stack->getName());
    }
  }

  // The spans: each mic's committed content from its base, D samples; a
  // stereo take contributes its mid.
  std::vector<std::vector<float>> mids;
  std::vector<const float*> spans;
  for (ClipNode* mic : mics) {
    const juce::AudioBuffer<float>& buffer = mic->activeContent();
    const int64_t base = mic->getContentBase();
    if (buffer.getNumSamples() < base + D || buffer.getNumChannels() < 1) {
      return refuse(mic->getName() + "'s take is shorter than its slot");
    }
    if (buffer.getNumChannels() == 1) {
      spans.push_back(buffer.getReadPointer(0) + base);
      continue;
    }
    std::vector<float> mid((size_t)D);
    const float* l = buffer.getReadPointer(0) + base;
    const float* r = buffer.getReadPointer(1) + base;
    for (int64_t i = 0; i < D; ++i) mid[(size_t)i] = 0.5f * (l[i] + r[i]);
    mids.push_back(std::move(mid));
    spans.push_back(mids.back().data());
  }
  // `mids` may have grown: re-point the stereo spans at their final homes.
  {
    size_t k = 0;
    for (size_t i = 0; i < mics.size(); ++i) {
      if (mics[i]->activeContent().getNumChannels() >= 2) {
        spans[i] = mids[k++].data();
      }
    }
  }

  celestrian::dsp::mic_align::Params params;
  params.sample_rate = mics[0]->getSampleRate();
  if (max_lag_ms > 0) params.max_lag_ms = max_lag_ms;
  const celestrian::dsp::mic_align::KitResult kit =
      celestrian::dsp::mic_align::alignKit(spans, D, reference, params);
  if (kit.reference < 0 || kit.members.size() != mics.size()) {
    return refuse("nothing to measure in " + stack->getName() +
                  " (the takes are silent)");
  }

  // The report, and the riders: every accepted member lands on its lag
  // against the reference; a skipped one is left as it is.
  AlignReport out;
  out.reference = mics[(size_t)kit.reference]->getUuid();
  Edit e(Edit::Kind::Align);
  e.uuid = group_uuid;
  bool changes = false;
  for (size_t i = 0; i < mics.size(); ++i) {
    const auto& est = kit.members[i];
    AlignReport::Member m;
    m.uuid = mics[i]->getUuid();
    m.align = est.lag;
    m.fractional = est.fractional;
    m.polarity = est.polarity;
    m.confidence = est.peak_ratio;
    m.skipped = !est.accepted;
    if (m.skipped) {
      m.why = est.peak_ratio <= 0.0 ? "nothing in band to correlate"
                                    : "no clear alignment";
      // What it keeps.
      m.align = mics[i]->align();
      m.polarity = mics[i]->polarity();
    } else {
      e.aligns.push_back({m.uuid, m.align, m.polarity});
      if (mics[i]->align() != m.align || mics[i]->polarity() != m.polarity) {
        changes = true;
      }
    }
    out.members.push_back(std::move(m));
  }
  // IDENTITY RECORDS NOTHING: the kit already stands as measured.
  out.applied = changes && record(std::move(e));
  if (report != nullptr) *report = std::move(out);
  return true;
}

bool AudioEngine::setAlign(const juce::String& uuid, int64_t align,
                           bool polarity, bool live) {
  // A panel nudge may open on the value the mic has: the gesture opens
  // before any gate (setTiming's rule).
  if (!live) openGesture(uuid, Edit::Kind::Align);
  const auto refuse = [](const juce::String& why) {
    juce::Logger::writeToLog("AudioEngine::setAlign refused - " + why);
    return false;
  };
  auto* clip = dynamic_cast<ClipNode*>(findNodeByUuid(uuid));
  if (clip == nullptr) return refuse(uuid + " is not a track");
  if (clip->getIntrinsicDuration() <= 0 ||
      clip->contentKind() == ClipNode::ContentKind::Midi) {
    return refuse("no audio take on " + clip->getName() + " to align");
  }
  const int64_t cap = (int64_t)std::llround(ClipNode::kMaxAlignSeconds *
                                            clip->getSampleRate());
  if (align > cap || align < -cap) {  // llabs(INT64_MIN) is negative
    return refuse("an alignment of " + juce::String(align) +
                  " samples is past the 100 ms cap");
  }
  // Identity: the facts it has.
  if (clip->align() == align && clip->polarity() == polarity) return false;
  Edit e(Edit::Kind::Align);
  e.uuid = uuid;
  e.aligns.push_back({uuid, align, polarity});
  e.live = live;
  return record(std::move(e));
}

bool AudioEngine::toggleAlign(const juce::String& uuid) {
  const auto refuse = [](const juce::String& why) {
    juce::Logger::writeToLog("AudioEngine::toggleAlign refused - " + why);
    return false;
  };
  auto* stack = dynamic_cast<StackNode*>(findNodeByUuid(uuid));
  if (stack == nullptr || stack == root_node.get()) {
    return refuse(uuid + " is not a group");
  }
  // The bypass is a fact of an alignment, as a song's is of the song.
  if (!anyAligned(*stack)) {
    return refuse("no mic of " + stack->getName() + " is aligned");
  }
  Edit e(Edit::Kind::AlignBypass);
  e.uuid = uuid;
  e.b1 = !stack->alignBypassed();
  return record(std::move(e));
}
