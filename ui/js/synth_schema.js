/**
 * Display schema for the built-in synth (docs/synth.md): the sounds it
 * comes with, its dials and the arpeggiator's choices. The engine owns
 * them all and clamps to the same ranges (src/dsp/synth_slot.cc,
 * src/dsp/synth/); synth_contract.test.mjs holds the two together.
 *
 * The eight sound dials are the slot's `m0` … `m7`, 0 … 1: what each is
 * called and where it rests come with the recipe (the slot's `synth`
 * facts), so they are not listed here.
 */

export const SYNTH_NAME = 'Celestrian Synth';

/** Materials, in the engine's order (kNames in synth/materials.cc). */
export const MATERIALS = [
    'Dusty Rhodes', 'Rubber Bass', 'Analog Keys', 'Tape Pad',
    'Wood Pluck', 'Smoke Brass', 'Glass Bell', 'Lo-Fi Lead',
];
export const MACRO_COUNT = 8;
export const macroKey = i => 'm' + i;

/** The arp's steps to the bar: `arp_div` is an index into it. */
export const ARP_DIVISIONS = [2, 3, 4, 6, 8, 12, 16, 24, 32];
/** `arp_pat` is an index into it. */
export const ARP_PATTERNS = ['Up', 'Down', 'UpDown', 'Played', 'Chord', 'Turing'];
/** `arp_loop` is a power of two: how many bars a Turing phrase lasts. */
export const ARP_LOOP_BARS = [1, 2, 4];

const pct = v => Math.round(v * 100) + '%';
const db = v => (v > 0 ? '+' : '') + Number(v).toFixed(1) + ' dB';

/** Every parameter but the macros: its range and where it starts, and
 * for the ones drawn as dials, a label, a step, a readout and a hint. */
export const SYNTH_PARAMS = [
    { key: 'level', min: -24, max: 12, start: 0, step: 0.5, label: 'level',
      fmt: db, hint: 'How loud the synth goes into the effects after it' },
    { key: 'arp_on', min: 0, max: 1, start: 0 },
    { key: 'arp_latch', min: 0, max: 1, start: 0 },
    { key: 'arp_div', min: 0, max: 8, start: 4 },
    { key: 'arp_pat', min: 0, max: 5, start: 0 },
    { key: 'arp_gate', min: 0.1, max: 1.25, start: 0.65, step: 0.01, label: 'gate',
      fmt: pct, hint: 'How long each note holds, of its step' },
    { key: 'arp_density', min: 0.15, max: 1, start: 1, step: 0.01, label: 'density',
      fmt: pct, hint: 'How many of the steps play, spread as evenly as they go' },
    { key: 'arp_swing', min: 0.5, max: 0.7, start: 0.5, step: 0.01, label: 'swing',
      fmt: pct, hint: 'How late every other step falls: 50% is straight' },
    { key: 'arp_rotate', min: 0, max: 31, start: 0, step: 1, label: 'rotate',
      fmt: v => String(Math.round(v)), hint: 'Turns the rhythm round, a step at a time' },
    { key: 'arp_octaves', min: 1, max: 3, start: 1, step: 1, label: 'octaves',
      fmt: v => String(Math.round(v)), hint: 'How many octaves the notes climb' },
    { key: 'arp_mutate', min: 0, max: 1, start: 0, step: 0.01, label: 'stray',
      fmt: pct, hint: 'How often a step picks a note of its own' },
    { key: 'arp_loop', min: 0, max: 2, start: 0, step: 1, label: 'phrase',
      fmt: v => ARP_LOOP_BARS[Math.round(v)] + 'Q',
      hint: 'Turing: how long the phrase is before it comes round again' },
    { key: 'arp_seed', min: 0, max: 65535, start: 1 },
];
export const synthParam = key => SYNTH_PARAMS.find(p => p.key === key);

/** Which steps of a bar the arp plays (engine ArpGrid::fires): `density`
 * of `steps`, spread evenly, turned by `rotate`. */
export function arpRhythm(steps, density, rotate) {
    const hits = Math.max(1, Math.min(steps, Math.round(density * steps)));
    return Array.from({ length: steps }, (_, k) =>
        (((k + (rotate % steps)) % steps) * hits) % steps < hits);
}
