/**
 * THE SYNTH DRAWER (docs/synth.md §9.4): the built-in synth's panel, in
 * the edit bar (region_dock.js) in place of the selected track's loop
 * region. Opened from the synth's card in the effects row; while it is
 * open it follows the selection — a selected track with a synth shows
 * its synth, any other its loop region, as before.
 *
 * One panel, built once and bound to the shown track each patch: the
 * sounds (or a recipe's variations), the eight sound dials, the
 * arpeggiator's console, and the recipe as text. A dial is a held
 * control (context.js): while held the patch leaves it alone.
 */

import { ctx } from './context.js';
import { el, setText, setTitle, holdControl } from './sv_util.js';
import { activeSelectedId, selectOnly } from './selection.js';
import { requestRender } from './render_request.js';
import {
    MATERIALS, MACRO_COUNT, macroKey, ARP_DIVISIONS, ARP_PATTERNS,
    arpRhythm, synthParam,
} from '../synth_schema.js';

/* A dial's whole range is this much vertical travel; ⇧ is finer. */
const DIAL_TRAVEL_PX = 140;
const FINE = 0.2;
/* One arrow key's worth of a dial that has no step of its own. */
const KEY_STEP = 0.02;
/* The dials beside the arp's buttons. */
const ARP_DIALS = ['arp_gate', 'arp_density', 'arp_swing', 'arp_rotate',
                   'arp_octaves', 'arp_mutate', 'arp_loop'];
const MACRO_HINTS = [
    'Dark and muffled to open and airy',
    'A slow bloom, to playable keys, to a tight pluck',
    'Damped and short to long and lush',
    'Light and cut to a chest full of sub',
    'Clean to driven tape and tube',
    'Steady to a worn, breathing instrument',
    'The sound\'s own character',
    'Still to moving with the loop',
];

/* Drawer mode, and the one panel: { root, …parts, lane, entry }. */
let open = false;
let panel = null;

/** The synth in a lane's chain, or null. */
export const synthOf = lane =>
    ((lane && lane.effects && lane.effects.chain) || [])
        .find(s => s.type === 'synth') || null;

/** Is `lane` the one whose synth the drawer shows now? */
export const drawerShows = lane =>
    open && activeSelectedId() === lane.id && !!synthOf(lane);

/** Open the drawer on a lane (which it selects), or close it when it
 * shows that lane already. */
export function toggleSynthDrawer(lane) {
    if (drawerShows(lane)) {
        closeSynthDrawer();
        return;
    }
    openSynthDrawer(lane.id);
}

/** Open on lane `id`: its synth shows from the patch that has one. */
export function openSynthDrawer(id) {
    open = true;
    if (activeSelectedId() !== id) selectOnly(id);
    requestRender();
}

export function closeSynthDrawer() {
    open = false;
    requestRender();
}

/* ---------- the bridge, for the bound track ---------- */
const bound = () => panel && panel.lane && panel.entry;
const send = (key, v) => {
    if (bound()) ctx.cb.onSetSlotParam(panel.lane.id, panel.entry.slot, key, v);
};
const verb = (name, ...args) =>
    (bound() ? ctx.cb.onSynth(name, panel.lane.id, panel.entry.slot, ...args) : null);

/* ---------- the parts ---------- */

/** A rotary dial over `spec` { key, min, max, step, fmt, rest }: drag up
 * for more, ⇧ for finer, ↑ / ↓ with it focused, double-click for where
 * the sound rests. `spec` is read live: a macro's label and rest change
 * with the recipe. It sends to the drawer's synth, or through
 * `spec.send(key, v)`: the effects' cards (fx_row.js) are built from the
 * same dial, so the rack and the drawer are one set of controls. */
export function buildDial(spec) {
    const root = el('div', 'synth-dial');
    root.dataset.key = spec.key;
    const knob = el('div', 'synth-knob');
    knob.tabIndex = 0;
    knob.setAttribute('role', 'slider');
    knob.setAttribute('aria-valuemin', String(spec.min));
    knob.setAttribute('aria-valuemax', String(spec.max));
    knob.appendChild(el('div', 'synth-knob-tick'));
    const label = el('div', 'synth-dial-label mono');
    const value = el('div', 'synth-dial-value mono');
    root.append(knob, label, value);

    const dial = { root, knob, label, value, spec, now: null };
    const snap = v => {
        const held = Math.max(spec.min, Math.min(spec.max, v));
        return spec.step >= 0.5 ? Math.round(held / spec.step) * spec.step : held;
    };
    // (A fine step lands on its step too, with no float dust on it:
    // 0.41, not 0.41000000000000003.)
    const tidy = v => (spec.step > 0 && spec.step < 0.5
        ? Number((Math.round(v / spec.step) * spec.step).toFixed(6)) : v);
    const turnTo = v => {
        const next = tidy(snap(v));
        if (next === dial.now) return;
        paintDial(dial, next);
        (spec.send || send)(spec.key, next);
    };
    let from = 0, at = 0;
    holdControl(knob, {
        onStart: ev => {
            ev.preventDefault();
            knob.focus();
            from = dial.now;
            at = ev.clientY;
        },
        onMove: ev => {
            const turn = (at - ev.clientY) / DIAL_TRAVEL_PX * (ev.shiftKey ? FINE : 1);
            // Unsnapped, so a stepped dial does not lose the travel
            // between two steps.
            from = Math.max(spec.min, Math.min(spec.max, from + turn * (spec.max - spec.min)));
            at = ev.clientY;
            turnTo(from);
        },
    });
    knob.addEventListener('dblclick', () => turnTo(spec.rest));
    knob.addEventListener('keydown', ev => {
        // A slider's keys, all of them, and none left for the page: ← / →
        // on the page nudge the selected track's loop region (keys.js).
        const dir = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1 }[ev.key] || 0;
        const end = { Home: spec.min, End: spec.max }[ev.key];
        if (!dir && end === undefined) return;
        ev.preventDefault();
        ev.stopPropagation();
        turnTo(end !== undefined ? end : dial.now + dir * (spec.step || KEY_STEP));
    });
    return dial;
}

export function paintDial(dial, v) {
    if (typeof v !== 'number' || dial.now === v) return;
    dial.now = v;
    const { min, max, fmt } = dial.spec;
    dial.knob.style.setProperty('--turn', ((v - min) / (max - min)).toFixed(4));
    dial.knob.setAttribute('aria-valuenow', String(v));
    dial.knob.setAttribute('aria-valuetext', fmt(v));
    setText(dial.value, fmt(v));
}

const percent = v => String(Math.round(v * 100));

/** One row of buttons of which one is lit. `onPick(i)`. */
export function buildPills(className, labels, onPick, title = () => '') {
    const root = el('div', 'synth-pills ' + className);
    const pills = labels.map((text, i) => {
        const pill = el('button', 'synth-pill', { textContent: text, title: title(i) });
        pill.addEventListener('click', () => onPick(i));
        root.appendChild(pill);
        return pill;
    });
    return { root, pills };
}
export const light = (pills, at) =>
    pills.forEach((p, i) => {
        p.classList.toggle('on', i === at);
        p.setAttribute('aria-pressed', String(i === at));
    });

const button = (className, textContent, title, onClick) => {
    const b = el('button', className, { textContent, title });
    b.addEventListener('click', onClick);
    return b;
};

/** The switch of a 0 / 1 parameter. */
const toggleOf = (key, text, title) =>
    button('synth-toggle', text, title,
        () => send(key, panel.entry[key] >= 0.5 ? 0 : 1));

function buildPanel() {
    const root = el('div', 'synth-drawer');
    // A press in the drawer must never fall through to the page.
    root.addEventListener('pointerdown', e => e.stopPropagation());

    // ----- the header: whose synth, its sounds, the way between them
    const head = el('div', 'synth-head');
    const who = el('div', 'synth-who');
    const track = el('span', 'synth-track');
    const name = el('span', 'synth-name');
    who.append(track, name);
    const materials = buildPills('synth-materials', MATERIALS,
        i => verb('loadSynthMaterial', i), i => `Load ${MATERIALS[i]}`);
    const variations = el('div', 'synth-pills synth-variations');
    const tools = el('div', 'synth-tools');
    const more = button('synth-tool synth-sounds', 'Sounds',
        'Show the built-in sounds, or this recipe\'s variations', () => {
            panel.showSounds = !panel.showSounds;
            requestRender();
        });
    const back = button('synth-tool synth-back', '↶',
        'Back to the sound before (the last 16 are kept)', () => verb('stepSynthHistory', -1));
    const forward = button('synth-tool synth-forward', '↷',
        'Forward again', () => verb('stepSynthHistory', 1));
    const mutate = button('synth-tool synth-mutate', '🎲 Mutate',
        'A close relative of this sound: its pitch, your knobs and its loudness stay',
        () => verb('mutateSynth'));
    const recipe = button('synth-tool synth-recipe-btn', '{ } Recipe',
        'This sound as text: copy it, edit it, or paste one in', () => toggleRecipe());
    const close = button('synth-tool synth-close', '✕',
        'Close: the track\'s loop region shows here again', closeSynthDrawer);
    tools.append(more, mutate, back, forward, recipe, close);
    head.append(who, materials.root, variations, tools);

    // ----- the sound: eight dials, and the level
    const body = el('div', 'synth-body');
    const sound = el('div', 'synth-sound');
    const macros = Array.from({ length: MACRO_COUNT }, (_, i) =>
        buildDial({ key: macroKey(i), min: 0, max: 1, fmt: percent, rest: 0.5 }));
    macros.forEach((d, i) => { d.root.title = MACRO_HINTS[i]; sound.appendChild(d.root); });
    const rowDial = key => {
        const p = synthParam(key);
        const d = buildDial({ ...p, rest: p.start });
        setText(d.label, p.label);
        d.knob.setAttribute('aria-label', p.label);
        d.root.title = p.hint;
        return d;
    };
    const level = rowDial('level');
    level.root.classList.add('synth-level');

    // ----- the arp console
    const arp = el('div', 'synth-arp');
    const on = toggleOf('arp_on', 'ARP', 'The arpeggiator: it plays the notes you hold, one step at a time');
    const latch = toggleOf('arp_latch', 'LATCH', 'Keep playing the chord after the keys go up');
    const seed = button('synth-tool synth-seed', '⟳ Re-seed',
        'Turing and stray: another phrase', () => {
            const max = synthParam('arp_seed').max;
            send('arp_seed', Math.floor(Math.random() * max) + 1);
        });
    const patterns = buildPills('synth-patterns', ARP_PATTERNS,
        i => send('arp_pat', i), i => ({
            Up: 'Low to high', Down: 'High to low', UpDown: 'Up and back down',
            Played: 'In the order you played them', Chord: 'All of them, every step',
            Turing: 'A phrase of its own from your notes, that comes round again',
        }[ARP_PATTERNS[i]]));
    const divisions = buildPills('synth-divisions',
        ARP_DIVISIONS.map(n => 'Q/' + n), i => send('arp_div', i),
        i => `${ARP_DIVISIONS[i]} steps to the bar`);
    const steps = el('div', 'synth-steps');
    const arpDials = ARP_DIALS.map(rowDial);
    const dials = el('div', 'synth-arp-dials');
    dials.append(...arpDials.map(d => d.root));
    const row = (...parts) => {
        const r = el('div', 'synth-arp-row');
        r.append(...parts);
        return r;
    };
    arp.append(row(on, latch, patterns.root, seed), row(divisions.root), steps, dials);
    body.append(sound, level.root, arp);

    // ----- the recipe as text
    const text = el('div', 'synth-recipe');
    const area = el('textarea', 'synth-recipe-text mono', { spellcheck: false });
    const side = el('div', 'synth-recipe-side');
    const note = el('div', 'synth-recipe-note');
    side.append(
        button('synth-tool synth-recipe-load', 'Load this',
            'Compile the text and put it on', loadRecipe),
        button('synth-tool synth-recipe-copy', 'Copy', 'Copy the text', copyRecipe),
        button('synth-tool synth-recipe-reread', 'Re-read',
            'Drop your changes: the text of the sound that is on', () => readRecipe()),
        note);
    text.append(area, side);

    root.append(head, body, text);
    return { root, track, name, materials, variations, more, back, forward,
             recipe, macros, level, on, latch, seed, patterns, divisions, steps,
             arpDials, arp, area, note, showSounds: false, lane: null, entry: null };
}

/* ---------- the recipe text ---------- */

function toggleRecipe(show = !panel.root.classList.contains('text')) {
    panel.root.classList.toggle('text', show);
    panel.recipe.classList.toggle('on', show);
    if (show) readRecipe();
}

function noteRecipe(text, bad = false) {
    setText(panel.note, text);
    panel.note.classList.toggle('bad', bad);
}

async function readRecipe() {
    const slot = panel.entry.slot;
    const recipe = await verb('getSynthRecipe');
    if (!panel.entry || panel.entry.slot !== slot) return;
    panel.area.value = recipe ? JSON.stringify(recipe, null, 2) : '';
    noteRecipe('Numbers are held to their ranges, and a sound without a ' +
        'trim_db is levelled for you.');
}

async function loadRecipe() {
    const slot = panel.entry.slot;
    const answer = await verb('setSynthRecipe', panel.area.value);
    // (The drawer may have moved to another track meanwhile.)
    if (!answer || !panel.entry || panel.entry.slot !== slot) return;
    if (!answer.ok) {
        noteRecipe('Not loaded: ' + answer.error, true);
        return;
    }
    const n = answer.warnings.length;
    noteRecipe(n ? `Loaded, with ${n} note${n === 1 ? '' : 's'}:\n` + answer.warnings.join('\n')
        : 'Loaded.');
}

async function copyRecipe() {
    try {
        await navigator.clipboard.writeText(panel.area.value);
        noteRecipe('Copied.');
    } catch (_) {
        panel.area.select();
        noteRecipe('Selected: copy it with the keyboard.');
    }
}

/* ---------- the patch ---------- */

/** The step lights: one per step of the bar, the ones the rhythm plays
 * brighter, the one going by lit. Shared with the card (fx_row.js). */
export function patchSteps(root, entry) {
    const steps = ARP_DIVISIONS[Math.round(entry.arp_div)] || 0;
    const key = [steps, entry.arp_density, entry.arp_rotate].join();
    if (root._key !== key) {
        root._key = key;
        const plays = arpRhythm(steps, entry.arp_density, Math.round(entry.arp_rotate));
        root.replaceChildren(...plays.map(p => el('i', p ? 'plays' : '')));
        root._lit = -1;
    }
    const at = entry.enabled && entry.arp_on >= 0.5 && entry.synth ? entry.synth.step : -1;
    if (root._lit === at) return;
    if (root.children[root._lit]) root.children[root._lit].classList.remove('now');
    if (root.children[at]) root.children[at].classList.add('now');
    root._lit = at;
}

function patchVariations(entry) {
    const names = entry.synth.variations;
    const has = names.length > 0;
    if (!has) panel.showSounds = false;
    panel.root.classList.toggle('has-variations', has && !panel.showSounds);
    panel.more.style.display = has ? '' : 'none';
    setText(panel.more, panel.showSounds ? 'Variations' : 'Sounds');
    const key = JSON.stringify(names);
    if (panel.variations._key !== key) {
        panel.variations._key = key;
        panel.variations.replaceChildren(...['Original', ...names].map((text, i) =>
            button('synth-pill', text, i ? 'This recipe\'s variation' : 'The recipe itself',
                () => verb('selectSynthVariation', i - 1))));
    }
    light([...panel.variations.children], entry.variation + 1);
}

/** Per patch, before the region panels: show the selected track's synth
 * in the bar when the drawer is open and there is one. */
export function patchSynthDrawer(vm) {
    const dock = ctx.els && ctx.els.regionDock;
    if (!dock) return;
    // The last synth is gone: so is the drawer.
    if (open && !vm.lanes.some(l => synthOf(l)) && panel && panel.lane) open = false;
    const lane = open ? vm.lanes.find(l => l.kind !== 'fx' && drawerShows(l)) : null;
    // The bar keeps the drawer's height while drawer mode is on, so that
    // a selection still never resizes the session.
    dock.classList.toggle('synth-open', open);
    if (!lane) {
        if (panel) {
            panel.root.style.display = 'none';
            if (!open) panel.lane = panel.entry = null;
        }
        return;
    }
    if (!panel) {
        panel = buildPanel();
        dock.appendChild(panel.root);
    }
    const entry = synthOf(lane);
    const other = !panel.entry || panel.entry.slot !== entry.slot;
    panel.lane = lane;
    panel.entry = entry;
    if (other) toggleRecipe(false);
    if (panel.root.style.display !== '') panel.root.style.display = '';
    panel.root.classList.toggle('off', !entry.enabled);

    const facts = entry.synth;
    setText(panel.track, lane.name || '');
    // A mutation of a built-in sound is no longer it: no lit pill, and
    // the name says so.
    setText(panel.name, (entry.name || '') + (facts.mutated ? ' · mutated' : ''));
    const material = facts.mutated ? -1 : MATERIALS.indexOf(entry.name);
    light(panel.materials.pills, material);
    panel.root.classList.toggle('built-in', material >= 0);
    patchVariations(entry);
    panel.back.disabled = !facts.back;
    panel.forward.disabled = !facts.forward;

    panel.macros.forEach((dial, i) => {
        setText(dial.label, facts.labels[i] || '');
        // (Named by its label, whatever the recipe calls it.)
        if (dial.knob.getAttribute('aria-label') !== dial.label.textContent)
            dial.knob.setAttribute('aria-label', dial.label.textContent);
        dial.spec.rest = facts.defaults[i];
        if (!dial.knob._hot) paintDial(dial, entry[dial.spec.key]);
    });
    [panel.level, ...panel.arpDials].forEach(dial => {
        if (!dial.knob._hot) paintDial(dial, entry[dial.spec.key]);
    });
    panel.arp.classList.toggle('off', !(entry.arp_on >= 0.5));
    panel.on.classList.toggle('on', entry.arp_on >= 0.5);
    panel.on.setAttribute('aria-pressed', String(entry.arp_on >= 0.5));
    panel.latch.classList.toggle('on', entry.arp_latch >= 0.5);
    panel.latch.setAttribute('aria-pressed', String(entry.arp_latch >= 0.5));
    light(panel.patterns.pills, Math.round(entry.arp_pat));
    light(panel.divisions.pills, Math.round(entry.arp_div));
    setTitle(panel.steps, 'The bar\'s steps: bright ones play');
    patchSteps(panel.steps, entry);
}
