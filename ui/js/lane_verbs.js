/**
 * The lane verbs: what a lane's own controls ask the engine — delete,
 * rename, loop / one-shot, the take list and the comp, the song and its
 * step loop, input and monitoring, the rack — and undo / redo. Each is
 * ONE bridge call whose status line is read off the engine's answer
 * (shell_io.js `call`): what was done, or what was NOT done and, where
 * the shell can know it, why. A live take is the common reason: while
 * one is armed or capturing the engine refuses whatever changes what
 * sounds when. The reason is read from the graph as it is when the
 * refusal comes (shell_io.js takeLiveNow), not from the last poll.
 *
 * AN EDIT THAT WOULD CHANGE NOTHING IS NOT SENT. The engine answers
 * false for it — nothing was applied — and a "refused" line would be a
 * lie about a click that asked for what is already so. A verb that can
 * be asked for the state the lane has checks the last poll first.
 */

import { fmtMs } from './math_utils.js';
import { notePocketVerdict } from './pocket_notice.js';
import { lastState, lastNodesById, lastRootId, lastFrame, anyTakeLive }
    from './session_facts.js';

/** What a payload step and a published step both say. */
const stepFacts = s => [
    String(s.name || ''), Math.round(s.len), !!s.cue,
    Math.round(s.fadeIn || 0), Math.round(s.fadeOut || 0),
    (s.next || []).map(n => [n.to, n.w === undefined ? 1 : n.w]),
];

const hasSteps = song => !!song && Array.isArray(song.steps) && song.steps.length > 0;

/** Is the song `payload` asks for the song `published` already is? No
 * song on both sides counts: a clear with nothing to clear. */
export function sameSong(payload, published) {
    if (!hasSteps(payload) || !hasSteps(published)) {
        return hasSteps(payload) === hasSteps(published);
    }
    const facts = song => JSON.stringify([
        song.steps.map(stepFacts),
        (Number(song.seed) >>> 0) || 0,
        Object.entries(song.gates || {}).map(([id, bits]) =>
            [id, song.steps.map((_, i) => !!(bits && bits[i]))]),
    ]);
    return facts(payload) === facts(published);
}

const sameList = (a, b) => a.length === b.length && a.every((v, i) => v === b[i]);

/**
 * @param {object} deps
 * @param {object} deps.io  createShellIo's io
 * @param {() => void} deps.dropStaleEdits  drop the previews and
 *        verdicts an undo or redo makes stale (edit_verdict.js dropStale)
 */
export function createLaneVerbs({ io, dropStaleEdits }) {
    const { call, callEach, callNative, setLogLine, freshState, takeLiveNow } = io;
    const nodeOf = id => lastNodesById.get(id) || null;
    /** The record a song lives on: the root's is the state itself. */
    const holderOf = id => (id === lastRootId ? lastState : nodeOf(id));

    /** A failure line for a verb the live-take gate covers: `what` did
     * not happen because a take is live — else for `otherwise`. */
    const notDone = (what, otherwise = 'nothing changed') => async () =>
        `${what} — ${(await takeLiveNow()) ? 'a take is live' : otherwise}`;

    /** Undo / redo. Whatever the edit being replaced left in flight —
     * its preview, its queued verdict — goes with the keystroke. */
    function step(verb) {
        dropStaleEdits();
        const name = verb === 'undo' ? 'Undo' : 'Redo';
        const flag = verb === 'undo' ? 'canUndo' : 'canRedo';
        return call(verb, [], name, async () => {
            const state = await freshState();
            if (anyTakeLive()) return `${name} waits — a take is live`;
            if (state && state[flag] === false) return `Nothing to ${verb}`;
            return `${name} did not apply — nothing changed`;
        });
    }

    /** Undo is the safety net: no confirm on delete. */
    const onDelete = id =>
        call('deleteNode', [id], 'Deleted — ⌘Z to undo', notDone('Delete refused'));

    function onRename(id, name) {
        const node = nodeOf(id);
        if (node && node.name === name) return Promise.resolve(false);
        return call('renameNode', [id, name], `Renamed to "${name}"`,
            'Not renamed — nothing changed');
    }

    /** 'own' = loop, 'context' = one-shot. A node holding everything
     * recorded cannot rest: nothing would set the cycle it fires in. */
    function onSetPeriodSource(id, source) {
        const node = nodeOf(id);
        if (node && (node.periodSource || 'own') === source) {
            return Promise.resolve(false);
        }
        return call('setPeriodSource', [id, source], source === 'context'
            ? 'One-shot: sounds once per cycle (⌘Z to undo)'
            : 'Looping again (⌘Z to undo)',
            notDone(source === 'context' ? 'Still a loop' : 'Still a one-shot',
                source === 'context'
                    ? 'it holds all that is recorded, and something must set the cycle'
                    : 'nothing changed'));
    }

    /* Takes (docs/takes.md §3): undoable, refused mid-take. */

    function onSelectTake(id, index) {
        const node = nodeOf(id);
        if (node && node.activeTake === index) return Promise.resolve(false);
        return call('selectTake', [id, index],
            `Take ${index + 1} sounds (⌘Z to undo)`,
            notDone(`Take ${index + 1} not selected`));
    }

    function onDeleteTake(id, index) {
        return call('deleteTake', [id, index],
            `Take ${index + 1} removed (⌘Z to undo)`,
            notDone(`Take ${index + 1} not removed`,
                ((nodeOf(id) || {}).takes || 0) < 2
                    ? "a slot's last take stays (delete the track to remove it)"
                    : 'nothing changed'));
    }

    function onSetComp(id, cells) {
        const node = nodeOf(id);
        if (node && sameList(cells, node.comp || [])) return Promise.resolve(false);
        return call('setComp', [id, cells],
            cells.length ? 'Comp updated (⌘Z to undo)'
                         : 'Comp cleared — the active take throughout (⌘Z to undo)',
            notDone('Comp not changed', 'the engine refused it'));
    }

    /* The sequencer (docs/sequencer.md). A song on the ROOT carries the
     * frame's resting zero: the root anchors there, so authoring moves
     * nothing (docs/frame.md §4). */

    // The last song sent, and the published record it was sent over.
    let sentSong = { holder: null, payload: null };

    function onSetSequence(id, payload) {
        const holder = holderOf(id);
        // Until a poll replaces that record, the song is the one sent, not
        // the one published: a pad flipped and flipped back within a poll
        // asks for the published song again, and must be sent.
        const now = holder && sentSong.holder === holder
            ? sentSong.payload : holder && holder.sequence;
        if (holder && sameSong(payload, now)) {
            return Promise.resolve(false);
        }
        sentSong = { holder, payload };
        const branches = hasSteps(payload) && payload.steps.some(s => (s.next || []).length);
        return call('setSequence',
            payload && id === lastRootId && lastFrame
                ? [id, payload, lastFrame.rest] : [id, payload],
            payload ? 'sequence updated (⌘Z to undo)'
                    : 'sequence cleared (⌘Z to undo)',
            notDone('Song not changed', branches && id !== lastRootId
                ? 'a song that branches lives on the top level only'
                : 'the engine refused it'));
    }

    /** The bypass is a fact of the song: without one there is none. */
    function onToggleSequenceBypass(id) {
        const holder = holderOf(id);
        if (holder && !hasSteps(holder.sequence)) {
            setLogLine('No song to bypass — add a step first');
            return Promise.resolve(false);
        }
        return call('toggleSequence', [id], 'sequence toggled (⌘Z to undo)',
            notDone('Song bypass not toggled'));
    }

    /* SEQUENCER RECORD (docs/sequencer.md §17): the switch, a pad of the
     * live column, and hearing the song from its top. */

    function onSetSequenceRecord(id, on) {
        return call('setSequenceRecord',
            on && id === lastRootId && lastFrame ? [id, on, lastFrame.rest] : [id, on],
            on ? 'Record on — pads and takes write the song, from the next bar line'
               : 'Record off — the last step goes on until you play the song from its top',
            notDone(on ? 'Record not switched on' : 'Record stays on', on
                ? 'it writes a plain song: no arrows, no loop region over it, and no take running'
                : 'a take is running'));
    }

    function onPressPad(id, childId, on) {
        return call('pressPad', [id, childId, on],
            `${(nodeOf(childId) || {}).name || 'Track'} ${on ? 'in' : 'out'} on the next bar line`,
            notDone('Pad not pressed', 'the song is not being written, or it is full'));
    }

    function onPlaySequence(id) {
        return call('playSequence', [id], 'The song, from its top',
            notDone('Song not started', anyTakeLive() ? 'a take is running'
                : 'it is bypassed, or a loop region is on over it'));
    }

    // The stack whose step is looping (Escape's target), as the engine
    // last confirmed it.
    let auditionOwner = null;

    /** The step audition: loop one step (−1 releases). Not undoable. */
    async function onAuditionStep(id, stepIndex) {
        const looping = stepIndex >= 0;
        const applied = await call('auditionStep', [id, stepIndex], looping
            ? 'looping step ' + (stepIndex + 1) + ' — R records into it · Esc stops'
            : 'loop released — the song resumes whole',
            notDone(looping ? `Step ${stepIndex + 1} is not looping`
                            : 'The step keeps looping',
                looping ? 'the song never reaches it (or is bypassed)'
                        : 'nothing changed'));
        if (applied) auditionOwner = looping ? id : null;
        return applied;
    }

    function onEscapeAudition() {
        if (auditionOwner == null) return Promise.resolve(false);
        return onAuditionStep(auditionOwner, -1);
    }

    /* Input and monitoring: wiring stays live under a take. */

    function onSetInput(id, channelIndex) {
        const node = nodeOf(id);
        if (node && node.inputChannel === channelIndex) return Promise.resolve(false);
        return call('setNodeInput', [id, channelIndex],
            `Input set to channel ${channelIndex + 1}`,
            'Input not changed — only a track has one');
    }

    /** The right input of a stereo pair; −1 is mono. */
    function onSetInputRight(id, channelIndex) {
        const node = nodeOf(id);
        if (node && node.inputChannelR === channelIndex) return Promise.resolve(false);
        return call('setNodeInputRight', [id, channelIndex], channelIndex >= 0
            ? `Stereo pair: right = channel ${channelIndex + 1}`
            : 'Track set to mono',
            'Input not changed — only a track has one');
    }

    const onMonitor = (id, on) =>
        call('setMonitor', [id, on], on
            ? 'Monitoring input through the track'
            : 'Input monitoring off',
            'Monitoring not changed — only a track has an input');

    /* The rack (docs/vst3.md). A plugin add answers once the plugin has
     * loaded and its slot is in the chain — or could not be. */

    const onSetSlotEnabled = (id, slotUuid, enabled, label) =>
        call('setSlotEnabled', [id, slotUuid, enabled],
            `${label || 'fx'} ${enabled ? 'on' : 'off'}`,
            `${label || 'fx'} not switched — it is no longer in the rack`);

    const onAddPlugin = (id, pluginUid, name) =>
        call('addPluginToChain', [id, pluginUid, -1], `${name} added (⌘Z to undo)`,
            `${name} not added — it could not be loaded (rescan in Plugins)`);

    const onAddSynth = id =>
        call('addSynthToChain', [id], 'Synth added — play it from the keys (⌘Z to undo)',
            'Synth not added — it needs an empty track or a MIDI take, ' +
            'with no other instrument');

    /** A recipe verb of the synth (docs/synth.md §9.3). They are knobs
     * the panel shows the outcome of, so only the notable ones speak. */
    const SYNTH_LINES = {
        mutateSynth: ['Mutated — ↶ in the synth goes back', 'Synth not changed'],
    };
    const onSynth = (name, id, slotUuid, ...args) => {
        const lines = SYNTH_LINES[name];
        return lines ? call(name, [id, slotUuid, ...args], ...lines)
            : callNative(name, id, slotUuid, ...args);
    };

    const onRemoveChainSlot = (id, slotUuid, name) =>
        call('removeChainSlot', [id, slotUuid],
            `${name || 'plugin'} removed (⌘Z to undo)`,
            `${name || 'plugin'} not removed — nothing changed`);

    const onOpenPluginEditor = (id, slotUuid) =>
        call('openPluginEditor', [id, slotUuid], undefined,
            'No editor to open — the plugin is missing');

    /** A window's bypass chip: silent when it flips (the chip shows
     * it), a line when a take holds it. */
    const onToggleWindow = id =>
        call('toggleLoopWindow', [id], undefined, async () =>
            ((await takeLiveNow()) ? 'Loop window not toggled — a take is live' : ''));

    /* MIC ALIGNMENT (docs/mic_align.md §4). alignMics answers a REPORT,
     * not a bool: the line is read off it — who the reference is, what
     * each mic was pulled by, what was left alone — and a refusal's
     * reason off the graph. */

    const micName = id => {
        const n = nodeOf(id);
        return n ? (n.name || id) : id;
    };
    const kitMics = group => (group.nodes || []).filter(c =>
        c.type === 'clip' && c.contentKind !== 'midi' && (c.duration || 0) > 0);

    async function onAlignMics(groupId, referenceId = '') {
        if (await takeLiveNow()) {
            setLogLine('Not aligned — a take is live');
            return false;
        }
        const report = await callNative('alignMics', groupId, referenceId || '');
        if (report === null) {
            setLogLine('The engine did not answer — nothing changed');
            return null;
        }
        if (!report || !Array.isArray(report.members)) {
            const group = nodeOf(groupId);
            const mics = group ? kitMics(group) : [];
            const oneTake = mics.length > 1 && mics.every(m =>
                (m.origin || 0) === (mics[0].origin || 0) && m.duration === mics[0].duration);
            setLogLine('Not aligned — ' + (mics.length < 2
                ? 'this group needs two or more tracks with takes'
                : !oneTake ? 'its tracks are not one take (one start, one length)'
                : 'the engine refused it'));
            return false;
        }
        const pulled = report.members.filter(m => !m.skipped && m.uuid !== report.reference);
        const skipped = report.members.filter(m => m.skipped);
        const rate = (nodeOf(report.reference) || {}).sampleRate || 48000;
        const figure = m => `${micName(m.uuid)} ${fmtMs(m.alignSamples * 1000 / rate)}` +
            (m.polarity ? ' Ø' : '');
        if (report.applied) {
            setLogLine(`Aligned ${pulled.length} mic${pulled.length === 1 ? '' : 's'} to ` +
                `${micName(report.reference)}` +
                (pulled.length ? ' — ' + pulled.map(figure).join(' · ') : '') +
                (skipped.length ? ` · left alone: ${skipped.map(m => micName(m.uuid)).join(', ')}` : '') +
                ' (⌘Z to undo)');
        } else if (pulled.length === 0 && skipped.length) {
            setLogLine('Nothing aligned — no clear alignment: ' +
                skipped.map(m => micName(m.uuid)).join(', ') +
                ' (choose another reference, or pull a mic by hand)');
        } else {
            setLogLine('Already aligned — the kit stands as measured');
        }
        return report;
    }

    function onSetAlign(id, samples, polarity) {
        const node = nodeOf(id);
        if (node && Math.round(node.align || 0) === samples && !!node.polarity === !!polarity) {
            return Promise.resolve(false);
        }
        const rate = (node && node.sampleRate) || 48000;
        const flipped = node ? !!node.polarity !== !!polarity : false;
        return call('setAlign', [id, samples, !!polarity],
            flipped
                ? (polarity ? `${micName(id)}: polarity flipped (⌘Z to undo)`
                            : `${micName(id)}: polarity restored (⌘Z to undo)`)
                : `${micName(id)}: ${samples === 0 ? 'as recorded' : fmtMs(samples * 1000 / rate)} (⌘Z to undo)`,
            notDone(`${micName(id)} not changed`,
                Math.abs(samples) > 0.1 * rate ? 'an alignment stays within 100 ms'
                                                : 'the engine refused it'));
    }

    function onToggleAlign(groupId) {
        const group = nodeOf(groupId);
        const bypassed = !!(group && group.alignBypass);
        return call('toggleAlign', [groupId],
            bypassed ? 'Hearing the kit aligned again (⌘Z to undo)'
                     : 'Hearing the kit as recorded — the alignment is kept (⌘Z to undo)',
            notDone('Alignment bypass not toggled', 'no mic of this group is aligned'));
    }

    function onResetAlign(groupId, micIds) {
        if (!micIds || micIds.length === 0) return Promise.resolve(false);
        return callEach(micIds.map(id => ['setAlign', id, 0, false]),
            `Alignment reset — ${micIds.length} mic${micIds.length === 1 ? '' : 's'} as recorded (⌘Z per mic)`,
            'Alignment not fully reset — the engine refused a mic');
    }

    /* POCKET (docs/pocket.md §5). The fact is one undoable edit; a pick
     * is one region edit, and its line is the engine's verdict, read off
     * the node once the answer is in. */

    function onSetPocket(id, on, length) {
        const node = nodeOf(id);
        const was = (node && node.pocket) || {};
        const len = Math.max(0, Math.round(Number(length) || 0));
        if (!!was.auto === !!on && (was.length || 0) === len) return Promise.resolve(false);
        const what = len > 0 ? `${len}Q` : 'a 15–20 s loop';
        return call('setPocket', [id, !!on, len],
            on ? `Pocket on — a long take here will loop its best ${what} (⌘Z to undo)`
               : 'Pocket off — takes here stay as played (⌘Z to undo)',
            'Pocket not changed — the engine refused it');
    }

    async function onPocketPick(id, length = 0) {
        if (await takeLiveNow()) {
            setLogLine('Nothing picked — a take is live');
            return false;
        }
        const applied = await callNative('pocketPick', id, 0, Math.max(0, Math.round(Number(length) || 0)));
        if (applied === null) {
            setLogLine('The engine did not answer — nothing changed');
            return null;
        }
        const state = await freshState();
        const node = state ? nodeOf(id) : null;
        const verdict = (node && node.pocket && node.pocket.verdict) || '';
        notePocketVerdict(id, verdict);
        if (applied) setLogLine((verdict || 'Pocket: picked') + ' (⌘Z to undo)');
        else setLogLine(verdict && /left as played/.test(verdict)
            ? verdict
            : 'Nothing picked — the loop already is Pocket’s pick');
        return applied;
    }

    return {
        step, onDelete, onRename, onSetPeriodSource,
        onSelectTake, onDeleteTake, onSetComp,
        onSetSequence, onToggleSequenceBypass, onAuditionStep, onEscapeAudition,
        onSetSequenceRecord, onPressPad, onPlaySequence,
        onSetInput, onSetInputRight, onMonitor,
        onSetSlotEnabled, onAddPlugin, onAddSynth, onSynth, onRemoveChainSlot, onOpenPluginEditor,
        onToggleWindow,
        onAlignMics, onSetAlign, onToggleAlign, onResetAlign,
        onSetPocket, onPocketPick,
    };
}
