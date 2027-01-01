/**
 * The effects panel (docs/session_view.md effects bar; docs/vst3.md): a
 * synthetic row under the lane. One card per built-in CHAIN SLOT
 * (EFFECT_SCHEMA; the last is Finish, docs/master_bus.md, whose card
 * shows its own published `meter`) — a power switch, a visualization
 * and one row of controls — one
 * chip per VST3 slot, a card for the built-in synth (docs/synth.md; its
 * panel is synth_drawer.js), and in the rail, beside the row's name, a
 * "+" whose picker adds either.
 *
 * The cards are built once; their values PATCH in place, and the DOM
 * keeps them in CHAIN order. Bridge edits are keyed by the published
 * slot uuid (`card.dataset.slot`, refreshed each patch). A dial is a
 * held control (context.js): while `_hot` the patch leaves it, and its
 * value label, alone.
 *
 * ONE SET OF CONTROLS: the dials, pills and switches here are the synth
 * drawer's own (synth_drawer.js buildDial / buildPills, the .synth-*
 * rules of session.css §15), so a card and the drawer read as one
 * instrument. An amount is a dial; one of a few named choices is a
 * stack of pills; an on / off is a lit switch.
 */

import { ctx } from './context.js';
import { el, setText, setTitle, MAX_INDENT_DEPTH }
    from './sv_util.js';
import { openPopover, closePopover, closePopoverOf } from './popover.js';
import { EFFECT_SCHEMA, compThresholdDb } from '../effect_schema.js';
import { SYNTH_NAME, ARP_DIVISIONS, ARP_PATTERNS } from '../synth_schema.js';
import {
    buildDial, paintDial, buildPills, light,
    drawerShows, openSynthDrawer, patchSteps, toggleSynthDrawer,
} from './synth_drawer.js';
import {
    measureCard, drawEqViz, drawCompViz, drawEchoViz, drawReverbViz, drawFinishViz,
    echoTaps, echoTimeIsSynced, reverbTailSeconds, holdSpectrum, finishReadout, finishSummary,
} from '../fx_viz.js';

/* Scrolling compressor envelope: samples kept (one per ~50ms poll —
 * about 4.5s of history at panel scale). */
const COMP_HISTORY_LEN = 90;
/* The gain-reduction readout shows above this much reduction (dB). */
const GR_SHOWN_DB = 0.05;
/* The tooltip of a chip whose plugin refused the stereo layout. */
const UNSUPPORTED_TITLE = 'This plugin would not run in stereo, so it is ' +
    'bypassed: the chain plays on without it';

/** Build the fx row once: rail label, one card per EFFECT_SCHEMA entry
 * (power, title, viz canvas, a control per param), the "+". */
export function buildFxRow(row, lane) {
    row.classList.add('lane-fx');
    row.dataset.depth = String(Math.min(lane.depth, MAX_INDENT_DEPTH));

    const rail = el('div', 'fx-rail');
    rail.appendChild(el('span', 'fx-rail-label mono', { textContent: 'EFFECTS' }));

    const body = el('div', 'fx-body');
    EFFECT_SCHEMA.forEach(fx => {
        const card = el('div', 'fx-card');
        card.dataset.fx = fx.type;

        const head = el('div', 'fx-card-head');
        const power = el('button', 'fx-power',
            { textContent: '⏻', title: 'Enable / disable' });
        power.addEventListener('click', () => {
            const cur = chainEntry(row._lane, card.dataset.slot);
            if (!cur) return;
            ctx.cb.onSetSlotEnabled(row._lane.ownerId, cur.slot, !cur.enabled,
                fx.type);
        });
        const title = el('span', 'fx-title', { textContent: fx.label });
        head.append(power, title);
        if (fx.type === 'compressor') {
            // Live gain-reduction readout beside the title
            head.appendChild(el('span', 'fx-gr mono'));
        }
        if (fx.type === 'finish') {
            // The output's loudness beside the title (docs/master_bus.md)
            head.appendChild(el('span', 'fx-lufs mono'));
            setTitle(title, 'Finish: levels, balances, glues and limits ' +
                'this mix to a loudness target — and on a group, trims ' +
                'peaks on the track that causes them');
        }
        card.appendChild(head);

        // The card's visualization (fx_viz.js): EQ spectrum+curve,
        // compressor envelope+threshold+GR, echo taps, reverb tail
        card.appendChild(el('canvas', 'fx-viz'));

        // The controls (card._controls, by param key), in one row: the
        // dials, and a stack of pills where a param is a named choice.
        // A switch goes up in the head.
        const send = (key, v) => {
            if (!card.dataset.slot) return;
            ctx.cb.onSetSlotParam(row._lane.ownerId, card.dataset.slot, key, v);
        };
        const knobs = el('div', 'fx-knobs');
        card._controls = {};
        fx.params.forEach(p => {
            if (p.kind === 'toggle') {
                const toggle = el('button', 'synth-toggle fx-param fx-toggle',
                    { textContent: p.label, title: p.hint });
                toggle.dataset.key = p.key;
                toggle.addEventListener('click', () =>
                    send(p.key, toggle.classList.contains('on') ? 0 : 1));
                head.appendChild(toggle);
                card._controls[p.key] = { toggle };
            } else if (p.kind === 'pills') {
                const group = buildPills('fx-param fx-choice', p.choices,
                    i => send(p.key, i), i => p.hints[i]);
                group.root.dataset.key = p.key;
                group.root.setAttribute('role', 'group');
                group.root.setAttribute('aria-label', p.label);
                knobs.appendChild(group.root);
                card._controls[p.key] = { pills: group.pills };
            } else {
                const dial = buildDial({ ...p, rest: p.start, send });
                dial.root.classList.add('fx-param');
                dial.value.classList.add('fx-param-value');
                dial.root.title = p.hint;
                dial.knob.setAttribute('aria-label', fx.label + ' ' + p.label);
                setText(dial.label, p.label);
                knobs.appendChild(dial.root);
                card._controls[p.key] = { dial };
            }
        });
        card.appendChild(knobs);
        body.appendChild(card);
    });

    const add = el('button', 'fx-add mono', {
        textContent: '＋',
        title: 'Add the synth or a VST3 plugin to this chain',
    });
    add.addEventListener('click', e => {
        e.stopPropagation();
        togglePluginPicker(row, add);
    });
    // Beside the row's name, not at the cards' end: the cards keep the
    // whole row, and the ＋ never wraps to a line of its own.
    rail.appendChild(add);

    row.append(rail, body);
    return row;
}

/** Open (or close) the plugin picker beside the "+" chip: the known
 * synth, on a track that takes one, and the known plugins
 * (getKnownPlugins), fetched on open; a pick adds one to the chain. */
async function togglePluginPicker(row, add) {
    if (closePopoverOf(add)) return;
    const menu = el('div', 'fx-picker');
    menu.appendChild(el('div', 'fx-picker-head mono', { textContent: 'ADD' }));
    if (row._lane.takesSynth) {
        const synth = el('button', 'fx-picker-item fx-picker-synth', {
            textContent: '🎹 ' + SYNTH_NAME,
            title: 'The built-in synth: electric pianos, basses, pads and an ' +
                'arpeggiator locked to Q',
        });
        synth.addEventListener('click', async () => {
            const { ownerId } = row._lane;
            closePopover();
            if (await ctx.cb.onAddSynth(ownerId)) openSynthDrawer(ownerId);
        });
        menu.appendChild(synth);
    }
    // Under its "+", in the rail: its left edge at the button's, and as
    // wide as its longest name wants, out over the cards.
    const rail = add.parentElement;
    menu.style.top = add.offsetTop + add.offsetHeight + 4 + 'px';
    menu.style.left = add.offsetLeft + 'px';
    openPopover({ menu, trigger: add, mount: rail });
    let plugins = [];
    try {
        plugins = ctx.cb.getKnownPlugins
            ? (await ctx.cb.getKnownPlugins()) || [] : [];
    } catch (err) { /* backend without plugin support: empty list */ }
    if (!menu.isConnected) return;  // closed while fetching
    if (!plugins.length) {
        menu.appendChild(el('div', 'fx-picker-empty',
            { textContent: 'No plugins known — scan from the 🔌 Plugins panel' }));
    }
    plugins.forEach(p => {
        const item = el('button', 'fx-picker-item', {
            textContent: (p.isInstrument ? '🎹 ' : '') + p.name,
            title: p.file,
        });
        item.addEventListener('click', () => {
            ctx.cb.onAddPlugin(row._lane.ownerId, p.uid, p.name);
            closePopover();
        });
        menu.appendChild(item);
    });
}

/** Build one VST3 chip — a card like the others: power, name and remove
 * in the head; where an effect draws, what the slot is and its
 * state/latency badge (patchVst3Chip); and the way into the plugin's own
 * window (the name opens it too). Its values patch in place like a
 * card's. */
function buildVst3Chip(row, body, entry) {
    const chip = el('div', 'fx-card fx-vst3');
    chip.dataset.fx = 'vst3';
    chip.dataset.slot = entry.slot;

    const head = el('div', 'fx-card-head');
    const power = el('button', 'fx-power', { textContent: '⏻', title: 'Enable / disable' });
    power.addEventListener('click', () => {
        const cur = chainEntry(row._lane, chip.dataset.slot);
        if (cur) ctx.cb.onSetSlotEnabled(row._lane.ownerId, cur.slot, !cur.enabled, cur.name);
    });
    const title = el('button', 'fx-title fx-vst3-name', {
        textContent: entry.name || 'plugin',
        title: 'Open the plugin editor',
    });
    const openEditor = () => {
        const cur = chainEntry(row._lane, chip.dataset.slot);
        if (cur && !cur.missing)
            ctx.cb.onOpenPluginEditor(row._lane.ownerId, cur.slot);
    };
    title.addEventListener('click', openEditor);
    const badge = el('span', 'fx-vst3-badge mono');
    const remove = el('button', 'fx-remove', { textContent: '✕', title: 'Remove plugin' });
    remove.addEventListener('click', () => {
        ctx.cb.onRemoveChainSlot(row._lane.ownerId, chip.dataset.slot,
            entry.name);
    });
    head.append(power, title, remove);
    const well = el('div', 'fx-well');
    well.append(el('span', 'fx-vst3-kind mono', { textContent: 'VST3 PLUGIN' }), badge);
    const foot = el('div', 'fx-knobs fx-vst3-foot');
    const edit = el('button', 'synth-tool fx-vst3-edit',
        { textContent: 'Edit', title: 'Open the plugin editor' });
    edit.addEventListener('click', openEditor);
    foot.appendChild(edit);
    chip.append(head, well, foot);
    body.appendChild(chip);
    return chip;
}

/** Build the synth's card: power, the sound's name (click = the drawer),
 * the arp switch and its step lights, remove. Its values patch in place
 * like a card's. */
function buildSynthCard(row, body, entry) {
    const card = el('div', 'fx-card fx-synth');
    card.dataset.fx = 'synth';
    card.dataset.slot = entry.slot;
    const cur = () => chainEntry(row._lane, card.dataset.slot);
    const owner = () => {
        const laneRow = ctx.laneEls.get(row._lane.ownerId);
        return laneRow && laneRow._lane;
    };
    const openDrawer = () => { if (owner()) toggleSynthDrawer(owner()); };

    const head = el('div', 'fx-card-head');
    const power = el('button', 'fx-power', { textContent: '⏻', title: 'Enable / disable' });
    power.addEventListener('click', () => {
        if (cur()) ctx.cb.onSetSlotEnabled(row._lane.ownerId, cur().slot, !cur().enabled, 'synth');
    });
    const title = el('button', 'fx-title fx-synth-name',
        { title: 'Open the synth\'s panel' });
    title.addEventListener('click', openDrawer);
    const remove = el('button', 'fx-remove', { textContent: '✕', title: 'Remove the synth' });
    remove.addEventListener('click', () =>
        ctx.cb.onRemoveChainSlot(row._lane.ownerId, card.dataset.slot, 'synth'));
    head.append(power, title, remove);

    // Where an effect draws, the synth shows its arp: what it plays and
    // the bar's steps going by.
    const well = el('div', 'fx-well');
    well.append(el('div', 'fx-synth-arp-says mono'), el('div', 'synth-steps'));
    const foot = el('div', 'fx-knobs fx-synth-foot');
    const arp = el('button', 'synth-toggle fx-synth-arp',
        { textContent: 'ARP', title: 'The arpeggiator, on or off' });
    arp.addEventListener('click', () => {
        if (cur()) ctx.cb.onSetSlotParam(row._lane.ownerId, cur().slot, 'arp_on',
            cur().arp_on >= 0.5 ? 0 : 1);
    });
    const expand = el('button', 'synth-tool fx-synth-expand',
        { textContent: 'Edit', title: 'Open the synth\'s panel' });
    expand.addEventListener('click', openDrawer);
    foot.append(arp, expand);
    card.append(head, well, foot);
    body.appendChild(card);
    return card;
}

function patchSynthCard(row, card, entry) {
    card.classList.toggle('off', !entry.enabled);
    card.querySelector('.fx-power').classList.toggle('on', !!entry.enabled);
    setText(card.querySelector('.fx-synth-name'), '🎹 ' + (entry.name || SYNTH_NAME));
    const arp = entry.arp_on >= 0.5;
    card.querySelector('.fx-synth-arp').classList.toggle('on', arp);
    card.querySelector('.fx-synth-arp').setAttribute('aria-pressed', String(arp));
    const steps = card.querySelector('.synth-steps');
    steps.classList.toggle('off', !arp);
    const says = card.querySelector('.fx-synth-arp-says');
    says.classList.toggle('off', !arp);
    setText(says, arp
        ? 'Q/' + (ARP_DIVISIONS[Math.round(entry.arp_div)] || '') + ' · ' +
            (ARP_PATTERNS[Math.round(entry.arp_pat)] || '')
        : 'arp off');
    patchSteps(steps, entry);
    card.querySelector('.fx-synth-expand').classList.toggle('on',
        drawerShows({ id: row._lane.ownerId, effects: row._lane.effects }));
}

/** The chain entry backing a card's slot uuid (null when absent). */
function chainEntry(lane, slotUuid) {
    const chain = lane && lane.effects && lane.effects.chain;
    return (chain && chain.find(s => s.slot === slotUuid)) || null;
}

/** The card or chip bound to chain slot `slot`. Compared, not selected: a
 * slot's id comes from the session file and may hold any character. */
const cardOfSlot = (body, slot) =>
    [...body.querySelectorAll('.fx-card')].find(c => c.dataset.slot === slot) || null;

/** Patch the fx row in place: the cards' order and slot bindings follow
 * the published CHAIN; then each card's power state, control values and
 * labels, and its visualization — redrawn every poll from the published
 * scope (spectrum / peak / GR) and the card's own parameters. */
export function patchFxRow(row, lane, vm) {
    row._lane = lane;
    const sampleRate = (vm && vm.sampleRate) || 0;
    // The loop's length, s, for the echo's synced taps (0: no loop yet).
    const loopSeconds = vm && vm.quantumSamples > 0 && sampleRate > 0
        ? vm.quantumSamples / sampleRate : 0;
    const effects = lane.effects;
    if (!effects || !Array.isArray(effects.chain)) return;
    const body = row.querySelector('.fx-body');
    if (body) reconcileCards(row, body, effects.chain);
    // Every canvas is measured before anything below writes: measuring
    // each one after the card before it had changed made the browser lay
    // the page out once per card, on every poll.
    row.querySelectorAll('.fx-viz').forEach(measureCard);
    const scope = effects.scope || null;
    effects.chain.forEach(entry => {
        if (entry.type === 'vst3') {
            const chip = body && cardOfSlot(body, entry.slot);
            if (chip) patchVst3Chip(chip, entry);
            return;
        }
        if (entry.type === 'synth') {
            const card = body && cardOfSlot(body, entry.slot);
            if (card) patchSynthCard(row, card, entry);
            return;
        }
        const fx = EFFECT_SCHEMA.find(f => f.type === entry.type);
        if (!fx) return;  // unknown slot type
        const card = row.querySelector(`.fx-card[data-fx="${fx.type}"]`);
        if (!card) return;
        card.dataset.slot = entry.slot;
        card.classList.toggle('off', !entry.enabled);
        card.querySelector('.fx-power').classList.toggle('on', !!entry.enabled);
        fx.params.forEach(p => {
            const { dial, pills, toggle } = card._controls[p.key];
            const v = entry[p.key];
            if (typeof v !== 'number') return;
            if (dial) {
                if (!dial.knob._hot) paintDial(dial, v);
            } else if (pills) {
                light(pills, Math.round(v));
            } else {
                toggle.classList.toggle('on', v >= 0.5);
                toggle.setAttribute('aria-pressed', String(v >= 0.5));
            }
        });
        if (fx.type === 'echo') {
            // Synced to a loop that exists: the free time is not what
            // plays, so its dial dims (it still turns, for when sync is
            // switched off).
            card._controls.time.dial.root.classList.toggle('inactive',
                echoTimeIsSynced(entry, loopSeconds));
        }
        drawCardViz(card, fx.type, entry, scope, sampleRate, loopSeconds);
    });
}

/** Keep the chips and cards in step with `chain`: a chip per VST3 slot and
 * a card for the synth (made for a new one, dropped with a stale one), and the DOM in chain
 * order. Nodes MOVE only when the order changed — re-appending every
 * poll would disturb a dial being dragged. Built-in cards bind to
 * their slot by type; chips are keyed by slot uuid from creation. */
function reconcileCards(row, body, chain) {
    const chainSlots = new Set(chain.map(e => e.slot));
    [...body.querySelectorAll('.fx-vst3, .fx-synth')].forEach(chip => {
        if (!chainSlots.has(chip.dataset.slot)) chip.remove();
    });
    chain.forEach(entry => {
        const build = { vst3: buildVst3Chip, synth: buildSynthCard }[entry.type];
        if (build && !cardOfSlot(body, entry.slot))
            build(row, body, entry);
    });
    const known = chain.filter(e =>
        e.type === 'vst3' || e.type === 'synth' || EFFECT_SCHEMA.some(f => f.type === e.type));
    const cardFor = entry =>
        cardOfSlot(body, entry.slot) ||
        body.querySelector(`.fx-card[data-fx="${entry.type}"]`);
    const want = known.map(e => e.slot).join();
    // A built-in's card is always built; one whose slot this chain lacks (a
    // session saved without it) has no place in the order.
    const have = [...body.querySelectorAll('.fx-card')]
        .map(c => c.dataset.slot).filter(slot => chainSlots.has(slot)).join();
    if (want === have) return;
    known.forEach(entry => {
        const card = cardFor(entry);
        if (card) body.appendChild(card);
    });
}

/** Patch one VST3 chip. Its badge names the reason a slot in the chain
 * does not sound (docs/vst3.md §6) — `missing`: the plugin is not
 * installed here, the slot a placeholder; `unsupported`: it loaded but
 * would not run in stereo, so the engine bypasses it — else the
 * plugin's latency. */
function patchVst3Chip(chip, entry) {
    chip.classList.toggle('off', !entry.enabled);
    chip.querySelector('.fx-power').classList.toggle('on', !!entry.enabled);
    setText(chip.querySelector('.fx-vst3-name'), entry.name || 'plugin');
    const unsupported = !entry.missing && !!entry.unsupported;
    const badge = chip.querySelector('.fx-vst3-badge');
    setText(badge,
        entry.missing ? 'missing'
            : unsupported ? 'no stereo'
            : entry.latency > 0 ? entry.latency + ' smp' : '');
    setTitle(badge, unsupported ? UNSUPPORTED_TITLE : '');
    chip.querySelector('.fx-vst3-edit').disabled = !!entry.missing;
    chip.classList.toggle('missing', !!entry.missing);
    chip.classList.toggle('unsupported', unsupported);
}

/** Redraw one built-in card's visualization (fx_viz.js). The canvas
 * carries what accumulates across polls: `_avgSpec`, the EQ's
 * slow-falling spectrum high-water mark, and `_hist`, the compressor's
 * scrolling pre-rack peak envelope. */
function drawCardViz(card, type, entry, scope, sampleRate, loopSeconds) {
    const viz = card.querySelector('.fx-viz');
    if (type === 'eq') {
        viz._avgSpec = holdSpectrum(viz._avgSpec, scope && scope.spectrum);
        drawEqViz(viz, scope && scope.spectrum,
            { low: entry.low, mid: entry.mid, high: entry.high,
              freq: entry.freq, lowcut: entry.lowcut },
            sampleRate || undefined, viz._avgSpec);
    } else if (type === 'compressor') {
        const hist = viz._hist || (viz._hist = []);
        hist.push(scope ? scope.peak || 0 : 0);
        if (hist.length > COMP_HISTORY_LEN) hist.shift();
        const gr = scope ? scope.gr || 0 : 0;
        drawCompViz(viz, hist, compThresholdDb(entry.amount), gr);
        setText(card.querySelector('.fx-gr'),
            gr > GR_SHOWN_DB ? '−' + gr.toFixed(1) + ' dB' : '');
    } else if (type === 'finish') {
        // The slot's own published readouts (`meter`): what Finish is
        // doing now. Off, it publishes rest.
        const meter = entry.enabled ? entry.meter || null : null;
        drawFinishViz(viz, meter, entry.target);
        setText(card.querySelector('.fx-lufs'), finishReadout(meter));
        setTitle(viz, meter ? finishSummary(meter, sampleRate) : '');
    } else if (type === 'echo') {
        drawEchoViz(viz, echoTaps(entry, loopSeconds), scope ? scope.peak : 0);
    } else if (type === 'reverb') {
        drawReverbViz(viz, reverbTailSeconds(entry), entry.mix,
            scope ? scope.peak : 0);
    }
}
