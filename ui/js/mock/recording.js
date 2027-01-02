/**
 * mock/recording.js — the take lifecycle (engine src/engine/
 * take_service.cc and the arm / stop / commit paths of clip_node.cc):
 * arm, the arm's own edits, the pending start, the awaited stop, the
 * commit, the settle that logs a performance, and the per-block growth
 * of live takes. Also `recView`, the cursor's frozen base while a take
 * is up.
 *
 * What the mock leaves out: latency compensation, the reservation and
 * storage upkeep, and MIDI capture (a MIDI take is a flag).
 */

import { posMod } from '../math_utils.js';
import { nextStopBoundary, fitStopTarget, immediateStopLoopEnd, armTarget } from '../timeline_model.js';
import { periodDrifts } from '../period_law.js';
import { mapPeriod, mapOffset, seamDistance } from '../time_map.js';
import {
    state, transport, nodeOrRoot, findNode, findParent, ancestorsOf, eachNode,
    activeMapOf, storedMap, setStoredMap, storesGeometry,
    takeLive, takeLength, takesOf, isCommittedClip, islandDefiner,
    holdsAllContent, carriesSong, settleAnchors, frameOriginOf, serializeGraph, restoreGraph,
} from './state.js';
import { pushUndoSnapshot, pushTakeStep, onHistoryCleared } from './undo.js';
import { effectiveCycle, audibleCycle, mapDomainOfNode } from './cycles.js';
import { setMidiArmed } from './effects.js';
import {
    activeSeqLen, anyCue, stepCued, stepIndexAt, firstVisitSpan, auditionMapOf,
} from './seq_query.js';
import { receivedAt, songPositionAt } from './heard.js';
import { lockCollapse, hoistOntoGroup } from './definer.js';
import { autoPocket } from './pocket.js';
import { relandSongs } from './sequence.js';
import { MAX_TAKES } from './takes.js';
import { writeTakeStep, writerOver, snapWithLiveSong, followLiveSong } from './song_record.js';

/** The cursor view under a take (engine view_base_ / view_anchor_t_):
 * frozen at the arm, the published masterPos then grows linearly. */
export const recView = { active: false, base: 0, anchor: 0, heardAtArm: 0 };

/** Performances armed and not yet logged: { ids, snap, retake,
 * gateStack, gateStep, recordStack } — `snap` is the graph at the arm, what the
 * take's undo returns to. */
const pendingTakes = [];
onHistoryCleared(() => { pendingTakes.length = 0; });

const clipsUnder = (node, out = []) => {
    eachNode(n => { if (n.type === 'clip') out.push(n); }, node);
    return out;
};
const hasInstrument = clip =>
    ((clip.effects && clip.effects.chain) || []).some(s => s.isInstrument);

// ---- the arm ------------------------------------------------------------

/** Engine applyArmEdits: the definer's trim locks (unless the arm is
 * through the definer itself) and a hand-off ends when new content is
 * recorded. Applied unlogged; answers the snapshot each one undoes to. */
function applyArmEdits(exclude, retakes) {
    const steps = [];
    const definer = islandDefiner();
    if (definer && definer !== exclude) {
        const snap = serializeGraph();
        if (lockCollapse(definer)) steps.push(snap);
    }
    const handed = state.definerDesignation ? findNode(state.definerDesignation) : null;
    const within = clip => clip === handed || ancestorsOf(clip).includes(handed);
    if (handed && !(retakes && retakes.length && retakes.every(within))) {
        steps.push(serializeGraph());
        state.definerDesignation = '';
    }
    return steps;
}

/** Engine autoTargetCuedStep: an arm while the playhead is inside a cued
 * step of the nearest sequenced ancestor aims at that step. Null when
 * there is none, or the ancestor already auditions. */
function autoTargetCuedStep(target) {
    const stack = ancestorsOf(target).find(a => activeSeqLen(a) > 0);
    if (!stack || auditionMapOf(stack) || !anyCue(stack.sequence)) return null;
    const step = stepIndexAt(stack.sequence,
        songPositionAt(stack, receivedAt(stack, state.masterPos)));
    if (!stepCued(stack.sequence, step)) return null;
    const span = firstVisitSpan(stack.sequence, step);
    return { stack, step, span: span ? { segs: [span] } : null };
}

/** Engine graftOf (src/engine/definer.cc): an arm that records new tracks
 * INTO the group that defines Q is no second thing. A graft when the
 * definer holds all the content, the group is the definer (or a sole
 * clip definer's group below the root), it carries no active song, is no
 * one-shot and holds none, nothing above it remaps time, and every
 * target is its direct child. Then { group, sole, map, origin, cycle }:
 * one pass of `map` (the frame's active map, else its whole loop) in the
 * frame at `origin`, committed `cycle` long — the frame's domain, what it
 * plays with no map. Null otherwise. */
function graftOf(targets) {
    if (!targets.length) return null;
    const definer = islandDefiner();
    if (!definer || !holdsAllContent(definer)) return null;
    const sole = definer.type === 'clip' ? definer : null;
    const group = sole ? findParent(sole.id) : definer;
    if (!group || group === state.root) return null;
    if (carriesSong(group) || group.periodSource === 'context') return null;
    if ((group.nodes || []).some(c => c.periodSource === 'context')) return null;
    const remapsTime = a => !!activeMapOf(a) || carriesSong(a) || a.periodSource === 'context';
    if (ancestorsOf(group).some(remapsTime)) return null;
    if (targets.some(t => findParent(t.id) !== group)) return null;
    const frame = sole || group;
    const cycle = mapDomainOfNode(frame);
    return { group, sole, cycle, origin: frame.origin || 0,
             map: activeMapOf(frame) || { segs: [[0, cycle]] } };
}

/** The inner spans a graft's pass of `len` heard samples writes, from
 * heard offset `anchor` of `map`: where its content is (silence
 * elsewhere). */
function passSpans(map, anchor, len) {
    const spans = [];
    let h = anchor;
    for (let left = Math.min(len, mapPeriod(map)); left > 0;) {
        const inner = mapOffset(map, h);
        const run = Math.min(left, seamDistance(map, h));
        const last = spans[spans.length - 1];
        if (last && last[1] === inner) last[1] += run;
        else spans.push([inner, inner + run]);
        h += run;
        left -= run;
    }
    return spans.sort((a, b) => a[0] - b[0]);
}

/** Engine throughMapOf: how one target records through the maps above
 * it — { cycle } (0 = a plain take) or { refusal }. The cycle is the
 * mapping node's domain (what it plays with no map), or the map period
 * alone under its active song. */
function throughMapOf(target, aim) {
    const aimed = a => !!aim && a === aim.stack && !!aim.span;
    const mapOf = a => (aimed(a) ? aim.span : activeMapOf(a));
    const above = ancestorsOf(target);
    const at = above.findIndex(a => mapOf(a));
    if (at < 0) return { cycle: 0 };
    const mapping = above[at];
    if (above.slice(at + 1).some(a => mapOf(a))) return { refusal: 'nested active maps' };
    if (!(state.islandQ > 0)) return { cycle: 0 };
    const sequenced = activeSeqLen(mapping) > 0;
    if (sequenced && anyCue(mapping.sequence) && !aimed(mapping) && !auditionMapOf(mapping)) {
        return { refusal: 'an authored window over cued steps' };
    }
    const period = mapPeriod(mapOf(mapping));
    return { cycle: sequenced ? period : Math.max(mapDomainOfNode(mapping), period) };
}

/** Freeze the cursor view for the performance being armed. */
function freezeRecView() {
    if (recView.active) return;
    recView.base = state.islandQ > 0
        ? posMod(state.masterPos - frameOriginOf(state.root), effectiveCycle()) : 0;
    recView.anchor = state.masterPos;
    recView.heardAtArm = audibleCycle();
    recView.active = true;
}

/** Engine armPerformance: a stopped transport starts, and the view
 * freezes. (Under a stepped clock the test moves time: state.js
 * `transport`.) */
function beginPerformance() {
    if (!state.isPlaying) {
        state.isPlaying = true;
        transport.running = !transport.stepped;
    }
    freezeRecView();
}

/** Arm `node` at absolute clock `at`: pending until an audio callback
 * finds the clock there (growRecordingClips) — the next one, when it
 * already is. Until then a stop is a cancel. */
function armAt(node, at) {
    node.isRecording = true;
    node.isPendingStart = true;
    node.pendingStartAt = at;
}

function beginCapture(node, at) {
    node.isPendingStart = false;
    delete node.pendingStartAt;
    node.recordingStartPos = at;
    if (node._retake) node._retake.captured = state.masterPos - at;
    else node.duration = state.masterPos - at;
}

/** Place a first take (engine clip_node.cc, the Armed block). */
function armFirstTake(node, cycle, graft) {
    if (storedMap(node).segs.length >= 2) setStoredMap(node, []);  // stale cells die
    node.contentKind = hasInstrument(node) ? 'midi' : 'audio';
    node.duration = 0;
    const Q = state.islandQ;
    const raw = state.masterPos;
    const mapping = cycle > 0 ? ancestorsOf(node).find(a => activeMapOf(a)) : null;
    if (!(Q > 0)) {
        // The first take starts now; its arm moment is the provisional zero.
        state.islandZero = raw;
        armAt(node, raw);
    } else if (graft) {
        // A graft: one pass of the group's map — or of its whole loop —
        // from the group's heard top, in the group's frame: its origin is
        // the group's, whatever inner position the pass starts at.
        const period = mapPeriod(graft.map);
        const heardTop = graft.origin + mapOffset(graft.map, 0);
        const tRel = armTarget(raw - heardTop, Q, period);
        node._mapArm = { C: graft.cycle, period, innerOrigin: graft.origin,
                         pass: { map: graft.map, anchor: posMod(tRel, period) } };
        armAt(node, heardTop + tRel);
    } else if (mapping) {
        // Through a map: the arm runs on the map period's grid from the
        // map's heard top; the take's origin is an inner position, re-based
        // to the song top under a cued step's audition.
        const map = activeMapOf(mapping);
        const mapOrigin = frameOriginOf(mapping);
        const heardTop = mapOrigin + mapOffset(map, 0);
        const tRel = armTarget(raw - heardTop, Q, mapPeriod(map));
        const cued = auditionMapOf(mapping) && stepCued(mapping.sequence, mapping.auditionStep);
        const cueBase = cued ? firstVisitSpan(mapping.sequence, mapping.auditionStep)[0] : 0;
        node._mapArm = { C: cycle, period: mapPeriod(map),
                         innerOrigin: mapOrigin + mapOffset(map, tRel) - cueBase };
        armAt(node, heardTop + tRel);
    } else {
        // The next Q boundary on the grid of the cycle the clip's scope
        // hands it, from the island zero.
        const zero = state.islandZero || 0;
        const contextLoop = Math.max(Q, receivedAt(node, raw).scope.contextCycle);
        armAt(node, zero + armTarget(raw - zero, Q, contextLoop));
    }
}

/** Arm a first take on every empty clip at or under `id`. True when the
 * take is armed; false, nothing changed, when it is refused. */
export function startRecordingInNode(id) {
    const node = nodeOrRoot(id);
    if (!node) return false;
    const targets = clipsUnder(node).filter(c => !c.isRecording && !(takeLength(c) > 0));
    if (!targets.length) return false;

    // A graft records no second thing: the arm has no edits of its own,
    // and every target records one pass in the group's frame.
    const graft = graftOf(targets);
    // The arm's own edits go in first: the checks judge the graph the
    // take will record against. Any member's refusal refuses the group
    // and puts them back.
    const before = serializeGraph();
    const armEdits = graft ? [] : applyArmEdits(node, null);
    const aim = autoTargetCuedStep(targets[0]);
    const through = targets.map(t => (graft ? { cycle: graft.cycle } : throughMapOf(t, aim)));
    if (through.some(t => t.refusal)) {
        if (armEdits.length) restoreGraph(before);
        return false;
    }

    armEdits.forEach(pushUndoSnapshot);
    if (aim) aim.stack.auditionStep = aim.step;
    const snap = serializeGraph();
    beginPerformance();
    targets.forEach((t, i) => armFirstTake(t, through[i].cycle, graft));
    const midi = targets.find(t => t.contentKind === 'midi');
    if (midi && !midi.midiArmed) setMidiArmed(midi.id, true);

    // Aimed at a looping step: the auditioning direct parent of a member
    // names the auto-gate.
    const gated = targets.map(t => findParent(t.id)).find(p => auditionMapOf(p));
    pendingTakes.push({ ids: targets.map(t => t.id), snap, retake: false,
                        gateStack: gated ? gated.id : null,
                        gateStep: gated ? gated.auditionStep : -1,
                        recordStack: writerOver(targets),
                        hoist: graft && graft.sole
                            ? { clip: graft.sole.id, group: graft.group.id } : null });
    return true;
}

/** A further take of a committed clip — or of a stack's committed direct
 * clips, one performance: each arms at its own slot's next top and runs
 * one period. True when the take is armed; false when it is refused. */
export function newTake(id) {
    const node = nodeOrRoot(id);
    if (!node) return false;
    const idle = c => isCommittedClip(c) && !c.isRecording;
    const targets = node.type === 'stack' ? (node.nodes || []).filter(idle)
                                          : (idle(node) ? [node] : []);
    if (!targets.length) return false;
    for (const t of targets) {
        if (t.periodSource === 'context') return false;
        if (ancestorsOf(t).some(a => activeMapOf(a))) return false;
        if (takesOf(t).length >= MAX_TAKES) return false;
        if (hasInstrument(t) !== (t.contentKind === 'midi')) return false;
    }
    applyArmEdits(null, targets).forEach(pushUndoSnapshot);
    const snap = serializeGraph();
    beginPerformance();
    for (const t of targets) {
        const raw = state.masterPos;
        t._retake = { period: t.duration, captured: 0 };
        armAt(t, raw + posMod((t.origin || 0) - raw, t.duration));
    }
    pendingTakes.push({ ids: targets.map(t => t.id), snap, retake: true,
                        gateStack: null, gateStep: -1 });
    return true;
}

// ---- the stop and the commit ---------------------------------------------

/** Ask every live take at or under `id` to stop: an armed one cancels
 * here, a capturing one ends at an audio callback (stopClip). False when
 * there was none. */
export function stopRecordingInNode(id, free = false) {
    const node = nodeOrRoot(id);
    if (!node) return false;
    const hadQ = state.islandQ > 0;
    const live = clipsUnder(node).filter(c => c.isRecording);
    live.forEach(c => stopClip(c, hadQ, !!free));
    reconcileTakes();
    return live.length > 0;
}

function endLiveTake(node) {
    node.isRecording = false;
    node.isPendingStart = false;
    node.isAwaitingStop = false;
    for (const k of ['pendingStartAt', 'recordingStartPos', 'awaitingStopAt',
                     '_mapArm', '_retake']) delete node[k];
    if (!takeLive()) recView.active = false;
}

function cancelRetake(node) {
    endLiveTake(node);
    node._retakeDone = 'cancelled';
}

/** Engine ClipNode::stopRecording. */
function stopClip(node, hadQ, free = false) {
    if (node._retake) {
        // A new take stopped short of its period cancels: at once while
        // armed, at the next block once it captures.
        if (node.isPendingStart) cancelRetake(node);
        else node._retake.cancel = true;
        return;
    }
    if (node.isPendingStart) {
        endLiveTake(node);  // never reached its boundary: un-armed, empty
        node.duration = 0;
        return;
    }
    // (A test that moves the clock with setMasterPos grows no take: the
    // clock's own reading stands in.)
    const length = Math.max(node.duration || 0,
        state.masterPos - (node.recordingStartPos || 0));
    node.duration = length;
    if (node.isAwaitingStop) {
        // A SECOND STOP while waiting for the boundary: commit on the next
        // block at `length` and snap back to fit the frame (engine
        // ClipNode::consumeStopRequest). Before 1Q, retarget to the nearest
        // clean boundary (< 1Q away) rather than committing an off-grid loop.
        if (!node._mapArm && hadQ && length < state.islandQ) {
            const nextB = nextStopBoundary(length, state.islandQ);
            if (nextB < node.awaitingStopAt) {
                node.awaitingStopAt = nextB;
                node._fitLoopEnd = 0;
            }
            return;
        }
        node.awaitingStopAt = length;
        node._fitLoopEnd = (!node._mapArm && hadQ)
            ? immediateStopLoopEnd(length, state.islandQ, recView.heardAtArm, free)
            : 0;
        return;
    }
    // A REQUEST: the take ends at an audio callback (growRecordingClips).
    // With Q it pads forward to its boundary — a through-map take's
    // ceiling is one map pass; an island's first take has no boundary and
    // ends at the next callback, at the length it has now.
    node.isAwaitingStop = true;
    node.awaitingStopAt = hadQ ? nextStopBoundary(length, state.islandQ) : length;
    node._fitLoopEnd = 0;
    if (node._mapArm) {
        node.awaitingStopAt = Math.min(node.awaitingStopAt, node._mapArm.period);
    } else if (hadQ && !free) {
        // THE FITTING STOP (engine timing::fitStopTarget): the take fits
        // the cycle heard at arm; a snap-back keeps its tail and loops
        // the multiple once it commits.
        const fit = fitStopTarget(length, state.islandQ, recView.heardAtArm);
        node.awaitingStopAt = fit.boundary;
        node._fitLoopEnd = fit.loopEnd;
    }
}

/** The island's first content establishes (Q, zero) together; every song
 * written in a grid of its own is re-landed on Q, a map over the song
 * with it (engine relandSongs), then geometry the new grid cannot carry
 * is cleared (engine scrubIncoherentGeometry). */
export function establishIsland(q, zero) {
    state.islandQ = q;
    state.islandZero = zero;
    relandSongs(q);
    eachNode(n => {
        if (storesGeometry(n) && periodDrifts(mapPeriod(storedMap(n)), q)) setStoredMap(n, []);
    });
}

/** Commit a first take at exactly `duration` (engine commitRecording): a
 * commit stores origin and duration and authors no map; the island's
 * first one establishes (Q, zero). */
function commitClip(node, duration) {
    const mapArm = node._mapArm || null;
    const origin = mapArm ? mapArm.innerOrigin : (node.recordingStartPos || 0);
    const fitLoopEnd = mapArm ? 0 : (node._fitLoopEnd || 0);
    delete node._fitLoopEnd;
    endLiveTake(node);
    node.duration = mapArm ? mapArm.C : duration;
    node.origin = origin;
    setStoredMap(node, []);
    // Deferred to reconcileTakes so multi-mic groups loop as one group and
    // autoPocket knows which map came from snap-back.
    node._pendingFitLoopEnd =
        fitLoopEnd > 0 && fitLoopEnd < node.duration ? fitLoopEnd : 0;
    // A graft holds its pass at the group's inner positions, silence
    // elsewhere (the mock's waveform draws `spans`).
    if (mapArm && mapArm.pass) {
        node.takes = [{ seed: 0, spans: passSpans(mapArm.pass.map, mapArm.pass.anchor, duration) }];
    }
    if (!(state.islandQ > 0) && node.duration > 0) establishIsland(node.duration, origin);
    settleAnchors();
    reconcileTakes();
}

function commitRetake(node) {
    const takes = takesOf(node).slice();
    takes.push({ seed: takes.reduce((m, t) => Math.max(m, t.seed || 0), 0) + 1 });
    node.takes = takes;
    node.activeTake = takes.length - 1;
    endLiveTake(node);
    node._retakeDone = 'committed';
    reconcileTakes();
}

/** Engine reconcileTakes: a performance whose members have all settled
 * is logged — unless every member cancelled. A new take plays as
 * performed: its slot's re-time resets. */
function reconcileTakes() {
    if (takeLive()) return;
    for (const p of pendingTakes.splice(0)) {
        const members = p.ids.map(id => findNode(id)).filter(Boolean);
        const committed = members.filter(m => (p.retake ? m._retakeDone === 'committed'
                                                        : takeLength(m) > 0));
        members.forEach(m => { delete m._retakeDone; });
        if (!committed.length) continue;
        if (p.retake) committed.forEach(m => { m.retime = 0; });
        if (p.gateStack !== null && p.gateStep >= 0) applyAutoGate(p, committed);
        // A sole track's graft: its map moves up onto its group, inside
        // the take's step (the snapshot is the graph before the arm).
        if (p.hoist) hoistOntoGroup(p.hoist.clip, p.hoist.group);
        // THE SNAP-BACK (engine reconcileTakes): group takes loop the
        // group when it holds only this take; else each clip loops [0, fit).
        const snapBackMaps = new Map();
        if (!p.retake) {
            const snapped = [];
            for (const c of committed) {
                const fit = c._pendingFitLoopEnd || 0;
                delete c._pendingFitLoopEnd;
                if (fit > 0 && fit < c.duration) snapped.push([c, fit]);
            }
            let groupTarget = null;
            if (snapped.length && snapped.length === committed.length) {
                const parent = findParent(snapped[0][0].id);
                const parentClips = parent ? clipsUnder(parent).filter(isCommittedClip) : [];
                if (parent && parent !== state.root && parent.id !== p.recordStack &&
                    (snapped.length > 1 || (parent.pocket && parent.pocket.auto)) &&
                    storedMap(parent).segs.length === 0 &&
                    parentClips.length === snapped.length &&
                    snapped.every(([c, fit]) => findParent(c.id) === parent && fit === snapped[0][1])) {
                    groupTarget = parent;
                }
            }
            if (groupTarget) {
                const segs = [[0, snapped[0][1]]];
                setStoredMap(groupTarget, segs);
                snapBackMaps.set(groupTarget.id, segs);
            } else {
                for (const [c, fit] of snapped) {
                    const segs = [[0, fit]];
                    setStoredMap(c, segs);
                    snapBackMaps.set(c.id, segs);
                }
            }
        }
        pushTakeStep(p.recordStack ? writeTakeStep(p.recordStack, committed, p.snap)
                                   : snapWithLiveSong(p.snap));
        followLiveSong();
        // POCKET (engine startAutoPocket, docs/pocket.md §2.3): a lit node
        // this first take is the whole of gets its pick — its own step
        // after the take's, as the engine logs it.
        if (!p.retake) {
            const before = serializeGraph();
            if (autoPocket(committed, snapBackMaps)) pushUndoSnapshot(before);
        }
    }
}

/** Engine applyAutoGate (S19): each committed direct child of the
 * auditioning stack gates on in that step and off elsewhere. */
function applyAutoGate(p, committed) {
    const holder = nodeOrRoot(p.gateStack);
    if (!holder || !holder.sequence || p.gateStep >= holder.sequence.steps.length) return;
    const gates = { ...(holder.sequence.gates || {}) };
    for (const c of committed) {
        if (findParent(c.id) !== holder) continue;
        gates[c.id] = holder.sequence.steps.map((_, k) => k === p.gateStep);
    }
    holder.sequence = { ...holder.sequence, gates };
}

// ---- the clock ------------------------------------------------------------

/** Advance every live take by `samples` (the clock has already moved):
 * a pending one starts at its boundary; an awaited stop, a through-map
 * pass or a new take's period commits when reached. */
export function growRecordingClips(samples) {
    for (const node of clipsUnder(state.root)) {
        if (!node.isRecording) continue;
        if (node.isPendingStart) {
            if (state.masterPos >= node.pendingStartAt) beginCapture(node, node.pendingStartAt);
        } else if (node._retake) {
            node._retake.captured += samples;
        } else {
            node.duration = (node.duration || 0) + samples;
        }
        if (node.isPendingStart) continue;
        // A first take stores the cycle it is performed against once the
        // audio thread captures (engine ClipNode::beginCapture).
        if (!node._retake) node.contextCycle = recView.heardAtArm;
        node.currentPeak = 0.3 + Math.random() * 0.4;
        if (node._retake) {
            if (node._retake.cancel) cancelRetake(node);
            else if (node._retake.captured >= node._retake.period) commitRetake(node);
        } else if (node.isAwaitingStop && node.duration >= node.awaitingStopAt) {
            commitClip(node, node.awaitingStopAt);
        } else if (node._mapArm && node.duration >= node._mapArm.period) {
            commitClip(node, node._mapArm.period);
        }
    }
    reconcileTakes();
}
