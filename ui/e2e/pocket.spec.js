/**
 * Pocket e2e (docs/pocket.md §5), against the mock: the pocket chip on
 * a track's rail opens its menu; PICK BY ITSELF lights the chip; a long
 * take recorded there lands its pick and the status line reads the
 * verdict; PICK NOW on an unlit track does the same by hand; ⌘Z gives
 * the whole take back. The mock's candidates are canned (mock/pocket.js):
 * this pins the controls, never the pick.
 */

import { test, expect } from '@playwright/test';
import { boot, call, mock, node, laneOf, undo } from './helpers.js';

/** A first loop on a fresh track: it sets Q. Answers Q. */
async function withQ(page) {
    const first = await call(page, 'createNode', 'clip', '');
    await call(page, 'startRecordingInNode', first);
    await mock(page, 'advanceBy', 1000);
    await call(page, 'stopRecordingInNode', first);
    await mock(page, 'advanceBy', 10);
    return (await node(page, first)).duration;
}

/** A take of `q` Qs recorded on `id` (it ends on the next Q line). */
async function longTake(page, id, q, Q) {
    await call(page, 'startRecordingInNode', id);
    await mock(page, 'advanceBy', Q + q * Q - Q / 2);
    await call(page, 'stopRecordingInNode', id);
    await mock(page, 'advanceBy', 2 * Q);
    await expect.poll(async () => (await node(page, id)).isRecording).toBe(false);
}

test.describe('Pocket', () => {

    let Q = 0;
    test.beforeEach(async ({ page }) => {
        await boot(page);
        Q = await withQ(page);
    });

    test('the chip lights Pick by itself; a long take lands its pick and says so', async ({ page }) => {
        const id = await call(page, 'createNode', 'clip', '');
        const lane = laneOf(page, id);
        const chip = lane.locator('.pocket-btn');
        await expect(chip).not.toHaveClass(/\bon\b/);
        await chip.click();
        const menu = lane.locator('.pocket-menu');
        await expect(menu).toBeVisible();
        await menu.locator('.pocket-length').fill('4');
        await menu.locator('.pocket-length').press('Enter');
        await expect.poll(async () => ((await node(page, id)).pocket || {}).length).toBe(4);
        await menu.locator('.pocket-auto').click();
        await expect.poll(async () => ((await node(page, id)).pocket || {}).auto).toBe(true);
        await expect(chip).toHaveClass(/\bon\b/);
        await expect(chip).toHaveAttribute('title', /4Q long/);
        await page.keyboard.press('Escape');

        await longTake(page, id, 12, Q);
        await expect.poll(async () => (await node(page, id)).loopEnd).toBeGreaterThan(0);
        await expect(page.locator('#log-line')).toHaveText(/^Pocket: 1–4 of \d+ · 4Q/);

        await undo(page);
        await expect.poll(async () => (await node(page, id)).loopEnd).toBe(0);
        expect((await node(page, id)).duration % Q).toBe(0);
    });

    test('Pick now loops the best stretch of a take recorded unlit', async ({ page }) => {
        const id = await call(page, 'createNode', 'clip', '');
        await longTake(page, id, 12, Q);
        expect((await node(page, id)).loopEnd).toBe(0);
        const lane = laneOf(page, id);
        await lane.locator('.pocket-btn').click();
        const menu = lane.locator('.pocket-menu');
        await menu.locator('.pocket-length').fill('2');
        await menu.locator('.pocket-length').press('Enter');
        await expect.poll(async () => ((await node(page, id)).pocket || {}).length).toBe(2);
        await menu.locator('.pocket-now').click();
        await expect.poll(async () => (await node(page, id)).loopEnd).toBeGreaterThan(0);
        await expect(page.locator('#log-line')).toHaveText(/Pocket: 1–2 of \d+ · 2Q.*⌘Z to undo/);
        await expect(menu.locator('.pocket-menu-note')).toHaveText(/^Pocket: 1–2 of \d+/);
    });
});
