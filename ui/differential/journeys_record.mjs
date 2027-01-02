/**
 * SEQUENCER RECORD'S JOURNEYS (docs/sequencer.md §17): a song written by
 * performing on its pads — the step a take opens, the presses between two
 * bar lines, the live step's growth, the held last step, writing on, and
 * what each of the two refuses. journeys.mjs adds these to its list.
 */

import { BLOCK } from './engine_process.mjs';

export function recordJourneys(Q) {
    const journeys = [];
    const journey = (name, run) => journeys.push({ name, run });
    const song = (n, len, gates = {}) => ({
        steps: Array.from({ length: n }, (_, i) => ({ name: String.fromCharCode(65 + i), len })), gates });

    // An empty island: the first take starts the song, the next ones open
    // a step each; their undo takes the step with them.
    journey('record/from-the-first-take', async s => {
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.take('@A', Q);
        await s.advance(2 * Q + 300);
        await s.take('@B', 4 * Q);
        await s.advance(Q);
        await s.take('@C', 2 * Q);
        await s.advance(3 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.advance(5 * Q);
        await s.callLive('playSequence', '@ROOT');
        await s.advance(3 * Q);
    });

    // Undone to nothing and back, Record on throughout.
    journey('record/undo-to-the-start', async s => {
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.create('@A');
        await s.record('@A', Q);
        await s.advance(700);
        await s.take('@B', 2 * Q);
        await s.advance(700);
        for (let i = 0; i < 4; i++) await s.callLive('undo');
        for (let i = 0; i < 4; i++) await s.callLive('redo');
        await s.advance(2 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.callLive('undo');
        await s.callLive('undo');
        await s.advance(700);
    });

    // Presses: one, several before one line, one taken back, none.
    journey('record/pads', async s => {
        await s.take('@A', Q);
        await s.take('@B', 2 * Q);
        await s.take('@C', 4 * Q);
        await s.advance(700);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(2 * Q);
        await s.call('pressPad', '@ROOT', '@A', false);
        await s.call('pressPad', '@ROOT', '@B', false);
        await s.advance(BLOCK);
        await s.call('pressPad', '@ROOT', '@B', true);
        await s.advance(3 * Q);
        await s.call('pressPad', '@ROOT', '@A', true);
        await s.call('pressPad', '@ROOT', '@A', false);
        await s.call('pressPad', '@ROOT', '@A', false);
        await s.call('pressPad', '@ROOT', '@ROOT', false);
        await s.call('pressPad', '@A', '@B', false);
        await s.advance(Q);
        await s.call('toggleMute', '@C');
        await s.call('renameNode', '@C', 'pad');
        await s.advance(2 * Q);
        await s.call('pressPad', '@ROOT', '@C', false);
        await s.advance(4 * Q);
        await s.callLive('undo');
        await s.callLive('undo');
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.call('pressPad', '@ROOT', '@C', true);
        await s.advance(Q);
        await s.callLive('undo');
        await s.callLive('undo');
        await s.callLive('undo');
    });

    // A pad under a live take, and a take whose track a pad then switches.
    journey('record/pad-under-a-take', async s => {
        await s.take('@A', Q);
        await s.take('@B', 2 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(700);
        await s.create('@C');
        await s.callLive('startRecordingInNode', '@C');
        await s.advance(BLOCK);
        await s.until('@C capturing', s.capturingIn('@C'));
        await s.advance(Q + 300);
        await s.callLive('pressPad', '@ROOT', '@A', false);
        await s.callLive('pressPad', '@ROOT', '@C', false);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.callLive('playSequence', '@ROOT');
        await s.advance(2 * Q);
        await s.callLive('stopRecordingInNode', '@C');
        await s.until('@C settled', st => !s.hotIn('@C')(st));
        await s.advance(BLOCK);
        for (let i = 0; i < 4; i++) await s.callLive('undo');
        for (let i = 0; i < 4; i++) await s.callLive('redo');
        await s.advance(Q);
    });

    // Off, held past the song's end, then written on: in phase.
    journey('record/write-on', async s => {
        await s.take('@A', Q);
        await s.take('@B', 4 * Q);
        await s.advance(Q + 700);
        await s.callLive('setSequenceRecord', '@ROOT', true, s.fromZero(2 * Q));
        await s.advance(3 * Q);
        await s.call('pressPad', '@ROOT', '@B', false);
        await s.advance(2 * Q + 50);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.advance(6 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(Q);
        await s.call('pressPad', '@ROOT', '@B', true);
        await s.advance(2 * Q);
        await s.callLive('togglePlayback');
        await s.advance(2 * BLOCK);
        await s.callLive('togglePlayback');
        await s.advance(9 * Q);
        // From the song itself, bypassed, and from a stopped transport.
        await s.callLive('toggleSequence', '@ROOT');
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(Q);
        await s.callLive('togglePlayback');
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(3 * Q);
        await s.callLive('undo');
        await s.callLive('undo');
    });

    // From the middle of a song with gates, and one whose end is cued.
    journey('record/from-a-song', async s => {
        await s.take('@A', Q);
        await s.take('@B', 2 * Q);
        await s.call('setSequence', '@ROOT', song(3, 4 * Q, { '@A': [1, 0, 1], '@B': [0, 1, 1] }));
        await s.advance(5 * Q + 300);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(2 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        const cued = song(2, 4 * Q, { '@A': [1, 0] });
        cued.steps[1].cue = true;
        await s.call('setSequence', '@ROOT', cued);
        await s.advance(5 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(2 * Q + 200);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.callLive('auditionStep', '@ROOT', 1);
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(Q);
    });

    // A group writes its own song; a take into it opens the step there.
    journey('record/in-a-group', async s => {
        await s.take('@A', Q);
        await s.create('@G', 'stack');
        await s.callLive('setSequenceRecord', '@G', true);
        await s.take('@M', 2 * Q, '@G');
        await s.advance(700);
        await s.take('@N', 4 * Q, '@G');
        await s.advance(Q);
        await s.call('pressPad', '@G', '@M', false);
        await s.call('pressPad', '@G', '@A', false);
        await s.take('@B', 2 * Q);
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.callLive('setSequenceRecord', '@G', false);
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.callLive('playSequence', '@G');
        await s.advance(Q);
        await s.callLive('deleteNode', '@G');
        await s.callLive('undo');
        await s.advance(700);
    });

    // A sub-group's take: a group new to the song opens a step, one that
    // was playing does not. A one-shot of the song being written.
    journey('record/groups-and-one-shots', async s => {
        await s.take('@A', Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.create('@G', 'stack');
        await s.create('@M', 'clip', '@G');
        await s.create('@N', 'clip', '@G');
        await s.record('@G', 2 * Q, { watch: '@M' });
        await s.advance(700);
        await s.take('@O', 2 * Q, '@G');
        await s.advance(700);
        await s.take('@S', Q);
        await s.call('setPeriodSource', '@S', 'context');
        await s.advance(5 * Q);
        await s.callLive('deleteNode', '@S');
        await s.callLive('undo');
        await s.advance(Q);
    });

    // Loops that are no take: Record goes on waiting for one.
    journey('record/import-while-waiting', async s => {
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.create('@A');
        await s.call('importAudio', '@A', s.wav(2 * Q), s.fromZero(0));
        await s.advance(Q);
        await s.take('@B', 2 * Q);
        await s.advance(Q);
        await s.call('pressPad', '@ROOT', '@A', false);
        await s.advance(2 * Q);
    });

    // What a song being written refuses, and what one held gives way to.
    journey('record/refusals', async s => {
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.callLive('playSequence', '@ROOT');
        await s.call('setSequence', '@ROOT', song(2, 4 * Q));
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.call('setSequence', '@ROOT', null);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.call('setSequence', '@ROOT', song(2, 4 * Q));
        await s.take('@A', Q);
        await s.take('@B', 4 * Q);
        await s.callLive('setSequenceRecord', '@A', true);
        await s.callLive('setSequenceRecord', 'no-such-node', true);
        await s.call('setSequence', '@ROOT', song(2, 4 * Q));
        await s.call('toggleSequence', '@ROOT');
        await s.callLive('auditionStep', '@ROOT', 0);
        await s.callLive('seekTransport', Q);
        await s.call('setLoopPoints', '@ROOT', 0, 2 * Q);
        await s.call('toggleLoopWindow', '@ROOT');
        await s.callLive('bounce', '@ROOT', s.scratch('refused.wav'));
        await s.call('setLoopPoints', '@B', 0, 2 * Q);
        await s.call('setPeriodSource', '@A', 'context');
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.callLive('seekTransport', Q);
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.call('setSequence', '@ROOT', song(3, 2 * Q));
        await s.advance(Q);
        await s.call('setLoopPoints', '@ROOT', 0, 4 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.callLive('playSequence', '@ROOT');
        await s.call('toggleLoopWindow', '@ROOT');
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(Q);
    });

    // Q stands while a song is written, whatever names it; held, the
    // song gives way.
    journey('record/new-q', async s => {
        await s.take('@A', 4 * Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.call('setLoopBars', 4);
        await s.call('setLoopPoints', '@A', 0, 2 * Q);
        await s.take('@B', 8 * Q);
        await s.call('setDefiner', '@B');
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', false);
        await s.call('setDefiner', '@B');
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.call('undo');
        await s.advance(Q);
    });

    journey('record/undo-what-it-stands-on', async s => {
        await s.take('@A', Q);
        await s.take('@B', 4 * Q);
        await s.call('setSequence', '@ROOT', song(2, 4 * Q));
        await s.call('toggleSequence', '@ROOT');
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(Q);
        await s.call('undo');
        await s.advance(Q);
    });

    // An empty track's pad is off before its take: the take sounds.
    journey('record/take-on-a-pad-pressed-off', async s => {
        await s.take('@A', Q);
        await s.create('@B');
        await s.callLive('setSequenceRecord', '@ROOT', true);
        await s.advance(Q + 600);
        await s.call('pressPad', '@ROOT', '@B', false);
        await s.advance(2 * Q);
        await s.take('@B', 2 * Q);
        await s.advance(2 * Q);
    });

    journey('record/song-above', async s => {
        await s.take('@A', Q);
        await s.create('@G', 'stack');
        await s.take('@M', 2 * Q, '@G');
        await s.callLive('setSequenceRecord', '@G', true);
        await s.advance(Q);
        await s.call('setSequence', '@ROOT', song(2, 4 * Q));
        await s.advance(Q);
        await s.callLive('setSequenceRecord', '@G', false);
        await s.call('setSequence', '@ROOT', song(2, 4 * Q));
        await s.advance(Q);
    });

    // A first group take that snaps back: each track wears its loop, and
    // the group goes on being performed on.
    journey('record/group-take-snaps-back', async s => {
        await s.take('@A', Q);
        await s.take('@B', 4 * Q);
        await s.create('@G', 'stack');
        await s.create('@M', 'clip', '@G');
        await s.create('@N', 'clip', '@G');
        await s.callLive('setSequenceRecord', '@G', true);
        await s.record('@G', Math.round(5.55 * Q), { watch: '@M' });
        await s.advance(Q + 600);
        await s.call('pressPad', '@G', '@M', false);
        await s.advance(2 * Q);
        await s.callLive('undo');
        await s.callLive('undo');
        await s.advance(Q);
    });

    return journeys;
}
