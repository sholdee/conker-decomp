// Runs model display lists through the game's own graphics microcode (from the ROM, on the RSP
// interpreter) and through the viewer's interpreter, and prints how far apart the two are per vertex.
// docs/formats/gfx-ucode.md has the method and the results.
//
//   scripts/heavy.sh node scripts/gfx-ucode.ts                    # every model display list of the US ROM
//   scripts/heavy.sh node scripts/gfx-ucode.ts t/1/0 t/4/23       # some assets
//   options: --rom us|eu|debug|ects   --lights test|white|points   --mode rules|before   --cull
//            --bs (run everything on the "BS" microcodes, as a level with LevelHeader.ucode 1 does)
//            --integer-view (point light distances between whole view-space coordinates, as the microcode takes them)
//            --json <file> (the totals)   --verbose (a line per asset)
//
// Needs the built module (npm run build:wasm) and the ROM (CONKER_ROM_DIR, default the repository root).

import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Explorer } from '../src/core/explorer.ts';
import { loadRom } from '../src/core/rom.ts';
import type { VersionId } from '../src/core/versions.ts';
import { FORMATS } from '../src/formats/index.ts';
import { compareReplay, emptyCompare, mergeCompare, type CompareResult, type PredictMode } from '../src/gfxrsp/compare.ts';
import { GfxMachine, loadUcodePack } from '../src/gfxrsp/machine.ts';
import { recordRuns, replayRun, SWEEP_LIGHTS, type SweepLights } from '../src/gfxrsp/sweep.ts';

const here = dirname(fileURLToPath(import.meta.url));
const args = process.argv.slice(2);
const opt = (name: string, dflt: string): string => {
  const i = args.indexOf(`--${name}`);
  if (i < 0) return dflt;
  const v = args[i + 1];
  args.splice(i, 2);
  return v;
};
const flag = (name: string): boolean => {
  const i = args.indexOf(`--${name}`);
  if (i < 0) return false;
  args.splice(i, 1);
  return true;
};
const version = opt('rom', 'us') as VersionId;
const lightsName = opt('lights', 'test') as SweepLights;
const mode = opt('mode', 'rules') as PredictMode;
const jsonOut = opt('json', '');
const cull = flag('cull');
const bs = flag('bs');
const integerView = flag('integer-view');
const verbose = flag('verbose');

const romDir = process.env.CONKER_ROM_DIR ?? resolve(here, '../..');
const romPath = resolve(romDir, `baserom.${version}.z64`);
const wasmPath = resolve(here, '../src/wasm/conker_gfx.wasm');
if (!existsSync(romPath)) throw new Error(`${romPath} is missing`);
if (!existsSync(wasmPath)) throw new Error(`${wasmPath} is missing: run npm run build:wasm`);

const ex = new Explorer(await loadRom(new Uint8Array(readFileSync(romPath))), FORMATS);
const machine = await GfxMachine.create(readFileSync(wasmPath), loadUcodePack(ex));
const MODEL_FORMATS = new Set(['model', 'modelasset', 'levelmodels', 'attachmodel', 'swarmmodel']);
const assets = args.length ? args.map((id) => ex.asset(id) ?? (() => { throw new Error(`no asset ${id}`); })()) : [...ex.assets.values()].filter((a) => MODEL_FORMATS.has(a.format ?? ''));

const total = emptyCompare();
const byKind = new Map<string, CompareResult>();
const failures: string[] = [];
let lists = 0;
let instructions = 0;
const t0 = performance.now();
for (const a of assets) {
  let runs;
  try {
    runs = await recordRuns(ex, a);
  } catch (e) {
    failures.push(`${a.id}: decode: ${(e as Error).message}`);
    continue;
  }
  for (const run of runs) {
    for (const part of run.parts) {
      try {
        const r = replayRun(machine, run, part, SWEEP_LIGHTS[lightsName], { cull, bs, before: mode === 'before' });
        const c = compareReplay(r.result, r.lights, r.variant, { mode, label: `${a.id} ${part.kind}`, integerView });
        lists += part.lists.length;
        instructions += r.result.instructions;
        mergeCompare(total, c);
        let k = byKind.get(part.kind);
        if (!k) byKind.set(part.kind, (k = emptyCompare()));
        mergeCompare(k, c);
        if (verbose) console.log(`${a.id.padEnd(12)} ${part.kind.padEnd(22)} ucode ${part.ucode} lists ${String(part.lists.length).padStart(3)} vtx ${String(c.vertices).padStart(6)} tris ${c.trianglesDrawn}/${c.trianglesKept} shade max ${c.shade.max.toFixed(2)} st max ${c.st.max.toFixed(2)} tri shade max ${c.triShade.max.toFixed(2)} pos max ${c.position.max.toFixed(2)} rdp shade max ${c.rdpShade.max.toFixed(2)} skew ${c.stateSkew}`);
      } catch (e) {
        failures.push(`${a.id} ${part.kind}: ${(e as Error).message}`);
      }
    }
  }
}

const line = (name: string, c: CompareResult) => {
  console.log(`\n== ${name}: ${c.vertices} vertex loads, ${c.trianglesAsked} triangles asked, ${c.trianglesKept} kept by the interpreter, ${c.trianglesDrawn} drawn by the microcode`);
  console.log(`   kept but not drawn ${c.keptNotDrawn}, drawn but not kept ${c.drawnNotKept}, RDP triangles with no match ${c.unmatchedRdp}, thin triangles ${c.thinTriangles}, fog vertices ${c.fogVertices}, flat corners ${c.flatCorners}, state skew ${c.stateSkew}`);
  console.log(`   draw order: ${c.tri2SecondFirst} of ${c.tri2} two-triangle commands drew w1 first; ${c.tri4InOrder} of ${c.tri4} four-triangle commands drew in the listed order`);
  console.log(`   RDP state at the triangles vs the materials: ${Object.keys(c.rdpState).length ? Object.entries(c.rdpState).map(([k, n]) => `${k} differs on ${n}`).join(', ') : 'the same on every triangle'}`);
  console.log(`   vertex buffer vs viewer: shade    ${c.shade}`);
  console.log(`                            alpha    ${c.alpha}`);
  console.log(`                            s, t     ${c.st}   (S10.5 units: 32 per texel)`);
  console.log(`                            position ${c.position}   (pixels of a 640x480 view)`);
  console.log(`   RDP vs vertex buffer:    shade    ${c.rdpShade}`);
  console.log(`                            s, t     ${c.rdpSt}`);
  console.log(`                            position ${c.rdpPosition}`);
  console.log(`   RDP vs viewer:           shade    ${c.triShade}`);
  console.log(`                            alpha    ${c.triAlpha}`);
  console.log(`                            s, t     ${c.triSt}`);
};
for (const [k, c] of [...byKind].sort()) line(k, c);
line('all', total);
console.log(`\n${assets.length} assets, ${lists} display lists, ${(instructions / 1e6).toFixed(1)} million RSP instructions, ${((performance.now() - t0) / 1000).toFixed(1)} s; lights: ${lightsName}; viewer rules: ${mode}${bs ? '; BS microcodes' : ''}${cull ? '; culling on' : ''}`);
if (total.worst.length) {
  console.log('\nlargest differences:');
  for (const w of total.worst) console.log(`  ${w.what} ${w.err.toFixed(2)}: ${w.detail}`);
}
if (failures.length) {
  console.log(`\n${failures.length} not compared:`);
  for (const f of failures.slice(0, 40)) console.log('  ' + f);
}
if (jsonOut) {
  const flat = (c: CompareResult) => JSON.parse(JSON.stringify(c, (k, v) => (k === 'worst' ? undefined : v)));
  writeFileSync(jsonOut, JSON.stringify({ version, lights: lightsName, mode, assets: assets.length, lists, instructions, failures, total: flat(total), byKind: Object.fromEntries([...byKind].map(([k, c]) => [k, flat(c)])) }, null, 2));
}
