/**
 * Mic alignment e2e (docs/mic_align.md §7), against the mock's drum-kit
 * scenario: the group's align chip opens the panel; ALIGN NOW pulls the
 * mics (chips light with their figures, the snare bottom wears Ø, the
 * status line names the reference); HEAR UNALIGNED strikes the chips
 * and keeps the figures; a mic's Ø toggles its polarity; ⌘Z steps back.
 */

import { test, expect } from '@playwright/test';
import { boot, call, node, laneOf, undo } from './helpers.js';

const KIT = 'kit';

test.describe('Mic alignment', () => {

    test.beforeEach(async ({ page }) => {
        await boot(page, { scenario: 'drum-kit' });
    });

    test('the group chip opens the panel; Align now pulls the mics; the chips say how late', async ({ page }) => {
        const kit = laneOf(page, KIT);
        const chip = kit.locator('.align-btn');
        await expect(chip).toHaveText('align');
        await expect(chip).toBeEnabled();
        // A mic wears no badge before anything is stored.
        await expect(laneOf(page, 'room').locator('.align-badge')).toHaveCount(0);

        await chip.click();
        const panel = kit.locator('.align-menu');
        await expect(panel).toBeVisible();
        await expect(panel.locator('.align-item')).toHaveCount(6);
        await expect(panel.locator('.align-action.align-hear')).toBeDisabled();

        await panel.locator('.align-action.align-now').click();
        await expect.poll(async () => (await node(page, 'room')).align).toBeGreaterThan(0);
        await expect(page.locator('#log-line')).toHaveText(/Aligned 5 mics to Snare top/);
        await expect(chip).toHaveText('aligned');
        await expect(chip).toHaveClass(/\bon\b/);
        await expect(laneOf(page, 'room').locator('.align-badge')).toHaveText(/9\.9 ms/);
        await expect(laneOf(page, 'snare-bottom').locator('.align-badge')).toHaveText(/Ø/);
        await expect(laneOf(page, 'snare-top').locator('.align-badge')).toHaveCount(0);
        // The panel stays open and shows the figures.
        await expect(panel.locator('.align-item[data-mic="room"] .align-val')).toHaveText(/9\.9 ms/);
        await expect(panel.locator('.align-action.align-now')).toHaveText('Align again');

        // ⌘Z: the kit as recorded again, in one step.
        await page.keyboard.press('Escape');
        await undo(page);
        await expect.poll(async () => (await node(page, 'room')).align).toBe(0);
        await expect(chip).toHaveText('align');
        await expect(laneOf(page, 'room').locator('.align-badge')).toHaveCount(0);
    });

    test('Hear unaligned strikes the chips and keeps the figures; Ø flips one mic', async ({ page }) => {
        await call(page, 'alignMics', KIT);
        const kit = laneOf(page, KIT);
        const chip = kit.locator('.align-btn');
        await expect(chip).toHaveText('aligned');
        await chip.click();
        const panel = kit.locator('.align-menu');
        await panel.locator('.align-action.align-hear').click();
        await expect.poll(async () => (await node(page, KIT)).alignBypass).toBe(true);
        await expect(chip).toHaveClass(/\bbypassed\b/);
        await expect(laneOf(page, 'room').locator('.align-badge')).toHaveClass(/\bbypassed\b/);
        await expect(laneOf(page, 'room').locator('.align-badge')).toHaveText(/9\.9 ms/);
        await expect(panel.locator('.align-action.align-hear')).toHaveText('Hear aligned');
        await expect(page.locator('#log-line')).toHaveText(/as recorded/);

        // Ø on the overhead: its polarity flips, nothing else moves.
        await panel.locator('.align-item[data-mic="oh-l"] .align-pol').click();
        await expect.poll(async () => (await node(page, 'oh-l')).polarity).toBe(true);
        const before = (await node(page, 'oh-l')).align;
        await expect(laneOf(page, 'oh-l').locator('.align-badge')).toHaveText(/Ø/);
        expect((await node(page, 'oh-l')).align).toBe(before);
        await expect(panel.locator('.align-item[data-mic="oh-l"] .align-pol')).toHaveClass(/\bon\b/);
    });

    test('a mic’s badge opens the panel with that mic as the reference offer', async ({ page }) => {
        await call(page, 'alignMics', KIT);
        const room = laneOf(page, 'room');
        await room.locator('.align-badge').click();
        const panel = room.locator('.align-menu');
        await expect(panel).toBeVisible();
        await expect(panel.locator('.align-item.ref')).toHaveAttribute('data-mic', 'room');
        await expect(panel.locator('.align-menu-note').first()).toHaveText(/Room keeps its timing/);
        await panel.locator('.align-action.align-now').click();
        await expect.poll(async () => (await node(page, 'room')).align).toBe(0);
        await expect.poll(async () => (await node(page, 'snare-top')).align).toBeLessThan(0);
        await expect(page.locator('#log-line')).toHaveText(/to Room/);
    });
});
