// AudioEngine — THE HOIST (Edit::Kind::Hoist), a graft's one edit of its
// own (design_language.md Q13 for groups): when the track that defines Q
// sits alone in a group and a new track is grafted beside it, the track's
// map moves up onto the group, so the one region covers both. It rides
// the graft's take entry (reconcileTakes). Message thread only.

#include "../audio_engine.h"

#include "../clip_node.h"
#include "../stack_node.h"
#include "../timing.h"

namespace {
using celestrian::AudioNode;
using celestrian::ClipNode;
using celestrian::Edit;
using celestrian::StackNode;
using celestrian::timing::TimeMap;

/** A node's raw map, stored top and bypass, as a Hoist's inverse holds
 * them. */
Edit::WindowRider heldMapOf(const AudioNode& node) {
  Edit::WindowRider r;
  r.uuid = node.getUuid();
  r.setsMap = true;
  r.tmap = node.storedMap();
  r.setsTop = true;
  r.top = node.storedTop();
  r.bypassed = node.isLoopWindowBypassed();
  return r;
}

void restoreMap(AudioNode& node, const Edit::WindowRider& r) {
  node.setMap(r.tmap);
  node.setLoopWindowBypassed(r.bypassed);
  node.setStoredTop(r.top);
}
}  // namespace

// THE HOIST IS NEUTRAL: a transparent group's origin sounds nothing, and
// the clip, whole at the group's origin under the group's copy of its
// map, plays exactly what its own map played. Each step keeps it so — a
// map under an identical one at the same origin selects nothing new — in
// this order: the group anchors at the clip's origin, the group takes the
// map, the clip goes whole; the inverse walks it back the other way.
Edit AudioEngine::applyHoist(Edit e) {
  auto* clip = dynamic_cast<ClipNode*>(findNodeByUuid(e.uuid));
  auto* group = dynamic_cast<StackNode*>(findNodeByUuid(e.uuid2));
  if (clip == nullptr || group == nullptr || clip->getParent() != group) {
    return {};
  }
  Edit inv(Edit::Kind::Hoist);
  inv.uuid = e.uuid;
  inv.uuid2 = e.uuid2;
  if (e.b1) {
    // The inverse: everything as it was. Its own inverse is the bare
    // forward, which derives the same hoist from the graph it restores.
    if (e.windows.size() != 2) return {};
    restoreMap(*clip, e.windows[0]);
    restoreMap(*group, e.windows[1]);
    if (e.window_domain >= 0) {
      group->setWindowDomain((StackNode::WindowDomain)e.window_domain);
    }
    if (e.setsOrigin) group->setAnchor(true, e.iorg, 0);
    root_node->setDefinerDesignation(e.s1);
    return inv;
  }
  const TimeMap map = clip->storedMap();
  const int64_t origin = clip->origin_samples.load();
  const bool moves_map = map.n > 0;
  const bool moves_top = moves_map || clip->storedTop() != celestrian::timing::kNoTop;
  const bool moves_origin = group->origin_samples.load() != origin;
  const bool hands_off = root_node->definerDesignation() == clip->getUuid();
  if (!moves_top && !moves_origin && !hands_off) return {};  // nothing to hoist
  inv.b1 = true;
  inv.windows.push_back(heldMapOf(*clip));
  inv.windows.push_back(heldMapOf(*group));
  inv.window_domain = (int)group->windowDomain();
  inv.setsOrigin = true;
  inv.iorg = group->origin_samples.load();
  inv.s1 = root_node->definerDesignation();
  group->setAnchor(true, origin, 0);
  // The group's region is the clip's, bypass with it, and its top the
  // clip's effective one: a raw position the two frames share once the
  // group stands at the clip's origin.
  const int64_t top = clip->effectiveTop();
  if (moves_map) {
    group->setWindowDomain(StackNode::WindowDomain::Intrinsic);
    group->setMap(map);
    group->setLoopWindowBypassed(clip->isLoopWindowBypassed());
  }
  if (moves_top) group->setStoredTop(top);
  if (moves_map) {
    clip->setMap(TimeMap::none());
    clip->setLoopWindowBypassed(false);
    clip->setStoredTop(celestrian::timing::reconcileTop(
        clip->storedMap(), clip->isLoopWindowActive(), clip->mapDomain(), top));
  }
  // A hand-off to the clip goes to the group that now holds its take.
  if (hands_off) root_node->setDefinerDesignation(group->getUuid());
  return inv;
}
