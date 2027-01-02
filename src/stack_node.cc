// StackNode — the container. This file owns
//   - child ownership edits (message thread only);
//   - scopeFacts(): one read per phase of what this stack renders
//     against (active map, sequence, origin, fold, scope cycle);
//   - forEachSeamRun(): the block cut into runs at this stack's seams,
//     each with its own clocks, gate stretch and live-MIDI slice;
//   - childContext(): the per-run re-scoping of ProcessContext (mapped
//     clock, scope cycle, active map, cue re-base, the one-shot's rest);
//   - control() / render(): recursion over the snapshot through those
//     runs, the sequencer gate and the group output stage;
//   - the take lifecycle events, and the period / duration / metadata
//     readouts.

#include "stack_node.h"

#include <type_traits>

#include "clip_node.h"
#include "graph_snapshot.h"
#include "midi_sequence.h"
#include "timing.h"

namespace celestrian {

namespace {
// The summing scratch is a stereo pair of the block ceiling, so render()
// never allocates on the audio thread.
constexpr int kMaxExpectedChannels = 2;
// The most one block's live MIDI can carry: the input queue's capacity
// (one drain per callback, midi_input_queue.h).
constexpr int kMaxLiveMidiBytes =
    MidiInputQueue::kCapacity * kMidiBufferEventBytes;
}  // namespace

StackNode::StackNode(juce::String node_name, bool island_root)
    : AudioNode(std::move(node_name)), island_root_(island_root) {
  mix_buffer.setSize(kMaxExpectedChannels, kMaxBlockSamples);
  fx_accum_.setSize(kMaxExpectedChannels, kMaxBlockSamples);
  midi_slice_.ensureSize(kMaxLiveMidiBytes);
}

StackNode::~StackNode() {
  // As for chain_ (~AudioNode): no in-flight audio can still be reading
  // the sequence or the trim slots here.
  delete sequence_.load();
  delete live_gates_.load();
  for (auto& slot : trim_slots_) delete slot.load();
}

void StackNode::ensureTrimSlots() {
  const size_t want = std::min(children.size(), trim_slots_.size());
  for (size_t k = 0; k < want; ++k) {
    if (trim_slots_[k].load() == nullptr)
      trim_slots_[k].store(new dsp::TrimSlot(kMaxBlockSamples));
  }
}

juce::var StackNode::getMetadata() const {
  const auto& kids = children;  // message thread: ownership vector
  auto base = AudioNode::getMetadata();
  auto* obj = base.getDynamicObject();
  obj->setProperty("childCount", (int)kids.size());
  // The island facts. A clip's `origin` is ABSOLUTE and its view-frame
  // anchor is (origin − zero) mod duration, so a state dump is
  // unreadable without the zero.
  obj->setProperty("quantum", (double)quantum_samples_.load());
  obj->setProperty("zero", (double)zero_samples_.load());
  // Under a step audition the DERIVED window is the one the UI must
  // draw: publish it over the base fields. The authored window is
  // untouched and returns to the metadata when the audition ends (I9).
  if (const timing::TimeMap a = auditionMap(); a.active()) {
    obj->setProperty("loopStart", (double)a.segs[0].start);
    obj->setProperty("loopEnd", (double)a.segs[0].end);
    obj->setProperty("loopBypassed", false);
    obj->setProperty("windowActive", true);
    obj->removeProperty("segments");
    // The derived window reads from its own start (the stored top
    // belongs to the authored region).
    obj->setProperty("loopTop", (double)a.segs[0].start);
  }
  obj->setProperty("windowDomain",
                   windowDomain() == WindowDomain::Sequence ? "sequence"
                                                             : "intrinsic");
  obj->setProperty("windowSuspended", windowSuspended());
  // Mic alignment bypass (docs/mic_align.md §7): the members' stored
  // aligns are not in force while true.
  obj->setProperty("alignBypass", (bool)align_bypassed_.load());
  // The sequence, published RAW like segments: bypassed geometry
  // survives in the UI (I9). Step lengths in samples; gates as uuid →
  // one 0/1 per step (absent uuid = on everywhere); `next` per step
  // when explicit; and the seed, the derived program (step index per
  // visit) and the radio flag (sequencer.md §14).
  if (const Sequence* s = sequence_.load()) {
    auto* so = new juce::DynamicObject();
    so->setProperty("bypassed", (bool)sequence_bypassed_.load());
    juce::Array<juce::var> steps;
    for (const auto& st : s->steps) {
      auto* stepo = new juce::DynamicObject();
      stepo->setProperty("name", st.name);
      stepo->setProperty("len", (double)st.len);
      stepo->setProperty("cue", st.cue);
      if (!st.next.empty())
        stepo->setProperty("next", Sequence::successorsVar(st));
      if (st.fade_in > 0) stepo->setProperty("fadeIn", (double)st.fade_in);
      if (st.fade_out > 0) stepo->setProperty("fadeOut", (double)st.fade_out);
      steps.add(juce::var(stepo));
    }
    so->setProperty("steps", steps);
    so->setProperty("seed", (double)s->seed);
    // While the island has no Q: the samples per Q the lengths are
    // written in (Sequence::grid).
    if (s->grid > 0) so->setProperty("grid", (double)s->grid);
    juce::Array<juce::var> program;
    for (int k = 0; k < s->visit_count; ++k) program.add(s->visit_step[k]);
    so->setProperty("program", program);
    so->setProperty("radio", s->radio);
    auto* gateso = new juce::DynamicObject();
    for (const auto& row : s->gates) {
      juce::Array<juce::var> bits;
      for (int i = 0; i < s->numSteps(); ++i) bits.add(s->on(row.mask, i));
      gateso->setProperty(row.uuid, bits);
    }
    so->setProperty("gates", juce::var(gateso));
    // SEQUENCER RECORD (§17): the last step is live. Its gates are what
    // the performer asked for; the children it still has to switch, at
    // the next bar line, are `landing`.
    if (song_record_ == SongRecord::WRITING) so->setProperty("live", "writing");
    if (song_record_ == SongRecord::HOLDING) so->setProperty("live", "holding");
    if (const LiveGates* live = live_gates_.load()) {
      juce::Array<juce::var> landing;
      for (const auto& row : live->rows) {
        if (row.before != row.after) landing.add(row.uuid);
      }
      so->setProperty("landing", landing);
    }
    // Which step is auditioned, −1 = none.
    so->setProperty("auditionStep", auditionActive() ? audition_step_.load() : -1);
    obj->setProperty("sequence", juce::var(so));
  }
  // Record is on over a stack that holds nothing yet: no song to say so.
  if (song_record_ == SongRecord::WAITING)
    obj->setProperty("songWaiting", true);
  juce::Array<juce::var> childData;
  for (const auto& child : kids) {
    childData.add(child->getMetadata());
  }
  obj->setProperty("nodes", childData);
  return base;
}

int64_t StackNode::getIntrinsicDuration() const {
  // The composite duration: the LCM of the looping children's (docs/
  // recording.md "Nested Stacks and Composite Duration"); a one-shot
  // adds nothing (AudioNode::period_from_context_).
  const auto& kids = children;  // message thread: ownership vector
  if (kids.empty()) return 0;

  int64_t composite = 0;
  for (const auto& child : kids) {
    if (child->periodFromContext()) continue;
    composite = timing::foldPeriod(composite, child->getIntrinsicDuration());
  }
  return composite;
}

int64_t AudioNode::getEffectivePeriod() const {
  return period_law::ownPeriodOf(*this);
}

int64_t AudioNode::mapDomain() const { return period_law::mapDomainOf(*this); }

StackNode::ScopeFacts StackNode::scopeFacts(
    const ProcessContext& context) const {
  ScopeFacts facts;
  // One read of the sequence; the map is derived over that same read.
  facts.live = live_gates_.load();
  facts.seq = facts.live != nullptr ? nullptr : activeSequence();
  facts.map = activeTimeMapOver(facts.seq);
  facts.origin = frameOrigin(context);
  // This stack's OWN period by the period law over the snapshot, judged
  // from the map and song read above: a one-shot's shot, and the source
  // of the cycle its children receive.
  const int64_t seq_len = facts.seq != nullptr ? facts.seq->total : 0;
  const int64_t own = period_law::ownPeriodWith(
      SnapProvider{*context.snap, context.quantum}, context.self, facts.map,
      seq_len);
  facts.fold = timing::stackFold(facts.map, period_from_context_.load(), own,
                                 context.context_cycle);
  facts.child_cycle =
      period_law::scopeCycle(own, facts.map.active() || seq_len > 0,
                             context.quantum, context.context_cycle);
  // THE SEAM FADE at this stack's map seams (timing::seamWindowAt). A
  // map over a song selects song positions that a cue may re-base, so
  // it is left as cut. The fade is bounded by half the shortest
  // segment, so no two seams' windows meet.
  if (facts.map.active() && facts.seq == nullptr &&
      ClipNode::seam_fades_enabled.load(std::memory_order_relaxed)) {
    int64_t F = ClipNode::seamFadeSamples(context.sample_rate);
    for (int s = 0; s < facts.map.n; ++s) {
      F = std::min(F, (facts.map.segs[s].end - facts.map.segs[s].start) / 2);
    }
    if (F >= 2) {
      facts.seam_fade = F;
      facts.seam_wrap = !facts.fold.one_shot;
      // What the stack plays with no map (period_law::mapDomainOf), over
      // the snapshot: the take a pick selects from.
      facts.seam_domain =
          period_law::ownPeriodWith(SnapProvider{*context.snap, 0},
                                    context.self, timing::TimeMap::none(), 0);
    }
  }
  return facts;
}

int64_t StackNode::getEffectiveQuantum() const {
  // This scope's stored quantum, else the enclosing island's.
  int64_t q = quantum_samples_.load();
  if (q > 0) return q;

  if (auto* p = parent.load()) return p->getEffectiveQuantum();

  return 0;
}

// --- Take lifecycle ---

void StackNode::takeArmed() {
  if (active_takes_.fetch_add(1) == 0) {
    // The cycle a take generation begins against: the HEARD one (what
    // the performer is listening to; windows shorten it).
    const int64_t q = quantum_samples_.load();
    heard_cycle_at_arm_.store(timing::lcm(q, getEffectivePeriod()));
  }
}

void StackNode::addChild(std::unique_ptr<AudioNode> child) {
  child->setParent(this);
  // A live take arriving via a move re-registers with this island
  // (removeChild balanced it out on the way).
  if (child->isArmedOrRecording()) rootNode()->takeArmed();
  // Attaching content writes no island fact: (Q, zero) are established
  // by a commit or an import on the island root only. A DETACHED
  // assembly (a Combine's stack before insertion, a subtree the undo
  // log holds) is its own rootNode(), so an establishment here would
  // stamp a private grid onto a nested stack.
  children.push_back(std::move(child));
  ensureTrimSlots();
}

void StackNode::insertChildAt(std::unique_ptr<AudioNode> child, int index) {
  child->setParent(this);
  if (child->isArmedOrRecording()) rootNode()->takeArmed();
  if (index < 0) index = 0;
  if (index >= (int)children.size()) {
    children.push_back(std::move(child));
  } else {
    children.insert(children.begin() + index, std::move(child));
  }
  ensureTrimSlots();
}

std::vector<std::unique_ptr<AudioNode>> StackNode::clearChildren() {
  std::vector<std::unique_ptr<AudioNode>> removed;
  for (auto& child : children) {
    if (child->isArmedOrRecording()) rootNode()->takeCancelled();
    child->setParent(nullptr);
    removed.push_back(std::move(child));
  }
  children.clear();
  return removed;
}

std::unique_ptr<AudioNode> StackNode::removeChild(int index) {
  if (index >= 0 && index < (int)children.size()) {
    auto child = std::move(children[index]);
    children.erase(children.begin() + index);
    if (child->isArmedOrRecording()) rootNode()->takeCancelled();
    child->setParent(nullptr);
    return child;
  }
  return nullptr;
}

int StackNode::ChildView::count() const {
  return snap->entries[(size_t)self].childCount;
}
int StackNode::ChildView::entryAt(int k) const { return snap->childAt(self, k); }
AudioNode* StackNode::ChildView::nodeAt(int k) const {
  return snap->entries[(size_t)snap->childAt(self, k)].node;
}

template <typename Ch, typename Body>
void StackNode::forEachSeamRun(Ch* const* channels, int channel_count,
                               const ProcessContext& context,
                               Body&& body) const {
  const ScopeFacts facts = scopeFacts(context);
  const int block = context.num_samples;
  const int64_t fade = Sequence::fadeSamples(context.sample_rate);
  const bool has_midi =
      context.live_midi != nullptr && !context.live_midi->isEmpty();
  int done = 0;
  do {
    // THE ONE EQUATION (timing::innerAt) from this stack's own origin,
    // read once per run: the same value cuts the run, maps the child
    // clock (childContext) and places the song (the gate lookup).
    const int64_t t = context.master_pos + done;
    const int remaining = block - done;
    int64_t reach = remaining;
    timing::InnerAt at;
    if (facts.fold.folds()) {
      at = timing::innerAt(t, facts.origin, facts.fold.eff, facts.fold.fold);
      reach = std::min<int64_t>(reach, at.run);
    } else {
      at.inner = t - facts.origin;  // transparent: the clock passes through
    }
    // THE SEAM FADE (render only: it shapes what the leaves sound). A
    // window carried from above wins: its run is this block's stretch of
    // it, and its ghost clock is mapped through this stack's fold as the
    // real one is. Else this stack's own window, if the run lies in one.
    RunSeam seam;
    if constexpr (!std::is_const_v<Ch>) {
      const timing::SeamWindow& above = context.seam;
      if (above.kind != timing::SeamWindow::None) {
        seam.w = above;
        seam.w.pos = above.pos + done;
        seam.ghost = context.seam_ghost;
        reach = std::min<int64_t>(reach, above.len - seam.w.pos);
        const bool reads_ghost = above.kind == timing::SeamWindow::Tail ||
                                 above.kind == timing::SeamWindow::Lead;
        if (reads_ghost && seam.ghost && facts.fold.folds()) {
          if (facts.seq != nullptr) {
            // A song gates its children by the real clock (and a cue may
            // re-base it): don't blend un-gated dry ghost audio across steps.
            seam.ghost = false;
          } else {
            const timing::InnerAt g = timing::innerAt(
                t + above.delta, facts.origin, facts.fold.eff, facts.fold.fold);
            if (g.rest || at.rest) {
              seam.ghost = false;
            } else {
              seam.w.delta = g.inner - at.inner;
              reach = std::min<int64_t>(reach, g.run);
            }
          }
        }
      } else if (facts.seam_fade > 0 && !at.rest) {
        seam.w = timing::seamWindowAt(facts.map, at.h, facts.seam_fade,
                                      facts.seam_domain, facts.seam_wrap);
        reach = std::min<int64_t>(reach, seam.w.run);
      }
    }
    if (facts.seq != nullptr) {
      // Envelope corners at the song position the fold lands on (S9: a
      // map selects song positions), per gate row plus the all-on mask
      // every row-less child inherits: each run then has constant-slope
      // gates and a single visit.
      const int64_t srel = facts.seq->fold(at.inner);
      reach = std::min<int64_t>(
          reach, facts.seq->cornerDistance(srel, fade, StepMask::all()));
      for (const auto& row : facts.seq->gates) {
        reach = std::min<int64_t>(
            reach, facts.seq->cornerDistance(srel, fade, row.mask));
      }
    }
    if (facts.live != nullptr) {
      reach = std::min<int64_t>(reach, facts.live->cornerDistance(t, fade));
    }
    const int run =
        remaining <= 0 ? remaining
                       : (int)std::clamp<int64_t>(reach, 1, remaining);
    if (done == 0 && run >= block) {
      body(channels, channel_count, context, facts, at, seam);  // unsplit
      return;
    }
    Ch* shifted[kMaxSplitChannels];
    Ch* const* run_channels = channels;
    int run_channel_count = channel_count;
    if (channels != nullptr && done > 0) {
      run_channel_count = std::min(channel_count, kMaxSplitChannels);
      for (int ch = 0; ch < run_channel_count; ++ch) {
        shifted[ch] = channels[ch] ? channels[ch] + done : nullptr;
      }
      run_channels = shifted;
    }
    const bool last = done + run >= block;
    ProcessContext sub = context;
    sub.master_pos = t;
    sub.island_pos = context.island_pos + done;
    sub.input_clock = context.input_clock + done;
    sub.block_offset = context.block_offset + done;
    sub.num_samples = run;
    // The gate line: this run's stretch of the parent's (g0, g1). The
    // block's own endpoints pass through exactly.
    const float gate_span = context.gate_g1 - context.gate_g0;
    if (done > 0) {
      sub.gate_g0 =
          context.gate_g0 + gate_span * ((float)done / (float)block);
    }
    if (!last) {
      sub.gate_g1 =
          context.gate_g0 + gate_span * ((float)(done + run) / (float)block);
    }
    // The live MIDI: the events that fall in this run, re-based to its
    // first sample. The first run also takes anything stamped before
    // the block and the last anything stamped past it, so every event
    // is delivered exactly once.
    if (has_midi) {
      midi_slice_.clear();
      for (const auto event : *context.live_midi) {
        const int offset = event.samplePosition;
        if (offset >= done + run && !last) break;  // sorted by position
        if (offset < done && done > 0) continue;
        midi_slice_.addEvent(event.data, event.numBytes, offset - done);
      }
      sub.live_midi = &midi_slice_;
    }
    body(run_channels, run_channel_count, sub, facts, at, seam);
    done += run;
  } while (done < block);
}

ProcessContext StackNode::childContext(const ProcessContext& context,
                                       const ScopeFacts& facts,
                                       const timing::InnerAt& at,
                                       const RunSeam& seam) const {
  ProcessContext child_context = context;
  child_context.seam = seam.w;
  child_context.seam_ghost = seam.ghost;
  const timing::TimeMap& map = facts.map;
  const int64_t O = facts.origin;

  // Children hear O + inner(t): the render equation (timing::innerAt)
  // from this stack's origin, under the fold timing::stackFold chose. A
  // windowed group of mics recorded as one take therefore renders
  // exactly as each mic windowed alone (the content-frame law).
  child_context.master_pos = O + at.inner;
  // A one-shot's rest: the children still render, so their racks, live
  // input and gates run on and tails ring (AudioNode::gateEndpoints),
  // but every leaf's content is silence. Content a context above has
  // already silenced keeps that context's reason
  // (ProcessContext::resting).
  if (at.rest && !child_context.content_silent) {
    child_context.content_silent = true;
    child_context.resting = true;
  }
  // Mic alignment bypassed here or above: the members read unaligned
  // (docs/mic_align.md §2.2).
  if (align_bypassed_.load()) child_context.align_bypassed = true;
  if (map.active()) {
    const int64_t a0 = map.mapOffset(0);
    // The map facts through-map arm math runs against
    // (ProcessContext::map).
    child_context.map = map;
    child_context.map_origin = O;
    child_context.map_heard_top = O + a0;
    // The child frame's cycle top: where the map lands at heard phase 0.
    child_context.frame_top = O + a0;
  }

  child_context.context_cycle = facts.child_cycle;

  // CUE STEPS (S11, S20–S22; sequencer.md §3, §13). A cued visit
  // re-bases the subtree's received frame to the visit top: children
  // hear O + (songRel − visitStart), layered UNDER any authored or
  // audition map (S9: the map selects SONG positions; the cue maps
  // song positions to CONTENT positions). The child frame's cycle top
  // is this stack's origin again, so a nested song-stack restarts from
  // its own top on every entrance. forEachSeamRun cuts at visit bounds,
  // so the visit is constant here; the gate lookup is unaffected
  // (renderChildren reads the song position from `at`).
  if (const Sequence* seq = facts.seq; seq != nullptr && seq->any_cue) {
    const int64_t srel = seq->fold(at.inner);
    // By VISIT (§14): a step the program revisits re-bases on every
    // entrance.
    const int k = seq->visitAt(srel);
    if (seq->cueOfVisit(k)) {
      const int64_t step_len = seq->visitLen(k);
      child_context.master_pos = O + (srel - seq->bounds[k]);
      child_context.frame_top = O;
      // Record INTO a cued step (S21): through-map arm math places the
      // take at context.map's inner positions, so the audition map is
      // composed with the cue and the take lands where cue playback
      // reads it, [0, stepLen). Only the audition aimed at THIS step
      // composes; an authored multi-step window over cued steps is
      // refused at arm.
      if (auditionStep() == seq->visit_step[k] && child_context.map.active() &&
          step_len > 0) {
        child_context.map = timing::TimeMap::single(0, step_len);
      }
    }
  }
  return child_context;
}

void StackNode::control(const float* const* input_channels,
                        int num_input_channels, const ProcessContext& context) {
  jassert(context.snap != nullptr && context.island != nullptr);
  adoptOriginGate(context);
  forEachSeamRun(input_channels, num_input_channels, context,
                 [this](const float* const* ins, int input_count,
                        const ProcessContext& sub, const ScopeFacts& facts,
                        const timing::InnerAt& at, const RunSeam& seam) {
                   controlChildren(ins, input_count, sub, facts, at, seam);
                 });
}

void StackNode::controlChildren(const float* const* input_channels,
                                int num_input_channels,
                                const ProcessContext& context,
                                const ScopeFacts& facts,
                                const timing::InnerAt& at,
                                const RunSeam& seam) {
  ProcessContext child_context = childContext(context, facts, at, seam);
  const ChildView kids = childView(context);
  const int child_count = kids.count();

  for (int k = 0; k < child_count; ++k) {
    child_context.self = kids.entryAt(k);
    child_context.context_cycle = childCycle(*kids.nodeAt(k), facts);
    kids.nodeAt(k)->control(input_channels, num_input_channels, child_context);
  }
}

void StackNode::render(float* const* output_channels, int num_output_channels,
                       const ProcessContext& context) const {
  jassert(context.snap != nullptr && context.island != nullptr);
  forEachSeamRun(output_channels, num_output_channels, context,
                 [this](float* const* outs, int output_count,
                        const ProcessContext& sub, const ScopeFacts& facts,
                        const timing::InnerAt& at, const RunSeam& seam) {
                   renderChildren(outs, output_count, sub, facts, at, seam);
                 });
}

void StackNode::renderChildren(float* const* output_channels,
                               int num_output_channels,
                               const ProcessContext& context,
                               const ScopeFacts& facts,
                               const timing::InnerAt& at,
                               const RunSeam& seam) const {
  // Guard for atypical block sizes/channel counts. At normal sizes the
  // buffer was preallocated in the constructor and this never triggers.
  if (mix_buffer.getNumSamples() < context.num_samples ||
      mix_buffer.getNumChannels() < num_output_channels) {
    mix_buffer.setSize(num_output_channels, context.num_samples,
                       /*keepExistingContent=*/false, /*clearExtraSpace=*/true,
                       /*avoidReallocating=*/true);
  }

  ProcessContext child_context = childContext(context, facts, at, seam);

  // The window phase fraction for the UI (AudioNode::playhead_pos).
  {
    const int64_t p = facts.map.period();
    const bool sounding = facts.map.active() && p > 0 && !at.rest;
    playhead_pos.store(sounding ? (double)at.h / (double)p : 0.0);
  }

  const ChildView kids = childView(context);
  const int child_count = kids.count();

  // With the rack live, the gate below unity or the output stage off
  // unity, the children sum into the accumulator first, so the gate
  // (AudioNode::gateEndpoints, on the dry sum), the rack and the
  // output-stage gains act on the GROUP's signal. The accumulator is
  // stereo: children may render panned or stereo signals, and folding
  // channel 0 alone would collapse their image. The children render
  // whatever the gate says.
  const float group_pan = pan.load();
  const bool muted = is_muted.load();
  float gate_g0 = 1.0f, gate_g1 = 1.0f;
  gateEndpoints(context, !muted, gate_g0, gate_g1);
  const bool gate_unity = gate_g0 >= 1.0f && gate_g1 >= 1.0f;
  const float group_gain = gain.load();
  const bool use_fx = fxIsLive();
  const bool use_accum =
      use_fx || !gate_unity || group_pan != 0.0f || group_gain != 1.0f;
  const int accum_ch = std::min(2, std::max(1, num_output_channels));
  if (use_accum) {
    if (fx_accum_.getNumSamples() < context.num_samples ||
        fx_accum_.getNumChannels() < accum_ch) {
      fx_accum_.setSize(accum_ch, context.num_samples,
                        /*keepExistingContent=*/false,
                        /*clearExtraSpace=*/true, /*avoidReallocating=*/true);
    }
    // Only this run's samples: the buffers are preallocated far past a
    // run, and nothing beyond num_samples is read.
    fx_accum_.clear(0, context.num_samples);
  }

  // THE SOURCE TRIM (docs/master_bus.md §3): with an enabled Finish on
  // this rack, each child renders into its own trim slot and joins the
  // sum delayed and under its own gain (sumTrimmed). A stack the trim
  // cannot serve whole — past the slot bound, a wider device, a block
  // past the ceiling — sums as ever: untrimmed AND undelayed, so the
  // children never part in time.
  dsp::FinishSlot* const finish = use_fx ? fxChain()->liveFinish() : nullptr;
  bool trim = finish != nullptr && child_count > 0 &&
              child_count <= dsp::kMaxTrimChildren &&
              num_output_channels >= 1 && num_output_channels <= 2 &&
              context.num_samples <= kMaxBlockSamples;
  for (int k = 0; trim && k < child_count; ++k)
    trim = trim_slots_[(size_t)k].load() != nullptr;
  if (finish != nullptr) finish->source_trim_live.store(trim);
  if (trim != trim_live_) {
    trim_live_ = trim;
    for (int k = 0; k < child_count; ++k) {
      if (trim) {
        // Coming on: every line starts silent (the occupant check).
        if (auto* slot = trim_slots_[(size_t)k].load()) slot->occupant = nullptr;
      } else {
        kids.nodeAt(k)->source_trim_db.store(0.0f);
      }
    }
  }

  // THE SEQUENCE GATES (sequencer.md §1): per child, the dry-gain
  // endpoints for this run — exact, because forEachSeamRun cut the
  // block at envelope corners. The lookup runs at the SONG position
  // (`at.inner`, what the splitter cut with), not at
  // child_context.master_pos: a cue re-base moves the child clock to
  // the song top, but a child gated off in a cued step is off in THAT
  // step, not in step 0.
  const Sequence* seq = facts.seq;
  const int64_t gate_fade = Sequence::fadeSamples(context.sample_rate);
  const int64_t seq_rel0 = seq != nullptr ? seq->fold(at.inner) : 0;

  for (int k = 0; k < child_count; ++k) {
    const AudioNode* child = kids.nodeAt(k);
    if (!trim) mix_buffer.clear(0, context.num_samples);

    if (seq != nullptr) {
      const StepMask m = seq->maskFor(child->getUuid());
      child_context.gate_g0 = seq->gainAt(m, seq_rel0, gate_fade);
      child_context.gate_g1 =
          seq->gainAt(m, seq_rel0 + context.num_samples, gate_fade);
    } else if (facts.live != nullptr) {
      const LiveGates::Row* row = facts.live->rowFor(child->getUuid());
      const int64_t t = context.master_pos;
      child_context.gate_g0 = facts.live->gainAt(row, t, gate_fade);
      child_context.gate_g1 =
          facts.live->gainAt(row, t + context.num_samples, gate_fade);
    } else {
      child_context.gate_g0 = 1.0f;
      child_context.gate_g1 = 1.0f;
    }

    child_context.self = kids.entryAt(k);
    child_context.context_cycle = childCycle(*child, facts);
    if (trim) {
      dsp::TrimSlot* slot = trim_slots_[(size_t)k].load();
      float* slab[2] = {slot->channel(0), slot->channel(1)};
      for (int ch = 0; ch < num_output_channels; ++ch)
        juce::FloatVectorOperations::clear(slab[ch], context.num_samples);
      child->render(slab, num_output_channels, child_context);
      continue;
    }
    child->render(mix_buffer.getArrayOfWritePointers(), num_output_channels,
                  child_context);

    if (use_accum) {
      for (int ch = 0; ch < accum_ch; ++ch) {
        fx_accum_.addFrom(ch, 0, mix_buffer.getReadPointer(ch),
                          context.num_samples);
      }
      continue;
    }

    for (int ch = 0; ch < num_output_channels; ++ch) {
      if (output_channels[ch] != nullptr && ch < mix_buffer.getNumChannels()) {
        juce::FloatVectorOperations::add(output_channels[ch],
                                         mix_buffer.getReadPointer(ch),
                                         context.num_samples);
      }
    }
  }

  if (trim) sumTrimmed(kids, child_count, num_output_channels, context, *finish);

  if (use_accum) {
    if (!gate_unity) {
      for (int ch = 0; ch < accum_ch; ++ch) {
        fx_accum_.applyGainRamp(ch, 0, context.num_samples, gate_g0, gate_g1);
      }
    }
    if (use_fx) {
      // An armed group's chain takes the run's live MIDI (liveMidiFor).
      if (accum_ch >= 2) {
        fxProcess(fx_accum_.getWritePointer(0), fx_accum_.getWritePointer(1),
                  context.num_samples, /*stereo_in=*/true, liveMidiFor(context),
                  clockOf(context));
      } else {
        // Mono device: no right buffer — a promoting chain folds back
        // to mono internally (FxChain::run).
        fxProcess(fx_accum_.getWritePointer(0), nullptr, context.num_samples,
                  /*stereo_in=*/false, liveMidiFor(context), clockOf(context));
      }
    }
    // The accumulator is a stereo pair on a stereo device, else mono.
    sumOutputStage(output_channels, num_output_channels,
                   fx_accum_.getReadPointer(0),
                   accum_ch >= 2 ? fx_accum_.getReadPointer(1) : nullptr,
                   context.num_samples, group_pan, group_gain);
  }
}

void StackNode::sumTrimmed(const ChildView& kids, int child_count,
                           int channels, const ProcessContext& context,
                           const dsp::FinishSlot& finish) const {
  const int n = context.num_samples;
  const int window = dsp::FxFinish::lookaheadWindow(context.sample_rate);
  const float ceiling = finish.finish.trimCeiling();
  // The trim's depth follows the amount; at 0 the children are only
  // delayed (the latency does not move with the dial).
  const float floor_gain = std::pow(
      10.0f, -dsp::FxFinish::kTrimDepthDb * finish.finish.amount.load() / 20.0f);
  const bool solving = floor_gain < 1.0f;

  std::array<dsp::TrimSlot*, dsp::kMaxTrimChildren> slots;
  std::array<float, dsp::kMaxTrimChildren> least;
  for (int k = 0; k < child_count; ++k) {
    dsp::TrimSlot* slot = trim_slots_[(size_t)k].load();
    const AudioNode* child = kids.nodeAt(k);
    // A new child at this index, the trim coming on, or the rate
    // moving: the slot starts over.
    if (slot->occupant != child || slot->gain.delay() != window - 1)
      slot->reset(child, window, context.sample_rate);
    slots[(size_t)k] = slot;
    least[(size_t)k] = 1.0f;
  }

  const bool pair = channels >= 2;
  float* const out_l = fx_accum_.getWritePointer(0);
  float* const out_r = pair ? fx_accum_.getWritePointer(1) : nullptr;
  std::array<float, dsp::kMaxTrimChildren> x, target;
  for (int i = 0; i < n; ++i) {
    for (int k = 0; k < child_count; ++k) target[(size_t)k] = 1.0f;
    if (solving) {
      for (int ch = 0; ch < channels; ++ch) {
        float sum = 0.0f;
        for (int k = 0; k < child_count; ++k) {
          x[(size_t)k] = slots[(size_t)k]->channel(ch)[i];
          sum += x[(size_t)k];
        }
        if (std::abs(sum) > ceiling) {
          dsp::solveSourceTrim(x.data(), child_count, sum, ceiling, floor_gain,
                               target.data());
        }
      }
    }
    // One gain per child, both channels: its image does not move.
    for (int k = 0; k < child_count; ++k) {
      dsp::TrimSlot& slot = *slots[(size_t)k];
      const float g = slot.gain.step(target[(size_t)k]);
      if (g < least[(size_t)k]) least[(size_t)k] = g;
      out_l[i] += slot.delayed(0) * g;
      if (pair) out_r[i] += slot.delayed(1) * g;
      slot.push(slot.channel(0)[i], pair ? slot.channel(1)[i] : 0.0f);
    }
  }

  // Each child's reduction, falling slowly so a poll sees a transient.
  const float fall = 12.0f * (float)n / (float)context.sample_rate;
  for (int k = 0; k < child_count; ++k) {
    dsp::TrimSlot& slot = *slots[(size_t)k];
    const float db =
        least[(size_t)k] < 1.0f ? -20.0f * std::log10(least[(size_t)k]) : 0.0f;
    slot.shown_db = std::max(db, slot.shown_db - fall);
    kids.nodeAt(k)->source_trim_db.store(slot.shown_db);
  }
}

AudioNode* StackNode::findByUuid(const juce::String& uuid) {
  if (getUuid() == uuid) return this;

  for (const auto& child : children) {
    if (auto* found = child->findByUuid(uuid)) return found;
  }

  return nullptr;
}

bool StackNode::isArmedOrRecording() const {
  const auto& kids = children;  // message thread: ownership vector
  for (const auto& child : kids) {
    if (child->isArmedOrRecording()) return true;
  }
  return false;
}

}  // namespace celestrian
