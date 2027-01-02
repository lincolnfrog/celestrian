/**
 * The built-in synth's card and drawer (docs/synth.md §9.4) against the
 * mock page: added from the ＋ of a track's effects row, played from the
 * dials and pills of the drawer in the edit bar, and — because it is the
 * selected track's — following the selection without moving a lane.
 */

import { test, expect } from '@playwright/test';
import { boot, call, node, laneOf, centreOf, dragBy, undo }
    from './helpers.js';

const drawer = page => page.locator('#region-dock .synth-drawer');
const dial = (page, key) => page.locator(`.synth-dial[data-key="${key}"]`);
const synth = async (page, id) =>
    (await node(page, id)).effects.chain.find(s => s.type === 'synth');

/** A session with one empty track, its synth added by hand. */
async function withSynth(page) {
    await boot(page);
    const id = await call(page, 'createNode', 'clip', '');
    await laneOf(page, id).locator('.fx-btn').click();
    await page.locator('.fx-add').click();
    await page.locator('.fx-picker-synth').click();
    await expect(drawer(page)).toBeVisible();
    return id;
}

test.describe('The synth', () => {

    test('＋ adds it to a track that can take it, and its drawer opens', async ({ page }) => {
        const id = await withSynth(page);
        const entry = await synth(page, id);
        expect(entry.enabled).toBe(true);
        await expect(page.locator('.fx-synth .fx-synth-name')).toContainText('Dusty Rhodes');
        await expect(drawer(page).locator('.synth-name')).toHaveText('Dusty Rhodes');
        // The rack's first card: everything after it shapes it.
        await expect(page.locator('.fx-body .fx-card').first()).toHaveClass(/fx-synth/);
        // One to a track.
        await page.locator('.fx-add').click();
        await expect(page.locator('.fx-picker')).toBeVisible();
        await expect(page.locator('.fx-picker-synth')).toHaveCount(0);
        await page.keyboard.press('Escape');

        await undo(page);
        await expect(page.locator('.fx-synth')).toHaveCount(0);
        await expect(drawer(page)).toBeHidden();
    });

    test('a track with a recorded sound is not offered it', async ({ page }) => {
        await boot(page, { scenario: 'stack-with-clips' });
        await laneOf(page, 'clip-1').locator('.fx-btn').click();
        await page.locator('.fx-add').click();
        await expect(page.locator('.fx-picker-item').first()).toBeVisible();
        await expect(page.locator('.fx-picker-synth')).toHaveCount(0);
    });

    test('a dial drags, steps with the arrows, and double-click rests it', async ({ page }) => {
        const id = await withSynth(page);
        const tone = dial(page, 'm0').locator('.synth-knob');
        await expect(dial(page, 'm0').locator('.synth-dial-label')).toHaveText('tone');
        await dragBy(page, await centreOf(tone), 0, { dy: -42 });
        await expect.poll(async () => (await synth(page, id)).m0).toBeCloseTo(0.8, 1);
        await expect(dial(page, 'm0').locator('.synth-dial-value')).toHaveText('80');
        await page.keyboard.press('ArrowDown');
        await expect.poll(async () => (await synth(page, id)).m0).toBeCloseTo(0.78, 2);
        await tone.dblclick();
        await expect.poll(async () => (await synth(page, id)).m0).toBeCloseTo(0.5, 5);

        // A dial with steps lands on them.
        await dragBy(page, await centreOf(dial(page, 'arp_octaves').locator('.synth-knob')),
            0, { dy: -60 });
        await expect.poll(async () => (await synth(page, id)).arp_octaves).toBe(2);
    });

    test('sounds, mutations and the way back', async ({ page }) => {
        const id = await withSynth(page);
        const name = drawer(page).locator('.synth-name');
        const back = drawer(page).locator('.synth-back');
        await expect(back).toBeDisabled();
        await drawer(page).getByRole('button', { name: 'Tape Pad' }).click();
        await expect(name).toHaveText('Tape Pad');
        await expect(drawer(page).locator('.synth-materials .on')).toHaveText('Tape Pad');
        await drawer(page).locator('.synth-mutate').click();
        // No longer the sound of its name: it says so, and no pill is lit.
        await expect(name).toHaveText('Tape Pad · mutated');
        await expect(drawer(page).locator('.synth-materials .on')).toHaveCount(0);
        await back.click();
        await back.click();
        await expect(name).toHaveText('Dusty Rhodes');
        await drawer(page).locator('.synth-forward').click();
        await expect(name).toHaveText('Tape Pad');
        expect((await synth(page, id)).synth.forward).toBe(true);
    });

    test('the arp: its switch on the card and in the drawer, its choices, its rhythm',
         async ({ page }) => {
        const id = await withSynth(page);
        await drawer(page).getByRole('button', { name: 'ARP', exact: true }).click();
        await expect(page.locator('.fx-synth-arp')).toHaveClass(/\bon\b/);
        await drawer(page).getByRole('button', { name: 'Turing' }).click();
        await drawer(page).getByRole('button', { name: 'Q/16', exact: true }).click();
        await expect.poll(async () => {
            const s = await synth(page, id);
            return [s.arp_on, s.arp_pat, s.arp_div];
        }).toEqual([1, 5, 6]);
        const steps = drawer(page).locator('.synth-steps i');
        await expect(steps).toHaveCount(16);
        await call(page, 'setSlotParam', id, (await synth(page, id)).slot, 'arp_density', 5 / 16);
        await expect(drawer(page).locator('.synth-steps i.plays')).toHaveCount(5);
        await page.locator('.fx-synth-arp').click();
        await expect.poll(async () => (await synth(page, id)).arp_on).toBe(0);
    });

    test('a recipe pasted in: its labels and variations show; a bad one says why',
         async ({ page }) => {
        const id = await withSynth(page);
        await drawer(page).locator('.synth-recipe-btn').click();
        const text = drawer(page).locator('.synth-recipe-text');
        await expect(text).toHaveValue(/"name": "Dusty Rhodes"/);
        const note = drawer(page).locator('.synth-recipe-note');

        await text.fill('{ "name": ');
        await drawer(page).locator('.synth-recipe-load').click();
        await expect(note).toHaveClass(/bad/);
        expect((await synth(page, id)).name).toBe('Dusty Rhodes');

        await text.fill(JSON.stringify({
            name: 'Night Bus', macros: [{ label: 'fog', default: 0.25 }],
            variations: [{ name: 'dark' }, { name: 'wet' }] }));
        await drawer(page).locator('.synth-recipe-load').click();
        await expect(note).toHaveText('Loaded.');
        await drawer(page).locator('.synth-recipe-btn').click();
        await expect(drawer(page).locator('.synth-name')).toHaveText('Night Bus');
        await expect(dial(page, 'm0').locator('.synth-dial-label')).toHaveText('fog');
        await expect(dial(page, 'm0').locator('.synth-dial-value')).toHaveText('25');
        await drawer(page).getByRole('button', { name: 'wet' }).click();
        await expect.poll(async () => (await synth(page, id)).variation).toBe(1);
        // The built-in sounds are one press away.
        await drawer(page).locator('.synth-sounds').click();
        await expect(drawer(page).getByRole('button', { name: 'Rubber Bass' })).toBeVisible();
    });

    test('the drawer follows the selection and never moves a lane', async ({ page }) => {
        const id = await withSynth(page);
        const other = await call(page, 'createNode', 'clip', '');
        await expect(laneOf(page, other)).toBeVisible();
        const place = async () => ({
            // Its place in the page, whatever a click scrolled to.
            lane: await laneOf(page, other).evaluate(n => [n.offsetTop, n.offsetHeight]),
            dock: await page.locator('#region-dock').boundingBox(),
        });
        const before = await place();
        await laneOf(page, other).locator('.rail-name').click();
        await expect(drawer(page)).toBeHidden();
        expect(await place()).toEqual(before);
        await laneOf(page, id).locator('.rail-name').click();
        await expect(drawer(page)).toBeVisible();
        expect(await place()).toEqual(before);

        await drawer(page).locator('.synth-close').click();
        await expect(drawer(page)).toBeHidden();
        const closed = await place();
        expect(closed.lane).toEqual(before.lane);
        expect(closed.dock.height).toBeLessThan(before.dock.height);
        await page.locator('.fx-synth-name').click();
        await expect(drawer(page)).toBeVisible();
    });

    test('Learn binds what is clicked to the control moved next', async ({ page }) => {
        const id = await withSynth(page);
        const before = await synth(page, id);
        const move = (label, place) => page.evaluate(async ([l, p]) =>
            (await import('/js/mock/synth.js')).moveMockControl(l, p), [label, place]);
        const m0 = dial(page, 'm0');
        const tape = drawer(page).getByRole('button', { name: 'Tape Pad' });
        await drawer(page).locator('.synth-learn').click();
        await expect(m0).toHaveAttribute('data-bound', 'CC 74');
        await m0.locator('.synth-knob').click();
        await expect(m0).toHaveClass(/learn-now/);
        await move('CC 20', 0.1);
        await expect(m0).toHaveAttribute('data-bound', 'CC 20');
        await expect(m0).not.toHaveClass(/learn-now/);
        // Here a click binds: nothing it was on was turned or loaded.
        await tape.click();
        await expect(tape).toHaveClass(/learn-now/);
        await move('Pad 50', 1);
        await expect(tape).toHaveAttribute('data-bound', 'Pad 50');
        // A second click unbinds.
        await tape.click();
        await tape.click();
        await expect(tape).toHaveAttribute('data-bound', '—');
        const after = await synth(page, id);
        expect([after.m0, after.name]).toEqual([before.m0, before.name]);
        await drawer(page).locator('.synth-learn-reset').click();
        await expect(m0).toHaveAttribute('data-bound', 'CC 74');

        // From the keyboard: ↵ picks a knob, its arrows do not turn it, and
        // Escape leaves learning and not the drawer.
        await m0.locator('.synth-knob').focus();
        await page.keyboard.press('Enter');
        await expect(m0).toHaveClass(/learn-now/);
        await page.keyboard.press('ArrowUp');
        expect((await synth(page, id)).m0).toBe(before.m0);
        await page.keyboard.press('Escape');
        await expect(drawer(page)).not.toHaveClass(/learning/);
        await expect(drawer(page)).toBeVisible();
        // The recipe's text makes way for the dials.
        await drawer(page).locator('.synth-recipe-btn').click();
        await drawer(page).locator('.synth-learn').click();
        await expect(m0).toBeVisible();
        await drawer(page).locator('.synth-learn-done').click();
        await expect(drawer(page)).not.toHaveClass(/learning/);
        await tape.click();
        await expect.poll(async () => (await synth(page, id)).name).toBe('Tape Pad');

        // A knob that does not hold its dial shows where it stands.
        const ghost = m0.locator('.synth-knob-ghost');
        await expect(ghost).toBeHidden();
        await move('CC 74', 0.9);
        await expect(ghost).toBeVisible();

        await drawer(page).locator('.synth-mono').click();
        await expect(drawer(page).locator('.synth-mono')).toHaveText('Mono');
    });

    test('everything in the drawer fits at 1280 wide', async ({ page }) => {
        await withSynth(page);
        const spills = await drawer(page).evaluate(root => {
            const box = root.getBoundingClientRect();
            const strip = root.querySelector('.synth-materials');
            if (strip.scrollWidth > strip.clientWidth) return ['the sounds'];
            return [...root.querySelectorAll('button, .synth-dial')]
                .filter(n => n.offsetParent)
                .filter(n => {
                    const r = n.getBoundingClientRect();
                    return r.right > box.right + 0.5 || r.bottom > box.bottom + 0.5 ||
                        n.scrollWidth > n.clientWidth + 1;
                }).map(n => n.className + ' ' + n.textContent);
        });
        expect(spills).toEqual([]);
    });
});
