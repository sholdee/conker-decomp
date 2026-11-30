// Decodes every asset of every local ROM and writes viewer/coverage.json (numbers only, no game data).
// Usage: npm run coverage [-- us eu ...]

import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';
import { Explorer } from '../src/core/explorer.ts';
import { loadRom } from '../src/core/rom.ts';
import type { VersionId } from '../src/core/versions.ts';
import { FORMATS } from '../src/formats/index.ts';
import type { CoverageReport } from '../src/core/asset.ts';

const here = dirname(fileURLToPath(import.meta.url));
const romDir = process.env.CONKER_ROM_DIR ?? resolve(here, '../..');
const outPath = resolve(here, '../coverage.json');
const want = (process.argv.slice(2).length ? process.argv.slice(2) : ['us', 'eu', 'debug', 'ects']) as VersionId[];

const pct = (n: number, d: number) => (d ? ((100 * n) / d).toFixed(2) : '0.00') + '%';

const prev: Record<string, unknown> = existsSync(outPath) ? JSON.parse(readFileSync(outPath, 'utf8')) : {};
const out: Record<string, unknown> = { ...prev };

for (const v of want) {
  const path = resolve(romDir, `baserom.${v}.z64`);
  if (!existsSync(path)) {
    console.log(`${v}: no ROM at ${path}, skipped`);
    continue;
  }
  const t0 = performance.now();
  const ex = new Explorer(await loadRom(new Uint8Array(readFileSync(path))), FORMATS);
  const r: CoverageReport = await ex.coverage();
  const b = r.bytes;
  const identified = b.decoded + b.padding + (b.dead ?? 0) + b.code + b.meta;
  console.log(
    `${v}: identified ${pct(identified, r.romSize)}  decoded ${pct(b.decoded, r.romSize)}  dead ${pct(b.dead ?? 0, r.romSize)}  ` +
      `undecoded ${pct(b.undecoded, r.romSize)}  unknown ${b.unknown} bytes in ${r.unknown.length} ranges  ` +
      `errors ${r.errors.length}  (${((performance.now() - t0) / 1000).toFixed(1)} s)`,
  );
  for (const [id, f] of Object.entries(r.formats).sort((x, y) => y[1].stored - x[1].stored)) {
    const dead = f.deadUnpacked ? `  + dead data ${pct(f.deadUnpacked, f.unpacked)}` : '';
    console.log(`   ${id.padEnd(24)} ${String(f.assets).padStart(6)} assets  ${pct(f.coveredUnpacked, f.unpacked).padStart(8)} of ${f.unpacked} unpacked bytes${dead}${f.errors ? `  ${f.errors} errors` : ''}`);
  }
  for (const e of r.errors.slice(0, 10)) console.log(`   ! ${e.id}: ${e.message}`);
  out[v] = {
    identifiedPct: Number(((100 * identified) / r.romSize).toFixed(4)),
    decodedPct: Number(((100 * b.decoded) / r.romSize).toFixed(4)),
    bytes: b,
    unknownRanges: r.unknown.length,
    errors: r.errors.length,
    formats: r.formats,
  };
}
writeFileSync(outPath, JSON.stringify(out, null, 2) + '\n');
console.log(`wrote ${outPath}`);
