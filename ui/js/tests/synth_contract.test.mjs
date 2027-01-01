/**
 * The built-in synth, UI against engine: synth_schema.js restates what
 * the engine owns, and this test parses the C++ source to hold the two
 * together, as effect_contract.test.mjs does for the effects:
 *   - the dials' ranges ↔ kSynthParams (src/dsp/synth_slot.cc), and
 *     where they start ↔ SynthDials (src/dsp/synth/synth_engine.h);
 *   - the Materials, the divisions and the patterns ↔ their tables;
 *   - arpRhythm ↔ ArpGrid::fires, by the counts it must give.
 * That the mock answers and publishes as the engine does is the
 * differential suite's (ui/differential/ fx/synth).
 */

import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import path from 'node:path';

import { CONTROL_BUTTONS, CONTROL_DIALS, FACTORY_CONTROLS, SYNTH_PARAMS, MATERIALS,
         ARP_DIVISIONS, ARP_PATTERNS, arpRhythm }
    from '../synth_schema.js';
import { repoRoot } from './helpers.mjs';

const source = rel => readFileSync(path.join(repoRoot, 'src/dsp', rel), 'utf8');
const strings = text => [...text.matchAll(/"([^"]*)"/g)].map(m => m[1]);

test('every dial spans the engine\'s clamp and starts where the engine does', () => {
    const table = source('synth_slot.cc').match(/kSynthParams\[\] = \{([\s\S]*?)\n\};/);
    assert.ok(table, 'kSynthParams not found: parser broken?');
    const rows = [...table[1].matchAll(
        /\{"(\w+)", &SynthDials::(\w+), (-?[\d.]+)f, (-?[\d.]+)f(?:, true)?\}/g)];
    const dials = source('synth/synth_engine.h').match(/struct SynthDials \{([\s\S]*?)\n\};/)[1];
    const start = member => Number(
        dials.match(new RegExp(`\\b${member}\\{(-?[\\d.]+)f\\}`))[1]);
    assert.deepEqual(
        SYNTH_PARAMS.map(p => [p.key, p.min, p.max, p.start]),
        rows.map(([, key, member, min, max]) => [key, Number(min), Number(max), start(member)]));
});

test('every dial reaches both ends of its range in whole steps', () => {
    for (const p of SYNTH_PARAMS.filter(x => x.step)) {
        const steps = (p.max - p.min) / p.step;
        assert.ok(Math.abs(steps - Math.round(steps)) < 1e-6, p.key);
    }
});

test('the sounds, the divisions and the patterns are the engine\'s, in order', () => {
    const names = source('synth/materials.cc').match(/kNames\[kMaterialCount\] = \{([\s\S]*?)\};/);
    assert.deepEqual(MATERIALS, strings(names[1]));
    const arp = source('synth/q_arp.h');
    const divisions = arp.match(/kArpDivisions\s*=?\s*\{([^}]*)\}/);
    assert.deepEqual(ARP_DIVISIONS, divisions[1].split(',').map(Number));
    const patterns = arp.match(/enum class ArpPattern[^{]*\{([^}]*)\}/);
    assert.deepEqual([...ARP_PATTERNS, 'Count'],
        patterns[1].split(',').map(s => s.trim()).filter(Boolean));
});

test('what a control can turn or press, and the factory map, are the engine\'s', () => {
    const map = source('synth/cc_map.cc');
    const targets = [...map.matchAll(/\{"(\w+)", (true|false)\}/g)];
    const keys = button => targets.filter(t => t[2] === String(button)).map(t => t[1]).sort();
    assert.deepEqual(keys(false), [...CONTROL_DIALS].sort());
    assert.deepEqual(keys(true), [...CONTROL_BUTTONS].sort());
    const rows = (name, kind) => {
        const table = map.match(new RegExp(`Row ${name}\\[\\] = \\{([\\s\\S]*?)\\n  \\};`));
        return [...table[1].matchAll(/\{(\d+),\s*"(\w+)"\}/g)].map(r => [r[2], `${kind} ${r[1]}`]);
    };
    assert.deepEqual(Object.fromEntries([...rows('kControls', 'CC'), ...rows('kPads', 'Pad')]),
        FACTORY_CONTROLS);
});

test('the rhythm: as many steps as the density asks for, evenly, turned', () => {
    const at = rhythm => rhythm.flatMap((on, i) => (on ? [i] : []));
    assert.deepEqual(at(arpRhythm(8, 3 / 8, 0)), [0, 3, 6]);
    assert.equal(at(arpRhythm(16, 5 / 16, 0)).length, 5);
    assert.deepEqual(at(arpRhythm(8, 3 / 8, 1)), [2, 5, 7]);
    assert.equal(at(arpRhythm(12, 0, 0)).length, 1, 'never none');
    assert.equal(at(arpRhythm(12, 1, 7)).length, 12);
});
