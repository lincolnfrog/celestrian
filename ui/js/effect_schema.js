/**
 * Display schema for the built-in effects: each card's sliders — the
 * param key the engine publishes on a slot, its range, step and
 * readout — in the engine's canonical order. The engine owns the
 * params and clamps to the same ranges (src/dsp/fx_chain.cc);
 * effect_contract.test.mjs holds the two together.
 */

const db = v => (v > 0 ? '+' : '') + Number(v).toFixed(1) + ' dB';
const ms = v => Number(v).toFixed(v < 10 ? 1 : 0) + ' ms';
const sec = v => Number(v).toFixed(2) + ' s';
const pct = v => Math.round(v * 100) + '%';
const lufs = v => '−' + Math.abs(Math.round(v)) + ' LUFS';

/** A frequency, short: 950 Hz, 1.2 kHz, 12 kHz. */
const hz = f => (f >= 1000 ? (f / 1000).toFixed(f >= 10000 ? 0 : 1) + ' kHz'
                           : Math.round(f) + ' Hz');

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
 * bar) — engine FxEcho::kSyncFractions. */
export const ECHO_SYNC = [
    { label: 'free', fraction: 0 },
    { label: '1/2', fraction: 1 / 2 },
    { label: '1/2T', fraction: 1 / 3 },
    { label: '1/4', fraction: 1 / 4 },
    { label: '1/4T', fraction: 1 / 6 },
    { label: '1/8.', fraction: 3 / 16 },
    { label: '1/8', fraction: 1 / 8 },
    { label: '1/8T', fraction: 1 / 12 },
    { label: '1/16', fraction: 1 / 16 },
];
const pick = list => v => list[Math.max(0, Math.min(list.length - 1, Math.round(v)))];

export const EFFECT_SCHEMA = [
    {
        type: 'eq', label: 'EQ',
        params: [
            { key: 'lowcut', label: 'cut', min: 0, max: 1, step: 0.01,
              fmt: v => (v <= 0 ? 'off' : hz(eqLowCutHz(v))) },
            { key: 'low', label: 'low', min: -12, max: 12, step: 0.5, fmt: db },
            { key: 'mid', label: 'mid', min: -12, max: 12, step: 0.5, fmt: db },
            { key: 'freq', label: 'freq', min: 0, max: 1, step: 0.01,
              fmt: v => hz(eqMidFreqHz(v)) },
            { key: 'high', label: 'high', min: -12, max: 12, step: 0.5, fmt: db },
        ],
    },
    {
        // One dial for how much, a character for how, and a trim on top
        // of the automatic makeup.
        type: 'compressor', label: 'COMP',
        params: [
            { key: 'amount', label: 'amt', min: 0, max: 1, step: 0.01, fmt: pct },
            { key: 'character', label: 'feel', min: 0, max: 2, step: 1,
              fmt: pick(COMP_CHARACTERS) },
            { key: 'gain', label: 'gain', min: -12, max: 12, step: 0.5, fmt: db },
        ],
    },
    {
        type: 'echo', label: 'ECHO',
        params: [
            { key: 'time', label: 'time', min: 0.05, max: 2, step: 0.01, fmt: sec },
            { key: 'sync', label: 'sync', min: 0, max: 8, step: 1,
              fmt: v => pick(ECHO_SYNC)(v).label },
            { key: 'feedback', label: 'fdbk', min: 0, max: 0.9, step: 0.01, fmt: pct },
            { key: 'tone', label: 'tone', min: 0, max: 1, step: 0.01, fmt: pct },
            { key: 'pingpong', label: 'pong', min: 0, max: 1, step: 1,
              fmt: v => (v >= 0.5 ? 'on' : 'off') },
            { key: 'mix', label: 'mix', min: 0, max: 1, step: 0.01, fmt: pct },
        ],
    },
    {
        type: 'reverb', label: 'VERB',
        params: [
            { key: 'size', label: 'size', min: 0, max: 1, step: 0.01, fmt: pct },
            { key: 'tone', label: 'tone', min: 0, max: 1, step: 0.01, fmt: pct },
            { key: 'mix', label: 'mix', min: 0, max: 1, step: 0.01, fmt: pct },
        ],
    },
    {
        // The automatic master bus processor (docs/master_bus.md): one
        // dial for how much, one for how loud.
        type: 'finish', label: 'FINISH',
        params: [
            { key: 'amount', label: 'amt', min: 0, max: 1, step: 0.01, fmt: pct },
            { key: 'target', label: 'loud', min: -18, max: -9, step: 1, fmt: lufs },
        ],
    },
];
