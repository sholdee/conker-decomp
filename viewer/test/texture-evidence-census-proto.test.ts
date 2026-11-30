// The load census of the prototypes (src/formats/texture/evidence/protocensus.ts). Every table of that file is
// derived again from the local ROMs: the functions are found from the US code (core/codesig.ts), the call sites and
// the link-time constants are scanned in the prototype's own code, and the reachable set is checked against every
// texture a use by the game decides. Holds no game data: addresses, ids and counts only.

import { describe, expect, it } from 'vitest';
import { addressRefs, callSites, jumpTarget, linkConstants, maskCode, matchFunction, type MaskedCode } from '../src/core/codesig.ts';
import { GAME_CODE_VRAM } from '../src/core/gamecode.ts';
import { rzipSize } from '../src/core/rzip.ts';
import type { Explorer } from '../src/core/explorer.ts';
import type { VersionId } from '../src/core/versions.ts';
import { codeSpace } from '../src/formats/code/space.ts';
import { drawsImagePanel, ICON_INDEX_MAX, MENU_INDEX_RANGE, menuTableBases, PROTO_CENSUS, protoDataRegions, protoReachableIds, type ProtoConstant, type ProtoId } from '../src/formats/texture/evidence/protocensus.ts';
import { CODE_TEXTURE_IDS, CODE_TEXTURES, CODE_TEXTURES_NOT_DRAWN, codeReadingId, PROTO_CODE_TEXTURES } from '../src/formats/texture/codetex.ts';
import type { EvidenceCtx } from '../src/formats/texture/evidence/types.ts';
import { findHudIcons, HUD_SPRITES_NOT_DRAWN, HUD_US_MENU_LAYOUT } from '../src/formats/texture/hudtex.ts';
import { SPRITE2D_SITES } from '../src/formats/texture/sprite2dtex.ts';
import { loadVerdict, textureIndex, WEAK_KINDS, type TexIndexEntry } from '../src/formats/texture/texinfo.ts';
import { readGameTables } from '../src/runtime/tables.ts';
import { MAP_NAMES, MAP_SYMBOLS } from '../src/gen/map.us.ts';
import { explorer, hasRom } from './roms.ts';

const PROTOS: ProtoId[] = ['debug', 'ects'];

/** US functions by name, from the linker map: VRAM and size. */
const US_FUNCS = (() => {
  const names = MAP_NAMES.split(' ');
  const out = new Map<string, { vram: number; size: number }>();
  let v = 0;
  for (let i = 0; i < MAP_SYMBOLS.length; i += 2) {
    v += MAP_SYMBOLS[i];
    out.set(names[i / 2], { vram: v, size: MAP_SYMBOLS[i + 1] });
  }
  return out;
})();

const codes = new Map<string, Promise<MaskedCode>>();
const gameCode = (v: VersionId): Promise<MaskedCode> => {
  if (!codes.has(v)) codes.set(v, explorer(v).then((ex) => maskCode(ex.game.code, GAME_CODE_VRAM)));
  return codes.get(v)!;
};

/** Every MIPS region of a ROM outside the game code (init, the debugger), and every data region, with its VRAM. */
async function otherRegions(ex: Explorer): Promise<{ code: MaskedCode[]; data: { vram: number; bytes: Uint8Array }[] }> {
  const space = await codeSpace(ex);
  const code: MaskedCode[] = [];
  const data: { vram: number; bytes: Uint8Array }[] = [];
  for (const p of space.plans.values()) {
    for (const r of p.regions) {
      if (r.vram < 0) continue;
      const bytes = p.bytes.subarray(r.start, r.end);
      if (r.kind === 'mips' && p.id !== 'game/code') code.push(maskCode(bytes, r.vram));
      if (r.kind === 'data') data.push({ vram: r.vram, bytes });
    }
  }
  return { code, data };
}

function ctxOf(ex: Explorer): EvidenceCtx {
  const ix = textureIndex(ex);
  const sizes = new Map<number, number>();
  for (const t of ex.pool?.items ?? []) if (!t.empty) sizes.set(t.index, rzipSize(ex.rom, t.rom.start));
  return { ex, sizes, tables: readGameTables(ex.game, ex.version), dataVram: ix.dataVram, plain: () => { throw new Error('unused'); } };
}

/** The callee most aligned US call sites of `name` call in the prototype. */
function calleeOf(us: MaskedCode, proto: MaskedCode, name: string): number {
  const f = US_FUNCS.get(name)!;
  const votes = new Map<number, number>();
  const callers = [...US_FUNCS.values()].filter((x) => x.vram >= us.vram && x.vram < us.vram + us.words.length * 4);
  for (const site of callSites(us, f.vram)) {
    const c = callers.find((x) => x.vram <= site && site < x.vram + x.size);
    const m = c && matchFunction(us, c.vram, c.size, proto);
    const j = m?.pairs.get((site - us.vram) >> 2);
    if (j !== undefined && jumpTarget(proto, j) >= 0) votes.set(jumpTarget(proto, j), (votes.get(jumpTarget(proto, j)) ?? 0) + 1);
  }
  return [...votes].sort((a, b) => b[1] - a[1])[0]?.[0] ?? -1;
}

describe('code signatures', () => {
  it('masks what the linker fills in, and lines two copies of a function up', () => {
    const w = (...ws: number[]) => new Uint8Array(ws.flatMap((x) => [x >>> 24, (x >>> 16) & 255, (x >>> 8) & 255, x & 255]));
    // lui a0, %hi; addiu a0, a0, %lo; jal f; lw t0, 0x10(sp); jr ra; nop - at two addresses, with another symbol
    const a = maskCode(w(0x3c040000, 0x24840d0f, 0x0d44343b, 0x8fa80010, 0x03e00008, 0, 0x24020001, 0x24020002), 0x15000000);
    const b = maskCode(w(0x24020007, 0x3c040000, 0x24840d32, 0x0d444e39, 0x8fa80018, 0x03e00008, 0, 0x24020001), 0x15001000);
    expect(a.resolved[1]).toBe(0xd0f);
    expect(a.masked[2]).toBe(0x0c000000);
    expect(linkConstants(a)).toEqual([{ at: 0x15000004, value: 0xd0f }]);
    expect(linkConstants(b)).toEqual([{ at: 0x15001008, value: 0xd32 }]);
    expect(callSites(b, 0x151138e4)).toEqual([0x1500100c]);
    const m = matchFunction(a, 0x15000000, 28, b)!;
    expect(m.vram).toBe(0x15001004);
    expect(m.equal).toBe(7);
    expect(m.pairs.get(1)).toBe(2);
    // a float in a data island (0x3F800000 has the opcode of lui) is no constant
    expect(linkConstants(maskCode(w(0x3f800000, 0x24840d0f), 0x15000000))).toEqual([]);
  });
});

for (const v of PROTOS) {
  const p = PROTO_CENSUS[v];
  describe.skipIf(!hasRom(v))(`the load census of ${v}`, () => {
    it.skipIf(!hasRom('us'))('finds the loaders from the US code, and lists every call of them', async () => {
      const us = await gameCode('us');
      const c = await gameCode(v);
      expect(calleeOf(us, c, 'texture_getAddress')).toBe(p.getAddress);
      expect(calleeOf(us, c, 'texture_resolveDl')).toBe(p.resolveDl);
      expect(calleeOf(us, c, 'texture_getRomAddress')).toBe(p.getRomAddress);
      expect(calleeOf(us, c, 'hud_drawSprite')).toBe(p.hudDrawSprite);
      expect(callSites(c, p.getAddress)).toEqual(p.getAddressSites.map((s) => s[0]));
      expect(callSites(c, p.resolveDl)).toEqual(p.resolveDlSites.map((s) => s[0]));
      expect(callSites(c, p.hudDrawSprite)).toEqual(p.hudSites.map((s) => s[0]));
      // texture_getRomAddress has one caller, inside texture_getAddress: nothing else reads the pool
      const rom = callSites(c, p.getRomAddress);
      expect(rom.length).toBe(1);
      expect(rom[0] - p.getAddress).toBeGreaterThan(0);
      expect(rom[0] - p.getAddress).toBeLessThan(0x290);
    });

    it('has no other call of the loaders: not from another code region, and not through a pointer', async () => {
      const ex = await explorer(v);
      const c = await gameCode(v);
      const other = await otherRegions(ex);
      expect(other.code.length).toBeGreaterThanOrEqual(2); // init and the debugger
      for (const target of [p.getAddress, p.resolveDl, p.getRomAddress]) {
        for (const r of other.code) {
          expect(callSites(r, target)).toEqual([]);
          expect(addressRefs(r, target)).toEqual([]);
        }
        expect(addressRefs(c, target)).toEqual([]);
        for (const r of other.data) for (let o = 0; o + 4 <= r.bytes.length; o += 4) expect(new DataView(r.bytes.buffer, r.bytes.byteOffset + o, 4).getUint32(0) === target, `data word @${(r.vram + o).toString(16)}`).toBe(false);
      }
      // gTextureRomSizes (the pool's size table) is named by four pairs, as on US: two in texture_getRomAddress,
      // one in texture_getAddress and one in level_readTextureSizes (which reads only the size headers).
      const sizesAt = ex.version.symbols.gTextureRomSizes!;
      const sizeRefs = addressRefs(c, sizesAt);
      expect(sizeRefs.length).toBe(4);
      expect(sizeRefs.filter((at) => at >= p.getAddress && at < p.getRomAddress + 0x90).length).toBe(3);
      for (const r of other.code) expect(addressRefs(r, sizesAt)).toEqual([]);
      // The bound of texture_getAddress: `slti $at, index, numTextures` in its first instructions.
      const k0 = (p.getAddress - c.vram) >> 2;
      const bounds = [...c.words.subarray(k0, k0 + 40)].filter((w) => w >>> 26 === 0x0a).map((w) => w & 0xffff);
      expect(bounds.length).toBeGreaterThan(0);
      expect(new Set(bounds)).toEqual(new Set([p.numTextures]));
      expect(p.numTextures).toBe(ex.version.texturePool.count);
    });

    it('lists every link-time constant of the game code', async () => {
      const c = await gameCode(v);
      expect(linkConstants(c).map((k) => [k.at, k.value])).toEqual(p.constants.map((k) => [k.at, k.id]));
      // no other code region has one below the texture count (the debugger and init name no texture)
      const other = await otherRegions(await explorer(v));
      for (const r of other.code) expect(linkConstants(r).filter((k) => k.value < p.numTextures)).toEqual([]);
    });

    it('knows the writers of gHudSprite, the icon table and the sky tables', async () => {
      const ex = await explorer(v);
      const c = await gameCode(v);
      const ctx = ctxOf(ex);
      const d = ex.game.data!;
      const vram = ex.game.dataVram!;
      // gHudSprite is named only in the game code, in the functions the header of protocensus.ts lists
      expect(addressRefs(c, p.gHudSprite, p.gHudSprite + 12).length).toBe(p.gHudSpriteRefs);
      for (const r of (await otherRegions(ex)).code) expect(addressRefs(r, p.gHudSprite, p.gHudSprite + 12)).toEqual([]);
      // text_drawQueue compares the icon record with one address: the record whose image it pulses
      const icons = findHudIcons(d, (id) => ctx.sizes.has(id))!;
      expect(vram + icons.at).toBe(p.gHudIcons);
      expect(p.pulseIcon).toBe(p.gHudIcons + 25 * 8);
      expect(addressRefs(c, p.pulseIcon).length).toBe(1);
      // the index is a u8 minus 1: text_drawQueue loads node->icon with `lbu rX, 0x9(node)` next to the address of
      // gHudIcons and indexes with `addiu rY, rX, -1` (so ICON_INDEX_MAX, 254, bounds it)
      const iconLoad = addressRefs(c, p.gHudIcons).some((at) => {
        const k = (at - c.vram) >> 2;
        const ws = [...c.words.subarray(k - 4, k + 4)];
        const lbu = ws.find((w) => w >>> 26 === 0x24 && (w & 0xffff) === 9);
        if (lbu === undefined) return false;
        const rt = (lbu >>> 16) & 31;
        return ws.some((w) => w >>> 26 === 0x09 && (w & 0xffff) === 0xffff && ((w >>> 21) & 31) === rt);
      });
      expect(iconLoad).toBe(true);
      expect(ICON_INDEX_MAX).toBe(254);
      // the HudSprite structs and the sprite descs are named by the code at the recorded addresses
      for (const [at] of p.unitHudSprites) expect(addressRefs(c, at).length, at.toString(16)).toBeGreaterThan(0);
      expect(p.spriteDescs.map(([us]) => us)).toEqual(SPRITE2D_SITES.map((s) => s.desc));
      for (const [, at] of p.spriteDescs) expect(addressRefs(c, at).length, at.toString(16)).toBeGreaterThan(0);
      // the sky table: skySets pointers to five-id arrays, and no pointer after them
      const sky = p.gSkyTextureSets - vram;
      const ptr = (i: number) => new DataView(d.buffer, d.byteOffset + sky + i * 4, 4).getUint32(0);
      for (let i = 0; i < p.skySets; i++) expect(ptr(i) >= vram && ptr(i) < p.gSkyTextureSets, `set ${i}`).toBe(true);
      expect(ptr(p.skySets) >= vram && ptr(p.skySets) < vram + d.length).toBe(false);
      expect(textureIndex(ex).skySets?.length).toBe(p.skySets);
      // the preload: its call site is one of the listed sites, and gExpansionPak is read just before it
      expect(p.getAddressSites.some((s) => s[0] === p.skyPreload.at)).toBe(true);
      const refs = addressRefs(c, p.gExpansionPak);
      expect(refs.some((r) => r < p.skyPreload.at && p.skyPreload.at - r < 0x80)).toBe(true);
      const k = (p.skyPreload.at - c.vram) >> 2;
      // the loop bound: `addiu $at/$s2, $zero, count` within the loop
      expect([...c.words.subarray(k - 16, k + 6)].some((w) => (w & 0xffe0ffff) >>> 0 === ((0x24000000 | p.skyPreload.count) >>> 0))).toBe(true);
      // gExpansionPak: outside its init function every reference is a load (lbu), in every code region
      const regions = [c, ...(await otherRegions(ex)).code];
      const inWriter = (at: number) => at >= p.gExpansionPakWriter && at < p.gExpansionPakWriter + 0x50;
      const others = regions.flatMap((r) => addressRefs(r, p.gExpansionPak).filter((at) => !inWriter(at)).map((at) => r.words[(at - r.vram) >> 2] >>> 26));
      expect(others.length).toBeGreaterThan(5);
      expect(new Set(others)).toEqual(new Set([0x24]));
      const init = regions.find((r) => p.gExpansionPakWriter >= r.vram && p.gExpansionPakWriter < r.vram + r.words.length * 4)!;
      const w0 = (p.gExpansionPakWriter - init.vram) >> 2;
      const body = [...init.words.subarray(w0, w0 + 20)];
      const end = body.indexOf(0x03e00008, v === 'debug' ? 0 : 8); // jr $ra (ECTS returns once from each branch)
      if (p.skyPreload.live) {
        // ECTS: `sb $t7, %lo(gExpansionPak)($at)` with $t7 = 1 when osMemSize is not below 0x800000
        expect(body).toContain(0x240f0001);
        expect(body).toContain((0xa02f0000 | (p.gExpansionPak & 0xffff)) >>> 0);
      } else {
        // debug: the last instructions before the return clear the flag whenever it is not 0
        // lbu $t8, 0($v0); beqz $t8, +2; nop; sb $zero, 0($v0); jr $ra
        expect(body.slice(end - 4, end + 1)).toEqual([0x90580000, 0x13000002, 0, 0xa0400000, 0x03e00008]);
        expect(body.filter((w) => w === 0x03e00008).length).toBe(1);
      }
    });

    it.skipIf(!hasRom('us'))('indexes the menu image tables only at the listed sites, with a byte or a loop counter', async () => {
      const ex = await explorer(v);
      const us = await gameCode('us');
      const c = await gameCode(v);
      const bases = menuTableBases(p, ex.game.data!, ex.game.dataVram!);
      expect(bases.length).toBe(3);
      // The two menu functions of this ROM (found from the US code; not the same instructions, see protocensus.ts).
      const fns = ['hud_drawMenuOverlay', 'hud_drawModeMenuOverlay'].map((n) => {
        const f = US_FUNCS.get(n)!;
        const m = matchFunction(us, f.vram, f.size, c)!;
        expect(m.equal, n).toBeLessThan(m.length);
        return [m.vram, m.vram + m.length * 4 + 0x100] as const;
      });
      const byBase = new Map<number, number[]>();
      for (const [b, at] of p.menuTableRefs) {
        const base = typeof b === 'number' ? b : bases[['pv+0x20', 'pv+0x3c', 'pv+0x60'].indexOf(b)];
        (byBase.get(base) ?? byBase.set(base, []).get(base)!).push(at);
      }
      for (const base of bases) {
        // every %hi/%lo of the base is a listed site, in one of the two functions
        expect(addressRefs(c, base), base.toString(16)).toEqual(byBase.get(base));
        for (const at of byBase.get(base)!) {
          expect(fns.some(([a, b]) => at >= a && at < b), at.toString(16)).toBe(true);
          // the index: `sll rI, rX, 2` just before, with rX a signed byte (lb) loaded in the same window or the loop
          // counter $s1; ECTS adds a second lb * 4 to the stop
          const k = (at - c.vram) >> 2;
          const win = [...c.words.subarray(k - 16, k + 4)];
          const shifts = win.filter((w) => w >>> 26 === 0 && (w & 0x3f) === 0 && ((w >>> 6) & 31) === 2 && ((w >>> 16) & 31) !== 0);
          expect(shifts.length, at.toString(16)).toBeGreaterThan(0);
          for (const s of shifts) {
            const rx = (s >>> 16) & 31;
            const byte = win.some((w) => w >>> 26 === 0x20 && ((w >>> 16) & 31) === rx);
            expect(byte || rx === 17 || rx === 5, `${at.toString(16)}: index register ${rx}`).toBe(true);
          }
        }
      }
      expect(MENU_INDEX_RANGE).toEqual([-256, 255]);
    });

    it.skipIf(!hasRom('us'))('reads a code texture only where its own code draws it, with the same tile setup', async () => {
      const ex = await explorer(v);
      const us = await gameCode('us');
      const c = await gameCode(v);
      const d = ex.game.data!, dv = ex.game.dataVram!;
      // The ids this ROM's own code names: its link-time constants (with the offsets their code adds; a gHudSprite id
      // with its frames and tiles), and the .data words that its hud_drawNumber, screen_drawIris and
      // screen_drawLetterbox read (the %hi/%lo pairs before each of those calls).
      const own = new Map<number, ProtoConstant[]>();
      const put = (id: number, k: ProtoConstant) => (own.get(id) ?? own.set(id, []).get(id)!).push(k);
      for (const k of p.constants) {
        if (k.hud) for (const f of k.hud.frames) for (let t = 0; t < k.hud.tiles; t++) put(k.id + f + t, k);
        else for (let n = (k.span ?? [0, 0])[0]; n <= (k.span ?? [0, 0])[1]; n++) put(k.id + n, k);
      }
      const words = new Set<number>();
      for (const [at, via, arg] of p.getAddressSites) {
        if (via !== 'D' || !/hud_drawNumber|screen_drawIris|screen_drawLetterbox/.test(arg)) continue;
        const k0 = (at - c.vram) >> 2;
        for (let k = k0 - 40; k <= k0; k++) {
          const a = c.resolved[k];
          if (a >= dv && a + 0x28 <= dv + d.length) for (let o = 0; o < 0x28; o += 4) words.add(new DataView(d.buffer, d.byteOffset + a - dv + o, 4).getUint32(0));
        }
      }
      const notDrawn = CODE_TEXTURES_NOT_DRAWN[v] ?? {};
      const protoOwn = PROTO_CODE_TEXTURES[v] ?? [];
      for (const [u, id] of Object.entries(CODE_TEXTURE_IDS[v]!)) {
        const us0 = Number(u);
        const srcs = own.get(id) ?? [];
        if (notDrawn[us0]) {
          // no constant of a draw of this texture (a gHudSprite id, or the US function's constant) and no table word:
          // at most the constant of a draw of this ROM's own (PROTO_CODE_TEXTURES)
          expect(words.has(id), `${v} ${id.toString(16)}`).toBe(false);
          for (const k of srcs) expect(!k.hud && protoOwn.some((q) => q.id === k.id), `${v} ${id.toString(16)}: ${k.why}`).toBe(true);
          continue;
        }
        expect(srcs.length > 0 || words.has(id), `${v}: US ${us0.toString(16)} -> ${id.toString(16)} is named by this ROM's code`).toBe(true);
      }
      // The tile setup: the display-list words (lui/ori immediates of the texture commands and their w1 words) that
      // follow the US constant of a code texture also appear around the prototype's constant (IDO can hoist one).
      const usK = linkConstants(us);
      const setup = (m: MaskedCode, from: number, to: number) => {
        const out = new Set<number>();
        const hi = new Map<number, number>();
        for (let a = from; a < to; a += 4) {
          const w = m.words[(a - m.vram) >> 2];
          let x: number | undefined;
          if (w >>> 26 === 0x0f) hi.set((w >>> 16) & 31, (w & 0xffff) << 16), (x = ((w & 0xffff) << 16) >>> 0);
          else if (w >>> 26 === 0x0d && hi.has((w >>> 21) & 31)) x = (hi.get((w >>> 21) & 31)! | (w & 0xffff)) >>> 0;
          if (x !== undefined && x !== 0 && ([0xfd, 0xf5, 0xf4, 0xf3, 0xf2, 0xf0].includes(x >>> 24) || x >>> 24 <= 0x0f)) out.add(x);
        }
        return out;
      };
      for (const t of CODE_TEXTURES) {
        const id = codeReadingId(v, t.id);
        if (id === undefined) continue;
        for (const k of (own.get(id) ?? []).filter((x) => !x.hud)) {
          const pw = setup(c, k.at - 1200, k.at + 400);
          const best = Math.min(...usK.filter((x) => x.value === t.id).map((x) => [...setup(us, x.at, x.at + 320)].filter((w) => !pw.has(w)).length));
          expect(best, `${v} ${id.toString(16)} @${k.at.toString(16)} (US ${t.id.toString(16)})`).toBe(0);
        }
      }
      // hud_drawStartupScene's AssetSym_089C is a 16x16 gHudSprite: the prototype sets width and height to 0x10 around its constant too.
      const k89c = p.constants.find((k) => k.hud && k.why.includes('&D_89C'));
      if (k89c) {
        const kk = (k89c.at - c.vram) >> 2;
        const win = [...c.words.subarray(kk - 16, kk + 8)];
        const t0 = win.find((w) => (w & 0xffe0ffff) >>> 0 === 0x24000010);
        expect(t0, 'addiu rX, $zero, 0x10').toBeDefined();
        const r = (t0! >>> 16) & 31;
        expect(win.filter((w) => w >>> 26 === 0x29 && ((w >>> 16) & 31) === r && [6, 8].includes(w & 0xffff)).length).toBe(2);
      }
      // A texture only this ROM's code draws: the call, the constant and the setup words read off the code.
      for (const q of protoOwn) {
        expect(callSites(c, p.getAddress)).toContain(q.at);
        expect(p.constants.some((k) => k.id === q.id && k.span?.[0] === 0 && k.span?.[1] === q.count - 1 && q.at - k.at < 0x40 && q.at > k.at)).toBe(true);
        // The frame range is read off the code: the constant's addiu rC, rC, id and an addu $a0, rF, rC before the
        // call, where rF = andi (x, count - 1) (ECTS: (gTotalTicks >> 2) & 7, so frames 0-7 are drawn).
        const kq = p.constants.find((k) => k.id === q.id && q.at > k.at && q.at - k.at < 0x40)!;
        const insn = (a: number) => c.words[(a - c.vram) >> 2];
        const kw = insn(kq.at);
        expect(kw >>> 26, `${v} ${q.id.toString(16)}: addiu at the constant`).toBe(0x09);
        const rc = (kw >>> 16) & 31;
        const win: number[] = [];
        for (let a = kq.at - 0x20; a < q.at; a += 4) win.push(insn(a));
        const addu = win.find((w) => w >>> 26 === 0 && (w & 0x3f) === 0x21 && ((w >>> 11) & 31) === 4 && [(w >>> 21) & 31, (w >>> 16) & 31].includes(rc));
        expect(addu, `${v} ${q.id.toString(16)}: addu $a0, rF, rC`).toBeDefined();
        const rf = ((addu! >>> 21) & 31) === rc ? (addu! >>> 16) & 31 : (addu! >>> 21) & 31;
        const andi = win.filter((w) => w >>> 26 === 0x0c && ((w >>> 16) & 31) === rf);
        expect(andi.length, `${v} ${q.id.toString(16)}: one andi into the frame register`).toBe(1);
        expect((andi[0] & 0xffff) + 1, `${v} ${q.id.toString(16)}: frame count from the andi mask`).toBe(q.count);
        const s = setup(c, q.at, q.at + 0x200);
        for (const w of [0xfd180000, 0xf3000000, 0x070ff000, 0xf5180800, 0xf2000000, 0x0003c03c]) expect(s.has(w), `${v} ${q.id.toString(16)}: ${w.toString(16)}`).toBe(true);
      }
      // ECTS has no hud_drawImagePanel draw, and draws neither D_800917EC nor the US menu tables: no reading cites them.
      expect(drawsImagePanel(v)).toBe(p.imagePanel);
      expect(HUD_US_MENU_LAYOUT(v)).toBe(p.menuImages === 'us');
      expect((HUD_SPRITES_NOT_DRAWN[v] ?? []).length === 0).toBe(p.hudSites.some((s) => s[1] === 'D_800917EC'));
      const ix = textureIndex(ex);
      for (const e of ix.entries.values())
        for (const x of e.evidence) {
          if (!p.imagePanel) expect(/bank 1D|hud_drawImagePanel/.test(x.src), `${v} ${e.index.toString(16)}: ${x.src}`).toBe(false);
          if (p.menuImages !== 'us') expect(/gMenuStopImages|gModeMenuPageImages|gModeMenuListImages|hud_drawStartupScene \(D_800917EC/.test(x.src), `${v} ${e.index.toString(16)}: ${x.src}`).toBe(false);
        }
    });

    it.skipIf(!hasRom('us'))('lines the callers up with the US functions it names', async () => {
      const us = await gameCode('us');
      const c = await gameCode(v);
      // The functions whose code the census takes from the US C: the same instructions in the prototype.
      const same = ['sprite_showFadeSprite', 'func_150B7484', 'func_150B7560', 'sprite_spawnGrowing', 'func_150B77A8', 'func_150B791C', 'sprite_updateFrameScroll', 'sprite_spawnConverging', 'effect_bindMaterialTextures', 'effect_bindFlagLightTextures', 'screen_drawOverlay'];
      if (v === 'debug') same.push('beam_showFadeSprite', 'sprite_drawImage', 'env_drawSkyFace', 'model_loadTextures', 'level_loadModels', 'hud_drawBubbles', 'effect_drawRingEffect', 'particle_bindSegmentTexture', 'texture_findTexVerts', 'model_loadForActor');
      for (const name of same) {
        const f = US_FUNCS.get(name)!;
        const m = matchFunction(us, f.vram, f.size, c)!;
        expect(m.equal, name).toBe(m.length);
      }
      // The 2D sprites are created at the same number of sites as on US (5 and 11).
      for (const name of ['sprite_newSprite2D', 'sprite_newSprite2DDefault']) expect(callSites(c, calleeOf(us, c, name)).length, name).toBe(callSites(us, US_FUNCS.get(name)!.vram).length);
      // Every US call site of texture_resolveDl has its counterpart, and the prototype has no more.
      expect(p.resolveDlSites.length).toBe(callSites(us, US_FUNCS.get('texture_resolveDl')!.vram).length);
    });

    it('reaches every texture a use by the game decides, and gives the others their status', async () => {
      const ex = await explorer(v);
      const ctx = ctxOf(ex);
      expect(protoDataRegions(ctx).map((r) => r.name)).toEqual(['game .data', 'fixed/init_data', 'fixed/debugger']);
      const reach = protoReachableIds(ctx)!;
      const ix = textureIndex(ex);
      const all = [...ix.entries.values()];
      // The check on the enumeration: a texture that a display list, a table or code decides must be loadable. It
      // uses the set with the icon records of the table only: the records past it (ICON_INDEX_MAX) reach so much
      // that they would hide a missed source.
      const used = all.filter((e) => !e.guess && !WEAK_KINDS.includes(e.decidedBy!));
      const icons = findHudIcons(ex.game.data!, (id) => ctx.sizes.has(id))!;
      const inTable = protoReachableIds(ctx, icons.count - 1)!;
      const outside = used.filter((e) => !inTable.has(e.index)).map((e) => e.index);
      // (ECTS 0x7F5, the bytes of the US hud_drawImagePanel constant AssetSym_07FB, has no code reading: CODE_TEXTURES_NOT_DRAWN.)
      expect(outside).toEqual([]);
      for (const id of inTable.keys()) expect(reach.has(id)).toBe(true);
      const never = (e: TexIndexEntry) => loadVerdict(e.load).status === 'never-loaded';
      expect(all.filter((e) => loadVerdict(e.load).contradiction)).toEqual([]);
      expect(all.filter((e) => never(e) !== !reach.has(e.index)).map((e) => e.index)).toEqual([]);
      const unexplained = all.filter((e) => e.guess || WEAK_KINDS.includes(e.decidedBy!));
      const tally = {
        textures: all.length,
        reachable: all.filter((e) => reach.has(e.index)).length,
        unexplained: unexplained.length,
        never: unexplained.filter(never).length,
        weakCounted: all.filter((e) => !e.guess && WEAK_KINDS.includes(e.decidedBy!) && !e.uncounted).length,
        weakNotCounted: all.filter((e) => e.uncounted).length,
        guessed: all.filter((e) => e.guess).length,
        guessedDead: all.filter((e) => e.guess && never(e)).length,
      };
      console.log(`census on ${v}: ${JSON.stringify(tally)}`);
      expect(tally).toEqual(EXPECTED[v]);
    });
  });
}

const EXPECTED: Record<ProtoId, Record<string, number>> = {
  // debug: 1039 and 647 with the one-byte TextureDesc reading of texinfo.ts (debug 0x4C9, the counterpart of US 0x4B8).
  // The menu table indices are not bounded (MENU_INDEX_RANGE): debug 2 and ECTS 5 never-loaded textures fewer.
  // ECTS: no code reading where its own code draws nothing (bank 1D, 0x7F5, D_800917EC; 0x848-0x84F read from its
  // own setup instead): 21 more textures guessed.
  debug: { textures: 7808, reachable: 7751, unexplained: 1039, never: 57, weakCounted: 14, weakNotCounted: 378, guessed: 647, guessedDead: 43 },
  ects: { textures: 8427, reachable: 8379, unexplained: 990, never: 48, weakCounted: 11, weakNotCounted: 316, guessed: 663, guessedDead: 37 },
};
