/**
 * mock/pocket.js — Pocket (engine twin: engine/pocket.cc, docs/pocket.md
 * §7). The mock has no audio, so it twins the VERBS' shape — the fact,
 * the refusals, the one-take rule, the region a pick sets with its ↺,
 * the verdict, the report — never the measurement. Its candidates are
 * canned: a scenario's (state.mockPocket: id → {candidates: [{cells}]}),
 * else candidate k is the unbroken run of `length` cells from cell
 * 1 + k·length, while it stays clear of the take's last cell. Each is
 * cut a few ms before its Q lines, as the engine's are (pocket.md §3.6).
 */

import { state, findNode, takeLength, isAnchored, storedMap, eachNode } from './state.js';
import { getSampleRate } from './rate.js';
import { mapPeriod } from '../time_map.js';
import { setLoopPoints, setSegments } from './maps.js';

/** The loop to aim for, in seconds (pocket.md §3.8, Q-P11). */
const LOOP_SECONDS = 17.5;
/** How far before its Q line the mock cuts a seam, in seconds. */
const LEAD_SECONDS = 0.006;
/** Candidates kept per length (engine kCandidateCount). */
const CANDIDATES = 8;

const LEFT = ' — left as played';

/** THE VERDICT per node id (engine AudioNode::pocketVerdict): derived,
 * published, never saved and never undone — so kept out of the graph
 * the undo log snapshots. */
const verdicts = new Map();

/** The status line's sentence about `id`'s last pick, '' for none. */
export function pocketVerdictOf(id) {
    return verdicts.get(id) || '';
}

/** A scenario load starts with none. */
export function clearPocketVerdicts() {
    verdicts.clear();
}

/** The take `node` holds as one performance (engine keyOf): a clip's,
 * or a group's direct audio clips sharing one origin and one length,
 * the group anchored on it, nothing committed deeper. On the Q grid.
 * {clips, origin, duration} or {why}. */
export function pocketTake(node) {
    const q = state.islandQ || 0;
    let clips;
    if (node.type === 'clip') {
        if (!(takeLength(node) > 0) || node.contentKind === 'midi' ||
            node.periodSource === 'context') {
            return { why: `no audio take on ${node.name || node.id}` };
        }
        clips = [node];
    } else {
        clips = [];
        for (const c of node.nodes || []) {
            if (c.type !== 'clip') {
                let deep = false;
                eachNode(n => { if (n.type === 'clip' && takeLength(n) > 0) deep = true; }, c);
                if (deep) return { why: `${node.name} holds a group with content: not one take` };
                continue;
            }
            if (!(takeLength(c) > 0)) continue;
            if (c.contentKind === 'midi' || c.periodSource === 'context') {
                return { why: `${c.name || c.id} is not an audio loop` };
            }
            if (storedMap(c).segs.length > 0) {
                return { why: `${c.name || c.id} has its own loop region` };
            }
            clips.push(c);
        }
        if (!clips.length) return { why: `nothing recorded in ${node.name}` };
        const o = clips[0].origin || 0, d = takeLength(clips[0]);
        if (!clips.every(c => (c.origin || 0) === o && takeLength(c) === d)) {
            return { why: `the tracks of ${node.name} are not one take` };
        }
        if (!isAnchored(node) || (node.origin || 0) !== o) {
            return { why: `${node.name} is not anchored on its take` };
        }
    }
    const origin = clips[0].origin || 0, duration = takeLength(clips[0]);
    if (!(q > 0)) return { why: 'no Q yet: Pocket without Q is not built (pocket.md §4)' };
    const off = ((origin - (state.islandZero || 0)) % q + q) % q;
    if (duration % q !== 0 || off !== 0) return { why: 'the take is off the Q grid' };
    return { clips, origin, duration };
}

/** The length to pick (engine lengthFor): asked, else the node's own,
 * else the whole Qs nearest 17.5 s. */
function lengthOf(node, asked) {
    const n = Math.round(Number(asked) || 0);
    if (n > 0) return n;
    const own = (node.pocket && node.pocket.length) || 0;
    if (own > 0) return own;
    return Math.max(1, Math.round(LOOP_SECONDS * getSampleRate() / state.islandQ));
}

/** "57–59 + 71" — the cells as runs (engine describeCells). */
function describeCells(cells) {
    const runs = [];
    for (const c of cells) {
        const last = runs[runs.length - 1];
        if (last && c === last[1] + 1) last[1] = c;
        else runs.push([c, c]);
    }
    return runs.map(([a, b]) => (a === b ? `${a}` : `${a}–${b}`)).join(' + ');
}

/** Candidate `cells` as the engine shapes one: the pieces (each run cut
 * a lead before its lines), the ↺ on the longest run's first cell. */
function candidateOf(cells, cellCount, length) {
    const q = state.islandQ;
    const lead = Math.round(LEAD_SECONDS * getSampleRate());
    const runs = [];
    for (const c of cells) {
        const last = runs[runs.length - 1];
        if (last && c === last[last.length - 1] + 1) last.push(c);
        else runs.push([c]);
    }
    const pieces = runs.map(r => [r[0] * q - lead, (r[r.length - 1] + 1) * q - lead]);
    const longest = runs.reduce((a, r) => (r.length > a.length ? r : a), runs[0]);
    return {
        cells: [...cells],
        pieces,
        seams: [],
        top: longest[0] * q,
        groove: 0,
        cost: 0,
        spreadMs: 6,
        clean: true,
        verdict: `Pocket: ${describeCells(cells)} of ${cellCount} · ${length}Q · ±6 ms · seams clean`,
    };
}

/** The candidates of `length` cells from a take of `cellCount`. */
function candidatesOf(node, cellCount, length) {
    const named = (state.mockPocket || {})[node.id];
    if (named && Array.isArray(named.candidates)) {
        return named.candidates
            .filter(c => Array.isArray(c.cells) && c.cells.length === length)
            .map(c => candidateOf(c.cells, cellCount, length));
    }
    const out = [];
    for (let start = 1; start + length <= cellCount - 1 && out.length < CANDIDATES; start += length) {
        out.push(candidateOf(Array.from({ length }, (_, i) => start + i), cellCount, length));
    }
    return out;
}

/** What a pick of `length` from `node` would choose from: {cells,
 * candidates} or {refusal} (the verdict). */
function measure(node, length) {
    const take = pocketTake(node);
    if (take.why) return { refusal: 'Pocket: ' + take.why + LEFT };
    const cellCount = take.duration / state.islandQ;
    const len = lengthOf(node, length);
    if (cellCount < len + 2) {
        return { cellCount, length: len,
                 refusal: `Pocket: the take is ${cellCount}Q, too short for ${len}Q${LEFT}` };
    }
    return { cellCount, length: len, candidates: candidatesOf(node, cellCount, len) };
}

/** Is `map` exactly candidate `c`'s pieces? */
const plays = (map, c) => map.segs.length === c.pieces.length &&
    map.segs.every(([s, e], i) => s === c.pieces[i][0] && e === c.pieces[i][1]);

/** The fact. Refused for the root and an unknown node; an identity
 * changes nothing. */
export function setPocket(id, on, length) {
    const node = findNode(id);
    if (!node || node === state.root) return;
    const len = Math.min(2048, Math.max(0, Math.round(Number(length) || 0)));
    const was = node.pocket || { auto: false, length: 0 };
    if (!!was.auto === !!on && (was.length || 0) === len) return;
    node.pocket = { ...was, auto: !!on, length: len };
}

/** Set candidate `index` as `node`'s region, its ↺ with it; the verdict
 * lands either way. Answers whether the region changed. */
function pick(node, index, length) {
    const m = measure(node, length);
    const verdictOn = v => { verdicts.set(node.id, v); };
    if (m.refusal) { verdictOn(m.refusal); return false; }
    if (!m.candidates.length) { verdictOn(`Pocket: no loop of ${m.length}Q found${LEFT}`); return false; }
    const c = m.candidates[index];
    if (!c) return false;
    if (plays(storedMap(node), c)) {
        if (node.loopBypassed) {
            node.loopBypassed = false;
            node.storedTop = c.top;
            verdictOn(c.verdict);
            return true;
        }
        verdictOn(c.verdict);
        return false;
    }
    // On the definer the pick is that many bars: Q stands (Q23).
    const bars = mapPeriod({ segs: c.pieces }) / state.islandQ;
    if (c.pieces.length === 1) setLoopPoints(node.id, c.pieces[0][0], c.pieces[0][1], false, bars);
    else setSegments(node.id, c.pieces.flat(), false, bars);
    if (!plays(storedMap(node), c)) return false;  // refused (coherence)
    node.storedTop = c.top;
    verdictOn(c.verdict);
    return true;
}

export function pocketPick(id, index = 0, length = 0) {
    const node = findNode(id);
    if (!node || node === state.root) return false;
    const idx = (index === undefined || index === null) ? 0 : Math.round(Number(index));
    if (!Number.isFinite(idx) || idx < 0) return false;
    return pick(node, idx, length);
}

export function getPocketReport(id, length = 0) {
    const node = findNode(id) || (id === state.root.id ? state.root : null);
    if (!node) return null;
    const m = measure(node, length);
    if (m.refusal) return { refusal: m.refusal, ...(m.cellCount ? { cellCount: m.cellCount } : {}) };
    const stored = storedMap(node);
    return {
        quantum: state.islandQ,
        cellCount: m.cellCount,
        pattern: 1,
        length: m.length,
        cells: Array.from({ length: m.cellCount }, () =>
            ({ groove: 0, odd: false, leanMs: 0, scatterMs: 6, cost: 6 })),
        grooves: [{ cellCount: m.cellCount, lineLeanMs: 0 }],
        candidates: m.candidates,
        playing: node.loopBypassed ? -1 : m.candidates.findIndex(c => plays(stored, c)),
    };
}

function sameSegs(a, b) {
    return a.length === b.length && a.every((s, i) => s[0] === b[i][0] && s[1] === b[i][1]);
}

/** THE AUTO-PICK (engine startAutoPocket, pocket.md §2.3): a FIRST take
 * settled whose clips are `clips`. Every lit node above them it is the
 * whole of, with no user region stored (a snap-back loop from THIS take
 * may be refined), gets its pick — outermost first so a lit group wins
 * over lit child clips beneath it. Answers whether any pick landed (the
 * caller logs it as its own step). */
export function autoPocket(clips, snapBackMaps = new Map()) {
    const ids = new Set(clips.map(c => c.id));
    const lit = [];
    const parentOf = new Map();
    eachNode(n => (n.nodes || []).forEach(c => parentOf.set(c, n)));
    for (const clip of clips) {
        const chain = [];
        for (let n = clip; n && n !== state.root; n = parentOf.get(n)) {
            if (n.pocket && n.pocket.auto) chain.push(n);
        }
        for (let i = chain.length - 1; i >= 0; --i) {
            if (!lit.includes(chain[i])) lit.push(chain[i]);
        }
    }
    const covered = new Set();
    let landed = false;
    for (const node of lit) {
        const expected = snapBackMaps.get(node.id) || [];
        if (!sameSegs(storedMap(node).segs, expected)) continue;
        const take = pocketTake(node);
        if (take.why || !take.clips.every(c => ids.has(c.id) && !covered.has(c.id))) continue;
        if (pick(node, 0, 0)) {
            for (const c of take.clips) covered.add(c.id);
            landed = true;
        }
    }
    return landed;
}
