/**
 * mock/song_record.js — SEQUENCER RECORD (docs/sequencer.md §17; engine
 * src/engine/song_record.cc, function for function): a song written by
 * performing on its pads. The song on air is seq_query.js `liveSong`. The
 * stored song's last step is live, and grows a bar at a time as the clock
 * is read (growLiveSong).
 *
 * What the mock leaves out is the sound: `was` and `from` say which
 * children are about to switch (published as `landing`).
 */

import { posMod } from '../math_utils.js';
import { sequenceTotalSamples } from '../sequence_program.js';
import {
    state, transport, nodeOrRoot, eachNode, ancestorsOf, committedClipCount, isAnchored,
    activeMapOf, storesGeometry, serializeGraph, shiftIsland,
} from './state.js';
import { activeSeqLen, anyCue, liveSong, isOnAir, stepIndexAt } from './seq_query.js';
import { receivedAt, songPositionAt, frameOrigin } from './heard.js';
import { effectiveCycle } from './cycles.js';
import { pushUndoSnapshot, reframeHistory, lengthenSong, onHistoryCleared } from './undo.js';
import { getSampleRate } from './rate.js';

/** Engine Sequence::kMaxSteps, song_record.cc kMaxPhraseBars. */
export const MAX_STEPS = 256;
const MAX_PHRASE_BARS = 64;
/** The device block the engine keeps its lead by. */
const BLOCK = 512;
const fade = () => Math.trunc(getSampleRate() * 0.010);

function goOff() {
    Object.assign(liveSong, { id: '', phase: 'off', was: {}, will: {}, from: 0 });
}
// A fresh graph — a scenario, a loaded session — is nobody's performance.
onHistoryCleared(goOff);

/** The stack performing, or null. */
const performer = () => (liveSong.phase === 'off' ? null : nodeOrRoot(liveSong.id));

const lineAtOrAfter = p => p + posMod(-p, state.islandQ);

/** Where `stack`'s clock stands from its frame origin. */
function songClockOf(stack) {
    const r = receivedAt(stack, state.masterPos);
    return r.clock - frameOrigin(stack, r.scope);
}

/** Engine cannotPerform: does something remap the stack's clock? */
function cannotPerform(stack) {
    if (stack.periodSource === 'context') return true;
    if (!stack.loopBypassed && storesGeometry(stack)) return true;
    return ancestorsOf(stack).some(a => activeMapOf(a) || a.periodSource === 'context' ||
        (activeSeqLen(a) > 0 && anyCue(a.sequence)));
}

// ---- the song as written ---------------------------------------------

/** Does the walk play every step once, in order? */
const isPlainLoop = seq => sequenceTotalSamples(seq) === seq.steps.reduce((t, s) => t + s.len, 0) &&
    seq.steps.every((s, i) => !s.next || !s.next.length ||
        s.next.every(n => n.to === (i + 1) % seq.steps.length));

const isOn = (seq, child, i) => {
    const row = (seq.gates || {})[child];
    return !row || !!row[i];
};
const lastStart = seq => sequenceTotalSamples(seq) - seq.steps[seq.steps.length - 1].len;

const copyOf = seq => ({
    ...seq, steps: seq.steps.map(s => ({ ...s })),
    gates: Object.fromEntries(Object.entries(seq.gates || {}).map(([k, v]) => [k, [...v]])),
});

const rowOf = (seq, child) =>
    (seq.gates[child] ||= seq.steps.map(() => true));

/** Engine Sequence::openStepAt: make `p` a step boundary of `seq`, in
 * place; the index of the step that starts there, −1 when it cannot. */
function openStepAt(seq, p, openLength) {
    if (p < 0) return -1;
    const last = seq.steps.length - 1;
    let cut = last;
    let start = lastStart(seq);
    if (p < start) {
        start = 0;
        for (cut = 0; p >= start + seq.steps[cut].len; cut++) start += seq.steps[cut].len;
    }
    if (start === p) return cut;
    if (seq.steps.length >= MAX_STEPS) return -1;
    const before = seq.steps[cut];
    const next = { name: '', len: openLength, cue: false };
    if (cut !== last) {
        next.len = before.len - (p - start);
        if (before.fadeOut) next.fadeOut = before.fadeOut;
        delete before.fadeOut;
    }
    before.len = p - start;
    seq.steps.splice(cut + 1, 0, next);
    for (const row of Object.values(seq.gates)) row.splice(cut + 1, 0, row[cut]);
    return cut + 1;
}

/** Engine AnchorRider on the root: its frame is the song's, from `top`. */
function anchorRoot(stack, top) {
    if (stack !== state.root || stack.anchored) return;
    stack.anchored = true;
    stack.origin = top;
}

// ---- what sounds ------------------------------------------------------

function soundingNow(stack) {
    const received = receivedAt(stack, state.masterPos);
    const live = isOnAir(stack);
    const song = activeSeqLen(stack) > 0 ? stack.sequence : null;
    const step = song ? stepIndexAt(song, songPositionAt(stack, received)) : -1;
    return Object.fromEntries((stack.nodes || []).map(({ id }) => [id,
        live ? (received.clock < liveSong.from ? liveSong.was : liveSong.will)[id] !== false
            : song ? isOn(song, id, step) : true]));
}

/** The last step's gates land: ahead of the bar line, or — pressed too
 * near it — as soon as a fade fits. */
function airLastStep(stack, sounding) {
    const now = songClockOf(stack);
    const lead = fade() + 2 * BLOCK;
    const start = lastStart(stack.sequence);
    const line = start + lead >= now ? start : lineAtOrAfter(now);
    const last = stack.sequence.steps.length - 1;
    liveSong.was = sounding;
    liveSong.will = Object.fromEntries((stack.nodes || [])
        .map(({ id }) => [id, isOn(stack.sequence, id, last)]));
    liveSong.from = state.masterPos + Math.max(line - now, lead);
}

/** The children whose switch has not landed yet, in tree order. */
export function landingChildren() {
    const stack = performer();
    if (!isOnAir(stack) || state.masterPos >= liveSong.from + fade()) return [];
    return (stack.nodes || []).map(n => n.id)
        .filter(id => (liveSong.was[id] !== false) !== (liveSong.will[id] !== false));
}

/** After an edit: the song on air is read again — or it is gone, or no
 * longer one that can be performed. */
export function followLiveSong() {
    if (liveSong.phase === 'off') return;
    const stack = performer();
    if (!stack) return goOff();
    const holdsContent = committedClipCount(stack) > 0;
    const song = stack.sequence;
    if (liveSong.phase === 'waiting' && !song) return;
    if (song && holdsContent && isPlainLoop(song) && !song.steps[song.steps.length - 1].cue &&
        !stack.sequenceBypassed && state.islandQ > 0 &&
        (liveSong.phase === 'waiting' || liveSong.q === state.islandQ) && !cannotPerform(stack)) {
        if (liveSong.phase === 'waiting') Object.assign(liveSong, { phase: 'writing', q: state.islandQ });
        airLastStep(stack, soundingNow(stack));
        return;
    }
    const on = liveSong.phase !== 'holding';
    goOff();
    if (on && !holdsContent && !song) Object.assign(liveSong, { id: stack.id, phase: 'waiting' });
}

function setLiveLength(stack, length) {
    const last = stack.sequence.steps.length - 1;
    const want = Math.max(length, state.islandQ);
    const was = stack.sequence.steps[last].len;
    if (was === want) return;
    lengthenSong(stack, want - was);
}

/** The live step grows with the clock: whole bars, the one in progress
 * included. */
export function growLiveSong() {
    const stack = performer();
    if (!stack || liveSong.phase !== 'writing' || !state.isPlaying) return;
    const now = songClockOf(stack);
    setLiveLength(stack, now - posMod(now, state.islandQ) + state.islandQ -
        lastStart(stack.sequence));
}

function closeLiveSong(stack) {
    setLiveLength(stack, lineAtOrAfter(songClockOf(stack)) - lastStart(stack.sequence));
    liveSong.phase = 'holding';
}

// ---- who may touch it -------------------------------------------------

/** Engine yieldLiveSong: a verb is about to change what `node` — the
 * performing stack or one above it — plays. A held song ends; one being
 * written refuses the verb (false). */
export function yieldLiveSong(node) {
    const stack = performer();
    if (!stack || !node) return true;
    if (stack !== node && !ancestorsOf(stack).includes(node)) return true;
    if (liveSong.phase !== 'holding') return false;
    goOff();
    return true;
}

/** Engine yieldToNewQ: the same for a verb that re-establishes Q. */
export const yieldToNewQ = () => liveSong.phase === 'waiting' || yieldLiveSong(state.root);

/** Engine setSequence's gate: is the song of `holder`, or one beneath
 * it, being written? */
export function writesUnder(holder) {
    const stack = performer();
    return !!stack && liveSong.phase !== 'holding' &&
        (stack === holder || ancestorsOf(stack).includes(holder));
}

/** A held song ends; false while one is being written. */
export function endHeldSong() {
    if (liveSong.phase === 'writing') return false;
    if (liveSong.phase === 'holding') goOff();
    return true;
}

/** A pause: the song closes, and the next play is the song's. */
export function endPerformance() {
    if (liveSong.phase === 'writing') closeLiveSong(performer());
    endHeldSong();
}

// ---- the switch -------------------------------------------------------

export function setSequenceRecord(id, on, zero) {
    const stack = nodeOrRoot(id);
    if (!stack || stack.type !== 'stack') return false;
    const mine = liveSong.id === id ? liveSong.phase : 'off';
    const isRecording = mine === 'waiting' || mine === 'writing';
    if (!!on === isRecording) return false;
    if (!on) {
        if (mine === 'waiting') goOff();
        else closeLiveSong(stack);
        return true;
    }
    if (performer() && liveSong.id !== id) {
        if (liveSong.phase !== 'holding') return false;
        goOff();
    }
    if (cannotPerform(stack)) return false;
    if (committedClipCount(stack) === 0) {
        if (stack.sequence) return false;
        Object.assign(liveSong, { id, phase: 'waiting' });
        return true;
    }
    if (stack.sequence && !isPlainLoop(stack.sequence)) return false;
    if (stack.sequence && stack.sequence.steps.length >= MAX_STEPS &&
        stack.sequence.steps[stack.sequence.steps.length - 1].cue) return false;
    startLiveSong(stack, zero);
    return true;
}

function startLiveSong(stack, zero) {
    const Q = state.islandQ;
    const sounding = soundingNow(stack);
    if (stack.sequence && stack.sequenceBypassed) {
        pushUndoSnapshot(serializeGraph());
        stack.sequenceBypassed = false;
    }
    const clock = state.masterPos;
    const anchorsRoot = stack === state.root && !isAnchored(stack);
    let top = clock - songClockOf(stack);
    if (anchorsRoot) {
        const seated = Number.isFinite(zero) ? Math.round(zero) : state.islandZero;
        top = seated - posMod(seated - state.islandZero, Q);
    }
    const phase = receivedAt(stack.nodes[0], clock).clock - top;

    stack.auditionStep = -1;
    Object.assign(liveSong, { id: stack.id, phase: 'writing', q: Q,
        was: sounding, will: sounding, from: Infinity });

    // Writing goes on from the song's end: the first bar line at or after
    // it where the loops stand as they will then.
    const until = state.isPlaying ? posMod(-phase, Q) : 0;
    const length = stack.sequence ? sequenceTotalSamples(stack.sequence) : 0;
    const cycle = effectiveCycle();
    let place = length;
    if (state.isPlaying && cycle > 0) {
        const extra = posMod(phase + until - length, cycle);
        if (extra <= MAX_PHRASE_BARS * Q) place += extra;
    }
    const advance = (place - until) - (clock - top);
    if (advance !== 0) {
        shiftIsland(state, -advance);
        reframeHistory(-advance);
    }
    if (!state.isPlaying) {
        state.isPlaying = true;
        transport.running = !transport.stepped;
    }
    const old = stack.sequence;
    if (!old || old.steps[old.steps.length - 1].cue) {
        pushUndoSnapshot(serializeGraph());
        if (!old) {
            const gates = {};
            for (const [child, isSounding] of Object.entries(sounding)) {
                if (!isSounding) gates[child] = [false];
            }
            stack.sequence = { steps: [{ name: '', len: Q, cue: false }], gates, seed: 0 };
        } else {
            stack.sequence = copyOf(old);
            openStepAt(stack.sequence, length, Q);
        }
        if (anchorsRoot) anchorRoot(stack, top - advance);
    }
    growLiveSong();
    airLastStep(stack, sounding);
}

// ---- the performance --------------------------------------------------

/** One line, one step: the press lands on the next bar line; pressed
 * back before it, there is no step. */
export function pressPad(id, child, on) {
    const stack = nodeOrRoot(id);
    if (!stack || liveSong.id !== id || liveSong.phase !== 'writing') return;
    if (!(stack.nodes || []).some(n => n.id === child)) return;
    const now = stack.sequence;
    if (isOn(now, child, now.steps.length - 1) === !!on) return;
    const place = songClockOf(stack);
    const line = Math.max(lineAtOrAfter(place), lastStart(now));
    const song = copyOf(now);
    const step = openStepAt(song, line, state.islandQ);
    if (step < 0) return;
    rowOf(song, child)[step] = !!on;
    const unchanged = Object.values(song.gates).every(row => row[step] === row[step - 1]);
    if (step > 0 && line >= place && !song.steps[step].name && !song.steps[step - 1].cue &&
        unchanged) {
        song.steps.pop();
        for (const row of Object.values(song.gates)) row.pop();
    }
    stack.sequence = song;
}

/** The stack every target of an arm is recorded under Record of, or
 * null. */
export function writerOver(targets) {
    const stack = performer();
    if (!stack || !targets.every(t => ancestorsOf(t).includes(stack))) return null;
    return stack.id;
}

/** The arm-time graph a take's undo returns to, with the song on air as
 * it is now: pads pressed under the take are steps of their own. */
export function snapWithLiveSong(armSnap) {
    const stack = performer();
    if (!stack) return armSnap;
    const graph = JSON.parse(armSnap);
    eachNode(n => {
        if (n.id === stack.id) n.sequence = stack.sequence || null;
    }, graph.root);
    return JSON.stringify({ ...graph, performed: stack.id });
}

/** A settled take opens its step: its tracks are off before and on from
 * there. Answers the graph the take's undo returns to. */
export function writeTakeStep(id, committed, armSnap) {
    const snap = snapWithLiveSong(armSnap);
    const stack = nodeOrRoot(id);
    if (!stack || liveSong.id !== id || liveSong.phase === 'holding') return snap;
    const brought = (stack.nodes || []).filter(child => {
        const inside = committed.filter(c => c === child || ancestorsOf(c).includes(child));
        return inside.length > 0 && committedClipCount(child) === inside.length;
    });
    if (!brought.length) return snap;
    const Q = state.islandQ;
    const began = committed[0].origin || 0;
    if (!stack.sequence) {
        stack.sequence = { steps: [{ name: '', len: Q, cue: false }], gates: {}, seed: 0 };
        anchorRoot(stack, began);
        Object.assign(liveSong, { phase: 'writing', q: Q });
        return snap;
    }
    const song = copyOf(stack.sequence);
    const step = openStepAt(song, songClockOf(stack) - (state.masterPos - began), Q);
    if (step < 0) return snap;
    for (const child of brought) {
        const row = rowOf(song, child.id).fill(false, 0, step);
        for (let i = step; i < row.length && !row[i]; i++) row[i] = true;
    }
    stack.sequence = song;
    return snap;
}

// ---- hearing it -------------------------------------------------------

export function playSequence(id) {
    const stack = nodeOrRoot(id);
    if (!stack || stack.type !== 'stack') return false;
    if (!stack.sequence || stack.sequenceBypassed || !(state.islandQ > 0)) return false;
    if (cannotPerform(stack)) return false;
    endPerformance();
    stack.auditionStep = -1;
    const advance = -songClockOf(stack);
    if (advance !== 0) {
        shiftIsland(state, -advance);
        reframeHistory(-advance);
    }
    if (!state.isPlaying) {
        state.isPlaying = true;
        transport.running = !transport.stepped;
    }
    return true;
}
