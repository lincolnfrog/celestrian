/**
 * MIC ALIGNMENT (docs/mic_align.md) on the mock, and the view through
 * it. The engine side is tests/mic_align_tests.cc; the differential
 * holds setAlign / toggleAlign to the engine. Here:
 *
 *  (a) alignMics on the drum-kit scenario applies the named lags as
 *      one undo step, the earliest mic the reference; the report; the
 *      identity second run; undo and redo;
 *  (b) a chosen reference re-expresses every mic against it;
 *  (c) toggleAlign keeps the values; refused with nothing aligned;
 *  (d) setAlign by hand, its identity, its cap; the refusals (the root,
 *      a group, a clip with no take, a group of one, mics that are not
 *      one take);
 *  (e) the VIEW: a mic lane's alignFields (ms, cm, Ø, the bypass read
 *      off the parent), a group lane's summary, the chip text.
 */

import test from 'node:test';
import assert from 'node:assert/strict';

import { callNative, getState, loadScenario, advanceBy } from '../mock_backend.js';
import { findNode, state } from '../mock/state.js';
import { getSampleRate } from '../mock/rate.js';
import { deriveViewModel } from '../view_model.js';
import { alignFields, groupAlignFields, CM_PER_MS } from '../vm/lane_common.js';
import { alignChipText } from '../session_view/sv_util.js';
import { fmtMs } from '../math_utils.js';
import { nodeById, recordTake } from './helpers.mjs';

const pub = id => nodeById(id, getState().nodes) ||
    (getState().nodes.flatMap(n => n.nodes || []).find(n => n.id === id));
const lag = ms => Math.round(ms * 1e-3 * getSampleRate());
const laneOf = (vm, id) => vm.lanes.find(l => l.id === id);

test('(a) alignMics aligns the kit to the mic that heard it first, as one undo step; the identity; undo / redo', async () => {
    loadScenario('drum-kit');
    const report = await callNative('alignMics', 'kit');
    assert.ok(report && report.applied, 'applied');
    assert.equal(report.reference, 'snare-top', 'the earliest mic is the reference');
    assert.equal(report.members.length, 6, 'six members reported');
    assert.equal(pub('snare-top').align, 0, 'the reference keeps 0');
    assert.equal(pub('snare-bottom').align, lag(0.3), 'snare bottom 0.3 ms');
    assert.equal(pub('snare-bottom').polarity, true, 'snare bottom flipped');
    assert.equal(pub('kick-in').align, lag(2.0), 'kick in 2.0 ms');
    assert.equal(pub('room').align, lag(9.9), 'room 9.9 ms');
    assert.equal(pub('oh-l').polarity, false, 'OH L in polarity');
    // Nothing else moved.
    assert.equal(pub('room').origin, pub('snare-top').origin, 'origins agree');
    assert.equal(pub('room').retime, 0, 'no re-time');

    const again = await callNative('alignMics', 'kit');
    assert.ok(again && !again.applied, 'the second run applied nothing');
    assert.equal(await callNative('undo'), true, 'undo');
    assert.equal(pub('room').align, 0, 'undone: room as recorded');
    assert.equal(pub('snare-bottom').polarity, false, 'undone: polarity back');
    assert.equal(await callNative('redo'), true, 'redo');
    assert.equal(pub('room').align, lag(9.9), 'redone');
});

test('(b) a chosen reference re-expresses the kit against it', async () => {
    loadScenario('drum-kit');
    const report = await callNative('alignMics', 'kit', 'room');
    assert.ok(report.applied);
    assert.equal(report.reference, 'room');
    assert.equal(pub('room').align, 0, 'the room is the reference now');
    assert.equal(pub('snare-top').align, -lag(9.9), 'the snare top is pulled 9.9 ms LATER');
    assert.equal(pub('snare-bottom').align, lag(0.3) - lag(9.9), 'snare bottom against the room');
    assert.equal(pub('snare-bottom').polarity, true, 'the flip is relative: still Ø against the room');
    assert.equal(await callNative('alignMics', 'kit', 'no-such-mic'), false, 'a reference that is not a mic');
});

test('(c) toggleAlign keeps the values; refused with nothing aligned', async () => {
    loadScenario('drum-kit');
    assert.equal(await callNative('toggleAlign', 'kit'), false, 'nothing to bypass yet');
    await callNative('alignMics', 'kit');
    assert.equal(await callNative('toggleAlign', 'kit'), true, 'bypassed');
    assert.equal(pub('kit').alignBypass, true, 'published bypassed');
    assert.equal(pub('room').align, lag(9.9), 'the value stays');
    assert.equal(await callNative('toggleAlign', 'kit'), true, 'back');
    assert.equal(pub('kit').alignBypass, false);
    assert.equal(await callNative('toggleAlign', 'bass'), false, 'a clip is not a group');
    assert.equal(await callNative('toggleAlign', getState().id), false, 'the root is refused');
});

test('(d) setAlign by hand; the identity; the cap; the refusals', async () => {
    loadScenario('drum-kit');
    assert.equal(await callNative('setAlign', 'oh-l', 150, false), true, 'set by hand');
    assert.equal(pub('oh-l').align, 150);
    assert.equal(await callNative('setAlign', 'oh-l', 150, false), false, 'the values it has');
    assert.equal(await callNative('setAlign', 'oh-l', 150, true), true, 'flip alone');
    assert.equal(pub('oh-l').polarity, true);
    assert.equal(await callNative('setAlign', 'oh-l', 10 * getSampleRate(), false), false, 'past the cap');
    assert.equal(await callNative('setAlign', 'kit', 10, false), false, 'a group is not a mic');
    assert.equal(await callNative('setAlign', getState().id, 10, false), false, 'the root');
    const empty = await callNative('createNode', 'clip', 'kit');
    assert.equal(await callNative('setAlign', empty, 10, false), false, 'no take to align');
    assert.equal(await callNative('undo'), true);
    assert.equal(await callNative('undo'), true);
    assert.equal(pub('oh-l').polarity, false, 'the flip undone');
    assert.equal(await callNative('undo'), true);
    assert.equal(pub('oh-l').align, 0, 'the hand edit undone');

    // Not one take: a group of one, and mics of two lengths.
    loadScenario('stack-with-clips');  // 2Q + 3Q + 1Q at one origin
    assert.equal(await callNative('alignMics', 'stack-1'), false, 'three lengths are not one take');
    loadScenario('empty');
    const g = await callNative('createNode', 'stack', '');
    await recordTake(g, 1000, { stopEarly: 0, settle: 0 });
    assert.equal(await callNative('alignMics', g), false, 'a group of one mic');
    assert.equal(await callNative('alignMics', getState().id), false, 'the root');
});

test('(e) the view: a mic lane reads its figure, Ø and the bypass; the group its summary; the chip text', async () => {
    loadScenario('drum-kit');
    const rate = getSampleRate();
    // Before: nothing stored.
    let vm = deriveViewModel(getState());
    assert.equal(laneOf(vm, 'kit').aligned, false, 'group: nothing aligned');
    assert.equal(laneOf(vm, 'kit').alignMics, 6, 'six mics with takes');
    assert.equal(laneOf(vm, 'room').aligned, false);
    assert.equal(alignChipText(laneOf(vm, 'room')), 'align', 'quiet chip');

    await callNative('alignMics', 'kit');
    vm = deriveViewModel(getState());
    const room = laneOf(vm, 'room');
    assert.equal(room.align, lag(9.9), 'samples');
    assert.ok(Math.abs(room.alignMs - lag(9.9) * 1000 / rate) < 1e-9, 'ms');
    assert.ok(Math.abs(room.alignCm - room.alignMs * CM_PER_MS) < 1e-9, 'cm');
    assert.equal(room.aligned, true);
    assert.equal(room.alignBypassed, false);
    assert.equal(alignChipText(room), fmtMs(room.alignMs), 'the chip says how late');
    const bottom = laneOf(vm, 'snare-bottom');
    assert.equal(bottom.polarity, true);
    assert.equal(alignChipText(bottom), fmtMs(bottom.alignMs) + ' Ø', 'the chip wears Ø');
    assert.equal(alignChipText(laneOf(vm, 'snare-top')), 'align', 'the reference stores nothing');
    const kit = laneOf(vm, 'kit');
    assert.equal(kit.aligned, true, 'group: aligned');
    assert.equal(kit.alignBypassed, false);

    await callNative('toggleAlign', 'kit');
    vm = deriveViewModel(getState());
    assert.equal(laneOf(vm, 'kit').alignBypassed, true, 'group bypassed');
    assert.equal(laneOf(vm, 'room').alignBypassed, true, 'a mic reads its parent’s bypass');
    assert.equal(laneOf(vm, 'room').aligned, true, '…and keeps its figure');
    assert.equal(laneOf(vm, 'bass').alignBypassed, false, 'a track outside the kit is untouched');

    // The pure field builders.
    const f = alignFields({ align: 48, sampleRate: 48000, polarity: false }, true);
    assert.equal(f.alignMs, 1);
    assert.ok(Math.abs(f.alignCm - CM_PER_MS) < 1e-9);
    assert.equal(f.aligned, true);
    assert.equal(f.alignBypassed, true);
    assert.equal(alignFields({}).aligned, false, 'absent facts: nothing');
    assert.equal(alignFields({ polarity: true }).aligned, true, 'a flip alone counts');
    assert.equal(alignChipText(alignFields({ polarity: true })), 'Ø');
    const g = groupAlignFields({ alignBypass: true, nodes: [
        { type: 'clip', duration: 10, align: 0 }, { type: 'clip', duration: 10, polarity: true },
        { type: 'clip', duration: 0 }, { type: 'stack' }] });
    assert.equal(g.alignMics, 2, 'two mics with takes');
    assert.equal(g.aligned, true);
    assert.equal(g.alignBypassed, true);
    assert.equal(fmtMs(-9.94), '−9.9 ms');
    assert.equal(fmtMs(0.26), '0.3 ms');
    // Silence the unused-import guard for `state` / `findNode`.
    assert.ok(state && findNode);
});

test('(e) the DEFINER kit — the island’s only content, drawn as the trim view — wears the chips too', async () => {
    loadScenario('empty');
    const g = await callNative('createNode', 'stack', '');
    const m1 = await callNative('createNode', 'clip', g);
    const m2 = await callNative('createNode', 'clip', g);
    await callNative('startRecordingInNode', g);   // the group's ●: one performance
    advanceBy(2000);
    await callNative('stopRecordingInNode', g);
    advanceBy(100);
    let vm = deriveViewModel(getState());
    const kit = laneOf(vm, g);
    assert.equal(kit.isQDefiner, true, 'the kit defines Q (the trim view)');
    assert.equal(kit.alignMics, 2, 'two mics with takes, counted on the definer lane');
    assert.equal(kit.aligned, false);
    const report = await callNative('alignMics', g);
    assert.ok(report && report.applied, 'the definer kit aligns');
    assert.equal(await callNative('toggleAlign', g), true, 'and bypasses');
    vm = deriveViewModel(getState());
    assert.equal(laneOf(vm, g).aligned, true);
    assert.equal(laneOf(vm, g).alignBypassed, true);
    const mic = laneOf(vm, m2);
    assert.equal(mic.definerMember, true, 'a mic of the definer');
    assert.equal(mic.aligned, true, 'its figure shows');
    assert.equal(mic.alignBypassed, true, 'and reads the kit’s bypass');
    assert.equal(laneOf(vm, m1).aligned, false, 'the reference stores nothing');
});

test('the panel remembers nothing past its truth: a picked mic that left the kit, a skip since set by hand', async () => {
    const { refOf, skippedMic } = await import('../session_view/align_panel.js');
    const kit = [{ id: 'a', align: 0 }, { id: 'b', align: 12 }];
    assert.equal(refOf('g', kit, new Map([['g', 'b']])), 'b');
    assert.equal(refOf('g', kit, new Map([['g', 'gone']])), '', 'back to automatic');
    assert.equal(refOf('g', kit, new Map()), '');
    const report = { members: [
        { uuid: 'a', alignSamples: 0, skipped: true, why: 'no clear alignment' },
        { uuid: 'b', alignSamples: 12, skipped: false }] };
    assert.equal(skippedMic(report, kit[0]).why, 'no clear alignment');
    assert.equal(skippedMic(report, { id: 'a', align: 40 }), null, 'moved by hand since');
    assert.equal(skippedMic(report, { id: 'a', align: 0, polarity: true }), null, 'flipped since');
    assert.equal(skippedMic(report, kit[1]), null, 'it was aligned');
    assert.equal(skippedMic(null, kit[0]), null);
});
