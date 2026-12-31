/**
 * THE BARS MENU (Q23, docs/session_view.md): a popover under the
 * transport's Q line. How many bars the loop that sets Q holds — any
 * whole number typed in — and ÷2, which halves Q: twice as many bars.
 * Each control is one bridge call; the menu follows the view model while
 * it is open (patchBarsPanel).
 */

import { ctx } from './context.js';
import { el, setText } from './sv_util.js';
import { openPopover, closePopoverOf, openPopoverIn, menuNote } from './popover.js';
import { lastVm } from '../session_facts.js';

/** The engine's StackNode::kMaxLoopBars. */
const MAX_LOOP_BARS = 999;

/** Show the published count, and the bar it makes. A count being typed
 * is left alone. */
function patchMenu(menu, vm) {
    const input = menu.querySelector('.bars-count');
    if (document.activeElement !== input) input.value = String(vm.loopBars);
    input.disabled = vm.mapEditsLocked;
    menu.querySelector('.bars-halve').disabled =
        vm.mapEditsLocked || vm.loopBars * 2 > MAX_LOOP_BARS;
    setText(menu.querySelector('.bars-unit'), vm.loopBars === 1 ? 'bar' : 'bars');
    setText(menu.querySelector('.bars-menu-note'),
        `Q is one bar: ${(vm.quantum / vm.sampleRate).toFixed(2)} s. ` +
        'New takes start and stop on bars.');
}

/** Per poll: an open menu follows the view model, and closes with Q. */
export function patchBarsPanel(vm) {
    const menu = openPopoverIn(ctx.els.odometer);
    if (!menu) return;
    if (!vm.qEstablished) closePopoverOf(ctx.els.qInfo);
    else patchMenu(menu, vm);
}

/** Open (or close) the menu. */
export function toggleBarsPanel() {
    const trigger = ctx.els.qInfo;
    if (closePopoverOf(trigger) || !lastVm || !lastVm.qEstablished) return;
    const menu = el('div', 'bars-menu');
    const row = el('div', 'bars-item');
    const input = el('input', 'bars-count mono', {
        type: 'number', min: '1', max: String(MAX_LOOP_BARS), step: '1',
        title: 'How many bars you played in the loop that sets Q: any whole number' });
    const commit = () => {
        const bars = Number(input.value);
        if (Number.isInteger(bars) && bars >= 1 && bars <= MAX_LOOP_BARS) {
            if (bars !== lastVm.loopBars) ctx.cb.onSetLoopBars(bars);
        } else {
            input.value = String(lastVm.loopBars);
        }
    };
    input.addEventListener('change', commit);
    input.addEventListener('keydown', e => { if (e.key === 'Enter') input.blur(); });
    const halve = el('button', 'bars-halve', {
        textContent: '÷2', title: 'Halve Q: twice as many bars in the same loop' });
    halve.addEventListener('click', () => ctx.cb.onSetLoopBars(lastVm.loopBars * 2));
    row.append(el('span', 'bars-label', { textContent: 'The loop is' }), input,
        el('span', 'bars-unit'), halve);
    menu.append(row, menuNote('bars', ''));
    patchMenu(menu, lastVm);
    openPopover({ menu, trigger, mount: ctx.els.odometer });
    input.focus();
    input.select();
}
