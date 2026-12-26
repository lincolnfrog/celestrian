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

test('a stop just past a divisor of the cycle snaps back to it', async () => {
    const Q = await fourQFrame();
    const id = await callNative('createNode', 'clip', '');
    await callNative('startRecordingInNode', id);
    while (published(id).isPendingStart) advanceBy(64);
    advanceBy(Math.round(2.02 * Q) - published(id).duration);
    await callNative('stopRecordingInNode', id, false);
    advanceBy(10 * Q);
    const n = published(id);
    assert.equal(n.duration, 3 * Q, 'the tail is kept');
    assert.equal(n.loopStart, 0);
    assert.equal(n.loopEnd, 2 * Q, 'loops the 2Q it passed');
    assert.equal(frameOf(), 4 * Q, 'the frame stays');
    await callNative('undo');
    assert.ok(!(published(id)?.duration > 0), 'one undo removes the take and its loop');
});

test('a second stop while awaiting stop commits on the next block and snaps back', async () => {
    const Q = await fourQFrame();
    const id = await callNative('createNode', 'clip', '');
    await callNative('startRecordingInNode', id);
    // Advance until capturing (~2.3Q captured, waiting for 4Q after first stop).
    advanceBy(Math.round(3.3 * Q));
    await callNative('stopRecordingInNode', id, false);
    assert.equal(published(id).isAwaitingStop, true);
    const liveBefore = published(id).duration;
    // Second stop commits on the very next block and snaps back to 2Q.
    await callNative('stopRecordingInNode', id, false);
    advanceBy(64);
    const n = published(id);
    assert.equal(n.isRecording, false, 'committed on next block');
    assert.equal(n.duration, liveBefore, 'raw tail kept');
    assert.equal(n.loopStart, 0);
    assert.equal(n.loopEnd, 2 * Q, 'snapped back to divisor <= L');
    assert.equal(frameOf(), 4 * Q, 'frame stays 4Q');
});

test('a second stop before 1Q lands cleanly on 1Q instead of an off-grid loop', async () => {
    const Q = await fourQFrame();
    const id = await callNative('createNode', 'clip', '');
    await callNative('startRecordingInNode', id);
    // Advance until ~0.7Q captured (wait out the arm boundary first).
    while (published(id).isPendingStart) advanceBy(64);
    advanceBy(Math.round(0.7 * Q));
    await callNative('stopRecordingInNode', id, false);
    await callNative('stopRecordingInNode', id, false);
    advanceBy(2 * Q);
    const n = published(id);
    assert.equal(n.isRecording, false);
    assert.equal(n.duration, Q, 'landed cleanly on 1Q');
    assert.equal(frameOf(), 4 * Q, 'frame stays 4Q');
});

test('a multi-mic group snap-back loops the group rather than each child', async () => {
    const Q = await fourQFrame();
    const grp = await callNative('createNode', 'stack', '');
    const c1 = await callNative('createNode', 'clip', grp);
    const c2 = await callNative('createNode', 'clip', grp);
    await callNative('startRecordingInNode', grp);
    advanceBy(Math.round(5.3 * Q));
    await callNative('stopRecordingInNode', grp, false);
    advanceBy(10 * Q);
    assert.equal(published(grp).loopStart, 0);
    assert.equal(published(grp).loopEnd, 4 * Q, 'group wears the snap-back loop');
    assert.ok(!(published(c1).loopEnd > 0), 'child 1 has no separate loop');
    assert.ok(!(published(c2).loopEnd > 0), 'child 2 has no separate loop');
    assert.equal(frameOf(), 4 * Q, 'frame stays 4Q');
});

test('Auto-Pocket still runs on a take that snapped back', async () => {
    const Q = await fourQFrame();
    const id = await callNative('createNode', 'clip', '');
    await callNative('setPocket', id, true, 4);
    await callNative('startRecordingInNode', id);
    advanceBy(Math.round(6.3 * Q));  // 5.3–6.3Q captured -> commits 6–7Q, snaps back to 4Q
    await callNative('stopRecordingInNode', id, false);
    advanceBy(10 * Q);
    const n = published(id);
    assert.ok(n.pocket && n.pocket.verdict && n.pocket.verdict.length > 0,
        'Auto-Pocket ran despite snap-back');
});
