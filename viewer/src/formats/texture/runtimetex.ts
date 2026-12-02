// 'dl-runtime' evidence for the texture-info index: textures that game code binds to a display-list
// segment (1-15) instead of naming them with a segment-0 G_SETTIMG. The model decoders run each model's
// display lists with the interpreter (n64/dl.ts), which records the tile state (format, texel size, row
// length, rows loaded, TLUT) of every image it samples from a segment; the run-time ports (src/runtime/,
// formats/model/runtime.ts) say which pool textures the game binds to that segment for that model. Each
// such texture gets the tile state of each segment image as a reading. docs/formats/textures.md.
//
// Which bindings count (a binding must belong to this model, not to whatever an earlier draw left):
//   - characters: segments 6, 7 (eyes) and 10, 11 (swap textures), every texture-table entry the eye codes
//     and the expressions select. src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures
//   - attachments: segment 6 from the attachment's hook (src: src/game/Attach/Attachment/attachment.c:attach_draw,
//     gAttachHooks), and for the models a Tediz holds, attach_hookHeldProp's D_800902D0 / D_800902D4. The
//     cutscene table gCutsceneAttachTexIds (seqevents.c) is left out: the cutscene data, not the model, picks it.
//   - levels: the per-level binds of view_buildWorldDisplayList (src/game/View/Projection/projection.c),
//     the texture animations of prop_animateTexture per object model (src/game/Prop/TextureAnim/textureanim.c:
//     gTexAnims, looked up for each object model that samples segment 4 or 5), and the tumbling prop
//     (src/game/Effects/ZonePairEmitter/zonepairemitter.c:effect_updateTumblingProp).
// Slots whose source is 'none' (the segment keeps an earlier draw's texture) give no evidence.

import type { Explorer } from '../../core/explorer.ts';
import type { DlImage, DlResult, DlTile, TextureRef } from '../../n64/dl.ts';
import type { ModelRuntime, RuntimeSlotInfo } from '../../runtime/model.ts';
import { findTexAnim } from '../../runtime/objects.ts';
import { isAnyEyeCodeChoice } from '../../runtime/face.ts';
import { TEXTURE_TABLES_US, textureWord, type GameTables } from '../../runtime/tables.ts';
import type { VersionId } from '../../core/versions.ts';
import { codeTextureId } from './codetex.ts';
import { US_SYMBOLS } from '../../gen/symbols.us.ts';
import { withoutTexels } from '../../n64/texprovider.ts';

/** The model formats whose decoded value carries a display-list run and its run-time slots. */
export const RUNTIME_MODEL_FORMATS = ['model', 'modelasset', 'levelmodels', 'attachmodel'];

/** One segment image of one model, with a texture the game binds there. */
export interface RuntimeTextureUse {
  id: number;
  image: DlImage;
  tile: DlTile;
  /** The texture's own palette is the TLUT (256 or 16 entries), else false. */
  ownPalette: false | 256 | 16;
  /**
   * Characters: the width and height the model's texture table (ObjTexture) records for the texture. A
   * reading of another size belongs to another texture the segment holds at other times.
   */
  tableSize?: { w: number; h: number };
  /** A texture-table entry no ported code picks for this segment ('dl-table' evidence). */
  weak?: boolean;
  src: string;
}

/** A slot choice from the cutscene attachment table gCutsceneAttachTexIds (left out, see the file comment). */
export const isCutsceneChoice = (from: string): boolean => from.startsWith('gCutsceneAttachTexIds');

/** The choices of a slot that this model's own state binds (see the file comment). */
function slotTextures(s: RuntimeSlotInfo): { id: number; from: string }[] {
  if (s.source === 'none') return [];
  const out: { id: number; from: string }[] = [];
  // src: src/game/Cutscene/SeqEvents/seqevents.c - the cutscene data, not the model, picks gCutsceneAttachTexIds[n] for an
  // attachment's seg6Id / seg7Id. That holds for the slot's own pick too: an attachment with no hook id shows
  // the first cutscene choice as its stand-in (formats/model/runtime.ts:attachmentRuntime).
  const push = (id: number | undefined, from: string) => {
    // An eye entry that only a cutscene's eye event reaches is the cutscene's pick, as gCutsceneAttachTexIds is: it
    // stays a weak texture-table use here (below), and texture/evidence/named.ts cites the cutscene event.
    if (id === undefined || isCutsceneChoice(from) || isAnyEyeCodeChoice(from) || out.some((o) => o.id === id)) return;
    out.push({ id, from });
  };
  push(s.texture, s.choices.find((c) => c.texture === s.texture)?.from ?? 'default');
  for (const c of s.choices) push(c.texture, c.from);
  return out;
}

/** The TLUT of a segment image is the bound texture's own palette (same segment at its end, or the linked segment). */
function paletteOf(ref: TextureRef | undefined, seg: number, id: number, size: number, bySeg: Map<number, RuntimeSlotInfo>): false | 256 | 16 {
  if (!ref) return false;
  if (ref.kind === 'pool') return ref.id === id && ref.palette ? ref.palette : false;
  if (ref.kind !== 'slot') return false;
  if (ref.id === seg) return ref.offset === size - 0x200 ? 256 : ref.offset === size - 0x20 ? 16 : false;
  const other = bySeg.get(ref.id);
  // src: textureload.c:texture_emitBindings - a binding with a palette puts the texture's last 0x20 (or 0x200)
  // bytes on the next segment; the run-time slot says so with `linked` and `palette`.
  if (other?.linked === seg && other.palette && ref.offset === 0) return other.palette;
  return false;
}

/** Per level model (display list part) of a level file: segment -> the textures its behaviour binds there. */
type PartBinds = Map<number, Map<number, { ids: { id: number; from: string }[]; palette?: { seg: number; entries: 16 | 256 } }>>;

/**
 * The object models of level `level` whose behaviour binds textures to segments 4 and 5:
 *  - prop_animateTexture (src/game/Prop/TextureAnim/textureanim.c): the gTexAnims row of the level and model,
 *    a frame on segment 4 and its 16-colour palette (the texture's last 0x20 bytes) on segment 5;
 *  - prop_rampTextureScroll (src/game/Prop/Pendulum/pendulum.c, behaviour 37 of gObjectBehaviors,
 *    src/game/Level/ObjectTables/objecttables.c): texture 0x2C1 (scroll modes 0, 2) or 0x1C0 (modes 1, 3) on
 *    segment 4 and, when the display list has a second G_SETTIMG, its last 0x200 bytes on segment 5. The
 *    object's model comes from the level's spawn lists (banks 0x0B and 0x0C/2, formats/leveldata).
 */
function levelPartBinds(ex: Explorer, level: number, parts: Iterable<number>, rt: ModelRuntime, pendulums: Map<number, Set<number>>): PartBinds {
  const out: PartBinds = new Map();
  for (const p of parts) {
    if (p < 4) continue;
    const row = findTexAnim(level, p);
    if (row) {
      const ids: { id: number; from: string }[] = [];
      for (let k = 0; k < row.frameCount; k++) {
        const id = textureWord(rt.tables, row.frames + k * 4);
        if (id !== undefined && !ids.some((t) => t.id === id)) ids.push({ id, from: `gTexAnims ${row.framesName}[${k}] (level model ${p})` });
      }
      out.set(p, new Map([[4, { ids, palette: { seg: 5, entries: 16 } }]]));
    } else if (pendulums.get(level)?.has(p)) {
      const ids = (
        [
          [0x2c1, 'D_2C1 (modes 0, 2)'],
          [0x1c0, 'D_1C0 (modes 1, 3)'],
        ] as const
      )
        .map(([us, name]) => ({ id: codeTextureId(ex.version.id, us), from: `pendulum.c:prop_rampTextureScroll ${name} (level model ${p})` }))
        .filter((t): t is { id: number; from: string } => t.id !== undefined);
      out.set(p, new Map([[4, { ids, palette: { seg: 5, entries: 256 } }]]));
    }
  }
  return out;
}

/** Level models that run behaviour 37 (prop_rampTextureScroll), by level, from the decoded spawn lists. */
function pendulumModels(ex: Explorer): Map<number, Set<number>> {
  const out = new Map<number, Set<number>>();
  const f = ex.format('objectspawns');
  if (!f) return out;
  for (const a of ex.assets.values()) {
    if (a.format !== 'objectspawns') continue;
    try {
      const d = f.decode(ex.unpacked(a), a, ex) as { value?: { level?: number; items?: { behaviorIndex?: number; modelSource?: string; modelId?: number }[] } };
      const v = d?.value;
      if (v?.level === undefined || !Array.isArray(v.items)) continue;
      for (const o of v.items) {
        // src: include/conker/level.h:ObjectSpawn - displayList 1 or 2: modelId is a level model of the level file
        if (o.behaviorIndex === 37 && o.modelSource === 'level' && o.modelId !== undefined) (out.get(v.level) ?? out.set(v.level, new Set()).get(v.level)!).add(o.modelId);
      }
    } catch {
      // a spawn list that does not decode names no model
    }
  }
  return out;
}

/**
 * Every segment-bound image of the decoded models, once per texture the game binds to it. `sizes` holds the
 * unpacked size of each pool texture. Models that do not decode are skipped.
 */
export function runtimeTextureUses(ex: Explorer, sizes: Map<number, number>, issues: string[]): RuntimeTextureUse[] {
  const out: RuntimeTextureUse[] = [];
  let failed = 0;
  let pendulums: Map<number, Set<number>> | undefined;
  for (const a of ex.assets.values()) {
    if (!RUNTIME_MODEL_FORMATS.includes(a.format) || !a.path) continue;
    const f = ex.format(a.format);
    if (!f) continue;
    let value: { mesh?: DlResult; runtime?: ModelRuntime; textures?: { id: number; width: number; height: number }[] } | undefined;
    try {
      // Only the display-list state and the slots are read: decode without texels (n64/texprovider.ts).
      const d = withoutTexels(() => f.decode(ex.unpacked(a), a, ex));
      if (d && typeof (d as Promise<unknown>).then === 'function') continue;
      value = (d as { value: typeof value }).value;
    } catch {
      failed++;
      continue;
    }
    const mesh = value?.mesh;
    const rt = value?.runtime;
    if (!mesh || !rt) continue;
    const bySeg = new Map(rt.slots.map((s) => [s.segment, s]));
    // Parts (display list labels) that draw each material.
    const parts = new Map<number, Set<number>>();
    for (const g of mesh.groups) (parts.get(g.material) ?? parts.set(g.material, new Set()).get(g.material)!).add(g.part);
    const level = rt.level?.levelId;
    const partBinds = level !== undefined ? levelPartBinds(ex, level, new Set(mesh.groups.map((g) => g.part)), rt, (pendulums ??= pendulumModels(ex))) : new Map();
    // src: include/structs.h:ObjTexture {addr, id, width, height}; objectupdate.c:actor_setTextureScroll sizes
    // the eye tiles from width and height, so they are the texture's own size.
    const tableSize = new Map<number, { w: number; h: number }>();
    for (const t of value?.textures ?? []) if (t.width && t.height && !tableSize.has(t.id)) tableSize.set(t.id, { w: t.width, h: t.height });
    const seen = new Set<string>();
    // Textures the display lists also load themselves (segment 0): those uses decide them.
    const direct = new Set(mesh.images.filter((i) => i.ref.kind === 'pool').map((i) => i.ref.id));
    mesh.materials.forEach((m, mi) => {
      if (!m.texture.on) return;
      for (const tile of m.tiles) {
        if (tile.image < 0) continue;
        const img = mesh.images[tile.image];
        // offset != 0: a mip level or sub-image of the bound texture, read with its base level.
        if (img.ref.kind !== 'slot' || img.ref.offset !== 0) continue;
        const seg = img.ref.id;
        const slot = bySeg.get(seg);
        // The level models this material belongs to may bind the segment themselves (their behaviour).
        const own = [...(parts.get(mi) ?? [])].map((p) => partBinds.get(p)?.get(seg)).filter((b) => b !== undefined);
        let textures: { id: number; from: string; weak?: boolean }[];
        let palBind: { seg: number; entries: 16 | 256 } | undefined;
        if (own.length) {
          textures = own.flatMap((b) => b.ids);
          palBind = own[0].palette;
        } else {
          if (!slot || slot.palette) continue;
          // A per-file texture animation slot stands for the first animated object only; other parts that
          // sample the segment get nothing from it.
          if (level !== undefined && (seg === 4 || seg === 5) && slot.note.includes('prop_animateTexture')) continue;
          textures = slotTextures(slot);
          // src: objectupdate.c:actor_bindSwapTextures is the only code that binds a model's texture table
          // (gModelTextures[character_type], every entry loaded by modelload.c:model_load): entries go to
          // segments 6, 7 (eyes) and 10, 11 (Actor.swapTexture, which other code sets as well). So an entry the
          // face code does not pick is still drawn through one of these segments, at its recorded size.
          if (a.format === 'model' && [6, 7, 10, 11].includes(seg))
            (value?.textures ?? []).forEach((t, k) => {
              if (!textures.some((x) => x.id === t.id) && !direct.has(t.id)) textures.push({ id: t.id, from: `texture table ${k}, bound only to segments 6, 7, 10, 11`, weak: true });
            });
        }
        for (const t of textures) {
          const size = sizes.get(t.id);
          if (size === undefined) continue;
          const key = `${tile.image}/${t.id}/${tile.lrs}/${tile.lrt}`;
          if (seen.has(key)) continue;
          seen.add(key);
          const r = img.tlut?.ref;
          const pal = palBind && r?.kind === 'slot' && r.id === palBind.seg && r.offset === 0 ? palBind.entries : paletteOf(r, seg, t.id, size, bySeg);
          out.push({ id: t.id, image: img, tile, ownPalette: pal, tableSize: tableSize.get(t.id), weak: t.weak, src: `${a.id} segment ${seg} (${t.from})` });
        }
      }
    });
  }
  if (failed) issues.push(`dl-runtime: ${failed} model(s) did not decode`);
  return out;
}

/** A model whose segments game code binds itself, outside the run-time ports. */
export interface CodeBind {
  bank: number;
  /** US model number (codeBindModel gives this version's). */
  index: number;
  segs: number[];
  /** US texture ids (link-time constants such as AssetSym_11AD), mapped by codeTextureId. */
  ids?: number[];
  /** US addresses of texturetables.c id words, read from this ROM (runtime/tables.ts:textureWord). */
  words?: number[];
  /** gEffectTextures indices: the first id of each entry's frame list (particle_bindSegmentTexture reads *entry->addr). */
  effects?: number[];
  src: string;
}

/** US address of gEffectTextures[207] (TextureDesc, 12 bytes each) in texturetables.c (conker.us.map). */
const EFFECT_TEXTURES_US = US_SYMBOLS.gEffectTextures;

/**
 * Bank 9 models whose segments the HUD and text code bind. The texture ids go through codeTextureId or are read
 * from this ROM's texturetables.c words.
 */
export const CODE_BINDS: CodeBind[] = [
  // src: src/game/Hud/PlayerOverlay/playeroverlay.c:hud_drawClock - gHudClockDl = attach_loadModelDl(0xBA);
  // segments 4..1 get texture_getAddress(AssetSym_11AD + digit) for the seconds and minutes
  { bank: 9, index: 0xba, segs: [1, 2, 3, 4], ids: Array.from({ length: 10 }, (_, k) => 0x11ad + k), src: 'playeroverlay.c:hud_drawClock (&D_11AD + digit)' },
  // src: src/game/Hud/HudOverlay/hudoverlay.c:hud_drawSinglePlayerHud, hud_drawModel - gHudCashModel =
  // hud_loadModel(0xA4, ...); segments 6 and 7 get AssetSym_0507 (blink timer below 7) or AssetSym_0508
  { bank: 9, index: 0xa4, segs: [6, 7], ids: [0x507, 0x508], src: 'hudoverlay.c:hud_drawModel (gHudCashModel, &D_507 / &D_508)' },
  // src: src/game/Hud/PlayerOverlay/playeroverlay.c:hud_updateWaterSurface (gHudWaterStage.dl from attach_loadModel(0xB9);
  // tex[0], tex[1] = gHudWaterTexIdLow, gHudWaterTexIdMid or gHudWaterTexIdHigh by intensity; tex[2], tex[3] = gHudWaterSecondTexIdLow or gHudWaterSecondTexIdHigh) and
  // hud_drawWaterSurface (gSPSegment 6, 7, 10, 11 = tex[0..3])
  { bank: 9, index: 0xb9, segs: [6, 7], words: [0x80090258, 0x80090264, 0x80090260], src: 'playeroverlay.c:hud_drawWaterSurface (tex[0], tex[1]: gHudWaterTexIdLow / gHudWaterTexIdMid / gHudWaterTexIdHigh)' },
  { bank: 9, index: 0xb9, segs: [10, 11], words: [0x8009026c, 0x80090270], src: 'playeroverlay.c:hud_drawWaterSurface (tex[2], tex[3]: gHudWaterSecondTexIdLow / gHudWaterSecondTexIdHigh)' },
  // src: src/game/Text/AmountText/amounttext.c:text_spawnAmount (params.model = 0xA5, anim_createInstance ->
  // attach_loadModel) and text_preDrawCashModel - particle_bindSegmentTexture(gEffectTextures[0xC3]) on segments 6 and 7
  { bank: 9, index: 0xa5, segs: [6, 7], effects: [0xc3], src: 'amounttext.c:text_preDrawCashModel (particle_bindSegmentTexture(0xC3, 6 / 7))' },
];

/**
 * This version's number for US bank 9 model `us`. EU numbers bank 9 as US does; the debug prototype has these
 * models one lower. Found by comparing the files (same size, a few texture id bytes apart; test/texgap.test.ts
 * checks it). The ECTS build is left out: its code is not this code.
 */
const CODE_BIND_MODELS: Partial<Record<VersionId, Record<number, number>>> = {
  debug: { 0xa4: 0xa3, 0xa5: 0xa4, 0xb9: 0xb8, 0xba: 0xb9 },
};
export const codeBindModel = (v: VersionId, us: number): number | undefined => (v === 'us' || v === 'eu' ? us : CODE_BIND_MODELS[v]?.[us]);

/** This version's texture ids for a code bind. `dataVram` is the VRAM of `.data` (to read the frame-list pointers). */
export function codeBindIds(b: CodeBind, v: VersionId, tables: GameTables, dataVram: number | undefined): number[] {
  const out: number[] = [];
  for (const us of b.ids ?? []) {
    const id = codeTextureId(v, us);
    if (id !== undefined) out.push(id);
  }
  for (const w of b.words ?? []) {
    const id = textureWord(tables, w);
    if (id !== undefined) out.push(id);
  }
  const words = tables.textureWords;
  if (words && dataVram !== undefined && tables.textureTablesAt >= 0) {
    const unitVram = dataVram + tables.textureTablesAt;
    for (const e of b.effects ?? []) {
      // src: modelparticle.c:particle_bindSegmentTexture - data = *(s32 *)gEffectTextures[index].addr
      const ptr = words[(EFFECT_TEXTURES_US + e * 12 - TEXTURE_TABLES_US) / 4];
      const id = ptr === undefined ? undefined : textureWord(tables, ptr - unitVram + TEXTURE_TABLES_US);
      if (id !== undefined) out.push(id);
    }
  }
  return [...new Set(out)];
}
