/**
 * THE BAR COUNT (Q23) — the real-input journey on the mock page: the
 * transport's Q line opens a menu, a typed number makes Q one bar of the
 * recorded loop, ÷2 halves Q, and undo walks it back.
 */

import { test, expect } from '@playwright/test';
import { boot, call, root, node } from './helpers.js';

const CLIP = 'clip-1';
const menuOf = page => page.locator('#odometer .bars-menu');

test('a typed count makes Q one bar; ÷2 halves it; each is one undo step', async ({ page }) => {
    await boot(page, { scenario: 'single-clip', lanes: 1 });
    const Q0 = (await root(page)).quantum;
    const line = page.locator('#q-info');
    await line.click();
    const menu = menuOf(page);
    await expect(menu.locator('.bars-count')).toHaveValue('1');
    await expect(menu.locator('.bars-count')).toBeFocused();

    await page.keyboard.type('4');
    await page.keyboard.press('Enter');
    await expect.poll(async () => (await root(page)).quantum).toBe(Q0 / 4);
    await expect(line).toContainText('4 bars');
    await expect(menu.locator('.bars-menu-note')).toContainText('Q is one bar');
    // The loop itself is as it was, and still sets the tempo.
    expect((await node(page, CLIP)).duration).toBe(Q0);
    await expect(page.locator('#position-readout')).toContainText('sets tempo');

    await menu.locator('.bars-halve').click();
    await expect.poll(async () => (await root(page)).quantum).toBe(Q0 / 8);
    await expect(menu.locator('.bars-count')).toHaveValue('8');

    await page.keyboard.press('Escape');
    await expect(menu).toHaveCount(0);
    await call(page, 'undo');
    await expect.poll(async () => (await root(page)).loopBars).toBe(4);
    await call(page, 'undo');
    await expect.poll(async () => (await root(page)).quantum).toBe(Q0);
    await expect(line).not.toContainText('bars');
});

test('what is not a whole number is put back; with no Q the line opens nothing', async ({ page }) => {
    await boot(page, { scenario: 'single-clip', lanes: 1 });
    await page.locator('#q-info').click();
    const input = menuOf(page).locator('.bars-count');
    for (const typed of ['2.5', '0', '']) {
        await input.fill(typed);
        await input.press('Enter');
        await expect(input).toHaveValue('1');
    }
    expect((await root(page)).loopBars).toBe(1);

    await boot(page, { scenario: 'empty' });
    await expect(page.locator('#q-info')).toBeDisabled();
});
