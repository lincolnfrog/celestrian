/**
 * mock/sequence.js — the sequencer's verbs (docs/sequencer.md): engine
 * twins AudioEngine::setSequence / toggleSequence / auditionStep, the
 * island-quantum write that keeps every song on the grid and every song
 * through an island reverting to no Q (setIslandQuantum), and the first
 * take's re-land (relandSongs). A holder is a stack — the root included —
 * storing `sequence` ({ steps, gates, seed, grid? }), `sequenceBypassed`
 * and `auditionStep` (seq_query.js reads them). `grid`, while the island
 * has no Q: the samples per Q the lengths are written in (engine
 * Sequence::grid).
 */

import { state, nodeOrRoot, eachNode, storedMap, setStoredMap } from './state.js';
import { posMod } from '../math_utils.js';
import { programOf, sequenceProgram } from '../sequence_program.js';
import { activeSeqLen, seqBounds, liveSong } from './seq_query.js';
import { yieldLiveSong, MAX_STEPS } from './song_record.js';
import { getSampleRate } from './rate.js';

/** Engine AudioEngine::songGrid: what a song set now is written in — the
 * island's Q, or with none one second of samples. */
export function songGrid() {
    return state.islandQ > 0 ? state.islandQ : Math.round(getSampleRate());
}

/** Engine Sequence::rescaled: one length from `from` samples per Q to `to`. */
const scale = (v, to, from) => Math.round(v * to / from);

/** Engine Sequence::rescaleLengths: every length and fade from `from`
 * samples per Q to `to`, each rounded on its own. */
export function rescaled(seq, to, from) {
    return {
        ...seq,
        steps: seq.steps.map(st => ({
            ...st,
            len: scale(st.len, to, from),
            ...(st.fadeIn > 0 ? { fadeIn: scale(st.fadeIn, to, from) } : {}),
            ...(st.fadeOut > 0 ? { fadeOut: scale(st.fadeOut, to, from) } : {}),
        })),
    };
}

/** Engine Sequence::rescalePosition: where position `p` of `seq`'s
 * timeline lands once its lengths go from `from` to `to` — in the same
 * visit, its offset into it rescaled; past the end, its distance from
 * the landed end rescaled. */
export function rescaledPosition(seq, p, to, from) {
    const b = seqBounds(seq);
    let landed = 0;
    for (let k = 0; k + 1 < b.length; k++) {
        const len = scale(b[k + 1] - b[k], to, from);
        if (p < b[k + 1]) return landed + Math.min(scale(p - b[k], to, from), len);
        landed += len;
    }
    return landed + scale(p - b[b.length - 1], to, from);
}

/** Engine relandSongMap: a map over the song (window domain 'sequence'),
 * or with no map a ↺ on the song in force, lands where the song lands as
 * it goes from `from` samples per Q to `q`; a segment the rounding
 * empties leaves no map. */
function relandSongMap(holder, seq, from, q) {
    const segs = storedMap(holder).segs;
    const onSong = segs.length ? holder.windowDomain === 'sequence' : activeSeqLen(holder) > 0;
    if (!onSong) return;
    const land = p => rescaledPosition(seq, p, q, from);
    if (segs.length) {
        const landed = segs.map(([s, e]) => [land(s), land(e)]);
        setStoredMap(holder, landed.every(([s, e]) => e > s) ? landed : []);
    }
    if (holder.storedTop != null) holder.storedTop = land(holder.storedTop);
}

const stackOf = id => {
    const node = nodeOrRoot(id);
    return node && node.type === 'stack' ? node : null;
};

/** A payload step's successors, [] for none; null when malformed (an
 * index out of range, a weight that is not positive). */
function readSuccessors(step, stepCount) {
    if (step.next == null) return [];
    if (!Array.isArray(step.next)) return null;
    const next = [];
    for (const s of step.next) {
        const to = Number(s && s.to);
        const w = Math.trunc(Number(s && s.w !== undefined ? s.w : 1));
        if (!Number.isInteger(to) || to < 0 || to >= stepCount || !(w > 0)) return null;
        next.push({ to, w });
    }
    return next;
}

/** The root's anchor rides its song (docs/frame.md §4): a song authored
 * on the root anchors it at `zero` — the absolute sample the view seated
 * the frame's zero on, snapped to the Q grid; the island zero when the
 * view names none — and a root already anchored keeps its origin. */
function anchorRoot(zero) {
    const root = state.root;
    const Q = state.islandQ;
    if (root.anchored || !(Q > 0)) return;
    const islandZero = state.islandZero || 0;
    const z = Number.isFinite(zero) ? Math.round(zero) : islandZero;
    root.anchored = true;
    root.origin = z - posMod(z - islandZero, Q);
}

function clearSong(holder) {
    holder.sequence = null;
    holder.auditionStep = -1;
    if (holder === state.root) {
        holder.anchored = false;
        holder.origin = 0;
    }
}

export function setSequence(id, payload, zero) {
    const holder = stackOf(id);
    if (!holder) return;
    if (liveSong.id === id && (liveSong.phase === 'writing' || liveSong.phase === 'waiting')) return;
    if (!payload || !Array.isArray(payload.steps) || !payload.steps.length) {
        if (holder.sequence) clearSong(holder);  // the bypass flag survives
        return;
    }
    if (payload.steps.length > MAX_STEPS || payload.steps.some(s => !(s.len > 0))) return;
    const nexts = payload.steps.map(s => readSuccessors(s, payload.steps.length));
    if (nexts.some(n => n === null)) return;
    const steps = payload.steps.map((s, i) => ({
        name: String(s.name || ''),
        len: Math.round(s.len),
        cue: !!s.cue,
        ...(nexts[i].length ? { next: nexts[i] } : {}),
        ...(s.fadeIn > 0 ? { fadeIn: Math.round(s.fadeIn) } : {}),
        ...(s.fadeOut > 0 ? { fadeOut: Math.round(s.fadeOut) } : {}),
    }));
    const seed = Number.isFinite(Number(payload.seed)) ? (Number(payload.seed) >>> 0) : 0;
    // A radio has no period to hand a parent: the root only (S12).
    if (programOf(steps, seed).radio && holder !== state.root) return;
    const gates = {};
    for (const [uuid, bits] of Object.entries(payload.gates || {})) {
        gates[uuid] = steps.map((_, i) => !!(bits && bits[i]));
    }
    // A change of shape ends the audition.
    const before = holder.sequence ? holder.sequence.steps.length : 0;
    if (before !== steps.length) holder.auditionStep = -1;
    // The payload is written in the song grid: with no Q the song keeps
    // it, so the first take re-lands it.
    holder.sequence = { steps, gates, seed, ...(state.islandQ > 0 ? {} : { grid: songGrid() }) };
    if (holder === state.root) anchorRoot(zero);
}

/** The step audition: a monitoring gesture, not logged. False for
 * anything but a stack and for a step the active program does not reach. */
export function auditionStep(id, step) {
    const holder = stackOf(id);
    if (!holder || !yieldLiveSong(holder)) return false;
    const n = Number(step);
    if (n >= 0) {
        const seq = activeSeqLen(holder) > 0 ? holder.sequence : null;
        if (!seq || n >= seq.steps.length || !sequenceProgram(seq).reachable[n]) return false;
    }
    holder.auditionStep = n >= 0 ? Math.floor(n) : -1;
    return true;
}

/** The bypass is a fact of the song: a holder with none has nothing to
 * toggle. */
export function toggleSequence(id) {
    const holder = stackOf(id);
    if (holder && holder.sequence && yieldLiveSong(holder)) holder.sequenceBypassed = !holder.sequenceBypassed;
}

/** Engine setIslandQuantum: write (Q, zero) and the bar count that goes
 * with it (Q23); a re-established Q rescales
 * every song's lengths and fades, and what is placed on a song lands
 * with it — but on `edited`, the node of the map edit that moved Q: its
 * map is already the edit's. An island reverting to no Q keeps
 * every song, as one authored before any take — its lengths stand,
 * written in the Q the island leaves (`grid`), and the root lets go of
 * its anchor, so the song's top lands on the zero the next take sets. */
export function setIslandQuantum(q, zero, bars = 1, edited = null) {
    const oldQ = state.islandQ;
    state.islandQ = q;
    state.loopBars = bars;
    state.islandZero = zero;
    if (q === oldQ) return;
    if (!(q > 0)) {
        state.root.anchored = false;
        state.root.origin = 0;
        eachNode(holder => {
            if (holder.type !== 'stack' || !holder.sequence) return;
            if (holder.sequence.grid > 0 || !(oldQ > 0)) return;
            holder.sequence = { ...holder.sequence, grid: oldQ };
        });
        return;
    }
    eachNode(holder => {
        if (holder.type !== 'stack' || !holder.sequence) return;
        if (!(oldQ > 0)) return;
        if (holder !== edited) relandSongMap(holder, holder.sequence, oldQ, q);
        holder.sequence = rescaled(holder.sequence, q, oldQ);
    });
}

/** Engine AudioEngine::relandSongs: the first take's Q re-lands every
 * song written in a grid of its own, a map over the song with it (the
 * undo is the take's snapshot). */
export function relandSongs(q) {
    eachNode(holder => {
        if (holder.type !== 'stack' || !holder.sequence || !(holder.sequence.grid > 0)) return;
        relandSongMap(holder, holder.sequence, holder.sequence.grid, q);
        const { grid, ...song } = rescaled(holder.sequence, q, holder.sequence.grid);
        holder.sequence = song;
    });
}
