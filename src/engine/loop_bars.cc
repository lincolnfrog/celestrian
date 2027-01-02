// AudioEngine — THE BAR COUNT (Q23, design_language.md §5): how many Qs
// the loop that set Q holds (setLoopBars, loopBars), and the LoopBars
// applier. Message thread only.

#include <algorithm>
#include <cmath>
#include <numeric>

#include "../audio_engine.h"
#include "../clip_node.h"
#include "../period_law.h"
#include "../stack_node.h"
#include "../time_map.h"
#include "edit_internal.h"
#include "engine_internal.h"

namespace {
using celestrian::AudioNode;
using celestrian::ClipNode;
using celestrian::Edit;
using celestrian::Sequence;
using celestrian::StackNode;
using celestrian::engine_internal::forEachNode;
using celestrian::engine_internal::forEachStack;
using celestrian::timing::kNoTop;
using celestrian::timing::rescaleSpan;
using celestrian::timing::TimeMap;

/** The length of the loop the definer `node` plays. */
int64_t definedLoop(const AudioNode& node) {
  const TimeMap map = node.activeTimeMap();
  return map.active() ? map.period() : node.getIntrinsicDuration();
}

/** Every period the island plays, or would with a bypass lifted: maps,
 * unmapped takes, the steps of its songs. A one-shot has none (Q5). */
template <typename F>
void forEachPeriod(StackNode& root, F&& visit) {
  forEachNode(root, [&](AudioNode& node) {
    if (node.periodFromContext()) return;
    if (const TimeMap map = node.storedMap(); map.active()) {
      visit(node, map.period());
      if (!node.isLoopWindowBypassed()) return;
    }
    if (const auto* clip = dynamic_cast<const ClipNode*>(&node)) {
      if (clip->getIntrinsicDuration() > 0) {
        visit(node, clip->getIntrinsicDuration());
      }
    }
  });
  forEachStack(root, [&](StackNode& stack) {
    const Sequence* song = stack.sequencePtr();
    if (song == nullptr) return;
    for (const auto& step : song->steps) visit(stack, step.len);
  });
}

/** `node`'s time facts as they stand. */
Edit::RescaleRider timeFactsOf(const AudioNode& node) {
  Edit::RescaleRider rider;
  rider.uuid = node.getUuid();
  rider.map = node.storedMap();
  rider.top = node.storedTop();
  rider.retime = node.retime();
  const auto* clip = dynamic_cast<const ClipNode*>(&node);
  if (clip != nullptr) {
    rider.duration = clip->getIntrinsicDuration();
    rider.collapsed_from = clip->collapsedFrom();
  }
  rider.setsOrigin = clip != nullptr ? rider.duration > 0 : node.isAnchored();
  rider.origin = node.origin_samples.load();
  return rider;
}

/** `node`'s time facts once every loop of the island goes from `from`
 * samples to `to`, the zero from `zero` to `new_zero`. */
Edit::RescaleRider rescaledFactsOf(const AudioNode& node, int64_t to,
                                   int64_t from, int64_t zero,
                                   int64_t new_zero) {
  Edit::RescaleRider rider = timeFactsOf(node);
  rider.origin = new_zero + rescaleSpan(rider.origin - zero, to, from);
  rider.retime = rescaleSpan(rider.retime, to, from);
  if (node.periodFromContext()) return rider;  // it moves, and plays whole
  const bool top_kept = node.keepsTop(rider.top);
  const auto* stack = dynamic_cast<const StackNode*>(&node);
  int64_t domain = rescaleSpan(node.mapDomain(), to, from);
  if (stack != nullptr && stack->sequencePtr() != nullptr &&
      stack->windowDomain() == StackNode::WindowDomain::Sequence) {
    // Over a song, a bound lands where the song's own steps land.
    const Sequence& song = *stack->sequencePtr();
    TimeMap landed = rider.map;
    for (int i = 0; i < landed.n; ++i) {
      auto& segment = landed.segs[i];
      segment = {song.rescalePosition(segment.start, to, from),
                 song.rescalePosition(segment.end, to, from)};
    }
    const int64_t total = song.rescalePosition(song.total, to, from);
    rider.map = celestrian::timing::settlePeriod(
        landed, rescaleSpan(rider.map.period(), to, from), total);
    if (stack->activeSequence() != nullptr) domain = total;
    if (rider.top != kNoTop) {
      rider.top = song.rescalePosition(rider.top, to, from);
    }
  } else {
    rider.map = celestrian::timing::rescaleMap(rider.map, to, from, domain);
    if (rider.top != kNoTop) rider.top = rescaleSpan(rider.top, to, from);
  }
  if (rider.duration > 0) {
    if (rider.collapsed_from == 0) rider.collapsed_from = rider.duration;
    rider.duration = rescaleSpan(rider.duration, to, from);
  }
  if (top_kept) {
    rider.top = celestrian::timing::reconcileTop(
        rider.map, node.isLoopWindowActive(), domain, rider.top);
  }
  return rider;
}
}  // namespace

int AudioEngine::loopBars() const {
  const int64_t q = root_node->getQuantum();
  if (q <= 0) return 1;
  const AudioNode* node = celestrian::engine_internal::definer(*root_node);
  if (node == nullptr) return root_node->loopBars();
  const int64_t length = definedLoop(*node);
  return length % q == 0 ? (int)(length / q) : 0;
}

void AudioEngine::settleLoopBars() {
  if (root_node->loopBars() <= 1) return;
  const AudioNode* node = celestrian::engine_internal::definer(*root_node);
  if (node != nullptr && !node->isLoopWindowBypassed()) {
    root_node->setLoopBars(loopBars());
  }
}

bool AudioEngine::setLoopBars(double count) {
  const auto refuse = [](const juce::String& why) {
    juce::Logger::writeToLog("AudioEngine::setLoopBars refused - " + why);
    return false;
  };
  StackNode& root = *root_node;
  const int64_t q = root.getQuantum();
  if (q <= 0) return refuse("no Q is established (the first take defines it)");
  if (refusedUnderLiveTake("setLoopBars")) return false;
  if (!(count >= 1.0 && count <= StackNode::kMaxLoopBars) ||
      count != std::floor(count)) {
    return refuse("a loop is a whole number of bars, 1 to " +
                  juce::String(StackNode::kMaxLoopBars));
  }
  const int bars = (int)count;
  const AudioNode* node = celestrian::engine_internal::definer(root);
  const int64_t from =
      node != nullptr ? definedLoop(*node) : q * root.loopBars();
  // Every loop that is whole on the grid stays whole on it. The defining
  // loop gives up the samples that keep it so: what each length is a
  // fraction of, the new length is a multiple of.
  juce::String misfit;
  int64_t divisor = bars;
  forEachPeriod(root, [&](const AudioNode& holder, int64_t period) {
    if (!isPeriodCoherentWithQuantum(period, q)) return;  // drifts already
    const int64_t in_bars = period * bars;                // over `from`
    if (in_bars % from != 0 && from % in_bars != 0) {
      misfit = holder.getName();
      return;
    }
    divisor =
        std::min(from + 1, std::lcm(divisor, from / std::gcd(period, from)));
  });
  if (misfit.isNotEmpty()) {
    return refuse(misfit + " would not be a whole number of such bars");
  }
  const int64_t to = from - from % divisor;
  // More than a hundredth of the loop would be heard going: a bar of a few
  // samples, or lengths that share no such bar.
  if ((from - to) * 100 > from) return refuse("the loop has no such bar");
  const int64_t new_q = to / bars;
  if (new_q == q && to == from) return refuse("the loop has that many bars");
  if (!yieldToNewQ("setLoopBars")) return false;

  Edit e(Edit::Kind::LoopBars);
  e.setsIsland = true;
  e.iq = new_q;
  e.izero = root.getZero();
  e.ibars = bars;
  if (to != from) {
    // THE SHAVE: the whole island runs on a timeline `to`/`from` as long,
    // pinned at the sample sounding now, so what lined up still does.
    const int64_t clock = global_transport_pos.load();
    const int64_t zero = root.getZero();
    e.izero = clock - rescaleSpan(clock - zero, to, from);
    forEachNode(root, [&](AudioNode& member) {
      e.rescales.push_back(rescaledFactsOf(member, to, from, zero, e.izero));
    });
    forEachStack(root, [&](StackNode& stack) {
      if (stack.sequencePtr() == nullptr) return;
      Edit::SeqRider rider;
      rider.uuid = stack.getUuid();
      rider.seq = std::make_unique<Sequence>(*stack.sequencePtr());
      rider.seq->rescaleLengths(to, from);
      e.seq_riders.push_back(std::move(rider));
    });
  }
  return record(std::move(e));
}

Edit AudioEngine::applyLoopBars(Edit e) {
  StackNode& root = *root_node;
  Edit inv(Edit::Kind::LoopBars);
  celestrian::edit_internal::captureIsland(root, inv);
  const uint32_t generation = root.nextIslandGeneration();
  for (const auto& rider : e.rescales) {
    AudioNode* node = findNodeByUuid(rider.uuid);
    if (node == nullptr) continue;
    inv.rescales.push_back(timeFactsOf(*node));
    if (auto* clip = dynamic_cast<ClipNode*>(node);
        clip != nullptr && rider.duration > 0) {
      clip->setPlayedLength(rider.duration, rider.collapsed_from);
    }
    node->setMap(rider.map);
    node->setStoredTop(rider.top);
    node->setRetime(rider.retime);
    if (rider.setsOrigin) node->setOriginGated(rider.origin, generation);
  }
  for (const auto& rider : e.seq_riders) {
    auto* stack = dynamic_cast<StackNode*>(findNodeByUuid(rider.uuid));
    if (stack == nullptr || stack->sequencePtr() == nullptr) continue;
    Edit::SeqRider back;
    back.uuid = rider.uuid;
    back.seq = std::make_unique<Sequence>(*stack->sequencePtr());
    inv.seq_riders.push_back(std::move(back));
  }
  reinstallSequenceRiders(e);
  // Set bare, never through setIslandQuantum: the songs keep their time,
  // not their Q count.
  root.setIslandFacts(e.iq, e.izero, generation);
  root.setLoopBars(e.ibars);
  return inv;
}
