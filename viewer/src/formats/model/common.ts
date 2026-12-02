// Shared pieces of the model formats: the section table every model file starts with, the decoded
// value all of them hand to the 3D view, and the glue that runs their display lists.

import type { Explorer } from '../../core/explorer.ts';
import { isFill, mergeRanges, s32, u32, type Range } from '../../core/bytes.ts';
import { RENDER_MODE_TABLES } from '../../gen/rendermodes.ts';
import { DlInterpreter, type DlInitialState, type DlResult, type Mat4, type Segment, type TextureRef } from '../../n64/dl.ts';
import { GM } from '../../n64/gbi.ts';
import { romTextureProvider, type DecodedImage } from '../../n64/texprovider.ts';
import type { ModelRuntime } from '../../runtime/model.ts';
import type { GltfMorph } from '../../render/gltf.ts';
import type { CharacterAnims } from '../anim/character.ts';

/** One (offset, size) pair of a file's leading table. src: src/game/Rom/RomTable/romtable.c:rom_relocateTable */
export interface Section {
  offset: number;
  size: number;
}

/**
 * Reads a file's leading RomTableEntry table at `base`. With count 0 the table runs up to the entry
 * whose info word has bit 31 set, as rom_relocateTable does. A missing entry has offset 0 and size 0.
 */
export function readSections(b: Uint8Array, base: number, count = 0): Section[] {
  const out: Section[] = [];
  for (let i = 0; count ? i < count : true; i++) {
    const o = base + i * 8;
    if (o + 8 > b.length) throw new Error('section table runs off the end of the file');
    const off = s32(b, o);
    const info = u32(b, o + 4);
    const size = info & 0x0fffffff;
    out.push(off === -1 || size === 0 ? { offset: 0, size: 0 } : { offset: off, size });
    if (!count && info & 0x80000000) break;
    if (out.length > 64) throw new Error('section table has no end marker');
  }
  return out;
}

/** Number of entries a 0-count rom_relocateTable would walk, or 0 when the bytes are no such table. */
export function sectionCount(b: Uint8Array, base = 0, max = 16): number {
  for (let i = 0; i < max && base + i * 8 + 8 <= b.length; i++) if (u32(b, base + i * 8 + 4) & 0x80000000) return i + 1;
  return 0;
}

export interface ModelSectionInfo {
  name: string;
  offset: number;
  size: number;
  note?: string;
}

export interface ModelPart {
  /** The `part` label of the triangle groups of this display list. */
  index: number;
  label: string;
  /** File offset of the display list. */
  offset: number;
  triangles: number;
  /** Not shown until the user turns it on. */
  hidden?: boolean;
  note?: string;
}

/** One 16-byte bone record. src: src/game/Anim/BoneMatrices/bonematrices.s:anim_buildBoneMatrices */
export interface Bone {
  index: number;
  /** Matrix slot of the parent bone (0xFF: none). */
  parent: number;
  /** Matrix slot this bone writes (the display lists select it as segment 3 offset slot * 0x40). */
  matrix: number;
  /** Index of the bone's rotation channel in an animation frame. */
  channel: number;
  /** Byte 3 of the record. */
  flags: number;
  /** Offset from the parent bone. */
  offset: [number, number, number];
  /** Position in the bind pose (offsets summed up the chain, no rotation). */
  world: [number, number, number];
}

/** src: include/structs.h:ObjTexture */
export interface ModelTexture {
  /** The `addr` field: in ROM a copy of the id; the loaded address at run time. */
  addr: number;
  id: number;
  width: number;
  height: number;
}

export interface ModelField {
  name: string;
  value: string | number;
  note?: string;
}

/** What every model format decodes to. The 3D view takes this. */
export interface DecodedModel {
  kind: 'character' | 'asset' | 'level' | 'attachment' | 'swarm';
  mesh: DlResult;
  /** Pixels per mesh.images entry (null: not available, for example an unbound runtime slot). */
  images: (DecodedImage | null)[];
  parts: ModelPart[];
  bones: Bone[];
  textures: ModelTexture[];
  sections: ModelSectionInfo[];
  fields: ModelField[];
  /** Render mode tables the game can bind to segment 8 for this kind of model; the first is the default. */
  renderModeTables: string[];
  /** Asset id of the linked model definition (bank 0x11), if any. */
  def?: string;
  /** The run-time state: what the game binds to the runtime slots, and the inputs of src/runtime/. */
  runtime?: ModelRuntime;
  /** Character models: the animations the model can play (anim table and bank 02 clips; formats/anim/character.ts). */
  anims?: CharacterAnims;
  /**
   * Character models with a vertex morph group: the bank 13 group index, its keyframe count, and per keyframe the
   * offset of each mesh vertex to its morphed position (formats/anim/character.ts:characterMorphs).
   */
  morph?: { group: number; keyframes: number; targets: GltfMorph[] };
}

/** The bind pose: each matrix slot is a translation by the summed bone offsets. */
export function readBones(b: Uint8Array, at: number, size: number): { bones: Bone[]; matrices: Mat4[] } {
  const bones: Bone[] = [];
  const n = Math.floor(size / 16);
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength);
  for (let i = 0; i < n; i++) {
    const o = at + i * 16;
    bones.push({
      index: i,
      parent: b[o],
      matrix: b[o + 1],
      channel: b[o + 2],
      flags: b[o + 3],
      offset: [dv.getFloat32(o + 4), dv.getFloat32(o + 8), dv.getFloat32(o + 12)],
      world: [0, 0, 0],
    });
  }
  const bySlot = new Map<number, Bone>();
  for (const bone of bones) bySlot.set(bone.matrix, bone);
  const done = new Set<Bone>();
  const resolve = (bone: Bone, depth: number): [number, number, number] => {
    if (done.has(bone)) return bone.world;
    const p = bone.parent === 0xff || depth > 64 ? undefined : bySlot.get(bone.parent);
    const pw = p && p !== bone ? resolve(p, depth + 1) : [0, 0, 0];
    bone.world = [pw[0] + bone.offset[0], pw[1] + bone.offset[1], pw[2] + bone.offset[2]];
    done.add(bone);
    return bone.world;
  };
  const matrices: Mat4[] = [];
  for (const bone of bones) {
    const w = resolve(bone, 0);
    matrices[bone.matrix] = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, w[0], w[1], w[2], 1];
  }
  return { bones, matrices };
}

/** A segment-8 render mode table. */
export const renderModeSegment = (name: string): Segment => {
  const table = RENDER_MODE_TABLES[name];
  if (!table) throw new Error(`no render mode table ${name}`);
  return { kind: 'rendermodes', table, label: name };
};

/**
 * The minimum level of detail that every draw path sets with the prim colour: gDPSetPrimColor(gfx, 0xF2, 0, ...).
 * src: src/game/Texture/TextureTint/texturetint.c:texture_setTintColors (levels and world objects),
 * src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel, src/game/Attach/Attachment/attachment.c:attach_draw
 */
const PRIM_MIN_LEVEL = 0xf2;

/**
 * The state the actor and attachment draw code sets before it calls a model's display lists.
 * src: src/game/Actor/ObjectUpdate/objectupdate.c:gObjectPassBeginDL, actor_emitModel
 * The tint (prim/env RGB) and the fog are game state; these are their neutral values.
 */
export const ACTOR_STATE: DlInitialState = {
  // Entry 0 of the table bound to segment 8, for a display list that never calls one.
  otherModeH: RENDER_MODE_TABLES.gModelOpaRenderModes[0][0],
  otherModeL: RENDER_MODE_TABLES.gModelOpaRenderModes[0][1],
  geometryMode: GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH | GM.LIGHTING | GM.RARE_400000 | GM.CULL_BACK,
  prim: { r: 0, g: 0, b: 0, a: 0 },
  env: { r: 0, g: 0, b: 0, a: 255 },
  fog: { r: 0, g: 0, b: 0, a: 255 },
  primMinLevel: PRIM_MIN_LEVEL,
  // gObjectPassBeginDL: gsDPSetConvert(0, 0, 0, 0, 0, 255). The untextured materials of the character
  // models multiply by K5: (SHADE - ENVIRONMENT) * K5 + PRIMITIVE.
  k5: 255,
};

/** src: src/game/Gfx/WorldObject/worldobject.c (the object draw function: lighting on, tint alpha 255) */
export const WORLD_OBJECT_STATE: DlInitialState = {
  otherModeH: RENDER_MODE_TABLES.gWorldObjectOpaRenderModes[0][0],
  otherModeL: RENDER_MODE_TABLES.gWorldObjectOpaRenderModes[0][1],
  geometryMode: GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH | GM.LIGHTING | GM.CULL_BACK,
  prim: { r: 0, g: 0, b: 0, a: 255 },
  env: { r: 0, g: 0, b: 0, a: 255 },
  fog: { r: 0, g: 0, b: 0, a: 255 },
  primMinLevel: PRIM_MIN_LEVEL,
};

/**
 * Level meshes. The geometry mode at entry, from the C in frame order:
 *   gFrameSetupDL (init/View/SetupDl/setupdl.c): G_ZBUFFER | G_SHADE | G_SHADING_SMOOTH, the rest cleared
 *   env_drawSky (game/Env/Sky/sky.c): G_CULL_BACK
 *   light_beginView (game/Lighting/PointLight/pointlight.c): G_LIGHTING
 *   view_emitRspSetup (game/View/Projection/projection.c): G_LOD cleared
 * and the microcode's own default, G_CLIPPING. Nothing sets bit 0x400000. So a level mesh is drawn
 * with G_LIGHTING, on the level's "BG" microcode (`ucode`; levelDecoder sets it per level), which
 * lights without normals: n64/vertexlight.ts.
 */
export const LEVEL_STATE: DlInitialState = {
  otherModeH: RENDER_MODE_TABLES.gWorldObjectOpaRenderModes[0][0],
  otherModeL: RENDER_MODE_TABLES.gWorldObjectOpaRenderModes[0][1],
  geometryMode: GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH | GM.CULL_BACK | GM.LIGHTING | GM.CLIPPING,
  ucode: 4,
  prim: { r: 0, g: 0, b: 0, a: 255 },
  env: { r: 0, g: 0, b: 0, a: 255 },
  fog: { r: 0, g: 0, b: 0, a: 255 },
  primMinLevel: PRIM_MIN_LEVEL,
};

export interface RunOptions {
  segments: (Segment | undefined)[];
  initial: DlInitialState;
  /** Display lists to run, in order. `offset` is an address (segment 0 = the file). */
  lists: RunList[];
}

export interface RunList {
  index: number;
  address: number;
  /** Start from the initial state (otherwise the state of the previous list carries over). */
  reset?: boolean;
  matrix?: Mat4;
  /** Segments to rebind and a new initial state, from this list on. */
  segments?: Record<number, Segment | undefined>;
  initial?: DlInitialState;
}

export interface RunResult {
  mesh: DlResult;
  images: (DecodedImage | null)[];
  links: { id: string; rel: string }[];
  warnings: string[];
}

/**
 * Test hook: when `fn` is set, it gets the options of every runDisplayLists call. The differential
 * test replays them on the game's microcode (viewer/src/gfxrsp/replay.ts).
 */
export const runRecorder: { fn?: (opts: RunOptions) => void } = {};

/** Runs display lists and decodes the textures their materials use. */
export function runDisplayLists(ex: Explorer, opts: RunOptions): RunResult {
  runRecorder.fn?.(opts);
  const it = new DlInterpreter({ segments: opts.segments, initial: opts.initial });
  const segments = opts.segments.slice();
  for (const l of opts.lists) {
    for (const [n, s] of Object.entries(l.segments ?? {})) {
      it.setSegment(Number(n), s);
      segments[Number(n)] = s ?? segments[Number(n)];
    }
    if (l.initial) it.setInitial(l.initial);
    if (l.reset) it.reset();
    if (l.matrix) it.setMatrix(l.matrix);
    it.run(l.address, l.index);
  }
  const mesh = it.finish();

  const poolBytes = (id: number): Uint8Array | undefined => {
    const a = ex.asset(`tex/${id}`);
    if (!a) return undefined;
    try {
      return ex.unpacked(a);
    } catch {
      return undefined;
    }
  };
  const bytesOf = (ref: TextureRef): Uint8Array | undefined => {
    if (ref.kind === 'pool') return poolBytes(ref.id);
    const s = segments[ref.id];
    if (ref.kind === 'slot') return s?.kind === 'texture' && s.texture !== undefined ? poolBytes(s.texture) : undefined;
    return s?.kind === 'data' ? s.bytes : undefined;
  };
  const provider = romTextureProvider(bytesOf);
  const warnings = [...mesh.stats.warnings];
  const ids = new Set<number>();
  const note = (ref: TextureRef) => {
    if (ref.kind === 'pool') ids.add(ref.id);
    else if (ref.kind === 'slot') {
      const s = segments[ref.id];
      if (s?.kind === 'texture' && s.texture !== undefined) ids.add(s.texture);
    }
  };
  const images = mesh.images.map((img) => {
    note(img.ref);
    if (img.tlut) note(img.tlut.ref);
    try {
      return provider.decode(img) ?? null;
    } catch (e) {
      warnings.push(`texture decode failed: ${(e as Error).message}`);
      return null;
    }
  });
  for (const [op, n] of Object.entries(mesh.stats.unknownOps)) warnings.push(`${n} unknown display list command(s): ${op}`);
  const missing = [...ids].filter((id) => !ex.asset(`tex/${id}`));
  if (missing.length) warnings.push(`texture id(s) not in the pool: ${missing.slice(0, 8).join(', ')}`);
  const links = [...ids]
    .filter((id) => ex.asset(`tex/${id}`))
    .sort((a, b) => a - b)
    .map((id) => ({ id: `tex/${id}`, rel: 'texture' }));
  return { mesh, images, links, warnings };
}

/** Triangles per part label. */
export function trianglesByPart(mesh: DlResult): Map<number, number> {
  const m = new Map<number, number>();
  for (const g of mesh.groups) m.set(g.part, (m.get(g.part) ?? 0) + g.indices.length / 3);
  return m;
}

/**
 * Splits what is left of [start, end) after `covered` into padding (zero fill) and unknown bytes.
 * Only zero fill counts as padding.
 */
export function classifyRest(b: Uint8Array, start: number, end: number, covered: Range[]): { padding: Range[]; unknown: Range[] } {
  const padding: Range[] = [];
  const unknown: Range[] = [];
  let at = start;
  const gap = (s: number, e: number) => {
    if (e <= s) return;
    (isFill(b, s, e, 0) ? padding : unknown).push({ start: s, end: e });
  };
  for (const r of mergeRanges(covered)) {
    if (r.end <= start || r.start >= end) continue;
    gap(at, Math.min(r.start, end));
    at = Math.max(at, r.end);
  }
  gap(at, end);
  return { padding, unknown };
}
