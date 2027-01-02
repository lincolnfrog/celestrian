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

const shown = vm => (vm.loopBars === null ? '' : String(vm.loopBars));

/** Show the published count, and the bar it makes. A count being typed
 * is left alone. */
function patchMenu(menu, vm) {
    const input = menu.querySelector('.bars-count');
    if (menu._standing.calls === 0) menu._standing.count = vm.loopBars;
    if (document.activeElement !== input) input.value = shown(vm);
    input.disabled = vm.mapEditsLocked;
    menu.querySelector('.bars-halve').disabled = vm.mapEditsLocked ||
        vm.loopBars === null || vm.loopBars * 2 > MAX_LOOP_BARS;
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
        placeholder: '—', ariaLabel: 'Bars in the loop that sets Q',
        title: 'How many bars you played in the loop that sets Q: any whole number' });
    // ONE CALL AT A TIME: ÷2 pressed on a count just typed halves the Q
    // that count made. `standing.count` is what the engine last agreed
    // to; with no call out, the polls keep it (patchMenu).
    const standing = menu._standing = { count: lastVm.loopBars, calls: 0 };
    let last = Promise.resolve();
    const ask = barsOf => {
        standing.calls++;
        last = last.then(async () => {
            const bars = barsOf();
            if (bars === standing.count) return;
            if (await ctx.cb.onSetLoopBars(bars)) standing.count = bars;
            else input.value = shown(lastVm);  // refused: what stands
        }).finally(() => { standing.calls--; });
    };
    input.addEventListener('change', () => {
        const bars = Number(input.value);
        if (Number.isInteger(bars) && bars >= 1 && bars <= MAX_LOOP_BARS) ask(() => bars);
        else input.value = shown(lastVm);
    });
    input.addEventListener('keydown', e => { if (e.key === 'Enter') input.blur(); });
    const halve = el('button', 'bars-halve', {
        textContent: '÷2', title: 'Halve Q: twice as many bars in the same loop' });
    halve.addEventListener('click', () => ask(() => standing.count * 2));
    row.append(el('span', 'bars-label', { textContent: 'The loop is' }), input,
        el('span', 'bars-unit'), halve);
    menu.append(row, menuNote('bars', ''));
    patchMenu(menu, lastVm);
    openPopover({ menu, trigger, mount: ctx.els.odometer,
                  onClose: () => trigger.setAttribute('aria-expanded', 'false') });
    trigger.setAttribute('aria-expanded', 'true');
    input.focus();
    input.select();
}
