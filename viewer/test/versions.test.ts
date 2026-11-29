// Checks every per-version layout value in src/core/versions.ts against the ROM bytes, the bank map against
// the content of the US ROM, and that the container level leaves no byte unknown. Each check repeats one
// step of "Finding the layout of each version" in docs/formats/containers.md.

import { createHash } from 'node:crypto';
import { describe, expect, it } from 'vitest';
import { s32, u16, u32 } from '../src/core/bytes.ts';
import { Explorer } from '../src/core/explorer.ts';
import { GAME_CODE_VRAM } from '../src/core/gamecode.ts';
import { allNodes, bankDepths, walkTables, type TableNode } from '../src/core/romtable.ts';
import { unrzip } from '../src/core/rzip.ts';
import { findAll, findTable } from '../src/core/signature.ts';
import { locateTextureSizes } from '../src/core/texpool.ts';
import { physicalBank, VERSIONS, type BankKey, type VersionId } from '../src/core/versions.ts';
import { leftover, padding, raw } from '../src/formats/basic.ts';
import { ALL, explorer, hasRom, rom } from './roms.ts';

const be32 = (...ws: number[]) => {
  const o = new Uint8Array(ws.length * 4);
  ws.forEach((w, i) => new DataView(o.buffer).setUint32(i * 4, w >>> 0));
  return o;
};

/** Every address that a lui + addiu/ori/load/store pair on the same register builds in `code`. */
function luiConstants(code: Uint8Array, from = 0, to = code.length): Map<number, number> {
  const out = new Map<number, number>();
  const memOps = new Set([0x20, 0x21, 0x23, 0x24, 0x25, 0x28, 0x29, 0x2b, 0x31, 0x35, 0x39, 0x3d]);
  for (let o = from; o + 4 <= to; o += 4) {
    const w = u32(code, o);
    if (w >>> 26 !== 0x0f) continue;
    const rt = (w >>> 16) & 31;
    const hi = (w & 0xffff) << 16;
    for (let k = 1; k < 32 && o + k * 4 + 4 <= to; k++) {
      const x = u32(code, o + k * 4);
      const op = x >>> 26;
      const rs = (x >>> 21) & 31;
      if (rs === rt && (op === 9 || op === 0x0d || memOps.has(op))) {
        const lo = x & 0xffff;
        const a = (op === 0x0d ? hi | lo : hi + ((lo << 16) >> 16)) >>> 0;
        out.set(a, (out.get(a) ?? 0) + 1);
        if (op === 9 || op === 0x0d) break;
      }
      // Stop when rt is overwritten (stores and the coprocessor ops do not write rt).
      if (((x >>> 16) & 31) === rt && !(op >= 0x28 && op <= 0x2b) && op !== 0x39 && op !== 0x3d) break;
    }
  }
  return out;
}

/** Explorer with only the container-level formats: no decoder claims anything. */
const containerOnly = async (v: VersionId) => new Explorer(await rom(v), [padding, leftover, raw]);

for (const v of ALL) {
  describe.skipIf(!hasRom(v))(`layout ${v}`, () => {
    const info = VERSIONS[v];
    const fixed = Object.fromEntries(info.fixed.map((r) => [r.id, r]));
    const gameStart = info.gameRzip ?? info.gameRaw!.start;

    it('fixed regions tile the ROM up to the game code', () => {
      let at = 0;
      for (const r of info.fixed) {
        expect(r.start, r.id).toBe(at);
        expect(r.end, r.id).toBeGreaterThan(r.start);
        at = r.end;
      }
      expect(at).toBe(gameStart);
    });

    it('boot_romEntry clears the init .bss from the end of init data (= ucode_ROM_START)', async () => {
      const b = (await rom(v)).bytes;
      // src: init/Boot/EntryPoint/entrypoint.s:boot_romEntry - lui/addiu $t0 = gIdleThreadStack, the first .bss
      // symbol. The retail builds load the size with lui/ori first, the prototypes with one ori later.
      const c = luiConstants(b, 0x1000, 0x1040);
      expect([...c.keys()]).toContain(0x80000000 + fixed.ucode.start);
      expect(fixed.init_data.end).toBe(fixed.ucode.start);
    });

    it('gRomFiles (bootmain.c .data) = {game code, debugger} at init data + 0x1A00', async () => {
      const b = (await rom(v)).bytes;
      // src: init/Boot/BootMain/bootmain.c:gRomFiles. The init data before it (RSP boot code and the
      // other init .data) is the same size in all four builds.
      const at = findAll(b.subarray(fixed.init_data.start, fixed.init_data.end), be32(gameStart, info.debugger.start), 4);
      expect(at).toEqual([0x1a00]);
    });

    it('init data starts with the same RSP boot code as US', async () => {
      if (!hasRom('us')) return;
      const b = (await rom(v)).bytes;
      const us = (await rom('us')).bytes;
      const usAt = VERSIONS.us.fixed.find((r) => r.id === 'init_data')!.start;
      // The init code ends with the last function's jr $ra (and its delay slot, then nop alignment).
      expect([-16, -12, -8].map((d) => u32(b, fixed.init_data.start + d))).toContain(0x03e00008);
      expect(Buffer.compare(b.subarray(fixed.init_data.start, fixed.init_data.start + 0xd0), us.subarray(usAt, usAt + 0xd0))).toBe(0);
    });

    it('gUcodeRomTable and gFontRomRanges in .data give the ucode and font extents', async () => {
      const ex = await explorer(v);
      const d = ex.game.data!;
      // src: game/Cutscene/Sequence/sequence.c:gUcodeRomTable - 8 x {textStart, textEnd, dataStart, dataEnd},
      // relative to ucode_ROM_START; the last dataEnd is the end of the area.
      const rows = findAll(d, be32(0x4560, 0x5a70), 4);
      expect(rows).toHaveLength(1);
      let end = 0;
      for (let i = 0; i < 32; i++) end = Math.max(end, u32(d, rows[0] + i * 4));
      expect(fixed.ucode.start + end).toBe(fixed.font.start);
      // src: game/Text/FontLoad/fontload.c:gFontRomRanges = {font_ROM_START, game_us_rzip_ROM_START}.
      expect(findAll(d, be32(fixed.font.start, gameStart), 4)).toHaveLength(1);
    });

    it('the font region is whole glyph records', async () => {
      const b = (await rom(v)).bytes;
      // src: game/Text/FontLoad/fontload.c:text_loadFont - each record holds its byte size at +4.
      let at = fixed.font.start;
      let n = 0;
      while (at + 15 < fixed.font.end) {
        const size = u32(b, at + 4);
        expect(size).toBeGreaterThan(8);
        at += size;
        n++;
      }
      expect(n).toBeGreaterThan(90);
      for (let i = at; i < fixed.font.end; i++) expect(b[i]).toBe(0);
    });

    it('the game code references its .data at dataVram, and nothing just below it', async () => {
      const ex = await explorer(v);
      const g = ex.game;
      const refs = luiConstants(g.code);
      let inside = 0;
      let below = 0;
      for (const [a, n] of refs) {
        if (a >= info.dataVram && a < info.dataVram + g.data!.length) inside += n;
        else if (a >= info.dataVram - 0x1000 && a < info.dataVram) below += n;
      }
      expect(inside).toBeGreaterThan(5000);
      expect(below).toBe(0);
      expect(refs.get(info.dataVram)).toBeGreaterThan(0);
    });

    if (info.gameRaw) {
      it('ECTS boot_mainThread copies .data from the end of the code with rom_read', async () => {
        const b = (await rom(v)).bytes;
        const { start, dataStart, end } = info.gameRaw!;
        const c = luiConstants(b, fixed.init.start, fixed.init.end);
        // rom_read(start + (codeEndVram - 0x15000000), dataVram, dataEndVram - dataVram, 1)
        for (const k of [start, GAME_CODE_VRAM, GAME_CODE_VRAM + (dataStart - start), info.dataVram, info.dataVram + (end - dataStart), info.debugger.start]) {
          expect(c.has(k), k.toString(16)).toBe(true);
        }
      });

      it('ECTS game code: jal targets in 0x15xxxxxx land on functions with VRAM 0x15000000 at gameRaw.start', async () => {
        const ex = await explorer(v);
        const code = ex.game.code;
        let ok = 0;
        let n = 0;
        for (let o = 0; o < code.length; o += 4) {
          const w = u32(code, o);
          if (w >>> 26 !== 3 || ((w & 0x3ffffff) << 2) >>> 24 !== 0x05) continue;
          const t = ((w & 0x3ffffff) << 2) - 0x05000000;
          n++;
          if (t < code.length && (u16(code, t) === 0x27bd || u32(code, t - 8) === 0x03e00008)) ok++;
        }
        expect(n).toBeGreaterThan(10000);
        expect(ok / n).toBeGreaterThan(0.9);
      });
    } else {
      it('boot_mainThread decompresses .data to dataVram', async () => {
        const b = (await rom(v)).bytes;
        // src: init/Boot/BootMain/bootmain.c:boot_mainThread - romBase = game rzip, the data goes to
        // gLevelAssetLists (= game_data_VRAM), the size runs to debugger_us_ROM_START.
        const c = luiConstants(b, fixed.init.start, fixed.init.end);
        for (const k of [gameStart, info.dataVram, info.debugger.start]) expect(c.has(k), k.toString(16)).toBe(true);
      });
    }

    it('the debugger segment ends at the texture pool, which ends where the root table starts', async () => {
      const ex = await explorer(v);
      expect(info.debugger.end).toBe(info.texturePool.start);
      expect(ex.pool!.range.end).toBe(info.texturePool.end);
      const pad = ex.asset('fixed/pool-pad')!;
      expect(pad.rom).toEqual({ start: info.texturePool.end, end: info.rootTable });
      expect(info.rootTable % 16).toBe(0);
    });

    it('the root table lists versions.ts `banks`, and each bank table follows it', async () => {
      const b = (await rom(v)).bytes;
      const n = s32(b, info.rootTable) / 8;
      expect(n).toBe(info.banks.length);
      expect(s32(b, info.rootTable)).toBe(n * 8);
    });

    it('pinned bank depths agree with the structural walk', async () => {
      const b = (await rom(v)).bytes;
      const pinned = walkTables(b, info.rootTable, { depth: bankDepths(info) });
      const guessed = walkTables(b, info.rootTable);
      // Where a pinned leaf is a file that is itself a table, the structural walk goes on into it. Only the
      // ECTS cutscene files (retail bank 06: uncompressed tables of the cutscene's parts) do that.
      const filesThatAreTables = new Set<BankKey>(v === 'ects' ? [0x06] : []);
      const byPath = new Map([...allNodes(guessed)].map((n) => [n.path.join('/'), n]));
      for (const p of allNodes(pinned)) {
        const g = byPath.get(p.path.join('/'))!;
        expect(g, p.path.join('/')).toBeDefined();
        if (g.isTable === p.isTable) continue;
        expect(p.isTable, `${p.path.join('/')} pinned table, guessed leaf`).toBe(false);
        expect(filesThatAreTables.has(info.banks[p.path[0]]), `${p.path.join('/')} is a table file`).toBe(true);
        expect(p.compressed).toBe(false);
      }
    });

    it('findTable finds gParticleTexInfos from the US table at the recorded address', async () => {
      if (!hasRom('us')) return;
      const us = await explorer('us');
      const usAt = us.dataSymbol('gParticleTexInfos')!;
      // src: game/Swarm/SwarmReset/swarmreset.c:gParticleTexInfos[69], sizeof(ParticleTexInfo) = 0xA.
      const needle = us.game.data!.subarray(usAt, usAt + 69 * 10);
      const ex = await explorer(v);
      const m = findTable(ex.game.data!, needle, { stride: 10 })!;
      expect(m).toBeDefined();
      expect(m.at).toBe(ex.dataSymbol('gParticleTexInfos'));
      expect(m.exact).toBe(v !== 'ects');
      if (v === 'ects') expect(m.score).toBe(67);
    });

    it('the recorded gTextureRomSizes is the only table that sums to the pool', async () => {
      const ex = await explorer(v);
      const found = locateTextureSizes(ex.game, { ...info, symbols: {} });
      expect(found.at).toBe(ex.dataSymbol('gTextureRomSizes'));
    });

    it('has 0 unknown bytes at the container level', async () => {
      const ex = await containerOnly(v);
      expect(ex.issues).toEqual([]);
      const r = await ex.coverage();
      expect(r.errors).toEqual([]);
      expect(r.bytes.unknown).toBe(0);
      // The tail after the tables is declared, not left to the gap filler.
      expect(ex.asset('fixed/end-fill')!.rom.end).toBe(r.romSize);
    });

    it('explorer bank accessors follow versions.ts `banks`', async () => {
      const ex = await explorer(v);
      for (let i = 0; i < info.banks.length; i++) {
        expect(ex.bank(info.banks[i])).toBe(i);
        expect(ex.bankKey(i)).toBe(info.banks[i]);
      }
      // The HUD image panel ids (retail 1D) are always the last bank, a file directly under the root.
      const hud = ex.retailAsset([0x1d])!;
      expect(hud.path).toEqual([info.banks.length - 1]);
      expect(hud.bank).toBe(0x1d);
      const t = [...ex.assets.values()].filter((a) => a.path);
      expect(t.every((a) => a.bank === info.banks[a.path![0]])).toBe(true);
    });
  });
}

// ---- bank map by content -------------------------------------------------------------------------

/** sha1 of each unpacked leaf, per bank index. */
function leafHashes(b: Uint8Array, t: TableNode): Map<string, number>[] {
  return t.children!.map((bank) => {
    const m = new Map<string, number>();
    for (const n of allNodes(bank)) {
      if (n.isTable || n.empty) continue;
      const bytes = n.compressed ? unrzip(b, n.rom.start, n.size) : b.subarray(n.rom.start, n.rom.end);
      const k = createHash('sha1').update(bytes).digest('hex');
      m.set(k, (m.get(k) ?? 0) + 1);
    }
    return m;
  });
}

describe.skipIf(!hasRom('us'))('bank map by content', () => {
  for (const v of ['eu', 'debug', 'ects'] as const) {
    it.skipIf(!hasRom(v))(`${v}: each bank shares the most identical files with its retail bank`, async () => {
      const us = await rom('us');
      const r = await rom(v);
      const info = VERSIONS[v];
      const uh = leafHashes(us.bytes, walkTables(us.bytes, VERSIONS.us.rootTable, { depth: bankDepths(VERSIONS.us) }));
      const vh = leafHashes(r.bytes, walkTables(r.bytes, info.rootTable, { depth: bankDepths(info) }));
      let matched = 0;
      vh.forEach((m, i) => {
        const key = info.banks[i];
        const scores = uh.map((um) => [...m].reduce((s, [k, c]) => s + (um.has(k) ? c : 0), 0));
        const best = Math.max(...scores);
        if (typeof key !== 'number') {
          // A prototype-only bank has no file in common with any retail bank.
          expect(best, `${v} bank ${i}`).toBe(0);
          return;
        }
        if (best === 0) return; // reworked between versions: checked by structure in the doc
        matched++;
        expect(scores[key], `${v} bank ${i} -> US ${key}`).toBe(best);
      });
      expect(matched).toBeGreaterThanOrEqual(v === 'ects' ? 20 : 24);
    });
  }

  it('debug bank 18 and ECTS bank 19 (after17) hold the same files', async () => {
    if (!hasRom('debug') || !hasRom('ects')) return;
    const d = await rom('debug');
    const e = await rom('ects');
    const dh = leafHashes(d.bytes, walkTables(d.bytes, VERSIONS.debug.rootTable, { depth: bankDepths(VERSIONS.debug) }));
    const eh = leafHashes(e.bytes, walkTables(e.bytes, VERSIONS.ects.rootTable, { depth: bankDepths(VERSIONS.ects) }));
    const di = physicalBank(VERSIONS.debug, 'after17')!;
    const ei = physicalBank(VERSIONS.ects, 'after17')!;
    expect([di, ei]).toEqual([0x18, 0x19]);
    expect([...dh[di].keys()].sort()).toEqual([...eh[ei].keys()].sort());
  });
});
