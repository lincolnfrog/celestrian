/**
 * THE FITTING STOP in the mock (engine twin: tests/fit_stop_tests.cc;
 * the rule: timing::fitStopTarget, golden fit_stop_cases). A plain take
 * lands on a length that fits the cycle heard at arm; a snap-back keeps
 * its tail and loops the multiple, inside the take's undo step; ⌥ (the
 * free stop) takes the plain next whole Q.
 */
import test from 'node:test';
import assert from 'node:assert/strict';

import { advanceBy, callNative, getState } from '../mock_backend.js';
import { published, recordIsland } from './mock_scene.mjs';
import { deriveViewModel } from '../view_model.js';

/** 1Q definer + a 4Q loop; answers Q. */
async function fourQFrame() {
    await recordIsland(1000);
    const Q = getState().quantum;
    await recordFor(3.7 * Q);
    assert.equal(frameOf(), 4 * Q, 'the frame is 4Q');
    return Q;
}
/** The island's frame in samples: the view model's lcm. */
const frameOf = () => deriveViewModel(getState()).lcmQ * getState().quantum;

/** Arm a new clip, let `samples` pass, stop (free or not), settle. */
async function recordFor(samples, { free = false } = {}) {
    const id = await callNative('createNode', 'clip', '');
    await callNative('startRecordingInNode', id);
    advanceBy(Math.round(samples));
    await callNative('stopRecordingInNode', id, free);
    advanceBy(10 * getState().quantum);
    return id;
}

test('a stop just past the cycle snaps back: the tail is kept, the loop is the cycle', async () => {
    const Q = await fourQFrame();
    const frame = frameOf();
    const id = await recordFor(5.3 * Q);  // the arm wait leaves 4.3–5.3Q captured
    const n = published(id);
    assert.ok(n.duration >= 5 * Q && n.duration <= 6 * Q, `tail kept (${n.duration / Q}Q)`);
    assert.equal(n.loopStart, 0);
    assert.equal(n.loopEnd, 4 * Q, 'loops the cycle');
    assert.equal(frameOf(), frame, 'the frame stays');
    await callNative('undo');
    assert.ok(!(published(id)?.duration > 0), 'one undo removes the take and its loop');
    await callNative('redo');
    assert.equal(published(id).loopEnd, 4 * Q, 'redo brings both back');
});

test('⌥ (the free stop) takes the next whole Q: the frame may grow', async () => {
    const Q = await fourQFrame();
    const id = await recordFor(5.3 * Q, { free: true });
    const n = published(id);
    assert.equal(n.duration % Q, 0, 'a whole Q');
    assert.ok(n.duration >= 5 * Q && n.duration <= 6 * Q);
    assert.ok(!(n.loopEnd > 0), 'no loop');
    assert.ok(frameOf() > 4 * Q, `the frame grew (${frameOf() / Q}Q)`);
});

test('a take shorter than the cycle runs on to the next divisor', async () => {
    const Q = await fourQFrame();
    const id = await recordFor(3.4 * Q);  // 2.4–3.4Q captured: past 2Q -> 4Q
    assert.equal(published(id).duration, 4 * Q);
    assert.equal(frameOf(), 4 * Q);
});
