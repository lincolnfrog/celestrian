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
 *
 * LEARN (docs/synth.md §7): while it is on, a click on anything marked
 * `data-control` binds it instead of using it: the next knob, fader or
 * pad moved on the keyboard is its own from then on. Each shows what it
 * is bound to; a second click unbinds.
 */

import { ctx } from './context.js';
import { el, setText, setTitle, holdControl } from './sv_util.js';
import { activeSelectedId, selectOnly } from './selection.js';
import { requestRender } from './render_request.js';
import { registerKey, SCOPE, ANY_MODIFIERS } from '../keys.js';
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

/* ---------- the keyboard's controls ---------- */
const learnable = (node, target) => { node.dataset.control = target; return node; };

const isLearning = () => !!panel && panel.root.classList.contains('learning');

function setLearning(on) {
    if (!panel || isLearning() === on) return;
    if (on) toggleRecipe(false);  // it covers the dials
    panel.root.classList.toggle('learning', on);
    panel.learn.classList.toggle('on', on);
    ctx.cb.onSynthControls('setSynthLearn', '');
    requestRender();
}

/** A click on a learnable part, in learn mode. */
function learnFrom(target) {
    const { learning } = panel.controls;
    if (learning === target) {
        ctx.cb.onSynthControls('clearSynthControl', target);
        ctx.cb.onSynthControls('setSynthLearn', '');
    } else {
        ctx.cb.onSynthControls('setSynthLearn', target);
    }
}

function wireLearning(root) {
    const take = act => ev => {
        const part = isLearning() && ev.target.closest('[data-control]');
        if (!part) return;
        ev.preventDefault();
        ev.stopPropagation();
        if (act) learnFrom(part.dataset.control);
    };
    root.addEventListener('pointerdown', take(false), true);
    root.addEventListener('dblclick', take(false), true);
    root.addEventListener('click', take(true), true);
    // From the keyboard: a knob is no button, so ↵ and space are its
    // click; and its arrows do not turn it here.
    root.addEventListener('keydown', ev => {
        const part = isLearning() && ev.target.closest('.synth-dial[data-control]');
        if (!part || !['Enter', ' ', 'ArrowUp', 'ArrowDown'].includes(ev.key)) return;
        ev.preventDefault();
        ev.stopPropagation();
        if (!ev.repeat && !ev.key.startsWith('Arrow')) learnFrom(part.dataset.control);
    }, true);
    registerKey({
        key: 'Escape', scope: SCOPE.PANEL, ignore: ANY_MODIFIERS,
        when: isLearning, handler: () => setLearning(false),
    });
}

/** What each part is bound to, the one that waits for a control, and the
 * ghost ticks of knobs that do not hold their dials. */
function patchControls(controls, hasKeys) {
    panel.controls = controls;
    const { learning, bindings, waiting } = controls;
    panel.root.querySelectorAll('[data-control]').forEach(part => {
        const target = part.dataset.control;
        const bound = isLearning() ? bindings[target] || '—' : '';
        if (part.dataset.bound !== bound) part.dataset.bound = bound;
        part.classList.toggle('learn-now', isLearning() && learning === target);
    });
    [...panel.macros, panel.level, ...panel.arpDials].forEach(({ spec, ghost }) => {
        // (Against the synth the keys are on, which may be another.)
        const at = hasKeys ? waiting[spec.key] : undefined;
        ghost.style.display = at === undefined ? 'none' : '';
        if (at !== undefined) ghost.style.setProperty('--hand', at.toFixed(4));
    });
    setText(panel.learnNote, learning
        ? 'Now move a knob or fader, or hit a pad. Click it again to unbind it.'
        : 'Click anything outlined, then move a control on your keyboard.');
}

/* ---------- the parts ---------- */

/** A rotary dial over `spec` { key, min, max, step, fmt, rest }: drag up
 * for more, ⇧ for finer, ↑ / ↓ with it focused, double-click for where
 * the sound rests. `spec` is read live: a macro's label and rest change
 * with the recipe. */
function buildDial(spec) {
    const root = el('div', 'synth-dial');
    root.dataset.key = spec.key;
    const knob = el('div', 'synth-knob');
    knob.tabIndex = 0;
    knob.setAttribute('role', 'slider');
    knob.setAttribute('aria-valuemin', String(spec.min));
    knob.setAttribute('aria-valuemax', String(spec.max));
    // Where the keyboard's own knob stands while it does not hold this one.
    const ghost = el('div', 'synth-knob-ghost');
    knob.append(el('div', 'synth-knob-tick'), ghost);
    const label = el('div', 'synth-dial-label mono');
    const value = el('div', 'synth-dial-value mono');
    root.append(knob, label, value);
    learnable(root, spec.key);

    const dial = { root, knob, ghost, label, value, spec, now: null };
    const snap = v => {
        const held = Math.max(spec.min, Math.min(spec.max, v));
        return spec.step >= 0.5 ? Math.round(held / spec.step) * spec.step : held;
    };
    const turnTo = v => {
        const next = snap(v);
        if (next === dial.now) return;
        paintDial(dial, next);
        send(spec.key, next);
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
        const dir = ev.key === 'ArrowUp' ? 1 : ev.key === 'ArrowDown' ? -1 : 0;
        if (!dir) return;
        ev.preventDefault();
        ev.stopPropagation();
        turnTo(dial.now + dir * (spec.step || KEY_STEP));
    });
    return dial;
}

function paintDial(dial, v) {
    if (typeof v !== 'number' || dial.now === v) return;
    dial.now = v;
    const { min, max, fmt } = dial.spec;
    dial.knob.style.setProperty('--turn', ((v - min) / (max - min)).toFixed(4));
    dial.knob.setAttribute('aria-valuenow', String(v));
    setText(dial.value, fmt(v));
}

const percent = v => String(Math.round(v * 100));

/** One row of buttons of which one is lit. `onPick(i)`. */
function buildPills(className, labels, onPick, title = () => '') {
    const root = el('div', 'synth-pills ' + className);
    const pills = labels.map((text, i) => {
        const pill = el('button', 'synth-pill', { textContent: text, title: title(i) });
        pill.addEventListener('click', () => onPick(i));
        root.appendChild(pill);
        return pill;
    });
    return { root, pills };
}
const light = (pills, at) =>
    pills.forEach((p, i) => p.classList.toggle('on', i === at));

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
    materials.pills.forEach((p, i) => learnable(p, `sound${i + 1}`));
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
    learnable(back, 'back');
    learnable(forward, 'forward');
    learnable(mutate, 'mutate');
    const mono = learnable(button('synth-tool synth-mono', 'Poly',
        'One voice that glides from note to note, or twelve',
        () => verb('setSynthMono', !panel.entry.synth.mono)), 'mono');
    const learn = button('synth-tool synth-learn', '🎛 Learn',
        'Bind the knobs, faders and pads of your keyboard', () => setLearning(!isLearning()));
    const recipe = button('synth-tool synth-recipe-btn', '{ } Recipe',
        'This sound as text: copy it, edit it, or paste one in', () => toggleRecipe());
    const close = button('synth-tool synth-close', '✕',
        'Close: the track\'s loop region shows here again', closeSynthDrawer);
    tools.append(more, mono, mutate, back, forward, learn, recipe, close);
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
    learnable(on, 'arp_on');
    learnable(latch, 'arp_latch');
    learnable(seed, 'reseed');
    const patterns = buildPills('synth-patterns', ARP_PATTERNS,
        i => send('arp_pat', i), i => ({
            Up: 'Low to high', Down: 'High to low', UpDown: 'Up and back down',
            Played: 'In the order you played them', Chord: 'All of them, every step',
            Turing: 'A phrase of its own from your notes, that comes round again',
        }[ARP_PATTERNS[i]]));
    const divisions = buildPills('synth-divisions',
        ARP_DIVISIONS.map(n => 'Q/' + n), i => send('arp_div', i),
        i => `${ARP_DIVISIONS[i]} steps to the bar`);
    learnable(patterns.root, 'arp_pat');
    learnable(divisions.root, 'arp_div');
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

    // ----- learn: a strip over the drawer's top edge
    const strip = el('div', 'synth-learn-strip');
    const learnNote = el('span', 'synth-learn-note');
    strip.append(learnNote,
        button('synth-tool synth-learn-reset', 'Factory map',
            'Back to the KeyLab\'s own numbers',
            () => ctx.cb.onSynthControls('resetSynthControls')),
        button('synth-tool synth-learn-done', 'Done', 'Leave learn mode',
            () => setLearning(false)));
    wireLearning(root);

    root.append(head, body, text, strip);
    return { root, track, name, materials, variations, more, back, forward,
             mono, learn, learnNote, controls: { learning: '', bindings: {}, waiting: {} },
             recipe, macros, level, on, latch, seed, patterns, divisions, steps,
             arpDials, arp, area, note, showSounds: false, lane: null, entry: null };
}

/* ---------- the recipe text ---------- */

function toggleRecipe(show = !panel.root.classList.contains('text')) {
    if (show) setLearning(false);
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
        [...panel.variations.children].slice(1)
            .forEach((p, i) => learnable(p, `sound${i + 1}`));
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
            setLearning(false);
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
    // (A disabled button takes no click, and learning is one.)
    panel.back.disabled = !facts.back && !isLearning();
    panel.forward.disabled = !facts.forward && !isLearning();
    setText(panel.mono, facts.mono ? 'Mono' : 'Poly');
    panel.mono.classList.toggle('on', facts.mono);
    patchControls(vm.synthControls, lane.midiArmed);

    panel.macros.forEach((dial, i) => {
        setText(dial.label, facts.labels[i] || '');
        dial.spec.rest = facts.defaults[i];
        if (!dial.knob._hot) paintDial(dial, entry[dial.spec.key]);
    });
    [panel.level, ...panel.arpDials].forEach(dial => {
        if (!dial.knob._hot) paintDial(dial, entry[dial.spec.key]);
    });
    panel.arp.classList.toggle('off', !(entry.arp_on >= 0.5));
    panel.on.classList.toggle('on', entry.arp_on >= 0.5);
    panel.latch.classList.toggle('on', entry.arp_latch >= 0.5);
    light(panel.patterns.pills, Math.round(entry.arp_pat));
    light(panel.divisions.pills, Math.round(entry.arp_div));
    setTitle(panel.steps, 'The bar\'s steps: bright ones play');
    patchSteps(panel.steps, entry);
}
