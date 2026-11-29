// Cross-browser end-to-end tour of Conker Explorer (Chromium, Firefox and WebKit through Playwright).
//
//   node scripts/e2e.ts [--browsers chromium,firefox,webkit] [--themes light,dark] [--rom us]
//                       [--url http://localhost:5483/ | --port 5483 [--prod]] [--out <dir>] [--json <file>]
//                       [--steps model,code,...] [--coverage] [--a11y-lax]
//
// For each browser and theme it loads the ROM through the drop screen's file input, then visits a fixed tour
// (a model, the largest level with fly mode, a texture, a sound with Play, a voice clip with Play, a sequence
// through the game synth, 30 animation clips with ], text, a script, a plot, a cutscene, the game code listing,
// the big Library trees and Export all; --coverage adds Measure coverage). Each step checks
// for console errors, page errors and error panels, takes a screenshot into --out and records its timing. The
// model step also exports the .glb. An accessibility finding (the lint, or the ? dialog that does not open or
// close) fails the run; --a11y-lax only reports it. At the end it reads the memory: Explorer.stats() from the worker in every
// browser, and performance.measureUserAgentSpecificMemory() where the browser has it (Chromium; the server sends
// the COOP/COEP headers it needs). It prints a table and writes the whole report as JSON.
//
// Without --url it starts its own server: the Vite dev server, or with --prod a production build (vite build
// into <out>/dist) served by vite preview; --prod also reports the bundle sizes. It skips with exit code 0 when
// the ROM is missing. It exits with 1 when a check fails.
//
// The browsers come from `npx playwright install chromium firefox webkit` (~/.cache/ms-playwright). On a
// Linux host that is not Ubuntu, WebKit needs two Ubuntu libraries: scripts/webkit-deps.sh fetches them into
// ~/.cache/conker-explorer/webkit-deps and this script preloads them.
// Screenshots and the report hold game imagery: keep --out outside the repository (the default is the OS temp dir).

import { chromium, firefox, webkit, type BrowserContext, type BrowserType, type Page } from 'playwright';
import { existsSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { homedir, tmpdir } from 'node:os';
import { dirname, join, relative, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { gzipSync } from 'node:zlib';
import { unzipSync } from 'fflate';

const here = dirname(fileURLToPath(import.meta.url));
const root = resolve(here, '..');
const args = new Map<string, string>();
for (let i = 2; i < process.argv.length; i++) {
  const k = process.argv[i].replace(/^--/, '');
  const v = process.argv[i + 1];
  if (v === undefined || v.startsWith('--')) args.set(k, '1');
  else (args.set(k, v), i++);
}
const ver = args.get('rom') ?? 'us';
const romFile = resolve(process.env.CONKER_ROM_DIR ?? resolve(root, '..'), `baserom.${ver}.z64`);
const out = resolve(args.get('out') ?? join(tmpdir(), 'conker-e2e'));
const browsers = (args.get('browsers') ?? 'chromium,firefox,webkit').split(',');
const themes = (args.get('themes') ?? 'light,dark').split(',') as ('light' | 'dark')[];
const onlySteps = args.get('steps')?.split(',');
const [W, H] = (args.get('size') ?? '1600x1000').split('x').map(Number);

if (!existsSync(romFile)) {
  console.log(`e2e: no ROM at ${romFile}: skipped`);
  process.exit(0);
}
mkdirSync(out, { recursive: true });

// ---- server -----------------------------------------------------------------------------------------------

// measureUserAgentSpecificMemory needs a cross-origin isolated page. The app loads nothing from other origins.
// A middleware sets the headers on every response (Vite's own `headers` option misses the /@fs/ files, and WebKit
// then refuses the dev build's worker imports).
const ISOLATION = { 'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp' };
type Use = { middlewares: { use(f: (q: unknown, r: { setHeader(k: string, v: string): void }, next: () => void) => void): void } };
const isolate = () => {
  // Returns nothing: a function returned from configureServer would run as a late middleware hook.
  const add = (s: Use): void => {
    s.middlewares.use((_q, r, next) => {
      for (const [k, v] of Object.entries(ISOLATION)) r.setHeader(k, v);
      next();
    });
  };
  return { name: 'e2e-isolation', configureServer: add, configurePreviewServer: add };
};

interface Bundle {
  files: { file: string; bytes: number; gzip: number }[];
  /** The chunks index.html loads before anything is opened (the entry and its static imports). */
  initial: string[];
  totals: { all: number; allGzip: number; initial: number; initialGzip: number };
}

async function startServer(): Promise<{ url: string; close: () => Promise<void>; bundle?: Bundle }> {
  if (args.get('url')) return { url: args.get('url')!, close: async () => undefined };
  const vite = await import('vite');
  const port = Number(args.get('port') ?? 5483);
  if (args.get('prod')) {
    const outDir = join(out, 'dist');
    await vite.build({ root, logLevel: 'warn', build: { outDir, emptyOutDir: true, manifest: true } });
    const bundle = bundleReport(outDir);
    const srv = await vite.preview({ root, build: { outDir }, plugins: [isolate()], preview: { port, strictPort: true }, logLevel: 'warn' });
    const url = srv.resolvedUrls?.local[0] ?? `http://localhost:${port}/`;
    return { url, bundle, close: () => new Promise<void>((r) => srv.httpServer.close(() => r())) };
  }
  const srv = await vite.createServer({ root, logLevel: 'warn', plugins: [isolate()], server: { port, strictPort: true } });
  await srv.listen();
  return { url: srv.resolvedUrls?.local[0] ?? `http://localhost:${port}/`, close: () => srv.close() };
}

function bundleReport(dir: string): Bundle {
  const files: Bundle['files'] = [];
  const walk = (d: string) => {
    for (const n of readdirSync(d)) {
      const p = join(d, n);
      if (statSync(p).isDirectory()) walk(p);
      else if (!n.endsWith('.map') && !p.includes('.vite')) {
        const b = readFileSync(p);
        files.push({ file: relative(dir, p), bytes: b.length, gzip: gzipSync(b).length });
      }
    }
  };
  walk(dir);
  files.sort((a, b) => b.bytes - a.bytes);
  type Chunk = { file: string; imports?: string[]; css?: string[]; isEntry?: boolean };
  const manifest = JSON.parse(readFileSync(join(dir, '.vite/manifest.json'), 'utf8')) as Record<string, Chunk>;
  const initial = new Set<string>();
  const visit = (key: string) => {
    const c = manifest[key];
    if (!c || initial.has(c.file)) return;
    initial.add(c.file);
    for (const css of c.css ?? []) initial.add(css);
    for (const i of c.imports ?? []) visit(i);
  };
  for (const [k, c] of Object.entries(manifest)) if (c.isEntry) visit(k);
  initial.add('index.html');
  // The explorer worker starts with the page: a separate bundle that the manifest does not list as an import.
  for (const f of [...initial]) {
    if (!f.endsWith('.js')) continue;
    for (const m of readFileSync(join(dir, f), 'utf8').matchAll(/\bworker-[\w-]+\.js/g)) initial.add(`assets/${m[0]}`);
  }
  const sum = (l: Bundle['files'], k: 'bytes' | 'gzip') => l.reduce((s, f) => s + f[k], 0);
  const init = files.filter((f) => initial.has(f.file));
  return { files, initial: [...initial], totals: { all: sum(files, 'bytes'), allGzip: sum(files, 'gzip'), initial: sum(init, 'bytes'), initialGzip: sum(init, 'gzip') } };
}

// ---- browsers ---------------------------------------------------------------------------------------------

const TYPES: Record<string, BrowserType> = { chromium, firefox, webkit };

/**
 * A fresh persistent profile per run: WebKit has no OPFS in Playwright's ephemeral contexts, and a profile lets
 * the tour check that a reload finds the ROM saved in OPFS.
 */
async function launch(name: string, theme: 'light' | 'dark'): Promise<{ context: BrowserContext; profile: string }> {
  const profile = mkdtempSync(join(tmpdir(), `conker-e2e-${name}-`));
  const opts = { viewport: { width: W, height: H }, colorScheme: theme, acceptDownloads: true } as const;
  if (name === 'chromium') {
    // Full Chromium in its new headless mode (the headless shell has no measureUserAgentSpecificMemory), with the
    // same software GL as scripts/shot.ts so the pictures do not depend on the host GPU. The eager flag makes
    // measureUserAgentSpecificMemory resolve at once instead of at the next GC.
    const args = ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--enable-blink-features=ForceEagerMeasureMemory'];
    return { profile, context: await chromium.launchPersistentContext(profile, { ...opts, channel: 'chromium', args }) };
  }
  if (name === 'webkit' && process.platform === 'linux') {
    const lib = join(homedir(), '.cache/conker-explorer/webkit-deps/lib');
    if (existsSync(lib)) {
      // Playwright's WebKit build targets Ubuntu 24.04; on other distributions it misses ICU 74 and libjpeg 8.
      process.env.PLAYWRIGHT_SKIP_VALIDATE_HOST_REQUIREMENTS = '1';
      const pre = ['libicudata.so.74', 'libicuuc.so.74', 'libicui18n.so.74', 'libjpeg.so.8'].map((f) => join(lib, f));
      return { profile, context: await webkit.launchPersistentContext(profile, { ...opts, env: { ...process.env, LD_PRELOAD: pre.join(':') } as Record<string, string> }) };
    }
  }
  return { profile, context: await TYPES[name].launchPersistentContext(profile, opts) };
}

// ---- the tour ---------------------------------------------------------------------------------------------

interface StepResult {
  step: string;
  asset?: string;
  ok: boolean;
  /** Milliseconds from opening the asset to its view being ready (the first frame for a 3D view). */
  ms?: number;
  /** Milliseconds for the whole step, with its checks (orbit, play, export...). */
  totalMs?: number;
  errors: string[];
  notes: string[];
  metrics?: Record<string, number | string | boolean>;
  memory?: Record<string, unknown>;
  shot?: string;
}

type Ctx = { page: Page; ids: Map<string, string[]>; sizes: Map<string, number>; shotBase: string };

interface Step {
  key: string;
  /** Format ids to take the asset from, in order of preference. */
  formats: string[];
  prefer?: string;
  pick?: 'first' | 'largest';
  /** Waits until the view is ready; returns extra metrics. Throws on failure. */
  run: (c: Ctx, r: StepResult) => Promise<void>;
}

const VIEW = '.viewer-body';

/** Waits for the routed view to show and fails on an error panel. */
/** When the current step started, and when its view was ready (set by viewReady). */
let stepStart = 0;
let readyAt = 0;

async function viewReady(page: Page, selector: string, timeout = 30_000) {
  const err = page.locator('.center .empty.error, .viewer-body .error').first();
  await Promise.race([
    page.locator(selector).first().waitFor({ state: 'visible', timeout }),
    err.waitFor({ state: 'visible', timeout }).then(async () => {
      throw new Error(`error panel: ${(await err.textContent())?.slice(0, 200)}`);
    }),
  ]);
  if (!readyAt) readyAt = Date.now();
}

/** Runs `action` in the page and records the frame gaps meanwhile (main-thread responsiveness). */
async function frameGaps(page: Page, action: string): Promise<{ frames: number; maxGap: number; p95Gap: number; ms: number }> {
  return page.evaluate(async (src) => {
    const gaps: number[] = [];
    let last = performance.now();
    let run = true;
    const tick = (t: number) => {
      gaps.push(t - last);
      last = t;
      if (run) requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
    const t0 = performance.now();
    await (0, eval)(`(async () => { ${src} })()`);
    const ms = performance.now() - t0;
    run = false;
    await new Promise((r) => requestAnimationFrame(r));
    const s = [...gaps].sort((a, b) => a - b);
    return { frames: gaps.length, maxGap: Math.round(s[s.length - 1] ?? 0), p95Gap: Math.round(s[Math.floor(s.length * 0.95)] ?? 0), ms: Math.round(ms) };
  }, action);
}

/** Scrolls an element from top to bottom in 40 frames. */
const scrollThrough = (sel: string) => `
  const el = document.querySelector(${JSON.stringify(sel)});
  if (!el) throw new Error('no ${sel}');
  const max = el.scrollHeight - el.clientHeight;
  for (let i = 0; i <= 40; i++) {
    el.scrollTop = (max * i) / 40;
    el.dispatchEvent(new Event('scroll'));
    await new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r)));
  }`;

async function playAndStop(page: Page, button: string, r: StepResult, timeout: number) {
  const b = page.locator(button).first();
  await b.waitFor({ state: 'visible', timeout: 30_000 });
  await page.waitForFunction((sel) => !(document.querySelector(sel) as HTMLButtonElement | null)?.disabled, button, { timeout: 30_000 });
  const t0 = Date.now();
  await b.click();
  // Every play button turns into a Stop button while it plays.
  await page.waitForFunction((sel) => /Stop/.test(document.querySelector(sel)?.textContent ?? ''), button, { timeout });
  r.metrics = { ...r.metrics, playStartMs: Date.now() - t0 };
  const ctxState = await page.evaluate(() => (globalThis as { __audioStates?: string[] }).__audioStates?.join(',') ?? '');
  if (ctxState) r.notes.push(`AudioContext states: ${ctxState}`);
  await page.waitForTimeout(600);
  await b.click();
}

const STEPS: Step[] = [
  {
    key: 'model',
    formats: ['model'],
    prefer: 't/1/0',
    run: async ({ page }, r) => {
      await viewReady(page, `${VIEW} canvas[data-rendered]`);
      // Export the .glb through the inspector's UI-side exporter.
      const t0 = Date.now();
      const [dl] = await Promise.all([page.waitForEvent('download', { timeout: 60_000 }), page.locator('button[data-export="glb"]').click()]);
      const path = await dl.path();
      const name = dl.suggestedFilename();
      let file = new Uint8Array(readFileSync(path));
      r.metrics = { ...r.metrics, glbMs: Date.now() - t0, glbBytes: file.length, glbName: name };
      // Several files come as a zip (download.ts saveFiles): the .glb must be in it.
      if (name.endsWith('.zip')) {
        const glbs = Object.entries(unzipSync(file)).filter(([n]) => n.endsWith('.glb'));
        if (glbs.length !== 1) throw new Error(`the export zip holds ${glbs.length} .glb files`);
        file = glbs[0][1];
        r.metrics = { ...r.metrics, glbBytes: file.length, glbName: `${name}/${glbs[0][0]}` };
      }
      const head = Buffer.from(file.subarray(0, 4)).toString('latin1');
      if (head !== 'glTF') throw new Error(`export is not a .glb (magic ${JSON.stringify(head)})`);
    },
  },
  {
    key: 'level',
    formats: ['levelmodels'],
    pick: 'largest',
    run: async ({ page }, r) => {
      await viewReady(page, `${VIEW} canvas[data-rendered]`, 60_000);
      // Orbit for a while and look at the frame gaps.
      const box = await page.locator(`${VIEW} canvas`).first().boundingBox();
      if (box) {
        const cx = box.x + box.width / 2;
        const cy = box.y + box.height / 2;
        await page.mouse.move(cx, cy);
        await page.mouse.down();
        const g = frameGaps(page, 'await new Promise((r) => setTimeout(r, 1200));');
        for (let i = 0; i < 20; i++) await page.mouse.move(cx + i * 12, cy + Math.sin(i / 3) * 40, { steps: 2 });
        await page.mouse.up();
        const gaps = await g;
        r.metrics = { ...r.metrics, orbitMaxGap: gaps.maxGap, orbitP95Gap: gaps.p95Gap, orbitFrames: gaps.frames };
      }
      // Wheel zoom must not scroll the page.
      await page.mouse.wheel(0, -300);
      const sy = await page.evaluate(() => document.scrollingElement?.scrollTop ?? 0);
      if (sy !== 0) throw new Error(`wheel scrolled the page (${sy})`);
      // Fly mode asks for pointer lock (a headless browser may refuse it: the rig then looks by dragging).
      const fly = page.locator(`${VIEW} button`, { hasText: /^Fly$/ }).first();
      if (await fly.count()) {
        await fly.click();
        await page.keyboard.down('w');
        await page.waitForTimeout(300);
        await page.keyboard.up('w');
        r.metrics = { ...r.metrics, pointerLocked: await page.evaluate(() => !!document.pointerLockElement) };
        await page.keyboard.press('Escape');
        await page.waitForTimeout(100);
        if (await page.evaluate(() => !!document.pointerLockElement)) throw new Error('Esc did not leave fly mode');
      }
    },
  },
  { key: 'texture', formats: ['texture'], prefer: 'tex/1', run: async ({ page }) => viewReady(page, `${VIEW} canvas`) },
  {
    key: 'sound',
    formats: ['audio-sound'],
    prefer: 'snd/0',
    run: async ({ page }, r) => {
      await viewReady(page, `${VIEW} canvas`);
      await playAndStop(page, `${VIEW} .au-play`, r, 5_000);
    },
  },
  {
    key: 'voice',
    formats: ['voice'],
    prefer: 't/22/1',
    run: async ({ page }, r) => {
      await viewReady(page, `${VIEW} canvas`);
      await page.waitForFunction(() => !document.querySelector('.viewer-body')?.textContent?.includes('Decoding audio…'), undefined, { timeout: 20_000 });
      const err = await page.locator(`${VIEW} .error`).count();
      if (err) throw new Error(`voice: ${await page.locator(`${VIEW} .error`).first().textContent()}`);
      await playAndStop(page, `${VIEW} .btn.primary`, r, 5_000);
    },
  },
  {
    key: 'sequence',
    formats: ['audio-seq'],
    prefer: 'seq/2',
    run: async ({ page }, r) => {
      await viewReady(page, `${VIEW} canvas`);
      // The game synth: the wasm module, the RSP microcode and the bank load on the first play.
      const before = await page.evaluate(() => (globalThis as { __audioBuffers?: number }).__audioBuffers ?? 0);
      await playAndStop(page, `${VIEW} .au-play`, r, 30_000);
      // The synth schedules one AudioBuffer per pull of PCM from its worker.
      const buffers = (await page.evaluate(() => (globalThis as { __audioBuffers?: number }).__audioBuffers ?? 0)) - before;
      r.metrics = { ...r.metrics, pcmBuffers: buffers };
      if (!buffers) throw new Error('the game synth scheduled no audio');
    },
  },
  {
    key: 'anim',
    formats: ['anim-clip'],
    prefer: 't/2/0/0',
    run: async ({ page }, r) => {
      await viewReady(page, `${VIEW} canvas`);
      // Step with ] until 30 clips were shown: each 3D view makes a WebGL context. Browsers keep about 16 live
      // ones and warn when they drop the oldest, so a view that does not release its context fails here. A clip
      // is two assets in the tree, its header and its frames (t/2/<owner>/<2n> and <2n+1>): both show the clip.
      const route = () => page.evaluate(() => location.hash.split('?')[0]);
      const title = () => page.evaluate(() => document.querySelector('.viewer-head h2')?.getAttribute('title') ?? '');
      const clipOf = (h: string) => h.replace(/^#\/a\/(t\/\d+\/\d+)\/(\d+)$/, (_m, o: string, k: string) => `${o}/${Number(k) >> 1}`);
      const gl0 = await page.evaluate(() => (globalThis as { __glContexts?: number }).__glContexts ?? 0);
      const first = await route();
      const assets = new Set([first]);
      const clips = new Set([clipOf(first)]);
      await page.locator('.sidebar .tree').focus();
      let presses = 0;
      while (clips.size < 30) {
        if (presses === 90) throw new Error(`] showed ${clips.size} clips in ${presses} presses`);
        const [h0, t0] = [await route(), await title()];
        await page.keyboard.press(']');
        presses++;
        // The route must move to an asset not seen yet, and the view must follow it.
        await page.waitForFunction((h) => location.hash.split('?')[0] !== h, h0, { timeout: 5_000 }).catch(() => {
          throw new Error(`] did not move from ${h0} (press ${presses})`);
        });
        const h = await route();
        if (assets.has(h)) throw new Error(`] went back to ${h}`);
        assets.add(h);
        clips.add(clipOf(h));
        await page.waitForFunction((t) => (document.querySelector('.viewer-head h2')?.getAttribute('title') ?? '') !== t, t0, { timeout: 10_000 });
        await viewReady(page, `${VIEW} canvas`);
        await page.waitForTimeout(60);
      }
      const gl = await page.evaluate(() => ({ made: (globalThis as { __glContexts?: number }).__glContexts ?? 0, canvases: document.querySelectorAll('canvas').length }));
      r.metrics = { ...r.metrics, presses, assets: assets.size, clips: clips.size, glContextsMade: gl.made - gl0, canvases: gl.canvases };
      if (gl.made - gl0 < 16) throw new Error(`only ${gl.made - gl0} WebGL contexts were made: the views did not each make their own`);
    },
  },
  { key: 'text', formats: ['menutext', 'contexttext'], run: async ({ page }) => viewReady(page, `${VIEW} > *`) },
  { key: 'script', formats: ['taskscript'], run: async ({ page }) => viewReady(page, `${VIEW} > *`) },
  { key: 'plot', formats: ['spawnpaths', 'pathgraph'], run: async ({ page }) => viewReady(page, `${VIEW} canvas`) },
  { key: 'cutscene', formats: ['cutscene'], run: async ({ page }) => viewReady(page, `${VIEW} > *`) },
  {
    key: 'code',
    formats: ['code'],
    prefer: 'game/code',
    run: async ({ page }, r) => {
      await viewReady(page, `${VIEW} .cv-row`, 60_000);
      const g = await frameGaps(page, scrollThrough('.cv-list'));
      // At the bottom, the last row must be rendered and inside the scrolled area. (Firefox drops the height of
      // an element taller than about 17.9 million px altogether; Chromium and WebKit cap it at 33.5 million.)
      const reach = await page.evaluate(async () => {
        const el = document.querySelector('.cv-list')!;
        el.scrollTop = el.scrollHeight;
        el.dispatchEvent(new Event('scroll'));
        await new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r)));
        // Positions from the layout: Chromium and Firefox serialize a large style length in exponent form
        // ("1.12043e+07px"), which loses the last digits.
        const inner = (el.firstElementChild as HTMLElement).getBoundingClientRect();
        const view = el.getBoundingClientRect();
        const rows = Math.floor(inner.height / 20);
        const last = Math.max(...[...el.querySelectorAll<HTMLElement>('.cv-row')].map((r) => r.getBoundingClientRect().bottom));
        // The last row ends 8 px above the end of the list (the list's bottom margin) and inside the view.
        return { rows, gapBelowLastRow: Math.round(inner.bottom - last), lastRowInView: last <= view.bottom + 1, scrollHeight: el.scrollHeight };
      });
      r.metrics = { ...r.metrics, scrollMaxGap: g.maxGap, scrollP95Gap: g.p95Gap, rows: reach.rows, listingPx: reach.rows * 20, scrollHeight: reach.scrollHeight };
      // (Firefox rounds positions this far down to a pixel or so.)
      if (Math.abs(reach.gapBelowLastRow - 8) > 2 || !reach.lastRowInView) {
        throw new Error(`the end of the listing cannot be reached: ${JSON.stringify(reach)}`);
      }
    },
  },
];

/**
 * The big trees: open the Library's Textures and Animation categories (7,000+ and 6,000+ rows at one click), time
 * the click, scroll through them, then the ROM tree's texture pool groups.
 */
async function treeStep(page: Page, r: StepResult) {
  const rowsNow = () => page.evaluate(() => Math.round(parseFloat(getComputedStyle(document.querySelector('.sidebar .tree')!.firstElementChild!).height) / 24));
  const m: Record<string, number> = {};
  // Start from a collapsed Library: no asset selected (the tree expands the selected asset's category), and a
  // fresh tree (each tab has its own).
  await page.evaluate(() => (location.hash = '#/'));
  await page.locator('.side-head button', { hasText: 'ROM' }).click();
  await page.locator('.side-head button', { hasText: 'Library' }).click();
  for (const cat of ['Textures', 'Animations']) {
    const row = page.locator('.sidebar .tree .row', { has: page.locator('.lbl', { hasText: new RegExp(`^${cat}$`) }) }).first();
    if (!(await row.count())) continue;
    const before = await rowsNow();
    const t0 = Date.now();
    await row.click();
    await page.waitForFunction((b) => parseFloat(getComputedStyle(document.querySelector('.sidebar .tree')!.firstElementChild!).height) / 24 > b + 100, before);
    m[`${cat.toLowerCase()}OpenMs`] = Date.now() - t0;
    m[`${cat.toLowerCase()}Rows`] = (await rowsNow()) - before;
    // Collapse it again, so that the next category row is on screen (the tree is virtualized).
    await row.click();
  }
  await page.locator('.sidebar .tree .row', { has: page.locator('.lbl', { hasText: /^Textures$/ }) }).first().click();
  const g = await frameGaps(page, scrollThrough('.sidebar .tree'));
  m.scrollMaxGap = g.maxGap;
  m.scrollP95Gap = g.p95Gap;
  m.rowsInDom = await page.locator('.sidebar .tree .row').count();
  r.metrics = m;
  if (m.rowsInDom > 400) throw new Error(`the tree rendered ${m.rowsInDom} rows: not virtualized`);
}

/**
 * Export All for one small category, from the start page's buttons. The page has no showSaveFilePicker here
 * (the init script removes Chromium's: a headless browser cannot answer the file dialog), so this checks the
 * fallback that the browsers without the picker use: the zip streams into OPFS and downloads from there.
 */
async function exportAllStep(page: Page, r: StepResult) {
  await page.evaluate(() => (location.hash = '#/'));
  const t0 = Date.now();
  await page.locator('.center button', { hasText: /^Export Fonts$/ }).click();
  const dialog = page.locator('[role=dialog]');
  const [dl] = await Promise.all([page.waitForEvent('download', { timeout: 60_000 }), dialog.locator('button.primary', { hasText: /^Export$/ }).click()]);
  const path = await dl.path();
  const head = readFileSync(path).subarray(0, 2).toString('latin1');
  r.metrics = { zipMs: Date.now() - t0, zipBytes: statSync(path).size, zipName: dl.suggestedFilename() };
  if (head !== 'PK') throw new Error(`the export is not a zip (${JSON.stringify(head)})`);
  await dialog.locator('button', { hasText: 'Close' }).click();
  // The scratch zip has a name of its own (two tabs never share one) and stays until its download is done.
  const scratch = await page.evaluate(async () => {
    const out: string[] = [];
    const d = (await navigator.storage.getDirectory()) as unknown as { keys(): AsyncIterable<string> };
    for await (const n of d.keys()) if (/^export\./.test(n)) out.push(n);
    return out;
  });
  r.metrics.scratch = scratch.join(',');
  if (scratch.length !== 1 || !/^export\.[\w-]+\.part$/.test(scratch[0]) || scratch[0] === 'export.zip.part') throw new Error(`OPFS scratch files: ${JSON.stringify(scratch)}`);
}

/**
 * Opt-in (--coverage, or coverage in --steps): Measure coverage decodes every asset in the worker. It times the
 * run and reads the memory afterwards, the worker's high-water mark in a session.
 */
async function coverageStep(page: Page, r: StepResult) {
  // The page must stay responsive while the worker decodes: record the frame gaps meanwhile.
  const g = await frameGaps(
    page,
    `document.querySelector('.topbar .meter').click();
     while (!document.querySelector('.topbar .meter')?.textContent?.includes('identified')) await new Promise((r) => setTimeout(r, 100));`,
  );
  r.metrics = { coverageMs: g.ms, maxGap: g.maxGap, p95Gap: g.p95Gap, identified: (await page.locator('.topbar .meter').textContent())?.trim() ?? '' };
  r.memory = await memory(page);
}

/** A small accessibility lint (no axe-core: the project adds no dependencies). */
const A11Y_LINT = `
  const out = [];
  const name = (el) => (el.getAttribute('aria-label') || el.getAttribute('title') || el.textContent || '').trim();
  for (const el of document.querySelectorAll('button')) if (!name(el)) out.push('button without a name: ' + el.outerHTML.slice(0, 80));
  for (const el of document.querySelectorAll('input:not([type=hidden]), select, textarea')) {
    const id = el.id && document.querySelector('label[for="' + el.id + '"]');
    if (el.hidden || el.type === 'file') continue;
    if (!el.getAttribute('aria-label') && !el.getAttribute('title') && !id && !el.closest('label')) out.push('form control without a label: ' + el.outerHTML.slice(0, 80));
  }
  for (const el of document.querySelectorAll('canvas')) if (!el.getAttribute('aria-label') && !el.getAttribute('aria-hidden') && !el.closest('[aria-hidden=true]')) out.push('canvas without aria-label: ' + (el.className || el.parentElement?.className || ''));
  for (const el of document.querySelectorAll('[tabindex]')) if (Number(el.getAttribute('tabindex')) > 0) out.push('positive tabindex: ' + el.tagName);
  for (const el of document.querySelectorAll('[onclick], div[role=button], span[role=button]')) if (el.tagName !== 'BUTTON' && !el.hasAttribute('tabindex')) out.push('clickable without tabindex: ' + el.tagName);
  const ids = new Map();
  for (const el of document.querySelectorAll('[id]')) ids.set(el.id, (ids.get(el.id) || 0) + 1);
  for (const [id, n] of ids) if (n > 1) out.push('duplicate id ' + id);
  for (const el of document.querySelectorAll('[role=tablist]')) if (!el.querySelector('[role=tab]')) out.push('role=tablist without role=tab children');
  // Text contrast (WCAG AA: 4.5:1, 3:1 from 18.66 px bold or 24 px): each element with its own text against the
  // first opaque background up the tree. Canvas pictures and disabled controls are not checked.
  const rgb = (c) => (c.match(/[\d.]+/g) || []).map(Number);
  const lum = ([r, g, b]) => {
    const f = (x) => ((x /= 255) <= 0.03928 ? x / 12.92 : ((x + 0.055) / 1.055) ** 2.4);
    return 0.2126 * f(r) + 0.7152 * f(g) + 0.0722 * f(b);
  };
  const bgOf = (el) => {
    for (let e = el; e; e = e.parentElement) {
      const c = rgb(getComputedStyle(e).backgroundColor);
      if (c.length >= 3 && (c.length < 4 || c[3] > 0.9)) return c;
    }
    return [255, 255, 255];
  };
  const low = new Map();
  for (const el of document.querySelectorAll('body *')) {
    if (![...el.childNodes].some((n) => n.nodeType === 3 && n.textContent.trim())) continue;
    if (el.closest('[disabled], [aria-hidden=true], option')) continue;
    const cs = getComputedStyle(el);
    if (cs.visibility === 'hidden' || cs.display === 'none' || Number(cs.opacity) === 0) continue;
    const fg = rgb(cs.color);
    const L1 = lum(fg.slice(0, 3)), L2 = lum(bgOf(el).slice(0, 3));
    const ratio = (Math.max(L1, L2) + 0.05) / (Math.min(L1, L2) + 0.05);
    const px = parseFloat(cs.fontSize), bold = Number(cs.fontWeight) >= 700;
    const need = px >= 24 || (bold && px >= 18.66) ? 3 : 4.5;
    if (ratio < need) {
      const k = (el.className && typeof el.className === 'string' ? '.' + el.className.split(' ')[0] : el.tagName.toLowerCase()) + ' ' + ratio.toFixed(2) + ':1';
      low.set(k, (low.get(k) || 0) + 1);
    }
  }
  for (const [k, n] of low) out.push('low contrast ' + k + (n > 1 ? ' ×' + n : ''));
  if (!document.documentElement.lang) out.push('<html> has no lang');
  if (!document.title) out.push('no <title>');
  return [...new Set(out)];
`;

interface RunResult {
  browser: string;
  version: string;
  theme: string;
  ok: boolean;
  load: { indexMs?: number; worker?: Record<string, number>; firstPaintMs?: number; reloadMs?: number; trees?: Record<string, number> };
  steps: StepResult[];
  memory: Record<string, unknown>;
  a11y: string[];
  env: Record<string, unknown>;
  errors: string[];
}

async function tour(browserName: string, theme: 'light' | 'dark', url: string): Promise<RunResult> {
  const { context, profile } = await launch(browserName, theme);
  const res: RunResult = { browser: browserName, version: context.browser()?.version() ?? '', theme, ok: true, load: {}, steps: [], memory: {}, a11y: [], env: {}, errors: [] };
  const page = context.pages()[0] ?? (await context.newPage());
  let errs: string[] = [];
  // Firefox warns "WebGL context was lost." when a view is closed: ModelViewer.dispose() calls forceContextLoss()
  // to give the context back at once. It also hints at "scroll-linked positioning" for the virtualized lists.
  const ignore = (t: string) => /Download the Preact DevTools|\[vite\]|WebGL context was lost\.|scroll-linked positioning effect/.test(t);
  page.on('console', (m) => {
    if ((m.type() === 'error' || m.type() === 'warning') && !ignore(m.text())) errs.push(`${m.type()}: ${m.text().slice(0, 300)}`);
  });
  page.on('pageerror', (e) => errs.push(`pageerror: ${e.message.slice(0, 300)}`));
  page.on('requestfailed', (q) => !/favicon/.test(q.url()) && errs.push(`requestfailed: ${q.url()} ${q.failure()?.errorText}`));
  // No save picker: see exportAllStep.
  await page.addInitScript(() => delete (globalThis as { showSaveFilePicker?: unknown }).showSaveFilePicker);
  // Counts the WebGL contexts the page makes (one per canvas; the anim step checks that the views make and drop them).
  await page.addInitScript(() => {
    const g = globalThis as { __glContexts?: number };
    g.__glContexts = 0;
    const seen = new WeakSet<object>();
    const get = HTMLCanvasElement.prototype.getContext;
    HTMLCanvasElement.prototype.getContext = function (this: HTMLCanvasElement, kind: string, ...a: unknown[]) {
      const c = (get as (this: HTMLCanvasElement, k: string, ...a: unknown[]) => RenderingContext | null).call(this, kind, ...a);
      if (c && /webgl/.test(kind) && !seen.has(c)) (seen.add(c), g.__glContexts!++);
      return c;
    } as typeof get;
  });
  // Records each AudioContext's state after resume, so a muted or blocked context shows in the report.
  await page.addInitScript(() => {
    const A = globalThis.AudioContext;
    if (!A) return;
    const states: string[] = [];
    (globalThis as { __audioStates?: string[] }).__audioStates = states;
    const resume = A.prototype.resume;
    A.prototype.resume = function (this: AudioContext) {
      return resume.call(this).finally(() => states.push(this.state));
    };
    const g = globalThis as { __audioBuffers?: number };
    g.__audioBuffers = 0;
    const create = BaseAudioContext.prototype.createBuffer;
    BaseAudioContext.prototype.createBuffer = function (this: BaseAudioContext, ...a: Parameters<typeof create>) {
      g.__audioBuffers!++;
      return create.apply(this, a);
    };
  });
  const shotBase = join(out, `${browserName}-${theme}`);
  try {
    const t0 = Date.now();
    await page.goto(url);
    await page.locator('input[type=file]').waitFor({ state: 'attached', timeout: 30_000 });
    res.load.firstPaintMs = Date.now() - t0;
    res.env = await page.evaluate(() => {
      const gl = document.createElement('canvas').getContext('webgl2');
      // Firefox deprecates the debug extension (and warns); it returns the real renderer for RENDERER already.
      const dbg = /Firefox/.test(navigator.userAgent) ? null : gl?.getExtension('WEBGL_debug_renderer_info');
      return {
        ua: navigator.userAgent,
        webgl2: !!gl,
        renderer: gl ? String(gl.getParameter(dbg ? dbg.UNMASKED_RENDERER_WEBGL : gl.RENDERER)) : '',
        maxTexture: gl ? Number(gl.getParameter(gl.MAX_TEXTURE_SIZE)) : 0,
        opfs: !!navigator.storage?.getDirectory,
        createWritable: typeof FileSystemFileHandle !== 'undefined' && 'createWritable' in FileSystemFileHandle.prototype,
        showSaveFilePicker: 'showSaveFilePicker' in globalThis,
        audioWorklet: typeof AudioWorkletNode !== 'undefined',
        crossOriginIsolated: globalThis.crossOriginIsolated,
        measureMemory: 'measureUserAgentSpecificMemory' in performance,
        pointerLock: 'requestPointerLock' in Element.prototype,
      };
    });
    await page.screenshot({ path: `${shotBase}-00-drop.png` });
    const t1 = Date.now();
    await page.locator('input[type=file]').setInputFiles(romFile);
    await page.locator('.topbar').waitFor({ timeout: 120_000 });
    res.load.indexMs = Date.now() - t1;
    const sum = await page.evaluate(() => (globalThis as unknown as { conker: { summary: { timings: Record<string, number>; cached?: boolean; issues: string[] } } }).conker.summary);
    res.load.worker = Object.fromEntries(Object.entries(sum.timings).map(([k, v]) => [k, Math.round(v)]));
    if (!sum.cached) res.errors.push('the ROM was not saved in OPFS');
    // What the start-up spends after the worker's part: building and copying the two trees.
    res.load.trees = await page.evaluate(async () => {
      const c = (globalThis as unknown as { conker: { client: { tree(k: string): Promise<unknown> } } }).conker.client;
      const out: Record<string, number> = {};
      for (const k of ['library', 'rom']) {
        const t = performance.now();
        await c.tree(k);
        out[k] = Math.round(performance.now() - t);
      }
      return out;
    });
    res.memory.afterLoad = await memory(page);
    if (errs.length) res.errors.push(...errs.map((e) => `load: ${e}`));
    errs = [];

    // Asset ids per format, and sizes from the ROM tree.
    const lists = await page.evaluate(async () => {
      const c = (globalThis as unknown as { conker: { client: { assetList(c: null): Promise<{ id: string; format: string; label: string }[]>; tree(k: string): Promise<unknown> } } }).conker.client;
      const all = await c.assetList(null);
      const sizes: [string, number][] = [];
      const walk = (n: { asset?: string; bytes?: number; children?: unknown[] }) => {
        if (n.asset && n.bytes) sizes.push([n.asset, n.bytes]);
        for (const k of n.children ?? []) walk(k as typeof n);
      };
      walk((await c.tree('rom')) as Parameters<typeof walk>[0]);
      return { all, sizes };
    });
    const ids = new Map<string, string[]>();
    const labels = new Map(lists.all.map((a) => [a.id, a.label]));
    for (const a of lists.all) (ids.get(a.format) ?? ids.set(a.format, []).get(a.format)!).push(a.id);
    const sizes = new Map(lists.sizes);

    let n = 1;
    for (const s of STEPS) {
      if (onlySteps && !onlySteps.includes(s.key)) continue;
      const r: StepResult = { step: s.key, ok: true, errors: [], notes: [] };
      res.steps.push(r);
      const pool = s.formats.flatMap((f) => ids.get(f) ?? []);
      const id = s.prefer && pool.includes(s.prefer) ? s.prefer : s.pick === 'largest' ? pool.sort((a, b) => (sizes.get(b) ?? 0) - (sizes.get(a) ?? 0))[0] : pool[0];
      if (!id) {
        // The prototypes do not decode every kind yet (ECTS has no models): a skip there, a failure on retail.
        if (ver === 'us' || ver === 'eu') {
          r.ok = false;
          r.errors.push(`no asset of ${s.formats.join('/')}`);
        } else r.notes.push(`skipped: this ROM has no ${s.formats.join('/')} asset`);
        continue;
      }
      r.asset = id;
      errs = [];
      const t = (stepStart = Date.now());
      readyAt = 0;
      try {
        // The old view stays until the route changes: wait for the new asset's title. From then on the pane shows
        // "Decoding…" or the new view (App clears the decoded value before it loads the new asset's info).
        await page.evaluate((h) => (location.hash = h), `#/a/${id}`);
        await page.waitForFunction((l) => document.querySelector('.viewer-head h2')?.getAttribute('title') === l, labels.get(id) ?? '', { timeout: 30_000 });
        await s.run({ page, ids, sizes, shotBase }, r);
        r.totalMs = Date.now() - t;
        r.ms = readyAt ? readyAt - stepStart : r.totalMs;
      } catch (e) {
        r.ok = false;
        r.errors.push(String((e as Error).message ?? e).split('\n')[0].slice(0, 300));
      }
      await page.waitForTimeout(300);
      // The accessibility lint on every view; each finding once per run, with the first step that showed it.
      for (const f of (await page.evaluate(`(() => { ${A11Y_LINT} })()`).catch(() => [])) as string[]) {
        if (!res.a11y.some((x) => x.endsWith(`: ${f}`))) res.a11y.push(`${s.key}: ${f}`);
      }
      r.shot = `${shotBase}-${String(n++).padStart(2, '0')}-${s.key}.png`;
      await page.screenshot({ path: r.shot }).catch((e) => r.errors.push(`screenshot: ${e.message}`));
      r.errors.push(...errs);
      if (r.errors.length) r.ok = false;
    }
    for (const [key, fn] of [
      ['tree', treeStep],
      ['exportall', exportAllStep],
      ['coverage', coverageStep],
    ] as const) {
      if (onlySteps ? !onlySteps.includes(key) : key === 'coverage' && !args.get('coverage')) continue;
      const r: StepResult = { step: key, ok: true, errors: [], notes: [] };
      res.steps.push(r);
      errs = [];
      const t = Date.now();
      try {
        await fn(page, r);
        r.ms = r.totalMs = Date.now() - t;
      } catch (e) {
        r.ok = false;
        r.errors.push(String((e as Error).message ?? e).split('\n')[0].slice(0, 300));
      }
      r.errors.push(...errs);
      if (r.errors.length) r.ok = false;
    }
    res.memory.afterTour = await memory(page);
    for (const f of (await page.evaluate(`(() => { ${A11Y_LINT} })()`)) as string[]) if (!res.a11y.some((x) => x.endsWith(`: ${f}`))) res.a11y.push(`start page: ${f}`);
    // The help overlay is a dialog: check it opens with ? and closes with Escape.
    await page.locator('body').press('?');
    if (!(await page.locator('[role=dialog]').count())) res.a11y.push('the ? key did not open the shortcut dialog');
    await page.keyboard.press('Escape');
    if (!(await page.locator('[role=dialog]').waitFor({ state: 'detached', timeout: 3000 }).then(() => true, () => false))) {
      const left = await page.evaluate(() => [...document.querySelectorAll('[role=dialog]')].map((d) => `${d.getAttribute('aria-label') ?? d.getAttribute('aria-labelledby')} focus=${document.activeElement?.tagName}.${document.activeElement?.className}`));
      res.a11y.push(`Escape did not close the shortcut dialog (${left.join('; ')})`);
    }
    // A reload opens the ROM saved in OPFS (no drop screen) and keeps the route: the model, with its camera.
    errs = [];
    const back = ids.get('model')?.includes('t/1/0') ? 't/1/0' : ids.get('model')?.[0] ?? ids.get('texture')?.[0];
    if (back) {
      await page.evaluate((h) => (location.hash = h), `#/a/${back}`);
      await page.waitForFunction((l) => document.querySelector('.viewer-head h2')?.getAttribute('title') === l, labels.get(back) ?? '', { timeout: 30_000 });
      await page.waitForTimeout(500); // writeParams is throttled
    }
    const hashBefore = await page.evaluate(() => location.hash);
    const t2 = Date.now();
    await page.reload();
    await page.locator('.topbar').waitFor({ timeout: 120_000 });
    res.load.reloadMs = Date.now() - t2;
    const hashAfter = await page.evaluate(() => location.hash);
    if (hashAfter !== hashBefore) res.errors.push(`reload: the route changed from ${hashBefore} to ${hashAfter}`);
    if (back) {
      const shown = await page
        .waitForFunction((l) => document.querySelector('.viewer-head h2')?.getAttribute('title') === l, labels.get(back) ?? '', { timeout: 30_000 })
        .then(() => true, () => false);
      if (!shown) res.errors.push(`reload: ${back} did not open again`);
    }
    if (errs.length) res.errors.push(...errs.map((e) => `reload: ${e}`));
  } catch (e) {
    res.errors.push(`fatal: ${String((e as Error).message ?? e).split('\n')[0]}`);
    await page.screenshot({ path: `${shotBase}-fatal.png` }).catch(() => undefined);
  }
  res.ok = !res.errors.length && res.steps.every((s) => s.ok) && (!res.a11y.length || !!args.get('a11y-lax'));
  await context.close();
  rmSync(profile, { recursive: true, force: true });
  return res;
}

async function memory(page: Page): Promise<Record<string, unknown>> {
  return page.evaluate(async () => {
    const m: Record<string, unknown> = {};
    const c = (globalThis as unknown as { conker?: { client: { stats(): Promise<Record<string, unknown>> } } }).conker;
    if (c) {
      const s = await c.client.stats();
      delete s.timings;
      m.worker = s;
    }
    const pm = (performance as unknown as { memory?: { usedJSHeapSize: number } }).memory;
    if (pm) m.mainHeapUsed = pm.usedJSHeapSize;
    const mu = (performance as unknown as { measureUserAgentSpecificMemory?: () => Promise<{ bytes: number; breakdown: { bytes: number; attribution: { url: string; scope: string }[]; types: string[] }[] }> }).measureUserAgentSpecificMemory;
    if (mu && globalThis.crossOriginIsolated) {
      try {
        const r = await mu.call(performance);
        const by: Record<string, number> = {};
        for (const b of r.breakdown) {
          if (!b.bytes) continue;
          const a = b.attribution[0];
          const k = a ? `${a.scope}:${a.url.replace(/^.*\/(src\/|assets\/)?/, '').replace(/\?.*$/, '')}` : b.types.join('+') || 'shared';
          by[k] = (by[k] ?? 0) + b.bytes;
        }
        m.uaMemory = { total: r.bytes, by };
      } catch (e) {
        m.uaMemoryError = String(e);
      }
    }
    return m;
  });
}

// ---- main -------------------------------------------------------------------------------------------------

const server = await startServer();
console.log(`e2e: ${server.url} · ROM ${ver} · out ${out}`);
const runs: RunResult[] = [];
try {
  for (const b of browsers) {
    for (const th of themes) {
      process.stdout.write(`${b} ${th}… `);
      try {
        const r = await tour(b, th, server.url);
        runs.push(r);
        console.log(r.ok ? 'ok' : 'FAIL');
      } catch (e) {
        // The browser did not start (not installed, or missing system libraries).
        const msg = String((e as Error).message ?? e).split('\n').filter((l) => /\w/.test(l)).slice(0, 3).join(' ');
        const hint = b === 'webkit' && process.platform === 'linux' ? ' (on a non-Ubuntu Linux, run scripts/webkit-deps.sh)' : ` (npx playwright install ${b})`;
        runs.push({ browser: b, version: '', theme: th, ok: false, load: {}, steps: [], memory: {}, a11y: [], env: {}, errors: [`could not start ${b}: ${msg}${hint}`] });
        console.log('NOT STARTED');
      }
    }
  }
} finally {
  await server.close();
}

const EXTRA = ['tree', 'exportall', ...(args.get('coverage') || onlySteps?.includes('coverage') ? ['coverage'] : [])];
const mb = (n: unknown) => (typeof n === 'number' ? (n < 1048576 ? `${(n / 1024).toFixed(0)} KB` : `${(n / 1048576).toFixed(1)} MB`) : '-');
console.log('\nbrowser   theme  index   ' + [...STEPS.map((s) => s.key), ...EXTRA].map((k) => k.padEnd(9)).join(''));
for (const r of runs) {
  const cell = (k: string) => {
    const s = r.steps.find((x) => x.step === k);
    return (s ? (s.ok ? `${s.ms ?? 'skip'}` : 'FAIL') : '-').padEnd(9);
  };
  console.log(`${r.browser.padEnd(10)}${r.theme.padEnd(7)}${String(r.load.indexMs ?? '-').padEnd(8)}${[...STEPS.map((s) => s.key), ...EXTRA].map(cell).join('')}`);
}
for (const r of runs) {
  const worker = (r.memory.afterTour as { worker?: Record<string, number> } | undefined)?.worker;
  const ua = (r.memory.afterTour as { uaMemory?: { total: number } } | undefined)?.uaMemory;
  console.log(`\n${r.browser} ${r.version} ${r.theme}: worker ${JSON.stringify(r.load.worker)}; trees ${JSON.stringify(r.load.trees)}; reload ${r.load.reloadMs} ms; worker holds ${mb(worker?.rom)} ROM + ${mb(worker?.unpackedCache)} cache; UA memory ${mb(ua?.total)}`);
  for (const e of r.errors) console.log(`  ! ${e}`);
  if (r.a11y.length && !args.get('a11y-lax')) console.log(`  ! ${r.a11y.length} accessibility finding(s): see the a11y lines`);
  for (const s of r.steps) {
    for (const e of s.errors) console.log(`  ! ${s.step} (${s.asset}): ${e}`);
    for (const e of s.notes) console.log(`  · ${s.step}: ${e}`);
    if (s.metrics) console.log(`  · ${s.step}: ${JSON.stringify(s.metrics)}`);
  }
  for (const a of r.a11y) console.log(`  a11y ${a}`);
}
if (server.bundle) {
  const b = server.bundle;
  console.log(`\nbundle: ${mb(b.totals.all)} (${mb(b.totals.allGzip)} gzip); initial ${mb(b.totals.initial)} (${mb(b.totals.initialGzip)} gzip): ${b.initial.join(', ')}`);
  for (const f of b.files.slice(0, 12)) console.log(`  ${f.file.padEnd(48)} ${String(f.bytes).padStart(9)} ${String(f.gzip).padStart(9)} gz`);
}
const json = args.get('json') ?? join(out, 'e2e-report.json');
writeFileSync(json, JSON.stringify({ rom: ver, url: server.url, runs, bundle: server.bundle }, null, 2));
console.log(`\nreport: ${json}`);
process.exit(runs.every((r) => r.ok) ? 0 : 1);
