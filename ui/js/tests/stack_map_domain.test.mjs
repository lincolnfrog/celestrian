/**
 * THE DOMAIN A GROUP'S MAP SELECTS OVER (composition.md §1) is what the
 * group PLAYS with no map of its own — its active song, else the repeat
 * of what its children play (period_law.js mapDomain; engine
 * period_law::mapDomainOf). setSegments refuses a list past it and
 * setLoopPoints clamps a drag to it, as for a clip's take; a group lane
 * measures its brackets, bands and panel over it.
 */

import test from 'node:test';
import assert from 'node:assert/strict';

import { mapDomain, intrinsicPeriod } from '../vm/published.js';
import { deriveViewModel } from '../view_model.js';
import { callNative, getState, loadScenario } from '../mock_backend.js';
import { SCENE_Q as Q, clipAt, groupAt, island, recordTake } from './helpers.mjs';

const clip = (id, durQ, extra) => clipAt(id, 0, durQ, extra);
const stack = (id, nodes, extra) => groupAt(id, 0, nodes, extra);
const win = (a, b) => ({ loopStart: a * Q, loopEnd: b * Q, windowActive: true });
const song = (...lensQ) => ({ sequence: { steps: lensQ.map(l => ({ name: 'S', len: l * Q })) } });
const laneOf = (state, id) => deriveViewModel(state).lanes.find(l => l.id === id);

test('the domain: what a group plays with no map of its own', () => {
    const domainQ = n => mapDomain(n, Q) / Q;
    assert.equal(domainQ(stack('g', [clip('a', 2), clip('b', 3)])), 6);
    assert.equal(domainQ(stack('g', [clip('a', 8, win(0, 2)), clip('b', 2)])), 2,
        'a child\'s window shortens it');
    assert.equal(domainQ(stack('g', [clip('a', 2),
        clip('s', 3, { periodSource: 'context' })])), 2, 'a one-shot adds nothing');
    assert.equal(domainQ(stack('g', [clip('d', 1.3), clip('b', 2)])), 26,
        'a drifting child repeats too');
    assert.equal(domainQ(stack('g', [stack('s', [clip('k', 1)], song(8))])), 8,
        'a member\'s song is what it plays');
    assert.equal(domainQ(stack('g', [clip('k', 2)], song(2, 4, 2))), 8,
        'its own song');
    assert.equal(domainQ(stack('g', [clip('k', 2)], { ...song(2, 4, 2), ...win(2, 6) })), 8,
        'its own map aside');
    assert.equal(domainQ(stack('g', [])), 0);
    assert.equal(domainQ(stack('g', [clip('h', 0.5)])), 0.5, 'unseeded by Q');
    // What the group PLAYS, as its lane tiles it, is the fold of what its
    // children play.
    assert.equal(intrinsicPeriod(
        stack('g', [clip('a', 8, win(0, 2)), clip('b', 2)]), Q), 2 * Q);
});

test('a group window stored past what the group plays is still its map', () => {
    // An 8Q take windowed to 2Q beside a 2Q loop: the group plays a 2Q
    // cycle. Its own window [0, 4Q) — longer than that, as stored before
    // the domain bounded it — is a map the engine folds on: the island
    // cycles on 4Q.
    const g = stack('g', [clip('a', 8, win(0, 2)), clip('b', 2)], win(0, 4));
    const vm = deriveViewModel(island([g]));
    assert.equal(vm.cycleQ, 4, 'the map sets the frame');
    const lane = vm.lanes.find(l => l.id === 'g');
    assert.equal(lane.windowChipQ, 4, 'the lane wears the map');
    assert.equal(lane.periodQ, 4);
    assert.deepEqual(lane.bandSegs, [[0, 4]]);
    assert.equal(lane.bandTotalQ, 4, 'over the map, the domain being shorter');
    assert.deepEqual(lane.reps.map(r => [r.startQ, r.endQ, r.srcSegs]),
        [[0, 4, [[0, 1]]]], 'one tile: the whole extent');
    // Its members are shown through it: two passes of the 2Q window.
    const a = vm.lanes.find(l => l.id === 'a');
    assert.equal(a.underMap, true);
    assert.deepEqual(a.reps[0].srcSegs, [[0, 0.25], [0, 0.25]]);
});

test('a group window that spans the whole domain is no map to show', () => {
    const g = stack('g', [clip('a', 8), clip('b', 2)], win(0, 8));
    const lane = laneOf(island([g]), 'g');
    assert.ok(!lane.windowChipQ, 'no chip');
    assert.equal(lane.window, null);
    assert.equal(lane.periodQ, 8);
});

test('a group lane measures its map chrome over its domain: a song\'s ' +
     'group over the song, the group around it over that song', () => {
    // A 1Q take beside OUTER ⊃ BAND, whose 2Q | 4Q | 2Q song arranges a
    // 2Q take: both groups play the 8Q song.
    const band = stack('band', [clip('x', 2)], song(2, 4, 2));
    const nodes = [clip('a', 1), stack('outer', [band])];
    for (const id of ['outer', 'band']) {
        const lane = laneOf(island(nodes), id);
        assert.deepEqual([lane.periodQ, lane.intrinsicQ, lane.bandTotalQ], [8, 8, 8],
            `${id}: the lane, its brackets and its bands span the song`);
        assert.deepEqual(lane.reps[0].srcSegs, [[0, 1]], `${id}: each tile is the song`);
    }
});

test('a group whose member plays a window of its take offers no wider map', () => {
    // A 4Q take windowed to 1Q, alone in its group: the group plays 1Q, so
    // its lane offers no window inside that (1Q has none to make) — and
    // its 4Q tile draws what it plays four times.
    const kit = stack('kit', [clip('mic', 4, win(0, 1))]);
    const lane = laneOf(island([clip('a', 1), kit]), 'kit');
    assert.deepEqual([lane.intrinsicQ, lane.bandTotalQ], [1, 1], 'the 1Q domain');
    assert.equal(lane.bandEditable, false, 'no bands over 1Q');
});

test('a bypassed group window switched on after Q moved under it plays as ' +
     'stored and is drawn drifting (↯)', async () => {
    // Engine twin: tests/definer_handoff_tests.cc, the same sequence.
    loadScenario('empty');
    const g = await callNative('createNode', 'stack', '');
    const take = await recordTake(g, 4000, { stopEarly: 0, settle: 0 });
    await callNative('setLoopPoints', g, 0, 2000);
    await callNative('toggleLoopWindow', g);
    await callNative('setLoopPoints', take, 0, 1500);
    assert.equal(getState().quantum, 1500, 'Q moved under the window');
    assert.equal(await callNative('toggleLoopWindow', g), true, 'switched on');
    const st = getState();
    const lane = deriveViewModel(st).lanes.find(l => l.id === g);
    assert.equal(lane.windowChipQ, 2000 / 1500, 'the window plays as stored');
    assert.equal(lane.drifting, true, 'it drifts');
    assert.equal(lane.driftShown, true, 'and the rail says so (↯)');
});

test('a group\'s ↺ with no map stands anywhere in what it plays: a top past ' +
     'the 2Q take, over the song', () => {
    // Engine twin: tests/sequencer_tests.cc, the same arrangement — the
    // engine keeps (and publishes) a top inside the group's domain.
    const band = stack('band', [clip('x', 2)], { ...song(2, 4, 2), loopTop: 7 * Q });
    const outer = stack('outer', [band], { loopTop: 5 * Q });
    const vm = deriveViewModel(island([clip('a', 1), outer]));
    const lane = id => vm.lanes.find(l => l.id === id);
    assert.equal(lane('band').storedTopQ, 7, 'BAND keeps 7Q of its 8Q song');
    assert.equal(lane('outer').storedTopQ, 5, 'OUTER keeps 5Q of what it plays');
    assert.equal(lane('band').retimePeriodQ, 8, 'the kept set is the song');
});

test('with no map on it a group\'s lane keeps the cycle it plays', () => {
    const lane = laneOf(island([stack('g', [clip('a', 8, win(0, 2)), clip('b', 2)])]), 'g');
    assert.deepEqual([lane.periodQ, lane.intrinsicQ, lane.bandTotalQ], [2, 2, 2]);
    assert.deepEqual(lane.reps.map(r => [r.startQ, r.endQ]), [[0, 2]]);
});
