/**
 * Lane construction: the per-lane row (rail + body; its region panel
 * mounts in the edit bar) built once per lane id;
 * patchRail/patchLaneBody keep it current in place.
 * Also the inline rename editor (the one piece of rail chrome that
 * must survive the 50ms patch tick).
 */

import { ctx } from './context.js';
import { el, setText, parseDropIds } from './sv_util.js';
import { dragHasFiles, dropFrameQ } from '../import_drop.js';
import { selection, clearSelection, toggleSelect, selectOnly } from './selection.js';
import { buildGainDial, buildPanDial } from './dials.js';
import { buildRegionPanel } from './region_panel.js';
import { toggleInputMenu } from './input_menu.js';
import { toggleTakeMenu } from './take_menu.js';
import { toggleAlignPanel } from './align_panel.js';
import { togglePocketPanel } from './pocket_panel.js';
import { openCreationMenu } from './creation_menu.js';
import { buildFxRow } from './fx_row.js';
import { buildSeqGrid } from './seq_grid.js';

/* A double-click whose first press selected the lane is the selection's,
 * not a cut: its dblclick lands within this long of that press (ms). */
const SELECT_DBLCLICK_MS = 600;

/**
 * Build one lane row for the vm lane: synthetic fx/add rows get their
 * own shapes; clips and groups get the two-line rail (name row on top;
 * controls + status below — nothing ever competes with the name for
 * width), the body, and the region panel (mounted in the edit bar).
 * Wired once; all state patches in
 * patchRail / patchLaneBody.
 */
export function buildLane(lane) {
    const row = el('div', 'lane', { id: 'lane-' + lane.id });
    row.dataset.id = lane.id;
    row.dataset.kind = lane.kind;

    // Synthetic effects-panel row (built once; values patch in place)
    if (lane.kind === 'fx') return buildFxRow(row, lane);

    // Synthetic SEQUENCER GRID row (docs/sequencer.md §9 S15 — the
    // fx-row expansion pattern; content renders in patchSeqGrid)
    if (lane.kind === 'seq') return buildSeqGrid(row, lane);

    // Synthetic add-track row at the bottom of an open group. The +
    // opens the creation menu (template picker, Q17) targeting this
    // group — click-click on the default row is still one verb.
    if (lane.kind === 'add') {
        row.classList.add('lane-add');
        row.dataset.depth = String(Math.min(lane.depth, 2));
        const spacer = document.createElement('div');
        const btn = el('button', 'add-track-row-btn', {
            textContent: '+ Add track',
            title: 'Add a track to this group — templates on the menu' });
        btn.addEventListener('click', e => openCreationMenu(e, lane.groupId));
        row.append(spacer, btn);
        return row;
    }

    // Rail = two rows: the name owns the top line; controls + status own
    // the bottom line. Nothing ever competes with the name for width.
    const rail = el('div', 'lane-rail');

    // GROUPING BY DRAG: grouping is a post-hoc gesture, not an upfront
    // decision — drag one track's rail onto another's. Clip target →
    // the two combine into a new group (undoable); group target → the
    // dragged track moves inside. Nested groups fall out (a drop onto a
    // track that lives in a group combines in place).
    rail.draggable = true;
    // Click = select (buttons, inputs, and the pan dial keep their own
    // verbs — a dial drag ends in a click on the rail, which would
    // otherwise select the lane on every pan tweak).
    rail.addEventListener('click', e => {
        if (e.target.closest('button, input, .pan-dial, .gain-dial')) return;
        toggleSelect(row, e.metaKey || e.ctrlKey || e.shiftKey);
    });
    rail.addEventListener('dragstart', e => {
        if (row._renaming) { e.preventDefault(); return; }
        // Dragging a SELECTED rail carries the whole selection.
        const ids = selection.has(row._lane.id) && selection.size > 1
            ? [...selection] : [row._lane.id];
        e.dataTransfer.setData('text/plain', JSON.stringify(ids));
        e.dataTransfer.effectAllowed = 'move';
        rail.classList.add('dragging');
    });
    rail.addEventListener('dragend', () => rail.classList.remove('dragging'));
    rail.addEventListener('dragover', e => {
        e.preventDefault();  // allow drop
        e.dataTransfer.dropEffect = 'move';
        rail.classList.add('drop-target');
    });
    rail.addEventListener('dragleave', () => rail.classList.remove('drop-target'));
    rail.addEventListener('drop', e => {
        e.preventDefault();
        rail.classList.remove('drop-target');
        let ids = parseDropIds(e);
        if (!ids) return;
        const target = row._lane;
        ids = ids.filter(id => id && id !== target.id);
        if (!ids.length) return;
        clearSelection();
        ctx.cb.onDropLane(ids, target);
    });

    const head = el('div', 'rail-head');
    if (lane.kind === 'group') {
        const fold = el('button', 'fold-btn', {
            title: 'Fold/unfold (display only — sound never changes)' });
        fold.addEventListener('click', () => ctx.cb.onFold(lane.id));
        head.appendChild(fold);
    }
    const name = el('div', 'rail-name', { title: 'Double-click to rename' });
    name.addEventListener('dblclick', () => beginRename(row));
    head.appendChild(name);
    // Status word lives on the name row, right-aligned — it never
    // competes with the buttons row for width
    head.appendChild(el('span', 'rail-status armed-word mono'));
    // THE Q LAMP: while the island's tempo is provisional, the track
    // that defines it says so — LIT (the badge retires when the next take
    // locks it). On any other track that could take Q it is an UNLIT
    // lamp, shown on rail hover: click it to HAND Q to this track (Q22).
    // A LAMP, not a word: fixed-size, so it can never truncate on a
    // crowded rail; the tooltip carries the explanation (patchRail).
    const tempo = el('button', 'tempo-chip mono', { textContent: 'Q' });
    tempo.style.display = 'none';
    tempo.addEventListener('click', () => {
        const l = row._lane;
        if (!l || !l.canDefine || !ctx.cb.onSetDefiner) return;
        // Handing Q opens the track's trim view — its brackets set Q, and
        // handles show on the selected track only: select it too.
        selectOnly(l.id);
        ctx.cb.onSetDefiner(l.id);
    });
    head.appendChild(tempo);
    if (lane.kind === 'group') {
        // Ungroup: children move up to this group's slot; the shell
        // deletes. The inverse of drag-to-group, one hover away.
        const ungroup = el('button', 'rail-btn ungroup-btn', {
            textContent: '⤒',
            title: 'Ungroup — move the tracks up and remove the group' });
        ungroup.addEventListener('click', () => ctx.cb.onUngroup(lane.id));
        head.appendChild(ungroup);
    }
    // Delete — top-right of the rail (card-close position); the flexing
    // name yields the room, so it never overflows the button row. No
    // confirm: undo is the safety net (⌘Z). Disabled mid-take (the engine
    // refuses to delete an armed/capturing take — cancel is that verb).
    const del = el('button', 'rail-btn delete-btn', {
        textContent: '✕', title: 'Delete (⌘Z to undo)' });
    del.addEventListener('click', () => ctx.cb.onDelete && ctx.cb.onDelete(lane.id));
    // The HEAD row also carries the period-source toggle, the take chip
    // and the gain + pan dials (the flexing name yields the room; the
    // foot's button row is already at the rail's width).
    // Period-source toggle (Q5), clips AND groups: ↺ = loops at its own
    // length; 1× = one-shot (sounds once per context cycle at its
    // origin, then rests). A musical fact — undoable engine-side.
    {
        const ps = el('button', 'rail-btn oneshot-btn mono');
        ps.addEventListener('click', () => {
            const l = row._lane;
            if (l) ctx.cb.onSetPeriodSource(l.id, l.oneShot ? 'own' : 'context');
        });
        head.appendChild(ps);
    }
    // The TAKE chip (docs/takes.md), clips only: `T<active>/<n>`, quiet
    // with one take. Click opens the take list; in comp mode the click
    // closes the editor (the chip is the exit).
    if (lane.kind === 'clip') {
        const takeBtn = el('button', 'rail-btn take-btn mono quiet',
            { textContent: 'T1', title: 'Takes' });
        takeBtn.style.display = 'none';
        takeBtn.addEventListener('click', () => {
            const l = row._lane;
            if (l && l.compMode) ctx.cb.onCompMode(l.id, false);
            else toggleTakeMenu(row);
        });
        head.appendChild(takeBtn);
        // A mic's own alignment figure is a BADGE on its take tile
        // (lane_body.js patchAlignBadge), not a head chip: an indented
        // rail has no room left for one.
    }
    head.appendChild(buildGainDial(row));
    head.appendChild(buildPanDial(row));
    head.appendChild(del);
    rail.appendChild(head);

    const foot = el('div', 'rail-foot');
    foot.appendChild(el('div', 'rail-sub mono'));

    // Arm: on clips it starts/stops the take; on groups it arms every
    // ARMABLE child (Q7 — arm targets emptiness). A STATE TOGGLE, not a
    // record button — the transport's red circle is the one record
    // verb. State is set in patchRail; the click hands the current lane
    // back to the app.
    const arm = el('button', 'rail-btn arm-btn', {
        title: 'Record into this track. While recording: stop — the take '
            + 'fits the loop it plays with; ⌥-click stops at the next Q '
            + 'even if the loop grows' });
    arm.addEventListener('click', ev => ctx.cb.onArm(row._lane, { free: ev.altKey }));

    const mute = el('button', 'rail-btn mute-btn', {
        textContent: 'M', title: 'Mute' });
    mute.addEventListener('click', () => ctx.cb.onMute(lane.id));
    const solo = el('button', 'rail-btn solo-btn', {
        textContent: 'S', title: 'Solo' });
    solo.addEventListener('click', () => ctx.cb.onSolo(lane.id));
    foot.append(arm, mute, solo);

    // Effects rack toggle — every lane (fractal: a stack's rack shapes
    // the summed group). Chip shows the enabled count at rest.
    const fx = el('button', 'rail-btn fx-btn mono', {
        textContent: 'fx',
        title: 'Effects: EQ · Compressor · Echo · Reverb · Finish' });
    fx.addEventListener('click', () => ctx.cb.onToggleFx(lane.id));
    foot.appendChild(fx);

    // THE SEQUENCER chip (docs/sequencer.md §9 S15) — stacks only: the
    // ONE control, expanded from the rail like the fx row. Rows =
    // children, columns = steps, pads = gates.
    if (lane.kind === 'group') {
        const seq = el('button', 'rail-btn seq-btn mono', {
            textContent: 'seq',
            title: 'Sequencer: gate this group’s tracks over steps ' +
                   '(the song grid)' });
        seq.addEventListener('click', () => ctx.cb.onToggleSeqGrid(lane.id));
        foot.appendChild(seq);
        // THE GROUP'S ALIGN CHIP (docs/mic_align.md §7): the kit's mic
        // alignment — `align` with none stored, lit `aligned` with one,
        // struck while bypassed. Click opens the align panel (state in
        // patchRail).
        const alignBtn = el('button', 'rail-btn align-btn mono', {
            textContent: 'align',
            title: 'Mic alignment: pull every mic of this kit onto the one ' +
                   'that heard it first' });
        alignBtn.addEventListener('click', () => toggleAlignPanel(row));
        foot.appendChild(alignBtn);
    }

    // Recording input picker — clips only (Q7: group record captures
    // each child from ITS OWN input; a group has no input of its own)
    if (lane.kind === 'clip') {
        const input = el('button', 'rail-btn input-btn mono', {
            title: 'Recording input — click to choose' });
        input.addEventListener('click', () => toggleInputMenu(row));
        foot.appendChild(input);
        // Software input monitoring (Q20): hear this track's input
        // through its rack, gain and pan. Off by default (most
        // interfaces monitor directly); like solo, not undoable. The
        // tooltip carries the calibrated round trip (patchRail).
        const mon = el('button', 'rail-btn mon-btn mono', {
            textContent: 'mon', title: 'monitor input · not calibrated' });
        mon.addEventListener('click', () => {
            const l = row._lane;
            if (l) ctx.cb.onMonitor(l.id, !l.monitor);
        });
        foot.appendChild(mon);
    }

    // THE POCKET CHIP (docs/pocket.md §5): any group or track. Lit = pick
    // the best loop by itself when a long take lands; click for the menu
    // (Pick now, the Length). State in patchRail.
    if (lane.kind === 'group' || lane.kind === 'clip') {
        // A glyph, at a plain chip's width: a group's rail has no room
        // for a word beside seq, align and its ＋.
        const pocket = el('button', 'rail-btn pocket-btn', {
            textContent: '◎',
            title: 'Pocket: pick the best loop out of a long take' });
        pocket.addEventListener('click', () => togglePocketPanel(row));
        foot.appendChild(pocket);
    }

    if (lane.kind === 'group') {
        const add = el('button', 'rail-btn add-clip-btn', {
            textContent: '+',
            title: 'Add a track to this group — templates on the menu' });
        // Q17: the + opens the creation menu targeting this group.
        add.addEventListener('click', e => openCreationMenu(e, lane.id));
        foot.appendChild(add);
    }

    rail.appendChild(foot);
    // THE TRIM TICK (docs/master_bus.md §3): a bar on the rail's edge
    // that grows while the parent's Finish trims this track's peaks.
    // Out of the flow: it takes no room from the rail's two rows.
    rail.appendChild(el('div', 'rail-trim'));

    const body = el('div', 'lane-body');

    // AUDIO FILE IMPORT (docs/import.md): an OS file dropped on the
    // lane body becomes a take at the Q the pointer is over — the x
    // maps through the lane's frame (body._cycleQ, patchLaneBody).
    // Rail drags carry no files and pass by untouched.
    body.addEventListener('dragover', e => {
        if (!dragHasFiles(e.dataTransfer)) return;
        e.preventDefault();
        e.dataTransfer.dropEffect = 'copy';
        body.classList.add('drop-file');
    });
    body.addEventListener('dragleave', () => body.classList.remove('drop-file'));
    body.addEventListener('drop', e => {
        if (!dragHasFiles(e.dataTransfer)) return;
        e.preventDefault();
        body.classList.remove('drop-file');
        const l = row._lane;
        if (!l || !ctx.cb.onImportDrop) return;
        const r = body.getBoundingClientRect();
        const q = dropFrameQ(r.width > 0 ? (e.clientX - r.left) / r.width : 0,
                             body._cycleQ || 0);
        ctx.cb.onImportDrop(l.id, q, Array.from(e.dataTransfer.files || []));
    });

    // HANDLES ON THE SELECTED TRACK ONLY (loop_selection.md §15): an
    // unselected lane's loop section shows how the loop aligns with the
    // song — its ↺ and splices draw as marks — and is NOT an edit
    // surface. A press on it SELECTS the track and does nothing else
    // (captured before any handle, band or cut sees it). Its chip keeps
    // its click (a readout and a switch, not a handle). The press's
    // double-click never cuts: the lane was not selected when it began.
    body.addEventListener('pointerdown', e => {
        const l = row._lane;
        if (e.button !== 0 || !l || selection.has(l.id)) return;
        toggleSelect(row, e.metaKey || e.ctrlKey || e.shiftKey);
        row._selectPressAt = e.timeStamp;
        // Readouts keep their press: the window chip's switch, and a
        // mic's alignment badge (it opens the kit's align panel).
        if (e.target.closest('.win-chip.toggle, .align-badge')) return;
        e.preventDefault();
        e.stopPropagation();
    }, true);
    // …and its handles' right-click verbs (a cut's heal) never run.
    body.addEventListener('contextmenu', e => {
        const l = row._lane;
        if (l && !selection.has(l.id)) e.stopPropagation();
    }, true);
    body.addEventListener('dblclick', e => {
        const at = row._selectPressAt;
        row._selectPressAt = undefined;  // it owns ONE double-click at most
        if (!(e.timeStamp - (at ?? -Infinity) < SELECT_DBLCLICK_MS)) return;
        e.preventDefault();
        e.stopPropagation();
    }, true);

    row.append(rail, body);
    buildRegionPanel(row);
    return row;
}

/* ---------- inline rename ----------
 *
 * The editor must survive the 50ms patch tick: patchRail skips the name
 * write while `row._renaming` is set, so typing is never clobbered by a
 * poll. Commit goes through cb.onRename (renameNode on the bridge); the
 * next poll patches the settled name back into the display div.
 */
function beginRename(row) {
    if (row._renaming) return;
    const lane = row._lane;
    if (!lane) return;
    row._renaming = true;

    const name = row.querySelector('.rail-name');
    const input = el('input', 'rail-name-input', { type: 'text' });
    input.value = lane.name;
    input.maxLength = 64;
    name.style.display = 'none';
    name.after(input);
    input.focus();
    input.select();

    let done = false; // Enter → commit → remove() fires blur: run once
    const finish = commit => {
        if (done) return;
        done = true;
        const next = input.value.trim();
        input.remove();
        name.style.display = '';
        row._renaming = false;
        if (commit && next && next !== lane.name) {
            setText(name, next); // optimistic; the poll confirms
            ctx.cb.onRename(lane.id, next);
        }
    };
    input.addEventListener('keydown', e => {
        e.stopPropagation(); // space must not reach the transport toggle
        if (e.key === 'Enter') finish(true);
        else if (e.key === 'Escape') finish(false);
    });
    input.addEventListener('blur', () => finish(true));
}
