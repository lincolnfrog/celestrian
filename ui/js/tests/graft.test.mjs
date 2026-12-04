/**
 * THE GRAFT (design_language.md Q13 for groups) — what the differential
 * suite cannot compare (ui/differential/journeys_graft.mjs holds the
 * graft's published facts to the engine):
 *
 *  - the grafted take's waveform: one pass of the group's loop, silent
 *    wherever the pass did not play (the engine's take is real silence
 *    there; the mock draws it from the pass it recorded);
 *  - the view after a graft: the group still sets the tempo (the trim
 *    view, its Q lamp), and the grafted track is one of its mics, drawn
 *    whole beside them.
 */

import test from 'node:test';
import assert from 'node:assert/strict';

import { callNative, getState, loadScenario, advanceBy }
    from '../mock_backend.js';
import { deriveViewModel } from '../view_model.js';
import { MOCK_Q as Q, nodeById, laneOf } from './helpers.mjs';

const findN = id => nodeById(id, getState().nodes);

/** A first take of `len` samples on a new group of `mics` tracks. */
async function recordGroup(mics, len) {
    const g = await callNative('createNode', 'stack', '');
    const ids = [];
    for (let i = 0; i < mics; i++) ids.push(await callNative('createNode', 'clip', g));
    await callNative('startRecordingInNode', g);
    advanceBy(len);
    await callNative('stopRecordingInNode', g);
    advanceBy(0);
    return { g, ids };
}

/** Graft a new empty track into `g` and run its one pass to the end. */
async function graftInto(g) {
    const n = await callNative('createNode', 'clip', g);
    assert.equal(await callNative('startRecordingInNode', n), true, 'the graft arms');
    advanceBy(8 * Q);
    assert.equal(findN(n).isRecording, false, 'one pass, then it commits by itself');
    return n;
}

test('a graft is silent wherever its pass did not play', async () => {
    loadScenario('empty');
    const { g } = await recordGroup(2, 4 * Q);
    await callNative('setLoopPoints', g, Q, 3 * Q);
    const n = await graftInto(g);
    assert.equal(findN(n).duration, 4 * Q, 'the group\'s whole loop');
    assert.equal(findN(n).origin, findN(g).origin, 'in the group\'s frame');
    // Eight peaks of Q/2: the pass wrote the window [Q, 3Q) only.
    const peaks = await callNative('getWaveform', n, 8);
    assert.deepEqual(peaks.map(p => p > 0), [false, false, true, true, true, true, false, false]);
    // Widened, the window plays the silence too: nothing re-records it.
    await callNative('setLoopPoints', g, 0, 4 * Q);
    assert.deepEqual((await callNative('getWaveform', n, 8)).map(p => p > 0),
        [false, false, true, true, true, true, false, false]);
});

test('after a graft the group still sets the tempo, the new track one of its mics', async () => {
    loadScenario('empty');
    const { g, ids } = await recordGroup(2, 4 * Q);
    await callNative('setLoopPoints', g, Q, 3 * Q);
    const n = await graftInto(g);
    const vm = deriveViewModel(getState());
    const group = laneOf(vm, g);
    assert.equal(group.isQDefiner, true, 'the Q lamp stays lit on the group');
    for (const id of [...ids, n]) {
        const lane = laneOf(vm, id);
        assert.equal(lane.definerMember, true, `${id}: a mic of the tempo group`);
        // Whole: the group's 4Q loop is two of the window's Qs.
        assert.deepEqual(lane.reps.map(r => [r.startQ, r.endQ]), [[0, 2]],
            `${id}: drawn whole, in the group's buffer frame`);
    }
});
