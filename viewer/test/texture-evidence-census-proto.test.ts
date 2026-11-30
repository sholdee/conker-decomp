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
import { ICON_INDEX_MAX, PROTO_CENSUS, protoDataRegions, protoReachableIds, type ProtoId } from '../src/formats/texture/evidence/protocensus.ts';
import type { EvidenceCtx } from '../src/formats/texture/evidence/types.ts';
import { findHudIcons } from '../src/formats/texture/hudtex.ts';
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
      // ECTS 0x7F5: its 'code' reading is the US hud_drawImagePanel constant (&D_7FB), carried over by its bytes
      // (CODE_TEXTURE_IDS). The ECTS code has no such constant and no hud_drawImagePanel draw.
      expect(outside).toEqual(v === 'ects' ? [0x7f5] : []);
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
  // debug: 1039 and 647 with the one-byte TextureDesc reading of texinfo.ts (debug 0x4C9, the counterpart of US 0x4B8)
  debug: { textures: 7808, reachable: 7749, unexplained: 1039, never: 59, weakCounted: 14, weakNotCounted: 378, guessed: 647, guessedDead: 45 },
  ects: { textures: 8427, reachable: 8374, unexplained: 969, never: 53, weakCounted: 11, weakNotCounted: 316, guessed: 642, guessedDead: 42 },
};
