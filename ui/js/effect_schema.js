/**
 * Display schema for the built-in effects: each card's controls — the
 * param key the engine publishes on a slot, its range, step, readout,
 * where it starts (a dial's double-click) and a hint — in the engine's
 * canonical order. A param is a dial unless it has a `kind`: 'pills'
 * (one of a few named `choices`, the value its index) or 'toggle'
 * (0 / 1). A stepped amount, like the echo's sync, stays a dial. The engine owns the
 * params and clamps to the same ranges (src/dsp/fx_chain.cc);
 * effect_contract.test.mjs holds the two together.
 */

/* (Readouts sit under a dial, a dial's width each: the unit is set
 * tight against the number so the longest, +12.0dB, fits its column.) */
const db = v => (v > 0 ? '+' : '') + Number(v).toFixed(1) + 'dB';
const sec = v => Number(v).toFixed(2) + 's';
const pct = v => Math.round(v * 100) + '%';
const lufs = v => '−' + Math.abs(Math.round(v)) + ' LUFS';

/** A frequency, short: 950 Hz, 1.2 kHz, 12 kHz. */
const hz = f => (f >= 1000 ? (f / 1000).toFixed(f >= 10000 ? 0 : 1) + 'kHz'
                           : Math.round(f) + 'Hz');

/** The EQ's log dials (engine FxEQ::midFreqHz / lowCutHz): a 0…1
 * position → Hz. The low-cut's 0 is off. */
export const eqMidFreqHz = p => 200 * Math.pow(25, Math.max(0, Math.min(1, p)));
export const eqLowCutHz = p => (p <= 0 ? 0 : 20 * Math.pow(20, Math.min(1, p)));

/** The compressor's CHARACTER choices and the ratio each sets (engine
 * kCharacterTable in src/dsp/effects.cc). */
export const COMP_CHARACTERS = ['gentle', 'punch', 'squash'];
export const COMP_RATIOS = [2, 4, 10];
/** The threshold at full amount (engine FxCompressor::kAmountRangeDb):
 * the amount dial puts the threshold at −amount × this, dB. */
export const COMP_AMOUNT_RANGE_DB = 36;
export const compThresholdDb = amount =>
    -COMP_AMOUNT_RANGE_DB * Math.max(0, Math.min(1, Number(amount) || 0));
/** The echo's SYNC choices: 0 free, then fractions of the loop (Q is one
 * bar) — engine FxEcho::kSyncFractions. Named as the synth's arp names
 * its steps (synth_schema.js ARP_DIVISIONS): Q/n. */
export const ECHO_SYNC = [
    { label: 'free', fraction: 0 },
    { label: 'Q/2', fraction: 1 / 2 },
    { label: 'Q/3', fraction: 1 / 3 },
    { label: 'Q/4', fraction: 1 / 4 },
    { label: 'Q/6', fraction: 1 / 6 },
    { label: '3Q/16', fraction: 3 / 16 },
    { label: 'Q/8', fraction: 1 / 8 },
    { label: 'Q/12', fraction: 1 / 12 },
    { label: 'Q/16', fraction: 1 / 16 },
];
const pick = list => v => list[Math.max(0, Math.min(list.length - 1, Math.round(v)))];

export const EFFECT_SCHEMA = [
    {
        type: 'eq', label: 'EQ',
        params: [
            { key: 'lowcut', label: 'cut', min: 0, max: 1, step: 0.01, start: 0,
              fmt: v => (v <= 0 ? 'off' : hz(eqLowCutHz(v))),
              hint: 'Low cut: clears rumble below this frequency' },
            { key: 'low', label: 'low', min: -12, max: 12, step: 0.5, start: 0, fmt: db,
              hint: 'Lows: weight and warmth' },
            { key: 'mid', label: 'mid', min: -12, max: 12, step: 0.5, start: 0, fmt: db,
              hint: 'Mids: more or less at the frequency beside it' },
            { key: 'freq', label: 'freq', min: 0, max: 1, step: 0.01, start: 0.5,
              fmt: v => hz(eqMidFreqHz(v)), hint: 'Where the mid dial works' },
            { key: 'high', label: 'high', min: -12, max: 12, step: 0.5, start: 0, fmt: db,
              hint: 'Highs: air and bite' },
        ],
    },
    {
        // One dial for how much, a character for how, and a trim on top
        // of the automatic makeup.
        type: 'compressor', label: 'COMP',
        params: [
            { key: 'amount', label: 'amount', min: 0, max: 1, step: 0.01, start: 0.5,
              fmt: pct, hint: 'How much it evens out: loudness is made up for you' },
            { key: 'character', label: 'feel', min: 0, max: 2, step: 1, start: 1,
              kind: 'pills', choices: COMP_CHARACTERS, fmt: pick(COMP_CHARACTERS),
              hints: ['Gentle: smooths, and stays out of the way',
                      'Punch: lets the hit through, then holds it',
                      'Squash: flat and thick'] },
            { key: 'gain', label: 'gain', min: -12, max: 12, step: 0.5, start: 0, fmt: db,
              hint: 'A trim on top of the automatic makeup' },
        ],
    },
    {
        type: 'echo', label: 'ECHO',
        params: [
            { key: 'time', label: 'time', min: 0.05, max: 2, step: 0.01, start: 0.35,
              fmt: sec, hint: 'The time between repeats, while sync is free' },
            { key: 'sync', label: 'sync', min: 0, max: 8, step: 1, start: 0,
              fmt: v => pick(ECHO_SYNC)(v).label,
              hint: 'Locks the repeats to a part of the loop (Q): free follows the time dial' },
            { key: 'feedback', label: 'fdbk', min: 0, max: 0.9, step: 0.01, start: 0.35,
              fmt: pct, hint: 'How many repeats' },
            { key: 'tone', label: 'tone', min: 0, max: 1, step: 0.01, start: 0.5,
              fmt: pct, hint: 'Dark repeats to bright ones' },
            { key: 'pingpong', label: 'PONG', min: 0, max: 1, step: 1, start: 0,
              kind: 'toggle', fmt: v => (v >= 0.5 ? 'on' : 'off'),
              hint: 'Ping-pong: the repeats bounce left and right' },
            { key: 'mix', label: 'mix', min: 0, max: 1, step: 0.01, start: 0.35,
              fmt: pct, hint: 'How much echo beside the dry sound' },
        ],
    },
    {
        type: 'reverb', label: 'VERB',
        params: [
            { key: 'size', label: 'size', min: 0, max: 1, step: 0.01, start: 0.5,
              fmt: pct, hint: 'A small room to a long hall' },
            { key: 'tone', label: 'tone', min: 0, max: 1, step: 0.01, start: 0.5,
              fmt: pct, hint: 'A dark tail to a bright one' },
            { key: 'mix', label: 'mix', min: 0, max: 1, step: 0.01, start: 0.3,
              fmt: pct, hint: 'How much reverb beside the dry sound' },
        ],
    },
    {
        // The automatic master bus processor (docs/master_bus.md): one
        // dial for how much, one for how loud.
        type: 'finish', label: 'FINISH',
        params: [
            { key: 'amount', label: 'amount', min: 0, max: 1, step: 0.01, start: 0.5,
              fmt: pct, hint: 'How much Finish does' },
            { key: 'target', label: 'loud', min: -18, max: -9, step: 1, start: -14,
              fmt: lufs, hint: 'The loudness it aims for' },
        ],
    },
];
