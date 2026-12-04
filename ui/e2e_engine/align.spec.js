/**
 * MIC ALIGNMENT on the real engine (docs/mic_align.md §9): the headless
 * server's input becomes one noise source heard by three mics 0 / 97 /
 * 613 samples late, the third flipped; a group of three tracks records
 * it as one take; ALIGN NOW in the real UI must find exactly those
 * delays and that polarity, as one undo step, and the chips must say so.
 */

import { test, expect } from '@playwright/test';
import { openEngine, engine, call, state, findNode, newGroup, newClip, recGroup }
    from './engine_helpers.mjs';

const Q = 44100;
const DELAYS = [0, 97, 613];

test.afterEach(async ({ page }) => {
    // The chirp is every other spec's instrument: give it back.
    await engine(page, 'input', { kind: 'chirp' });
});

test('a 3-mic kit heard through 0 / 97 / 613 samples aligns to those delays, the flipped mic Ø', async ({ page }) => {
    await openEngine(page);
    await engine(page, 'input', { kind: 'noise', gain: 0.5, delays: DELAYS, flips: [false, false, true] });
    const g = await newGroup(page);
    const mics = [];
    for (let c = 0; c < 3; ++c) {
        const id = await newClip(page, g);
        await call(page, 'setNodeInput', id, c);
        mics.push(id);
    }
    const members = await recGroup(page, g, 2 * Q);
    expect(members).toEqual(mics);
    let st = await state(page);
    for (const id of mics) {
        expect(findNode(st, id).duration).toBe(2 * Q);
        expect(findNode(st, id).align).toBe(0);
    }

    // The group's chip opens the panel; Align now measures the kit.
    const kit = page.locator(`.lane[data-id="${g}"]`);
    const chip = kit.locator('.align-btn');
    await expect(chip).toHaveText('align');
    await chip.click();
    const panel = kit.locator('.align-menu');
    await expect(panel.locator('.align-item')).toHaveCount(3);
    await panel.locator('.align-action.align-now').click();
    await expect.poll(async () => findNode(await state(page), mics[2]).align).toBe(613);
    st = await state(page);
    expect(findNode(st, mics[0]).align).toBe(0);
    expect(findNode(st, mics[1]).align).toBe(97);
    expect(findNode(st, mics[1]).polarity).toBe(false);
    expect(findNode(st, mics[2]).polarity).toBe(true);
    // Nothing else moved: one take still.
    expect(findNode(st, mics[1]).origin).toBe(findNode(st, mics[0]).origin);
    expect(findNode(st, mics[2]).retime).toBe(0);
    await expect(chip).toHaveText('aligned');
    await expect(page.locator(`.lane[data-id="${mics[2]}"] .align-badge`)).toHaveText(/13\.9 ms Ø/);
    await expect(page.locator('#log-line')).toHaveText(/Aligned 2 mics/);

    // The A/B: bypassed, the facts stay.
    await panel.locator('.align-action.align-hear').click();
    await expect.poll(async () => findNode(await state(page), g).alignBypass).toBe(true);
    expect(findNode(await state(page), mics[2]).align).toBe(613);
    await expect(chip).toHaveClass(/\bbypassed\b/);

    // One undo step for the bypass, one for the whole alignment.
    await page.keyboard.press('Escape');
    expect(await call(page, 'undo')).toBe(true);
    expect(findNode(await state(page), g).alignBypass).toBe(false);
    expect(await call(page, 'undo')).toBe(true);
    st = await state(page);
    expect(findNode(st, mics[2]).align).toBe(0);
    expect(findNode(st, mics[2]).polarity).toBe(false);
    await expect(chip).toHaveText('align');
});
