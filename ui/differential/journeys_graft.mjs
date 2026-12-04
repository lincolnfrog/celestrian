/**
 * THE GRAFT'S JOURNEYS (design_language.md Q13 for groups): a new track
 * recorded INSIDE the group that defines Q is no second thing — no lock,
 * one pass of the group's loop in the group's frame, the group still the
 * definer; a sole defining track's trim moves up onto its group with it
 * (the hoist, one undo step with the take). The arms that are NOT grafts
 * lock as before. journeys.mjs adds these to its list.
 */

import { BLOCK } from './engine_process.mjs';

/** Arm through `arm` and let the graft `watch` run its one pass: it
 * commits by itself. */
async function graft(s, arm, watch) {
    await s.call('startRecordingInNode', arm);
    await s.advance(BLOCK);
    await s.until(`${watch} capturing`, s.capturingIn(watch));
    await s.until(`${watch} settled`, st => !s.hotIn(watch)(st));
    await s.advance(BLOCK);
}

/** A first take on a new two-mic group @G (@M1, @M2), `len` long. */
async function twoMics(s, len) {
    await s.create('@G', 'stack');
    await s.create('@M1', 'clip', '@G');
    await s.create('@M2', 'clip', '@G');
    await s.record('@G', len, { watch: '@M1' });
}

/** The journeys, at the suite's Q. */
export function graftJourneys(Q) {
    const journeys = [];
    const journey = (name, run) => journeys.push({ name, run });

    // A windowed two-mic definer takes a graft through its empty track's
    // record button; the window stays free (widened, re-trimmed); then a
    // real second thing locks every member.
    journey('graft/windowed-group', async s => {
        await twoMics(s, 4 * Q);
        await s.call('setLoopPoints', '@G', Q, 3 * Q);
        await s.advance(1300);
        await s.create('@N', 'clip', '@G');
        await graft(s, '@N', '@N');
        await s.advance(Q);
        await s.call('setLoopPoints', '@G', 0, 4 * Q);
        await s.advance(Q + 400);
        await s.call('setLoopPoints', '@G', 2 * Q, 3 * Q);
        await s.advance(700);
        await s.take('@C', Q);
        await s.advance(Q);
        await s.call('undo');
    });

    // A whole group, armed through its own record button mid-loop: the
    // pass starts at the group's top.
    journey('graft/whole-group', async s => {
        await twoMics(s, 2 * Q);
        await s.create('@N', 'clip', '@G');
        await s.advance(Q / 2 + 300);
        await graft(s, '@G', '@N');
        await s.advance(Q);
    });

    // Through a bypassed window: one pass of the whole loop from the next
    // Q line, wrapping at the loop's top; the window switched on again.
    journey('graft/through-a-bypassed-window', async s => {
        await twoMics(s, 4 * Q);
        await s.call('setLoopPoints', '@G', Q, 2 * Q);
        await s.call('toggleLoopWindow', '@G');
        await s.create('@N', 'clip', '@G');
        await s.toPhase(Q - 900, 4 * Q);
        await graft(s, '@N', '@N');
        await s.call('toggleLoopWindow', '@G');
        await s.advance(Q);
    });

    // Two empty tracks at once, through the island's record button.
    journey('graft/two-tracks', async s => {
        await twoMics(s, 4 * Q);
        await s.call('setLoopPoints', '@G', Q, 3 * Q);
        await s.create('@A', 'clip', '@G');
        await s.create('@B', 'clip', '@G');
        await graft(s, '@ROOT', '@A');
    });

    // A graft cancelled while armed leaves the island as it found it.
    journey('graft/cancelled', async s => {
        await twoMics(s, 4 * Q);
        await s.call('setLoopPoints', '@G', Q, 3 * Q);
        await s.create('@N', 'clip', '@G');
        await s.call('startRecordingInNode', '@N');
        await s.call('stopRecordingInNode', '@N');
        await s.advance(BLOCK);
    });

    // NOT a graft: a target in a nested group, a target outside the
    // group beside one inside it — each locks the definer as before.
    journey('graft/not-nested-or-outside', async s => {
        await twoMics(s, 4 * Q);
        await s.call('setLoopPoints', '@G', Q, 3 * Q);
        await s.create('@H', 'stack', '@G');
        await s.create('@N', 'clip', '@H');
        await s.record('@N', Q);
        await s.call('undo');
        await s.call('undo');
        await s.create('@O', 'clip');
        await s.create('@P', 'clip', '@G');
        await s.record('@ROOT', Q, { watch: '@O' });
        await s.advance(Q);
    });

    // NOT a graft: a definer beside other content (a hand-off with
    // company), and a group with a song.
    journey('graft/not-with-company-or-a-song', async s => {
        await s.take('@K', Q);
        await twoMics(s, 4 * Q);
        await s.call('setDefiner', '@G');
        await s.call('setLoopPoints', '@G', Q, 3 * Q);
        await s.create('@N', 'clip', '@G');
        await s.record('@N', Q);
        await s.call('deleteNode', '@K');
        await s.call('deleteNode', '@N');
        await s.call('setSequence', '@G', { steps: [{ name: 'A', len: 2 * Q }], gates: {} });
        await s.create('@S', 'clip', '@G');
        await s.record('@S', Q);
        await s.advance(Q);
    });

    // A hand-off stands through a graft.
    journey('graft/hand-off-stands', async s => {
        await s.take('@K', Q);
        await twoMics(s, 4 * Q);
        await s.call('setDefiner', '@G');
        await s.call('deleteNode', '@K');
        await s.create('@N', 'clip', '@G');
        await graft(s, '@N', '@N');
        await s.advance(Q);
    });

    // A sole defining track's group: its trim moves up onto the group
    // (the hoist) and the graft lands in that frame — one undo step.
    journey('graft/sole-track-windowed', async s => {
        await s.create('@G', 'stack');
        await s.take('@C', 4 * Q, '@G');
        await s.call('setLoopPoints', '@C', Q, 3 * Q);
        await s.advance(900);
        await s.create('@N', 'clip', '@G');
        await graft(s, '@N', '@N');
        await s.advance(Q);
        await s.call('undo');
        await s.advance(700);
        await s.call('redo');
        await s.advance(700);
    });

    // …with the track re-timed against its group, its top stored: the
    // group anchors at the track's origin and takes its top.
    journey('graft/sole-track-retimed', async s => {
        await s.create('@G', 'stack');
        await s.take('@C', 2 * Q, '@G');
        await s.take('@K', 2 * Q);
        await s.call('setTiming', '@C', Q / 2, Q / 2);
        await s.call('deleteNode', '@K');
        await s.create('@N', 'clip', '@G');
        await graft(s, '@G', '@N');
        await s.advance(Q);
    });

    // …and a hand-off to the track follows its graft up to the group.
    journey('graft/sole-track-hand-off', async s => {
        await s.take('@K', Q);
        await s.create('@G', 'stack');
        await s.take('@C', 4 * Q, '@G');
        await s.call('setDefiner', '@C');
        await s.call('deleteNode', '@K');
        await s.call('setLoopPoints', '@C', Q, 3 * Q);
        await s.create('@N', 'clip', '@G');
        await graft(s, '@N', '@N');
        await s.advance(Q);
    });

    return journeys;
}
