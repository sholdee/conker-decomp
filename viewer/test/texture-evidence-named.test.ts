// Evidence module 'named' (src/formats/texture/evidence/named.ts): the named stragglers of the texture gap. The
// cutscene eye codes and part-set textures, the swarm model pair, the padded rows of a texture-table width, and the
// load statuses of the gCutsceneAttachTexIds entries no cutscene picks and of D_800917BC[7]. Holds no game data: ids, sizes
// and readings only.

import { describe, expect, it } from 'vitest';
import { u8 } from '../src/core/bytes.ts';
import { describeInfo, dlEvidence, sameInfo, textureIndex, withMips, WEAK_KINDS, type TexIndexEntry } from '../src/formats/texture/texinfo.ts';
import { cutsceneBinds, named, partSetPicks, readPartSets, swarmFirst, D_800917BC_US, gCutsceneAttachTexIds_US } from '../src/formats/texture/evidence/named.ts';
import { readGameTables, textureWord } from '../src/runtime/tables.ts';
import { walkTextureState } from '../src/n64/texwalk.ts';
import { ALL, explorer, hasRom } from './roms.ts';

/** The package: 31 textures (US ids). */
const PACKAGE = [
  ...[0x14d, 0x14e, 0x14f, 0x150, 0x151, 0x152, 0x153],
  0x3b0, 0x40b, 0x40c, 0x4b8, 0x514, 0x515, 0x792, 0x7b5, 0xa38, 0xbf6, 0xc1d, 0xcde, 0xebf, 0xfb2, 0x1006,
  0x1063, 0x1064, 0x1065, 0x1109, 0x11f7, 0x1c0c, 0x1e25, 0x1e34, 0x1e37,
];
/** One-byte files: empty placeholders (no texels). */
const ONE_BYTE = [0x40b, 0x40c, 0xbf6, 0xfb2];
const fromNamed = (src: string) => /\(cutscene t\/6\/|swarm slot \d+'s second display list/.test(src);

describe.skipIf(!hasRom('us'))('named stragglers (US)', () => {
  it('decides eight of the 31 and pins their readings', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    const e = (id: number) => idx.entries.get(id)!;
    expect(PACKAGE.length).toBe(31);
    // Decided by a use the game makes of the texture (not by the file's structure alone).
    const decided = PACKAGE.filter((id) => !e(id).guess && !WEAK_KINDS.includes(e(id).decidedBy!));
    expect(decided.map((id) => id.toString(16)).sort()).toEqual(['1063', '1c0c', '4b8', '514', '515', 'a38', 'cde', 'ebf']);
    const reading = (id: number) => `${e(id).decidedBy} ${describeInfo(e(id).info)} /${e(id).info.stride}`;
    // 44x44 eye textures: a 44-texel CI8 row is stored 48 bytes long (64-bit TMEM rows).
    expect(reading(0x514)).toBe('dl-runtime CI8 48x44 /48');
    expect(reading(0xa38)).toBe('dl-runtime CI8 48x44 /48');
    expect(reading(0x515)).toBe('dl-runtime CI8 48x44 /48');
    expect(e(0x515).evidence.some((x) => x.fits && x.src.includes('(cutscene t/6/7/10 ') && x.src.includes('texture table 10'))).toBe(true);
    // Part sets 74 (model 0x2F) and 172 (model 0x8D) of cutscenes t/6/4/9 and t/6/37/9.
    expect(reading(0x1063)).toBe('dl-runtime CI8 32x32 /32');
    expect(e(0x1063).evidence.some((x) => x.src.startsWith('t/9/47 segment 6 (cutscene t/6/4/9 '))).toBe(true);
    expect(reading(0x1c0c)).toBe('dl-runtime CI4 64x64 /32');
    expect(e(0x1c0c).evidence.some((x) => x.src.startsWith('t/9/141 segment 6 (cutscene t/6/37/9 '))).toBe(true);
    // gEffectTextures[32] (IA8 64x64) names the 1-byte 0x4B8: the byte is texel 0 of row 0 whatever the width.
    expect(reading(0x4b8)).toBe('table IA8 1x1 /1');
    // D_80091858 (I4 64x64, gEffectAnimTextures[66]) is the only load path of 0xEBF, and every TextureDesc load reads
    // frame 0: the first 2048 bytes are the image, the other 2048 are never read (identified dead data).
    expect(reading(0xebf)).toBe('table I4 64x64 /32');
    expect(e(0xebf).unreadTail?.at).toBe(2048);
    // The swarm pair: model 182's material list drawn by model 181's display list.
    expect(reading(0xcde)).toBe('dl RGBA16 64x32 /128');
    expect(e(0xcde).evidence.some((x) => x.fits && x.src.startsWith('t/9/182 @0x300 '))).toBe(true);
    for (const id of decided) {
      expect(e(id).conflict, id.toString(16)).toBeUndefined();
      expect(e(id).uncounted, id.toString(16)).toBeUndefined();
    }
  });

  it('reads gPartSets, the swarm slots and the cutscene picks from the ROM', async () => {
    const ex = await explorer('us');
    const ps = readPartSets(ex)!;
    expect(ex.game.dataVram! + ps.at).toBe(0x80086cc4); // conker.us.map: gPartSets
    expect(ps.sets[73]).toEqual([{ model: 0x2f, type: 1 }]);
    expect(ps.sets[171]).toEqual([{ model: 0x8d, type: 2 }]);
    expect(swarmFirst(ex)).toBe(0xad); // modelslots.c:swarm_loadModel (slot + 0xAD)
    const tables = readGameTables(ex.game, ex.version);
    const binds = cutsceneBinds(ex, tables);
    const picks = [...new Set(binds.filter((b) => b.kind === 'partset').map((b) => b.index))].sort((a, b) => a - b);
    expect(picks).toEqual([0, 3, 4, 5, 6]);
    // The never-loaded proof reads the picks from every event list, resolved or not: the same set on US.
    expect([...partSetPicks(ex)].sort((a, b) => a - b)).toEqual([0, 3, 4, 5, 6]);
    expect(binds.filter((b) => b.kind === 'partset').map((b) => `${b.cutscene} ${b.set} ${b.seg} ${b.index}`).sort()).toEqual(
      ['t/6/20/4 59 6 6', 't/6/37/9 172 6 4', 't/6/4/9 74 6 0', 't/6/4/9 74 6 3', 't/6/4/9 74 7 0', 't/6/4/9 74 7 3', 't/6/6/38 59 6 5'],
    );
    expect(textureWord(tables, gCutsceneAttachTexIds_US + 5 * 4)).toBe(0x1c0d); // gAttachCashLowTexId, read past the 5 entries
  });

  it('records the never-loaded proofs and keeps those textures guessed', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    const tables = readGameTables(ex.game, ex.version);
    const never = [...idx.entries.values()].filter((e) => e.load?.some((l) => l.by === 'named' && l.status === 'never-loaded' && l.proof.includes('texturetables.c')));
    expect(never.map((e) => e.index.toString(16)).sort()).toEqual(['1064', '1065', '14d', '14e', '14f', '150', '151', '152', '153']);
    // No use by the game gives them a format: guessed, or read from the file's structure alone (evidence/ciplain.ts).
    for (const e of never) expect(e.guess || e.decidedBy === 'structure', e.index.toString(16)).toBe(true);
    for (let k = 0; k < 7; k++) expect(textureWord(tables, D_800917BC_US + k * 4)).toBe(0x14d + k);
    // No segment-0 G_SETTIMG of any file names them.
    const ids = new Set(never.map((e) => e.index));
    let hits = 0;
    for (const a of ex.assets.values()) {
      if (!a.path) continue;
      let b: Uint8Array;
      try {
        b = ex.unpacked(a);
      } catch {
        continue;
      }
      for (let o = 0; o + 8 <= b.length; o += 8) if (b[o] === 0xfd && (b[o + 4] & 0x0f) === 0 && ids.has(((b[o + 5] & 0x3f) << 16) | (b[o + 6] << 8) | b[o + 7])) hits++;
    }
    expect(hits).toBe(0);
  });

  it('gives load statuses on US and EU only: the proofs are about the US code, which EU relinks', async () => {
    const counts: Record<string, number> = {};
    for (const v of ALL) {
      if (!hasRom(v)) continue;
      const idx = textureIndex(await explorer(v));
      counts[v] = [...idx.entries.values()].filter((e) => e.load?.some((l) => l.by === 'named')).length;
    }
    for (const v of ['debug', 'ects']) if (v in counts) expect(counts[v], v).toBe(0);
    // EU: the same 9 ids (test/texture-evidence-census-eu.test.ts checks that EU has the readers of the US code)
    if ('eu' in counts) expect(counts.eu).toBe(counts.us);
    expect(named.status).toBeDefined();
  });

  it('leaves the one-byte placeholders guessed, and reads the half-read 0xEBF to its unread tail', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    for (const id of ONE_BYTE) {
      const e = idx.entries.get(id)!;
      expect(e.size, id.toString(16)).toBe(1);
      expect(u8(ex.unpacked(`tex/${id}`), 0)).toBe(0);
      expect(e.guess).toBe(true);
    }
    // gEffectAnimTextures[66] = D_80091858 {0xEBF, I4 64x64}: sprite_loadDescFrame loads frame 0 only, 2048 of the
    // file's 4096 bytes. The scan records the desc as a misfit; the census reads the first 2048 bytes with it and marks
    // the rest as never read (census.ts SINGLE_ID_DESC_TAILS).
    const ebf = idx.entries.get(0xebf)!;
    expect(ebf.size).toBe(4096);
    expect(ebf.guess).toBe(false);
    expect(ebf.evidence.filter((x) => x.misfit).map((x) => describeInfo(x.info))).toEqual(['I4 64x64']);
    expect(ebf.evidence.filter((x) => x.fits).map((x) => `${x.kind} ${describeInfo(x.info)} ${x.tail?.at}`)).toEqual(['table I4 64x64 2048']);
    const d = await ex.decode('tex/3775');
    expect(d.dead).toEqual([{ start: 2048, end: 4096 }]);
    expect(d.covered?.reduce((n, r) => n + r.end - r.start, 0)).toBe(2048);
    // 0x4B8 (one zero byte) is the first texel of gEffectTextures[32]'s IA8 image.
    const b8 = idx.entries.get(0x4b8)!;
    expect(b8.size).toBe(1);
    expect(b8.guess).toBe(false);
  });

  it('finds no other material-only list in any bank', async () => {
    const ex = await explorer('us');
    const idx = textureIndex(ex);
    // Loads still pending at the end of a file (a synthetic draw after the last command flushes them) whose tile
    // state reads a texture at its size: model 182's material list, and in t/9/107 a vertex word that happens to
    // read as a G_LOADBLOCK (the commands before it are no display list). Pending loads that fit no texture are data.
    const sizes = new Map([...idx.entries.values()].map((e) => [e.index, e.size]));
    const found: string[] = [];
    for (const a of ex.assets.values()) {
      if (!a.path || typeof a.bank !== 'number') continue;
      let buf: Uint8Array;
      try {
        buf = ex.unpacked(a);
      } catch {
        continue;
      }
      if (buf.length < 16) continue;
      const seen = new Set<number>();
      walkTextureState(buf, (u) => seen.add(u.load.at));
      const n = buf.length - (buf.length & 7);
      const b2 = new Uint8Array(n + 8);
      b2.set(buf.subarray(0, n));
      b2[n] = 0x05;
      walkTextureState(b2, (u, at) => {
        if (seen.has(u.load.at) || at !== n) return;
        const r = dlEvidence(u, sizes);
        if (r && withMips(r.info, sizes.get(r.id)!)) found.push(`${a.id} @0x${u.load.at.toString(16)}`);
      });
    }
    expect([...new Set(found)].sort()).toEqual(['t/9/107 @0x8a0', 't/9/182 @0x300']);
  });
});

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`named evidence agrees with the rest (${v})`, () => {
    it('changes no reading another source decides', async () => {
      const ex = await explorer(v);
      const idx = textureIndex(ex);
      let n = 0;
      for (const e of idx.entries.values() as Iterable<TexIndexEntry>) {
        const own = e.evidence.filter((x) => fromNamed(x.src));
        if (!own.length) continue;
        n++;
        // Every reading of this module fits its file and agrees with the decided reading.
        for (const x of own) {
          expect(x.fits, `${v} tex ${e.index}: ${x.src}`).toBe(true);
          expect(sameInfo(x.info, e.info), `${v} tex ${e.index}: ${describeInfo(x.info)} vs ${describeInfo(e.info)}`).toBe(true);
        }
        expect(e.conflict, `${v} tex ${e.index}`).toBeUndefined();
      }
      expect(n).toBeGreaterThan(0);
      console.log(`${v}: ${n} textures carry named-module evidence`);
    });
  });
}
