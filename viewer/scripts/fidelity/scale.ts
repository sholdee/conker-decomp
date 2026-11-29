// Which 8-bit value a 5-bit channel of the game frame stands for (tools/fidelity/README.md, "The scale of the
// game frame"). Renders the `state` variant of each scene, then compares four reconstructions of the frame
// buffer value v with the explorer's render and with the colour that the RDP's dither pattern gives away.
//
//   scripts/heavy.sh node scripts/fidelity/scale.ts --captures DIR [--scenes FILE] [--rom us]
//                                                   [--rdp-math 0] [--clip 0]   (as run.ts: the renderer without them)
//
// Prints numbers only. Uses the same scenes, masks, supersampling and pixel offset as run.ts.

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { chromium } from 'playwright';
import { createServer } from 'vite';
import type { SceneResult, SceneSpec } from './harness.ts';
import { downsample, fromRgba } from './lib.ts';
import { buildScene, type SceneDef } from './scenes.ts';

const here = import.meta.dirname;
const viewer = resolve(here, '../..');
const args = new Map<string, string>();
for (let i = 2; i < process.argv.length; i += 2) args.set(process.argv[i].replace(/^--/, ''), process.argv[i + 1]);
const captures = resolve(args.get('captures') ?? resolve(viewer, '../build/fidelity'));
const scenesFile = resolve(args.get('scenes') ?? resolve(viewer, '../tools/fidelity/scenes.json'));
const romFile = resolve(process.env.CONKER_ROM_DIR ?? resolve(viewer, '..'), `baserom.${args.get('rom') ?? 'us'}.z64`);
const ss = 4;
const offset: [number, number] = [0.25, 0.25];
const rdpMath = args.has('rdp-math') ? args.get('rdp-math') !== '0' : undefined;
const clip = args.has('clip') ? args.get('clip') !== '0' : undefined;
/** Scenes with the floor polygon under the camera (README.md, "What is left", item 2): left out of the slopes. */
const NEAR_PLANE = new Set(['L12-level', 'L7-level']);

/** The RDP's magic-square dither values, by (y & 3) * 4 + (x & 3). Each of 0-7 appears twice. */
const MAGIC = [0, 6, 1, 7, 4, 2, 5, 3, 3, 5, 2, 4, 7, 1, 6, 0];
const RECON: [string, (v: number) => number][] = [
  ['v*8', (v) => v * 8],
  ['v*8+4', (v) => v * 8 + 4],
  ['v*255/31', (v) => (v * 255) / 31],
  ['(v<<3)|(v>>2)', (v) => (v << 3) | (v >> 2)],
];

interface Probe {
  id: string;
  w: number;
  h: number;
  /** Raw 5-bit frame values and the explorer render (0-255), 3 per pixel; interior pixels (README.md). */
  v: Uint8Array;
  exp: Float32Array;
  inner: Uint8Array;
  mat: Int32Array;
}

// ---- render ------------------------------------------------------------------------------------------

const defs: SceneDef[] = JSON.parse(readFileSync(scenesFile, 'utf8')).scenes;
const jobs = defs.map((d) => buildScene(captures, d, ss, 1));
const server = await createServer({ root: viewer, logLevel: 'error', server: { port: 5600 + Math.floor(Math.random() * 300), host: '127.0.0.1' } });
await server.listen();
const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
const page = await browser.newPage({ viewport: { width: 400, height: 300 } });
await page.goto(`${server.resolvedUrls!.local[0]}scripts/fidelity/harness.html`);
await page.locator('#rom').setInputFiles(romFile);
await page.locator('#status', { hasText: /loaded|error/ }).waitFor({ timeout: 120_000 });
const probes: Probe[] = [];
for (const job of jobs) {
  const spec = job.variants.state;
  const r = (await page.evaluate((s) => window.fidelity.render(s), { ...spec, pixelOffset: offset, rdpMath, clip } as SceneSpec)) as SceneResult;
  const color = fromRgba(new Uint8Array(Buffer.from(r.color, 'base64')), job.width * ss, job.height * ss);
  const ids = new Uint8Array(Buffer.from(r.ids, 'base64'));
  const { width: w, height: h } = job;
  const n = w * h;
  const p: Probe = { id: job.def.id, w, h, v: new Uint8Array(n * 3), exp: new Float32Array(n * 3), inner: new Uint8Array(n), mat: new Int32Array(n).fill(-1) };
  const img = downsample(color, ss);
  for (let y = 0; y < h; y++)
    for (let x = 0; x < w; x++) {
      // as run.ts: interior = all subsamples drawn by one material, inside the game's mask
      let first = -1;
      let same = true;
      for (let j = 0; j < ss && same; j++)
        for (let i = 0; i < ss; i++) {
          const o = ((y * ss + j) * w * ss + x * ss + i) * 4;
          const id = color.data[o + 3] > 0 ? ids[o] | (ids[o + 1] << 8) : 0;
          if (first < 0) first = id;
          else if (id !== first) same = false;
        }
      const k = y * w + x;
      if (same && first > 0 && job.mask[k]) {
        p.inner[k] = 1;
        p.mat[k] = first - 1;
      }
      for (let c = 0; c < 3; c++) {
        p.v[k * 3 + c] = job.reference.data[k * 4 + c];
        p.exp[k * 3 + c] = img.data[k * 4 + c];
      }
    }
  probes.push(p);
}
await browser.close();
await server.close();

// ---- analyse -----------------------------------------------------------------------------------------

const f = (x: number, d = 2) => (x >= 0 ? '+' : '') + x.toFixed(d);
const each = (fn: (p: Probe, k: number, c: number) => void) => {
  for (const p of probes) for (let k = 0; k < p.w * p.h; k++) if (p.inner[k]) for (let c = 0; c < 3; c++) fn(p, k, c);
};

console.log('1. The dither: mean(v*8 - explorer) at each place of the 4x4 block, less its mean; the model gives 3.5 - M');
const res = new Float64Array(16);
const cnt = new Float64Array(16);
each((p, k, c) => {
  const e = p.exp[k * 3 + c];
  if (e > 240) return; // saturated values have no dither
  const at = ((Math.floor(k / p.w) & 3) << 2) | (k % p.w & 3);
  res[at] += 8 * p.v[k * 3 + c] - e;
  cnt[at]++;
});
const mres = [...res].map((r, i) => r / cnt[i]);
const mean = mres.reduce((a, b) => a + b) / 16;
let worst = 0;
for (let row = 0; row < 4; row++) {
  const cells = [0, 1, 2, 3].map((col) => {
    const i = row * 4 + col;
    worst = Math.max(worst, Math.abs(mres[i] - mean - (3.5 - MAGIC[i])));
    return `${f(mres[i] - mean)} (${f(3.5 - MAGIC[i], 1)})`;
  });
  console.log(`   ${cells.join('   ')}`);
}
console.log(`   largest difference from the model: ${worst.toFixed(3)}`);

console.log('\n2. Blocks of one colour: two levels, the high pixels exactly where M < k, so c = 8 * low + k is known');
const blocks: { c: number; d: number[]; e: number; actor: boolean }[] = [];
for (const p of probes)
  for (let ty = 0; ty + 4 <= p.h; ty += 4)
    for (let tx = 0; tx + 4 <= p.w; tx += 4) {
      const at = (i: number) => (ty + (i >> 2)) * p.w + tx + (i & 3);
      if (!MAGIC.every((_, i) => p.inner[at(i)])) continue;
      for (let c = 0; c < 3; c++) {
        const vals = MAGIC.map((_, i) => p.v[at(i) * 3 + c]);
        const lo = Math.min(...vals);
        if (Math.max(...vals) !== lo + 1) continue;
        const k = vals.filter((x) => x > lo).length / 2;
        if (!vals.every((x, i) => x > lo === MAGIC[i] < k)) continue;
        const cc = 8 * lo + k;
        const e = MAGIC.reduce((a, _, i) => a + p.exp[at(i) * 3 + c], 0) / 16 - cc;
        blocks.push({ c: cc, d: RECON.map(([, r]) => vals.reduce((a, x) => a + r(x), 0) / 16 - cc), e, actor: !/-(level|orbit)$/.test(p.id) });
      }
    }
console.log(`   ${blocks.length} blocks; mean (reconstruction - c) by c:`);
console.log(`   ${['c', ...RECON.map(([n]) => n)].join('\t')}`);
for (const [lo, hi] of [[0, 32], [32, 96], [96, 160], [160, 224], [224, 256], [0, 256]]) {
  const b = blocks.filter((x) => x.c >= lo && x.c < hi);
  if (b.length) console.log(`   ${lo}-${hi - 1}\t${RECON.map((_, i) => f(b.reduce((a, x) => a + x.d[i], 0) / b.length)).join('\t')}`);
}

// The same blocks against the explorer: there the RDP's 8-bit value is known without the dither, so the mean of
// (explorer - c) is the renderer's own bias, and its slope over c is the part that grows with the value.
{
  console.log('   explorer - c in these blocks, by c:');
  for (const [lo, hi] of [[0, 32], [32, 96], [96, 160], [160, 224], [224, 256], [0, 256]]) {
    const b = blocks.filter((x) => x.c >= lo && x.c < hi);
    if (b.length) console.log(`   ${lo}-${hi - 1}\t${f(b.reduce((a, x) => a + x.e, 0) / b.length)}\t(${b.length} blocks, mean |explorer - c| ${(b.reduce((a, x) => a + Math.abs(x.e), 0) / b.length).toFixed(2)})`);
  }
  // (the actor scenes have the blender's fog mix on top of the combiner)
  for (const [name, set] of [['all', blocks], ['level scenes', blocks.filter((x) => !x.actor)], ['actor scenes', blocks.filter((x) => x.actor)]] as const) {
    if (set.length < 2) continue;
    const mc = set.reduce((a, x) => a + x.c, 0) / set.length;
    const me = set.reduce((a, x) => a + x.e, 0) / set.length;
    const slope = set.reduce((a, x) => a + (x.c - mc) * (x.e - me), 0) / set.reduce((a, x) => a + (x.c - mc) ** 2, 0);
    console.log(`   line through them, ${name} (${set.length}): explorer - c = ${f(me - slope * mc)} ${f(slope, 4)} * c; mean ${f(me)}`);
  }
}

console.log('\n3. Each scene: mean bias (explorer - game) on each reconstruction');
console.log(`   ${['scene', ...RECON.map(([n]) => n)].join('\t')}`);
const bias = new Map<string, number[]>();
for (const p of probes) {
  const s = RECON.map(() => 0);
  let n = 0;
  for (let k = 0; k < p.w * p.h; k++)
    if (p.inner[k])
      for (let c = 0; c < 3; c++, n++) RECON.forEach(([, r], i) => (s[i] += p.exp[k * 3 + c] - r(p.v[k * 3 + c])));
  bias.set(p.id, s.map((x) => x / n));
  console.log(`   ${p.id}\t${bias.get(p.id)!.map((x) => f(x)).join('\t')}`);
}
const all = [...bias.values()];
console.log(`   mean\t${RECON.map((_, i) => f(all.reduce((a, b) => a + b[i], 0) / all.length)).join('\t')}`);
console.log(`   > 0\t${RECON.map((_, i) => `${all.filter((b) => b[i] > 0).length} of ${all.length}`).join('\t')}`);

console.log(`\n4. Bias against brightness (mean v*8), without ${[...NEAR_PLANE].join(', ')}: a right scale has slope 0`);
function fit(pts: { x: number; y: number; w: number }[]) {
  const sw = pts.reduce((a, p) => a + p.w, 0);
  const mx = pts.reduce((a, p) => a + p.w * p.x, 0) / sw;
  const my = pts.reduce((a, p) => a + p.w * p.y, 0) / sw;
  let sxx = 0;
  let sxy = 0;
  let syy = 0;
  for (const p of pts) {
    sxx += p.w * (p.x - mx) ** 2;
    sxy += p.w * (p.x - mx) * (p.y - my);
    syy += p.w * (p.y - my) ** 2;
  }
  return { slope: sxy / sxx, r: sxy / Math.sqrt(sxx * syy), n: pts.length };
}
for (const [unit, keyOf, minPixels] of [
  ['scene x channel', (_p: Probe, _k: number, c: number) => `${c}`, 0],
  ['material x channel', (p: Probe, k: number, c: number) => `${p.mat[k]}:${c}`, 300],
] as const) {
  const groups = new Map<string, { n: number; g: number; d: number[] }>();
  each((p, k, c) => {
    if (NEAR_PLANE.has(p.id)) return;
    const key = `${p.id}/${keyOf(p, k, c)}`;
    let a = groups.get(key);
    if (!a) groups.set(key, (a = { n: 0, g: 0, d: RECON.map(() => 0) }));
    const v = p.v[k * 3 + c];
    a.n++;
    a.g += 8 * v;
    RECON.forEach(([, r], i) => (a.d[i] += p.exp[k * 3 + c] - r(v)));
  });
  const gs = [...groups.values()].filter((a) => a.n >= minPixels);
  for (const [i, [name]] of RECON.entries()) {
    const r = fit(gs.map((a) => ({ x: a.g / a.n, y: a.d[i] / a.n, w: minPixels ? Math.sqrt(a.n) : 1 })));
    console.log(`   ${unit} (${r.n})\t${name}\tslope ${f(r.slope, 4)}\tr ${f(r.r)}`);
  }
}
let sat = 0;
let satExp = 0;
let total = 0;
each((p, k, c) => {
  total++;
  if (p.v[k * 3 + c] === 31) {
    sat++;
    satExp += p.exp[k * 3 + c];
  }
});
console.log(`\nv = 31 (c from 248 up has no dither): ${((100 * sat) / total).toFixed(2)} % of ${total} samples, explorer mean there ${(satExp / sat).toFixed(1)}`);
