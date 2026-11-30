// Turns the events.tsv files of anim-capture runs (probes.tsv) into the test fixture: one record per captured call of
// anim_buildBoneMatrices (actor_computeBones or anim_updateInstance), with the run-time inputs that it read and one
// hash per bone matrix that it wrote. The fixture holds no decoded output: each bone is the first 8 hex digits of the
// SHA-1 of its 12 f32 bit patterns (rows 0..3, columns 0..2, big-endian u32). The raw rows stay in build/anim-capture.
// The output is one JSON array per capture, in the order of `fields`, one line each.
// Usage: node fixture.ts RUN=EVENTS.tsv:INPUT:FRAMES... > viewer/test/fixtures/anim-capture.json

import { createHash } from 'node:crypto';
import { readFileSync } from 'node:fs';

const u = (s: string) => Number(s) >>> 0;
const hex = (v: number) => (v >>> 0).toString(16).padStart(8, '0');

/** The first 8 hex digits of the SHA-1 of 12 u32 (big-endian): the key the test compares a bone matrix by. */
function boneHash(words: ArrayLike<number>): string {
  const b = Buffer.alloc(48);
  for (let i = 0; i < 12; i++) b.writeUInt32BE(words[i] >>> 0, i * 4);
  return createHash('sha1').update(b).digest('hex').slice(0, 8);
}

interface Capture {
  run: string;
  scenario: string;
  frame: number;
  /** 'actor': actor_computeBones (bank 02 clips); 'instance': anim_updateInstance (bank 0A clips). */
  kind: 'actor' | 'instance';
  /** actor: Actor index; instance: AnimInstance.bank (the 0A set). */
  index: number;
  /** actor: character_type (the bones are gModelBones[type]); instance: -1. */
  type: number;
  /** actor: baseCharacterType (the clip bank 02 [baseType]). */
  baseType: number;
  /** actor: Actor.animseq; instance: AnimInstance.anim[0]. */
  anim: number;
  prevAnim: number;
  /** AnimInstance.frameRom[0] and [1]: the ROM address of the frames entry (finds the clip). */
  frameRom: number;
  prevFrameRom: number;
  frameBits: number;
  numFramesBits: number;
  prevFrameBits: number;
  prevNumFramesBits: number;
  blendTimer: number;
  /** header[0][7] and header[1][7]. */
  flags: number;
  prevFlags: number;
  numParts: number;
  scale: number;
  remap: boolean;
  /** The root transform: rows 0..3, columns 0..2, as hex f32 bit patterns. */
  root: string;
  commands: number[];
  remapBones: number[][];
  /** gAnimModAngle, gAnimRootMotion and gAnimRootMotionEnd after the call. */
  modAngle: number;
  rootMotion: [number, number];
  /** numParts bone hashes (boneHash), 8 hex digits each, by matrix slot. */
  bones: string;
  rows: number[][];
}

const captures: Capture[] = [];
const runs: { run: string; input: string; frames: number; scenarios: string[] }[] = [];
for (const arg of process.argv.slice(2)) {
  const [run, rest] = arg.split('=');
  const [file, input, frames] = rest.split(':');
  const rows = readFileSync(file, 'utf8').trim().split('\n').slice(1).map((l) => l.split('\t'));
  const scenarios = [...new Set(rows.map((r) => r[0]))];
  runs.push({ run, input, frames: Number(frames), scenarios });
  for (const scen of scenarios) {
    let cur: Capture | null = null;
    for (const r of rows) {
      if (r[0] !== scen) continue;
      const [, , , frame, , tagS, a, b, c, d] = r;
      const tag = Number(tagS);
      if (tag === 40 || tag === 50) {
        const A = u(a);
        const D = u(d);
        const actor = tag === 40;
        cur = {
          run,
          scenario: scen,
          frame: Number(frame),
          kind: actor ? 'actor' : 'instance',
          index: actor ? A & 0xff : A & 0xffff,
          type: actor ? (A >> 8) & 0xff : -1,
          baseType: -1,
          anim: A >>> 16,
          prevAnim: 0,
          frameRom: 0,
          prevFrameRom: 0,
          frameBits: u(b),
          numFramesBits: u(c),
          prevFrameBits: 0,
          prevNumFramesBits: 0,
          blendTimer: (D << 16) >> 16,
          flags: (D >> 16) & 0xff,
          prevFlags: 0,
          numParts: D >>> 24,
          scale: 0,
          remap: false,
          root: '',
          commands: [],
          remapBones: [],
          modAngle: 0,
          rootMotion: [0, 0],
          bones: '',
          rows: [],
        };
        captures.push(cur);
        continue;
      }
      if (!cur) continue;
      const actor = cur.kind === 'actor';
      if (actor && tag === 41) {
        cur.frameRom = u(a);
        cur.prevFrameBits = u(b);
        cur.prevNumFramesBits = u(c);
        cur.prevAnim = u(d) & 0xffff;
      } else if (actor && tag === 42) {
        cur.scale = Number(a);
        cur.remap = Number(b) !== 0;
        cur.prevFrameRom = u(c);
        cur.baseType = Number(d);
      } else if (actor && tag === 48) {
        cur.modAngle = Number(a);
        cur.rootMotion = [Number(b), Number(c)];
        cur.prevFlags = Number(d) & 0xff;
      } else if ((actor && tag === 43) || (!actor && tag === 53)) cur.root += hex(u(b)) + hex(u(c)) + hex(u(d));
      else if (actor && tag === 44) cur.commands.push(Number(b) & 0xffff, Number(c) & 0xffff);
      else if (actor && tag === 47) cur.remapBones.push([Number(a), Number(b)]);
      else if (!actor && tag === 51) {
        cur.frameRom = u(a);
        cur.prevFrameBits = u(b);
        cur.prevNumFramesBits = u(c);
        cur.prevAnim = u(d) & 0xffff;
        cur.prevFlags = (u(d) >> 16) & 0xff;
      } else if (!actor && tag === 52) {
        cur.prevFrameRom = u(a);
        cur.modAngle = Number(c);
      } else if ((actor && tag >= 100 && tag < 132) || (!actor && tag >= 140 && tag < 172)) cur.rows[Number(a)] = [u(b), u(c), u(d)];
    }
  }
}
// The capture cap of a tag can cut the last records short: keep complete ones only.
const done = captures.filter((c) => {
  if (c.root.length !== 96) return false;
  for (let k = 0; k < c.numParts * 4; k++) if (!c.rows[k]) return false;
  return c.rows.length === c.numParts * 4;
});
for (const c of done) {
  for (let m = 0; m < c.numParts; m++) c.bones += boneHash(c.rows.slice(m * 4, m * 4 + 4).flat());
  (c as Partial<Capture>).rows = undefined;
}
// The same call often repeats (the same actors at the same frames of the warp in every level, an anim held on its
// last frame): keep the first of each distinct set of inputs and outputs.
const FIELDS = ['run', 'scenario', 'frame', 'kind', 'index', 'type', 'baseType', 'anim', 'prevAnim', 'frameRom', 'prevFrameRom', 'frameBits',
  'numFramesBits', 'prevFrameBits', 'prevNumFramesBits', 'blendTimer', 'flags', 'prevFlags', 'numParts', 'scale', 'remap', 'root',
  'commands', 'remapBones', 'modAngle', 'rootMotion', 'bones'] as const;
const seen = new Set<string>();
const rowsOut: unknown[][] = [];
for (const c of done) {
  const row = FIELDS.map((f) => c[f]);
  const key = JSON.stringify(row.slice(3));
  if (seen.has(key)) continue;
  seen.add(key);
  rowsOut.push(row);
}
process.stdout.write(
  '{"about":' +
    JSON.stringify('tools/dyntrace captures of anim_buildBoneMatrices (viewer/scripts/anim-capture): run-time inputs and one hash per bone matrix; no ROM bytes, no decoded values') +
    ',\n"runs":' + JSON.stringify(runs) +
    ',\n"fields":' + JSON.stringify(FIELDS) +
    ',\n"captures":[\n' + rowsOut.map((r) => JSON.stringify(r)).join(',\n') + '\n]}\n',
);
