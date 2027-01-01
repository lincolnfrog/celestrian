/**
 * The report (docs/mastering.md §2, §2a): what the offline meter read
 * of a piece of audio — a bounce just made, or files picked from disk —
 * as one card each, with its three-tier verdict:
 *
 *   fault   red    it damages the sound or gets the file refused
 *   warn    amber  it is not great (one line is the Car's)
 *   good    green  nothing to say
 *
 * and, as plain information, what each service will do to the level.
 * The engine reads and judges (src/master_report.cc); this module only
 * shows what it answered — the words of a finding are the engine's.
 *
 * The panel stays up until it is closed (✕ or Escape): a report is
 * read while the transport, the Car button and the faders are used.
 */

import { el, setText } from './session_view/sv_util.js';
import { registerKey, SCOPE, ANY_MODIFIERS } from './keys.js';
import { NO_ANSWER } from './shell_io.js';

/** A tier, in the words the card and the status line use. */
export function tierWords(tier) {
    return tier === 'fault' ? 'do not upload'
        : tier === 'warn' ? 'not great'
        : tier === 'good' ? 'good'
        : 'not read';
}

/** A level with a typographic minus and its unit: −14.1 LUFS. */
export function level(value, unit, places = 1) {
    if (typeof value !== 'number' || !Number.isFinite(value)) return '—';
    const text = Math.abs(value).toFixed(places);
    return (value < 0 && Number(text) !== 0 ? '−' : '') + text + (unit ? ' ' + unit : '');
}

/** A signed level: +4.2 / −0.8 / 0.0. */
export function signed(value, places = 1) {
    if (typeof value !== 'number' || !Number.isFinite(value)) return '—';
    const text = Math.abs(value).toFixed(places);
    if (Number(text) === 0) return text;
    return (value < 0 ? '−' : '+') + text;
}

/** Seconds as m:ss. */
export function duration(seconds) {
    const s = Math.max(0, Math.round(Number(seconds) || 0));
    return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0');
}

/** Was the piece read at all? (An unreadable file answers false; a
 * silent or too-short one answers a report whose tier is 'unread'.) */
const isReport = r => !!r && typeof r === 'object' && r.ok === true;

/** What the engine answers for a loudness it could not read (dsp/loudness.h
 * kSilenceLufs). A clipped file too short to gate is a fault and still
 * unread, so the tier cannot tell. */
const SILENCE_LUFS = -120;

/** The card's row of numbers, loudness first. Empty for a report whose
 * loudness was not read. */
export function reportNumbers(report) {
    if (!isReport(report) || !(report.integrated > SILENCE_LUFS)) return [];
    return [
        { key: 'integrated', text: level(report.integrated, 'LUFS'),
          title: 'Integrated loudness (ITU-R BS.1770)' },
        { key: 'truePeak', text: level(report.truePeak, 'dBTP'),
          title: 'True peak: the highest the signal goes between the samples' },
        { key: 'range', text: 'range ' + level(report.range, 'LU'),
          title: 'Loudness range: how far the quiet parts sit under the loud ones' },
        { key: 'peakToLoudness', text: 'peaks ' + signed(report.peakToLoudness) + ' dB',
          title: 'How far the peaks stand over the loudness — the room punch lives in' },
    ];
}

/** The status line for a batch of reports: how many of each tier, the
 * worst first. `unreadable` counts files that could not be opened. */
export function reportsLine(reports, unreadable = 0) {
    const count = tier => reports.filter(r => isReport(r) && r.tier === tier).length;
    const parts = [
        [count('fault'), 'do not upload'],
        [count('warn'), 'not great'],
        [count('good'), 'good'],
        [count('unread') + unreadable, 'not read'],
    ].filter(([n]) => n > 0).map(([n, words]) => `${n} ${words}`);
    return parts.length ? 'Report: ' + parts.join(', ') : 'Report: nothing to read';
}

/** The status line once a bounce's report is in. */
export function bounceReportLine(report) {
    if (!isReport(report)) return 'Bounced';
    const faults = (report.faults || []).length, warnings = (report.warnings || []).length;
    const plural = (n, word) => `${n} ${word}${n === 1 ? '' : 's'}`;
    if (report.tier === 'fault') return `Bounced — do not upload: ${plural(faults, 'fault')}`;
    if (report.tier === 'warn') return `Bounced — not great: ${plural(warnings, 'warning')}`;
    if (report.tier === 'good') return 'Bounced — good';
    return 'Bounced — too quiet or too short to read';
}

/** The file name of a path, for a file that could not be read. */
const nameOf = path => String(path || '').split(/[\\/]/).pop();

/**
 * One report as a card. `report` is the engine's answer; `path` names
 * the file when the answer is not a report (it could not be read).
 */
export function buildReportCard(report, path = '') {
    const read = isReport(report);
    const tier = read ? report.tier : 'unread';
    const card = el('div', 'rp-card tier-' + tier);
    card.dataset.tier = tier;
    card.dataset.name = read ? report.name : nameOf(path);

    const head = el('div', 'rp-head');
    head.append(
        el('span', 'rp-lamp'),
        el('span', 'rp-name', { textContent: card.dataset.name || 'audio' }),
        el('span', 'rp-tier mono', { textContent: tierWords(tier) }));
    card.appendChild(head);

    if (!read) {
        card.appendChild(el('div', 'rp-finding', {
            textContent: 'Could not be read (WAV, AIFF and FLAC are)' }));
        return card;
    }

    const numbers = reportNumbers(report);
    if (numbers.length) {
        const row = el('div', 'rp-nums mono');
        numbers.forEach(n => {
            const cell = el('span', 'rp-num', { textContent: n.text, title: n.title });
            cell.dataset.key = n.key;
            row.appendChild(cell);
        });
        card.appendChild(row);
    } else {
        card.appendChild(el('div', 'rp-finding', {
            textContent: 'Too quiet or too short to read a loudness from' }));
    }
    card.appendChild(el('div', 'rp-format mono', {
        textContent: [report.format, duration(report.seconds)].filter(Boolean).join(' · ') }));

    // The balance: the piece's tonal SHAPE against the reference
    // album's median song (docs/mastering.md §2a). No band is the
    // yardstick — the mids are a bar like the others. A bar up is more
    // of that band than the reference has, down is less.
    if (report.balanceRead && Array.isArray(report.bands) && numbers.length) {
        const balance = el('div', 'rp-balance mono', {
            title: 'Tonal shape against the reference album: ' +
                   'up = more of that band than the reference has, down = less' });
        report.bands.forEach(band => {
            const cell = el('span', 'rp-band');
            cell.dataset.band = band.name;
            const bar = el('i', 'rp-bar');
            const db = Number(band.db) || 0;
            const frac = Math.max(-1, Math.min(1, db / BALANCE_FULL_DB));
            bar.style.height = (Math.abs(frac) * 50).toFixed(1) + '%';
            bar.classList.toggle('down', frac < 0);
            const well = el('span', 'rp-well');
            well.appendChild(bar);
            cell.append(well,
                el('span', 'rp-band-name', { textContent: band.name }),
                el('span', 'rp-band-db', { textContent: signed(db) }));
            balance.appendChild(cell);
        });
        card.appendChild(balance);
    }

    const findings = el('div', 'rp-findings');
    (report.faults || []).forEach(f => {
        const line = el('div', 'rp-finding fault', { textContent: f.text });
        line.dataset.code = f.code;
        findings.appendChild(line);
    });
    (report.warnings || []).forEach(w => {
        const line = el('div', 'rp-finding warn' + (w.car ? ' car' : ''),
            { textContent: w.text });
        line.dataset.code = w.code;
        findings.appendChild(line);
    });
    if (findings.children.length) card.appendChild(findings);

    if ((report.services || []).length) {
        const services = el('div', 'rp-services mono');
        report.services.forEach(s => {
            const line = el('div', 'rp-service', { textContent: s.text });
            line.dataset.service = s.name;
            services.appendChild(line);
        });
        card.appendChild(services);
    }
    return card;
}

/* A band this far off the balance fills its half of the bar's well. */
const BALANCE_FULL_DB = 6;

/**
 * @param {object} deps
 * @param {object} deps.io  createShellIo's io
 * @param {?Element} [deps.panel]  the panel's element (#report-panel)
 */
export function createReportPanel({ io, panel = null }) {
    const { callNative, setLogLine } = io;
    let host = panel;
    let list = null, count = null;
    // Which reading the panel shows. A newer one takes the panel over, and
    // the older one stops at its next answer (reportOn).
    let shown = 0;

    const isOpen = () => !!host && host.classList.contains('open');
    let reading = false;
    /** Closing the panel also ends the reading it was for. */
    const close = () => {
        if (host) host.classList.remove('open');
        if (!reading) return;
        reading = false;
        shown++;
        setLogLine('Report stopped');
    };

    /** Build the panel's frame once: the head, the cards' list, the
     * note on what the warnings are judged against. */
    function init() {
        host = host || document.getElementById('report-panel');
        if (!host) return;
        host.textContent = '';
        const head = el('div', 'rp-panel-head');
        count = el('span', 'rp-count mono');
        const shut = el('button', 'rp-close', { textContent: '✕', title: 'Close the report (Esc)' });
        shut.addEventListener('click', close);
        head.append(el('span', 'rp-title', { textContent: 'Report' }), count, shut);
        list = el('div', 'rp-list');
        const note = el('div', 'rp-note', {
            textContent: 'Balance and range are judged against the reference album: ' +
                'a band warns when it lies outside the range its songs span. ' +
                'Trust your ears over an amber line.' });
        host.append(head, list, note);
        registerKey({
            key: 'Escape', scope: SCOPE.PANEL, ignore: ANY_MODIFIERS,
            whileTyping: true, when: isOpen, handler: close,
        });
    }

    /** Empty the panel and open it, `expected` cards to come. Answers the
     * number this reading goes by. */
    function begin(expected) {
        const mine = ++shown;
        reading = false;
        if (!host || !list) return mine;
        list.textContent = '';
        setText(count, expected > 1 ? `0 / ${expected}` : '');
        host.classList.add('open');
        return mine;
    }

    /** Add one card (the newest last). */
    function add(report, path, expected) {
        if (!list) return;
        list.appendChild(buildReportCard(report, path));
        if (expected > 1) setText(count, `${list.children.length} / ${expected}`);
    }

    /** Show `reports` (already read), replacing what was shown. */
    function show(reports) {
        begin(reports.length);
        reports.forEach(r => add(r, r && r.path, reports.length));
    }

    /**
     * Read each of `paths` and show its card as it arrives. Says how
     * the batch went. A lost call ends the batch (NO_ANSWER), and so,
     * silently, does a newer reading: the panel and the line are its.
     */
    async function reportOn(paths) {
        const mine = begin(paths.length);
        const reports = [];
        let unreadable = 0;
        reading = true;
        for (let i = 0; i < paths.length; i++) {
            setLogLine(`Reading ${i + 1} of ${paths.length}: ${nameOf(paths[i])}`);
            const report = await callNative('getAudioReport', paths[i]);
            if (shown !== mine) return reports;
            if (report === null) {
                reading = false;
                setLogLine(NO_ANSWER);
                return reports;
            }
            if (isReport(report)) reports.push(report); else unreadable++;
            add(report, paths[i], paths.length);
        }
        reading = false;
        setLogLine(reportsLine(reports, unreadable));
        return reports;
    }

    /** The menu's "Loudness report…": the native chooser (files and
     * folders), then a card per audio file. */
    async function reportWithDialog() {
        const paths = await callNative('chooseAudioForReport');
        if (paths === null) { setLogLine(NO_ANSWER); return []; }
        if (!Array.isArray(paths) || !paths.length) {
            setLogLine('Report cancelled — or no audio files there (WAV, AIFF, FLAC)');
            return [];
        }
        return reportOn(paths);
    }

    /** After a bounce that answered true: its report, and the line that
     * says how the file came out. A bounce with no report keeps its
     * plain "Bounced". */
    async function showLastBounce() {
        const report = await callNative('getLastBounceReport');
        if (!isReport(report)) return null;
        show([report]);
        setLogLine(bounceReportLine(report));
        return report;
    }

    return { init, show, reportOn, reportWithDialog, showLastBounce, close, isOpen };
}
