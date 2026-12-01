// Bank 0x01: character models, indexed by enum CharacterType. docs/formats/models.md is the spec.
//
// src: src/game/Model/ModelLoad/modelload.c:model_load (ModelHeader: seven (offset, size) sections)
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel (how the display lists are drawn)

import type { Decoded } from '../../core/asset.ts';
import { s8, s16, s32, u16, u32, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import type { Mat4, Segment } from '../../n64/dl.ts';
import { GM } from '../../n64/gbi.ts';
import { characterAnims, characterGltfClips, characterMorphs, morphGroupOf } from '../anim/character.ts';
import { VTX_MORPH_GROUPS } from '../anim/morph.ts';
import { decodeModelDef } from '../modeldef/index.ts';
import { modelGlb } from '../../render/gltf.ts';
import { characterPartsGlb } from '../partsets/export.ts';
import type { FaceDef } from '../../runtime/face.ts';
import { eyeTileSizes, headTurn, lookTextureIndex } from '../../runtime/look.ts';
import { characterRuntime, runtimeLinks, type CharacterRuntimeInput } from './runtime.ts';
import {
  ACTOR_STATE,
  classifyRest,
  readBones,
  readSections,
  renderModeSegment,
  runDisplayLists,
  trianglesByPart,
  type DecodedModel,
  type ModelPart,
  type ModelSectionInfo,
  type ModelTexture,
  type RunList,
  type Section,
} from './common.ts';

const HEADER_SIZE = 0x38;
/** Part labels of the shadow display lists start here. */
export const SHADOW_PART = 100;

const SECTION_NAMES: [string, string][] = [
  ['vtxIndices', 'first vertex of each vertex group (s32 each), for vertex morphs and UV animation'],
  ['dlists', 'display list offsets, one per model part'],
  ['bones', '16-byte bone records'],
  ['textures', 'ObjTexture records (12 bytes): the textures the model can bind'],
  ['normals', 'vertex normals: x and y, 2 bytes per vertex cache slot (ModelHeader.normals)'],
  ['dlists2', 'shadow display list offsets, one per part (ModelHeader.shadowDlists)'],
  ['levelChannels', 'bone channel numbers for model_getLevelChannel (u8 each)'],
];

/** The model definition (bank 0x11) as the face code reads it, with the head turn limits. */
function readFaceDef(ex: Explorer, index: number): { def?: CharacterRuntimeInput['def']; id?: string } {
  const a = ex.retailAsset([0x11, index]);
  if (!a) return {};
  const id = a.id;
  try {
    const b = ex.unpacked(a);
    const d = decodeModelDef(b).value;
    const o = readSections(b, 0, 2)[0].offset;
    const face: FaceDef = {
      model: index,
      eyeTextures: [d.eyeTextures[0].slice(), d.eyeTextures[1].slice()],
      swapTextureDefault: [d.swapDefaults[0], d.swapDefaults[1]],
      expressions: d.expressions.map((e) => ({ eyeCode: [e.eyeCode[0], e.eyeCode[1]], morphTarget: e.morphTarget, morphDuration: e.morphDuration, action: e.action, swapTexture: [e.swapTexture[0], e.swapTexture[1]] })),
    };
    // src: include/structs.h:ModelDef (headYaw at 0x2C, headPitch at 0x2E, s8 each)
    return { def: { ...face, headYaw: [s8(b, o + 0x2c), s8(b, o + 0x2d)], headPitch: [s8(b, o + 0x2e), s8(b, o + 0x2f)] }, id };
  } catch {
    return { id };
  }
}

/** The seven sections of a ModelHeader, by name. src: modelload.c:model_load */
export interface CharacterModelSections {
  vtxIndices: Section;
  dlists: Section;
  bones: Section;
  textures: Section;
  normals: Section;
  dlists2: Section;
  levelChannels: Section;
}

/** The section table of a character model file (ModelHeader). */
export function characterModelSections(b: Uint8Array): CharacterModelSections {
  const [vtxIndices, dlists, bones, textures, normals, dlists2, levelChannels] = readSections(b, 0, 7);
  return { vtxIndices, dlists, bones, textures, normals, dlists2, levelChannels };
}

/**
 * The vertex array of a character model: the Vtx records from the header up to the next section present
 * (gModelVertexCounts), and the vtxIndices table (gModelVtxIndices: the first vertex of each vertex group, which the
 * vertex morphs and UV animation index by). `end` is 0 when the model has no display list table.
 * src: modelload.c:model_load
 */
export function characterVertices(b: Uint8Array, sec = characterModelSections(b)): { end: number; count: number; vtxIndices: number[] } {
  const end = sec.vtxIndices.size ? sec.vtxIndices.offset : sec.dlists.offset;
  const count = end ? Math.floor((end - HEADER_SIZE) / 16) : 0;
  const vtxIndices: number[] = [];
  for (let i = 0; i + 4 <= sec.vtxIndices.size; i += 4) vtxIndices.push(s32(b, sec.vtxIndices.offset + i));
  return { end, count, vtxIndices };
}

/** Vtx.ob (s16 x, y, z) of the first `count` vertices of a character model, as stored. */
export function characterVertexPositions(b: Uint8Array, count: number): Int16Array {
  const positions = new Int16Array(count * 3);
  for (let i = 0; i < count; i++) for (let k = 0; k < 3; k++) positions[i * 3 + k] = s16(b, HEADER_SIZE + i * 16 + k * 2);
  return positions;
}

/**
 * `pose`: bone matrices to draw the model with instead of the bind pose, by matrix slot (what the game
 * binds to segment 3: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel). The decoded vertices
 * are then in the space those matrices map to.
 */
export function decodeCharacterModel(b: Uint8Array, index: number, ex: Explorer, pose?: (Mat4 | undefined)[]): Decoded<DecodedModel> {
  const warnings: string[] = [];
  const named = characterModelSections(b);
  const { vtxIndices, dlists, bones: bonesSec, textures: texturesSec, dlists2, levelChannels: channels } = named;
  const sec = [vtxIndices, dlists, bonesSec, texturesSec, named.normals, dlists2, channels];
  const covered: Range[] = [{ start: 0, end: HEADER_SIZE }];
  const sections: ModelSectionInfo[] = sec.map((s, i) => ({ name: SECTION_NAMES[i][0], offset: s.offset, size: s.size, note: SECTION_NAMES[i][1] }));

  // The vertices run from the header to the next section present.
  // src: modelload.c:model_load (gModelVertexCounts)
  const vtx = characterVertices(b, named);
  const vend = vtx.end;
  if (!vend) throw new Error('model has no display list table');
  const vertexCount = vtx.count;
  covered.push({ start: HEADER_SIZE, end: HEADER_SIZE + vertexCount * 16 });
  sections.unshift({ name: 'vertices', offset: HEADER_SIZE, size: vend - HEADER_SIZE, note: `${vertexCount} Vtx (16 bytes each)` });

  const groups = vtx.vtxIndices;
  covered.push({ start: vtxIndices.offset, end: vtxIndices.offset + groups.length * 4 });

  const dlOffsets: number[] = [];
  for (let i = 0; i + 4 <= dlists.size; i += 4) dlOffsets.push(u32(b, dlists.offset + i));
  covered.push({ start: dlists.offset, end: dlists.offset + dlOffsets.length * 4 });
  const shadowOffsets: number[] = [];
  for (let i = 0; i + 4 <= dlists2.size; i += 4) shadowOffsets.push(u32(b, dlists2.offset + i));
  covered.push({ start: dlists2.offset, end: dlists2.offset + shadowOffsets.length * 4 });

  const { bones, matrices } = readBones(b, bonesSec.offset, bonesSec.size);
  covered.push({ start: bonesSec.offset, end: bonesSec.offset + bones.length * 16 });

  const textures: ModelTexture[] = [];
  for (let i = 0; i + 12 <= texturesSec.size; i += 12) {
    const o = texturesSec.offset + i;
    textures.push({ addr: u32(b, o), id: s32(b, o + 4), width: u16(b, o + 8), height: u16(b, o + 10) });
  }
  covered.push({ start: texturesSec.offset, end: texturesSec.offset + textures.length * 12 });

  const channelList = Array.from(b.subarray(channels.offset, channels.offset + channels.size));
  covered.push({ start: channels.offset, end: channels.offset + channels.size });

  const faceDef = readFaceDef(ex, index);
  const slots = { def: faceDef.id };
  const file: Segment = { kind: 'data', bytes: b, base: 0, label: 'file', track: true };
  const texSlot = (slot: string, texture: number | undefined, note: string): Segment => ({ kind: 'texture', slot, texture, note });
  const segments: (Segment | undefined)[] = [];
  segments[0] = file;
  // src: actor_emitModel: gSPSegment(1, actor->modelData - 0x38), the actor's copy of the file. The
  // file's own vertices stand in for it.
  segments[1] = file;
  segments[3] = pose ? { kind: 'matrices', matrices: pose, label: 'bone matrices (posed)' } : { kind: 'matrices', matrices, label: 'bone matrices (bind pose)' };
  // The textures are resolved after the run by the face code (src/runtime/face.ts, characterRuntime).
  const bind = 'src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures';
  segments[6] = texSlot('eye texture 0', undefined, bind);
  segments[7] = texSlot('eye texture 1', undefined, bind);
  segments[10] = texSlot('swap texture 0', undefined, bind);
  segments[11] = texSlot('swap texture 1', undefined, bind);
  segments[8] = renderModeSegment('gModelOpaRenderModes');
  // Tiles 4 and 5 (the eyes) get their size from the head turn before the display lists run.
  // src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_setTextureScroll (head turned straight ahead)
  const lookIndex = lookTextureIndex(index);
  const lookTex = lookIndex !== undefined ? textures[lookIndex] : undefined;
  const initial = faceDef.def && lookTex ? { ...ACTOR_STATE, tileSizes: eyeTileSizes(lookTex, headTurn(faceDef.def, 0, 0)) } : ACTOR_STATE;

  const lists: RunList[] = [];
  const parts: ModelPart[] = [];
  dlOffsets.forEach((o, i) => {
    if (!o) return;
    lists.push({ index: i, address: o });
    parts.push({ index: i, label: `Part ${i}`, offset: o, triangles: 0 });
  });
  // The shadow pass (draw mode 3) calls dlists2 with the gModelShadowRenderModes render modes and no lighting.
  // src: actor_emitModel (mode == 3), src/game/Shadow/RealTimeShadow/realtimeshadow.c
  shadowOffsets.forEach((o, i) => {
    if (!o) return;
    lists.push({
      index: SHADOW_PART + i,
      address: o,
      reset: i === 0,
      segments: i === 0 ? { 8: renderModeSegment('gModelShadowRenderModes') } : undefined,
      initial: i === 0 ? { ...initial, geometryMode: ACTOR_STATE.geometryMode! & ~(GM.LIGHTING | GM.RARE_400000) } : undefined,
    });
    parts.push({ index: SHADOW_PART + i, label: `Shadow part ${i}`, offset: o, triangles: 0, hidden: true, note: 'drawn only into the real-time shadow' });
  });

  const run = runDisplayLists(ex, { segments, initial, lists });
  const runtime = characterRuntime(ex, run.mesh, run.images, { modelId: index, textures, def: faceDef.def, lookIndex: lookTex ? lookIndex : undefined });
  warnings.push(...run.warnings);
  const tris = trianglesByPart(run.mesh);
  const mg = morphGroupOf(index);
  let morph: DecodedModel['morph'];
  if (mg >= 0) {
    try {
      morph = { group: mg, keyframes: VTX_MORPH_GROUPS[mg].frameCount, targets: characterMorphs(ex, index, run.mesh) };
    } catch (e) {
      warnings.push(`vertex morphs: ${(e as Error).message}`);
    }
  }
  for (const p of parts) p.triangles = tris.get(p.index) ?? 0;
  covered.push(...(run.mesh.ranges.file ?? []));

  const rest = classifyRest(b, 0, b.length, covered);
  if (rest.unknown.length) {
    const n = rest.unknown.reduce((s, r) => s + r.end - r.start, 0);
    warnings.push(`${n} byte(s) in ${rest.unknown.length} range(s) are not read by any display list or table`);
  }

  const links = [...run.links];
  const known = new Set(links.map((l) => l.id));
  for (const t of textures) {
    const id = `tex/${t.id}`;
    if (!known.has(id) && ex.asset(id)) {
      known.add(id);
      links.push({ id, rel: 'texture (table)' });
    }
  }
  links.push(...runtimeLinks(ex, runtime, known));
  if (slots.def) links.push({ id: slots.def, rel: 'model definition' });

  return {
    value: {
      kind: 'character',
      mesh: run.mesh,
      images: run.images,
      parts,
      bones,
      textures,
      sections,
      fields: [
        { name: 'vertices', value: vertexCount },
        { name: 'vertex groups', value: groups.join(', ') || 'none', note: 'vtxIndices' },
        { name: 'parts', value: dlOffsets.length },
        { name: 'shadow parts', value: shadowOffsets.length },
        { name: 'bones', value: bones.length },
        { name: 'textures', value: textures.length },
        { name: 'level channels', value: channelList.join(', ') || 'none' },
      ],
      renderModeTables: ['gModelOpaRenderModes', 'gModelXluRenderModes'],
      def: slots.def,
      runtime,
      anims: bones.length ? characterAnims(ex, index, bones.length) : undefined,
      morph,
    },
    covered,
    padding: rest.padding,
    warnings: warnings.length ? warnings : undefined,
    links,
  };
}

export const model: FormatModule<DecodedModel> = {
  id: 'model',
  label: 'Character model',
  match: (a) => a.bank === 0x01 && a.path?.length === 2,
  decode: (b, a, ex) => decodeCharacterModel(b, a.path![1], ex),
  // The .glb writers are pure (src/render/gltf.ts), so they run here in the worker.
  exporters: [
    { id: 'glb', label: 'glTF (.glb, bind pose)', run: (v, a) => [{ name: `${glbName(a)}.glb`, mime: 'model/gltf-binary', data: modelGlb(v, glbName(a)) }] },
    {
      id: 'glb-anim',
      label: 'glTF with animations and morphs (.glb)',
      run: (v, a, ex) => {
        const { clips, list } = characterGltfClips(ex, a.path![1], v.bones);
        const morphs = v.morph?.targets ?? [];
        const extras = { animTable: list.table ?? null, animGroupLeader: list.leader, clipBank: list.clipBank, skippedAnims: list.skipped, fps: 30 };
        return [{ name: `${glbName(a)}_anims.glb`, mime: 'model/gltf-binary', data: modelGlb(v, glbName(a), { animations: clips, morphs, extras }) }];
      },
    },
    {
      // The parts as child nodes of their joints (formats/partsets/export.ts): every set the ROM gives the model.
      id: 'glb-parts',
      label: 'glTF with its part sets (.glb, bind pose)',
      run: (v, a, ex) => characterPartsGlb(ex, v, a.path![1], glbName(a)),
    },
  ],
};

const glbName = (a: { name?: string; id: string }) => (a.name ?? a.id).replace(/[^A-Za-z0-9._-]+/g, '_');
