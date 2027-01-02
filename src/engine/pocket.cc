// AudioEngine — POCKET (docs/pocket.md, Phase P1): the best loop out of
// a long drum take, set as the node's loop region.
//
//   setPocket       the node fact (pocket.md §2.1), one undoable edit
//   pocketPick      a candidate applied as ONE region edit (§2.2)
//   getPocketReport what the take holds, and the candidates (§7)
//   the auto-pick   when a long FIRST take settles on a lit node (§2.3):
//                   the mono sum is copied on the message thread,
//                   measured and chosen on a worker, and landed at the
//                   next tick — so nothing waits for it (§6) and a take
//                   compacted meanwhile is never read.
//
// The measurement is the pure module (dsp/pocket.h); nothing here runs
// on the audio thread. A measurement is cached per node and judged by
// the take it was measured from, never saved.

#include "../dsp/pocket.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "../audio_engine.h"
#include "../clip_node.h"
#include "../stack_node.h"
#include "engine_internal.h"

namespace pocket = celestrian::dsp::pocket;
using celestrian::AudioNode;
using celestrian::ClipNode;
using celestrian::Edit;
using celestrian::StackNode;

namespace {

/** What a node's take is, as Pocket hears it (pocket.md §3.1): its clips,
 * the frame they share, and everything the mono sum reads. Two equal
 * keys sum to the same signal. */
struct PocketKey {
  struct Member {
    juce::String uuid;
    int take = 0;
    uint64_t content_gen = 0;
    int64_t base = 0;
    int64_t align = 0;
    bool polarity = false;
    float gain = 1.0f;
    const ClipNode* clip = nullptr;  // only for the copy, never compared
  };
  std::vector<Member> members;
  int64_t duration = 0;
  int64_t quantum = 0;
  int company_cells = 1;
  double sample_rate = 0.0;

  bool operator==(const PocketKey& o) const {
    if (members.size() != o.members.size() || duration != o.duration ||
        quantum != o.quantum || company_cells != o.company_cells ||
        sample_rate != o.sample_rate) {
      return false;
    }
    for (size_t i = 0; i < members.size(); ++i) {
      const Member &a = members[i], &b = o.members[i];
      if (a.uuid != b.uuid || a.take != b.take ||
          a.content_gen != b.content_gen || a.base != b.base ||
          a.align != b.align || a.polarity != b.polarity || a.gain != b.gain) {
        return false;
      }
    }
    return true;
  }
};

/** An audio clip holding a committed take. */
bool isAudioTake(const AudioNode& node) {
  const auto* clip = dynamic_cast<const ClipNode*>(&node);
  return clip != nullptr && clip->getIntrinsicDuration() > 0 &&
         clip->contentKind() != ClipNode::ContentKind::Midi &&
         !clip->periodFromContext();
}

/**
 * The take `node` holds as ONE performance (pocket.md §2.3): a single
 * audio clip; or a group whose direct audio clips share one origin and
 * one duration, anchored on that origin so its map addresses their
 * content from its top, with no committed content anywhere else beneath
 * it. On the island's grid: Q set, the take beginning on a Q line and a
 * whole number of Q long. Empty `members` and `why` set otherwise.
 */
PocketKey keyOf(AudioNode& node, const StackNode& root, juce::String& why) {
  PocketKey key;
  std::vector<ClipNode*> clips;
  if (node.getNodeType() == celestrian::NodeType::Clip) {
    if (!isAudioTake(node)) {
      why = "no audio take on " + node.getName();
      return key;
    }
    clips.push_back(static_cast<ClipNode*>(&node));
  } else {
    auto& stack = static_cast<StackNode&>(node);
    for (const auto& child : stack.ownedChildren()) {
      if (child->getNodeType() != celestrian::NodeType::Clip) {
        if (celestrian::engine_internal::countCommittedClips(*child) > 0) {
          why = stack.getName() + " holds a group with content: not one take";
          return key;
        }
        continue;
      }
      if (child->getIntrinsicDuration() <= 0) continue;
      if (!isAudioTake(*child)) {
        why = child->getName() + " is not an audio loop";
        return key;
      }
      if (child->storedMap().n > 0) {
        why = child->getName() + " has its own loop region";
        return key;
      }
      clips.push_back(static_cast<ClipNode*>(child.get()));
    }
    if (clips.empty()) {
      why = "nothing recorded in " + stack.getName();
      return key;
    }
    const int64_t origin = clips[0]->origin_samples.load();
    const int64_t duration = clips[0]->getIntrinsicDuration();
    for (ClipNode* clip : clips) {
      if (clip->origin_samples.load() != origin ||
          clip->getIntrinsicDuration() != duration) {
        why = "the tracks of " + stack.getName() + " are not one take";
        return key;
      }
    }
    if (!stack.isAnchored() || stack.origin_samples.load() != origin) {
      why = stack.getName() + " is not anchored on its take";
      return key;
    }
  }
  const int64_t q = root.getQuantum();
  const int64_t D = clips[0]->getIntrinsicDuration();
  if (q <= 0) {
    why = "no Q yet: Pocket without Q is not built (pocket.md §4)";
    return key;
  }
  if (D % q != 0 ||
      celestrian::timing::posMod(
          clips[0]->origin_samples.load() - root.getZero(), q) != 0) {
    why = "the take is off the Q grid";
    return key;
  }
  // Mic alignment is in force unless the group bypasses it (§3.1).
  const auto* group = dynamic_cast<const StackNode*>(&node);
  const bool unaligned = group != nullptr && group->alignBypassed();
  for (ClipNode* clip : clips) {
    PocketKey::Member m;
    m.uuid = clip->getUuid();
    m.take = clip->activeTake();
    m.content_gen = clip->contentGeneration();
    m.base = clip->getContentBase();
    m.align = unaligned ? 0 : clip->align();
    m.polarity = !unaligned && clip->polarity();
    m.gain = clip->gain.load();
    m.clip = clip;
    key.members.push_back(m);
  }
  key.duration = D;
  key.quantum = q;
  key.sample_rate = clips[0]->getSampleRate();
  const int64_t company = clips[0]->contextCycle();
  key.company_cells = company > q && company % q == 0 ? (int)(company / q) : 1;
  return key;
}

/** The mono sum (§3.1): each track's take — the mid of a stereo one —
 * under its gain, alignment and polarity, read as the clip reads it
 * (`inner + align`, round its loop). Before any rack. */
std::vector<float> monoSum(const PocketKey& key) {
  const int64_t D = key.duration;
  std::vector<float> sum((size_t)D, 0.0f);
  for (const auto& m : key.members) {
    if (m.clip == nullptr) continue;
    const auto& buffer = m.clip->activeContent();
    const int64_t comp_len = m.clip->compCellLength();
    const int64_t comp_off = m.clip->compCellOffset();
    const std::vector<int> comp_cells =
        comp_len > 0 ? m.clip->compCells() : std::vector<int>{};
    if (comp_cells.empty()) {
      const int channels = std::min(2, buffer.getNumChannels());
      if (channels <= 0 || buffer.getNumSamples() < m.base + D) continue;
      const float g = (m.polarity ? -m.gain : m.gain) / (float)channels;
      for (int c = 0; c < channels; ++c) {
        const float* src = buffer.getReadPointer(c) + m.base;
        for (int64_t i = 0; i < D; ++i) {
          const int64_t r = celestrian::timing::posMod(i + m.align, D);
          sum[(size_t)i] += g * src[r];
        }
      }
    } else {
      for (int64_t i = 0; i < D; ++i) {
        const juce::AudioBuffer<float>* buf = &buffer;
        if (i >= comp_off) {
          const int64_t cell = (i - comp_off) / comp_len;
          if (cell >= 0 && cell < (int64_t)comp_cells.size()) {
            const int pick = comp_cells[(size_t)cell];
            if (const auto* taken = m.clip->takeBuffer(pick);
                taken != nullptr && taken->getNumChannels() > 0 &&
                taken->getNumSamples() >= m.base + D) {
              buf = taken;
            }
          }
        }
        const int channels = std::min(2, buf->getNumChannels());
        if (channels <= 0 || buf->getNumSamples() < m.base + D) continue;
        const float g = (m.polarity ? -m.gain : m.gain) / (float)channels;
        const int64_t r = celestrian::timing::posMod(i + m.align, D);
        for (int c = 0; c < channels; ++c) {
          sum[(size_t)i] += g * buf->getReadPointer(c)[m.base + r];
        }
      }
    }
  }
  return sum;
}

/** The length to pick: the asked one, else the node's own, else by
 * default (Q-P11). */
int lengthFor(const pocket::Measurement& m, int asked, int own) {
  if (asked > 0) return asked;
  if (own > 0) return own;
  return pocket::lengthFor(m.quantum, m.sample_rate, m.pattern, m.tuning);
}

celestrian::timing::TimeMap mapOf(const pocket::Candidate& c) {
  celestrian::timing::TimeMap map;
  for (const auto& piece : c.pieces) {
    if (map.n >= celestrian::timing::TimeMap::kMaxSegments) break;
    map.segs[map.n++] = {piece.start, piece.end};
  }
  return map;
}

bool sameSegments(const celestrian::timing::TimeMap& a,
                  const celestrian::timing::TimeMap& b) {
  if (a.n != b.n) return false;
  for (int s = 0; s < a.n; ++s) {
    if (a.segs[s].start != b.segs[s].start || a.segs[s].end != b.segs[s].end) {
      return false;
    }
  }
  return true;
}

/** The tail of a refusal's verdict (pocket.md §3.7). */
const juce::String kLeftAsPlayed =
    juce::String::fromUTF8(" \xe2\x80\x94 left as played");

juce::String utf8(const std::string& s) {
  return juce::String::fromUTF8(s.c_str(), (int)s.size());
}

/** Up to this many candidates per length are kept (pocket.md §5:
 * Another walks them). */
constexpr int kCandidateCount = 8;

}  // namespace

struct AudioEngine::PocketState {
  PocketKey key;
  pocket::Measurement measurement;
  std::map<int, std::vector<pocket::Candidate>> by_length;

  const std::vector<pocket::Candidate>& candidates(int length) {
    auto it = by_length.find(length);
    if (it == by_length.end()) {
      it = by_length
               .emplace(length,
                        pocket::choose(measurement, length, kCandidateCount))
               .first;
    }
    return it->second;
  }
};

struct AudioEngine::PocketJob {
  juce::String uuid;
  int length = 0;  // the node's own when the job began (0 = default)
  // The map stored when the job began (none, or this take's snap-back
  // loop): any user edit before the job lands changes it and wins.
  celestrian::timing::TimeMap expected_map =
      celestrian::timing::TimeMap::none();
  uint64_t session_gen = 0;
  std::shared_ptr<PocketState> state;  // the key on start; all once done
  std::vector<float> sum;
  std::atomic<bool> done{false};
};

std::shared_ptr<AudioEngine::PocketState> AudioEngine::pocketStateOf(
    AudioNode& node, juce::String& why) {
  PocketKey key = keyOf(node, *root_node, why);
  if (key.members.empty()) return nullptr;
  auto it = pocket_cache_.find(node.getUuid());
  if (it != pocket_cache_.end() && it->second->key == key) return it->second;
  auto state = std::make_shared<PocketState>();
  const std::vector<float> sum = monoSum(key);
  pocket::Take take;
  take.samples = sum.data();
  take.sample_count = (int64_t)sum.size();
  take.sample_rate = key.sample_rate;
  take.quantum = key.quantum;
  take.company_cells = key.company_cells;
  state->measurement = pocket::measure(take);
  state->key = std::move(key);
  pocket_cache_[node.getUuid()] = state;
  return state;
}

bool AudioEngine::setPocket(const juce::String& uuid, bool on, int length) {
  AudioNode* node = findNodeByUuid(uuid);
  if (node == nullptr || node == root_node.get()) {
    juce::Logger::writeToLog("AudioEngine::setPocket refused - " + uuid +
                             " is not a track or group");
    return false;
  }
  length = std::clamp(length, 0, pocket::kMaxCells);
  if (node->pocketAuto() == on && node->pocketLength() == length) return false;
  Edit e(Edit::Kind::Pocket);
  e.uuid = uuid;
  e.b1 = on;
  e.i1 = length;
  return record(std::move(e));
}

bool AudioEngine::applyPocketPick(AudioNode& node, PocketState& state,
                                  int index, int length) {
  const pocket::Measurement& m = state.measurement;
  const auto refuse = [&](const juce::String& verdict) {
    node.setPocketVerdict(verdict);
    juce::Logger::writeToLog("AudioEngine::pocketPick refused - " + verdict);
    return false;
  };
  if (m.refusal != pocket::Refusal::NONE) {
    return refuse(utf8(pocket::refusalVerdict(m, length)));
  }
  const auto& candidates = state.candidates(length);
  if (candidates.empty())
    return refuse(utf8(pocket::refusalVerdict(m, length)));
  if (index < 0 || index >= (int)candidates.size()) {
    juce::Logger::writeToLog("AudioEngine::pocketPick refused - no candidate " +
                             juce::String(index));
    return false;
  }
  const pocket::Candidate& c = candidates[(size_t)index];
  const celestrian::timing::TimeMap map = mapOf(c);
  // A pick is whole Qs, so on the definer it is that many bars (Q23): Q
  // stands, and the count is the pick's.
  const int bars = (int)(map.period() / root_node->getQuantum());
  if (!commitMap(node, map, /*live=*/false, c.top, bars)) {
    if (sameSegments(node.storedMap(), map)) {
      if (node.isLoopWindowBypassed()) {
        // Re-picking a bypassed candidate turns the loop window back on.
        if (!toggleLoopWindow(node.getUuid())) return false;
        node.setPocketVerdict(utf8(pocket::verdictOf(m, c)));
        return true;
      }
      // Clear any stale refusal verdict so the UI reads an identity cleanly.
      node.setPocketVerdict(utf8(pocket::verdictOf(m, c)));
    }
    return false;
  }
  node.setPocketVerdict(utf8(pocket::verdictOf(m, c)));
  return true;
}

bool AudioEngine::pocketPick(const juce::String& uuid, int index, int length) {
  if (refusedUnderLiveTake("pocketPick")) return false;
  AudioNode* node = findNodeByUuid(uuid);
  if (node == nullptr || node == root_node.get()) {
    juce::Logger::writeToLog("AudioEngine::pocketPick refused - " + uuid +
                             " is not a track or group");
    return false;
  }
  juce::String why;
  const auto state = pocketStateOf(*node, why);
  if (state == nullptr) {
    node->setPocketVerdict("Pocket: " + why + kLeftAsPlayed);
    juce::Logger::writeToLog("AudioEngine::pocketPick refused - " + why);
    return false;
  }
  return applyPocketPick(
      *node, *state, index,
      lengthFor(state->measurement, length, node->pocketLength()));
}

juce::var AudioEngine::getPocketReport(const juce::String& uuid, int length) {
  AudioNode* node = findNodeByUuid(uuid);
  if (node == nullptr) return {};
  auto* o = new juce::DynamicObject();
  juce::var out(o);
  juce::String why;
  const auto state = pocketStateOf(*node, why);
  if (state == nullptr) {
    o->setProperty("refusal", why);
    return out;
  }
  const pocket::Measurement& m = state->measurement;
  const int len = lengthFor(m, length, node->pocketLength());
  o->setProperty("version", m.version);
  o->setProperty("quantum", (double)m.quantum);
  o->setProperty("cellCount", m.cell_count);
  o->setProperty("pattern", m.pattern);
  o->setProperty("length", len);
  if (m.refusal != pocket::Refusal::NONE) {
    o->setProperty("refusal", utf8(pocket::refusalVerdict(m, len)));
    return out;
  }
  juce::Array<juce::var> cells;
  for (const auto& cell : m.cells) {
    auto* co = new juce::DynamicObject();
    co->setProperty("groove", cell.groove);
    co->setProperty("odd", cell.odd);
    co->setProperty("leanMs", cell.lean_ms);
    co->setProperty("scatterMs", cell.scatter_ms);
    co->setProperty("cost", cell.cost);
    cells.add(juce::var(co));
  }
  o->setProperty("cells", cells);
  juce::Array<juce::var> grooves;
  for (const auto& g : m.grooves) {
    auto* go = new juce::DynamicObject();
    go->setProperty("cellCount", g.cell_count);
    go->setProperty("lineLeanMs", g.line_lean_ms);
    grooves.add(juce::var(go));
  }
  o->setProperty("grooves", grooves);
  const celestrian::timing::TimeMap stored = node->storedMap();
  const bool region_active = !node->isLoopWindowBypassed();
  int playing = -1;
  juce::Array<juce::var> list;
  const auto& candidates = state->candidates(len);
  for (size_t i = 0; i < candidates.size(); ++i) {
    const pocket::Candidate& c = candidates[i];
    if (region_active && playing < 0 && sameSegments(mapOf(c), stored)) {
      playing = (int)i;
    }
    auto* co = new juce::DynamicObject();
    juce::Array<juce::var> cs, pieces, seams;
    for (int cell : c.cells) cs.add(cell);
    for (const auto& p : c.pieces) {
      pieces.add(juce::Array<juce::var>{(double)p.start, (double)p.end});
    }
    for (const auto& s : c.seams) {
      auto* so = new juce::DynamicObject();
      so->setProperty("from", s.from_cell);
      so->setProperty("to", s.to_cell);
      so->setProperty("wrap", s.wrap);
      so->setProperty("leadMs", s.lead_ms);
      so->setProperty("sliced", s.sliced);
      so->setProperty("ringingStepDb", s.ringing_step_db);
      so->setProperty("leanStepMs", s.lean_step_ms);
      so->setProperty("cost", s.cost);
      seams.add(juce::var(so));
    }
    co->setProperty("cells", cs);
    co->setProperty("pieces", pieces);
    co->setProperty("seams", seams);
    co->setProperty("top", (double)c.top);
    co->setProperty("groove", c.groove);
    co->setProperty("cost", c.cost);
    co->setProperty("spreadMs", c.spread_ms);
    co->setProperty("clean", c.clean);
    co->setProperty("verdict", utf8(pocket::verdictOf(m, c)));
    list.add(juce::var(co));
  }
  o->setProperty("candidates", list);
  o->setProperty("playing", playing);
  if (candidates.empty()) {
    o->setProperty("refusal", utf8(pocket::refusalVerdict(m, len)));
  }
  return out;
}

// --- The auto-pick (pocket.md §2.3, §6) ---------------------------------

void AudioEngine::startAutoPocket(
    const std::vector<ClipNode*>& clips,
    const std::map<juce::String, celestrian::timing::TimeMap>& snap_back_maps) {
  if (clips.empty()) return;
  // The lit nodes the take may be the whole of: outermost first, so a lit
  // group owning the whole take wins over lit child clips beneath it
  // (avoiding stacked child + group regions).
  std::vector<AudioNode*> lit;
  for (ClipNode* clip : clips) {
    std::vector<AudioNode*> chain;
    for (AudioNode* n = clip; n != nullptr && n != root_node.get();
         n = n->parent.load()) {
      if (n->pocketAuto()) chain.push_back(n);
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
      if (std::find(lit.begin(), lit.end(), *it) == lit.end())
        lit.push_back(*it);
    }
  }
  std::set<juce::String> covered;
  for (AudioNode* node : lit) {
    // No user-authored region stored: a region is the user's or an earlier
    // pick's — except a machine-authored snap-back from THIS take, which
    // Pocket may refine once its measurement lands.
    const auto sb = snap_back_maps.find(node->getUuid());
    const celestrian::timing::TimeMap expected =
        sb != snap_back_maps.end() ? sb->second
                                   : celestrian::timing::TimeMap::none();
    if (!sameSegments(node->storedMap(), expected)) continue;
    juce::String why;
    PocketKey key = keyOf(*node, *root_node, why);
    if (key.members.empty()) {
      if (sb != snap_back_maps.end() && why.isNotEmpty())
        node->setPocketVerdict("Pocket: " + why + kLeftAsPlayed);
      continue;
    }
    // Every track of the node's take is of THIS take, and not already
    // claimed by a lit ancestor group.
    bool all_new = true;
    for (const auto& m : key.members) {
      if (covered.count(m.uuid) > 0) {
        all_new = false;
        break;
      }
      bool found = false;
      for (ClipNode* clip : clips) found = found || clip->getUuid() == m.uuid;
      all_new = all_new && found;
    }
    if (!all_new) continue;
    const int cells = (int)(key.duration / key.quantum);
    if (node->pocketLength() > 0 && cells < node->pocketLength() + 2) {
      node->setPocketVerdict(
          "Pocket: the take is " + juce::String(cells) + "Q, too short for " +
          juce::String(node->pocketLength()) + "Q" + kLeftAsPlayed);
      continue;
    }
    for (const auto& m : key.members) covered.insert(m.uuid);
    auto job = std::make_shared<PocketJob>();
    job->uuid = node->getUuid();
    job->length = node->pocketLength();
    job->expected_map = expected;
    job->session_gen = pocket_session_gen_;
    job->state = std::make_shared<PocketState>();
    job->sum = monoSum(key);  // copied here: compaction may move the take
    job->state->key = std::move(key);
    {
      const std::lock_guard<std::mutex> lock(pocket_jobs_mutex_);
      pocket_jobs_.push_back(job);
    }
    if (pocket_pool_ == nullptr) {
      pocket_pool_ = std::make_unique<juce::ThreadPool>(1);
    }
    pocket_pool_->addJob([job] {
      const PocketKey& k = job->state->key;
      pocket::Take take;
      take.samples = job->sum.data();
      take.sample_count = (int64_t)job->sum.size();
      take.sample_rate = k.sample_rate;
      take.quantum = k.quantum;
      take.company_cells = k.company_cells;
      job->state->measurement = pocket::measure(take);
      const int len = lengthFor(job->state->measurement, 0, job->length);
      if (job->state->measurement.refusal == pocket::Refusal::NONE)
        job->state->candidates(len);
      job->sum.clear();
      job->sum.shrink_to_fit();
      job->done.store(true);
    });
  }
}

void AudioEngine::drainPocketJobs() {
  std::vector<std::shared_ptr<PocketJob>> finished;
  {
    const std::lock_guard<std::mutex> lock(pocket_jobs_mutex_);
    for (size_t i = 0; i < pocket_jobs_.size();) {
      if (pocket_jobs_[i]->done.load()) {
        finished.push_back(pocket_jobs_[i]);
        pocket_jobs_.erase(pocket_jobs_.begin() + (long)i);
      } else {
        ++i;
      }
    }
  }
  for (const auto& job : finished) {
    if (job->session_gen != pocket_session_gen_) continue;
    AudioNode* node = findNodeByUuid(job->uuid);
    if (node == nullptr || !node->pocketAuto()) continue;
    // Still the take it measured, and still at the expected region (empty
    // or this take's snap-back): an undo, a new take, a drag or a
    // switched-off chip meanwhile wins.
    juce::String why;
    const PocketKey now = keyOf(*node, *root_node, why);
    if (!(now == job->state->key) ||
        !sameSegments(node->storedMap(), job->expected_map))
      continue;
    pocket_cache_[job->uuid] = job->state;
    // An arm meanwhile: dropped (pocket.md §6), Pick now is one press
    // later. The measurement stays cached for it.
    if (refusedUnderLiveTake("pocketPick")) continue;
    const int len = lengthFor(job->state->measurement, 0, node->pocketLength());
    if (!applyPocketPick(*node, *job->state, 0, len) &&
        node->getNodeType() == celestrian::NodeType::Stack &&
        node->storedMap().n == 0) {
      // Group pick was refused in the worker: let any lit child clip beneath
      // it still take its own auto-pick.
      std::vector<ClipNode*> fallback;
      for (const auto& m : job->state->key.members) {
        if (auto* clip = dynamic_cast<ClipNode*>(findNodeByUuid(m.uuid))) {
          if (clip->pocketAuto() && clip->storedMap().n == 0)
            fallback.push_back(clip);
        }
      }
      for (ClipNode* clip : fallback) {
        juce::String clip_why;
        PocketKey ckey = keyOf(*clip, *root_node, clip_why);
        if (ckey.members.empty()) continue;
        const int cells = (int)(ckey.duration / ckey.quantum);
        if (clip->pocketLength() > 0 && cells < clip->pocketLength() + 2) {
          clip->setPocketVerdict("Pocket: the take is " + juce::String(cells) +
                                 "Q, too short for " +
                                 juce::String(clip->pocketLength()) + "Q" +
                                 kLeftAsPlayed);
          continue;
        }
        auto cjob = std::make_shared<PocketJob>();
        cjob->uuid = clip->getUuid();
        cjob->length = clip->pocketLength();
        cjob->session_gen = pocket_session_gen_;
        cjob->state = std::make_shared<PocketState>();
        cjob->sum = monoSum(ckey);
        cjob->state->key = std::move(ckey);
        {
          const std::lock_guard<std::mutex> lock(pocket_jobs_mutex_);
          pocket_jobs_.push_back(cjob);
        }
        if (pocket_pool_ == nullptr)
          pocket_pool_ = std::make_unique<juce::ThreadPool>(1);
        pocket_pool_->addJob([cjob] {
          const PocketKey& k = cjob->state->key;
          pocket::Take take;
          take.samples = cjob->sum.data();
          take.sample_count = (int64_t)cjob->sum.size();
          take.sample_rate = k.sample_rate;
          take.quantum = k.quantum;
          take.company_cells = k.company_cells;
          cjob->state->measurement = pocket::measure(take);
          const int clen = lengthFor(cjob->state->measurement, 0, cjob->length);
          if (cjob->state->measurement.refusal == pocket::Refusal::NONE)
            cjob->state->candidates(clen);
          cjob->sum.clear();
          cjob->sum.shrink_to_fit();
          cjob->done.store(true);
        });
      }
    }
  }
}

void AudioEngine::resetPocketState() {
  pocket_cache_.clear();
  ++pocket_session_gen_;
}

void AudioEngine::finishPocketJobsForTest() {
  for (;;) {
    if (pocket_pool_ != nullptr) {
      while (pocket_pool_->getNumJobs() > 0) juce::Thread::sleep(1);
    }
    drainPocketJobs();
    const std::lock_guard<std::mutex> lock(pocket_jobs_mutex_);
    if (pocket_jobs_.empty()) break;
  }
}
