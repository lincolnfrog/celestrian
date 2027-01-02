/**
 * THE REPORT and THE CAR CHECK in the UI (docs/mastering.md §2, §2a).
 *
 *  - the card's pure parts (report_panel.js): levels with a real minus,
 *    the tier's words, the row of numbers, the status lines;
 *  - the panel's three flows over a fake bridge: a batch of files read
 *    one by one, the chooser cancelled, a bounce's report — each says
 *    what the engine answered, and a lost call says so;
 *  - the mock answers the engine's shape: a report per name archetype
 *    (good, warnings with the car's line, a fault), false for a file
 *    it cannot read, the last bounce's report, the chooser's picks —
 *    and the Car check's switch, published as `carCheck`.
 */

import test from 'node:test';
import assert from 'node:assert/strict';

globalThis.window = globalThis.window || {
    addEventListener() {}, removeEventListener() {},
};
globalThis.document = globalThis.document || {
    activeElement: null, getElementById() { return null; },
    querySelectorAll() { return []; },
};

const { tierWords, level, signed, duration, reportNumbers, reportsLine,
        bounceReportLine, createReportPanel } = await import('../report_panel.js');
const { callNative, getState, loadScenario, getLastBounce, setReportPicks }
    = await import('../mock_backend.js');
const { deriveViewModel } = await import('../view_model.js');
const { NO_ANSWER } = await import('../shell_io.js');
const { recordTake } = await import('./helpers.mjs');

/** The keys every report carries (protocol.js `getAudioReport`). */
const REPORT_KEYS = [
    'ok', 'name', 'path', 'format', 'sampleRate', 'channels', 'bitDepth', 'seconds',
    'integrated', 'momentaryMax', 'shortTermMax', 'range', 'truePeak', 'samplePeak',
    'peakToLoudness', 'dc', 'clipped', 'headSilence', 'tailSilence', 'monoLoss',
    'balanceRead', 'bands', 'tier', 'faults', 'warnings', 'services',
];

test('levels read with a real minus, a unit, and no negative zero', () => {
    assert.equal(level(-14.06, 'LUFS'), '−14.1 LUFS');
    assert.equal(level(0.4, 'dBTP'), '0.4 dBTP');
    assert.equal(level(-0.02, 'LU'), '0.0 LU', 'no "−0.0"');
    assert.equal(level(undefined, 'LUFS'), '—');
    assert.equal(signed(4.2), '+4.2');
    assert.equal(signed(-0.8), '−0.8');
    assert.equal(signed(0.01), '0.0');
    assert.equal(duration(184.2), '3:04');
    assert.equal(duration(59.6), '1:00');
    assert.equal(duration(0), '0:00');
});

test('a tier in words; the card\'s numbers, loudness first', () => {
    assert.deepEqual(['fault', 'warn', 'good', 'unread', undefined].map(tierWords),
        ['do not upload', 'not great', 'good', 'not read', 'not read']);
    const numbers = reportNumbers({
        ok: true, tier: 'good', integrated: -14.1, truePeak: -1.2, range: 6.3,
        peakToLoudness: 12.9 });
    assert.deepEqual(numbers.map(n => n.key),
        ['integrated', 'truePeak', 'range', 'peakToLoudness']);
    assert.deepEqual(numbers.map(n => n.text),
        ['−14.1 LUFS', '−1.2 dBTP', 'range 6.3 LU', 'peaks +12.9 dB']);
    assert.deepEqual(reportNumbers({ ok: true, tier: 'unread' }), [],
        'a piece whose loudness was not read shows no numbers');
    assert.deepEqual(reportNumbers(false), [], 'nor does a file that was not read');
});

test('the status lines: a batch by tier, worst first; a bounce by its verdict', () => {
    const r = tier => ({ ok: true, tier, faults: [{}], warnings: [{}, {}] });
    assert.equal(reportsLine([r('good'), r('warn'), r('fault'), r('good')]),
        'Report: 1 do not upload, 1 not great, 2 good');
    assert.equal(reportsLine([r('good')], 2), 'Report: 1 good, 2 not read');
    assert.equal(reportsLine([r('unread')], 1), 'Report: 2 not read');
    assert.equal(reportsLine([]), 'Report: nothing to read');

    assert.equal(bounceReportLine(r('good')), 'Bounced — good');
    assert.equal(bounceReportLine(r('warn')), 'Bounced — not great: 2 warnings');
    assert.equal(bounceReportLine(r('fault')), 'Bounced — do not upload: 1 fault');
    assert.equal(bounceReportLine(r('unread')), 'Bounced — too quiet or too short to read');
    assert.equal(bounceReportLine(false), 'Bounced', 'no report: the plain line stands');
});

/** A panel over a scripted bridge, with the lines it said. */
function panelOver(answers) {
    const lines = [], calls = [];
    const io = {
        callNative: async (name, ...args) => {
            calls.push([name, ...args]);
            const a = answers[name];
            return typeof a === 'function' ? a(...args) : a;
        },
        setLogLine: line => lines.push(line),
    };
    return { panel: createReportPanel({ io }), lines, calls };
}

test('a batch: each file is read in turn, and the line says how the batch went', async () => {
    const report = tier => ({ ok: true, tier, faults: [], warnings: [] });
    const { panel, lines, calls } = panelOver({
        chooseAudioForReport: ['/a/one.wav', '/a/two.wav', '/a/bad.txt'],
        getAudioReport: path => (path.endsWith('one.wav') ? report('good')
            : path.endsWith('two.wav') ? report('warn') : false),
    });
    const reports = await panel.reportWithDialog();
    assert.deepEqual(reports.map(r => r.tier), ['good', 'warn']);
    assert.deepEqual(calls.map(c => c[0]),
        ['chooseAudioForReport', 'getAudioReport', 'getAudioReport', 'getAudioReport']);
    assert.deepEqual(lines, [
        'Reading 1 of 3: one.wav',
        'Reading 2 of 3: two.wav',
        'Reading 3 of 3: bad.txt',
        'Report: 1 not great, 1 good, 1 not read',
    ]);
});

test('a newer reading takes the panel over: the older one stops at its next answer', async () => {
    const answers = [];
    const { panel, lines, calls } = panelOver({
        getAudioReport: () => new Promise(done => answers.push(done)),
    });
    const report = { ok: true, tier: 'good', faults: [], warnings: [] };
    const older = panel.reportOn(['/a/one.wav', '/a/two.wav']);
    const newer = panel.reportOn(['/b/three.wav']);
    answers[1](report);
    assert.equal((await newer).length, 1);
    answers[0](report);
    assert.equal((await older).length, 0, 'its answer is dropped');
    assert.equal(calls.length, 2, 'and the rest of its files are not read');
    assert.equal(lines.at(-1), 'Report: 1 good', 'the line stays the newer one’s');
});

test('closing the panel ends the batch it was reading; closing it at rest says nothing', async () => {
    const answers = [];
    const { panel, lines, calls } = panelOver({
        getAudioReport: () => new Promise(done => answers.push(done)),
    });
    panel.close();
    assert.deepEqual(lines, []);
    const batch = panel.reportOn(['/a/one.wav', '/a/two.wav']);
    panel.close();
    answers[0]({ ok: true, tier: 'good', faults: [], warnings: [] });
    assert.deepEqual(await batch, []);
    assert.equal(calls.length, 1, 'the second file is not read');
    assert.equal(lines.at(-1), 'Report stopped');
});

test('a fault in a file too short to read a loudness from shows no −120 LUFS', () => {
    assert.deepEqual(reportNumbers({ ok: true, tier: 'fault', integrated: -120,
        truePeak: 0, range: 0, peakToLoudness: 0 }), []);
});

test('the chooser cancelled, or the bridge lost: nothing is read, and the line says which', async () => {
    let { panel, lines, calls } = panelOver({ chooseAudioForReport: [] });
    assert.deepEqual(await panel.reportWithDialog(), []);
    assert.equal(calls.length, 1, 'no file is read');
    assert.match(lines[0], /^Report cancelled/);

    ({ panel, lines } = panelOver({ chooseAudioForReport: null }));
    await panel.reportWithDialog();
    assert.deepEqual(lines, [NO_ANSWER]);

    // A call lost mid-batch ends the batch there.
    ({ panel, lines, calls } = panelOver({
        chooseAudioForReport: ['/a/one.wav', '/a/two.wav'], getAudioReport: null }));
    await panel.reportWithDialog();
    assert.equal(calls.filter(c => c[0] === 'getAudioReport').length, 1);
    assert.equal(lines[lines.length - 1], NO_ANSWER);
});

test('a bounce\'s report: the line says how the file came out; none keeps "Bounced"', async () => {
    let { panel, lines } = panelOver({
        getLastBounceReport: { ok: true, tier: 'warn', faults: [], warnings: [{}] } });
    const shown = await panel.showLastBounce();
    assert.equal(shown.tier, 'warn');
    assert.deepEqual(lines, ['Bounced — not great: 1 warning']);

    ({ panel, lines } = panelOver({ getLastBounceReport: false }));
    assert.equal(await panel.showLastBounce(), null);
    assert.deepEqual(lines, [], 'no report: the bounce\'s own line is left standing');
});

test('the mock answers the engine\'s report shape, one archetype per name', async () => {
    loadScenario('empty');
    const good = await callNative('getAudioReport', '/music/album/01 Opener.wav');
    assert.deepEqual(Object.keys(good).sort(), [...REPORT_KEYS].sort());
    assert.equal(good.tier, 'good');
    assert.equal(good.name, '01 Opener.wav');
    assert.deepEqual([good.faults, good.warnings], [[], []]);
    assert.deepEqual(good.bands.map(b => b.name), ['sub', 'low', 'mid', 'presence', 'air']);
    assert.deepEqual(good.services.map(s => s.name), ['Spotify', 'Apple Music', 'YouTube']);

    const heavy = await callNative('getAudioReport', '/x/02 Bass Heavy.wav');
    assert.equal(heavy.tier, 'warn');
    assert.deepEqual(heavy.warnings.map(w => w.code), ['sub-heavy', 'bass-heavy', 'car']);
    assert.equal(heavy.warnings[2].car, true, 'the car\'s line is flagged');
    assert.match(heavy.warnings[2].text, /^In a car: /);

    const clipped = await callNative('getAudioReport', '/x/03 Clipped.wav');
    assert.equal(clipped.tier, 'fault');
    assert.deepEqual(clipped.faults.map(f => f.code), ['clipped'],
        'clipped samples are the fault');
    assert.deepEqual(clipped.warnings.map(w => w.code), ['clip-peak'],
        'a true peak over full scale is a warning, as on the reference');

    const quiet = await callNative('getAudioReport', '/x/quiet one.wav');
    assert.equal(quiet.tier, 'good', 'quiet is information, not a warning');
    assert.match(quiet.services[0].text, /turned up 4\.0 dB$/);
    assert.match(quiet.services[1].text, /may be turned up/);

    assert.equal(await callNative('getAudioReport', '/x/gone.missing'), false);
    assert.equal(await callNative('getAudioReport', ''), false);
});

test('the mock\'s chooser and last bounce', async () => {
    loadScenario('empty');
    assert.equal((await callNative('chooseAudioForReport')).length, 3, 'a default album');
    setReportPicks(['/a/x.wav']);
    assert.deepEqual(await callNative('chooseAudioForReport'), ['/a/x.wav']);
    setReportPicks([]);
    assert.deepEqual(await callNative('chooseAudioForReport'), [], 'cancelled');
    loadScenario('empty');
    assert.equal((await callNative('chooseAudioForReport')).length, 3,
        'a scenario load restores the default');

    assert.equal(await callNative('getLastBounceReport'), false, 'no bounce yet');
    const clip = await recordTake('', 1000);
    assert.equal(await callNative('bounce', clip, '/out/My Mix.wav'), true);
    const report = await callNative('getLastBounceReport');
    assert.equal(report.ok, true);
    assert.equal(report.name, 'My Mix.wav', 'the file the bounce wrote');
    assert.equal(getLastBounce().path, '/out/My Mix.wav');
    // Through the dialog the mock has no chosen name: it stands one in.
    assert.equal(await callNative('bounceWithDialog', clip), true);
    assert.equal((await callNative('getLastBounceReport')).name, 'bounce.wav');
});

test('the Car check: a switch, published, carried to the view; only true turns it on', async () => {
    loadScenario('stack-with-clips');
    assert.equal(getState().carCheck, false, 'off at first');
    assert.equal(deriveViewModel(getState()).carCheck, false);
    assert.equal(await callNative('setCarCheck', true), true, 'a knob: answered true');
    assert.equal(getState().carCheck, true);
    assert.equal(deriveViewModel(getState()).carCheck, true);
    await callNative('setCarCheck', false);
    assert.equal(getState().carCheck, false);
    await callNative('setCarCheck', 'yes');
    assert.equal(getState().carCheck, false, 'only `true` is on');
    await callNative('setCarCheck', true);
    loadScenario('stack-with-clips');
    assert.equal(getState().carCheck, false, 'a scenario load starts with it off');
});
