/**
 * The bar count (Q23): the pure math against the golden vectors the
 * engine reads too (timing::fitToBars / rescaleSpan / rescaleMap). The
 * verb itself is held to the engine by the differential's
 * `definer/loop-bars*` journeys.
 */

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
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
