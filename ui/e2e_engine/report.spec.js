/**
 * ENGINE E2E — the report and the Car check on the real engine
 * (docs/mastering.md §2, §2a).
 *
 * The mock stands in for the report in the page's own tests
 * (e2e/report.spec.js); this is where the REAL meter answers. A take is
 * bounced, and the engine's report of that bounce carries exactly the
 * keys the protocol names (the mock's shape is held to the same list in
 * js/tests/report.test.mjs), reads the file the bounce wrote, and shows
 * as a card in the real page. The Car button's switch is the engine's.
 */

import { test, expect } from '@playwright/test';
import { openEngine, call, state, rec } from './engine_helpers.mjs';

/** The keys of a report (protocol.js `getAudioReport`). */
const REPORT_KEYS = [
    'ok', 'name', 'path', 'format', 'sampleRate', 'channels', 'bitDepth', 'seconds',
    'integrated', 'momentaryMax', 'shortTermMax', 'range', 'truePeak', 'samplePeak',
    'peakToLoudness', 'dc', 'clipped', 'headSilence', 'tailSilence', 'monoLoss',
    'balanceRead', 'bands', 'lowEnd', 'tier', 'faults', 'warnings', 'services',
];

test('a bounce leaves a report: the engine\'s own reading of the file, in the protocol\'s shape', async ({ page }) => {
    await openEngine(page);
    expect(await call(page, 'getLastBounceReport')).toBe(false);

    const Q = 44100;
    await rec(page, 2 * Q);
    const root = (await state(page)).id;
    const path = `/tmp/celestrian-e2e-report-${Date.now()}.wav`;
    expect(await call(page, 'bounce', root, path)).toBe(true);

    const report = await call(page, 'getLastBounceReport');
    expect(Object.keys(report).sort()).toEqual([...REPORT_KEYS].sort());
    expect(report.ok).toBe(true);
    expect(report.path).toBe(path);
    expect(report.name).toBe(path.split('/').pop());
    expect(report.sampleRate).toBe(44100);
    expect(report.seconds).toBeGreaterThan(1.9);
    // The take is a sweep at half scale: it has a loudness and a peak,
    // and nothing in it is a fault.
    expect(report.integrated).toBeLessThan(0);
    expect(report.integrated).toBeGreaterThan(-40);
    expect(report.truePeak).toBeLessThanOrEqual(0.05);
    expect(report.truePeak).toBeGreaterThanOrEqual(report.samplePeak - 0.05);
    expect(report.faults).toEqual([]);
    expect(['good', 'warn']).toContain(report.tier);
    expect(report.bands.map(b => b.name)).toEqual(['sub', 'low', 'mid', 'presence', 'air']);
    expect(report.services.map(s => s.name)).toEqual(['Spotify', 'Apple Music', 'YouTube']);

    // The same file, read from disk: the same reading.
    const of_file = await call(page, 'getAudioReport', path);
    expect(Object.keys(of_file).sort()).toEqual([...REPORT_KEYS].sort());
    expect(Math.abs(of_file.integrated - report.integrated)).toBeLessThanOrEqual(0.1);
    expect(Math.abs(of_file.truePeak - report.truePeak)).toBeLessThanOrEqual(0.1);
    expect(of_file.format).toContain('32-bit');
    // A file that is not there answers false.
    expect(await call(page, 'getAudioReport', path + '.gone')).toBe(false);
});

test('the Car button drives the engine\'s switch, and the page says what the speakers play', async ({ page }) => {
    await openEngine(page);
    await rec(page, 44100);
    expect((await state(page)).carCheck).toBe(false);
    const car = page.locator('#car-btn');
    await car.click();
    await expect.poll(async () => (await state(page)).carCheck).toBe(true);
    await expect(car).toHaveClass(/\bon\b/);
    await expect(page.locator('#master-monitor .monitor-label'))
        .toHaveText('CAR CHECK · LISTENING ONLY');
    await car.click();
    await expect.poll(async () => (await state(page)).carCheck).toBe(false);
    await expect(page.locator('#master-monitor .monitor-label')).toHaveText('MASTER MONITOR');
});
