/**
 * Effect card visualizations (docs/session_view.md effects bar).
 *
 * The geometry is pure (fx_viz.test.mjs); the draw functions are thin
 * canvas painters called from the patch tick, in CSS pixels
 * (theme.fitCanvas). The EQ response curve is the engine's own RBJ
 * cookbook math (src/dsp/effects.cc), so what you see is what the
 * biquads do. Live data is the engine's published `effects.scope`
 * (spectrum, pre-rack peak, compressor GR), attached only while a
 * panel is watching.
 */

import { AMBER, REC, DIM, GRID, CREAM, rgbaOf, fitCanvas } from './theme.js';
import { eqMidFreqHz, eqLowCutHz, ECHO_SYNC } from './effect_schema.js';

/* ---------- RBJ biquad magnitude (mirrors src/dsp/effects.cc) ---------- */

/** The EQ's band placement, as the engine places them (effects.cc;
 * pinned by effect_contract.test.mjs). The mid sweeps on a log dial
 * centred on midPeakHz; the low-cut is a 12 dB/oct Butterworth. */
export const EQ_BANDS = Object.freeze({
    lowShelfHz: 120,
    midPeakHz: 1000,
    midFreqLowHz: 200,
    midFreqHighHz: 5000,
    midQ: 0.7,
    highShelfHz: 6000,
    shelfSlope: 0.9,
    lowCutLowHz: 20,
    lowCutHighHz: 400,
});

/** A biquad section's coefficients, normalized so a0 = 1.
 * @typedef {{b0: number, b1: number, b2: number, a1: number, a2: number}} Biquad */

/** The terms both shelves share (the engine's Biquad::shelfTerms):
 * A = 10^(dB/40), cw = cos ω0, sq = 2√A·α at the shelf slope. */
function shelfTerms(sr, f0, gainDb) {
    const A = Math.pow(10, gainDb / 40);
    const w0 = 2 * Math.PI * f0 / sr;
    const cw = Math.cos(w0), sw = Math.sin(w0);
    const alpha = sw / 2 *
        Math.sqrt((A + 1 / A) * (1 / EQ_BANDS.shelfSlope - 1) + 2);
    return { A, cw, sq: 2 * Math.sqrt(A) * alpha };
}

/** RBJ low shelf at corner `f0` Hz, `gainDb` of boost or cut.
 * @returns {Biquad} */
function lowShelf(sr, f0, gainDb) {
    const { A, cw, sq } = shelfTerms(sr, f0, gainDb);
    const a0 = (A + 1) + (A - 1) * cw + sq;
    return {
        b0: A * ((A + 1) - (A - 1) * cw + sq) / a0,
        b1: 2 * A * ((A - 1) - (A + 1) * cw) / a0,
        b2: A * ((A + 1) - (A - 1) * cw - sq) / a0,
        a1: -2 * ((A - 1) + (A + 1) * cw) / a0,
        a2: ((A + 1) + (A - 1) * cw - sq) / a0,
    };
}

/** RBJ peaking EQ centred on `f0` Hz with quality `q` (higher is
 * narrower).
 * @returns {Biquad} */
function peaking(sr, f0, q, gainDb) {
    const A = Math.pow(10, gainDb / 40);
    const w0 = 2 * Math.PI * f0 / sr;
    const cw = Math.cos(w0);
    const alpha = Math.sin(w0) / (2 * q);
    const a0 = 1 + alpha / A;
    return {
        b0: (1 + alpha * A) / a0,
        b1: -2 * cw / a0,
        b2: (1 - alpha * A) / a0,
        a1: -2 * cw / a0,
        a2: (1 - alpha / A) / a0,
    };
}

/** RBJ high shelf at corner `f0` Hz.
 * @returns {Biquad} */
function highShelf(sr, f0, gainDb) {
    const { A, cw, sq } = shelfTerms(sr, f0, gainDb);
    const a0 = (A + 1) - (A - 1) * cw + sq;
    return {
        b0: A * ((A + 1) + (A - 1) * cw + sq) / a0,
        b1: -2 * A * ((A - 1) + (A + 1) * cw) / a0,
        b2: A * ((A + 1) + (A - 1) * cw - sq) / a0,
        a1: 2 * ((A - 1) - (A + 1) * cw) / a0,
        a2: ((A + 1) - (A - 1) * cw - sq) / a0,
    };
}

/** RBJ high-pass at `f0` Hz with quality `q`.
 * @returns {Biquad} */
function highPass(sr, f0, q) {
    const w0 = 2 * Math.PI * f0 / sr;
    const cw = Math.cos(w0);
    const alpha = Math.sin(w0) / (2 * q);
    const a0 = 1 + alpha;
    return {
        b0: (1 + cw) / 2 / a0,
        b1: -(1 + cw) / a0,
        b2: (1 + cw) / 2 / a0,
        a1: -2 * cw / a0,
        a2: (1 - alpha) / a0,
    };
}

/** |H(e^jw)|² for one normalized biquad section. */
function magSquared(c, w) {
    const cw = Math.cos(w), c2w = Math.cos(2 * w);
    const num = c.b0 * c.b0 + c.b1 * c.b1 + c.b2 * c.b2 +
        2 * (c.b0 * c.b1 + c.b1 * c.b2) * cw + 2 * c.b0 * c.b2 * c2w;
    const den = 1 + c.a1 * c.a1 + c.a2 * c.a2 +
        2 * (c.a1 + c.a1 * c.a2) * cw + 2 * c.a2 * c2w;
    return num / den;
}

/** The rate the response is computed at when the caller names none. */
const RESPONSE_SAMPLE_RATE = 48000;
/** An echo repeat quieter than this is not drawn. */
const TAP_FLOOR = 0.02;

/** The EQ's response in dB at each frequency: the low-cut (when on),
 * the two shelves and the swept mid. */
export function eqResponseDb(freqs, { low = 0, mid = 0, high = 0, freq = 0.5, lowcut = 0 },
                             sr = RESPONSE_SAMPLE_RATE) {
    const sections = [
        lowShelf(sr, EQ_BANDS.lowShelfHz, low),
        peaking(sr, eqMidFreqHz(freq), EQ_BANDS.midQ, mid),
        highShelf(sr, EQ_BANDS.highShelfHz, high),
    ];
    if (lowcut > 0) sections.push(highPass(sr, eqLowCutHz(lowcut), Math.SQRT1_2));
    return freqs.map(f => {
        const w = 2 * Math.PI * f / sr;
        let db = 0;
        sections.forEach(c => { db += 10 * Math.log10(magSquared(c, w)); });
        return db;
    });
}

/** N log-spaced frequencies over the display range (matches the scope). */
export function logFreqs(n, fLo = 40, fHi = 16000) {
    return Array.from({ length: n },
        (_, i) => fLo * Math.pow(fHi / fLo, i / (n - 1)));
}

/** The echo's longest delay, s (engine FxEcho::kLineSeconds). */
const ECHO_LINE_SECONDS = 2;

/** The delay the echo plays, s: with `sync` on and a loop of `loopS`
 * seconds, that fraction of the loop (halved until it fits the line,
 * as the engine does); else the free `time`. */
export function echoDelaySeconds({ time, sync = 0 }, loopS = 0) {
    const fraction = (ECHO_SYNC[Math.round(sync)] || ECHO_SYNC[0]).fraction;
    if (!(fraction > 0) || !(loopS > 0)) return time;
    let d = loopS * fraction;
    while (d > ECHO_LINE_SECONDS) d /= 2;
    return d;
}

/** Whether the echo's delay comes from the loop, not its free `time`:
 * sync is on and the loop exists. */
export function echoTimeIsSynced({ sync = 0 }, loopS = 0) {
    return Math.round(sync) > 0 && loopS > 0;
}

/** Echo tap timeline: dry pulse then repeats at k·delay, mix·fb^(k−1).
 * With ping-pong the repeats alternate sides (`side` −1 L / +1 R). */
export function echoTaps(params, loopS = 0, horizonS = 4, maxTaps = 12) {
    const { feedback, mix, pingpong = 0 } = params;
    const time = echoDelaySeconds(params, loopS);
    const taps = [{ t: 0, h: 1, dry: true, side: 0 }];
    // No delay time: every repeat would pile onto the dry pulse.
    if (time <= 0) return taps;
    let h = mix;
    for (let k = 1; k <= maxTaps; k++) {
        const t = k * time;
        if (t > horizonS || h < TAP_FLOOR) break;
        taps.push({ t, h, dry: false, side: pingpong >= 0.5 ? (k % 2 ? -1 : 1) : 0 });
        h *= feedback;
    }
    return taps;
}

/** Visual decay time for the reverb tail: the engine's decay
 * (FxReverb::decaySeconds, 0.4 s … 8 s by size), a darker tone dying a
 * little sooner. Drawn as e^(−3t/T), so a third of the RT60. */
export function reverbTailSeconds({ size, tone = 0.5 }) {
    const rt60 = 0.4 * Math.pow(20, Math.max(0, Math.min(1, size)));
    return rt60 / 3 * (0.75 + 0.25 * tone);
}

/**
 * The DURABLE spectrum: a high-water mark over the live bins that rises
 * fast (`rise` of the gap per poll) and falls slowly (`fall` per poll,
 * about 5 s at the 20 Hz cadence), so the line holds the song's tonal
 * shape through silences — a symmetric average would let them drag it
 * down. Seeds from the first observation; a null poll changes nothing;
 * a bin-count change reseeds.
 */
export function holdSpectrum(prev, next, { rise = 0.5, fall = 0.01 } = {}) {
    if (!next || !next.length) return prev || null;
    if (!prev || prev.length !== next.length) return next.slice();
    return prev.map((v, i) => {
        const d = next[i] - v;
        return v + d * (d > 0 ? rise : fall);
    });
}

/* ---------- canvas painters (Tape Room tokens, theme.js) ---------- */

// Display windows for the dB-space cards.
const EQ_DB_RANGE = 15;        // the response curve spans ± this about the midline
const COMP_DB_FLOOR = -60;     // the compressor envelope maps [this, 0] dB
const GR_FULL_SCALE_DB = 24;   // gain reduction that fills the meter strip

/** Read a card's canvas size off the layout, for the draws that follow.
 * A caller drawing several cards measures them all first (fitCard). */
export function measureCard(canvas) {
    canvas._cssSize = { w: canvas.clientWidth || 0, h: canvas.clientHeight || 0 };
}

/** Fit an fx card's canvas to its CSS layout size (min 20px): the size
 * measureCard read, else the layout's now. */
function fitCard(canvas) {
    if (!canvas._cssSize) measureCard(canvas);
    const { w, h } = canvas._cssSize;
    canvas._cssSize = null;
    return fitCanvas(canvas, Math.max(20, w), Math.max(20, h));
}

/** Stroke one connected polyline through [x, y] points. */
function strokePolyline(ctx, pts) {
    ctx.beginPath();
    pts.forEach(([x, y], i) => {
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
    });
    ctx.stroke();
}

/**
 * EQ: live spectrum bars + the DURABLE averaged-spectrum line (cream)
 * behind the bands' analytic response curve (tape).
 */
export function drawEqViz(canvas, spectrum, gains, sr = RESPONSE_SAMPLE_RATE,
                          avgSpectrum = null) {
    const { ctx, w, h } = fitCard(canvas);
    // 0 dB midline
    ctx.strokeStyle = GRID;
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(0, h / 2);
    ctx.lineTo(w, h / 2);
    ctx.stroke();
    // Spectrum: one bar per scope bin (already log-spaced 40..16k)
    if (spectrum && spectrum.length) {
        ctx.fillStyle = rgbaOf(AMBER, 0.28);
        const bw = w / spectrum.length;
        spectrum.forEach((s, i) => {
            const bh = Math.max(1, s * h);
            ctx.fillRect(i * bw + 1, h - bh, bw - 2, bh);
        });
    }
    // The durable line (holdSpectrum): what you EQ against
    if (avgSpectrum && avgSpectrum.length) {
        ctx.strokeStyle = CREAM;
        ctx.lineWidth = 1.5;
        const bw = w / avgSpectrum.length;
        strokePolyline(ctx, avgSpectrum.map(
            (s, i) => [(i + 0.5) * bw, h - s * h]));
    }
    // Response curve: ±EQ_DB_RANGE dB about the midline
    const freqs = logFreqs(64);
    const dbs = eqResponseDb(freqs, gains, sr);
    ctx.strokeStyle = AMBER;
    ctx.lineWidth = 2;
    strokePolyline(ctx, dbs.map((db, i) => [
        (i / (dbs.length - 1)) * w,
        h / 2 - (db / EQ_DB_RANGE) * (h / 2),
    ]));
}

/**
 * Compressor: scrolling peak envelope in dB space [COMP_DB_FLOOR, 0],
 * the THRESHOLD as a red line across it, and a downward GR meter strip.
 */
export function drawCompViz(canvas, hist, thresholdDb, grDb) {
    const { ctx, w, h } = fitCard(canvas);
    const meterW = Math.max(6, w * 0.03);
    const waveW = w - meterW - 4;
    const y01 = db => Math.min(1, Math.max(0,
        (db - COMP_DB_FLOOR) / -COMP_DB_FLOOR));
    // Envelope history (newest right)
    ctx.fillStyle = rgbaOf(AMBER, 0.55);
    const n = hist.length;
    const cw = waveW / Math.max(60, n);
    for (let i = 0; i < n; i++) {
        const db = 20 * Math.log10((hist[i] || 0) + 1e-4);
        const bh = y01(db) * h;
        ctx.fillRect(waveW - (n - i) * cw, h - bh, Math.max(1, cw - 0.5), bh);
    }
    // Threshold line — the whole point of this display
    const ty = h - y01(thresholdDb) * h;
    ctx.strokeStyle = REC;
    ctx.lineWidth = 1.5;
    ctx.setLineDash([4, 3]);
    ctx.beginPath();
    ctx.moveTo(0, ty);
    ctx.lineTo(waveW, ty);
    ctx.stroke();
    ctx.setLineDash([]);
    // GR meter: hangs from the top (convention), GR_FULL_SCALE_DB full
    // scale, clamped to [0, 1] — a spurious negative GR must not paint
    // a negative-height rect above the strip
    ctx.fillStyle = GRID;
    ctx.fillRect(w - meterW, 0, meterW, h);
    ctx.fillStyle = REC;
    ctx.fillRect(w - meterW, 0, meterW,
        Math.max(0, Math.min(1, (grDb || 0) / GR_FULL_SCALE_DB)) * h);
}

/* ---------- Finish (docs/master_bus.md) ---------- */

// The card's display windows.
const FINISH_LUFS_FLOOR = -36;     // the loudness bar maps [this, top] LUFS
const FINISH_LUFS_TOP = -6;
const FINISH_TONE_RANGE_DB = 3;    // Tone's bars span ± this about the midline
const FINISH_GR_FULL_SCALE_DB = 6; // reduction that fills a strip
/* A reading under this is silence: nothing is shown for it. */
const FINISH_SILENCE_LUFS = -70;

/** Where a loudness sits on the card's bar, 0 (floor) … 1 (top). */
export function finishLoudness01(lufs) {
    return Math.min(1, Math.max(0,
        (lufs - FINISH_LUFS_FLOOR) / (FINISH_LUFS_TOP - FINISH_LUFS_FLOOR)));
}

/** The card's head readout: the output's loudness, or nothing in
 * silence (the published `meter`; a slot that is off publishes rest). */
export function finishReadout(meter) {
    if (!meter || !(meter.lufs > FINISH_SILENCE_LUFS)) return '';
    return '−' + Math.abs(meter.lufs).toFixed(1) + ' LUFS';
}

/** What Finish is doing, in words, for the card's tooltip: the gains it
 * is applying now and the delay it adds. */
export function finishSummary(meter, sampleRate) {
    if (!meter) return '';
    const signed = db => (db > 0 ? '+' : db < 0 ? '−' : '') + Math.abs(db).toFixed(1) + ' dB';
    const cut = db => (db > 0.05 ? '−' + db.toFixed(1) + ' dB' : 'none');
    const ms = sampleRate > 0 ? (meter.latency || 0) / sampleRate * 1000 : 0;
    return 'Level ' + signed(meter.level || 0) +
        ' · Glue ' + cut(meter.gr || 0) +
        ' · Limiter ' + cut(meter.limit || 0) +
        ' · ' + ms.toFixed(1) + ' ms delay';
}

/**
 * Finish: the output's loudness against the TARGET (left bar, the
 * target a cream line across it), Tone's five gains about a midline
 * (sub … air), and the two reductions hanging from the top at the right
 * (glue, then the limiter in red).
 */
export function drawFinishViz(canvas, meter, targetLufs) {
    const { ctx, w, h } = fitCard(canvas);
    const m = meter || {};
    const barW = Math.max(8, w * 0.06);
    const stripW = Math.max(5, w * 0.03);
    const toneX = barW + 8;
    const toneW = w - toneX - 2 * stripW - 8;

    // Loudness bar and its target.
    ctx.fillStyle = GRID;
    ctx.fillRect(0, 0, barW, h);
    if (m.lufs > FINISH_SILENCE_LUFS) {
        ctx.fillStyle = AMBER;
        const bh = Math.max(1, finishLoudness01(m.lufs) * h);
        ctx.fillRect(0, h - bh, barW, bh);
    }
    const ty = h - finishLoudness01(targetLufs) * h;
    ctx.strokeStyle = CREAM;
    ctx.lineWidth = 1.5;
    ctx.beginPath();
    ctx.moveTo(0, ty);
    ctx.lineTo(barW + 3, ty);
    ctx.stroke();

    // Tone: one bar per band about the 0 dB midline.
    ctx.strokeStyle = GRID;
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(toneX, h / 2);
    ctx.lineTo(toneX + toneW, h / 2);
    ctx.stroke();
    const tone = Array.isArray(m.tone) ? m.tone : [];
    const bw = toneW / Math.max(1, tone.length);
    ctx.fillStyle = rgbaOf(AMBER, 0.7);
    tone.forEach((db, i) => {
        const frac = Math.max(-1, Math.min(1, (db || 0) / FINISH_TONE_RANGE_DB));
        const bh = Math.abs(frac) * (h / 2 - 2);
        ctx.fillRect(toneX + i * bw + 2, frac >= 0 ? h / 2 - bh : h / 2,
            Math.max(1, bw - 4), Math.max(1, bh));
    });

    // Reductions: glue, then the limiter.
    const strip = (x, db, color) => {
        ctx.fillStyle = GRID;
        ctx.fillRect(x, 0, stripW, h);
        ctx.fillStyle = color;
        ctx.fillRect(x, 0, stripW,
            Math.max(0, Math.min(1, (db || 0) / FINISH_GR_FULL_SCALE_DB)) * h);
    };
    strip(w - 2 * stripW - 2, m.gr, AMBER);
    strip(w - stripW, m.limit, REC);
}

/** Echo: the tap timeline, breathing with the live signal. */
export function drawEchoViz(canvas, taps, peak, horizonS = 4) {
    const { ctx, w, h } = fitCard(canvas);
    ctx.strokeStyle = GRID;
    ctx.beginPath();
    ctx.moveTo(0, h - 1);
    ctx.lineTo(w, h - 1);
    ctx.stroke();
    const breathe = 0.6 + 0.4 * Math.min(1, peak || 0);
    taps.forEach(tap => {
        const x = 4 + (tap.t / horizonS) * (w - 8);
        const bh = Math.max(2, tap.h * breathe * (h - 6));
        ctx.fillStyle = tap.dry ? DIM : tap.side > 0 ? CREAM : AMBER;
        ctx.fillRect(x - 1.5, h - 2 - bh, 3, bh);
        ctx.beginPath();
        ctx.arc(x, h - 2 - bh, 2.5, 0, 2 * Math.PI);
        ctx.fill();
    });
}

/** Reverb: dry pulse + exponential tail scaled by mix, glowing live. */
export function drawReverbViz(canvas, tailS, mix, peak, horizonS = 4) {
    const { ctx, w, h } = fitCard(canvas);
    ctx.strokeStyle = GRID;
    ctx.beginPath();
    ctx.moveTo(0, h - 1);
    ctx.lineTo(w, h - 1);
    ctx.stroke();
    const x0 = 6;
    const glow = 0.45 + 0.55 * Math.min(1, peak || 0);
    // Dry pulse
    ctx.fillStyle = DIM;
    ctx.fillRect(x0 - 1.5, 4, 3, h - 6);
    // Wet tail: y = mix · e^(−3t/T) — sample the curve once, then fill
    // and stroke the same points
    const steps = 72;
    const pts = [];
    for (let i = 0; i <= steps; i++) {
        const t = (i / steps) * horizonS;
        const amp = (mix || 0) * Math.exp(-3 * t / Math.max(0.05, tailS));
        pts.push([x0 + (t / horizonS) * (w - x0 - 4), h - 2 - amp * (h - 8)]);
    }
    ctx.beginPath();
    ctx.moveTo(x0, h - 2);
    pts.forEach(([x, y]) => ctx.lineTo(x, y));
    ctx.lineTo(w - 4, h - 2);
    ctx.closePath();
    ctx.fillStyle = rgbaOf(AMBER, 0.45 * glow);
    ctx.fill();
    ctx.strokeStyle = AMBER;
    ctx.lineWidth = 1.5;
    strokePolyline(ctx, pts);
}
