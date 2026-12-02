// Banks 0x03 (level object models), 0x04 (level geometry) and 0x09 (attachment, particle, HUD and
// swarm models, bone anchor sets). docs/formats/models.md is the spec.
//
// src: include/structs.h:ModelAsset, AttachModelHeader
// src: src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects (bank 3)
// src: src/game/Level/LevelModels/levelmodels.c:level_loadModels (bank 4)
// src: src/game/Attach/Attachment/attachment.c:attach_loadModel (bank 9, attachments)
// src: src/game/Swarm/ModelSlots/modelslots.c:swarm_loadModel (bank 9, US ids 0xAD-0xB7)
// src: src/game/Effects/BoneFollower/bonefollower.c:effect_acquireAnchorSet (bank 9, US ids 0x1B0-0x1C4)
// The bank 09 ids differ between versions (the debug prototype has them shifted), so the swarm models
// and anchor sets are matched by their layout, not by id.

import type { Asset, Decoded } from '../../core/asset.ts';
import { f32, mergeRanges, u16, u32, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { fileTable } from '../../core/romtable.ts';
import { unrzip } from '../../core/rzip.ts';
import { RENDER_MODE_TABLES } from '../../gen/rendermodes.ts';
import type { DlInitialState, DlResult, Mat4, Segment } from '../../n64/dl.ts';
import type { DecodedImage } from '../../n64/texprovider.ts';
import type { ModelRuntime } from '../../runtime/model.ts';
import { levelTileSizes, levelUcodes, type LevelState } from '../../runtime/level.ts';
import { assetRuntime, attachmentRuntime, levelHeader, levelRuntime, runtimeLinks } from '../model/runtime.ts';
import { usBank09Id } from '../anim/instance.ts';
import { G, GM, MV } from '../../n64/gbi.ts';
import {
  ACTOR_STATE,
  LEVEL_STATE,
  WORLD_OBJECT_STATE,
  classifyRest,
  readBones,
  readSections,
  renderModeSegment,
  runDisplayLists,
  sectionCount,
  trianglesByPart,
  type Bone,
  type DecodedModel,
  type ModelPart,
  type ModelSectionInfo,
  type RunList,
  type Section,
} from '../model/common.ts';

const ASSET_HEADER = 0x28;
/** sizeof(AttachModelHeader): the vertices follow it. */
export const ATTACH_HEADER = 0x18;
const SWARM_HEADER = 0x20;
const IDENTITY: Mat4 = [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];

/** Effect models are drawn without the actor lighting setup: vertex colours. */
export const EFFECT_STATE: DlInitialState = {
  ...ACTOR_STATE,
  otherModeH: RENDER_MODE_TABLES.gEffectOpaRenderModes[0][0],
  otherModeL: RENDER_MODE_TABLES.gEffectOpaRenderModes[0][1],
  geometryMode: GM.ZBUFFER | GM.SHADE | GM.SHADING_SMOOTH | GM.CULL_BACK,
};

/** Runtime texture slots of level display lists (bound per level by material scroll, tint and flag code). */
function levelTextureSlots(segments: (Segment | undefined)[], from: number) {
  for (let i = from; i <= 15; i++) {
    if (segments[i]) continue;
    segments[i] = { kind: 'texture', slot: `level texture segment ${i}`, note: 'src/game/Texture/TextureLoad/textureload.c:texture_emitBindings and the level effect code bind these per level' };
  }
}

interface AssetPieces {
  sections: ModelSectionInfo[];
  covered: Range[];
  vertexCount: number;
  lists: (base: number) => { address: number };
  /** The collision materials section (file offsets), checked against the triangles once the display list ran. */
  materials?: { offset: number; size: number };
  /** Vertex colour groups and the vertices they recolour. */
  colorGroups: number;
  warnings: string[];
}

/** One collision materials section of a model, and the display list part whose triangles it describes. */
interface MaterialsSection {
  part: number;
  label: string;
  offset: number;
  size: number;
  /** True for a level mesh: two words come before the per-triangle words (level_setMeshTriMaterials). */
  header: boolean;
}

/** Reads the header and side tables of one ModelAsset at `base` (everything but its display list). */
function readAsset(b: Uint8Array, base: number, size: number, tag: string): AssetPieces {
  const warnings: string[] = [];
  const sec = readSections(b, base, 5);
  const names: [string, string][] = [
    ['displayList', 'the display list; it also marks the end of the vertices'],
    ['normals', 'vertex normals, 2 bytes per vertex cache slot (ModelAsset.normals); when absent they follow the display list'],
    ['materials', 'one collision material word per triangle; a level mesh has two words before them'],
    ['unk18', 'not decoded'],
    ['rangeList', 'VtxColorGroup list (12 bytes each), ended by a null entry'],
  ];
  const sections: ModelSectionInfo[] = sec.map((s, i) => ({ name: tag + names[i][0], offset: s.size ? base + s.offset : 0, size: s.size, note: names[i][1] }));
  const covered: Range[] = [{ start: base, end: base + ASSET_HEADER }];
  const dl = sec[0];
  if (!dl.size || dl.offset < ASSET_HEADER || dl.offset > size) throw new Error(`${tag}model asset has no display list`);
  const vertexCount = Math.floor((dl.offset - ASSET_HEADER) / 16);
  covered.push({ start: base + ASSET_HEADER, end: base + ASSET_HEADER + vertexCount * 16 });
  sections.unshift({ name: tag + 'vertices', offset: base + ASSET_HEADER, size: dl.offset - ASSET_HEADER, note: `${vertexCount} Vtx` });
  // The materials are checked and covered in finish(), against the triangle count of the display list.
  const materials = sec[2].size ? { offset: base + sec[2].offset, size: sec[2].size } : undefined;
  let colorGroups = 0;
  if (sec[4].size) {
    // src: src/game/Level/LevelModels/levelmodels.c:level_rebaseVtxColorSet
    let o = base + sec[4].offset;
    for (let i = 0; i < 256 && o + 12 <= base + size; i++, o += 12) {
      const colors = u32(b, o);
      const indices = u32(b, o + 4);
      const count = u32(b, o + 8);
      covered.push({ start: o, end: o + (colors ? 12 : 4) });
      if (!colors) break;
      if (count > 0x4000 || colors + count * 3 > size || indices + count * 2 > size) {
        warnings.push(`${tag}vertex colour group ${i} is out of range`);
        break;
      }
      // src: src/game/Env/VtxColourSetup/vtxcoloursetup.c (vertexIndices index the model's vertices;
      // colors holds one Color24 per index)
      let bad = 0;
      for (let k = 0; k < count; k++) if (u16(b, base + indices + k * 2) >= vertexCount) bad++;
      if (bad) {
        warnings.push(`${tag}vertex colour group ${i}: ${bad} vertex index(es) past the ${vertexCount} vertices`);
        continue;
      }
      covered.push({ start: base + colors, end: base + colors + count * 3 });
      covered.push({ start: base + indices, end: base + indices + count * 2 });
      colorGroups++;
    }
  }
  return { sections, covered, vertexCount, lists: () => ({ address: dl.offset }), materials, colorGroups, warnings };
}

/**
 * Reads collision material sections: one u32 per triangle, in the order the display list's commands
 * draw them (a G_TRI4 counts four, its unused places included). Covered only when the count matches.
 * src: src/game/Level/LevelObjects/levelobjects.c (obj->materials = model->materials), read as
 * materials[tri - firstTri] by src/game/Collision/Floor/floor.c; level mesh 0:
 * src/game/Level/LevelModels/levelmodels.c:level_setMeshTriMaterials, which skips two words.
 */
function readMaterials(b: Uint8Array, list: MaterialsSection[], commandTriangles: Record<number, number>, covered: Range[], fields: DecodedModel['fields'], warnings: string[]) {
  for (const m of list) {
    const tris = commandTriangles[m.part] ?? 0;
    const words = m.size >> 2;
    // Level meshes of the retail ROMs have the two words; one level of the debug prototype (t/4/68)
    // has none, although the game skips two there too.
    const skip = m.header && words === tris + 2 ? 2 : 0;
    if (m.size % 4 || words - skip !== tris) {
      warnings.push(`${m.label}materials: ${words} word(s) for ${tris} triangle(s)${skip ? ' and 2 header words' : ''}`);
      continue;
    }
    const values = new Map<number, number>();
    for (let i = skip; i < words; i++) {
      const v = u32(b, m.offset + i * 4);
      values.set(v, (values.get(v) ?? 0) + 1);
    }
    const top = [...values].sort((x, y) => y[1] - x[1]).slice(0, 4).map(([v, n]) => `0x${v.toString(16)} x${n}`);
    const head = skip
      ? `; header words 0x${u32(b, m.offset).toString(16)}, 0x${u32(b, m.offset + 4).toString(16)}`
      : m.header
        ? '; no header words, although level_setMeshTriMaterials skips two'
        : '';
    fields.push({ name: `${m.label}collision materials`, value: `${tris} triangles, ${values.size} distinct`, note: `most used: ${top.join(', ')}${head}` });
    covered.push({ start: m.offset, end: m.offset + m.size });
  }
}

function finish(
  kind: DecodedModel['kind'],
  b: Uint8Array,
  ex: Explorer,
  o: {
    segments: (Segment | undefined)[];
    initial: DlInitialState;
    lists: RunList[];
    parts: ModelPart[];
    covered: Range[];
    sections: ModelSectionInfo[];
    warnings: string[];
    tables: string[];
    bones?: Bone[];
    fields: DecodedModel['fields'];
    materials?: MaterialsSection[];
    /** Resolves the runtime slots (src/formats/model/runtime.ts) once the display lists ran. */
    runtime?: (mesh: DlResult, images: (DecodedImage | null)[]) => ModelRuntime;
  },
): Decoded<DecodedModel> {
  const run = runDisplayLists(ex, { segments: o.segments, initial: o.initial, lists: o.lists });
  const runtime = o.runtime?.(run.mesh, run.images);
  const warnings = [...o.warnings, ...run.warnings];
  const tris = trianglesByPart(run.mesh);
  for (const p of o.parts) p.triangles = tris.get(p.index) ?? 0;
  const covered = [...o.covered, ...(run.mesh.ranges.file ?? [])];
  const fields = [...o.fields];
  readMaterials(b, o.materials ?? [], run.mesh.stats.commandTriangles, covered, fields, warnings);
  const unread = kind === 'level' ? levelUnreadNormals(b, o.sections, covered, run.mesh.ranges['file#normals'] ?? [], fields, warnings) : [];
  const rest = classifyRest(b, 0, b.length, covered);
  rest.padding.push(...unread);
  rest.unknown = rest.unknown.filter((r) => !unread.some((p) => p.start === r.start && p.end === r.end));
  if (rest.unknown.length) {
    const n = rest.unknown.reduce((s, r) => s + r.end - r.start, 0);
    warnings.push(`${n} byte(s) in ${rest.unknown.length} range(s) are not decoded`);
  }
  return {
    value: { kind, mesh: run.mesh, images: run.images, parts: o.parts, bones: o.bones ?? [], textures: [], sections: o.sections, fields, renderModeTables: o.tables, runtime },
    covered,
    padding: rest.padding,
    warnings: warnings.length ? warnings : undefined,
    links: [...run.links, ...runtimeLinks(ex, runtime, new Set(run.links.map((l) => l.id)))],
  };
}

/**
 * Level files: normals bytes that no display list loads. The game reads a model's normals only through the
 * G_MOVEMEM 14 commands of its display list (displaylist.md); levelmodels.c:level_loadModels rebases
 * ModelAsset.normals and keeps it for the first four models in gLevelNormals, which nothing reads.
 *  - A model's normals section (unk8) that no display list loads (no G_MOVEMEM 14 read any byte of it, and the
 *    model's own display list has no G_MOVEMEM 14 at all) is read here as normals blocks (64 bytes: s8 x, y per
 *    vertex cache slot) and covered. A section that fails either check stays uncovered, with a warning.
 *  - A run of whole 64-byte blocks that is a byte-identical copy of normals a display list does load, and that
 *    no command points at, is a stale copy: padding (checked unused), with a field that says so.
 * Returns the padding ranges; covers the sections in place.
 */
function levelUnreadNormals(b: Uint8Array, sections: ModelSectionInfo[], covered: Range[], loaded: Range[], fields: DecodedModel['fields'], warnings: string[]): Range[] {
  for (const sec of sections) {
    if (!sec.name.endsWith('normals') || !sec.size || sec.size % 64) continue;
    const before = classifyRest(b, sec.offset, sec.offset + sec.size, covered).unknown;
    if (!before.length) continue;
    const end = sec.offset + sec.size;
    const tag = sec.name.slice(0, -'normals'.length);
    if (loaded.some((r) => r.start < end && r.end > sec.offset)) {
      warnings.push(`${sec.name}: a G_MOVEMEM 14 loads part of the section, yet ${before.length} range(s) of it are not decoded`);
      continue;
    }
    const dl = sections.find((s) => s.name === tag + 'displayList');
    // src: modelload.c:model_relocateDisplayList - G_MOVEMEM (0xDC) index 14 sets the normals address
    let moves = 0;
    if (dl) for (let o = dl.offset; o + 8 <= dl.offset + dl.size; o += 8) if (b[o] === G.MOVEMEM && b[o + 3] === MV.NORMALS) moves++;
    if (!dl || moves) {
      warnings.push(`${sec.name}: ${dl ? `the display list has ${moves} G_MOVEMEM 14` : 'no display list section'}, but no load reads the section; left undecoded`);
      continue;
    }
    covered.push({ start: sec.offset, end: sec.offset + sec.size });
    let used = 0;
    for (let o = sec.offset; o < sec.offset + sec.size; o += 2) if (b[o] || b[o + 1]) used++;
    fields.push({ name: `${sec.name.replace(/normals$/, '')}normals`, value: `${sec.size / 64} block(s), ${used} non-zero slot(s)`, note: 'ModelAsset.normals: no G_MOVEMEM 14 of the display list loads them, so the game never reads them' });
  }
  const padding: Range[] = [];
  const rest = classifyRest(b, 0, b.length, covered).unknown;
  const blocks = mergeRanges(loaded);
  for (const r of rest) {
    const n = r.end - r.start;
    if (n % 64) continue;
    const src = blocks.find((x) => x.end - x.start >= n && b.subarray(r.start, r.end).every((v, k) => v === b[x.start + k]));
    if (!src) continue;
    padding.push(r);
    fields.push({ name: 'stale normals copy', value: `0x${r.start.toString(16)}-0x${r.end.toString(16)} (${n} bytes)`, note: `byte-identical to the normals at 0x${src.start.toString(16)}; no command points at it` });
  }
  return padding;
}

// ---- ModelAsset (bank 3, bank 9) --------------------------------------------------------------------

function decodeAsset(b: Uint8Array, a: Asset, ex: Explorer): Decoded<DecodedModel> {
  const world = a.bank === 0x03; // the retail bank: ECTS keeps bank 03 at physical 04 (core/versions.ts)
  const p = readAsset(b, 0, b.length, '');
  const segments: (Segment | undefined)[] = [];
  segments[0] = { kind: 'data', bytes: b, base: 0, label: 'file', track: true };
  // src: src/game/Gfx/WorldObject/worldobject.c: gSPSegment(1, obj->vertices[...]); the object's
  // vertices are the asset's (ModelAsset.vertices) unless it deforms them.
  segments[1] = { kind: 'data', bytes: b, base: ASSET_HEADER, label: 'file', track: true };
  const tables = world ? ['gWorldObjectOpaRenderModes', 'gWorldObjectXluRenderModes'] : ['gEffectOpaRenderModes', 'gEffectXluRenderModes'];
  segments[8] = renderModeSegment(tables[0]);
  levelTextureSlots(segments, 2);
  return finish('asset', b, ex, {
    segments,
    initial: world ? WORLD_OBJECT_STATE : EFFECT_STATE,
    lists: [{ index: 0, address: p.lists(0).address }],
    parts: [{ index: 0, label: 'Display list', offset: p.lists(0).address, triangles: 0 }],
    covered: p.covered,
    sections: p.sections,
    warnings: p.warnings,
    tables,
    fields: [{ name: 'vertices', value: p.vertexCount }, ...(p.colorGroups ? [{ name: 'vertex colour groups', value: p.colorGroups }] : [])],
    materials: p.materials ? [{ part: 0, label: '', ...p.materials, header: false }] : [],
    runtime: (mesh, images) => assetRuntime(ex, mesh, images, a.bank as number, a.path![1]),
  });
}

const isAsset = (b: Uint8Array) => {
  if (b.length < ASSET_HEADER + 8 || sectionCount(b) !== 5) return false;
  const off = u32(b, 0);
  const size = u32(b, 4) & 0x0fffffff;
  return off >= ASSET_HEADER && (off - ASSET_HEADER) % 16 === 0 && size >= 8 && off + size <= b.length;
};

export const modelasset: FormatModule<DecodedModel> = {
  id: 'modelasset',
  label: 'Model asset',
  match(a, ex) {
    if (a.path?.length !== 2) return false;
    if (a.bank === 0x03) return true;
    if (a.bank !== 0x09) return false;
    try {
      return isAsset(ex.unpacked(a));
    } catch {
      return false;
    }
  },
  decode: decodeAsset,
};

// ---- level geometry (bank 4) ------------------------------------------------------------------------

/**
 * Model `i` of a level's model table (bank 0x04 [level]) as a ModelAsset, or null when the entry is missing:
 * gLevelModels[i] of level_loadModels (rom_loadPathTable(.., 2, 4, levelId) relocates the file as a table). Models
 * 0-3 are the level display lists (gLevelDisplayLists), 4 and up the level object models. The accessor of the level
 * geometry decoder for code that needs one model's bytes (the collision triangles, the quadtree).
 * src: src/game/Level/LevelModels/levelmodels.c:level_loadModels
 */
export function levelModelBytes(file: Uint8Array, i: number): Uint8Array | null {
  const e = fileTable(file)[i];
  if (!e) return null;
  return e.compressed ? unrzip(file, e.offset, e.size) : file.subarray(e.offset, e.offset + e.size);
}

/** levelModelBytes of level `level`'s model table in this ROM, or null without one. */
export function levelModel(ex: Explorer, level: number, i: number): Uint8Array | null {
  const a = ex.retailAsset([0x04, level]);
  return a ? levelModelBytes(ex.unpacked(a), i) : null;
}

function decodeLevel(b: Uint8Array, a: Asset, ex: Explorer): Decoded<DecodedModel> {
  const count = sectionCount(b, 0, 4096);
  if (!count) throw new Error('level model table has no end marker');
  const table = readSections(b, 0, count);
  const covered: Range[] = [{ start: 0, end: count * 8 }];
  const sections: ModelSectionInfo[] = [];
  const warnings: string[] = [];
  const lists: RunList[] = [];
  const parts: ModelPart[] = [];
  let vertices = 0;
  let colorGroups = 0;
  const materials: MaterialsSection[] = [];
  const objectTable = renderModeSegment('gWorldObjectOpaRenderModes');
  const poo = levelTileSizes(a.path![1], { tileScroll: [0, 0, 0] } as LevelState);
  // The level's two microcodes: the level meshes run on gAltUcodeText, the object models on gUcodeText.
  const ucodes = levelUcodes(levelHeader(ex, a.path![1])?.ucode ?? 0);
  const meshState: DlInitialState = { ...LEVEL_STATE, ucode: ucodes.alt };
  const objectState: DlInitialState = { ...WORLD_OBJECT_STATE, ucode: ucodes.main };
  table.forEach((t, i) => {
    if (!t.size) return;
    let p: ReturnType<typeof readAsset>;
    try {
      p = readAsset(b, t.offset, t.size, `[${i}] `);
    } catch (e) {
      warnings.push((e as Error).message);
      return;
    }
    sections.push({ name: `model ${i}`, offset: t.offset, size: t.size, note: i < 4 ? 'level display list' : 'level object model (placed by the level object spawns)' });
    sections.push(...p.sections.filter((s) => s.size));
    covered.push(...p.covered);
    warnings.push(...p.warnings);
    vertices += p.vertexCount;
    colorGroups += p.colorGroups;
    if (p.materials) materials.push({ part: i, label: `[${i}] `, ...p.materials, header: i < 4 });
    // src: levelmodels.c:level_loadModels. Display list and normal addresses are offsets from the
    // model's own start; vertex addresses are segment 1 offsets from its vertices. The first four
    // models get their vertex addresses made absolute at load, which leaves segment 1 free for a
    // runtime texture; the rest keep segment 1 for their object's vertices.
    lists.push({
      index: i,
      address: p.lists(0).address,
      reset: true,
      segments: {
        0: { kind: 'data', bytes: b, base: t.offset, label: 'file', track: true },
        1: { kind: 'data', bytes: b, base: t.offset + ASSET_HEADER, label: 'file', track: true, imageSlot: 'level texture segment 1' },
        8: i >= 4 ? objectTable : undefined,
      },
      // Poo Boss: effect_setScrolledTileSizes sizes tiles 0 and 1 before lists 0 and 1 (src: projection.c).
      initial: i < 4 ? (i < 2 && poo ? { ...meshState, tileSizes: poo } : meshState) : objectState,
    });
    parts.push({
      index: i,
      label: i < 4 ? `Level mesh ${i}` : `Object model ${i}`,
      offset: t.offset + p.lists(0).address,
      triangles: 0,
      hidden: i >= 4,
      note: i >= 4 ? 'shown at the origin; the level places it' : undefined,
    });
  });
  const segments: (Segment | undefined)[] = [];
  levelTextureSlots(segments, 2);
  segments[8] = undefined;
  return finish('level', b, ex, {
    segments,
    initial: meshState,
    lists,
    parts,
    covered,
    sections,
    warnings,
    tables: [],
    fields: [
      { name: 'models', value: table.filter((t) => t.size).length, note: `${count} table entries` },
      { name: 'vertices', value: vertices },
      { name: 'vertex colour groups', value: colorGroups },
    ],
    materials,
    runtime: (mesh, images) => levelRuntime(ex, mesh, images, a.path![1]),
  });
}

export const levelmodels: FormatModule<DecodedModel> = {
  id: 'levelmodels',
  label: 'Level geometry',
  match: (a) => a.bank === 0x04 && a.path?.length === 2,
  decode: decodeLevel,
};

// ---- attachment models (bank 9) ---------------------------------------------------------------------

/** The three sections of an AttachModelHeader (dlists, bones, unk10: the normals), by name. src: attachment.c:attach_loadModel */
export function attachModelSections(b: Uint8Array): { dlists: Section; bones: Section; normals: Section } {
  const [dlists, bones, normals] = readSections(b, 0, 3);
  return { dlists, bones, normals };
}

function decodeAttach(b: Uint8Array, a: Asset, ex: Explorer): Decoded<DecodedModel> {
  const { dlists, bones: bonesSec, normals } = attachModelSections(b);
  const covered: Range[] = [{ start: 0, end: ATTACH_HEADER }];
  const vertexCount = Math.floor((dlists.offset - ATTACH_HEADER) / 16);
  covered.push({ start: ATTACH_HEADER, end: ATTACH_HEADER + vertexCount * 16 });
  const offsets: number[] = [];
  for (let i = 0; i + 4 <= dlists.size; i += 4) offsets.push(u32(b, dlists.offset + i));
  covered.push({ start: dlists.offset, end: dlists.offset + offsets.length * 4 });
  const { bones, matrices } = readBones(b, bonesSec.offset, bonesSec.size);
  covered.push({ start: bonesSec.offset, end: bonesSec.offset + bones.length * 16 });
  const mats: Mat4[] = matrices.slice();
  // A model without bones has one part, placed by the attachment's own matrix.
  for (let i = 0; i < 64; i++) mats[i] ??= IDENTITY;
  const segments: (Segment | undefined)[] = [];
  segments[0] = { kind: 'data', bytes: b, base: 0, label: 'file', track: true };
  // src: attachment.c: gSPSegment(1, att->vtx[...]), a copy of AttachModelHeader.data
  segments[1] = { kind: 'data', bytes: b, base: ATTACH_HEADER, label: 'file', track: true };
  segments[3] = { kind: 'matrices', matrices: mats, label: bones.length ? 'bone matrices (bind pose)' : 'attachment matrix' };
  const note = 'src/game/Attach/Attachment/attachment.c: texture_getAddress(att->seg6Id / seg7Id), set per attachment';
  segments[6] = { kind: 'texture', slot: 'attachment texture (segment 6)', note };
  segments[7] = { kind: 'texture', slot: 'attachment texture (segment 7)', note };
  segments[8] = renderModeSegment('gModelOpaRenderModes');
  const lists: RunList[] = [];
  const parts: ModelPart[] = [];
  offsets.forEach((o, i) => {
    if (!o) return;
    lists.push({ index: i, address: o });
    parts.push({ index: i, label: `Display list ${i}`, offset: o, triangles: 0 });
  });
  return finish('attachment', b, ex, {
    segments,
    initial: ACTOR_STATE,
    lists,
    parts,
    covered,
    sections: [
      { name: 'vertices', offset: ATTACH_HEADER, size: dlists.offset - ATTACH_HEADER, note: `${vertexCount} Vtx (AttachModelHeader.data)` },
      { name: 'dlists', offset: dlists.offset, size: dlists.size, note: 'display list offsets' },
      { name: 'bones', offset: bonesSec.offset, size: bonesSec.size, note: '16-byte bone records' },
      { name: 'normals', offset: normals.offset, size: normals.size, note: 'vertex normals, 2 bytes per vertex cache slot (AttachModelHeader.normals)' },
    ],
    warnings: [],
    tables: ['gModelOpaRenderModes', 'gModelXluRenderModes'],
    bones,
    fields: [
      { name: 'vertices', value: vertexCount },
      { name: 'display lists', value: offsets.length },
      { name: 'bones', value: bones.length },
    ],
    // The runtime knows the attachment models by their US ids (runtime/attach.ts).
    runtime: (mesh, images) => attachmentRuntime(ex, mesh, images, usBank09Id(ex, a.path![1]) ?? -1),
  });
}

const isAttach = (b: Uint8Array) => {
  if (b.length < ATTACH_HEADER + 8 || sectionCount(b) !== 3) return false;
  const off = u32(b, 0);
  const size = u32(b, 4) & 0x0fffffff;
  return off >= ATTACH_HEADER && (off - ATTACH_HEADER) % 16 === 0 && size >= 4 && size % 4 === 0 && off + size <= b.length;
};

export const attachmodel: FormatModule<DecodedModel> = {
  id: 'attachmodel',
  label: 'Attachment model',
  match(a, ex) {
    if (a.bank !== 0x09 || a.path?.length !== 2) return false;
    try {
      return isAttach(ex.unpacked(a));
    } catch {
      return false;
    }
  },
  decode: decodeAttach,
};

// ---- swarm models (bank 9, US ids 0xAD-0xB7) --------------------------------------------------------

function decodeSwarm(b: Uint8Array, _a: Asset, ex: Explorer): Decoded<DecodedModel> {
  // src: modelslots.c:ModelResource (unk0, unk8, secondDisplayList at 0x10, displayList at 0x18)
  const sec = readSections(b, 0, 4);
  const [vtxA, vtxB, dl2, dl] = sec;
  const covered: Range[] = [{ start: 0, end: SWARM_HEADER }];
  const count = (s: { size: number }) => Math.floor(s.size / 16);
  if (vtxA.size) covered.push({ start: vtxA.offset, end: vtxA.offset + count(vtxA) * 16 });
  if (vtxB.size) covered.push({ start: vtxB.offset, end: vtxB.offset + count(vtxB) * 16 });
  const file: Segment = { kind: 'data', bytes: b, base: 0, label: 'file', track: true };
  const segments: (Segment | undefined)[] = [];
  segments[0] = file;
  // src: src/game/Swarm/SwarmActor/swarmactor.c: gSPSegment(1, actor->vertices)
  segments[1] = { kind: 'data', bytes: b, base: vtxA.offset, label: 'file', track: true };
  segments[8] = renderModeSegment('gEffectOpaRenderModes');
  const lists: RunList[] = [];
  const parts: ModelPart[] = [];
  // The second display list sets the material up; the first draws one instance.
  if (dl2.size) lists.push({ index: 0, address: dl2.offset });
  if (dl.size) {
    lists.push({ index: 0, address: dl.offset });
    parts.push({ index: 0, label: 'Vertex set A', offset: dl.offset, triangles: 0 });
    if (vtxB.size) {
      lists.push({ index: 1, address: dl.offset, segments: { 1: { kind: 'data', bytes: b, base: vtxB.offset, label: 'file', track: true } } });
      parts.push({ index: 1, label: 'Vertex set B', offset: dl.offset, triangles: 0, hidden: true, note: 'the same display list over the second vertex set' });
    }
  }
  return finish('swarm', b, ex, {
    segments,
    initial: EFFECT_STATE,
    lists,
    parts,
    covered,
    sections: [
      { name: 'vertices A', offset: vtxA.offset, size: vtxA.size, note: 'ModelResource.unk0' },
      { name: 'vertices B', offset: vtxB.offset, size: vtxB.size, note: 'ModelResource.unk8' },
      { name: 'secondDisplayList', offset: dl2.offset, size: dl2.size, note: 'material setup with the texture loads, called once per batch' },
      { name: 'displayList', offset: dl.offset, size: dl.size, note: 'draws one instance' },
    ],
    warnings: [],
    tables: ['gEffectOpaRenderModes', 'gEffectXluRenderModes'],
    fields: [
      { name: 'vertices A', value: count(vtxA) },
      { name: 'vertices B', value: count(vtxB) },
    ],
  });
}

export const swarmmodel: FormatModule<DecodedModel> = {
  id: 'swarmmodel',
  label: 'Swarm model',
  match(a, ex) {
    if (a.bank !== 0x09 || a.path?.length !== 2) return false;
    try {
      const b = ex.unpacked(a);
      return sectionCount(b) === 4 && u32(b, 0) === SWARM_HEADER;
    } catch {
      return false;
    }
  },
  decode: decodeSwarm,
};

// ---- bone anchor sets (bank 9, US ids 0x1B0-0x1C4) --------------------------------------------------

/**
 * True for a file of 16-byte anchor records: u8 bone, three zero bytes, three plausible f32s.
 * src: bonefollower.c:effect_acquireAnchorSet (the loader divides the file size by 16). In the US ROM
 * this matches exactly gAnchorResourceIds (0x1B0-0x1C4) and 0x1BF, which is in no list but has the
 * same layout; in the debug prototype it matches the same 21 files at 0x1AE-0x1C2.
 */
function isAnchorSet(b: Uint8Array): boolean {
  if (b.length < 16 || b.length % 16) return false;
  for (let o = 0; o < b.length; o += 16) {
    if (b[o + 1] | b[o + 2] | b[o + 3]) return false;
    for (let k = 4; k < 16; k += 4) {
      const x = f32(b, o + k);
      if (!Number.isFinite(x) || Math.abs(x) > 1e4 || (x !== 0 && Math.abs(x) < 1e-4)) return false;
    }
  }
  return true;
}

export interface AnchorSet {
  /** A point on a bone of an actor: 16 bytes each (the loader divides the file size by 16). */
  anchors: { bone: number; pad: [number, number, number]; x: number; y: number; z: number }[];
}

export const anchorset: FormatModule<AnchorSet> = {
  id: 'anchorset',
  label: 'Bone anchor set',
  category: 'data',
  match(a, ex) {
    if (a.bank !== 0x09 || a.path?.length !== 2) return false;
    try {
      return isAnchorSet(ex.unpacked(a));
    } catch {
      return false;
    }
  },
  decode(b) {
    const anchors: AnchorSet['anchors'] = [];
    const n = b.length >> 4;
    let padded = false;
    for (let i = 0; i < n; i++) {
      const o = i * 16;
      if (b[o + 1] | b[o + 2] | b[o + 3]) padded = true;
      anchors.push({ bone: b[o], pad: [b[o + 1], b[o + 2], b[o + 3]], x: f32(b, o + 4), y: f32(b, o + 8), z: f32(b, o + 12) });
    }
    return {
      value: { anchors },
      covered: [{ start: 0, end: n * 16 }],
      warnings: padded ? ['bytes 1-3 of an anchor record are not zero'] : undefined,
    };
  },
};

