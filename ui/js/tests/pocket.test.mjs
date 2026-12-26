/**
 * POCKET (docs/pocket.md §7) on the mock: the verbs' shape the engine's
 * tests/pocket_engine_tests.cc pins on real takes. The mock's candidates
 * are canned (mock/pocket.js), so these hold the shape, never the pick:
 *
 *  (a) setPocket: published, an identity, undo, the root refused;
 *  (b) a long first take on a lit track lands its pick by itself, as its
 *      own step after the take's; the verdict; undo gives the take back;
 *  (c) pocketPick by hand: the pick, "already that candidate", Another,
 *      the report's `playing`; a group of mics as one take;
 *  (d) the refusals: too short (with its verdict), not one take, mid-take.
 */

import test from 'node:test';
import assert from 'node:assert/strict';

import { callNative, getState, loadScenario, advanceBy } from '../mock_backend.js';
import { state } from '../mock/state.js';
import { nodeById, recordTake } from './helpers.mjs';

const pub = id => nodeById(id, getState().nodes) ||
    getState().nodes.flatMap(n => n.nodes || []).find(n => n.id === id);
const regionOf = n => (n.segments ? n.segments.length / 2 : (n.loopEnd > 0 ? 1 : 0));

/** Q = 1000: a first loop of one Q. */
async function withQ() {
    loadScenario('empty');
    await recordTake('', 1000, { stopEarly: 0, settle: 0 });
    assert.equal(state.islandQ, 1000);
}

test('(a) setPocket: published, an identity records nothing, undo, the root refused', async () => {
    await withQ();
    const id = await callNative('createNode', 'clip', '');
    assert.equal(pub(id).pocket, undefined, 'absent = off');
    assert.equal(await callNative('setPocket', id, true, 8), true);
    assert.deepEqual(pub(id).pocket, { auto: true, length: 8 });
    assert.equal(await callNative('setPocket', id, true, 8), false, 'identity');
    await callNative('undo');
    assert.equal(pub(id).pocket, undefined, 'undo: off again');
    assert.equal(await callNative('setPocket', getState().id, true, 4), false, 'the root');
});

test('(b) a long first take on a lit track lands its pick by itself; undo gives the take back', async () => {
    await withQ();
    const id = await callNative('createNode', 'clip', '');
    await callNative('setPocket', id, true, 4);
    await callNative('startRecordingInNode', id);
    advanceBy(12000 - 100);
    await callNative('stopRecordingInNode', id);
    advanceBy(2000);
    const n = pub(id);
    assert.equal(n.duration, 12000, 'a 12Q take');
    assert.equal(regionOf(n), 1, 'a region landed');
    assert.equal(n.loopEnd - n.loopStart, 4000, '4Q of loop');
    assert.ok(n.loopStart > 500 && n.loopStart < 1000, 'cut just before its line');
    assert.equal(n.loopTop, 1000, 'the ↺ on the line');
    assert.match(n.pocket.verdict, /^Pocket: 1–4 of 12 · 4Q/);
    await callNative('undo');
    assert.equal(regionOf(pub(id)), 0, 'undo: the whole take, looping');
    assert.ok(pub(id).duration === 12000, 'the take stays');
    await callNative('undo');
    assert.ok(!(pub(id).duration > 0), 'undo again: no take');
});

test('(c) pocketPick by hand: the pick, an identity, Another, the report; a group of mics', async () => {
    await withQ();
    const id = await recordTake('', 12000);
    assert.equal(regionOf(pub(id)), 0, 'unlit: nothing picked');
    assert.equal(await callNative('pocketPick', id, 0, 4), true, 'Pick now');
    assert.equal(await callNative('pocketPick', id, 0, 4), false, 'already that candidate');
    assert.equal((await callNative('getPocketReport', id, 4)).playing, 0);
    assert.equal(await callNative('pocketPick', id, 1, 4), true, 'Another');
    const report = await callNative('getPocketReport', id, 4);
    assert.equal(report.playing, 1);
    assert.equal(report.cellCount, 12);
    assert.ok(report.candidates.length >= 2);
    assert.equal(await callNative('getPocketReport', 'no-such-node'), null);

    const g = await callNative('createNode', 'stack', '');
    await callNative('createNode', 'clip', g);
    await callNative('createNode', 'clip', g);
    await callNative('startRecordingInNode', g);
    advanceBy(8000 - 100);
    await callNative('stopRecordingInNode', g);
    advanceBy(2000);
    assert.equal(await callNative('pocketPick', g, 0, 2), true, 'the kit, as one take');
    assert.equal(regionOf(pub(g)), 1, 'the group holds the region');
    for (const m of pub(g).nodes) assert.equal(regionOf(m), 0, 'the mics stay whole');
});

test('(d) refusals: too short, not one take, mid-take', async () => {
    await withQ();
    const id = await recordTake('', 3000);
    assert.equal(await callNative('pocketPick', id, 0, 4), false);
    assert.match(pub(id).pocket.verdict, /too short for 4Q — left as played/);
    const empty = await callNative('createNode', 'clip', '');
    assert.equal(await callNative('pocketPick', empty, 0, 4), false, 'no take');
    assert.ok((await callNative('getPocketReport', empty)).refusal, 'the report says why');
    const long = await recordTake('', 12000);
    await callNative('startRecordingInNode', empty);
    assert.equal(await callNative('pocketPick', long, 0, 4), false, 'mid-take');
    assert.equal(await callNative('setPocket', long, true, 4), true, 'the fact stays live');
});

test('(e) negative index, bypassed region, and lit group + lit child', async () => {
    await withQ();
    const id = await recordTake('', 12000);
    assert.equal(await callNative('pocketPick', id, -1, 4), false, 'negative index refused');
    assert.equal(await callNative('pocketPick', id, 0, 4), true, 'picked');
    assert.equal((await callNative('getPocketReport', id, 4)).playing, 0);
    await callNative('toggleLoopWindow', id);
    assert.equal((await callNative('getPocketReport', id, 4)).playing, -1, 'bypassed is not playing');
    assert.equal(await callNative('pocketPick', id, 0, 4), true, 're-pick turns bypassed region back on');
    assert.equal((await callNative('getPocketReport', id, 4)).playing, 0, 'playing again');

    const g = await callNative('createNode', 'stack', '');
    const c = await callNative('createNode', 'clip', g);
    await callNative('setPocket', g, true, 4);
    await callNative('setPocket', c, true, 4);
    await callNative('startRecordingInNode', g);
    advanceBy(12000 - 100);
    await callNative('stopRecordingInNode', g);
    advanceBy(2000);
    assert.equal(regionOf(pub(g)), 1, 'outer group gets the region');
    assert.equal(regionOf(pub(c)), 0, 'child does not get a stacked region');
    await callNative('undo');
    await callNative('setLoopPoints', c, 0, 4000);
    assert.equal(await callNative('pocketPick', g, 0, 4), false, 'mapped child blocks group pick');

    // Group refused as too short -> lit child still gets its own auto-pick.
    const g2 = await callNative('createNode', 'stack', '');
    const c2 = await callNative('createNode', 'clip', g2);
    await callNative('setPocket', g2, true, 16);
    await callNative('setPocket', c2, true, 4);
    await callNative('startRecordingInNode', g2);
    advanceBy(12000 - 100);
    await callNative('stopRecordingInNode', g2);
    advanceBy(2000);
    assert.equal(regionOf(pub(g2)), 0, 'group refused as too short');
    assert.equal(regionOf(pub(c2)), 1, 'child still got its 4Q auto-pick');
});
