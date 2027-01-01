/**
 * mock/track_templates.js — the track-template library (engine
 * ProjectManager::{save,list,createFrom}TrackTemplate and
 * track_templates::capture / build). A template is structure, names and
 * input setup, captured from a node and stamped as fresh empty copies —
 * and a group's song in Q counts, gates keyed by child index; the
 * library is a module-level map. Saving writes the library, not the
 * graph; an insert is one undo step.
 */

import { state, findNode, nodeOrRoot } from './state.js';
import { newNode } from './graph_crud.js';
import { songGrid } from './sequence.js';
import { MAX_STEPS } from './song_record.js';
import { fromSamples, toSamples, qtime } from '../qtime.js';
import { programOf } from '../sequence_program.js';

const library = new Map();  // name → { name, node }

/** A group's song in Q counts, in the Q it is written in: the island's,
 * or on an island with none its own (`grid`). Null with neither. */
function captureSong(stack) {
    const seq = stack.sequence;
    const units = seq && seq.grid > 0 ? seq.grid : state.islandQ;
    if (!seq || !(units > 0)) return null;
    const gates = [];
    (stack.nodes || []).forEach((child, i) => {
        const row = (seq.gates || {})[child.id];
        if (row) gates.push({ child: i, bits: seq.steps.map((_, k) => !!row[k]) });
    });
    return {
        bypassed: !!stack.sequenceBypassed,
        steps: seq.steps.map(st => ({
            name: st.name,
            lenQ: fromSamples(st.len, units),
            ...(st.cue ? { cue: true } : {}),
            ...(st.next && st.next.length ? { next: st.next.map(n => ({ to: n.to, w: n.w })) } : {}),
            ...(st.fadeIn > 0 ? { fadeInQ: fromSamples(st.fadeIn, units) } : {}),
            ...(st.fadeOut > 0 ? { fadeOutQ: fromSamples(st.fadeOut, units) } : {}),
        })),
        ...(seq.seed ? { seed: seq.seed } : {}),
        gates,
    };
}

function capture(node) {
    if (node.type === 'stack') {
        const song = captureSong(node);
        return { type: 'stack', name: node.name, children: (node.nodes || []).map(capture),
                 ...(song ? { sequence: song } : {}) };
    }
    return {
        type: 'clip',
        name: node.name,
        inputChannel: node.inputChannel ?? -1,
        inputChannelR: node.inputChannelR ?? -1,
        ...(node.monitor ? { monitor: true } : {}),
    };
}

/** A Q count — a {num, den} or a bare number — at `grid` samples per Q. */
function countSamples(v, grid) {
    if (v && typeof v === 'object') return toSamples(qtime(Number(v.num) || 0, Number(v.den) || 0), grid);
    return typeof v === 'number' ? Math.round(v * grid) : 0;
}

/** Engine build's song: the Q counts land at the song grid — written in
 * it while the island has no Q — each gate row keyed onto the built
 * child at its index; a step with no length and a successor naming no
 * listed step are left out, and a radio is linearized (a template builds
 * a nested stack). Null when no step survives. */
function buildSong(block, children) {
    const grid = songGrid();
    const listed = Math.min((block.steps || []).length, MAX_STEPS);
    const steps = [];
    for (const st of (block.steps || []).slice(0, MAX_STEPS)) {
        const len = countSamples(st.lenQ, grid);
        if (!(len > 0)) continue;
        const next = (Array.isArray(st.next) ? st.next : [])
            .map(n => ({ to: Math.trunc(Number(n.to)), w: n.w === undefined ? 1 : Math.trunc(Number(n.w)) }))
            .filter(n => n.to >= 0 && n.to < listed && n.w > 0);
        const fadeIn = Math.max(0, countSamples(st.fadeInQ, grid));
        const fadeOut = Math.max(0, countSamples(st.fadeOutQ, grid));
        steps.push({
            name: String(st.name || ''),
            len,
            cue: !!st.cue,
            ...(next.length ? { next } : {}),
            ...(fadeIn > 0 ? { fadeIn } : {}),
            ...(fadeOut > 0 ? { fadeOut } : {}),
        });
    }
    if (!steps.length) return null;
    const seed = Number(block.seed) >>> 0;
    if (programOf(steps, seed).radio) steps.forEach(st => { delete st.next; });
    const gates = {};
    for (const row of block.gates || []) {
        const child = children[row.child];
        if (child) gates[child.id] = steps.map((_, k) => !!(row.bits && row.bits[k]));
    }
    return { steps, gates, seed, ...(state.islandQ > 0 ? {} : { grid }) };
}

const countClips = tpl => (tpl.type === 'clip' ? 1
    : (tpl.children || []).reduce((n, c) => n + countClips(c), 0));

function build(tpl) {
    if (tpl.type === 'stack') {
        const nodes = (tpl.children || []).map(build);
        const song = tpl.sequence ? buildSong(tpl.sequence, nodes) : null;
        return newNode('stack', { name: tpl.name || 'New Stack', nodes,
                                  ...(song ? { sequence: song,
                                               sequenceBypassed: !!tpl.sequence.bypassed } : {}) });
    }
    const right = tpl.inputChannelR ?? -1;
    return newNode('clip', {
        name: tpl.name || 'New Clip',
        inputChannel: tpl.inputChannel ?? -1,
        inputChannelR: right,
        channels: right >= 0 ? 2 : 1,
        monitor: !!tpl.monitor,
    });
}

export function saveTrackTemplate(uuid, name) {
    const trimmed = (name || '').trim();
    const node = findNode(uuid);
    if (!trimmed || !node) return false;
    library.set(trimmed, { name: trimmed, node: capture(node) });
    return true;
}

/** [{ name, kind, tracks }], sorted by name. */
export function listTrackTemplates() {
    return [...library.values()]
        .map(t => ({ name: t.name, kind: t.node.type === 'stack' ? 'group' : 'clip',
                     tracks: countClips(t.node) }))
        .sort((a, b) => a.name.localeCompare(b.name));
}

/** No parent id reads as the root. */
export function createFromTrackTemplate(name, parentId = '') {
    const template = library.get((name || '').trim());
    const parent = parentId ? nodeOrRoot(parentId) : state.root;
    if (!template || !parent || parent.type !== 'stack') return false;
    parent.nodes.push(build(template.node));
    return true;
}

/** Test hook: empty the library. */
export function clearTrackTemplates() {
    library.clear();
}
