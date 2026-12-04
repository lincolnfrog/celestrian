/**
 * mock/align.js — mic alignment (engine twin: engine/align.cc,
 * docs/mic_align.md §4). The mock has no audio, so it twins the VERBS'
 * shape — the refusals, the one-performance rule, the identity, the
 * report — never the measurement: the lags it "measures" are the ones a
 * scenario names (state.mockAlignLags: id → {lag, polarity}, samples),
 * else a deterministic pattern by member index, so a page sees chips,
 * the panel and undo without caring about the numbers.
 */

import { state, findNode, isCommittedClip } from './state.js';
import { getSampleRate } from './rate.js';

/** The engine's cap (ClipNode::kMaxAlignSeconds). */
export const MAX_ALIGN_SECONDS = 0.1;

/** The direct mics of a group: its committed audio clips, tree order. */
export function micsOf(group) {
    return (group.nodes || []).filter(n => isCommittedClip(n) && n.contentKind !== 'midi');
}

/** The lag the mock measures for mic `index` of a kit: the scenario's,
 * else 37 × index samples with member 2 flipped. `null` = no clear
 * alignment (a scenario names `{ skipped: true }`). */
function measured(clip, index) {
    const named = (state.mockAlignLags || {})[clip.id];
    if (named) return named.skipped ? null : { lag: Math.round(named.lag || 0), polarity: !!named.polarity };
    return { lag: 37 * index, polarity: index === 2 };
}

/** The verb: the report, or false refused. */
export function alignMics(groupId, referenceId = '', maxLagMs = 0) {
    const group = findNode(groupId);
    if (!group || group.type !== 'stack' || group === state.root) return false;
    if (state.isRecording) return false;
    const mics = micsOf(group);
    if (mics.length < 2) return false;
    // One performance: one origin, one duration.
    const origin = mics[0].origin || 0, dur = mics[0].duration;
    if (!mics.every(m => (m.origin || 0) === origin && m.duration === dur)) return false;
    let reference = -1;
    if (referenceId) {
        reference = mics.findIndex(m => m.id === referenceId);
        if (reference < 0) return false;
    }
    const raw = mics.map((m, i) => measured(m, i));
    if (reference < 0) {
        // The engine picks the mic the most others agree with, ties to
        // the earliest arrival; the mock's lags all agree, so: earliest.
        let best = -1;
        raw.forEach((r, i) => {
            if (r && (best < 0 || r.lag < raw[best].lag)) best = i;
        });
        if (best < 0) return false;
        reference = best;
    }
    const ref = raw[reference] || { lag: 0, polarity: false };
    const cap = Math.round(MAX_ALIGN_SECONDS * getSampleRate());
    const lagMax = maxLagMs > 0 ? Math.round(maxLagMs * 1e-3 * getSampleRate()) : cap;
    const members = [];
    let applied = false;
    mics.forEach((m, i) => {
        const r = raw[i];
        const skipped = i !== reference && (!r || Math.abs(r.lag - ref.lag) > lagMax);
        if (skipped) {
            members.push({ uuid: m.id, alignSamples: m.align || 0, fractional: 0,
                           polarity: !!m.polarity, confidence: 1, skipped: true,
                           why: 'no clear alignment' });
            return;
        }
        const align = i === reference ? 0 : r.lag - ref.lag;
        const polarity = i === reference ? false : (r.polarity !== ref.polarity);
        if ((m.align || 0) !== align || !!m.polarity !== polarity) {
            m.align = align;
            m.polarity = polarity;
            applied = true;
        }
        members.push({ uuid: m.id, alignSamples: align, fractional: 0, polarity,
                       confidence: 12, skipped: false });
    });
    return { reference: mics[reference].id, applied, members };
}

/** One mic by hand. */
export function setAlign(id, samples, polarity, _live = false) {
    const clip = findNode(id);
    if (!clip || clip.type !== 'clip' || !isCommittedClip(clip) || clip.contentKind === 'midi') return;
    const a = Number(samples);
    if (!Number.isFinite(a)) return;
    const align = Math.round(a);
    if (Math.abs(align) > Math.round(MAX_ALIGN_SECONDS * getSampleRate())) return;
    if ((clip.align || 0) === align && !!clip.polarity === !!polarity) return;
    clip.align = align;
    clip.polarity = !!polarity;
}

/** The group's bypass: refused with no aligned mic beneath. */
export function toggleAlign(groupId) {
    const group = findNode(groupId);
    if (!group || group.type !== 'stack' || group === state.root) return;
    if (!micsOf(group).some(m => (m.align || 0) !== 0 || m.polarity)) return;
    group.alignBypass = !group.alignBypass;
}
