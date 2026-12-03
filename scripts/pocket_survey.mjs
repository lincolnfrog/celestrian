#!/usr/bin/env node
// Survey a folder of Celestrian projects for the loop regions that were
// chosen out of longer takes (docs/pocket.md: the corpus Pocket's picks
// are held against). Read-only: it parses each project's session.json and
// the headers of its WAVs, and changes nothing.
//
//   node scripts/pocket_survey.mjs <projects folder> [--json <file>]
//
// A UNIT is a thing a region can be chosen from: a group whose direct
// clips are one take (the shape the definer law reads, isOneTakeStack in
// src/engine/definer.cc), or an audio track outside such a group. A unit
// is an EXAMPLE when it stores a region shorter than its take: "chose this
// out of that" — whether or not the region is switched on; the unit says
// which (regionBypassed), and the totals count those switched off. The
// bundle format is the one in src/session_io.h.

import fs from 'node:fs';
import path from 'node:path';

const DRUM_WORDS =
  /\b(drums?|kit|kick|snare|hats?|hi-?hats?|toms?|overheads?|cymbals?|ride|perc(ussion)?)\b/i;
const SHORTER_BY = 0.99; // a region counts as chosen below this share of its take

/** A QTime record ({num, den}) or a bare number, as a number; else null. */
function ratio(value) {
  if (value === undefined || value === null) return null;
  if (typeof value === 'number') return value;
  if (typeof value === 'object' && Number(value.den) !== 0) {
    return Number(value.num) / Number(value.den);
  }
  return null;
}

/** A position in samples: the Q-suffixed key on an island with Q, the bare
 * key (samples as held) on one without. */
function positionSamples(record, key, quantum) {
  if (quantum > 0 && record[`${key}Q`] !== undefined) {
    const inQ = ratio(record[`${key}Q`]);
    return inQ === null ? null : inQ * quantum;
  }
  return record[key] === undefined ? null : Number(record[key]);
}

/** The frames, rate and channels of a WAV, read from its chunk headers. */
function wavInfo(file) {
  let descriptor;
  try {
    descriptor = fs.openSync(file, 'r');
    const header = Buffer.alloc(12);
    fs.readSync(descriptor, header, 0, 12, 0);
    if (header.toString('ascii', 0, 4) !== 'RIFF') return null;
    const size = fs.fstatSync(descriptor).size;
    const chunk = Buffer.alloc(8);
    let offset = 12;
    let blockAlign = 0;
    let sampleRate = 0;
    let channels = 0;
    while (offset + 8 <= size) {
      fs.readSync(descriptor, chunk, 0, 8, offset);
      const id = chunk.toString('ascii', 0, 4);
      const length = chunk.readUInt32LE(4);
      if (id === 'fmt ') {
        const format = Buffer.alloc(16);
        fs.readSync(descriptor, format, 0, 16, offset + 8);
        channels = format.readUInt16LE(2);
        sampleRate = format.readUInt32LE(4);
        blockAlign = format.readUInt16LE(12);
      } else if (id === 'data') {
        if (blockAlign === 0) return null;
        const bytes = Math.min(length, size - offset - 8);
        return { frames: Math.floor(bytes / blockAlign), sampleRate, channels };
      }
      offset += 8 + length + (length % 2);
    }
    return null;
  } catch {
    return null;
  } finally {
    if (descriptor !== undefined) fs.closeSync(descriptor);
  }
}

/** The stored region of a node: its pieces in samples, and its switch. */
function regionOf(record, quantum) {
  const stored = record.segmentsQ ?? record.segments;
  let pieces = [];
  if (Array.isArray(stored) && stored.length >= 2) {
    pieces = stored.map((piece) => [
      positionSamples(piece, 'start', quantum),
      positionSamples(piece, 'end', quantum),
    ]);
  } else {
    for (const [startKey, endKey] of [
      ['windowStart', 'windowEnd'],
      ['loopStart', 'loopEnd'],
    ]) {
      const start = positionSamples(record, startKey, quantum);
      const end = positionSamples(record, endKey, quantum);
      if (start !== null && end !== null && end > start) {
        pieces = [[start, end]];
        break;
      }
    }
  }
  pieces = pieces.filter(([start, end]) => start !== null && end !== null && end > start);
  const length = pieces.reduce((sum, [start, end]) => sum + (end - start), 0);
  return { pieces, length, bypassed: Boolean(record.loopBypassed) };
}

function isAudioClip(record) {
  return record.type === 'clip' && record.contentKind !== 'midi' &&
    record.hasAudio !== false;
}

/** Whether a clip record holds a committed take: a period on an island
 * with Q; where there is none, audio or MIDI events of its own. */
function isCommittedClip(record, quantum) {
  if (record.type !== 'clip') return false;
  const period = ratio(record.periodQ);
  if (quantum > 0 && period !== null) return period > 0;
  return record.hasAudio === true || record.midi !== undefined;
}

function holdsCommittedClip(record, quantum) {
  if (record.type === 'clip') return isCommittedClip(record, quantum);
  return (record.nodes ?? []).some((child) => holdsCommittedClip(child, quantum));
}

/** THE DEFINER STACK'S SHAPE on one stack, as the engine reads it
 * (isOneTakeStack, src/engine/definer.cc): its committed direct clips are
 * one take — two or more, one length, none a one-shot, all at one origin,
 * and that origin the stack's own when the stack is anchored — and no
 * nested stack holds a committed clip. `audioFacts` are the facts of its
 * direct audio clips: an audio take's length is its WAV's. */
function isOneTakeStack(stack, audioFacts, quantum) {
  const framesOf = new Map(audioFacts.map((facts) => [facts.id, facts.frames]));
  const inSamples = (inQ) => Math.round((inQ ?? 0) * Math.max(0, quantum));
  let origin = stack.anchored
    ? Math.round(positionSamples(stack, 'origin', quantum) ?? 0) : null;
  let frames = null;
  let direct = 0;
  for (const child of stack.nodes ?? []) {
    if (child.type !== 'clip') {
      if (holdsCommittedClip(child, quantum)) return false;
      continue;
    }
    if (!isCommittedClip(child, quantum)) continue;
    if (child.periodSource === 'context') return false;
    const childOrigin = inSamples(ratio(child.originQ));
    const childFrames = framesOf.get(child.id) ?? inSamples(ratio(child.periodQ));
    if (direct === 0) {
      if (origin === null) origin = childOrigin;
      frames = childFrames;
    }
    if (childOrigin !== origin || childFrames !== frames) return false;
    direct += 1;
  }
  return direct >= 2;
}

/** One project: its island facts, its units, its unreferenced WAVs. */
function surveyProject(directory) {
  const name = path.basename(directory);
  const sessionFile = path.join(directory, 'session.json');
  if (!fs.existsSync(sessionFile)) return { name, problem: 'no session.json' };
  let bundle;
  try {
    bundle = JSON.parse(fs.readFileSync(sessionFile, 'utf8'));
  } catch (error) {
    return { name, problem: `session.json unreadable (${error.message})` };
  }
  const quantum = Number(bundle.qSamples) || 0;
  const sampleRate = Number(bundle.sampleRate) || 0;
  const root = bundle.root ?? { type: 'stack', name: 'root', nodes: bundle.nodes ?? [] };
  const audioDirectory = path.join(directory, 'audio');
  const referenced = new Set();
  const missing = [];
  const units = [];

  const clipFacts = (record) => {
    const file = path.join(audioDirectory, `${record.id}.wav`);
    referenced.add(`${record.id}.wav`);
    for (let take = 1; take < (Number(record.takes) || 1); take += 1) {
      referenced.add(`${record.id}.take${take}.wav`);
    }
    const wav = fs.existsSync(file) ? wavInfo(file) : null;
    if (!wav) missing.push(record.name ?? record.id);
    const period = ratio(record.periodQ);
    const frames = wav ? wav.frames
      : period !== null && quantum > 0 ? period * quantum : 0;
    // How the clip is heard in its group (session_io.h): its gain (linear),
    // its mute, and its mic alignment — the samples its take is read on by,
    // and a polarity flip (docs/mic_align.md). `company` is how many Qs the
    // loops it was played against take to come round (its context cycle).
    return { id: record.id, name: record.name ?? '', frames,
             file: wav ? path.relative(directory, file) : null,
             rate: wav ? wav.sampleRate : sampleRate, takes: Number(record.takes) || 1,
             gain: record.gain === undefined ? 1 : Number(record.gain),
             muted: Boolean(record.muted), align: Number(record.align) || 0,
             polarity: Boolean(record.polarity),
             company: ratio(record.contextCycleQ) };
  };

  const addUnit = (kind, record, members, trail) => {
    const frames = Math.max(0, ...members.map((member) => member.frames));
    const region = regionOf(record, quantum);
    const rate = members.find((member) => member.rate)?.rate || sampleRate;
    const names = [record.name ?? '', ...members.map((member) => member.name), ...trail];
    units.push({
      project: name, kind, id: record.id, name: record.name ?? '',
      path: trail.join(' / '), tracks: members.length,
      muted: Boolean(record.muted), drums: names.some((text) => DRUM_WORDS.test(text)),
      frames, rate, seconds: rate > 0 ? frames / rate : 0,
      takeQ: quantum > 0 ? frames / quantum : null,
      region: region.pieces, regionFrames: region.length, regionBypassed: region.bypassed,
      chosen: region.length > 0 && frames > 0 && region.length < frames * SHORTER_BY,
      regionUnderAncestor: false,
      alignBypassed: Boolean(record.alignBypass),
      companyQ: members.find((member) => member.company > 0)?.company ?? null,
      members: members.map(({ id, name: memberName, file, gain, muted, align, polarity }) =>
        ({ id, name: memberName, file, gain, muted, align, polarity })),
    });
    return units[units.length - 1];
  };

  const walk = (record, trail, underRegion) => {
    for (const child of record.nodes ?? []) {
      if (child.type === 'stack' || Array.isArray(child.nodes)) {
        const direct = (child.nodes ?? []).filter(isAudioClip).map(clipFacts);
        if (direct.length >= 1 && isOneTakeStack(child, direct, quantum)) {
          addUnit('group', child, direct, trail).regionUnderAncestor = underRegion;
          // A track inside the take with a region of its own is noted, not a unit.
          continue;
        }
        const childRegion = regionOf(child, quantum);
        walk(child, [...trail, child.name ?? ''],
             underRegion || (childRegion.length > 0 && !childRegion.bypassed));
      } else if (isAudioClip(child)) {
        addUnit('track', child, [clipFacts(child)], trail).regionUnderAncestor = underRegion;
      }
    }
  };
  walk(root, [], false);

  let orphanCount = 0;
  let orphanSeconds = 0;
  if (fs.existsSync(audioDirectory)) {
    for (const file of fs.readdirSync(audioDirectory)) {
      if (!file.endsWith('.wav') || referenced.has(file)) continue;
      const wav = wavInfo(path.join(audioDirectory, file));
      orphanCount += 1;
      if (wav && wav.sampleRate > 0) orphanSeconds += wav.frames / wav.sampleRate;
    }
  }
  return {
    name, version: bundle.version ?? 0, quantum, sampleRate,
    quantumSeconds: quantum > 0 && sampleRate > 0 ? quantum / sampleRate : null,
    definer: bundle.definer ?? null, units, missing, orphanCount, orphanSeconds,
  };
}

function describeUnit(unit, quantum) {
  const inQ = (frames) => (quantum > 0 ? `${(frames / quantum).toFixed(3)}Q` : null);
  const length = `${unit.seconds.toFixed(1)}s${quantum > 0 ? ` = ${inQ(unit.frames)}` : ''}`;
  const what = unit.kind === 'group' ? `group x${unit.tracks}` : 'track';
  const flags = [unit.drums ? 'drums' : '', unit.muted ? 'muted' : '',
                 unit.regionUnderAncestor ? 'under a group region' : '']
    .filter(Boolean).join(', ');
  let region = 'no region';
  if (unit.region.length > 0) {
    const seconds = unit.rate > 0 ? unit.regionFrames / unit.rate : 0;
    const start = unit.region[0][0];
    const where = quantum > 0
      ? `${inQ(unit.regionFrames)} from ${inQ(start)}`
      : `${seconds.toFixed(1)}s from ${(start / unit.rate).toFixed(1)}s`;
    region = `${unit.region.length} piece${unit.region.length > 1 ? 's' : ''}, ${where}` +
      ` (${(100 * unit.regionFrames / Math.max(1, unit.frames)).toFixed(0)}% of the take)` +
      (unit.regionBypassed ? ', switched off' : '');
  }
  const mark = unit.chosen ? '*' : ' ';
  return `  ${mark} ${what.padEnd(9)} "${unit.name}"  take ${length}  |  ${region}` +
    (flags ? `  [${flags}]` : '');
}

function main(argv) {
  const jsonAt = argv.indexOf('--json');
  const jsonFile = jsonAt >= 0 ? argv[jsonAt + 1] : null;
  const folder = argv.find((argument, index) =>
    !argument.startsWith('--') && index !== jsonAt + 1);
  if (!folder) {
    console.log('usage: node scripts/pocket_survey.mjs <projects folder> [--json <file>]');
    return 2;
  }
  const projects = fs.readdirSync(folder, { withFileTypes: true })
    .filter((entry) => entry.isDirectory())
    .map((entry) => surveyProject(path.join(folder, entry.name)))
    .sort((a, b) => a.name.localeCompare(b.name));

  for (const project of projects) {
    if (project.problem) {
      console.log(`${project.name}  --  ${project.problem}`);
      continue;
    }
    const grid = project.quantumSeconds
      ? `Q ${project.quantumSeconds.toFixed(2)}s` : 'no Q';
    const notes = [
      project.missing.length ? `${project.missing.length} take(s) without a WAV` : '',
      project.orphanCount
        ? `${project.orphanCount} unreferenced WAV(s), ${project.orphanSeconds.toFixed(0)}s` : '',
    ].filter(Boolean).join('; ');
    console.log(`${project.name}  v${project.version}  ${grid}  ` +
      `${project.units.length} unit(s)${notes ? `  (${notes})` : ''}`);
    for (const unit of project.units) console.log(describeUnit(unit, project.quantum));
  }

  const units = projects.flatMap((project) => project.units ?? []);
  const chosen = units.filter((unit) => unit.chosen);
  const count = (list, test) => list.filter(test).length;
  console.log('\n--- totals ---');
  console.log(`projects: ${projects.length} ` +
    `(${count(projects, (project) => project.problem)} unreadable)`);
  console.log(`units: ${units.length} (${count(units, (unit) => unit.drums)} drums)`);
  console.log(`examples (* = a region shorter than its take): ${chosen.length} ` +
    `(${count(chosen, (unit) => unit.drums)} drums, ` +
    `${count(chosen, (unit) => unit.kind === 'group')} groups, ` +
    `${count(chosen, (unit) => unit.region.length > 1)} spliced, ` +
    `${count(chosen, (unit) => unit.regionBypassed)} switched off)`);
  console.log(`unreferenced WAVs: ` +
    `${projects.reduce((sum, project) => sum + (project.orphanCount ?? 0), 0)}`);

  if (jsonFile) {
    fs.writeFileSync(jsonFile, JSON.stringify({ folder: path.resolve(folder), projects }, null, 1));
    console.log(`\nwrote ${jsonFile}`);
  }
  return 0;
}

process.exit(main(process.argv.slice(2)));
