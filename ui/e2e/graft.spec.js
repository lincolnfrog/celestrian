/**
 * THE GRAFT, by hand (design_language.md Q13 for groups), on the mock
 * page: a kit recorded as one take sets the tempo; a new track added to
 * the kit and recorded with its own ● is grafted into it — no lock: the
 * kit keeps its Q lamp and its window stays free, and the new track
 * holds one pass of the kit's loop, drawn whole beside the mics and
 * silent wherever the pass did not play. Dragging the kit's window wider
 * moves Q; the new track stays silent in the widened part.
 *
 * Every gesture under test is a real mouse action; the bridge sets the
 * kit up and reads state.
 */

import { test, expect } from '@playwright/test';
import {
    boot, call, root, node, laneOf, quantum, centre, dragTo, tileAtRest,
    recordGroupDefiner, stepUntilCommitted,
} from './helpers.js';

/** The tallest column of `profile` over the fractions [a, b) of it. */
const tallest = (profile, a, b) =>
    Math.max(...profile.slice(Math.floor(a * profile.length), Math.floor(b * profile.length)));

test('a track grafted into the tempo group: one pass in its frame, the group keeps the tempo, its window moves Q over the graft', async ({ page }) => {
    await boot(page);
    const Q = await quantum(page);
    const { group, mics } = await recordGroupDefiner(page, 2, 4 * Q);
    await call(page, 'setLoopPoints', group, Q, 3 * Q);
    const kit = laneOf(page, group);
    await expect(kit.locator('.win-chip.q-definer')).toContainText('sets tempo');
    expect((await root(page)).quantum).toBe(2 * Q);

    // A NEW TRACK IN THE KIT: the kit's ＋, then the menu's default row.
    await kit.locator('.add-clip-btn').click();
    await page.click('.creation-menu .creation-item.default');
    let added = null;
    await expect.poll(async () => {
        added = ((await node(page, group)).nodes || []).find(c => !mics.includes(c.id)) || null;
        return !!added;
    }).toBe(true);
    const lane = laneOf(page, added.id);

    // ITS OWN ● RECORDS, and it is a graft: the kit's window stands.
    await lane.locator('.arm-btn').click();
    await expect.poll(async () => {
        const n = await node(page, added.id);
        return !!(n.isPendingStart || n.isRecording);
    }).toBe(true);
    expect((await node(page, group)).loopEnd).toBe(3 * Q);
    expect((await node(page, mics[0])).duration).toBe(4 * Q);

    // One pass of the kit's loop: it commits by itself, the kit's length
    // at the kit's origin.
    expect(await stepUntilCommitted(page, added.id)).toBe(4 * Q);
    expect((await node(page, added.id)).origin).toBe((await node(page, group)).origin);

    // The kit still sets the tempo — its lamp lit, the trim view — and
    // the new track is one of its mics, drawn whole: sound where the
    // window played, silence outside it.
    await expect.poll(async () => (await root(page)).definerId).toBe(group);
    await expect(kit.locator('.win-chip.q-definer')).toContainText('sets tempo');
    await expect(kit.locator('.tempo-chip')).toBeVisible();
    await expect(kit.locator('.tempo-chip')).not.toHaveClass(/offer/);
    const drawn = await tileAtRest(page, added.id);
    expect(tallest(drawn, 0.02, 0.23)).toBeLessThanOrEqual(1);
    expect(tallest(drawn, 0.3, 0.7)).toBeGreaterThan(2);
    expect(tallest(drawn, 0.77, 0.98)).toBeLessThanOrEqual(1);

    // DRAG THE KIT'S WINDOW WIDER: its end bracket to the end of the take.
    await kit.locator('.rail-name').click();
    const end = kit.locator('.win-bracket.end');
    let grab = null;
    await expect.poll(async () => !!(grab = await end.boundingBox())).toBe(true);
    const body = await kit.locator('.lane-body').boundingBox();
    await dragTo(page, centre(grab), body.x + body.width + 12, { steps: 8 });
    await expect.poll(async () => (await node(page, group)).loopEnd).toBe(4 * Q);
    await expect.poll(async () => (await root(page)).quantum).toBe(3 * Q);
    expect((await root(page)).definerId).toBe(group);

    // The new track is silent in the widened part: its pass is what it holds.
    const peaks = await call(page, 'getWaveform', added.id, 8);
    expect(peaks.map(p => p > 0)).toEqual([false, false, true, true, true, true, false, false]);
    const widened = await tileAtRest(page, added.id);
    expect(tallest(widened, 0.77, 0.98)).toBeLessThanOrEqual(1);
});
