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
//     cutscene table D_80090214 (seqevents.c) is left out: the cutscene data, not the model, picks it.
//   - levels: the per-level binds of view_buildWorldDisplayList (src/game/View/Projection/projection.c),
//     the texture animations of prop_animateTexture per object model (src/game/Prop/TextureAnim/textureanim.c:
//     gTexAnims, looked up for each object model that samples segment 4 or 5), and the tumbling prop
//     (src/game/Effects/ZonePairEmitter/zonepairemitter.c:effect_updateTumblingProp).
// Slots whose source is 'none' (the segment keeps an earlier draw's texture) give no evidence.

import type { Explorer } from '../../core/explorer.ts';
import type { DlImage, DlResult, DlTile, TextureRef } from '../../n64/dl.ts';
import type { ModelRuntime, RuntimeSlotInfo } from '../../runtime/model.ts';
import { findTexAnim } from '../../runtime/objects.ts';
import { textureWord } from '../../runtime/tables.ts';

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
  src: string;
}

/** The choices of a slot that this model's own state binds (see the file comment). */
function slotTextures(s: RuntimeSlotInfo): { id: number; from: string }[] {
  if (s.source === 'none') return [];
  const out: { id: number; from: string }[] = [];
  const push = (id: number | undefined, from: string) => {
    if (id !== undefined && !out.some((o) => o.id === id)) out.push({ id, from });
  };
  push(s.texture, s.choices.find((c) => c.texture === s.texture)?.from ?? 'default');
  for (const c of s.choices) {
    // src: src/game/Cutscene/SeqEvents/seqevents.c - the cutscene data picks D_80090214[n] for an attachment.
    if (c.from.startsWith('D_80090214')) continue;
    push(c.texture, c.from);
  }
  return out;
}

/** The TLUT of a segment image is the bound texture's own palette (same segment at its end, or the linked segment). */
function paletteOf(ref: TextureRef | undefined, seg: number, id: number, size: number, bySeg: Map<number, RuntimeSlotInfo>): false | 256 | 16 {
  if (!ref) return false;
  if (ref.kind === 'pool') return ref.id === id && ref.palette ? ref.palette : false;
  if (ref.kind !== 'slot') return false;
  if (ref.id === seg) return ref.offset === size - 0x200 ? 256 : ref.offset === size - 0x20 ? 16 : false;
  const other = bySeg.get(ref.id);
  // src: textureuse.c:texture_emitBindings - a binding with a palette puts the texture's last 0x20 (or 0x200)
  // bytes on the next segment; the run-time slot says so with `linked` and `palette`.
  if (other?.linked === seg && other.palette && ref.offset === 0) return other.palette;
  return false;
}

/**
 * Every segment-bound image of the decoded models, once per texture the game binds to it. `sizes` holds the
 * unpacked size of each pool texture. Models that do not decode are skipped.
 */
export function runtimeTextureUses(ex: Explorer, sizes: Map<number, number>, issues: string[]): RuntimeTextureUse[] {
  const out: RuntimeTextureUse[] = [];
  let failed = 0;
  for (const a of ex.assets.values()) {
    if (!RUNTIME_MODEL_FORMATS.includes(a.format) || !a.path) continue;
    const f = ex.format(a.format);
    if (!f) continue;
    let value: { mesh?: DlResult; runtime?: ModelRuntime; textures?: { id: number; width: number; height: number }[] } | undefined;
    try {
      const d = f.decode(ex.unpacked(a), a, ex);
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
    // src: include/structs.h:ObjTexture {addr, id, width, height}; objectupdate.c:actor_setTextureScroll sizes
    // the eye tiles from width and height, so they are the texture's own size.
    const tableSize = new Map<number, { w: number; h: number }>();
    for (const t of value?.textures ?? []) if (t.width && t.height && !tableSize.has(t.id)) tableSize.set(t.id, { w: t.width, h: t.height });
    const seen = new Set<string>();
    mesh.materials.forEach((m, mi) => {
      if (!m.texture.on) return;
      for (const tile of m.tiles) {
        if (tile.image < 0) continue;
        const img = mesh.images[tile.image];
        // offset != 0: a mip level or sub-image of the bound texture, read with its base level.
        if (img.ref.kind !== 'slot' || img.ref.offset !== 0) continue;
        const seg = img.ref.id;
        const slot = bySeg.get(seg);
        if (!slot || slot.palette) continue;
        let textures = slotTextures(slot);
        // src: src/game/Prop/TextureAnim/textureanim.c:prop_animateTexture - each object model runs its own
        // gTexAnims row (the run-time slot shows the first animated object's row for all of them).
        if (level !== undefined && rt.level?.objectAnim && (seg === 4 || seg === 5) && slot.note.includes('prop_animateTexture')) {
          textures = [];
          for (const p of parts.get(mi) ?? []) {
            const row = p >= 4 ? findTexAnim(level, p) : undefined;
            if (!row) continue;
            for (let k = 0; k < row.frameCount; k++) {
              const id = textureWord(rt.tables, row.frames + k * 4);
              if (id !== undefined && !textures.some((t) => t.id === id)) textures.push({ id, from: `${row.framesName}[${k}] (object model ${p})` });
            }
          }
        }
        for (const t of textures) {
          const size = sizes.get(t.id);
          if (size === undefined) continue;
          const key = `${tile.image}/${t.id}/${tile.lrs}/${tile.lrt}`;
          if (seen.has(key)) continue;
          seen.add(key);
          out.push({ id: t.id, image: img, tile, ownPalette: paletteOf(img.tlut?.ref, seg, t.id, size, bySeg), tableSize: tableSize.get(t.id), src: `${a.id} segment ${seg} (${t.from})` });
        }
      }
    });
  }
  if (failed) issues.push(`dl-runtime: ${failed} model(s) did not decode`);
  return out;
}
