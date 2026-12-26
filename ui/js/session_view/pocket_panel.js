/**
 * THE POCKET MENU (docs/pocket.md §5): a popover under a lane's rail,
 * opened from its pocket chip. The verdict of the last pick on top; then
 * the switch — PICK BY ITSELF, the chip's lit state: a long first take
 * recorded here loops its best stretch as soon as it is measured — the
 * LENGTH in whole Qs (blank = by default, the count that lands the loop
 * in 15–20 s), and PICK NOW: the same pick on the take as it is, one
 * region edit (⌘Z undoes). Each control is one bridge call; the rows
 * re-read the published graph while the menu is open.
 */

import { ctx } from './context.js';
import { el } from './sv_util.js';
import { openPopover, closePopoverOf, menuNote } from './popover.js';
import { lastNodesById } from '../session_facts.js';

/* How often an open menu re-reads the graph (ms). */
const REFRESH_MS = 150;

const factsOf = node => ({
    auto: !!(node.pocket && node.pocket.auto),
    length: (node.pocket && node.pocket.length) || 0,
    verdict: (node.pocket && node.pocket.verdict) || '',
});

/** (Re)build the menu's contents from the graph as published. */
function render(menu, id) {
    const node = lastNodesById.get(id);
    if (!node) return;
    const { auto, length, verdict } = factsOf(node);
    menu.replaceChildren();
    menu.appendChild(menuNote('pocket', verdict ||
        'Pocket finds the stretch of a long take you played best and loops it.'));

    const row = el('div', 'pocket-item');
    const sw = el('button', 'pocket-action pocket-auto' + (auto ? ' on' : ''), {
        textContent: auto ? 'Picks by itself' : 'Pick by itself',
        title: auto
            ? 'On: a long take recorded here loops its best stretch as soon as it lands. Click to turn off'
            : 'Turn on: a long take recorded here loops its best stretch as soon as it lands' });
    // Each control sends the menu's state as it stands, never the facts
    // it was drawn from: a click can land before the graph republishes.
    const lengthNow = () => {
        const v = input.value.trim() === '' ? 0 : Math.round(Number(input.value));
        return Number.isFinite(v) && v >= 0 ? v : null;
    };
    sw.addEventListener('click', () => {
        const v = lengthNow();
        ctx.cb.onSetPocket(id, !sw.classList.contains('on'), v === null ? length : v);
    });
    const label = el('span', 'pocket-label', { textContent: 'Length' });
    const input = el('input', 'pocket-length mono', {
        type: 'number', min: '0', step: '1', placeholder: 'auto',
        value: length > 0 ? String(length) : '',
        title: 'The loop, in whole Qs. Blank: the count that lands it in 15–20 s' });
    input.addEventListener('change', () => {
        const v = lengthNow();
        if (v !== null) ctx.cb.onSetPocket(id, sw.classList.contains('on'), v);
    });
    input.addEventListener('keydown', e => { if (e.key === 'Enter') input.blur(); });
    const unit = el('span', 'pocket-unit mono', { textContent: 'Q' });
    row.append(sw, label, input, unit);
    menu.appendChild(row);

    const actions = el('div', 'pocket-actions');
    const now = el('button', 'pocket-action pocket-now', {
        textContent: 'Pick now',
        title: 'Loop the best stretch of the take as it is (one undo step)' });
    now.addEventListener('click', async () => {
        now.disabled = true;
        const v = lengthNow();
        await ctx.cb.onPocketPick(id, v === null ? length : v);
        if (menu.isConnected) render(menu, id);
    });
    actions.append(now);
    menu.appendChild(actions);
}

const signatureOf = id => {
    const node = lastNodesById.get(id);
    return node ? JSON.stringify(factsOf(node)) : '';
};

/** Open (or close) the lane's pocket menu. */
export function togglePocketPanel(row) {
    const trigger = row.querySelector('.pocket-btn');
    if (!trigger || closePopoverOf(trigger)) return;
    const lane = row._lane;
    if (!lane) return;
    const menu = el('div', 'pocket-menu');
    menu.dataset.node = lane.id;
    render(menu, lane.id);
    let sig = signatureOf(lane.id);
    const timer = setInterval(() => {
        if (!menu.isConnected) return;
        const focused = document.activeElement;
        if (focused && menu.contains(focused) && focused.tagName === 'INPUT') return;
        const now = signatureOf(lane.id);
        if (now === sig) return;
        sig = now;
        render(menu, lane.id);
    }, REFRESH_MS);
    openPopover({ menu, trigger, mount: row.querySelector('.lane-rail'),
                  onClose: () => clearInterval(timer) });
}
