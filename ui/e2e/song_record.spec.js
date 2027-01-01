/**
 * SEQUENCER RECORD — e2e (docs/sequencer.md §17; twins:
 * song_record_tests.cc and the journeys of
 * differential/journeys_record.mjs). A song written by playing the
 * grid's live column, under real pointer input.
 */

import { test, expect } from '@playwright/test';
import {
    boot, call, mock, root, node, seqOf, quantum, laneOf, undo,
    recordDefinerAndTake,
} from './helpers.js';

const gridOf = page => page.locator('.lane-seq');
const recordOf = page => gridOf(page).locator('.seq-record');
/** Child `ci`'s pad in the live column. */
const livePad = (page, ci) => gridOf(page).locator('.seq-body .seq-grid-row').nth(ci + 1)
    .locator('.seq-col.live .seq-pad');
const lengths = async (page, Q) => (await seqOf(page)).steps.map(s => s.len / Q).join(' ');

/** A 1Q loop and a 4Q loop, the root's grid open. */
async function twoLoops(page) {
    await boot(page);
    const Q = await quantum(page);
    const ids = await recordDefinerAndTake(page, Q, 4);
    await page.locator('#root-seq-btn').click();
    await expect(recordOf(page)).toBeVisible();
    return { Q, ...ids };
}

test('Record over two loops: a pad lands on the next bar line, the column grows, off holds the sound', async ({ page }) => {
    const { Q, id1, id2 } = await twoLoops(page);
    const advance = q => mock(page, 'advanceBy', q * Q);
    const grid = gridOf(page);

    await recordOf(page).click();
    await expect(recordOf(page)).toHaveClass(/\bon\b/);
    await expect(grid.locator('.seq-hcell.live')).toHaveCount(1);
    await expect(page.locator('#root-seq-btn')).toHaveText(/^● seq·/);
    expect((await root(page)).isPlaying).toBe(true);

    await advance(4.5);
    const before = await lengths(page, Q);
    await livePad(page, 1).click();
    await expect(grid.locator('.seq-hcell')).toHaveCount(2);
    await expect(livePad(page, 1)).toHaveClass(/landing/);
    await expect(livePad(page, 1)).not.toHaveClass(/\bon\b/);
    expect((await lengths(page, Q)).split(' ')[0]).toBe(before);
    // The lane it silences is dim across the frame; the other is not.
    await expect(laneOf(page, id2).locator('.seq-dim')).toHaveCount(1);
    await expect(laneOf(page, id1).locator('.seq-dim')).toHaveCount(0);

    // Taken back before the line: no step.
    await livePad(page, 1).click();
    await expect(grid.locator('.seq-hcell')).toHaveCount(1);
    await livePad(page, 1).click();
    await expect(grid.locator('.seq-hcell')).toHaveCount(2);
    await advance(1);
    await expect(livePad(page, 1)).not.toHaveClass(/landing/);

    // The live column grows, and stays wide enough to play.
    await advance(20);
    await expect.poll(() => lengths(page, Q)).toBe(before + ' 21');
    await livePad(page, 0).click();
    await advance(1);
    // (One read of both: a poll may rebuild the grid between two.)
    await expect.poll(() => grid.evaluate(row => {
        const width = cls => row.querySelector(cls).getBoundingClientRect().width;
        return width('.seq-hcell.live') / width('.seq-head');
    })).toBeGreaterThan(0.2);

    // The steps behind the live one are not edited while it is written.
    const song = JSON.stringify((await seqOf(page)).gates);
    const behind = await grid.evaluate(row => {
        const box = row.querySelector('.seq-pad').getBoundingClientRect();
        return { x: box.x + box.width / 2, y: box.y + box.height / 2 };
    });
    await page.mouse.click(behind.x, behind.y);
    expect(JSON.stringify((await seqOf(page)).gates)).toBe(song);

    await recordOf(page).click();
    await expect(grid.locator('.seq-held')).toHaveCount(1);
    await expect(grid.locator('.seq-hcell.live')).toHaveCount(0);
    expect((await seqOf(page)).live).toBe('holding');

    await grid.locator('.seq-from-top').click();
    await expect.poll(async () => (await seqOf(page)).live).toBe(undefined);
    await expect(page.locator('#root-seq-btn')).toHaveText(/^seq·/);
});

test('an empty song: Record waits, the first take starts it, the next opens a step; a pad plays under a take', async ({ page }) => {
    await boot(page);
    const Q = await quantum(page);
    const advance = q => mock(page, 'advanceBy', q * Q);
    const a = await call(page, 'createNode', 'clip', '');
    await page.locator('#root-seq-btn').click();
    await recordOf(page).click();
    await expect(gridOf(page).locator('.seq-waiting')).toHaveCount(1);

    await call(page, 'startRecordingInNode', a);
    await advance(1);
    await call(page, 'stopRecordingInNode', a);
    await mock(page, 'advanceBy', 0);
    await expect(gridOf(page).locator('.seq-hcell.live')).toHaveCount(1);

    const b = await call(page, 'createNode', 'clip', '');
    await call(page, 'startRecordingInNode', b);
    await advance(1.5);
    await expect(recordOf(page)).toBeDisabled();
    await livePad(page, 0).click();
    await expect(livePad(page, 0)).not.toHaveClass(/\bon\b/);
    await advance(2);
    await call(page, 'stopRecordingInNode', b);
    await advance(1);
    await expect(recordOf(page)).toBeEnabled();
    const { gates } = await seqOf(page);
    expect(gates[b].map(Number).join('')).toMatch(/^0+1+$/);
    expect(gates[a].map(Number).join('')).toMatch(/^1+0+$/);

    // One undo takes the take and its step.
    await undo(page);
    await expect.poll(async () => (await node(page, b)).duration).toBe(0);
    expect((await seqOf(page)).gates[b]).toBe(undefined);
});

test('the live pads take the keyboard, and the grid stays put as the bars go by', async ({ page }) => {
    const { Q } = await twoLoops(page);
    const advance = q => mock(page, 'advanceBy', q * Q);
    await recordOf(page).click();
    await advance(4.5);

    // A bar line passes: the column grows, and its elements stand.
    await livePad(page, 1).focus();
    await page.evaluate(() => { document.activeElement.dataset.kept = 'yes'; });
    const length = gridOf(page).locator('.seq-hcell.live .seq-hlen');
    const before = await length.textContent();
    await advance(3);
    await expect(length).not.toHaveText(before);
    await expect(page.locator(':focus')).toHaveAttribute('data-kept', 'yes');

    // Space presses the pad and not the transport; the focus follows the
    // pad into the step it opened.
    await page.keyboard.press('Space');
    await expect(gridOf(page).locator('.seq-hcell')).toHaveCount(2);
    await expect(livePad(page, 1)).not.toHaveClass(/\bon\b/);
    await expect(livePad(page, 1)).toBeFocused();
    expect((await root(page)).isPlaying).toBe(true);
    await page.keyboard.press('Enter');
    await expect(gridOf(page).locator('.seq-hcell')).toHaveCount(1);
});
