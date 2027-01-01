/**
 * The bar count (Q23): the pure math against the golden vectors the
 * engine reads too (timing::fitToBars / rescaleSpan / rescaleMap). The
 * verb itself is held to the engine by the differential's
 * `definer/loop-bars*` journeys.
 */

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { callNative } from '../mock_backend.js';
import { loadScenario } from '../mock/scenarios.js';
import { state } from '../mock/state.js';
import { fitToBars, rescaleMap, rescaleSpan } from '../time_map.js';

const golden = JSON.parse(readFileSync(
    new URL('../../../shared/timing_golden.json', import.meta.url), 'utf8')).loop_bars_cases;

test('golden: the defining loop trimmed to whole samples per bar', () => {
    for (const c of golden.fit) {
        assert.deepEqual(fitToBars({ segs: c.segments }, c.duration, c.bars).segs,
            c.expected, c.name);
    }
});

test('golden: a position on a rescaled timeline', () => {
    for (const c of golden.span) {
        assert.equal(rescaleSpan(c.v, c.to, c.from), c.expected, `span ${c.v}`);
    }
});

test('golden: a map on it keeps its period exact, inside its domain', () => {
    for (const c of golden.map) {
        assert.deepEqual(rescaleMap({ segs: c.segments }, c.to, c.from, c.domain).segs,
            c.expected, c.name);
    }
});

test('a position past what a double can multiply lands where the engine\'s 64 bits put it', () => {
    const from = 2 ** 29 + 1, to = 2 ** 29 - 6, v = 2 ** 28 + 12345;
    const exact = (2n * BigInt(v) * BigInt(to) + BigInt(from)) / (2n * BigInt(from));
    assert.equal(rescaleSpan(v, to, from), Number(exact));
});

test('a Pocket pick on a loop of several bars keeps Q and becomes that many bars', async () => {
    loadScenario('single-clip');
    const [take] = state.nodes;
    await callNative('setLoopBars', 16);
    const bar = state.islandQ;
    state.mockPocket = { [take.id]: { candidates: [{ cells: [4, 5, 6, 7] }] } };
    assert.equal(await callNative('pocketPick', take.id, 0, 4), true);
    assert.equal(take.loopEnd - take.loopStart, 4 * bar);
    assert.equal(state.islandQ, bar);
    assert.equal(state.loopBars, 4);
});
