/**
 * THE POCKET VERDICT on the status line (docs/pocket.md §3.7): a pick
 * that lands by itself — a moment after a long take settles — or a
 * refusal it met says so in one sentence, the engine's. Each node's
 * published `pocket.verdict` is noted per poll; a new one is written.
 * The first poll only notes (a session opened is not news).
 */

const seen = new Map();
let primed = false;

/** A verdict a verb has already written (lane_verbs.js onPocketPick):
 * noted, so the next poll does not write it again. */
export function notePocketVerdict(id, verdict) {
    seen.set(id, verdict || '');
}

/** Note the verdicts of `nodesById` (id → published node); write each
 * that changed since the last poll through `say`. */
export function notePocketVerdicts(nodesById, say) {
    for (const [id, node] of nodesById) {
        const verdict = (node.pocket && node.pocket.verdict) || '';
        if (primed && verdict && verdict !== (seen.get(id) || '')) say(verdict);
        seen.set(id, verdict);
    }
    primed = true;
}
