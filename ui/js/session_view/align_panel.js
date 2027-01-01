/**
 * THE ALIGN PANEL (docs/mic_align.md §7): a popover under a kit's rail,
 * opened from the group's align chip or from any mic's. One row per
 * mic — the reference pick, the name, how late the mic heard the kit
 * in milliseconds (an input: type a figure and Enter commits one
 * setAlign), the Ø polarity toggle and the distance that lateness
 * stands for — and the three actions: ALIGN NOW (alignMics against the
 * picked reference, else the mic that heard the kit first), HEAR
 * UNALIGNED / ALIGNED (toggleAlign: the A/B, the stored values kept) and
 * RESET (every aligned mic back to as recorded).
 *
 * The rows read the published graph (session_facts.js) and re-render
 * while the panel is open, so a verb's answer lands in the rows on the
 * next poll; a row whose input has focus is left alone until it blurs.
 * What the last measurement left alone is named under the rows.
 */

import { ctx } from './context.js';
import { el } from './sv_util.js';
import { openPopover, closePopoverOf, menuNote } from './popover.js';
import { lastNodesById, parentOf } from '../session_facts.js';
import { fmtMs } from '../math_utils.js';
import { CM_PER_MS } from '../vm/lane_common.js';

/* The reference each kit's panel offers, by group id ('' = automatic). */
const chosenRef = new Map();
/* The last alignMics report per group: the skipped mics and why. It is
 * read through skippedMic, which drops what is no longer so. */
const lastReport = new Map();
/* How often an open panel re-reads the graph (ms). */
const REFRESH_MS = 120;

/** The kit's MICS: its direct committed audio clips, as published. */
export function micsOf(group) {
    return (group.nodes || []).filter(c =>
        c.type === 'clip' && c.contentKind !== 'midi' &&
        !c.isRecording && !c.isPendingStart && (c.duration || 0) > 0);
}

/** The group a lane's panel is about: the lane itself, or a mic's parent. */
function groupOf(lane) {
    const node = lastNodesById.get(lane.id);
    if (!node) return null;
    if (lane.kind === 'group') return node;
    // A top-level track has no kit (the root is not a group the verbs
    // take): parentOf answers null for it.
    const parent = parentOf(node);
    return parent && parent.type === 'stack' ? parent : null;
}

/** The reference in force for `group`: the picked mic while it is one of
 * the kit's (it may have been deleted, moved out or re-armed since). */
export function refOf(groupId, mics, chosen = chosenRef) {
    const ref = chosen.get(groupId) || '';
    return mics.some(m => m.id === ref) ? ref : '';
}

/** The last report's entry for mic `m` when it was left alone and nothing
 * has moved it since: a figure set by hand is its own answer. */
export function skippedMic(report, m) {
    const rep = report && report.members.find(x => x.uuid === m.id);
    return rep && rep.skipped &&
        Math.round(rep.alignSamples || 0) === Math.round(m.align || 0) &&
        !!rep.polarity === !!m.polarity ? rep : null;
}

const nameOf = id => {
    const n = lastNodesById.get(id);
    return n ? (n.name || id) : id;
};

/** A row's figure: how late the mic heard the kit, and the distance. */
export function alignRowText(m, rate) {
    const align = Math.round(m.align || 0);
    if (align === 0) return m.polarity ? 'in time · Ø' : 'as recorded';
    const ms = align * 1000 / (m.sampleRate || rate);
    return `${fmtMs(ms)} · ${Math.round(Math.abs(ms) * CM_PER_MS)} cm` + (m.polarity ? ' · Ø' : '');
}

/** One mic's row. */
function micRow(group, m, rate, ref, report, rerender) {
    const row = el('div', 'align-item' + (m.id === ref ? ' ref' : ''));
    row.dataset.mic = m.id;
    const pick = el('button', 'align-ref mono', {
        textContent: m.id === ref ? '◉' : '○',
        title: m.id === ref
            ? 'The reference: it keeps its timing, the others are pulled onto it (click: choose automatically)'
            : 'Make this mic the reference — it keeps its timing' });
    pick.addEventListener('click', () => {
        chosenRef.set(group.id, m.id === ref ? '' : m.id);
        rerender();
    });
    const name = el('span', 'align-name', { textContent: m.name || m.id, title: m.name || m.id });
    const ms = Math.round(m.align || 0) * 1000 / (m.sampleRate || rate);
    const input = el('input', 'align-ms mono', {
        type: 'number', step: '0.1', value: (Math.round(ms * 10) / 10).toString(),
        title: 'How late this mic heard the kit, in ms: positive pulls it earlier. Enter commits (⌘Z undoes)' });
    input.addEventListener('change', () => {
        const v = parseFloat(input.value);
        if (!Number.isFinite(v)) return;
        ctx.cb.onSetAlign(m.id, Math.round(v * 1e-3 * (m.sampleRate || rate)), !!m.polarity);
    });
    input.addEventListener('keydown', e => { if (e.key === 'Enter') input.blur(); });
    const unit = el('span', 'align-unit mono', { textContent: 'ms' });
    const pol = el('button', 'align-pol mono' + (m.polarity ? ' on' : ''), {
        textContent: 'Ø',
        title: m.polarity ? 'Polarity flipped — click to restore it' : 'Flip this mic’s polarity' });
    pol.addEventListener('click', () => ctx.cb.onSetAlign(m.id, Math.round(m.align || 0), !m.polarity));
    const rep = skippedMic(report, m);
    const fig = el('span', 'align-val mono' + (rep ? ' skipped' : ''), {
        textContent: rep ? (rep.why || 'no clear alignment') : alignRowText(m, rate) });
    row.append(pick, name, input, unit, pol, fig);
    return row;
}

/** (Re)build the panel's contents from the graph as published. */
function render(menu, groupId, laneKind) {
    const group = lastNodesById.get(groupId);
    if (!group) return;
    const mics = micsOf(group);
    const rate = (mics[0] && mics[0].sampleRate) || 48000;
    const ref = refOf(groupId, mics);
    const report = lastReport.get(groupId) || null;
    const aligned = mics.some(m => Math.round(m.align || 0) !== 0 || m.polarity);
    const bypassed = !!group.alignBypass;
    const rerender = () => render(menu, groupId, laneKind);
    menu.replaceChildren();
    menu.appendChild(menuNote('align',
        `${mics.length} mic${mics.length === 1 ? '' : 's'} · ` +
        (ref ? `${nameOf(ref)} keeps its timing` : 'the mic that heard the kit first keeps its timing') +
        (bypassed ? ' · BYPASSED' : '')));
    for (const m of mics) menu.appendChild(micRow(group, m, rate, ref, report, rerender));

    const actions = el('div', 'align-actions');
    const alignNow = el('button', 'align-action align-now', {
        textContent: aligned ? 'Align again' : 'Align now',
        title: 'Measure how late each mic heard the kit and pull them together (one undo step)' });
    alignNow.disabled = mics.length < 2;
    alignNow.addEventListener('click', async () => {
        alignNow.disabled = true;
        try {
            const rep = await ctx.cb.onAlignMics(groupId, ref);
            if (rep && Array.isArray(rep.members)) lastReport.set(groupId, rep);
        } finally {
            if (menu.isConnected) rerender();
        }
    });
    const hear = el('button', 'align-action align-hear' + (bypassed ? ' on' : ''), {
        textContent: bypassed ? 'Hear aligned' : 'Hear unaligned',
        title: 'A/B: bypass the alignment without losing it (⌘Z undoes)' });
    hear.disabled = !aligned;
    hear.addEventListener('click', () => ctx.cb.onToggleAlign(groupId));
    const reset = el('button', 'align-action align-reset', {
        textContent: 'Reset',
        title: 'Every mic back to as recorded (⌘Z undoes each)' });
    reset.disabled = !aligned;
    reset.addEventListener('click', () => {
        lastReport.delete(groupId);  // as recorded: no measurement stands
        ctx.cb.onResetAlign(groupId,
            mics.filter(m => Math.round(m.align || 0) !== 0 || m.polarity).map(m => m.id));
    });
    actions.append(alignNow, hear, reset);
    menu.appendChild(actions);

    if (report) {
        const skipped = mics.map(m => skippedMic(report, m)).filter(Boolean);
        if (skipped.length) {
            menu.appendChild(menuNote('align', 'Left alone: ' +
                skipped.map(x => `${nameOf(x.uuid)} — ${x.why || 'no clear alignment'}`).join(' · ')));
        }
    }
}

/** A signature of what the panel shows, so a poll that changed nothing
 * re-renders nothing (and never under a focused input). */
function signatureOf(groupId) {
    const group = lastNodesById.get(groupId);
    if (!group) return '';
    return JSON.stringify([!!group.alignBypass, chosenRef.get(groupId) || '',
        micsOf(group).map(m => [m.id, m.name, Math.round(m.align || 0), !!m.polarity])]);
}

/** Open (or close) the lane's align panel — the group chip's click, or a
 * mic's badge (passed as `trigger`), which offers that mic as the
 * reference when none is chosen. */
export function toggleAlignPanel(row, trigger = null) {
    trigger = trigger || row.querySelector('.align-btn');
    if (closePopoverOf(trigger)) return;
    const lane = row._lane;
    if (!lane) return;
    const group = groupOf(lane);
    if (!group) return;
    // What is remembered for kits that are gone goes with them.
    [chosenRef, lastReport].forEach(kept => [...kept.keys()].forEach(id => {
        if (!lastNodesById.has(id)) kept.delete(id);
    }));
    if (lane.kind === 'clip' && !(chosenRef.has(group.id) &&
            (chosenRef.get(group.id) === '' || refOf(group.id, micsOf(group))))) chosenRef.set(group.id, lane.id);
    const menu = el('div', 'align-menu');
    menu.dataset.group = group.id;
    render(menu, group.id, lane.kind);
    let sig = signatureOf(group.id);
    const timer = setInterval(() => {
        // The lane was removed with the panel in it: nobody closes that.
        if (!menu.isConnected) { clearInterval(timer); return; }
        const focused = document.activeElement;
        if (focused && menu.contains(focused) && focused.tagName === 'INPUT') return;
        const now = signatureOf(group.id);
        if (now === sig) return;
        sig = now;
        render(menu, group.id, lane.kind);
    }, REFRESH_MS);
    openPopover({ menu, trigger, mount: row.querySelector('.lane-rail'),
                  onClose: () => clearInterval(timer) });
}
