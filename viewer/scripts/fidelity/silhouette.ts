// Object silhouettes of the assembled level against the game's frames. For each `level` scene of the scenes file it
// renders lvl/<level> through the level view's content and culling (scene3d.ts LevelContent, harness.ts
// renderLevel) with the capture's camera, and compares where an object (or character) is nearest with where the
// game drew something in front of its level mesh: the pixels whose Z in the full frame (`other`, every layer) is
// nearer than in the level-only frame (`capture`). That mask also holds the actors, their shadows and the effects,
// so the recall cannot reach 1; the precision says how much of what the explorer draws the game drew too.
// It also lists, per object, whether the game had it in view 0's draw list (db_Object_array viewFlags bit 0, in
// the RDRAM copy of `other`) and whether the explorer drew it.
//
//   scripts/heavy.sh node scripts/fidelity/silhouette.ts --captures DIR [--only L6-orbit,...] [--ss 2]
//
// Numbers only: nothing of the captures is written.

import { readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { chromium } from 'playwright';
import { createServer } from 'vite';
import type { LevelResult, LevelSpec } from './harness.ts';
import { zBuffer } from './lib.ts';
import { buildScene, type Capture, type SceneDef } from './scenes.ts';

const here = import.meta.dirname;
const viewer = resolve(here, '../..');
const args = new Map<string, string>();
for (let i = 2; i < process.argv.length; i += 2) args.set(process.argv[i].replace(/^--/, ''), process.argv[i + 1]);
const captures = resolve(args.get('captures') ?? resolve(viewer, '../build/fidelity'));
const scenesFile = resolve(args.get('scenes') ?? resolve(viewer, '../tools/fidelity/scenes.json'));
const only = args.get('only')?.split(',');
const ss = Number(args.get('ss') ?? 2);
const romFile = resolve(process.env.CONKER_ROM_DIR ?? resolve(viewer, '..'), `baserom.${args.get('rom') ?? 'us'}.z64`);

const sym = new Map<string, number>();
for (const line of readFileSync(join(captures, 'symbols.txt'), 'utf8').split('\n')) {
  const m = /^([0-9a-f]{8}) \S (\S+)$/.exec(line.trim());
  if (m) sym.set(m[2], parseInt(m[1], 16));
}
/** View 0's draw list in a capture: db_Object_array[i].viewFlags bit 0 (worldobject.c:gfx_buildDrawLists). */
function gameDrawList(ram: Uint8Array): Set<number> {
  const o = (a: number) => a & 0x7fffff;
  const u32 = (a: number) => ((ram[o(a)] << 24) | (ram[o(a) + 1] << 16) | (ram[o(a) + 2] << 8) | ram[o(a) + 3]) >>> 0;
  const n = u32(sym.get('gWorldObjectCount')!) | 0;
  const base = u32(sym.get('db_Object_array')!);
  const out = new Set<number>();
  for (let i = 0; i < n && i < 512; i++) if (ram[o(base + i * 0xa0 + 0x6f)] & 1) out.add(i);
  return out;
}

const defs = (JSON.parse(readFileSync(scenesFile, 'utf8')).scenes as SceneDef[]).filter((d) => d.kind === 'level' && d.other && (!only || only.includes(d.id)));
const Z_CLEAR = 0xfffc;

const server = await createServer({ root: viewer, logLevel: 'error', server: { port: 5600 + Math.floor(Math.random() * 300), host: '127.0.0.1' } });
await server.listen();
const browser = await chromium.launch({ args: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader'] });
const page = await browser.newPage({ viewport: { width: 400, height: 300 } });
const logs: string[] = [];
page.on('pageerror', (e) => logs.push(`pageerror: ${e.message}`));
page.on('console', (m) => m.type() === 'error' && logs.push(`error: ${m.text()}`));
await page.goto(`${server.resolvedUrls!.local[0]}scripts/fidelity/harness.html`);
await page.locator('#rom').setInputFiles(romFile);
await page.locator('#status', { hasText: /loaded|error/ }).waitFor({ timeout: 120_000 });

const VARIANTS: { name: string; drawDistance: boolean; zoneCulling: boolean; characters: boolean }[] = [
  { name: 'view', drawDistance: false, zoneCulling: false, characters: false },
  { name: 'game', drawDistance: true, zoneCulling: true, characters: false },
];
const head = ['scene', 'variant', 'gamePx', 'explorerPx', 'both', 'precision', 'recall', 'iou', 'listedGame', 'drawnExplorer', 'offScreenGame', 'onlyExplorer'];
const rows: string[][] = [head];
for (const def of defs) {
  const job = buildScene(captures, def, ss);
  const dir = join(captures, 'runs', def.run);
  const caps: Capture[] = JSON.parse(readFileSync(join(dir, 'captures.json'), 'utf8'));
  const cap = caps.find((c) => c.name === def.capture)!;
  const w = cap.width;
  const h = cap.height;
  const zLevel = zBuffer(new Uint8Array(readFileSync(join(dir, `${def.capture}.z.bin`))), w, h);
  const zFull = zBuffer(new Uint8Array(readFileSync(join(dir, `${def.other}.z.bin`))), w, h);
  const listed = gameDrawList(new Uint8Array(readFileSync(join(dir, `${def.other}.ram.bin`))));
  // Something in front of the level mesh in the full frame (the top 14 bits are the depth; lower is nearer).
  const sc = job.variants.state.scissor ?? { ulx: 0, uly: 0, lrx: w, lry: h };
  const game = new Uint8Array(w * h);
  for (let y = sc.uly; y < sc.lry; y++)
    for (let x = sc.ulx; x < sc.lrx; x++) {
      const i = y * w + x;
      game[i] = zFull[i] < Z_CLEAR && (zLevel[i] >= Z_CLEAR || (zFull[i] >> 2) + 8 < zLevel[i] >> 2) ? 1 : 0;
    }
  for (const v of VARIANTS) {
    const { asset: _a, pose: _p, parts: _q, ...cam } = job.variants.state;
    const spec: LevelSpec = { ...cam, ss, pixelOffset: [0.25, 0.25], level: cap.level, drawDistance: v.drawDistance, zoneCulling: v.zoneCulling, characters: v.characters };
    const r = (await page.evaluate((s) => window.fidelity.renderLevel(s), spec)) as LevelResult;
    const ids = new Uint8Array(Buffer.from(r.ids, 'base64'));
    const W = w * ss;
    const ex = new Uint8Array(w * h);
    const perObject = new Map<number, { px: number; inGame: number }>();
    for (let y = 0; y < h; y++)
      for (let x = 0; x < w; x++) {
        // the majority of the pixel's samples: an object or a character (not the level mesh, not nothing)
        let fg = 0;
        const objs = new Map<number, number>();
        for (let sy = 0; sy < ss; sy++)
          for (let sx = 0; sx < ss; sx++) {
            const o = ((y * ss + sy) * W + x * ss + sx) * 4;
            const kind = ids[o + 2];
            if (kind === 2 || kind === 3) fg++;
            if (kind === 2) {
              const idx = ids[o] + ids[o + 1] * 256 - 1;
              objs.set(idx, (objs.get(idx) ?? 0) + 1);
            }
          }
        const i = y * w + x;
        if (fg * 2 < ss * ss) continue;
        ex[i] = 1;
        for (const [idx, n] of objs) {
          const e = perObject.get(idx) ?? { px: 0, inGame: 0 };
          if (n * 2 >= ss * ss) {
            e.px++;
            if (game[i]) e.inGame++;
          }
          perObject.set(idx, e);
        }
      }
    let g = 0, e = 0, both = 0;
    for (let i = 0; i < w * h; i++) {
      g += game[i];
      e += ex[i];
      if (game[i] && ex[i]) both++;
    }
    // Objects on screen: the game's draw list, and the objects that cover at least one pixel of the explorer frame.
    const shown = new Set([...perObject].filter(([, s]) => s.px > 0).map(([k]) => k));
    const onlyGame = [...listed].filter((k) => !r.objects.includes(k));
    const onlyExplorer = r.objects.filter((k) => !listed.has(k));
    rows.push([def.id, v.name, String(g), String(e), String(both), (both / Math.max(1, e)).toFixed(3), (both / Math.max(1, g)).toFixed(3), (both / Math.max(1, g + e - both)).toFixed(3), String(listed.size), `${r.objects.length} (${shown.size} on screen)`, onlyGame.join(',') || '-', onlyExplorer.join(',') || '-']);
  }
}
await browser.close();
await server.close();
for (const l of new Set(logs)) console.error(l);
const wd = head.map((_, k) => Math.max(...rows.map((r) => r[k].length)));
for (const r of rows) console.log(r.map((x, k) => x.padEnd(wd[k])).join('  '));
