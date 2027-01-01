// AudioEngine — SEQUENCER RECORD (station.md §3, sequencer.md §17):
// performing on a stack's pads writes its song. setSequenceRecord is the
// switch, pressPad the performance, writeTakeStep the step a take opens,
// playSequence the press that hears the song from its top. Message
// thread only.
//
// THE CLOCK IS THE SONG POSITION. While a song is written the stack's
// clock, read from its frame origin, IS the place in the song being
// written: a part performed at clock t lies t − origin into it, so the
// song from its top renders the performance again. Going back to a song
// to write on breaks that identity, so Record restores it by seeking the
// island a whole number of its cycles, which nobody hears.
//
// WHAT SOUNDS is the stack's live gates (live_song.h), published ahead of
// the bar line they land on. The stored song only records them: its last
// step is live, and tick lets it grow a bar at a time.

#include <algorithm>

#include "../audio_engine.h"
#include "../clip_node.h"
#include "../heard_index.h"
#include "../live_song.h"
#include "../period_law.h"
#include "../stack_node.h"
#include "../timing.h"
#include "edit_internal.h"
#include "engine_internal.h"

namespace {
using celestrian::AudioNode;
using celestrian::ClipNode;
using celestrian::Edit;
using celestrian::LiveGates;
using celestrian::Sequence;
using celestrian::SongRecord;
using celestrian::StackNode;
using celestrian::engine_internal::countCommittedClips;
using celestrian::engine_internal::forEachStack;
using celestrian::engine_internal::nearestAncestor;
using celestrian::timing::posMod;
namespace heard = celestrian::heard;

/** The most a song is lengthened, in bars, so that its loops come round
 * to where they stand as Record goes on. An island whose cycle is longer
 * takes the jump in phase instead. */
constexpr int64_t kMaxPhraseBars = 64;

bool refuse(const char* verb, const juce::String& why) {
  juce::Logger::writeToLog("AudioEngine::" + juce::String(verb) +
                           " refused - " + why);
  return false;
}

/** The first bar line at or after song position `p`. */
int64_t lineAtOrAfter(int64_t p, int64_t q) { return p + posMod(-p, q); }

/** Why `stack` cannot be performed on: its clock has to be the island's,
 * running straight on (the file header). Null = it can. */
const char* cannotPerform(const StackNode& stack) {
  if (stack.periodFromContext()) return "a one-shot group plays no song";
  if (!stack.isLoopWindowBypassed() &&
      celestrian::engine_internal::storesGeometry(stack)) {
    return "a loop region is on over it (bypass the region first)";
  }
  const auto remaps_time = [](const AudioNode& a) {
    const auto* above = dynamic_cast<const StackNode*>(&a);
    const Sequence* song = above != nullptr ? above->activeSequence() : nullptr;
    return a.isLoopWindowActive() || a.periodFromContext() ||
           (song != nullptr && song->any_cue);
  };
  if (nearestAncestor(stack, remaps_time) != nullptr) {
    return "a loop region, a one-shot or a cued song encloses it";
  }
  return nullptr;
}

std::unique_ptr<Sequence> copyOf(const StackNode& stack) {
  return std::make_unique<Sequence>(*stack.sequencePtr());
}
}  // namespace

StackNode* AudioEngine::performer() const {
  StackNode* found = nullptr;
  forEachStack(*root_node, [&](StackNode& stack) {
    if (stack.songRecord() != SongRecord::OFF) found = &stack;
  });
  return found;
}

int64_t AudioEngine::songClockOf(const StackNode& stack, int64_t clock) const {
  const heard::Received received = heard::receivedAt(stack, clock, rootScope());
  return received.clock - heard::frameOriginOf(stack, received.scope);
}

void AudioEngine::installLiveGates(StackNode& stack, const LiveGates* fresh) {
  if (const LiveGates* old = stack.exchangeLiveGates(fresh)) {
    retire([old] { delete old; });
  }
}

void AudioEngine::endLiveSong(StackNode& stack) {
  stack.setSongRecord(SongRecord::OFF);
  installLiveGates(stack, nullptr);
}

bool AudioEngine::yieldLiveSong(const AudioNode* node, const char* verb) {
  StackNode* stack = performer();
  if (stack == nullptr || node == nullptr) return true;
  const auto is_node = [node](const AudioNode& a) { return &a == node; };
  if (stack != node && nearestAncestor(*stack, is_node) == nullptr) return true;
  if (stack->songRecord() != SongRecord::HOLDING) {
    return refuse(verb, "the song is being written (switch Record off first)");
  }
  endLiveSong(*stack);
  return true;
}

bool AudioEngine::yieldToNewQ(const char* verb) {
  // A new Q moves the lines and the lengths a song on air is played
  // against. One still waiting for its first take has neither.
  const StackNode* stack = performer();
  return stack == nullptr || stack->songRecord() == SongRecord::WAITING ||
         yieldLiveSong(root_node.get(), verb);
}

// --- What sounds --------------------------------------------------------

std::map<juce::String, bool> AudioEngine::soundingNow(
    const StackNode& stack) const {
  std::map<juce::String, bool> out;
  const heard::Received received =
      heard::receivedAt(stack, global_transport_pos.load(), rootScope());
  const LiveGates* live = stack.liveGates();
  const Sequence* song = stack.activeSequence();
  const int step = song != nullptr
                       ? song->stepAt(heard::songPositionAt(stack, received))
                       : -1;
  for (const auto& child : stack.ownedChildren()) {
    const juce::String& uuid = child->getUuid();
    out[uuid] = live != nullptr   ? live->onAt(uuid, received.clock)
                : song != nullptr ? song->on(song->maskFor(uuid), step)
                                  : true;
  }
  return out;
}

void AudioEngine::airLastStep(StackNode& stack,
                              const std::map<juce::String, bool>& sounding) {
  const Sequence& song = *stack.sequencePtr();
  const int64_t q = root_node->getQuantum();
  const int64_t clock = global_transport_pos.load();
  const int64_t now = songClockOf(stack, clock);
  // THE LEAD: a gate published now is heard two blocks on at the earliest
  // (one may be in flight), and its fade has to fit before the line. A
  // press nearer the line than that lands on the line in the song, and
  // that much late in the room.
  const int64_t lead = Sequence::fadeSamples(currentSampleRateOrFallback()) +
                       2 * (int64_t)largest_block_samples_.load();
  const int64_t start = song.lastStart();
  const int64_t line = start + lead >= now ? start : lineAtOrAfter(now, q);
  auto* fresh = new LiveGates();
  fresh->from = clock + std::max(line - now, lead);
  const int last = song.numSteps() - 1;
  for (const auto& child : stack.ownedChildren()) {
    LiveGates::Row row;
    row.uuid = child->getUuid();
    const auto was = sounding.find(row.uuid);
    row.before = was == sounding.end() || was->second;
    row.after = song.on(song.maskFor(row.uuid), last);
    if (!row.before || !row.after) fresh->rows.push_back(std::move(row));
  }
  installLiveGates(stack, fresh);
}

void AudioEngine::followLiveSong() {
  // An edit may have taken the performance's ground away: every stack but
  // the one performing is put straight (a group that came back from the
  // undo log still holds the gates it left with), then the song on air is
  // read again.
  if (writing_song_ || composing_ > 0) return;
  forEachStack(*root_node, [&](StackNode& stack) {
    if (stack.songRecord() != SongRecord::OFF &&
        stack.getUuid() != performer_uuid_) {
      endLiveSong(stack);
    }
  });
  StackNode* stack = performer();
  if (stack == nullptr) {
    performer_uuid_ = {};
    return;
  }
  const bool holds_content = countCommittedClips(*stack) > 0;
  const Sequence* song = stack->sequencePtr();
  // Waiting goes on: an imported loop is no take, so it starts no song.
  if (stack->songRecord() == SongRecord::WAITING && song == nullptr) return;
  const int64_t q = root_node->getQuantum();
  const bool waiting = stack->songRecord() == SongRecord::WAITING;
  if (song != nullptr && holds_content && song->isPlainLoop() &&
      !stack->isSequenceBypassed() &&
      !song->steps.back().cue &&                  // what is played on is no cue
      q > 0 && (waiting || q == performed_q_) &&  // an undone Q: new lines
      cannotPerform(*stack) == nullptr) {
    // A redo of the first take brings its song back with it.
    if (waiting) {
      stack->setSongRecord(SongRecord::WRITING);
      performed_q_ = q;
    }
    airLastStep(*stack, soundingNow(*stack));
    return;
  }
  const bool on = stack->songRecord() != SongRecord::HOLDING;
  endLiveSong(*stack);
  // The first take undone: Record is on over an empty stack again.
  if (on && !holds_content && song == nullptr) {
    stack->setSongRecord(SongRecord::WAITING);
  }
}

void AudioEngine::growLiveSong() {
  StackNode* stack = performer();
  if (stack == nullptr) return;
  if (const LiveGates* live = stack->liveGates();
      live != nullptr &&
      global_transport_pos.load() >=
          live->from + Sequence::fadeSamples(currentSampleRateOrFallback())) {
    // Landed: what was coming is what sounds.
    const bool landing = std::any_of(
        live->rows.begin(), live->rows.end(),
        [](const LiveGates::Row& row) { return row.before != row.after; });
    if (landing) {
      auto* settled = new LiveGates(*live);
      for (auto& row : settled->rows) row.before = row.after;
      installLiveGates(*stack, settled);
    }
  }
  if (stack->songRecord() != SongRecord::WRITING || !is_playing_global.load())
    return;
  // THE LIVE STEP GROWS with the clock: always whole bars, the one in
  // progress included. Time passing is no edit, so nothing is logged.
  const int64_t q = root_node->getQuantum();
  const int64_t now = songClockOf(*stack, global_transport_pos.load());
  const int64_t start = stack->sequencePtr()->lastStart();
  setLiveLength(*stack, now - posMod(now, q) + q - start);
}

void AudioEngine::setLiveLength(StackNode& stack, int64_t length) {
  const int64_t want = std::max(length, root_node->getQuantum());
  if (stack.sequencePtr()->steps.back().len == want) return;
  auto song = copyOf(stack);
  song->setLastLength(want);
  celestrian::engine_internal::installSequence(*this, stack, song.release());
  markSessionDirty();
}

// --- The switch ---------------------------------------------------------

bool AudioEngine::setSequenceRecord(const juce::String& uuid, bool on,
                                    std::optional<int64_t> zero) {
  constexpr const char* kVerb = "setSequenceRecord";
  auto* stack = dynamic_cast<StackNode*>(findNodeByUuid(uuid));
  if (stack == nullptr) return refuse(kVerb, "target is not a stack");
  reconcileTakes();
  // Not under a take, either way: going on may move the clock it is
  // played against, and going off would close the song before its step.
  if (refusedUnderLiveTake(kVerb)) return false;
  const SongRecord state = stack->songRecord();
  const bool is_on =
      state == SongRecord::WAITING || state == SongRecord::WRITING;
  if (on == is_on) return false;
  if (!on) {
    if (state == SongRecord::WAITING) {
      endLiveSong(*stack);
    } else {
      closeLiveSong(*stack);
    }
    return true;
  }
  if (StackNode* other = performer(); other != nullptr && other != stack) {
    if (other->songRecord() != SongRecord::HOLDING) {
      return refuse(kVerb, "another song is being written");
    }
    endLiveSong(*other);
  }
  if (const char* why = cannotPerform(*stack)) return refuse(kVerb, why);
  const Sequence* song = stack->sequencePtr();
  if (countCommittedClips(*stack) == 0) {
    if (song != nullptr) {
      return refuse(kVerb,
                    "the song was written before any take (clear it, or "
                    "record a take first)");
    }
    performer_uuid_ = uuid;
    stack->setSongRecord(SongRecord::WAITING);
    return true;
  }
  if (song != nullptr && !song->isPlainLoop()) {
    return refuse(kVerb,
                  "the song's steps have arrows (Record goes on from the "
                  "end of a plain song)");
  }
  if (song != nullptr && song->steps.back().cue &&
      song->numSteps() >= Sequence::kMaxSteps) {
    // What is played on is no cue, so it takes a step of its own.
    return refuse(kVerb, "the song ends in a cued step and is full");
  }
  startLiveSong(*stack, zero);
  return true;
}

void AudioEngine::startLiveSong(StackNode& stack, std::optional<int64_t> zero) {
  const juce::String uuid = stack.getUuid();
  const int64_t q = root_node->getQuantum();
  const auto sounding = soundingNow(stack);
  if (stack.isSequenceBypassed()) toggleSequence(uuid);

  // THE TOP the song is measured from: the stack's frame origin — for a
  // root with no song yet, the zero its view has seated (setSequence).
  const int64_t clock = global_transport_pos.load();
  const bool anchors_root = &stack == root_node.get() && !stack.isAnchored();
  int64_t top = clock - songClockOf(stack, clock);
  if (anchors_root) {
    const int64_t island_zero = root_node->getZero();
    const int64_t seated = zero.value_or(island_zero);
    top = seated - posMod(seated - island_zero, q);
  }
  // WHERE THE LOOPS STAND: the clock the children receive, through a step
  // audition or a cue as well.
  const int64_t phase =
      heard::receivedAt(*stack.ownedChildren().front(), clock, rootScope())
          .clock -
      top;

  // On air: the jam, gated as the stack sounded a moment ago.
  const bool was_holding = stack.songRecord() == SongRecord::HOLDING;
  writing_song_ = true;
  stack.setAuditionStep(-1);
  auto* gates = new LiveGates();
  gates->from = INT64_MAX / 2;
  for (const auto& [child, is_on] : sounding) {
    if (!is_on) gates->rows.push_back({child, false, false});
  }
  installLiveGates(stack, gates);
  stack.setSongRecord(SongRecord::WRITING);
  performer_uuid_ = uuid;
  performed_q_ = q;

  // WRITING GOES ON FROM THE SONG'S END: the next bar line is the first
  // place at or after it where the loops stand as they will then. What
  // lies between is the last step's, played on.
  const bool playing = is_playing_global.load();
  const int64_t length =
      stack.sequencePtr() != nullptr ? stack.sequencePtr()->total : 0;
  const int64_t cycle = calculateEffectiveCycleLength();
  const int64_t until = playing ? posMod(-phase, q) : 0;
  int64_t place = length;
  if (playing && cycle > 0) {
    const int64_t extra = posMod(phase + until - length, cycle);
    if (extra <= kMaxPhraseBars * q) place += extra;
  }
  // The advance lands the clock there; `top` rides it (seekTransport).
  const int64_t advance = (place - until) - (clock - top);
  seekIsland(advance);
  if (!playing) is_playing_global = true;
  juce::Logger::writeToLog("AudioEngine: writing the song of " +
                           stack.getName() + " from " + juce::String(place) +
                           (was_holding ? " (went on)" : ""));

  // THE LIVE STEP: a new song's first one, from its top; the last one of
  // a song there is, unless it is cued — what is played now is not.
  const Sequence* old = stack.sequencePtr();
  if (old == nullptr || old->steps.back().cue) {
    Edit e(Edit::Kind::Sequence);
    e.uuid = uuid;
    if (old == nullptr) {
      e.seq = std::make_unique<Sequence>();
      Sequence::Step first;
      first.len = q;
      e.seq->steps.push_back(std::move(first));
      for (const auto& [child, is_on] : sounding) {
        if (!is_on) e.seq->rowOf(child).mask.set(0, false);
      }
      e.seq->finalize();
    } else {
      e.seq = copyOf(stack);
      e.seq->openStepAt(length, q);
    }
    if (anchors_root) {
      Edit::AnchorRider rider;
      rider.uuid = uuid;
      rider.anchored = true;
      rider.origin = top - advance;
      e.anchors.push_back(std::move(rider));
    }
    record(std::move(e));
  }
  writing_song_ = false;
  growLiveSong();
  airLastStep(stack, sounding);
}

void AudioEngine::closeLiveSong(StackNode& stack) {
  // The last step ends on the bar line ahead, and what sounds goes on
  // sounding (Q-S4: nothing silences the output).
  const int64_t q = root_node->getQuantum();
  const int64_t start = stack.sequencePtr()->lastStart();
  const int64_t now = songClockOf(stack, global_transport_pos.load());
  setLiveLength(stack, lineAtOrAfter(now, q) - start);
  stack.setSongRecord(SongRecord::HOLDING);
}

// --- The performance ----------------------------------------------------

bool AudioEngine::pressPad(const juce::String& uuid, const juce::String& child,
                           bool on) {
  constexpr const char* kVerb = "pressPad";
  reconcileTakes();
  auto* stack = dynamic_cast<StackNode*>(findNodeByUuid(uuid));
  if (stack == nullptr) return refuse(kVerb, "target is not a stack");
  if (stack->songRecord() != SongRecord::WRITING) {
    return refuse(kVerb, "the song is not being written");
  }
  const auto& kids = stack->ownedChildren();
  if (std::none_of(kids.begin(), kids.end(),
                   [&](const auto& kid) { return kid->getUuid() == child; })) {
    return refuse(kVerb, child + " is no direct child of the stack");
  }
  const Sequence& now = *stack->sequencePtr();
  if (now.on(now.maskFor(child), now.numSteps() - 1) == on) return false;

  // ONE LINE, ONE STEP (Q-S2): the press lands on the next bar line. A
  // step already opened there takes it; else the live one ends there.
  const int64_t q = root_node->getQuantum();
  const int64_t place = songClockOf(*stack, global_transport_pos.load());
  const int64_t line = std::max(lineAtOrAfter(place, q), now.lastStart());
  auto song = copyOf(*stack);
  const int step = song->openStepAt(line, q);
  if (step < 0) {
    return refuse(kVerb, "the song holds no more than " +
                             juce::String(Sequence::kMaxSteps) + " steps");
  }
  song->rowOf(child).mask.set(step, on);
  // Pressed back before the line: no step.
  if (step > 0 && song->lastStart() >= place &&
      song->steps.back().name.isEmpty() && !song->cueAt(step - 1) &&
      song->sameGates(step, step - 1)) {
    song->steps.pop_back();
    song->finalize();
  }
  Edit e(Edit::Kind::Sequence);
  e.uuid = uuid;
  e.seq = std::move(song);
  // THROUGH THE LIVE-TAKE GATE (S26): the gate keeps the frame a take is
  // played against, and the frame of a stack on air is the jam's whatever
  // its song says. So a pad pressed under a take lands on its line.
  e.performed = true;
  Edit inverse = applyEdit(std::move(e));
  if (inverse.kind == Edit::Kind::Nop) return false;
  pushUndo(std::move(inverse));
  return true;
}

void AudioEngine::writeTakeStep(const juce::String& uuid,
                                const std::vector<ClipNode*>& committed) {
  auto* stack = dynamic_cast<StackNode*>(findNodeByUuid(uuid));
  if (stack == nullptr || committed.empty()) return;
  const SongRecord state = stack->songRecord();
  if (state != SongRecord::WAITING && state != SongRecord::WRITING) return;
  // THE TRACKS THE TAKE BROUGHT: the stack's direct children that hold
  // this take and nothing else. A gate covers a whole child, so a take
  // inside a group that was already playing opens no step.
  std::vector<const AudioNode*> brought;
  for (const ClipNode* clip : committed) {
    const AudioNode* child = clip;
    while (child != nullptr && child->getParent() != stack) {
      child = child->getParent();
    }
    if (child == nullptr ||
        std::find(brought.begin(), brought.end(), child) != brought.end()) {
      continue;
    }
    const auto within = std::count_if(
        committed.begin(), committed.end(), [child](const ClipNode* c) {
          return celestrian::edit_internal::isWithin(c, child);
        });
    if (countCommittedClips(*child) == (int)within) brought.push_back(child);
  }
  if (brought.empty()) {
    juce::Logger::writeToLog(
        "AudioEngine: the take opened no step (it lies in a group that was "
        "already in the song)");
    return;
  }
  const int64_t q = root_node->getQuantum();
  const int64_t began = committed.front()->origin_samples.load();
  Edit e(Edit::Kind::Sequence);
  e.uuid = uuid;
  e.performed = true;
  if (stack->sequencePtr() == nullptr) {
    // THE FIRST TAKE starts the song: its top is the song's.
    e.seq = std::make_unique<Sequence>();
    Sequence::Step first;
    first.len = q;
    e.seq->steps.push_back(std::move(first));
    e.seq->finalize();
    if (stack == root_node.get()) {
      Edit::AnchorRider rider;
      rider.uuid = uuid;
      rider.anchored = true;
      rider.origin = began;
      e.anchors.push_back(std::move(rider));
    }
    stack->setSongRecord(SongRecord::WRITING);
    performed_q_ = q;
  } else {
    e.seq = copyOf(*stack);
    const int64_t clock = global_transport_pos.load();
    const int64_t place = songClockOf(*stack, clock) - (clock - began);
    // ON FROM ITS STEP, whatever its empty track's pad said before the
    // take; a pad pressed for the track while it recorded stands, on the
    // steps after.
    const int step = e.seq->openStepAt(place, q);
    if (step < 0) {
      juce::Logger::writeToLog(
          "AudioEngine: the take opened no step (the "
          "song is full)");
      return;
    }
    for (const AudioNode* child : brought) {
      Sequence::GateRow& row = e.seq->rowOf(child->getUuid());
      for (int i = 0; i < step; ++i) row.mask.set(i, false);
      for (int i = step; i < e.seq->numSteps() && !row.mask.test(i); ++i)
        row.mask.set(i, true);
    }
  }
  Edit inverse = applyEdit(std::move(e));
  if (inverse.kind == Edit::Kind::Nop) return;
  // One undo takes the take and its step back together (S19).
  if (undo_.empty()) {
    pushUndo(std::move(inverse));
    return;
  }
  inverse.then = std::make_unique<Edit>(std::move(undo_.back()));
  undo_.back() = std::move(inverse);
}

// --- Hearing it ---------------------------------------------------------

bool AudioEngine::playSequence(const juce::String& uuid) {
  constexpr const char* kVerb = "playSequence";
  reconcileTakes();
  auto* stack = dynamic_cast<StackNode*>(findNodeByUuid(uuid));
  if (stack == nullptr) return refuse(kVerb, "target is not a stack");
  if (refusedUnderLiveTake(kVerb)) return false;
  if (stack->sequencePtr() == nullptr || stack->isSequenceBypassed()) {
    return refuse(kVerb, "no song is on");
  }
  if (root_node->getQuantum() <= 0) return refuse(kVerb, "the island is empty");
  if (const char* why = cannotPerform(*stack)) return refuse(kVerb, why);
  if (StackNode* live = performer()) {
    if (live->songRecord() == SongRecord::WRITING) closeLiveSong(*live);
    endLiveSong(*live);
  }
  stack->setAuditionStep(-1);
  seekIsland(-songClockOf(*stack, global_transport_pos.load()));
  is_playing_global = true;
  return true;
}
