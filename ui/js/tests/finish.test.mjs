/**
 * FINISH in the UI (docs/master_bus.md): the card's readouts, the mock's
 * published slot, and the per-track trim the rail draws.
 *
 *  - the card's pure parts (fx_viz.js): where a loudness sits on the
 *    bar, the head readout (nothing in silence), the tooltip's words;
 *  - the mock publishes what the engine does: a `meter` on the Finish
 *    slot — at rest while off or stopped, working while a mix plays —
 *    and a `trimDb` on every node, nonzero only under a working Finish
 *    and only on the track blamed;
 *  - the view model carries `trimDb` to the lane the rail patches;
 *  - a plugin appended to a rack lands AHEAD of Finish.
 */

import test from 'node:test';
import assert from 'node:assert/strict';

import { finishLoudness01, finishReadout, finishSummary } from '../fx_viz.js';
import { callNative, getState, loadScenario, setIsPlaying, setMasterPos }
    from '../mock_backend.js';
import { deriveViewModel } from '../view_model.js';
import { nodeById, laneOf } from './helpers.mjs';

const finishOf = node => node.effects.chain.find(s => s.type === 'finish');

test('the loudness bar: floor to top, clamped', () => {
    assert.equal(finishLoudness01(-36), 0);
    assert.equal(finishLoudness01(-6), 1);
    assert.equal(finishLoudness01(-21), 0.5);
    assert.equal(finishLoudness01(-120), 0, 'silence sits on the floor');
    assert.equal(finishLoudness01(0), 1, 'nothing draws past the top');
});

test('the head readout: the output loudness, nothing in silence', () => {
    assert.equal(finishReadout({ lufs: -14.23 }), '−14.2 LUFS');
    assert.equal(finishReadout({ lufs: -120 }), '', 'silence reads as nothing');
    assert.equal(finishReadout(null), '', 'a slot that is off reads as nothing');
});

test('the tooltip says what Finish is doing, with the delay in ms', () => {
    const text = finishSummary(
        { level: 3.14, gr: 1.26, limit: 0, latency: 96 }, 48000);
    assert.equal(text, 'Level +3.1 dB · Glue −1.3 dB · Limiter none · 2.0 ms delay');
    assert.match(finishSummary({ level: -2, gr: 0, limit: 0.5, latency: 44 }, 44100),
        /^Level −2\.0 dB · Glue none · Limiter −0\.5 dB · 1\.0 ms delay$/);
    assert.equal(finishSummary(null, 48000), '');
});

test('the mock publishes Finish at rest: a meter that says nothing, no trims', async () => {
    await loadScenario('stack-with-clips');
    const stack = getState().nodes[0];
    const finish = finishOf(stack);
    assert.equal(finish.enabled, false, 'off by default');
    assert.deepEqual([finish.amount, finish.target], [0.5, -14], 'the engine\'s defaults');
    assert.equal(finish.meter.lufs, -120);
    assert.deepEqual(finish.meter.tone, [0, 0, 0, 0, 0]);
    assert.equal(finish.meter.gr + finish.meter.limit + finish.meter.level, 0);
    stack.nodes.forEach(n => assert.equal(n.trimDb, 0, `${n.id}: no trim`));
});

test('a working Finish on a group: the output at target, one track trimmed', async () => {
    await loadScenario('stack-with-clips');
    const id = getState().nodes[0].id;
    await callNative('setSlotEnabled', id, finishOf(getState().nodes[0]).slot, true);

    // Enabled but stopped: still at rest.
    assert.equal(finishOf(getState().nodes[0]).meter.lufs, -120, 'stopped: nothing to read');

    setIsPlaying(true);
    setMasterPos(24568);
    const stack = getState().nodes[0];
    const meter = finishOf(stack).meter;
    assert.ok(Math.abs(meter.lufs - -14) < 1, `at the target, got ${meter.lufs}`);
    assert.ok(meter.gr > 0, 'glue works');
    assert.equal(meter.tone.length, 5);
    const clipFinish = finishOf(stack.nodes[0]).meter;
    assert.equal(meter.latency, 2 * clipFinish.latency,
        'a stack\'s Finish delays twice: the trim, then the limiter');

    const [first, ...rest] = stack.nodes;
    assert.ok(first.trimDb > 0.5 && first.trimDb <= 4,
        `the blamed track is trimmed within the depth, got ${first.trimDb}`);
    rest.forEach(n => assert.equal(n.trimDb, 0, `${n.id} is not touched`));

    // The lane the rail patches carries it.
    const vm = deriveViewModel(getState());
    assert.equal(laneOf(vm, first.id).trimDb, first.trimDb);
    assert.equal(laneOf(vm, rest[0].id).trimDb, 0);

    // Amount 0: nothing is trimmed.
    await callNative('setSlotParam', id, finishOf(stack).slot, 'amount', 0);
    assert.equal(getState().nodes[0].nodes[0].trimDb, 0, 'amount 0: no trim');
    setIsPlaying(false);
});

test('Finish parameters clamp to the schema\'s ranges', async () => {
    await loadScenario('stack-with-clips');
    const stack = getState().nodes[0];
    const slot = finishOf(stack).slot;
    await callNative('setSlotParam', stack.id, slot, 'target', -40);
    await callNative('setSlotParam', stack.id, slot, 'amount', 7);
    const now = finishOf(nodeById(stack.id, getState().nodes));
    assert.deepEqual([now.amount, now.target], [1, -18]);
});

test('a plugin appended to a rack lands ahead of Finish', async () => {
    await loadScenario('stack-with-clips');
    const clip = getState().nodes[0].nodes[0];
    const plugin = (await callNative('getKnownPlugins')).find(p => !p.isInstrument);
    await callNative('addPluginToChain', clip.id, plugin.uid, -1);
    const types = nodeById(clip.id, getState().nodes).effects.chain.map(s => s.type);
    assert.deepEqual(types, ['eq', 'compressor', 'echo', 'reverb', 'vst3', 'finish'],
        'the limiter stays the last thing on the bus');
});
