/**
 * The report and the Car check, e2e (docs/mastering.md §2, §2a).
 *
 * "Loudness report…" in the Project menu reads the files the chooser
 * answers and shows a card each, tier by tier; the panel stays up while
 * the session is used and closes on ✕ or Escape. A bounce shows its own
 * report and the status line says how the file came out. The Car button
 * lights, says what the speakers are playing, and costs the transport
 * bar no width.
 */

import { test, expect } from '@playwright/test';
import { boot, mock, graph, laneOf } from './helpers.js';

const menuItem = async (page, label) => {
    await page.click('#project-menu-btn');
    const item = page.locator(`#project-menu .pm-item:has-text("${label}")`);
    await expect(item).toBeEnabled();
    await item.click();
};
const card = (page, name) => page.locator(`#report-panel .rp-card[data-name="${name}"]`);

test.beforeEach(async ({ page }) => {
    await boot(page, { scenario: 'stack-with-clips', lanes: 5 });
});

test('a batch of files: a card each, by tier; the panel stays up until it is closed', async ({ page }) => {
    const panel = page.locator('#report-panel');
    await expect(panel).not.toBeVisible();
    await menuItem(page, 'Loudness report…');
    await expect(panel).toBeVisible();
    await expect(panel.locator('.rp-card')).toHaveCount(3);
    await expect(panel.locator('.rp-count')).toHaveText('3 / 3');
    await expect(page.locator('#log-line'))
        .toHaveText('Report: 1 do not upload, 1 not great, 1 good');

    // Good: the numbers, the balance, what the services do — no findings.
    const good = card(page, '01 Opener.wav');
    await expect(good).toHaveAttribute('data-tier', 'good');
    await expect(good.locator('.rp-tier')).toHaveText('good');
    await expect(good.locator('.rp-num[data-key="integrated"]')).toHaveText('−14.1 LUFS');
    await expect(good.locator('.rp-num[data-key="truePeak"]')).toHaveText('−1.2 dBTP');
    await expect(good.locator('.rp-band')).toHaveCount(5);
    await expect(good.locator('.rp-finding')).toHaveCount(0);
    await expect(good.locator('.rp-service')).toHaveCount(3);
    await expect(good.locator('.rp-service[data-service="Apple Music"]'))
        .toHaveText('Apple Music (-16 LUFS): turned down 1.9 dB');
    await expect(good.locator('.rp-format')).toContainText('24-bit');
    await expect(good.locator('.rp-format')).toContainText('3:04');

    // Not great: the warning, and the car's own line apart from it.
    const heavy = card(page, '02 Bass Heavy.wav');
    await expect(heavy).toHaveAttribute('data-tier', 'warn');
    await expect(heavy.locator('.rp-tier')).toHaveText('not great');
    await expect(heavy.locator('.rp-finding.warn[data-code="bass-heavy"]'))
        .toHaveText('Bass (80-300 Hz) is 0.3 dB over the reference\'s heaviest song');
    await expect(heavy.locator('.rp-finding.car')).toHaveText(/^In a car: the deep bass will boom/);
    // Its sub bar stands up from the line; its presence bar hangs down.
    await expect(heavy.locator('.rp-band[data-band="sub"] .rp-bar')).not.toHaveClass(/down/);
    await expect(heavy.locator('.rp-band[data-band="presence"] .rp-bar')).toHaveClass(/down/);
    await expect(heavy.locator('.rp-band[data-band="sub"] .rp-band-db')).toHaveText('+4.2');

    // Do not upload.
    const clipped = card(page, '03 Clipped.wav');
    await expect(clipped).toHaveAttribute('data-tier', 'fault');
    await expect(clipped.locator('.rp-tier')).toHaveText('do not upload');
    await expect(clipped.locator('.rp-finding.fault')).toHaveCount(1);
    await expect(clipped.locator('.rp-finding.fault'))
        .toHaveText('12 clipped stretches (samples stuck at full scale)');
    // Its true peak over full scale is a warning beside the fault.
    await expect(clipped.locator('.rp-finding.warn[data-code="clip-peak"]'))
        .toHaveText(/^True peak is \+0\.4 dBTP, over full scale/);

    // The tiers are told apart by colour, not by words alone.
    const edge = c => c.evaluate(e => getComputedStyle(e).borderLeftColor);
    expect(new Set([await edge(good), await edge(heavy), await edge(clipped)]).size).toBe(3);

    // The panel is read while the session is used: a press elsewhere
    // leaves it up. ✕ closes it; so does Escape.
    await laneOf(page, 'clip-2').locator('.rail-name').click();
    await expect(panel).toBeVisible();
    await panel.locator('.rp-close').click();
    await expect(panel).not.toBeVisible();
    await menuItem(page, 'Loudness report…');
    await expect(panel).toBeVisible();
    await page.keyboard.press('Escape');
    await expect(panel).not.toBeVisible();
});

test('a chooser dismissed reads nothing; a file that cannot be read says so on its card', async ({ page }) => {
    await mock(page, 'setReportPicks', []);
    await menuItem(page, 'Loudness report…');
    await expect(page.locator('#log-line')).toHaveText(/^Report cancelled/);
    await expect(page.locator('#report-panel')).not.toBeVisible();

    await mock(page, 'setReportPicks', ['/a/Quiet Song.wav', '/a/notes.missing']);
    await menuItem(page, 'Loudness report…');
    await expect(page.locator('#report-panel .rp-card')).toHaveCount(2);
    const quiet = card(page, 'Quiet Song.wav');
    await expect(quiet).toHaveAttribute('data-tier', 'good');
    await expect(quiet.locator('.rp-service[data-service="Spotify"]'))
        .toHaveText('Spotify (-14 LUFS): turned up 4.0 dB');
    const unread = card(page, 'notes.missing');
    await expect(unread).toHaveAttribute('data-tier', 'unread');
    await expect(unread.locator('.rp-finding')).toHaveText(/Could not be read/);
    await expect(unread.locator('.rp-num')).toHaveCount(0);
    await expect(page.locator('#log-line')).toHaveText('Report: 1 good, 1 not read');
});

test('a bounce shows its report, and the line says how the file came out', async ({ page }) => {
    await menuItem(page, 'Bounce song…');
    await expect.poll(async () => (await mock(page, 'getLastBounce'))?.uuid).toBe('mock-root');
    const panel = page.locator('#report-panel');
    await expect(panel).toBeVisible();
    await expect(panel.locator('.rp-card')).toHaveCount(1);
    await expect(panel.locator('.rp-card')).toHaveAttribute('data-tier', 'good');
    await expect(panel.locator('.rp-count')).toHaveText('');
    await expect(page.locator('#log-line')).toHaveText('Bounced — good');

    // The panel stays up, and the Project menu drops from the same
    // corner: the menu opens OVER it, so the next verb is reachable.
    await menuItem(page, 'Loudness report…');
    await expect(panel.locator('.rp-card')).toHaveCount(3);
});

test('the Car button: lit, said, and no wider a transport bar', async ({ page }) => {
    const car = page.locator('#car-btn');
    const label = page.locator('#master-monitor .monitor-label');
    await expect(car).not.toHaveClass(/\bon\b/);
    await expect(label).toHaveText('MASTER MONITOR');
    expect((await graph(page)).carCheck).toBe(false);

    await car.click();
    await expect.poll(async () => (await graph(page)).carCheck).toBe(true);
    await expect(car).toHaveClass(/\bon\b/);
    await expect(label).toHaveText('CAR CHECK · LISTENING ONLY');
    await expect(page.locator('#log-line')).toHaveText(/^Car check on — listening only/);

    await car.click();
    await expect.poll(async () => (await graph(page)).carCheck).toBe(false);
    await expect(car).not.toHaveClass(/\bon\b/);
    await expect(label).toHaveText('MASTER MONITOR');
    await expect(page.locator('#log-line')).toHaveText('Car check off');

    // The two master chips share a column beside the needles: the fx
    // chip and the car chip start at the same x, one over the other.
    const fx = await page.locator('#master-fx-btn').boundingBox();
    const box = await car.boundingBox();
    expect(Math.abs(fx.x - box.x)).toBeLessThan(8);
    expect(box.y).toBeGreaterThan(fx.y + fx.height - 1);
});
