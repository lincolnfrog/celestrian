/**
 * HTTP bridge — the REAL engine over the wire. Two servers speak it:
 *
 *   - the headless engine server (src/headless/headless_main.cc;
 *     docs/test_harness.md "Engine e2e"): the bridge table as
 *     `POST /call`, plus a `POST /control` surface for the test clock
 *     (pause / advance / input / the audible-truth probe). `?engine=true`
 *     selects it in backend.js, and Playwright talks to the engine
 *     through `window.__celestrianTest.engine`.
 *   - the app's BROWSER UI (src/browser_ui.h; docs/ui.md "Browser UI"):
 *     the app's own table, the window verbs included, as `POST /call`
 *     only. `?bridge=http&token=…` selects it; every call carries the
 *     token, and a heartbeat poll (protocol.js QUIET_POLLS) left
 *     unanswered for HEARTBEAT_TIMEOUT_MS answers null, as on the
 *     WebView bridge (bridge.js).
 *
 * Same contract as bridge.js: callNative never rejects — any transport
 * failure resolves to `null`.
 */

import { QUIET_POLLS, READ_METHODS } from './protocol.js';

const pageParams = new URLSearchParams(
    typeof window !== 'undefined' ? window.location.search : '');
// The browser UI's launch token; null on the headless server.
const TOKEN = pageParams.get('token');
const HEARTBEAT_TIMEOUT_MS = 1000;

/** How many times a request that may be sent again is sent again. */
const READ_RETRIES = 2;
const RETRY_BACKOFF_MS = 50;

/**
 * POST `body` and answer the response's JSON. A dropped connection (the
 * server busy with a long render) is sent again up to `retries` times —
 * which is safe only for a request that changes nothing: a request that
 * reached the server before its answer was lost would apply twice.
 */
async function post(path, body, retries = 0, timeoutMs = 0) {
    const headers = { 'Content-Type': 'application/json' };
    if (TOKEN) headers['X-Celestrian-Token'] = TOKEN;
    for (let attempt = 0; ; attempt++) {
        try {
            const r = await fetch(path, {
                method: 'POST',
                headers,
                body: JSON.stringify(body),
                signal: timeoutMs > 0 ? AbortSignal.timeout(timeoutMs) : undefined,
            });
            if (!r.ok) throw new Error(`${path}: HTTP ${r.status}`);
            return r.json();
        } catch (e) {
            if (attempt >= retries) throw e;
            await new Promise(res => setTimeout(res, RETRY_BACKOFF_MS * (attempt + 1)));
        }
    }
}

/** A query (protocol.js `read`) is asked again when its answer is lost;
 * a verb is sent ONCE, and a lost one answers `null` — the caller's
 * "the engine did not answer". */
export async function callNative(name, ...args) {
    try {
        const res = await post('/call', { name, args },
            READ_METHODS.has(name) ? READ_RETRIES : 0,
            TOKEN && QUIET_POLLS.has(name) ? HEARTBEAT_TIMEOUT_MS : 0);
        return res && res.result !== undefined ? res.result : null;
    } catch (e) {
        console.warn(`[EngineBridge] ${name} failed: ${e.message}`);
        return null;
    }
}

export function log(m) {
    console.log('[Celestrian] ' + m);
    callNative('nativeLog', m);
}

/** The control ops that leave the engine the same when sent twice. The
 * others move the clock (`advance`, `listen`, `truth`). */
const REPEATABLE_CONTROL = new Set(['status', 'pause', 'resume', 'input', 'reset']);

/** The headless server's test surface: `control('advance', {samples})`,
 * `control('pause')`, `control('resume')`, `control('input', {kind,
 * freq})`, `control('status')`, `control('truth')`, `control('reset')`.
 * Unlike callNative it rejects when the server cannot be reached. */
export async function control(op, params = {}) {
    return post('/control', { op, ...params },
        REPEATABLE_CONTROL.has(op) ? READ_RETRIES : 0);
}
