// Turns the events.tsv of an anim-capture run (probes.tsv) into the test fixture: one record per captured call of
// actor_computeBones, with the inputs that anim_buildBoneMatrices read and the matrices it wrote.
// Usage: node fixture.ts EVENTS.tsv SCENARIO INPUT FRAMES > viewer/test/fixtures/anim-capture.json

import { readFileSync } from 'node:fs';

const [file, scenario, input, frames] = process.argv.slice(2);
const rows = readFileSync(file, 'utf8').trim().split('\n').slice(1).map((l) => l.split('\t'));
const u = (s: string) => Number(s) >>> 0;

interface Capture {
  frame: number;
  type: number;
  baseType: number;
  anim: number;
  prevAnim: number;
  frameBits: number;
  numFramesBits: number;
  prevFrameBits: number;
  prevNumFramesBits: number;
  blendTimer: number;
  flags: number;
  numParts: number;
  scale: number;
  remap: boolean;
  root: number[];
  commands: number[];
  remapBones: number[][];
  /** bone * 4 + row -> 3 f32 bit patterns */
  matrices: number[];
}

const caps: Capture[] = [];
let cur: Capture | null = null;
for (const r of rows) {
  const [, , , frame, , tagS, a, b, c, d] = r;
  const tag = Number(tagS);
  if (tag === 40) {
    const A = u(a);
    const D = u(d);
    cur = {
      frame: Number(frame),
      type: (A >> 8) & 0xff,
      baseType: 0,
      anim: A >>> 16,
      prevAnim: 0,
      frameBits: u(b),
      numFramesBits: u(c),
      prevFrameBits: 0,
      prevNumFramesBits: 0,
      blendTimer: (D << 16) >> 16,
      flags: (D >> 16) & 0xff,
      numParts: D >>> 24,
      scale: 0,
      remap: false,
      root: [],
      commands: [],
      remapBones: [],
      matrices: [],
    };
    caps.push(cur);
    continue;
  }
  if (!cur) continue;
  if (tag === 41) {
    cur.prevFrameBits = u(b);
    cur.prevNumFramesBits = u(c);
    cur.prevAnim = u(d) & 0xffff;
  } else if (tag === 42) {
    cur.scale = Number(a);
    cur.remap = Number(b) !== 0;
    cur.baseType = Number(d);
  } else if (tag === 43) cur.root.push(u(b), u(c), u(d));
  else if (tag === 44) cur.commands.push(Number(b) & 0xffff, Number(c) & 0xffff);
  else if (tag === 47) cur.remapBones.push([Number(a), Number(b)]);
  else if (tag === 45 || tag === 46) {
    const k = Number(a);
    cur.matrices[k * 3] = u(b);
    cur.matrices[k * 3 + 1] = u(c);
    cur.matrices[k * 3 + 2] = u(d);
  }
}
// The capture cap of a tag can cut the last record short: keep complete ones only.
const done = caps.filter((c) => c.root.length === 12 && c.matrices.length === c.numParts * 12 && !c.matrices.includes(undefined as never));
process.stdout.write(JSON.stringify({ about: 'tools/dyntrace capture of anim_buildBoneMatrices (viewer/scripts/anim-capture); run-time numbers only', scenario, input, frames: Number(frames), captures: done }, null, 0) + '\n');
