// The model review sheet: one page that shows every character model id without a CharacterType name, for the
// maintainer's naming review (tools/RENAMING.md, "Character and model names"). For each id it renders the model in
// Conker Explorer from 4 angles (plus a close-up of the head when the model has eye or swap texture slots) and
// collects facts: triangles, bones, the ModelDef, the animation table and clips, the textures, the models that
// share textures or the skeleton with it, and where it is used (spawn records, cutscene tracks, the C). Each
// render has its Explorer view link, which is the reviewable evidence.
//
//   node scripts/model-sheet.ts --out ~/conker-ws/model-sheet [--rom us] [--port 5484] [--url http://localhost:5484/]
//                               [--ids 8,0x1B] [--no-shots] [--size 640x720 (the render size)] [--notes notes.json]
//
// The output (renders, texture thumbnails, index.html, model-sheet.csv, facts.json) is game data: it must go to a
// directory outside the repository, and the script refuses one inside it. Without the ROM it prints a note and
// exits 0. It starts its own Vite dev server on --port unless --url names a running one. Run it through
// scripts/heavy.sh (it loads the ROM in Node and in a headless browser).

import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Explorer } from '../src/core/explorer.ts';
import { encodePng } from '../src/core/png.ts';
import { loadRom } from '../src/core/rom.ts';
import type { VersionId } from '../src/core/versions.ts';
import { FORMATS } from '../src/formats/index.ts';
import type { TextureValue } from '../src/formats/texture/index.ts';
import { assetRoute, encodeCamera, formatHash } from '../src/ui/hashstate.ts';
import { collectFacts, hex2, reviewOrder, unnamedModelIds, type ModelFacts, type Sphere, type Vec3 } from './model-sheet/facts.ts';
import { isBlankPng } from './model-sheet/blank.ts';
import { renderCsv, renderHtml, type SheetShot } from './model-sheet/html.ts';

const here = dirname(fileURLToPath(import.meta.url));
const viewerDir = resolve(here, '..');
const repoRoot = resolve(viewerDir, '..');

const args = new Map<string, string>();
for (let i = 2; i < process.argv.length; i++) {
  const k = process.argv[i].replace(/^--/, '');
  const next = process.argv[i + 1];
  if (next === undefined || next.startsWith('--')) args.set(k, '1');
  else args.set(k, process.argv[++i]);
}
const ver = (args.get('rom') ?? 'us') as VersionId;
const romFile = resolve(process.env.CONKER_ROM_DIR ?? repoRoot, `baserom.${ver}.z64`);
if (!existsSync(romFile)) {
  console.log(`model-sheet: skipped, no ROM at ${romFile} (set CONKER_ROM_DIR)`);
  process.exit(0);
}
const outArg = args.get('out');
if (!outArg) {
  console.error('model-sheet: --out <directory outside the repository> is required');
  process.exit(2);
}
const out = resolve(outArg.replace(/^~(?=\/|$)/, process.env.HOME ?? '~'));
/** True when `dir` is in this repository or in any git checkout (a worktree's main checkout too). */
function inCheckout(dir: string): boolean {
  if (dir === repoRoot || dir.startsWith(repoRoot + sep)) return true;
  for (let d = dir; ; d = dirname(d)) {
    if (existsSync(resolve(d, '.git'))) return true;
    if (dirname(d) === d) return false;
  }
}
if (inCheckout(out)) {
  console.error(`model-sheet: ${out} is inside a git checkout; the sheet holds game data and must go outside it`);
  process.exit(2);
}
const [vw, vh] = (args.get('size') ?? '640x720').split('x').map(Number);
const port = Number(args.get('port') ?? 5484);
const shots = !args.has('no-shots');

// ---- facts ------------------------------------------------------------------------------------------------------

const loaded = await loadRom(new Uint8Array(readFileSync(romFile)));
const ex = new Explorer(loaded, FORMATS);
const all = unnamedModelIds(ex);
const ids = args.get('ids') ? args.get('ids')!.split(',').map((s) => Number(s.trim())) : all;
console.log(`model-sheet: ${ex.version.name}, ${ids.length} model ids (${all.length} unnamed ids have a bank 01 model)`);
const { facts, usage } = await collectFacts(ex, ids, resolve(repoRoot, 'conker/src'), (m) => console.log(`  ${m}`));
const { order, cluster } = reviewOrder(facts);

mkdirSync(resolve(out, 'img'), { recursive: true });
mkdirSync(resolve(out, 'tex'), { recursive: true });

// Texture thumbnails: frame 0 of each pool texture the models use (src/formats/texture).
const texDone = new Set<number>();
for (const f of order) {
  for (const t of f.textures) {
    if (texDone.has(t)) continue;
    texDone.add(t);
    try {
      const v = (await ex.decode(`tex/${t}`)).value as TextureValue;
      const img = v.frames[0];
      if (img) writeFileSync(resolve(out, 'tex', `${t}.png`), encodePng(img.rgba, img.w, img.h));
    } catch (e) {
      f.warnings.push(`texture ${t}: ${(e as Error).message}`);
    }
  }
}

// ---- cameras ----------------------------------------------------------------------------------------------------

/** src/render/camera.ts: FOV 40 and fitDistance(); fit() frames the bounding sphere times 1.05. */
const FOV = 40;
function fitDistance(r: number, aspect: number): number {
  const v = (FOV * Math.PI) / 360;
  const hf = Math.atan(Math.tan(v) * aspect);
  return r / Math.sin(Math.min(v, hf));
}
const norm = (v: Vec3): Vec3 => {
  const l = Math.hypot(...v);
  return [v[0] / l, v[1] / l, v[2] / l];
};
/** Directions from the target to the camera. Models face +Z (camera.ts PRESET_DIR). */
const VIEWS: { key: string; label: string; dir: Vec3; head?: boolean }[] = [
  { key: 'front', label: 'Front', dir: [0, 0, 1] },
  { key: 'side', label: 'Side (from +X)', dir: [1, 0, 0] },
  { key: 'back', label: 'Back', dir: [0, 0, -1] },
  { key: 'top', label: 'Above, front-right', dir: norm([0.45, 1.1, 0.8]) },
  { key: 'head', label: 'Head close-up', dir: norm([0.2, 0.12, 1]), head: true },
];

function cameraFor(s: Sphere, dir: Vec3, aspect: number) {
  const r = Math.max(s.radius, 1e-3) * 1.05;
  const d = fitDistance(r, aspect);
  const pos: Vec3 = [s.center[0] + dir[0] * d, s.center[1] + dir[1] * d, s.center[2] + dir[2] * d];
  return { pos, target: s.center, ortho: false };
}

const shotList = new Map<number, SheetShot[]>();

// ---- renders ----------------------------------------------------------------------------------------------------

if (shots) {
  const { chromium } = await import('playwright');
  let server: { close(): Promise<void> } | undefined;
  let url = args.get('url');
  if (!url) {
    const { createServer } = await import('vite');
    const s = await createServer({ root: viewerDir, configFile: resolve(viewerDir, 'vite.config.ts'), server: { port, strictPort: true }, logLevel: 'warn' });
    await s.listen();
    server = s;
    url = `http://localhost:${port}/`;
  }
  const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
  try {
    const page = await browser.newPage({ viewport: { width: vw + 200, height: vh + 200 }, colorScheme: 'light' });
    const errors: string[] = [];
    page.on('pageerror', (e) => errors.push(e.message));
    page.on('console', (m) => m.type() === 'error' && errors.push(m.text()));
    await page.goto(url);
    await page.locator('input[type=file]').setInputFiles(romFile);
    await page.locator('.topbar').waitFor({ timeout: 120_000 });
    // Only the 3D canvas goes into the picture, at a fixed size: hide the panels and the overlaid camera controls.
    await page.addStyleTag({
      content: `.sidebar, .inspector, .mv-panel, .mv-bar { display: none !important; }
        .main, .main.no-insp, .mv { grid-template-columns: 1fr !important; }
        .mv-canvas { flex: none !important; width: ${vw}px !important; height: ${vh}px !important; }
        .mv-canvas > :not(canvas) { visibility: hidden !important; }`,
    });
    const frames = () => page.evaluate(() => new Promise<void>((r) => requestAnimationFrame(() => requestAnimationFrame(() => r()))));
    for (const f of order) {
      const route = assetRoute(f.asset);
      if (!f.triangles) {
        // Nothing to draw: keep the plain link only.
        shotList.set(f.id, [{ key: 'front', label: 'No drawn geometry', hash: formatHash(route, {}) }]);
        console.log(`  ${hex2(f.id)}: no drawn triangles, no renders`);
        continue;
      }
      // Open the model, wait for its own canvas (not the one of the model before).
      await page.evaluate((h) => {
        document.querySelector('.mv-canvas canvas')?.setAttribute('data-sheet-old', '1');
        location.hash = h;
      }, formatHash(route, {}));
      const canvas = page.locator('.mv-canvas canvas:not([data-sheet-old])');
      try {
        await canvas.waitFor({ timeout: 60_000 });
      } catch {
        f.warnings.push('the model view showed no 3D canvas');
        continue;
      }
      const aspect = await canvas.evaluate((c) => (c as HTMLCanvasElement).clientWidth / Math.max(1, (c as HTMLCanvasElement).clientHeight));
      const list: SheetShot[] = [];
      for (const v of VIEWS) {
        if (v.head && !f.head) continue;
        const cam = cameraFor(v.head ? f.head! : f.bounds, v.dir, aspect);
        const hash = formatHash(route, encodeCamera(cam));
        await page.evaluate((h) => (location.hash = h), hash);
        await frames();
        await page.waitForTimeout(250);
        await frames();
        const file = `img/${hex2(f.id).slice(2)}-${v.key}.png`;
        const png = await canvas.screenshot({ path: resolve(out, file) });
        const empty = isBlankPng(new Uint8Array(png)) === true;
        if (empty) f.warnings.push(`the ${v.label.toLowerCase()} render is empty (only the background: one-sided faces are culled from this side)`);
        list.push({ key: v.key, label: v.label, file, hash, empty });
      }
      shotList.set(f.id, list);
      console.log(`  ${hex2(f.id)}: ${list.length} renders`);
    }
    if (errors.length) console.log(`  page errors:\n    ${[...new Set(errors)].slice(0, 20).join('\n    ')}`);
  } finally {
    await browser.close();
    await server?.close();
  }
} else {
  // Without renders the links are still written, and the renders of an earlier run in the same directory are kept,
  // with the view links that run wrote for them (its facts.json): the camera of a render depends on the canvas
  // aspect of that run. A render without an earlier link gets a camera for the --size aspect.
  const earlier = new Map<string, string>();
  try {
    const prev = JSON.parse(readFileSync(resolve(out, 'facts.json'), 'utf8')) as { id: number; shots?: SheetShot[] }[];
    for (const p of prev) for (const s of p.shots ?? []) if (s.file) earlier.set(`${p.id}:${s.key}`, s.hash);
  } catch {
    // no earlier run
  }
  for (const f of order) {
    const route = assetRoute(f.asset);
    shotList.set(
      f.id,
      VIEWS.filter((v) => (!v.head || f.head) && (f.triangles || v.key === 'front')).map((v) => {
        const file = `img/${hex2(f.id).slice(2)}-${v.key}.png`;
        const cam = f.triangles ? encodeCamera(cameraFor(v.head ? f.head! : f.bounds, v.dir, vw / vh)) : {};
        const have = existsSync(resolve(out, file));
        const hash = (have && earlier.get(`${f.id}:${v.key}`)) || formatHash(route, cam);
        const empty = have && isBlankPng(new Uint8Array(readFileSync(resolve(out, file)))) === true;
        if (empty) f.warnings.push(`the ${v.label.toLowerCase()} render is empty (only the background: one-sided faces are culled from this side)`);
        return { key: v.key, label: f.triangles ? v.label : 'No drawn geometry', hash, file: have ? file : undefined, empty };
      }),
    );
  }
}

// ---- the page ---------------------------------------------------------------------------------------------------

// Reviewer notes (a JSON object {"0x1B": "what the render shows"}), kept outside the repository like the sheet.
const notes = args.get('notes') ? (JSON.parse(readFileSync(resolve(args.get('notes')!), 'utf8')) as Record<string, string>) : undefined;
const meta = { version: ex.version.name, date: new Date().toISOString().slice(0, 10), usage, total: all.length, notes };
writeFileSync(resolve(out, 'index.html'), renderHtml(order, cluster, shotList, meta));
writeFileSync(resolve(out, 'model-sheet.csv'), renderCsv(order, cluster, shotList, notes));
writeFileSync(
  resolve(out, 'facts.json'),
  JSON.stringify(order.map((f: ModelFacts) => ({ ...f, cluster: cluster.get(f.id), shots: shotList.get(f.id) })), null, 1),
);
console.log(`model-sheet: wrote ${resolve(out, 'index.html')}, model-sheet.csv and facts.json`);
