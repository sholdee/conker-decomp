// Checks every per-version layout value in src/core/versions.ts against the ROM bytes, the bank map against
// the content of the US ROM, and that the container level leaves no byte unknown. Each check repeats one
// step of "Finding the layout of each version" in docs/formats/containers.md.

import { createHash } from 'node:crypto';
import { describe, expect, it } from 'vitest';
import { s32, u16, u32 } from '../src/core/bytes.ts';
import { Explorer } from '../src/core/explorer.ts';
import { GAME_CODE_VRAM } from '../src/core/gamecode.ts';
import { allNodes, BANK_DEPTH, bankDepths, looksLikeTable, walkTables, type TableNode } from '../src/core/romtable.ts';
import { unrzip } from '../src/core/rzip.ts';
import { findAll, findTable } from '../src/core/signature.ts';
import { locateTextureSizes } from '../src/core/texpool.ts';
import { physicalBank, VERSIONS, type BankKey, type VersionId } from '../src/core/versions.ts';
import { leftover, padding, raw } from '../src/formats/basic.ts';
import { locateTextIcons } from '../src/formats/font/glyphs.ts';
import { levelDataTables } from '../src/formats/leveldata/datatables.ts';
import { findHandlerDispatcher, taskManifest } from '../src/formats/script/manifest.ts';
import { US_SYMBOLS } from '../src/gen/symbols.us.ts';
import { findPartSets } from '../src/runtime/partsets.ts';
import { findTextureTables } from '../src/runtime/tables.ts';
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
    // The whole init data block: rspboot + audio microcode text, the init .data, the audio microcode data
    // (four fixed regions, core/versions.ts bootRegions).
    const initBlock = { start: fixed.rspboot.start, end: fixed.audio_ucode_data.end };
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
      expect(initBlock.end).toBe(fixed.ucode.start);
    });

    it('gRomFiles (bootmain.c .data) = {game code, debugger} at init data + 0x1A00', async () => {
      const b = (await rom(v)).bytes;
      // src: init/Boot/BootMain/bootmain.c:gRomFiles. The init data before it (RSP boot code and the
      // other init .data) is the same size in all four builds.
      const at = findAll(b.subarray(initBlock.start, initBlock.end), be32(gameStart, info.debugger.start), 4);
      expect(at).toEqual([0x1a00]);
    });

    it('init data starts with the same RSP boot code as US', async () => {
      if (!hasRom('us')) return;
      const b = (await rom(v)).bytes;
      const us = (await rom('us')).bytes;
      const usAt = VERSIONS.us.fixed.find((r) => r.id === 'rspboot')!.start;
      // The init code ends with the last function's jr $ra (and its delay slot, then nop alignment).
      expect([-16, -12, -8].map((d) => u32(b, initBlock.start + d))).toContain(0x03e00008);
      expect(Buffer.compare(b.subarray(initBlock.start, initBlock.start + 0xd0), us.subarray(usAt, usAt + 0xd0))).toBe(0);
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
      const root = info.rootTable;
      // src: game/Rom/RomTable/romtable.c - the first entry's offset / 8 is the entry count.
      const n = s32(b, root) / 8;
      expect(Number.isInteger(n)).toBe(true);
      expect(n).toBe(info.banks.length);
      let prevEnd = root + n * 8;
      for (let i = 0; i < n; i++) {
        const start = root + s32(b, root + i * 8);
        const size = s32(b, root + i * 8 + 4) & 0x0fffffff;
        // Bank 0 starts right after the root entries, and each bank starts where the one before it ends
        // (rounded up to 16 bytes). Only the last entry has the end-of-table flag (info bit 31).
        expect(start, `bank ${i}`).toBeGreaterThanOrEqual(prevEnd);
        expect(start - prevEnd, `bank ${i}`).toBeLessThan(16);
        expect(s32(b, root + i * 8 + 4) < 0, `bank ${i} end flag`).toBe(i === n - 1);
        const key = info.banks[i];
        const depth = typeof key === 'number' ? BANK_DEPTH[key] : 1;
        if (depth > 0) expect(looksLikeTable(b, start, size), `bank ${i} is a table`).toBe(true);
        prevEnd = start + size;
      }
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

    // docs/formats/containers.md, "Verified versions": the ROM-wide part of the check (the format tests do the rest).
    it.skipIf(!info.verified)('a verified version: no indexing issue, no error, no unknown byte, nothing raw but two headers', async () => {
      const ex = await explorer(v);
      expect(ex.issues).toEqual([]);
      const raw = [...ex.assets.values()].filter((a) => a.format === 'raw').map((a) => a.id);
      expect(raw).toEqual(info.gameRaw ? ['fixed/header'] : ['fixed/header', 'game/header']);
      const r = await ex.coverage();
      expect(r.errors).toEqual([]);
      expect(r.bytes.unknown).toBe(0);
    }, 120_000);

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

/** One unpacked file of a bank: its path below the bank, a hash of its bytes, its size and first bytes. */
interface Leaf {
  path: number[];
  hash: string;
  len: number;
  head: Uint8Array;
}

/** The pinned table tree of a ROM and the leaves of each bank (hashed when the test runs, never stored). */
const indexed = new Map<VersionId, Promise<{ tree: TableNode; leaves: Leaf[][] }>>();
function indexRom(v: VersionId) {
  if (!indexed.has(v)) {
    indexed.set(
      v,
      rom(v).then(({ bytes: b }) => {
        const tree = walkTables(b, VERSIONS[v].rootTable, { depth: bankDepths(VERSIONS[v]) });
        const leaves = tree.children!.map((bank) => {
          const out: Leaf[] = [];
          for (const n of allNodes(bank)) {
            if (n.isTable || n.empty) continue;
            const bytes = n.compressed ? unrzip(b, n.rom.start, n.size) : b.subarray(n.rom.start, n.rom.end);
            out.push({ path: n.path.slice(1), hash: createHash('sha1').update(bytes).digest('hex'), len: bytes.length, head: bytes.slice(0, 16) });
          }
          return out;
        });
        return { tree, leaves };
      }),
    );
  }
  return indexed.get(v)!;
}

/**
 * The retail banks of each version that have no file byte-identical to any US file (docs/formats/containers.md,
 * "Structure"). Their mapping rests on the structural checks in STRUCTURE below.
 */
const NO_IDENTICAL: Record<'eu' | 'debug' | 'ects', number[]> = {
  eu: [0x04, 0x1d],
  debug: [0x04, 0x07, 0x12, 0x17, 0x1d],
  ects: [0x04, 0x07, 0x08, 0x0d, 0x12, 0x17, 0x1c, 0x1d],
};

interface BankPair {
  v: 'eu' | 'debug' | 'ects';
  /** The bank in this version and in US. */
  vb: TableNode;
  ub: TableNode;
  vl: Leaf[];
  ul: Leaf[];
}

const present = (t: TableNode) => t.children!.flatMap((c, i) => (c.empty ? [] : [i]));
const sameHead = (a: Leaf, b: Leaf, n: number) => Buffer.compare(a.head.subarray(0, n), b.head.subarray(0, n)) === 0;

/** The structural facts that tie a bank with no identical file to its retail bank. */
const STRUCTURE: Record<number, (p: BankPair) => void> = {
  // Level geometry: one entry per LevelId. Every level US has is present, and the files start with the
  // same header word.
  0x04: ({ vb, ub, vl, ul }) => {
    expect(vb.children).toHaveLength(69);
    expect(ub.children).toHaveLength(69);
    expect(present(vb)).toEqual(expect.arrayContaining(present(ub)));
    expect(sameHead(vl[0], ul[0], 4)).toBe(true);
  },
  // Save data layout: one 0x45-byte file.
  0x07: ({ vb, ub, vl, ul }) => {
    for (const [t, l] of [[vb, vl], [ub, ul]] as const) {
      expect(t.children).toHaveLength(1);
      expect(l.map((x) => x.len)).toEqual([0x45]);
    }
  },
  // Task tables: 5 entries, only the first one a table, of 9 files.
  0x08: ({ vb, ub }) => {
    for (const t of [vb, ub]) {
      expect(t.children).toHaveLength(5);
      expect(t.children![0].children).toHaveLength(9);
      expect(t.children!.slice(1).every((c) => c.empty)).toBe(true);
    }
  },
  // Sky data: every file is 0x168 bytes.
  0x0d: ({ vl, ul }) => {
    expect(vl.length).toBeGreaterThan(0);
    expect(new Set([...vl, ...ul].map((x) => x.len))).toEqual(new Set([0x168]));
  },
  // Spawn table data: one entry per CharacterType, files at the same 17 indices, all of one size. Most of them
  // start with the same two words as the US file; the others are all zero in one of the two ROMs.
  0x12: ({ v, vb, ub, vl, ul }) => {
    expect(present(vb)).toEqual(present(ub));
    expect(vl).toHaveLength(17);
    expect(new Set(vl.map((x) => x.len)).size).toBe(1);
    expect(new Set(ul.map((x) => x.len))).toEqual(new Set([0x60]));
    const same = vl.filter((x, i) => sameHead(x, ul[i], 8)).length;
    expect(same).toBe({ eu: 17, debug: 15, ects: 11 }[v]);
  },
  // Audio banks: fewer files than US's 7, and the first three start like the US ones.
  0x17: ({ vb, ub, vl, ul }) => {
    expect(ub.children).toHaveLength(7);
    expect(vb.children!.length).toBeLessThan(7);
    for (let i = 0; i < 3; i++) expect(sameHead(vl[i], ul[i], 8), `file ${i}`).toBe(true);
  },
  // Menu and credits strings: 5 language entries, each a table (US fills only the first), and the first
  // file starts with the same strings.
  0x1c: ({ vb, ub, vl, ul }) => {
    expect(vb.children).toHaveLength(5);
    expect(ub.children).toHaveLength(5);
    expect(ub.children![0].isTable).toBe(true);
    expect(vb.children!.every((c) => c.isTable)).toBe(true);
    expect(sameHead(vl[0], ul[0], 16)).toBe(true);
  },
  // HUD image panel ids: a 0x90-byte file directly under the root.
  0x1d: ({ vb, ub, vl, ul }) => {
    for (const [t, l] of [[vb, vl], [ub, ul]] as const) {
      expect(t.isTable).toBe(false);
      expect(t.path).toHaveLength(1);
      expect(l.map((x) => x.len)).toEqual([0x90]);
    }
  },
};

/** The banks indexed by an enum (the first index below the bank): LevelId and CharacterType. */
const LEVEL_BANKS = [0x04, 0x05, 0x06, 0x0b, 0x0c, 0x0e, 0x10, 0x15, 0x19];
const CHARACTER_BANKS = [0x01, 0x02, 0x0f, 0x11, 0x12];

/**
 * Files identical to exactly one US file of the same bank, but at a different enum index
 * (bank:path -> US path). docs/formats/containers.md, "Enums", explains them.
 */
const ENUM_EXCEPTIONS: Record<'eu' | 'debug' | 'ects', string[]> = {
  eu: [],
  debug: [
    'c:44/4->19/4',
    // 2-byte level settings: each is 2 less than the US value at the same level, which equals another level's.
    ...['34->29', '43->26', '45->36', '48->43', '51->45', '52->48', '56->54', '63->51'].map((s) => `15:${s.replace('->', '/1->')}/1`),
    'f:61->58',
    'f:104->84',
  ],
  ects: [
    '10:33->52',
    '15:33/1->54/1',
    '15:34/1->58/1',
    // Character 22 has 8 animation clips that US has only under character 0.
    ...[[66, 1198], [67, 1199], [68, 1212], [69, 1213], [70, 1214], [71, 1215], [72, 1216], [73, 1217]].map(([c, u]) => `2:22/${c}->0/${u}`),
    'f:118->164',
    'f:163->67',
  ],
};

describe.skipIf(!hasRom('us'))('bank map by content', () => {
  for (const v of ['eu', 'debug', 'ects'] as const) {
    it.skipIf(!hasRom(v))(`${v}: each bank shares the most identical files with its retail bank`, async () => {
      const us = await indexRom('us');
      const ver = await indexRom(v);
      const info = VERSIONS[v];
      const uh = us.leaves.map((l) => new Set(l.map((x) => x.hash)));
      const none: number[] = [];
      let retail = 0;
      ver.leaves.forEach((l, i) => {
        const key = info.banks[i];
        const scores = uh.map((u) => l.filter((x) => u.has(x.hash)).length);
        const best = Math.max(...scores);
        if (typeof key !== 'number') {
          // A prototype-only bank has no file in common with any retail bank.
          expect(best, `${v} bank ${i}`).toBe(0);
          return;
        }
        retail++;
        if (best === 0) none.push(key);
        else expect(scores[key], `${v} bank ${i} -> US ${key}`).toBe(best);
      });
      expect(retail).toBe(0x1e);
      expect(none).toEqual(NO_IDENTICAL[v]);
    });

    it.skipIf(!hasRom(v))(`${v}: the banks with no identical file have the structure of their retail bank`, async () => {
      const us = await indexRom('us');
      const ver = await indexRom(v);
      const info = VERSIONS[v];
      for (const key of NO_IDENTICAL[v]) {
        const i = physicalBank(info, key)!;
        const check = STRUCTURE[key];
        expect(check, `no structural check for retail bank ${key}`).toBeDefined();
        try {
          check({ v, vb: ver.tree.children![i], ub: us.tree.children![key], vl: ver.leaves[i], ul: us.leaves[key] });
        } catch (e) {
          throw new Error(`${v} bank ${i} (retail ${key.toString(16)}): ${(e as Error).message}`);
        }
      }
    });

    it.skipIf(!hasRom(v))(`${v}: identical files in the LevelId and CharacterType banks sit at the same index`, async () => {
      const us = await indexRom('us');
      const ver = await indexRom(v);
      const info = VERSIONS[v];
      const found: string[] = [];
      let same = 0;
      let other = 0;
      for (const key of [...LEVEL_BANKS, ...CHARACTER_BANKS]) {
        const at = new Map<string, number[]>();
        for (const x of us.leaves[key]) at.set(x.hash, [...(at.get(x.hash) ?? []), x.path[0]]);
        for (const x of ver.leaves[physicalBank(info, key)!]) {
          const idx = at.get(x.hash);
          if (!idx) continue;
          if (idx.includes(x.path[0])) same++;
          else {
            other++;
            // A file that US has at several indices (empty or shared data) says nothing about the order.
            if (new Set(idx).size === 1) found.push(`${key.toString(16)}:${x.path.join('/')}->${us.leaves[key].find((u) => u.hash === x.hash)!.path.join('/')}`);
          }
        }
      }
      expect(found).toEqual(ENUM_EXCEPTIONS[v]);
      expect(same / (same + other)).toBeGreaterThan(0.95);
    });
  }

  it('debug bank 18 and ECTS bank 19 (after17) hold the same files', async () => {
    if (!hasRom('debug') || !hasRom('ects')) return;
    const d = await indexRom('debug');
    const e = await indexRom('ects');
    const di = physicalBank(VERSIONS.debug, 'after17')!;
    const ei = physicalBank(VERSIONS.ects, 'after17')!;
    expect([di, ei]).toEqual([0x18, 0x19]);
    expect(d.leaves[di].map((x) => x.hash).sort()).toEqual(e.leaves[ei].map((x) => x.hash).sort());
  });
});

// ---- the .data symbols of each version (versions.ts `symbols`, docs/formats/containers.md) ------------------------

/** US pool id -> this version's id of the byte-identical texture (unique on both sides), hashed at test time. */
const texMaps = new Map<VersionId, Promise<Map<number, number>>>();
function textureIdMap(v: VersionId): Promise<Map<number, number>> {
  if (!texMaps.has(v)) {
    texMaps.set(
      v,
      (async () => {
        const hashes = (ex: Explorer) => {
          const m = new Map<string, number[]>();
          for (const t of ex.pool!.items) {
            if (t.empty) continue;
            const k = createHash('sha1').update(ex.unpacked(`tex/${t.index}`)).digest('hex');
            m.set(k, [...(m.get(k) ?? []), t.index]);
          }
          return m;
        };
        const hu = hashes(await explorer('us'));
        const hv = hashes(await explorer(v));
        const out = new Map<number, number>();
        for (const [k, ids] of hu) {
          const o = hv.get(k);
          if (o?.length === 1 && ids.length === 1) out.set(ids[0], o[0]);
        }
        return out;
      })(),
    );
  }
  return texMaps.get(v)!;
}

type DataSymbolName = Parameters<Explorer['dataSymbol']>[0];
/** Tables whose US bytes every version has unchanged: [symbol, length, findTable stride]. */
const US_TABLES: [DataSymbolName, number, number][] = [
  ['D_80084930', 0x1000, 8],
  ['gCosTable', 0x104, 4],
  ['gTintPresets', 21, 3],
  ['gTintPresetSteps', 3, 3],
  ['gTintPresetAmps', 21, 3],
  ['gTintPresetTargets', 21, 3],
  ['gRandomState', 8, 8],
];

for (const v of ALL.filter((x) => x !== 'us')) {
  describe.skipIf(!hasRom(v) || !hasRom('us'))(`.data symbols ${v}`, () => {
    it('findTable finds the US tables exactly at the recorded addresses', async () => {
      const us = await explorer('us');
      const ex = await explorer(v);
      for (const [sym, len, stride] of US_TABLES) {
        const at = us.dataSymbol(sym)!;
        const m = findTable(ex.game.data!, us.game.data!.subarray(at, at + len), { stride, align: stride === 3 ? 1 : 4 });
        expect(m, sym).toBeDefined();
        expect(m!.exact, sym).toBe(true);
        expect(m!.at, sym).toBe(ex.dataSymbol(sym));
      }
    });

    it('findTable finds gGroupedObjectDefaults (fuzzy: the prototypes changed records) at the recorded address', async () => {
      const us = await explorer('us');
      const ex = await explorer(v);
      const at = us.dataSymbol('gGroupedObjectDefaults')!;
      const m = findTable(ex.game.data!, us.game.data!.subarray(at, at + 114 * 12), { stride: 12, align: 4 })!;
      expect(m).toBeDefined();
      expect(m.at).toBe(ex.dataSymbol('gGroupedObjectDefaults'));
      expect([m.exact, m.score]).toEqual({ eu: [true, 114], debug: [false, 112], ects: [false, 102] }[v as 'eu' | 'debug' | 'ects']);
    });

    it('the shape search finds the recorded gPartSets (runtime/partsets.ts:findPartSets)', async () => {
      const ex = await explorer(v);
      const f = findPartSets(ex.game.data!, ex.version.dataVram)!;
      expect(f.addr).toBe(ex.version.symbols.gPartSets);
      expect(f.count).toBe({ eu: 175, debug: 174, ects: 157 }[v as 'eu' | 'debug' | 'ects']);
    });

    it('the shape searches find the recorded gSkyTextureSets, gLevelAssetLists, D_800915DC and gScriptStartHandlers', async () => {
      const ex = await explorer(v);
      const blind = { ...ex.version, symbols: {} };
      expect(ex.version.dataVram + locateTextIcons(ex.game, blind)![0].at).toBe(ex.version.symbols.D_800915DC);
      // The level tables of a ROM whose version knows no addresses: the shape searches alone.
      const t = levelDataTables(new Explorer({ ...(await rom(v)), version: blind }, []));
      expect(t.at.gSkyTextureSets).toBe(ex.version.symbols.gSkyTextureSets);
      expect(t.at.gLevelAssetLists).toBe(ex.version.symbols.gLevelAssetLists);
      const m = taskManifest(ex)!;
      expect(m.handlersVram).toBe(ex.version.symbols.gScriptStartHandlers);
      // The interpreter's dispatch loads the four handler tables, 15 words apart (cmdtables.c).
      const h = findHandlerDispatcher(ex.game.code)!;
      expect(h[0]).toBe(ex.version.symbols.gScriptStartHandlers ?? US_SYMBOLS.gScriptStartHandlers);
      expect(h.map((x) => x - h[0])).toEqual([0, 0x3c, 0x78, 0xb4]);
      // The task records end at the tables (US, EU), 8 bytes before them (debug), or elsewhere (ECTS).
      expect(m.handlersVram - (m.vram + m.tasks.length * (v === 'ects' ? 0x1c : 0x14))).toBe({ us: 0, eu: 0, debug: 8, ects: 0x124 }[v]);
    });

    it('texturetables.c: every US texture id has the version id of the byte-identical texture at the mapped word', async () => {
      const us = await explorer('us');
      const ex = await explorer(v);
      const map = await textureIdMap(v);
      const ud = us.game.data!, vd = ex.game.data!;
      const base = us.dataSymbol('D_80090150')!;
      // EU, debug: one run, the whole unit from the recorded D_80090150 (findTextureTables agrees). ECTS: its runs.
      const runs = ex.version.textureTables ?? [[0, 0x1820, ex.version.symbols.D_80090150!] as const];
      if (!ex.version.textureTables) expect(findTextureTables(vd)).toBe(ex.dataSymbol('D_80090150'));
      let total = 0;
      for (const [usOff, len, vram] of runs) {
        let anchors = 0;
        for (let k = 0; k < len; k += 4) {
          const id = u32(ud, base + usOff + k);
          const want = id > 0 && id < us.version.texturePool.count ? map.get(id) : undefined;
          if (want === undefined) continue;
          expect(u32(vd, vram - ex.version.dataVram + k), `US +0x${(usOff + k).toString(16)}`).toBe(want);
          anchors++;
        }
        // At least one matching id per 16 words of a run.
        expect(anchors * 16, `run at US +0x${usOff.toString(16)}`).toBeGreaterThanOrEqual(len / 4);
        total += anchors;
      }
      expect(total).toBe({ eu: 622, debug: 592, ects: 493 }[v as 'eu' | 'debug' | 'ects']);
    });
  });
}
