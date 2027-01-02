/**
 * mock/loop_bars.js — the bar count (Q23): how many Qs the loop that set
 * Q holds. Engine twin: src/engine/loop_bars.cc, whose comments hold the
 * law.
 */

import { gcd, lcm } from '../math_utils.js';
import { periodDrifts } from '../period_law.js';
import { mapActive, mapPeriod, keepsTop, reconcileTop, rescaleMap, rescaleSpan,
         settlePeriod }
    from '../time_map.js';
import {
    state, eachNode, storedMap, setStoredMap, intrinsicOfNode, takeLength, isAnchored,
    islandDefiner, activeMapOf,
} from './state.js';
import { activeSeqLen, seqBounds } from './seq_query.js';
import { mapDomainOfNode } from './cycles.js';
import { rescaled, rescaledPosition } from './sequence.js';
import { yieldToNewQ } from './song_record.js';

/** Engine StackNode::kMaxLoopBars. */
const MAX_LOOP_BARS = 999;

const isOneShot = n => n.periodSource === 'context';

/** Engine definedLoop: the length of the loop the definer plays. */
function definedLoop(node) {
    const map = activeMapOf(node);
    return map ? mapPeriod(map) : intrinsicOfNode(node);
}

/** Engine AudioEngine::loopBars: the count as published. */
export function loopBars() {
    const q = state.islandQ;
    if (!(q > 0)) return 1;
    const node = islandDefiner();
    if (!node) return state.loopBars;
    const length = definedLoop(node);
    return length % q === 0 ? length / q : 0;
}

/** Engine AudioEngine::settleLoopBars: the stored count is the count of
 * the loop that sets Q now. */
export function settleLoopBars() {
    if (!(state.loopBars > 1)) return;
    const node = islandDefiner();
    if (node && !node.loopBypassed) state.loopBars = Math.max(1, loopBars());
}

/** Engine forEachPeriod, as a list. */
function periods() {
    const out = [];
    eachNode(n => {
        if (!isOneShot(n)) {
            const map = storedMap(n);
            if (mapActive(map)) out.push(mapPeriod(map));
            if ((!mapActive(map) || n.loopBypassed) && n.type === 'clip' && takeLength(n) > 0) {
                out.push(takeLength(n));
            }
        }
        if (n.sequence) out.push(...n.sequence.steps.map(st => st.len));
    });
    return out;
}

/** Engine rescaledFactsOf: read `node`'s time facts now; the answer
 * writes them as they stand once every loop goes from `from` to `to`. */
function rescaleNode(node, to, from, zero, newZero) {
    const span = v => rescaleSpan(v, to, from);
    const length = node.type === 'clip' ? takeLength(node) : 0;
    const placed = node.type === 'clip' ? length > 0 : isAnchored(node);
    const origin = newZero + span((node.origin || 0) - zero);
    const map = storedMap(node);
    const domain = mapDomainOfNode(node);
    const top = node.storedTop ?? null;
    const kept = top !== null && keepsTop(map, domain, top);
    return () => {
        if (placed) node.origin = origin;
        if (node.retime) node.retime = span(node.retime);
        if (isOneShot(node)) return;
        const song = node.windowDomain === 'sequence' ? node.sequence : null;
        const land = p => rescaledPosition(song, p, to, from);
        const total = song ? land(seqBounds(song).at(-1)) : 0;
        const room = song && activeSeqLen(node) > 0 ? total : span(domain);
        const landed = song
            ? settlePeriod({ segs: map.segs.map(([s, e]) => [land(s), land(e)]) },
                span(mapPeriod(map)), total)
            : rescaleMap(map, to, from, room);
        if (length > 0) {
            if (!node.collapsedFrom) node.collapsedFrom = length;
            node.duration = span(length);
        }
        if (map.segs.length) setStoredMap(node, landed.segs);
        if (top === null) return;
        const moved = song ? land(top) : span(top);
        node.storedTop = kept
            ? reconcileTop(landed, !!activeMapOf(node), room, moved) : moved;
    };
}

/** The loop that sets Q holds `count` bars: any whole number. */
export function setLoopBars(count) {
    const q = state.islandQ;
    const bars = Number(count);
    if (!(q > 0) || !Number.isInteger(bars) || bars < 1 || bars > MAX_LOOP_BARS) return;
    const node = islandDefiner();
    const from = node ? definedLoop(node) : q * state.loopBars;
    let divisor = bars;
    for (const period of periods()) {
        if (periodDrifts(period, q)) continue;
        const inBars = period * bars;
        if (inBars % from !== 0 && from % inBars !== 0) return;
        divisor = Math.min(from + 1, lcm(divisor, from / gcd(period, from)));
    }
    const to = from - from % divisor;
    if ((from - to) * 100 > from || (to === from && to / bars === q)) return;
    if (!yieldToNewQ()) return;
    if (to !== from) {
        const zero = state.islandZero || 0;
        const newZero = state.masterPos - rescaleSpan(state.masterPos - zero, to, from);
        const writes = [];
        eachNode(n => writes.push(rescaleNode(n, to, from, zero, newZero)));
        writes.forEach(write => write());
        eachNode(n => { if (n.sequence) n.sequence = rescaled(n.sequence, to, from); });
        state.islandZero = newZero;
    }
    state.islandQ = to / bars;
    state.loopBars = bars;
}
