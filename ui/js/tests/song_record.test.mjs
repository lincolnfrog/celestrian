/**
 * SEQUENCER RECORD in the view (docs/sequencer.md §17): what a published
 * song on air makes of the frame, the lanes, the grid's columns and the
 * chip. The song itself is pinned by song_record_tests.cc and the
 * differential journeys (differential/journeys_record.mjs).
 */

import test from 'node:test';
import assert from 'node:assert/strict';

import { activeSequenceSamples, livePhaseOf, keepsQ } from '../sequence_program.js';
import { columnsOf, playingColumn } from '../session_view/seq_columns.js';
import { buildSeqRow, rootSeqChip, attachSeqDims } from '../vm/sequence_rows.js';

const Q = 1000;
const children = [{ id: 'a', type: 'clip', name: 'a' }, { id: 'b', type: 'clip', name: 'b' }];
const songOf = (lens, live) => ({
    steps: lens.map(q => ({ name: '', len: q * Q })),
    gates: { b: lens.map((_, i) => i < lens.length - 1) },
    seed: 0, ...(live ? { live, landing: ['b'] } : {}),
});
const rowOf = (holder, editable = true, taking = !editable) => buildSeqRow({
    holder, ownerId: 'root', children, depth: 0, quantum: Q,
    qEstablished: true, innerCycleQ: 4, editable, taking });

test('a song on air has no length: the stack plays the jam', () => {
    assert.equal(activeSequenceSamples({ sequence: songOf([4, 4]) }), 8 * Q);
    for (const live of ['writing', 'holding']) {
        const holder = { sequence: songOf([4, 4], live) };
        assert.equal(activeSequenceSamples(holder), 0);
        assert.equal(livePhaseOf(holder), live);
    }
    assert.equal(livePhaseOf({ songWaiting: true }), 'waiting');
    assert.equal(livePhaseOf({}), '');
});

test('the grid takes edits again once Record is off', () => {
    assert.equal(rowOf({ sequence: songOf([4, 4], 'writing') }).editable, false);
    assert.equal(rowOf({ songWaiting: true }).editable, false);
    assert.equal(rowOf({ sequence: songOf([4, 4], 'holding') }).editable, true);
    const underTake = rowOf({ sequence: songOf([4, 4], 'writing') }, false);
    assert.equal(underTake.taking, true);
    assert.deepEqual(underTake.landing, ['b']);
});

test('a take anywhere holds Record; a song written below locks the one above', () => {
    const elsewhere = rowOf({ sequence: songOf([4, 4]) }, true, true);
    assert.equal(elsewhere.taking, true);
    assert.equal(elsewhere.editable, true);
    const inner = live => ({ sequence: songOf([4, 4]),
        nodes: [{ id: 'a', type: 'stack', nodes: [], ...live }] });
    const above = rowOf(inner({ sequence: songOf([4, 4], 'writing') }));
    assert.equal(above.editable, false);
    assert.equal(above.writingBeneath, true);
    assert.equal(rowOf(inner({ sequence: songOf([4, 4], 'holding') })).editable, true);
    assert.equal(keepsQ(inner({ sequence: songOf([4, 4], 'writing') })), true);
    assert.equal(keepsQ(inner({ songWaiting: true })), false, 'no song to keep it for');
});

test('the live column keeps a quarter of the grid, and is the one that plays', () => {
    const { cols, total } = columnsOf(rowOf({ sequence: songOf([40, 20, 1], 'writing') }));
    assert.equal(cols[2].start, 60);
    assert.equal(cols[2].len / total, 0.25);
    const long = columnsOf(rowOf({ sequence: songOf([4, 40], 'writing') }));
    assert.equal(long.cols[1].len, 40, 'a longer one is its own length');
    assert.equal(playingColumn(rowOf({ sequence: songOf([4, 40], 'writing') }), 1), 1);
    // Written, the columns are on the time axis again.
    assert.equal(columnsOf(rowOf({ sequence: songOf([40, 20, 1]) })).total, 61);
});

test('a lane gated off on air is dim across the whole frame', () => {
    const lanes = [{ id: 'a', kind: 'clip' }, { id: 'b', kind: 'clip' }];
    attachSeqDims(lanes, 0, 2, children, songOf([40, 20], 'writing'), Q, 3, 4);
    assert.equal(lanes[0].seqDims, undefined);
    assert.deepEqual(lanes[1].seqDims, [{ periodQ: 4, offSegsQ: [[0, 4]], cueSegsQ: null }]);
});

test('a song still being written is not judged for drift', () => {
    const nodes = [{ id: 'a', type: 'clip', duration: 4 * Q, periodSource: 'own' }];
    const written = rootSeqChip({ sequence: songOf([4, 1]) }, nodes, Q);
    assert.ok(written.drift && !written.writing);
    const writing = rootSeqChip({ sequence: songOf([4, 1], 'writing') }, nodes, Q);
    assert.ok(!writing.drift && writing.writing);
});
