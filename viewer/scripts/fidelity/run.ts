// The explorer side of the fidelity check: renders each scene of the scenes file in the explorer with the
// camera of its game capture, compares the result with the capture's frame buffer and writes the numbers.
//
//   scripts/heavy.sh node scripts/fidelity/run.ts --captures DIR [--scenes FILE] [--out DIR] [--results FILE]
//                                                 [--ss 4] [--only ID,ID] [--rom us] [--offset DX,DY]
//                                                 [--frame-step 8]
//
// DIR is the output directory of tools/fidelity/fidelity.sh. The images (explorer renders, difference heat
// maps, side-by-side panels) go to --out (default DIR/compare): they are game data, keep them out of the
// repository. --results gets the table of numbers (default: printed only). README.md explains the columns.

import { mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { chromium } from 'playwright';
import { createServer } from 'vite';
import { decodeCombine, decodeOtherModeH, decodeOtherModeL, combineText } from '../../src/n64/gbi.ts';
import type { SceneResult, SceneSpec } from './harness.ts';
import { compare, downsample, enlarge, fromRgba, heatmap, meanAbs, newImage, sideBySide, writePng, type Image, type Metrics } from './lib.ts';
import { buildScene, type SceneDef, type SceneJob } from './scenes.ts';

const here = import.meta.dirname;
const viewer = resolve(here, '../..');
const args = new Map<string, string>();
for (let i = 2; i < process.argv.length; i += 2) args.set(process.argv[i].replace(/^--/, ''), process.argv[i + 1]);
const captures = resolve(args.get('captures') ?? resolve(viewer, '../build/fidelity'));
const scenesFile = resolve(args.get('scenes') ?? resolve(viewer, '../tools/fidelity/scenes.json'));
const out = resolve(args.get('out') ?? join(captures, 'compare'));
const ss = Number(args.get('ss') ?? 4);
const only = args.get('only')?.split(',');
// --offset: every explorer render is moved by this part of a pixel, right and down. The default is the shift
// that fits the RDP's pixel grid best in every scene (README.md, "Findings").
const offset = (args.get('offset') ?? '0.25,0.25').split(',').map(Number) as [number, number];
// --frame-step: the value of one step of the game's 5-bit frame buffer on the 0-255 scale (lib.ts:FRAME_STEP).
// 8.2258 (255 / 31) gives the scale of the first tables, before the scale was measured (scale.ts).
const frameStep = args.has('frame-step') ? Number(args.get('frame-step')) : undefined;
// --min-level: an experiment (README.md, "Findings"): the minimum level of detail, 0 to 1, for every material
const minLevel = args.has('min-level') ? Number(args.get('min-level')) : undefined;
// --clip 0: an experiment: without the clipped pass (src/render/n64clip.ts)
const clip = args.has('clip') ? args.get('clip') !== '0' : undefined;
// --rdp-math 0: an experiment: real-number arithmetic in the combiner, the filter and the blender
const rdpMath = args.has('rdp-math') ? args.get('rdp-math') !== '0' : undefined;
const romFile = resolve(process.env.CONKER_ROM_DIR ?? resolve(viewer, '..'), `baserom.${args.get('rom') ?? 'us'}.z64`);

const defs: SceneDef[] = (JSON.parse(readFileSync(scenesFile, 'utf8')).scenes as SceneDef[]).filter((d) => !only || only.includes(d.id));
const jobs: SceneJob[] = [];
for (const d of defs) {
  try {
    jobs.push(buildScene(captures, d, ss, frameStep));
  } catch (e) {
    console.error(`skipped: ${(e as Error).message}`);
  }
}
if (!jobs.length) throw new Error('no scene to render');

// ---- render -----------------------------------------------------------------------------------------

const server = await createServer({ root: viewer, logLevel: 'error', server: { port: 5600 + Math.floor(Math.random() * 300), host: '127.0.0.1' } });
await server.listen();
const url = server.resolvedUrls!.local[0];
const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
const page = await browser.newPage({ viewport: { width: 400, height: 300 } });
const logs: string[] = [];
page.on('console', (m) => (m.type() === 'error' || m.type() === 'warning') && logs.push(`${m.type()}: ${m.text()}`));
page.on('pageerror', (e) => logs.push(`pageerror: ${e.message}`));
await page.goto(`${url}scripts/fidelity/harness.html`);
await page.locator('#rom').setInputFiles(romFile);
await page.locator('#status', { hasText: /loaded|error/ }).waitFor({ timeout: 120_000 });
const status = await page.locator('#status').textContent();
if (!status?.startsWith('loaded')) throw new Error(`the harness did not load the ROM: ${status}`);

const bytes = (b64: string) => new Uint8Array(Buffer.from(b64, 'base64'));
type Rendered = { color: Image; ids: Uint8Array; materials: SceneResult['materials'] };
const rendered = new Map<string, Rendered>();
for (const job of jobs) {
  for (const [name, spec] of Object.entries(job.variants)) {
    const t0 = Date.now();
    const r = (await page.evaluate((s) => window.fidelity.render(s), { ...spec, pixelOffset: offset, minLevel, clip, rdpMath } as SceneSpec)) as SceneResult;
    rendered.set(`${job.def.id}/${name}`, { color: fromRgba(bytes(r.color), spec.width * ss, spec.height * ss), ids: bytes(r.ids), materials: r.materials });
    for (const w of r.warnings) console.error(`${job.def.id}/${name}: ${w}`);
    console.error(`rendered ${job.def.id}/${name} in ${Date.now() - t0} ms${r.clockTicks !== undefined ? ` (texture scrolls at ${r.clockTicks} ticks, counted ${(spec.clock?.frames ?? 0) * 2})` : ''}`);
  }
}
await browser.close();
await server.close();
for (const l of new Set(logs)) console.error(l);

// ---- compare ----------------------------------------------------------------------------------------

/** The hi-res image moved by (dx, dy) subpixels, then box-filtered down. */
function shifted(img: Image, dx: number, dy: number): Image {
  if (!dx && !dy) return downsample(img, ss);
  const s = newImage(img.width, img.height);
  for (let y = 0; y < img.height; y++) {
    const sy = Math.min(img.height - 1, Math.max(0, y - dy));
    for (let x = 0; x < img.width; x++) {
      const sx = Math.min(img.width - 1, Math.max(0, x - dx));
      s.data.set(img.data.subarray((sy * img.width + sx) * 4, (sy * img.width + sx) * 4 + 4), (y * img.width + x) * 4);
    }
  }
  return downsample(s, ss);
}

interface Row {
  scene: string;
  variant: string;
  region: string;
  m: Metrics;
  extra: string;
}
const rows: Row[] = [];
const fmt = (x: number, d = 2) => (Number.isFinite(x) ? x.toFixed(d) : String(x));
const grey = (img: Image, mask: Uint8Array): Image => {
  // the explorer render over mid grey where it drew nothing
  const o = newImage(img.width, img.height);
  for (let i = 0; i < mask.length; i++) {
    const a = mask[i] ? 1 : 0;
    for (let c = 0; c < 3; c++) o.data[i * 4 + c] = a ? img.data[i * 4 + c] : 96;
    o.data[i * 4 + 3] = 255;
  }
  return o;
};

const materialRows: string[] = ['scene\tvariant\tmaterial\tpixels\tmae\tbiasR\tbiasG\tbiasB\ttriangles\tcombine\tcycle\tblender\tgeometry\totherModeH\totherModeL\trgb\talpha'];
for (const job of jobs) {
  const dir = join(out, job.def.id);
  mkdirSync(dir, { recursive: true });
  const { width: w, height: h } = job;
  const n = w * h;
  writePng(join(dir, 'reference.png'), job.reference, false);
  if (job.full) writePng(join(dir, 'other.png'), job.full, false);
  const maskImg = newImage(w, h);
  for (let i = 0; i < n; i++) maskImg.data.set(job.mask[i] ? [255, 255, 255, 255] : [0, 0, 0, 255], i * 4);
  writePng(join(dir, 'mask.png'), maskImg, false);
  writeFileSync(join(dir, 'info.json'), JSON.stringify(job.info, null, 1));
  for (const name of Object.keys(job.variants)) {
    const r = rendered.get(`${job.def.id}/${name}`)!;
    // Per frame pixel: the share of its subsamples that the explorer drew, and whether all of them are one material.
    const cover = new Float32Array(n);
    const interior = new Uint8Array(n);
    const matAt = new Int32Array(n).fill(-1);
    for (let y = 0; y < h; y++)
      for (let x = 0; x < w; x++) {
        let c = 0;
        let same = true;
        const o0 = (y * ss * w * ss + x * ss) * 4;
        const first = r.color.data[o0 + 3] > 0 ? r.ids[o0] | (r.ids[o0 + 1] << 8) : 0;
        for (let j = 0; j < ss; j++)
          for (let i = 0; i < ss; i++) {
            const o = ((y * ss + j) * w * ss + x * ss + i) * 4;
            // A subsample counts as drawn when the colour pass wrote it too: a cut-out texel is in the identity
            // pass (which has no alpha test) but leaves the colour target clear (alpha 0).
            const id = r.color.data[o + 3] > 0 ? r.ids[o] | (r.ids[o + 1] << 8) : 0;
            if (id) c++;
            if (id !== first) same = false;
          }
        cover[y * w + x] = c / (ss * ss);
        interior[y * w + x] = same && first ? 1 : 0;
        if (same && first) matAt[y * w + x] = first - 1;
      }
    const covered = new Uint8Array(n);
    const both = new Uint8Array(n);
    const inner = new Uint8Array(n);
    let inter = 0;
    let union = 0;
    let refOnly = 0;
    let testOnly = 0;
    for (let i = 0; i < n; i++) {
      covered[i] = cover[i] >= 0.5 ? 1 : 0;
      both[i] = covered[i] && job.mask[i] ? 1 : 0;
      inner[i] = interior[i] && job.mask[i] ? 1 : 0;
      if (covered[i] || job.mask[i]) union++;
      if (both[i]) inter++;
      else if (job.mask[i]) refOnly++;
      else if (covered[i]) testOnly++;
    }
    // Registration (the state render only): the subpixel shift of the explorer image that fits best. A shift that
    // is the same in every scene is a difference in the pixel grid, not in the content.
    let best = { dx: 0, dy: 0, mae: NaN };
    if (name === 'state') {
      best.mae = Infinity;
      for (let dy = -ss; dy <= ss; dy++)
        for (let dx = -ss; dx <= ss; dx++) {
          const m = meanAbs(job.reference, shifted(r.color, dx, dy), inner);
          if (m < best.mae - 1e-9) best = { dx, dy, mae: m };
        }
    }
    const img = downsample(r.color, ss);
    const extra = `iou=${fmt(union ? inter / union : NaN, 3)} gameOnly=${fmt((100 * refOnly) / n, 1)}% explorerOnly=${fmt((100 * testOnly) / n, 1)}%` + (name === 'state' ? ` bestShift=${best.dx / ss},${best.dy / ss} maeAtBestShift=${fmt(best.mae)}` : '');
    rows.push({ scene: job.def.id, variant: name, region: 'covered', m: compare(job.reference, img, both), extra });
    rows.push({ scene: job.def.id, variant: name, region: 'interior', m: compare(job.reference, img, inner), extra: '' });
    writePng(join(dir, `explorer-${name}.png`), grey(img, covered), false);
    const heat = heatmap(job.reference, img, both);
    writePng(join(dir, `heat-${name}.png`), heat, false);
    writePng(join(dir, `panel-${name}.png`), enlarge(sideBySide(job.reference, grey(img, covered), heat), 2), false);
    // Per material: the error over the interior pixels it covers.
    const acc = new Map<number, { n: number; abs: number; bias: number[] }>();
    for (let i = 0; i < n; i++) {
      if (!inner[i]) continue;
      let a = acc.get(matAt[i]);
      if (!a) acc.set(matAt[i], (a = { n: 0, abs: 0, bias: [0, 0, 0] }));
      a.n++;
      for (let c = 0; c < 3; c++) {
        const d = img.data[i * 4 + c] - job.reference.data[i * 4 + c];
        a.abs += Math.abs(d) / 3;
        a.bias[c] += d;
      }
    }
    for (const [mi, a] of [...acc].sort((x, y) => y[1].n - x[1].n)) {
      const m = r.materials[mi];
      if (!m) continue;
      const hi = decodeOtherModeH(m.otherModeH);
      const lo = decodeOtherModeL(m.otherModeL);
      const two = hi.cycleType === 1;
      const [c0, c1] = decodeCombine(m.combine[0], m.combine[1]);
      const text = two ? [combineText(c0), combineText(c1)] : [combineText(c1)];
      const b = lo.blend[two ? 1 : 0];
      const hx = (v: number, d: number) => v.toString(16).toUpperCase().padStart(d, '0');
      materialRows.push(
        [job.def.id, name, mi, a.n, fmt(a.abs / a.n), ...a.bias.map((v) => fmt(v / a.n, 1)), m.triangles, `${hx(m.combine[0], 6)}:${hx(m.combine[1], 8)}`, two ? 2 : hi.cycleType === 0 ? 1 : `type${hi.cycleType}`,
          `${b.p}${b.a}${b.m}${b.b}${lo.forceBl ? ' force' : ''}${lo.zMode ? ` z${lo.zMode}` : ''}${lo.cvgXAlpha ? ' cvgXalpha' : ''}${lo.alphaCompare ? ` ac${lo.alphaCompare}` : ''}`,
          hx(m.geometryMode, 6), hx(m.otherModeH, 6), hx(m.otherModeL, 8), text.map((t) => t.rgb).join(' ; '), text.map((t) => t.alpha).join(' ; ')].join('\t'),
      );
    }
  }
  if (job.full && job.def.kind === 'level') {
    // How much of the full frame the level mesh alone does not explain (objects, actors, effects, the HUD).
    let diff = 0;
    for (let i = 0; i < n; i++) {
      let d = 0;
      for (let c = 0; c < 3; c++) d = Math.max(d, Math.abs(job.full.data[i * 4 + c] - job.reference.data[i * 4 + c]));
      if (d > 12) diff++;
    }
    rows.push({ scene: job.def.id, variant: '(game) full frame vs level only', region: 'frame', m: compare(job.reference, job.full), extra: `otherLayers=${fmt((100 * diff) / n, 1)}%` });
  }
}

// Per pipeline feature: the error of the state render over the interior pixels of the materials that have it.
const feat = new Map<string, { n: number; abs: number }>();
const addFeat = (k: string, n: number, abs: number) => {
  const f = feat.get(k) ?? { n: 0, abs: 0 };
  f.n += n;
  f.abs += abs;
  feat.set(k, f);
};
for (const line of materialRows.slice(1)) {
  const c = line.split('\t');
  if (c[1] !== 'state') continue;
  const n = Number(c[3]);
  const abs = Number(c[4]) * n;
  const kind = c[0].includes('-level') || c[0].includes('-orbit') ? 'level' : 'actor';
  const hi = decodeOtherModeH(parseInt(c[13], 16));
  const lo = decodeOtherModeL(parseInt(c[14], 16));
  const gm = parseInt(c[12], 16);
  const tags = [
    'all',
    hi.cycleType === 1 ? 'two-cycle' : 'one-cycle',
    hi.textLod ? 'mip-mapped (LOD)' : 'no LOD',
    hi.textLut ? 'palette texture' : 'direct texture',
    lo.forceBl ? 'force blend' : 'no force blend',
    lo.zMode === 3 ? 'decal' : lo.zMode === 2 ? 'translucent z mode' : 'opaque z mode',
    lo.cvgXAlpha ? 'coverage x alpha (cut-out)' : 'no cut-out',
    gm & 0x20000 ? 'lit' : 'unlit',
    gm & 0x40000 ? 'texture gen' : 'no texture gen',
    /TEXEL/.test(c[15]) ? 'textured' : 'untextured',
    /K5/.test(c[15]) ? 'combiner uses K5' : 'no K5',
  ];
  for (const t of tags) addFeat(`${kind}\t${t}`, n, abs);
}
const featTable = ['kind\tfeature\tpixels\tmae', ...[...feat].sort().map(([k, f]) => `${k}\t${f.n}\t${fmt(f.abs / f.n)}`)].join('\n') + '\n';
writeFileSync(join(out, 'features.tsv'), featTable);

const header = 'scene\tvariant\tregion\tpixels\tmae\tbiasR\tbiasG\tbiasB\tpsnr\tpsnrBlur\tssim\tbad%\tnotes';
const lines = rows.map((r) => [r.scene, r.variant, r.region, r.m.pixels, fmt(r.m.mae), ...r.m.bias.map((b) => fmt(b, 1)), fmt(r.m.psnr), fmt(r.m.psnrBlur), fmt(r.m.ssim, 3), fmt(100 * r.m.bad, 1), r.extra].join('\t'));
const table = [header, ...lines].join('\n') + '\n';
process.stdout.write(table);
writeFileSync(join(out, 'results.tsv'), table);
writeFileSync(join(out, 'materials.tsv'), materialRows.join('\n') + '\n');
if (args.get('results')) {
  mkdirSync(dirname(resolve(args.get('results')!)), { recursive: true });
  writeFileSync(resolve(args.get('results')!), table);
}
console.error(`images and tables: ${out}`);
