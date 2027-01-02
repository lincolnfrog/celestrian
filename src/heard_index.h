#pragma once

#include <cstdint>

#include "period_law.h"
#include "stack_node.h"
#include "time_map.h"
#include "timing.h"

/**
 * heard_index.h — "which inner position sounds at clock t", the
 * MESSAGE-THREAD twin of the audio thread's descent (composition.md §2,
 * Q18), built on the one equation (timing::innerAt).
 *
 * The audio thread answers the question in two steps: each stack
 * ancestor hands its children a clock (StackNode::childContext — its
 * map or one-shot fold applied at its own origin, its scope for the
 * children, a cued step's re-base), and the node then reads its own
 * inner position from the clock it RECEIVED. This header restates
 * exactly that walk (receivedAt) and that read (ownInnerAt) so every
 * phase-preserving solver (the Q13 definer trims, the continuity
 * re-anchor) reads the truth at ANY depth instead of a depth-1 copy,
 * and so a golden test can compare it against the render
 * (tests/content_frame_tests.cc).
 */
namespace celestrian::heard {

using timing::posMod;

/** What a node receives besides the clock: the frame it is measured
 * from and the cycle a one-shot rests against (ProcessContext's
 * frame_top / context_cycle / quantum). */
struct Scope {
  int64_t frame_top = 0;
  int64_t context_cycle = 0;
  int64_t quantum = 0;
};

/** The clock a node receives, and the scope it receives it in. */
struct Received {
  int64_t clock = 0;
  Scope scope;
};

/** A node's effective map in `scope`: its active map; else, for a
 * ONE-SHOT, its shot — [0, its own period) by the period law, judged
 * against the scope's Q exactly as the audio thread judges it
 * (timing::stackFold; a clip's own period is its take); else its whole
 * domain (period_law::mapDomainOf: a clip's take; a looping stack's
 * song, else the repeat of what its children play). */
inline timing::TimeMap effectiveMap(const AudioNode& node, const Scope& scope) {
  const timing::TimeMap m = node.activeTimeMap();
  if (m.active()) return m;
  return timing::TimeMap::single(
      0, node.periodFromContext()
             ? period_law::ownPeriodOf(node, nullptr, scope.quantum)
             : period_law::mapDomainOf(node));
}

/** The origin a node measures from (AudioNode::frameOrigin's twin): its
 * own origin once anchored — a clip always is — else the received
 * cycle top (an empty stack). */
inline int64_t frameOriginOf(const AudioNode& node, const Scope& scope) {
  return node.isAnchored() ? node.origin_samples.load() : scope.frame_top;
}

/** THE FOLD a node's phase repeats on under map `m` (timing::innerAt's
 * modulus): the map period for a looping node; for a one-shot the
 * scope's context cycle, never shorter than the shot (innerAt's clamp).
 * Two origins congruent modulo this sound identically. */
inline int64_t ownFold(const AudioNode& node, const timing::TimeMap& m,
                       const Scope& scope) {
  const int64_t shot = m.period();
  return node.periodFromContext() ? std::max(scope.context_cycle, shot) : shot;
}

/** THE NODE EQUATION at the node's RECEIVED clock: for a clip, the
 * content index that sounds; for a stack, the offset of the child clock
 * from the stack's origin. A one-shot folds on the scope's context
 * cycle (ownFold). */
inline timing::InnerAt ownInnerAt(const AudioNode& node,
                                  int64_t received_clock,
                                  const Scope& scope) {
  const timing::TimeMap m = effectiveMap(node, scope);
  if (m.period() <= 0) return {};
  return timing::innerAt(received_clock, frameOriginOf(node, scope), m,
                         ownFold(node, m, scope));
}

/** The scope a stack hands its children — StackNode::childContext's
 * twin: the frame top an active map re-bases, and the scope cycle by
 * the one law (period_law::scopeCycle), judged against the scope's Q
 * as the audio thread judges it. */
inline Scope childScopeOf(const StackNode& stack, const Scope& scope,
                          int64_t O, const timing::TimeMap& map) {
  Scope child = scope;
  if (map.active()) child.frame_top = O + map.mapOffset(0);
  child.context_cycle = period_law::scopeCycle(
      period_law::TreeProvider{scope.quantum}, &stack, scope.context_cycle);
  return child;
}

/** A stack's clock after its OWN fold (StackNode::childContext's first
 * step): the received clock itself for a transparent stack, else
 * O + inner(t) under the fold both threads read from timing::stackFold
 * — its active map on the map period, or a one-shot's shot (its own
 * period by the period law) on the context cycle. This is the clock
 * its song is read at and its children hear before any cue re-base. */
inline int64_t foldedClockAt(const StackNode& stack, const Received& r,
                             int64_t O, const timing::TimeMap& map) {
  const timing::StackFold fold = timing::stackFold(
      map, stack.periodFromContext(),
      period_law::ownPeriodOf(stack, nullptr, r.scope.quantum),
      r.scope.context_cycle);
  if (!fold.folds()) return r.clock;
  return O + timing::innerAt(r.clock, O, fold.eff, fold.fold).inner;
}

/** THE SONG POSITION a sequenced stack reads at its received clock —
 * the message-thread twin of StackNode::childContext's cue lookup: the
 * folded clock measured from the stack's OWN frame origin (Q18: a
 * group's origin; the root's, anchored at the zero its song was
 * authored on — docs/frame.md §4), wrapped on the song. −1 when the
 * stack has no active sequence. */
inline int64_t songPositionAt(const StackNode& stack, const Received& r) {
  const Sequence* seq = stack.activeSequence();
  if (seq == nullptr || seq->total <= 0) return -1;
  const int64_t O = frameOriginOf(stack, r.scope);
  return seq->fold(foldedClockAt(stack, r, O, stack.activeTimeMap()) - O);
}

/** THE DESCENT: what `node` receives at transport clock `t` — the
 * root→node walk applying, per stack ancestor, exactly what
 * StackNode::childContext does: the one equation on the clock (an
 * active map, or a one-shot's context-cycle fold, at the stack's frame
 * origin), the child scope, and a cued step's re-base to the step top.
 * `root_scope` is the island frame (AudioEngine::rootScope). A plain
 * looping stack with no geometry passes the clock through. */
inline Received receivedAt(const AudioNode& node, int64_t t,
                           const Scope& root_scope) {
  constexpr int kMaxDepth = 64;
  const AudioNode* chain[kMaxDepth];
  int depth = 0;
  for (const AudioNode* p = node.getParent(); p != nullptr && depth < kMaxDepth;
       p = p->getParent()) {
    chain[depth++] = p;
  }
  Received r;
  r.clock = t;
  r.scope = root_scope;
  for (int i = depth - 1; i >= 0; --i) {
    const auto* stack = dynamic_cast<const StackNode*>(chain[i]);
    if (stack == nullptr) continue;
    const timing::TimeMap map = stack->activeTimeMap();
    const int64_t O = frameOriginOf(*stack, r.scope);
    Scope child = childScopeOf(*stack, r.scope, O, map);
    int64_t clock = foldedClockAt(*stack, r, O, map);
    // CUE STEPS (docs/sequencer.md §3): a cued VISIT re-bases the
    // subtree's frame to the step top; the child frame's cycle top is
    // the stack's origin again.
    if (const Sequence* seq = stack->activeSequence();
        seq != nullptr && seq->any_cue && seq->total > 0) {
      const int64_t srel = seq->fold(clock - O);
      const int k = seq->visitAt(srel);
      if (seq->cueOfVisit(k)) {
        clock = O + (srel - seq->bounds[k]);
        child.frame_top = O;
      }
    }
    // A one-shot of a song being written has no cycle to come round on
    // (StackNode::soundsOnce).
    const AudioNode& next = i > 0 ? *chain[i - 1] : node;
    if (stack->liveGates() != nullptr && StackNode::soundsOnce(next, O)) {
      child.context_cycle = kOpenEndedCycle;
    }
    r.clock = clock;
    r.scope = child;
  }
  return r;
}

/** THE NODE EQUATION at transport clock `t`, composed through every
 * ancestor: ownInnerAt(node, receivedAt(node, t)). */
inline timing::InnerAt nodeInnerAt(const AudioNode& node, int64_t t,
                                   const Scope& root_scope) {
  const Received r = receivedAt(node, t, root_scope);
  return ownInnerAt(node, r.clock, r.scope);
}

/** The inner position `node` presents at transport clock `t` (a clip:
 * its content index; a stack: its child clock's offset from its
 * origin). In a one-shot's rest this is the rest phase — check
 * nodeInnerAt(...).rest when that matters. */
inline int64_t nodeInner(const AudioNode& node, int64_t t,
                         const Scope& root_scope) {
  return nodeInnerAt(node, t, root_scope).inner;
}

/** The origin that makes a node present inner position `p` at its
 * received clock `t0` under map `m`: `t0 − a0 − h`, a0 = mapOffset(0).
 * Where `m` plays `p`, h is its heard offset; where it does not, THE
 * CONTENT FOLD h = (p − a0) mod period — `p` goes on as if `m` had been
 * repeating along the take (one window: the window's own fold; cuts on
 * bar lines: the beat within the bar). JS twin: ui/js/mock/heard.js
 * originForHeard; golden: `origin_for_heard_cases`. */
inline int64_t originForHeard(const timing::TimeMap& m, int64_t t0, int64_t p) {
  const int64_t period = m.period();
  const int64_t a0 = m.mapOffset(0);
  int64_t h = m.heardOffsetOf(p);
  if (h < 0) h = period > 0 ? posMod(p - a0, period) : 0;
  return t0 - a0 - h;
}

/** THE NEAREST REPRESENTATIVE (time_maps.md §5, the continuity
 * re-anchor): the member of `x`'s residue class modulo `m` nearest
 * `ref` — x − m·round((x − ref)/m), a tie resolving below `ref` — so
 * the result lies in [ref − ⌊m/2⌋, ref + m − ⌊m/2⌋). originForHeard
 * answers the MOST RECENT pass (t0 − heard phase), i.e. the old origin
 * plus however many whole passes have played; every origin congruent
 * to it modulo the node's fold sounds the same sample, and this picks
 * the one that moves the least. Identity when m <= 0. JS twin:
 * ui/js/mock/heard.js nearestRepresentative. */
inline int64_t nearestRepresentative(int64_t x, int64_t ref, int64_t m) {
  if (m <= 0) return x;
  int64_t r = posMod(x - ref, m);  // [0, m)
  if (r >= m - m / 2) r -= m;
  return ref + r;
}

/** THE CONTINUITY RE-ANCHOR, as pure algebra (time_maps.md §5): the
 * origin at which the inner position sounding at `t0` under `oldm`
 * (anchored at `origin`, folding on `old_fold`) keeps sounding under
 * `newm` (folding on `new_fold`) — the representative nearest `origin`,
 * so a pure slide returns `origin` itself. The origin stays when the
 * new map no longer covers that position (you deleted what you were
 * hearing), when a one-shot rests (nothing to keep), or when either map
 * is empty. `t0` is the node's RECEIVED clock. Engine caller:
 * continuityOrigin (engine/island_geometry.cc); JS twin: ui/js/mock/
 * heard.js continuityOriginFor; golden: `continuity_origin_cases`. */
inline int64_t continuityOriginFor(const timing::TimeMap& oldm,
                                   const timing::TimeMap& newm, int64_t origin,
                                   int64_t t0, int64_t old_fold,
                                   int64_t new_fold) {
  if (oldm.period() <= 0 || newm.period() <= 0) return origin;
  const timing::InnerAt at = timing::innerAt(t0, origin, oldm, old_fold);
  if (at.rest) return origin;
  if (newm.heardOffsetOf(at.inner) < 0) return origin;  // removed: stay put
  return nearestRepresentative(originForHeard(newm, t0, at.inner), origin,
                               std::max(new_fold, newm.period()));
}

}  // namespace celestrian::heard
