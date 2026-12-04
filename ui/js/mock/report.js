/**
 * mock/report.js — the report and the Car check (docs/mastering.md §2,
 * §2a; engine src/master_report.cc, AudioEngine::setCarCheck). The mock
 * reads no audio: it answers a report in the engine's shape, chosen by
 * the file's NAME, so a page and its tests can meet every tier —
 *
 *   …clip…  a FAULT   (a peak over full scale, clipped stretches)
 *   …bass…  WARNINGS  (a heavy low end, and what a car does with it)
 *   …quiet… good, and quiet: what the services do with a quiet master
 *   else    good
 *
 * A path ending in `.missing` cannot be read (as mock/import.js).
 */

import { state } from './state.js';

/** The chooser's pick when a test has not set one (setReportPicks). */
const DEFAULT_PICKS = [
    '/music/album/01 Opener.wav',
    '/music/album/02 Bass Heavy.wav',
    '/music/album/03 Clipped.wav',
];

const fileName = path => String(path).split(/[\\/]/).pop();

const service = (name, target, change, text) => ({ name, target, change, text });

/** A reading a good master gives; the archetypes below edit it. */
function goodReport(path) {
    return {
        ok: true,
        name: fileName(path),
        path: String(path),
        format: 'WAV file 24-bit 44.1 kHz stereo',
        sampleRate: 44100, channels: 2, bitDepth: 24, seconds: 184.2,
        integrated: -14.1, momentaryMax: -9.8, shortTermMax: -11.6,
        range: 6.3, truePeak: -1.2, samplePeak: -1.5, peakToLoudness: 12.9,
        dc: 0, clipped: 0, headSilence: 0.02, tailSilence: 0.4, monoLoss: 0.6,
        balanceRead: true,
        // The shape against the reference's median song. As the engine
        // reads it, the middle three of the five average to 0.
        bands: [
            { name: 'sub', db: 0.4 }, { name: 'low', db: -0.3 },
            { name: 'mid', db: -0.1 }, { name: 'presence', db: 0.6 },
            { name: 'air', db: -0.8 },
        ],
        tier: 'good',
        faults: [],
        warnings: [],
        services: [
            service('Spotify', -14, 0.1, 'Spotify (-14 LUFS): turned up 0.1 dB'),
            service('Apple Music', -16, -1.9, 'Apple Music (-16 LUFS): turned down 1.9 dB'),
            service('YouTube', -14, 0, 'YouTube (-14 LUFS): played as is, 0.1 dB quieter than its target'),
        ],
    };
}

/** The report of `path`, by its name's archetype. */
export function mockReport(path) {
    const report = goodReport(path);
    const name = report.name.toLowerCase();
    if (name.includes('clip')) {
        Object.assign(report, {
            integrated: -7.9, truePeak: 0.4, samplePeak: 0, peakToLoudness: 8.3,
            clipped: 12, tier: 'fault',
            faults: [
                { code: 'clipped', text: '12 clipped stretches (samples stuck at full scale)' },
            ],
            // Over full scale is the warning; the clipped samples are the fault.
            warnings: [
                { code: 'clip-peak',
                  text: 'True peak is +0.4 dBTP, over full scale: a player or a lossy encoder may clip it' },
            ],
            services: [
                service('Spotify', -14, -6.1, 'Spotify (-14 LUFS): turned down 6.1 dB'),
                service('Apple Music', -16, -8.1, 'Apple Music (-16 LUFS): turned down 8.1 dB'),
                service('YouTube', -14, -6.1, 'YouTube (-14 LUFS): turned down 6.1 dB'),
            ],
        });
    } else if (name.includes('bass')) {
        Object.assign(report, {
            tier: 'warn',
            bands: [
                { name: 'sub', db: 4.2 }, { name: 'low', db: 1.8 },
                { name: 'mid', db: -0.8 }, { name: 'presence', db: -1.0 },
                { name: 'air', db: -2.9 },
            ],
            // Each band by how far it lies outside the reference's range
            // (engine: master_report kReferenceRange — sub and low to +1.5).
            warnings: [
                { code: 'sub-heavy',
                  text: 'Deep bass (under 80 Hz) is 2.7 dB over the reference\'s heaviest song' },
                { code: 'bass-heavy',
                  text: 'Bass (80-300 Hz) is 0.3 dB over the reference\'s heaviest song' },
                { code: 'car', car: true, text: 'In a car: the deep bass will boom' },
            ],
        });
    } else if (name.includes('quiet')) {
        Object.assign(report, {
            integrated: -20, truePeak: -5, samplePeak: -5.3, peakToLoudness: 15,
            services: [
                service('Spotify', -14, 4, 'Spotify (-14 LUFS): turned up 4.0 dB'),
                service('Apple Music', -16, 4, 'Apple Music (-16 LUFS): may be turned up, at most 4.0 dB'),
                service('YouTube', -14, 0, 'YouTube (-14 LUFS): played as is, 6.0 dB quieter than its target'),
            ],
        });
    }
    return report;
}

/** Engine master_report::reportOfFile: false for a file it cannot read. */
export function getAudioReport(path) {
    const p = String(path || '');
    if (!p || /\.missing$/.test(p)) return false;
    return mockReport(p);
}

/** Engine AudioEngine::lastBounceReport: the last accepted bounce as
 * written; false before one. */
export function getLastBounceReport() {
    return state.lastBounce ? mockReport(reportNameOf(state.lastBounce)) : false;
}

/** The file a mock bounce "wrote": its path, or the chooser's stand-in
 * name when it went through the dialog. */
function reportNameOf(bounce) {
    return /[\\/]/.test(bounce.path) ? bounce.path : '/bounces/bounce.wav';
}

/** The native chooser's answer: the audio paths picked. */
export function chooseAudioForReport() {
    return [...(state.reportPicks || DEFAULT_PICKS)];
}

/** Test hook: what the next chooser answers ([] = cancelled; null
 * restores the default). */
export function setReportPicks(paths) {
    state.reportPicks = paths === null ? null : [...paths];
}

/** Engine AudioEngine::setCarCheck: a listening toggle, published as
 * `carCheck`. Only `true` turns it on (as the bridge reads it). */
export function setCarCheck(on) {
    state.carCheck = on === true;
}
