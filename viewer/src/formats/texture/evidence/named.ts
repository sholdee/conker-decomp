// Evidence module 'named': textures that game data names but that the generic sources of texinfo.ts miss
// (docs/formats/textures.md, "Named stragglers"). Each reading is the tile state of the display list the game
// draws the texture with, found by porting the code path that binds it:
//
//  1. Cutscene eye codes. seqevents.c (event type 9) sets Actor.eyeCode[index] = value + 10, and
//     actor_bindSwapTextures then puts texture-table entry eyeCode - 10 on segment 6 (eye 0) or 7 (eye 1). The
//     generic slot port (formats/model/runtime.ts) takes the eye entries of the model definition and the
//     expressions, not the cutscene data.
//  2. Cutscene part-set textures. seqevents.c (event type 0xD, actions 2 and 3) sets seg6Id / seg7Id of the
//     part set's attachment (attach_find(obj, set, 0): the last attachment part, attach_add puts each new one at
//     the head of gAttachments) to gCutsceneAttachTexIds[texture]; attach_draw binds it to segment 6 / 7 of that bank 9
//     model. runtimetex.ts leaves gCutsceneAttachTexIds out of the generic slot binds, because only the cutscene data picks
//     an entry; here each entry is taken only with the event that picks it.
//  3. The swarm model pair. swarm_loadModelPair(8) (modelslots.c) gives slot 9 the display list of slot 8, so
//     slot 9's second display list (a material-only list: loads, tile, G_ENDDL) is drawn by slot 8's list.
//
// Load statuses (no reading): the gCutsceneAttachTexIds entries that no cutscene event picks, and D_800917BC[7], which no
// code or data reads. Both stay guessed: a format needs evidence of its own.

import type { Explorer } from '../../../core/explorer.ts';
import { u32, u8 } from '../../../core/bytes.ts';
import type { DlImage, DlResult, DlTile, TextureRef } from '../../../n64/dl.ts';
import { FMT, SIZ, SIZ_BITS, paletteBytes, validFormat, type TlutType } from '../../../n64/texels.ts';
import { withoutTexels } from '../../../n64/texprovider.ts';
import { walkTextureState, type TileUse } from '../../../n64/texwalk.ts';
import { textureWord, type GameTables } from '../../../runtime/tables.ts';
import { parseSeqFile } from '../../cutscene/seqfile.ts';
import type { TexInfo } from '../texinfo.ts';
import { paddedRowBytes, type EvidenceCtx, type EvidenceModule, type LoadStatus, type Reading } from './types.ts';
import { isCensusVersion, reachableIdsOnce, unitWordWhy } from './census.ts';

/** US addresses of the texturetables.c words this module reads (read from each ROM with textureWord). */
export const gCutsceneAttachTexIds_US = 0x80090214;
export const gUvWobbleTexId_US = 0x800917b8;
export const D_800917BC_US = 0x800917bc;
/** gPartSets: 175 PartSet {const PartDef *parts; u8 count} (src/game/Collision/PartSets/partsets.c). */
export const PART_SET_COUNT = 175;
/** Swarm model slots: slot n is bank 9 model first + n (US first 0xAD; src: modelslots.c:swarm_loadModel). */
export const SWARM_SLOTS = 11;

// ---- small readers ------------------------------------------------------------------------------------

/** Bytes of one frame with `mips` levels (the same layout as texinfo.ts frameBytes for 'plain'). */
function plainBytes(i: TexInfo): number {
  let n = i.stride * i.h;
  for (let k = 1; k < i.mips; k++) n += paddedRowBytes(i.siz, Math.max(1, i.w >> k)) * Math.max(1, i.h >> k);
  return i.frames * n + paletteBytes(i.fmt, i.siz);
}

/** The reading with the number of mip levels that fills `size`, if any (texinfo.ts withMips, for 'plain'). */
function fitMips(i: TexInfo, size: number): TexInfo | undefined {
  for (let m = 1; m <= 11; m++) {
    const n = plainBytes({ ...i, mips: m });
    if (n === size) return { ...i, mips: m };
    if (n > size) break;
  }
  return undefined;
}

/** Decoded model value fields this module reads. */
interface ModelValue {
  mesh?: DlResult;
  textures?: { id: number; width: number; height: number }[];
}

function decodeModel(ex: Explorer, id: string, cache: Map<string, ModelValue | null>): ModelValue | null {
  const hit = cache.get(id);
  if (hit !== undefined) return hit;
  let v: ModelValue | null = null;
  const a = ex.asset(id);
  const f = a && ex.format(a.format);
  if (a && f) {
    try {
      // Only the display-list state is read: decode without texels (n64/texprovider.ts).
      const d = withoutTexels(() => f.decode(ex.unpacked(a), a, ex));
      if (!(d && typeof (d as Promise<unknown>).then === 'function')) v = ((d as { value: ModelValue }).value ?? null) as ModelValue | null;
    } catch {
      v = null;
    }
  }
  cache.set(id, v);
  return v;
}

/** The TLUT of a segment image is the bound texture's own palette at its end, in the same segment. */
function ownPalette(ref: TextureRef | undefined, seg: number, size: number): false | 256 | 16 {
  if (!ref || ref.kind !== 'slot' || ref.id !== seg) return false;
  return ref.offset === size - 0x200 ? 256 : ref.offset === size - 0x20 ? 16 : false;
}

/**
 * What a segment image of the display-list interpreter says about a texture of `size` bytes bound there (the
 * reading texinfo.ts imageReading makes), with the table's width and height when a texture table records them.
 * Only block loads with the texture's own palette (for CI) count. Returns a reading that fills the file, or none.
 */
function segmentReading(ctx: EvidenceCtx, img: DlImage, tile: DlTile, size: number, table?: { w: number; h: number }): { info: TexInfo; note?: string } | undefined {
  if (img.load !== 'block' || img.ref.kind !== 'slot' || img.ref.offset !== 0) return undefined;
  const pal = ownPalette(img.tlut?.ref, img.ref.id, size);
  let fmt = img.fmt;
  const siz = img.siz;
  // With the texture's own palette as TLUT, a 4/8-bit tile reads colour indices whatever its format says.
  if (siz <= SIZ.b8 && fmt !== FMT.CI && pal) fmt = FMT.CI;
  if (!validFormat(fmt, siz) || fmt === FMT.YUV) return undefined;
  if (fmt === FMT.CI && (!pal || (pal === 256) !== (siz === SIZ.b8))) return undefined;
  const w = img.width;
  let h = img.height;
  const sized = tile.lrs || tile.lrt || tile.uls || tile.ult;
  const tw = sized ? ((tile.lrs - tile.uls) >> 2) + 1 : 0;
  const th = sized ? ((tile.lrt - tile.ult) >> 2) + 1 : 0;
  if (th > 0 && th < h) h = th;
  let note = tw > 0 && tw < w ? `the tile samples ${tw} of the ${w} stored columns (G_SETTILESIZE)` : undefined;
  if (table) {
    // The table records the texture's own size (objectupdate.c:actor_setTextureScroll sizes tiles from it). A width
    // that does not fill whole 64-bit TMEM words is stored padded: 44 CI8 texels take a 48-byte row.
    if (w !== table.w && !(w > table.w && paddedRowBytes(siz, table.w) === paddedRowBytes(siz, w))) return undefined;
    if (w !== table.w) note = `the texture table says ${table.w} wide; the stored rows hold ${w} texels (64-bit TMEM rows)`;
    h = table.h;
  }
  if (w <= 0 || h <= 0) return undefined;
  const tlut: TlutType | undefined = fmt === FMT.CI ? (img.tlut?.mode === 3 ? 'ia16' : 'rgba16') : undefined;
  const fit = fitMips({ ...ctx.plain(fmt, siz, w, h, 1, tlut), interleaved: img.oddRowSwap }, size);
  return fit ? { info: fit, note } : undefined;
}

/** Each sampled image of segment `seg` (offset 0) in a decoded mesh, with its tile, once per distinct tile. */
function segmentImages(mesh: DlResult, seg: number): { img: DlImage; tile: DlTile }[] {
  const out: { img: DlImage; tile: DlTile }[] = [];
  const seen = new Set<string>();
  for (const m of mesh.materials) {
    if (!m.texture.on) continue;
    for (const tile of m.tiles) {
      if (tile.image < 0) continue;
      const img = mesh.images[tile.image];
      if (img.ref.kind !== 'slot' || img.ref.id !== seg || img.ref.offset !== 0) continue;
      const k = `${tile.image}/${tile.uls}/${tile.ult}/${tile.lrs}/${tile.lrt}`;
      if (seen.has(k)) continue;
      seen.add(k);
      out.push({ img, tile });
    }
  }
  return out;
}

// ---- 1 and 2: the cutscene events ---------------------------------------------------------------------

/** One cutscene event that binds a texture to a segment, with the bank 01 / 09 model that samples it. */
export interface CutsceneBind {
  cutscene: string;
  track: number;
  /** 'eye': event 9 (texture-table entry `index` of the actor's model); 'partset': event 0xD, actions 2 / 3. */
  kind: 'eye' | 'partset';
  seg: number;
  /** eye: the texture-table index; partset: the gCutsceneAttachTexIds index (u.partSet.texture). */
  index: number;
  /** partset: the part set (1-based, event value + 1). */
  set?: number;
  /** The model whose display lists sample the segment. */
  model: string;
  id?: number;
  table?: { w: number; h: number };
}

/** PartSet records of this ROM's .data: per set (1-based), its PartDef records {model, type}. */
export function readPartSets(ex: Explorer): { at: number; sets: { model: number; type: number }[][] } | undefined {
  return ex.memo('texture:named:partsets', (ex) => {
    const d = ex.game.data;
    const vram = ex.game.dataVram;
    if (!d || vram === undefined) return undefined;
    const ptrOk = (p: number) => p >= vram && p + 16 <= vram + d.length && (p - vram) % 4 === 0;
    // gPartSets: 175 entries {u32 parts, u8 count, 3 zero bytes}; every part a 16-byte PartDef whose type is 0, 1
    // or 2 (spawn.c:collision_createPartSet: 0 child object, else attach_add). Found by that shape.
    const read = (at: number) => {
      const sets: { model: number; type: number }[][] = [];
      for (let i = 0; i < PART_SET_COUNT; i++) {
        const o = at + i * 8;
        const p = u32(d, o);
        const n = u8(d, o + 4);
        if (!ptrOk(p) || n < 1 || n > 8 || u8(d, o + 5) | u8(d, o + 6) | u8(d, o + 7)) return undefined;
        const parts: { model: number; type: number }[] = [];
        for (let k = 0; k < n; k++) {
          const q = p - vram + k * 16;
          if (q + 16 > d.length || u8(d, q + 3) > 2) return undefined;
          parts.push({ model: u8(d, q), type: u8(d, q + 3) });
        }
        sets.push(parts);
      }
      return sets;
    };
    for (let at = 0; at + PART_SET_COUNT * 8 <= d.length; at += 4) {
      const sets = read(at);
      if (sets) return { at, sets };
    }
    return undefined;
  });
}

/** Every cutscene event of this ROM that binds a texture to a model segment (see the file comment). Kept per ROM. */
export function cutsceneBinds(ex: Explorer, tables: GameTables, models: Map<string, ModelValue | null> = new Map()): CutsceneBind[] {
  return ex.memo('texture:named:cutsceneBinds', (ex) => findCutsceneBinds(ex, tables, models));
}

function findCutsceneBinds(ex: Explorer, tables: GameTables, models: Map<string, ModelValue | null>): CutsceneBind[] {
  const out: CutsceneBind[] = [];
  const cut = ex.format('cutscene');
  const partSets = readPartSets(ex);
  for (const a of ex.assets.values()) {
    if (a.format !== 'cutscene' || !cut) continue;
    let file;
    try {
      file = parseSeqFile(ex.unpacked(a)).file;
    } catch {
      continue;
    }
    // Only lists below numTracks are read (gSeqTrackCounts bounds the loops of sequence.c).
    const tracks: number[] = [];
    for (let t = 0; t < file.numTracks; t++) if (file.events[t]?.some((e) => e.type === 9 || (e.type === 13 && e.a4 >= 2))) tracks.push(t);
    if (!tracks.length) continue;
    // The actor of each object track (formats/cutscene/stage.ts: SeqTrackInfo.targetId -> spawn record type).
    let actorModel: Map<number, string> | undefined;
    const modelOf = (t: number) => {
      if (!actorModel) {
        actorModel = new Map();
        try {
          const v = (cut.decode(ex.unpacked(a), a, ex) as { value?: { stage?: { actors?: { tracks: number[]; model?: string }[] } } }).value;
          for (const act of v?.stage?.actors ?? []) for (const tr of act.tracks) if (act.model) actorModel.set(tr, act.model);
        } catch {
          // a cutscene whose stage does not build names no actor
        }
      }
      return actorModel.get(t);
    };
    for (const t of tracks) {
      for (const e of file.events[t] ?? []) {
        if (e.type === 9) {
          // src: src/game/Cutscene/SeqEvents/seqevents.c - obj->eyeCode[event->u.eye.index] = event->value + 10;
          // objectupdate.c:actor_bindSwapTextures - eyeCode >= 10: texIndex = eyeCode - 10, on segment 6 + eye.
          // Actor.eyeCode has two entries (include/structs.h, 0x6C); an index of 2 (one US event, t/6/19/2) writes
          // blinkTimer (0x6E), which binds no texture.
          if (e.a4 !== 0 && e.a4 !== 1) continue;
          const model = modelOf(t);
          if (!model) continue;
          const eye = e.a4;
          const tex = decodeModel(ex, model, models)?.textures?.[e.value];
          out.push({ cutscene: a.id, track: t, kind: 'eye', seg: 6 + eye, index: e.value, model, id: tex?.id, table: tex && tex.width && tex.height ? { w: tex.width, h: tex.height } : undefined });
        } else if (e.type === 13 && (e.a4 === 2 || e.a4 === 3)) {
          // src: seqevents.c - att = attach_find(obj, event->value + 1, 0); action 2: att->seg6Id = gCutsceneAttachTexIds[texture],
          // action 3: att->seg7Id (the index is not bounded: 5 and 6 read gAttachCashLowTexId and gAttachCashHighTexId).
          const set = e.value + 1;
          const parts = partSets?.sets[set - 1];
          // attach_find returns the newest attachment of the set: collision_createPartSet adds the parts in order
          // and attach_add puts each at the head of gAttachments.
          const att = parts?.filter((p) => p.type !== 0).at(-1);
          if (!att) continue;
          const model = `t/9/${att.model}`;
          const retail = ex.retailAsset([0x09, att.model]);
          out.push({ cutscene: a.id, track: t, kind: 'partset', seg: e.a4 === 2 ? 6 : 7, index: e.a5, set, model: retail?.id ?? model, id: textureWord(tables, gCutsceneAttachTexIds_US + e.a5 * 4) });
        }
      }
    }
  }
  return out;
}

function cutsceneReadings(ctx: EvidenceCtx): Reading[] {
  const out: Reading[] = [];
  const models = new Map<string, ModelValue | null>();
  const done = new Set<string>();
  for (const b of cutsceneBinds(ctx.ex, ctx.tables, models)) {
    if (b.id === undefined) continue;
    const size = ctx.sizes.get(b.id);
    if (size === undefined) continue;
    const key = `${b.kind}/${b.model}/${b.seg}/${b.id}`;
    if (done.has(key)) continue;
    done.add(key);
    const mesh = decodeModel(ctx.ex, b.model, models)?.mesh;
    if (!mesh) continue;
    for (const { img, tile } of segmentImages(mesh, b.seg)) {
      const r = segmentReading(ctx, img, tile, size, b.kind === 'eye' ? b.table : undefined);
      if (!r) continue;
      const why =
        b.kind === 'eye'
          ? `${b.cutscene} track ${b.track}: eye ${b.seg - 6} = texture table ${b.index} (seqevents.c event 9, Actor.eyeCode = value + 10; actor_bindSwapTextures)`
          : `${b.cutscene} track ${b.track}: part set ${b.set} seg${b.seg}Id = gCutsceneAttachTexIds[${b.index}] (seqevents.c event 0xD, action ${b.seg === 6 ? 2 : 3}; attach_draw)`;
      out.push({ id: b.id, kind: 'dl-runtime', src: `${b.model} segment ${b.seg} (cutscene ${why})`, info: r.info, note: r.note });
    }
  }
  return out;
}

// ---- 3: the swarm model pair --------------------------------------------------------------------------

/** First bank 9 model of the swarm slots in this ROM: the first of SWARM_SLOTS consecutive swarm models. */
export function swarmFirst(ex: Explorer): number | undefined {
  const ids: number[] = [];
  for (const a of ex.assets.values()) if (a.format === 'swarmmodel' && a.path?.length === 2) ids.push(a.path[1]);
  ids.sort((x, y) => x - y);
  for (let i = 0; i + SWARM_SLOTS <= ids.length; i++) if (ids[i + SWARM_SLOTS - 1] - ids[i] === SWARM_SLOTS - 1) return ids[i];
  return undefined;
}

/** A section of a swarm ModelResource header (modelslots.c: secondDisplayList at 0x10, displayList at 0x18). */
const section = (b: Uint8Array, o: number) => ({ offset: u32(b, o), size: u32(b, o + 4) & 0x0fffffff });

/** The tile state of a segment-0 load that a draw samples (texinfo.ts dlEvidence, for this module's lists). */
function segment0Reading(ctx: EvidenceCtx, u: TileUse): { id: number; info: TexInfo } | undefined {
  const addr = u.load.image.addr;
  // src: textureload.c:texture_resolveDl - segment 0: the low 22 bits are the texture index.
  if ((addr & 0x0f000000) !== 0 || addr >>> 22 !== 0 || u.load.kind !== 'block') return undefined;
  const id = addr & 0x3fffff;
  const size = ctx.sizes.get(id);
  if (size === undefined) return undefined;
  const t = u.tile;
  if (!validFormat(t.fmt, t.siz) || t.fmt === FMT.CI || t.fmt === FMT.YUV || t.siz <= SIZ.b8) return undefined; // a direct-colour tile: no TLUT
  const w = t.siz === SIZ.b32 ? t.line * 4 : (t.line * 64) / SIZ_BITS[t.siz];
  const stride = paddedRowBytes(t.siz, w);
  let h = Math.floor((u.load.texels * SIZ_BITS[u.load.image.siz]) / 8 / stride);
  if (t.h > 0 && t.h < h) h = t.h;
  const info = { ...ctx.plain(t.fmt, t.siz, w, h), stride, interleaved: u.load.dxt === 0 };
  const fit = fitMips(info, size);
  return fit ? { id, info: fit } : undefined;
}

function swarmReadings(ctx: EvidenceCtx): Reading[] {
  const first = swarmFirst(ctx.ex);
  if (first === undefined) return [];
  const out: Reading[] = [];
  // src: src/game/Swarm/ModelSlots/modelslots.c:swarm_loadModelPair(8) (swarm_spawnEffect type 6): slot 9's
  // displayList = slot 8's; swarm_callModelSecondDl calls slot 9's second display list, then swarmactor.c draws
  // the slot's displayList. So slot 9's material list is drawn by slot 8's triangles.
  for (const [slot, drawSlot] of [[9, 8]] as const) {
    const mat = ctx.ex.retailAsset([0x09, first + slot]);
    const geo = ctx.ex.retailAsset([0x09, first + drawSlot]);
    if (!mat || !geo) continue;
    const mb = ctx.ex.unpacked(mat);
    const gb = ctx.ex.unpacked(geo);
    const m = section(mb, 0x10);
    const g = section(gb, 0x18);
    if (!m.size || !g.size || m.offset + m.size > mb.length || g.offset + g.size > gb.length) continue;
    const buf = new Uint8Array(m.size + g.size);
    buf.set(mb.subarray(m.offset, m.offset + m.size), 0);
    buf.set(gb.subarray(g.offset, g.offset + g.size), m.size);
    walkTextureState(buf, (u) => {
      const r = segment0Reading(ctx, u);
      if (!r) return;
      out.push({
        id: r.id,
        kind: 'dl',
        src: `${mat.id} @0x${(m.offset + u.load.at).toString(16).toUpperCase()} (swarm slot ${slot}'s second display list, drawn by slot ${drawSlot}'s displayList ${geo.id}: modelslots.c:swarm_loadModelPair)`,
        info: r.info,
        note: `the list loads and sets the tile and ends (G_ENDDL) without a draw; slot ${drawSlot}'s display list draws with it`,
      });
    });
  }
  return out;
}

// ---- load statuses ------------------------------------------------------------------------------------

/** .data words of this ROM that point into [vram, vram + bytes). */
function pointersInto(ex: Explorer, vram: number, bytes: number): number {
  const d = ex.game.data;
  if (!d) return 0;
  let n = 0;
  for (let o = 0; o + 4 <= d.length; o += 4) {
    const w = u32(d, o);
    if (w >= vram && w < vram + bytes) n++;
  }
  return n;
}

/**
 * The gCutsceneAttachTexIds indices that any part-set event of any cutscene file picks (event 0xD, actions 2 and 3:
 * u.partSet.texture). Every event list of every file counts, also the lists past numTracks and the events whose
 * part set this module cannot resolve: for a never-loaded proof the set must not be too small.
 */
export function partSetPicks(ex: Explorer): Set<number> {
  const out = new Set<number>();
  for (const a of ex.assets.values()) {
    if (a.format !== 'cutscene') continue;
    let events;
    try {
      events = parseSeqFile(ex.unpacked(a)).file.events;
    } catch {
      continue;
    }
    // src: seqevents.c - event->type 0xD, u.partSet {s8 action @4; s8 texture @5} (include/structs.h SeqEvent)
    for (const list of events) for (const e of list ?? []) if (e.type === 13 && (e.a4 === 2 || e.a4 === 3)) out.add(e.a5);
  }
  return out;
}

function statuses(ctx: EvidenceCtx): LoadStatus[] {
  const out: LoadStatus[] = [];
  // The proofs below are about the US code (the decomp): which functions read gCutsceneAttachTexIds and D_800917BC. EU has the
  // same readers (the US functions relinked: test/texture-evidence-census-eu.test.ts). The prototypes have no
  // decomp to check that against, so they get no status.
  const v = ctx.ex.version.id;
  if (!isCensusVersion(v)) return out;
  const eu = v === 'eu' ? ' (EU: the same code, relinked; test/texture-evidence-census-eu.test.ts)' : '';
  const words = ctx.tables.textureWords;
  if (!words) return out;
  const uses = (id: number) => words.reduce((n, w) => n + (w === id ? 1 : 0), 0);
  // The proofs below exclude only the readers of one texturetables.c word. Every other source of an id (display
  // lists, code constants, HUD sprites, sky faces, model texture tables: census.ts reachableIds) must give none.
  const reach = reachableIdsOnce(ctx);
  const onlyFrom = (id: number, vram: number) => {
    const why = reach.get(id);
    return why?.size === 1 && why.has(unitWordWhy(vram));
  };
  // gCutsceneAttachTexIds: only seqevents.c reads it (event 0xD actions 2 / 3, index u.partSet.texture).
  const picked = partSetPicks(ctx.ex);
  for (let k = 0; k < 5; k++) {
    const id = textureWord(ctx.tables, gCutsceneAttachTexIds_US + k * 4);
    if (id === undefined || picked.has(k) || uses(id) !== 1 || !onlyFrom(id, gCutsceneAttachTexIds_US + k * 4)) continue;
    out.push({
      id,
      status: 'never-loaded',
      proof:
        `gCutsceneAttachTexIds[${k}] is the only texturetables.c word that names it, and no other source of ids gives it (census.ts); only seqevents.c reads gCutsceneAttachTexIds (event 0xD actions 2 and 3, ` +
        `att->seg6Id / seg7Id = gCutsceneAttachTexIds[u.partSet.texture])${eu}, and no event of the ${new Set([...picked]).size ? 'cutscene files picks it (they pick ' + [...picked].sort((a, b) => a - b).join(', ') + ')' : 'cutscene files picks any'}`,
    });
  }
  // D_800917BC[7]: static in texturetables.c (a data-only unit), after gUvWobbleTexId = the dino arena's UV wobble texture.
  const vram = ctx.dataVram !== undefined && ctx.tables.textureTablesAt >= 0 ? ctx.dataVram + ctx.tables.textureTablesAt + (D_800917BC_US - 0x80090150) : undefined;
  const ptrs = vram === undefined ? undefined : pointersInto(ctx.ex, vram, 7 * 4);
  if (ptrs === 0)
    for (let k = 0; k < 7; k++) {
      const id = textureWord(ctx.tables, D_800917BC_US + k * 4);
      if (id === undefined || uses(id) !== 1 || !onlyFrom(id, D_800917BC_US + k * 4)) continue;
      out.push({
        id,
        status: 'never-loaded',
        proof:
          `D_800917BC[${k}] is the only texturetables.c word that names it, and no other source of ids gives it (census.ts); D_800917BC is static in that data-only unit, no .data word points ` +
          `into it, and the code reads only gUvWobbleTexId before it, by value (uvwobble.c:texture_addUvWobble, levelsetupdinoarena.c)${eu}`,
      });
    }
  return out;
}

export const named: EvidenceModule = {
  key: 'named',
  readings: (ctx) => [...cutsceneReadings(ctx), ...swarmReadings(ctx)],
  status: statuses,
};
