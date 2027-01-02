/**
 * mock/synth.js — the built-in synth as a slot (docs/synth.md §9; engine
 * dsp::SynthSlot and the AudioEngine synth verbs). The mock makes no
 * sound: it keeps what the page can see — the dials, the recipe's names
 * and labels, and the way back through the last sixteen.
 *
 * The published entry is flat, as every slot's. The recipes themselves
 * live beside it, by slot uuid, so an undo that brings the slot back
 * brings them too.
 */

import { findNode, isLive, state } from './state.js';
import { ensureEffects, chainOf, instrumentsFirst, nextSlotId } from './effects.js';
import { ARP_DIVISIONS, ARP_PATTERNS, CONTROL_BUTTONS, CONTROL_DIALS,
         FACTORY_CONTROLS, MACRO_COUNT, MATERIALS, SYNTH_PARAMS,
         macroKey, synthParam } from '../synth_schema.js';

/* Engine: SynthSlot::kHistory, kRecipeSchema, kMaxVariations. */
const HISTORY = 16;
const SCHEMA = 'celestrian.synth_recipe.v1';
const MAX_VARIATIONS = 8;

/** setUniversalMacros: [label, where it rests]. */
const UNIVERSAL = [['tone', 0.5], ['snap', 0.5], ['tail', 0.5], ['weight', 0.5],
                   ['grit', 0.3], ['alive', 0.4], ['char', 0.5], ['motion', 0.3]];
const MONO = new Set([1, 7]);

/** slot uuid → { entries: [{ recipe, variation, macros }], at }. */
const histories = new Map();

/** The parts of a recipe the page shows, as the engine writes them out;
 * `base` is left as it came. */
const materialRecipe = i => ({
    schema: SCHEMA,
    name: MATERIALS[i],
    voice_mode: MONO.has(i) ? 'mono' : 'poly',
    base: {},
    macros: UNIVERSAL.map(([label, rest]) => ({ label, default: rest, targets: [] })),
});
const restingMacros = recipe => recipe.macros.map(m => m.default);

const synthAt = (id, slotUuid) =>
    (chainOf(id) || []).find(s => s.slot === slotUuid && s.type === 'synth') || null;

/** The history of an entry, begun for one that has none here. */
function historyOf(entry) {
    let h = histories.get(entry.slot);
    if (!h) {
        const recipe = materialRecipe(0);
        h = { entries: [{ recipe, variation: -1, macros: restingMacros(recipe) }], at: 0 };
        histories.set(entry.slot, h);
    }
    return h;
}

const keepMacros = (entry, now) => {
    now.macros = now.macros.map((_, i) => entry[macroKey(i)]);
};

/** What is on, onto the published entry (fillParams, fillMeters). */
function apply(entry, h, macros = true) {
    const now = h.entries[h.at];
    if (macros) now.macros.forEach((v, i) => { entry[macroKey(i)] = v; });
    entry.variation = now.variation;
    entry.name = now.recipe.name;
    entry.synth = {
        labels: now.recipe.macros.map(m => m.label),
        defaults: restingMacros(now.recipe),
        variations: (now.recipe.variations || []).map(v => v.name),
        back: h.at > 0,
        forward: h.at + 1 < h.entries.length,
        mutated: !!now.recipe.mutated,
        mono: now.recipe.voice_mode === 'mono',
        voices: 0,
        step: -1,
    };
}

function push(entry, one) {
    const h = historyOf(entry);
    keepMacros(entry, h.entries[h.at]);
    h.entries = [...h.entries.slice(0, h.at + 1), one].slice(-HISTORY);
    h.at = h.entries.length - 1;
    apply(entry, h);
}

/** Engine AudioEngine::addSynthToChain: at the head, switched on; one
 * instrument to a track, and none over a group or a recorded sound. */
export function addSynthToChain(id) {
    const node = findNode(id);
    if (!node || node.type !== 'clip') return;
    if (node.duration > 0 && node.contentKind !== 'midi') return;
    if (isLive(node)) return;
    const chain = ensureEffects(node).chain;
    if (chain.some(s => s.isInstrument)) return;
    const entry = { slot: nextSlotId('synth'), type: 'synth', enabled: true };
    for (let i = 0; i < MACRO_COUNT; ++i) entry[macroKey(i)] = 0;
    SYNTH_PARAMS.forEach(p => { entry[p.key] = p.start; });
    Object.assign(entry, { variation: -1, name: '', isInstrument: true });
    apply(entry, historyOf(entry));
    chain.unshift(entry);
    instrumentsFirst(chain);
}

export function loadSynthMaterial(id, slotUuid, index) {
    const entry = synthAt(id, slotUuid);
    if (!entry || !(index >= 0 && index < MATERIALS.length)) return false;
    const recipe = materialRecipe(index | 0);
    push(entry, { recipe, variation: -1, macros: restingMacros(recipe) });
    return true;
}

/** −1: the recipe itself. The knobs stay where they are. */
export function selectSynthVariation(id, slotUuid, index) {
    const entry = synthAt(id, slotUuid);
    if (!entry) return false;
    const h = historyOf(entry);
    const now = h.entries[h.at];
    const count = (now.recipe.variations || []).length;
    if (!(index >= -1 && index < count) || index === now.variation) return false;
    now.variation = index | 0;
    apply(entry, h, false);
    return true;
}

export function mutateSynth(id, slotUuid) {
    const entry = synthAt(id, slotUuid);
    if (!entry) return false;
    const h = historyOf(entry);
    const { variations: _, ...recipe } = structuredClone(h.entries[h.at].recipe);
    keepMacros(entry, h.entries[h.at]);
    push(entry, { recipe: { ...recipe, mutated: true }, variation: -1,
                  macros: [...h.entries[h.at].macros] });
    return true;
}

export function stepSynthHistory(id, slotUuid, delta) {
    const entry = synthAt(id, slotUuid);
    if (!entry || !delta) return false;
    const h = historyOf(entry);
    const to = h.at + delta;
    if (to < 0 || to >= h.entries.length) return false;
    keepMacros(entry, h.entries[h.at]);
    h.at = to;
    apply(entry, h);
    return true;
}

/** Engine compileRecipe, for what the page shows: the names, the labels
 * and resting places of the macros, the variations and the arp. The
 * sound's own numbers are kept unread. */
function compile(json) {
    const warnings = [];
    let recipe = json;
    if (typeof json === 'string') {
        try { recipe = JSON.parse(json); }
        catch (e) { return { error: e.message, warnings }; }
    }
    if (!recipe || typeof recipe !== 'object' || Array.isArray(recipe)) {
        return { error: 'a recipe is a JSON object', warnings };
    }
    if (recipe.schema && recipe.schema !== SCHEMA) {
        return { error: `schema "${recipe.schema}" is not ${SCHEMA}`, warnings };
    }
    const material = MATERIALS.findIndex(
        m => m.toLowerCase() === String(recipe.material || '').toLowerCase());
    const out = materialRecipe(Math.max(0, material));
    if (material < 0) {
        out.name = 'Init';
        out.voice_mode = 'poly';
        if (recipe.material) warnings.push(`material: no "${recipe.material}"`);
    }
    if (recipe.name !== undefined) out.name = String(recipe.name).slice(0, 40);
    if (recipe.mutated) out.mutated = true;
    if (['poly', 'mono'].includes(recipe.voice_mode)) out.voice_mode = recipe.voice_mode;
    out.base = { ...(recipe.base || {}) };
    (Array.isArray(recipe.macros) ? recipe.macros : []).slice(0, MACRO_COUNT)
        .forEach((m, i) => {
            if (m.label !== undefined) out.macros[i].label = String(m.label).slice(0, 15);
            if (typeof m.default === 'number') {
                out.macros[i].default = Math.max(0, Math.min(1, m.default));
            }
        });
    const variations = (Array.isArray(recipe.variations) ? recipe.variations : [])
        .slice(0, MAX_VARIATIONS)
        .map((v, i) => ({ name: v.name || `Variation ${i + 1}`,
                          base_overrides: v.base_overrides || {} }));
    if (variations.length) out.variations = variations;

    const arp = {};
    Object.entries(recipe.arp || {}).forEach(([key, value]) => {
        if (key === 'enabled') arp.arp_on = value ? 1 : 0;
        else if (key === 'latch') arp.arp_latch = value ? 1 : 0;
        else if (key === 'division') {
            const i = ARP_DIVISIONS.indexOf(Number(String(value).split('/').pop()));
            if (i >= 0) arp.arp_div = i;
            else warnings.push(`arp.division: no "${value}", skipped`);
        } else if (key === 'pattern') {
            const i = ARP_PATTERNS.findIndex(
                p => p.toLowerCase() === String(value).toLowerCase());
            if (i >= 0) arp.arp_pat = i;
            else warnings.push(`arp.pattern: no "${value}", skipped`);
        } else if (key === 'loop' && typeof value === 'number') {
            arp.arp_loop = value >= 4 ? 2 : value >= 2 ? 1 : 0;
        } else if (synthParam('arp_' + key) && typeof value === 'number') {
            arp['arp_' + key] = value;
        } else warnings.push(`arp.${key}: skipped`);
    });
    return { recipe: out, arp, warnings };
}

export function setSynthRecipe(id, slotUuid, json) {
    const { recipe, arp, warnings, error } = compile(json);
    if (error) return { ok: false, error, warnings };
    const entry = synthAt(id, slotUuid);
    if (!entry) return { ok: false, error: 'there is no synth here', warnings };
    Object.entries(arp).forEach(([key, v]) => setSynthParam(entry, key, v));
    push(entry, { recipe, variation: -1, macros: restingMacros(recipe) });
    return { ok: true, error: '', warnings };
}

export function getSynthRecipe(id, slotUuid) {
    const entry = synthAt(id, slotUuid);
    if (!entry) return null;
    const h = historyOf(entry);
    const arp = {
        enabled: entry.arp_on >= 0.5, latch: entry.arp_latch >= 0.5,
        division: '1/' + ARP_DIVISIONS[Math.round(entry.arp_div)],
        pattern: ARP_PATTERNS[Math.round(entry.arp_pat)],
        loop: 1 << Math.round(entry.arp_loop),
    };
    ['gate', 'density', 'swing', 'rotate', 'octaves', 'mutate', 'seed']
        .forEach(key => { arp[key] = entry['arp_' + key]; });
    return { ...structuredClone(h.entries[h.at].recipe), arp };
}

/** Engine SynthSlot::setMono: the recipe on, in its place. */
export function setSynthMono(id, slotUuid, mono) {
    const entry = synthAt(id, slotUuid);
    if (!entry) return false;
    const h = historyOf(entry);
    h.entries[h.at].recipe.voice_mode = mono ? 'mono' : 'poly';
    apply(entry, h, false);
    return true;
}

/* ---------- the keyboard's controls (docs/synth.md §7) ---------- */

const controls = () => state.synthControls ||
    (state.synthControls = { learning: '', bindings: { ...FACTORY_CONTROLS }, waiting: {} });

/** `synthControls` of the published state. */
export const synthControls = () => structuredClone(controls());

export function setSynthLearn(target) {
    const known = [...CONTROL_DIALS, ...CONTROL_BUTTONS].includes(target);
    controls().learning = known ? target : '';
    return known || !target;
}

export function clearSynthControl(target) {
    const { bindings, waiting } = controls();
    if (!(target in bindings)) return false;
    delete bindings[target];
    delete waiting[target];
    return true;
}

export function resetSynthControls() {
    state.synthControls = null;
}

/** For tests: the control `label` ("CC 20") is moved to `place`, 0 … 1.
 * The mock has no keyboard: it learns, or stands where it was put. */
export function moveMockControl(label, place) {
    const c = controls();
    if (c.learning) {
        Object.keys(c.bindings).filter(t => c.bindings[t] === label)
            .forEach(clearSynthControl);
        c.bindings[c.learning] = label;
        c.learning = '';
        return;
    }
    const target = CONTROL_DIALS.find(t => c.bindings[t] === label);
    if (target) c.waiting[target] = place;
}

/** Engine SynthSlot::setParam. */
export function setSynthParam(entry, key, value) {
    const v = Number(value);
    const row = /^m[0-7]$/.test(key) ? { min: 0, max: 1 } : synthParam(key);
    if (!row || !Number.isFinite(v)) return;
    entry[key] = Math.max(row.min, Math.min(row.max, v));
}

/** The readouts of a poll (fillMeters): the arp's step runs with the
 * transport while there is a bar to divide. */
export function synthReadouts(entry) {
    const Q = state.islandQ;
    if (!entry.enabled || !(entry.arp_on >= 0.5) || !state.isPlaying || !(Q > 0)) {
        return entry.synth;
    }
    const steps = ARP_DIVISIONS[Math.round(entry.arp_div)];
    const at = ((state.masterPos - (state.islandZero || 0)) % Q + Q) % Q;
    return { ...entry.synth, step: Math.floor(at / Q * steps) % steps };
}
