// textures.ts VIEWER-SRC ROM OUT: every texture of the US game, unpacked, with the ways in which the game reads it.
// texnames.py starts it with a copy of viewer/src that also notes the tile of each use (USES).
// It writes textures.bin and textures.json into OUT. textures.bin holds game data, so OUT must be outside the repository.
import { readFileSync, writeFileSync } from 'node:fs';
const [src, romFile, out] = process.argv.slice(2);
const { Explorer } = await import(`${src}/core/explorer.ts`);
const { loadRom } = await import(`${src}/core/rom.ts`);
const { FORMATS } = await import(`${src}/formats/index.ts`);
const { textureIndex } = await import(`${src}/formats/texture/texinfo.ts`);
const ex = new Explorer(await loadRom(new Uint8Array(readFileSync(romFile))), FORMATS);
const index = textureIndex(ex);
const chunks: Uint8Array[] = [];
let at = 0;
const add = (id: string, rest: object) => {
  const bytes = ex.unpacked(id);
  chunks.push(bytes);
  at += bytes.length;
  return { id, at: at - bytes.length, size: bytes.length, ...rest };
};
const textures = [...index.entries].map(([n, e]: [unknown, any]) => {
  const status = (e.load ?? []).map((l: any) => l.status ?? l.kind);
  const evidence = e.evidence.filter((v: any) => !v.misfit).map((v: any) => ({ kind: v.kind, src: v.src, ...v.info }));
  return add(`tex/${n}`, { dead: status.includes('never-loaded') && !status.includes('loaded'), evidence });
});
const particles: unknown[] = [];
index.particles?.forEach((p: object, n: number) => { if (ex.asset(`t/0/${n}`)) particles.push(add(`t/0/${n}`, p)); });
const uses = [...new Set((globalThis as any).USES.map((u: unknown) => JSON.stringify(u)))].map((s) => JSON.parse(s as string));
writeFileSync(`${out}/textures.bin`, Buffer.concat(chunks));
writeFileSync(`${out}/textures.json`, JSON.stringify({ textures, particles, uses }));
console.log(`${textures.length} textures, ${particles.length} particle files, ${uses.length} uses in display lists`);
