// Worker side of the run-time state (src/runtime/): collects what the ported game logic needs for a
// decoded model (texture tables, model definition, level header and light zones), resolves every
// runtime texture slot to the texture the game binds in its default state, and decodes the slot
// images with each texture the slot can hold. docs/formats/runtime.md.

import type { Explorer } from '../../core/explorer.ts';
import type { DlResult } from '../../n64/dl.ts';
import { romTextureProvider, type DecodedImage } from '../../n64/texprovider.ts';
import { attachSeg6, cutsceneAttachTextures, HELD_PROP_MODELS, tedizHeldPropTextures } from '../../runtime/attach.ts';
import { anyEyeCodeChoice, expressionName, faceCandidates, type FaceDef } from '../../runtime/face.ts';
import { initialLevelState, levelBindings, levelCandidates, levelProgram, levelScrollCalls, readLevelHeader, scrollTexture, setupRoutine, type LevelHeaderInfo } from '../../runtime/level.ts';
import { levelLightSetup, defaultLightSetup } from '../../runtime/lights.ts';
import { levelLightContext } from './lightcontext.ts';
import { GameRandom } from '../../runtime/random.ts';
import { RENDER_MODE_CHOICES, type DrawKind } from '../../runtime/rendermode.ts';
import type { ModelRuntime, RuntimeSlotInfo, ScrollTarget, SlotChoice, SlotVariant } from '../../runtime/model.ts';
import { readGameTables, textureWord, type GameTables } from '../../runtime/tables.ts';
import { findTexAnim, stepTexAnim } from '../../runtime/objects.ts';
import { US_SYMBOLS } from '../../gen/symbols.us.ts';
import type { ModelTexture } from './common.ts';

const tablesCache = new WeakMap<Explorer, GameTables>();
/** The .data tables of the loaded ROM (cached per Explorer). */
export function gameTables(ex: Explorer): GameTables {
  let t = tablesCache.get(ex);
  if (!t) {
    t = readGameTables(ex.game, ex.version);
    tablesCache.set(ex, t);
  }
  return t;
}

const poolBytes = (ex: Explorer, id: number): Uint8Array | undefined => {
  const a = ex.asset(`tex/${id}`);
  if (!a) return undefined;
  try {
    return ex.unpacked(a);
  } catch {
    return undefined;
  }
};

/** The level header of level `id` (bank 0x15, entry 0), if the ROM has one. */
export function levelHeader(ex: Explorer, id: number): LevelHeaderInfo | undefined {
  const a = ex.retailAsset([0x15, id, 0]);
  if (!a) return undefined;
  try {
    return readLevelHeader(ex.unpacked(a));
  } catch {
    return undefined;
  }
}

/** The level's TriggerZone table (bank 0x0C, entry 5). src: src/game/Env/ZoneBounds/zonebounds.c (rom_loadPathTo(&zones, 3, 0xC, level, 5)) */
function levelZones(ex: Explorer, id: number): Uint8Array | undefined {
  const a = ex.retailAsset([0x0c, id, 5]);
  if (!a) return undefined;
  try {
    return ex.unpacked(a);
  } catch {
    return undefined;
  }
}

/**
 * Decodes each slot image with each texture its slot can hold, and replaces the decoded images of the
 * run with the slots' default textures. Marks the interpreter's slots resolved where a texture is known.
 */
function finishSlots(ex: Explorer, mesh: DlResult, images: (DecodedImage | null)[], slots: RuntimeSlotInfo[]): SlotVariant[] {
  const bySeg = new Map(slots.map((s) => [s.segment, s]));
  const bound = (seg: number, override?: { seg: number; tex: number }) =>
    override && (override.seg === seg || bySeg.get(seg)?.linked === override.seg) ? override.tex : bySeg.get(seg)?.texture;
  const decode = (i: number, override?: { seg: number; tex: number }) => {
    const provider = romTextureProvider((ref) => {
      if (ref.kind === 'pool') return poolBytes(ex, ref.id);
      if (ref.kind !== 'slot') return undefined;
      const tex = bound(ref.id, override);
      if (tex === undefined) return undefined;
      const b = poolBytes(ex, tex);
      const pal = bySeg.get(ref.id)?.palette;
      // A segment bound to a texture's palette points at its last 0x200 (or 0x20) bytes.
      return b && pal ? b.subarray(Math.max(0, b.length - (pal === 256 ? 0x200 : 0x20))) : b;
    });
    try {
      return provider.decode(mesh.images[i]) ?? null;
    } catch {
      return null;
    }
  };
  const variants: SlotVariant[] = [];
  mesh.images.forEach((img, i) => {
    if (img.ref.kind !== 'slot') return;
    const seg = img.ref.id;
    const slot = bySeg.get(seg);
    images[i] = slot?.texture !== undefined ? decode(i) : null;
    const seen = new Set<number>();
    for (const c of slot?.choices ?? []) {
      if (c.texture === undefined || seen.has(c.texture)) continue;
      seen.add(c.texture);
      variants.push({ image: i, segment: seg, texture: c.texture, decoded: c.texture === slot!.texture ? images[i] : decode(i, { seg, tex: c.texture }) });
    }
  });
  for (const s of mesh.slots) {
    const info = bySeg.get(s.segment);
    if (!info || (s.use !== 'texture' && s.use !== 'palette')) continue;
    s.resolved = info.texture !== undefined;
    s.name = info.name;
    s.note = info.note;
  }
  return variants;
}

/** Slots the display lists use, as texture or palette, by segment. */
const usedTextureSegments = (mesh: DlResult) => new Set(mesh.slots.filter((s) => s.use === 'texture' || s.use === 'palette').map((s) => s.segment));

/** Materials drawn by each part label. */
function materialParts(mesh: DlResult): Map<number, Set<number>> {
  const m = new Map<number, Set<number>>();
  for (const g of mesh.groups) {
    let s = m.get(g.material);
    if (!s) m.set(g.material, (s = new Set()));
    s.add(g.part);
  }
  return m;
}

/** Look targets: tiles 4 and 5 sized by actor_setTextureScroll. */
function lookTargets(mesh: DlResult): ScrollTarget[] {
  const out: ScrollTarget[] = [];
  mesh.materials.forEach((m, i) => {
    if (!m.texture.on) return;
    m.tiles.forEach((t, k) => {
      const tileNo = (m.texture.tile + k) & 7;
      if (t.sizeFromState && (tileNo === 4 || tileNo === 5)) out.push({ kind: 'look', material: i, tile: k as 0 | 1, tileNo, file: { uls: t.uls, ult: t.ult } });
    });
  });
  return out;
}

export interface CharacterRuntimeInput {
  modelId: number;
  textures: ModelTexture[];
  def?: FaceDef & { headYaw: [number, number]; headPitch: [number, number] };
  lookIndex?: number;
}

/** Characters (bank 01): eyes, swap textures and the eye tile sizes. */
export function characterRuntime(ex: Explorer, mesh: DlResult, images: (DecodedImage | null)[], inp: CharacterRuntimeInput): ModelRuntime {
  const tables = gameTables(ex);
  const tex = (i: number) => inp.textures[i]?.id;
  const slots: RuntimeSlotInfo[] = [];
  const used = usedTextureSegments(mesh);
  const bind = 'src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures';
  let face: ModelRuntime['face'];
  if (inp.def) {
    const d = inp.def;
    const cand = faceCandidates(d, inp.textures.length);
    // The entries no eye state or expression picks: only a cutscene's eye event reaches them.
    const picked = faceCandidates(d).eye;
    const choice = (i: number, from: string): SlotChoice => ({ texture: tex(i), from });
    const eye = (k: 0 | 1, seg: number) =>
      slots.push({
        segment: seg, name: `eye texture ${k}`, source: 'game', texture: tex(d.eyeTextures[k][0]),
        note: `${bind}: ModelDef.texture[${k}][eye state] (open, half, closed: entries ${d.eyeTextures[k].join(', ')}), or the texture table entry of an eye code (an expression's, or a cutscene's eye event)`,
        choices: [...cand.eye[k]].map((i) => choice(i, picked[k].has(i) ? `texture table ${i}` : anyEyeCodeChoice(i))),
      });
    const swap = (k: 0 | 1, seg: number) =>
      slots.push({
        segment: seg, name: `swap texture ${k}`, source: 'game', texture: tex(d.swapTextureDefault[k]),
        note: `${bind}: Actor.swapTexture[${k}], ModelDef.swapTextureDefault[${k}] (entry ${d.swapTextureDefault[k]}) until an expression sets it (face_applyExpression)`,
        choices: [...cand.swap[k]].map((i) => choice(i, `texture table ${i}`)),
      });
    eye(0, 6);
    eye(1, 7);
    swap(0, 10);
    swap(1, 11);
    face = { ...d, textureIds: inp.textures.map((t) => t.id), names: d.expressions.map((_, i) => expressionName(d, i)) };
  } else {
    for (const seg of [6, 7, 10, 11]) if (used.has(seg)) slots.push({ segment: seg, name: `segment ${seg}`, source: 'none', note: 'the model has no model definition (bank 0x11)', choices: [] });
  }
  const variants = finishSlots(ex, mesh, images, slots);
  const look = inp.def && inp.lookIndex !== undefined && inp.textures[inp.lookIndex] ? { limits: { headYaw: inp.def.headYaw, headPitch: inp.def.headPitch }, texture: inp.textures[inp.lookIndex] } : undefined;
  return {
    draw: 'actor', slots: slots.filter((s) => used.has(s.segment)), variants, face, look,
    scrolls: look ? lookTargets(mesh) : [],
    renderModes: { choices: RENDER_MODE_CHOICES.actor, initial: 'gModelOpaRenderModes' },
    lights: defaultLightSetup(), tables,
  };
}

/** Attachments (bank 09): segment 6 from the attachment's hook; segment 7 only from cutscenes. */
export function attachmentRuntime(ex: Explorer, mesh: DlResult, images: (DecodedImage | null)[], model: number): ModelRuntime {
  const tables = gameTables(ex);
  const used = usedTextureSegments(mesh);
  const slots: RuntimeSlotInfo[] = [];
  const draw = 'src/game/Attach/Attachment/attachment.c:attach_draw';
  const seq = cutsceneAttachTextures(tables);
  const held = HELD_PROP_MODELS.has(model) ? tedizHeldPropTextures(tables) : [];
  for (const seg of [6, 7]) {
    if (!used.has(seg)) continue;
    const a = seg === 6 ? attachSeg6(model, tables) : undefined;
    if (a && a.texture !== undefined) {
      slots.push({ segment: seg, name: `attachment texture (segment ${seg})`, source: a.note.includes('gameplay default') ? 'default' : 'game', texture: a.texture, note: `${draw}: seg6Id = ${a.from} (${a.note})`, choices: [{ texture: a.texture, from: a.from, when: 'first draw' }, ...a.others, ...seq] });
      continue;
    }
    const others = [...(seg === 6 ? held : []), ...seq];
    // Without an id the segment keeps what the last drawn actor bound (its eye or swap textures):
    // indeterminate here. The first choice stands in, labelled.
    const pick = others.find((c) => c.texture !== undefined);
    slots.push({
      segment: seg, name: `attachment texture (segment ${seg})`, source: pick ? 'default' : 'none', texture: pick?.texture,
      note: pick
        ? `${draw}: seg${seg}Id is 0 outside ${held.length && seg === 6 ? 'a Tediz owner (attach_hookHeldProp) and ' : ''}cutscenes, so the segment keeps an earlier draw's texture; shown: ${pick.from} (${pick.when})`
        : `${draw}: seg${seg}Id is 0, so the segment keeps an earlier draw's texture`,
      choices: others,
    });
  }
  // attach_draw binds no other texture segment: attachments are drawn after the actors
  // (src/game/Actor/ObjectUpdate/objectupdate.c), so they see the last actor's eye and swap textures.
  for (const seg of [...used].sort((x, y) => x - y)) {
    if (seg === 6 || seg === 7) continue;
    slots.push({ segment: seg, name: `segment ${seg}`, source: 'none', note: `${draw} does not bind segment ${seg}: it keeps the last drawn actor's binding (actor_bindSwapTextures)`, choices: [] });
  }
  const variants = finishSlots(ex, mesh, images, slots);
  return {
    draw: 'actor', slots, variants, scrolls: [],
    // attach_draw picks by alpha only: it never binds gModelShadowRenderModes (src: attachment.c:attach_draw).
    renderModes: { choices: RENDER_MODE_CHOICES.actor.filter((t) => t !== 'gModelShadowRenderModes'), initial: 'gModelOpaRenderModes' },
    lights: defaultLightSetup(), tables,
  };
}

/**
 * Bank 03 objects and bank 09 effect models. The textures world objects bind come from their
 * behaviour, which the level's spawn data picks; only model 0xC has a fixed one.
 * src: src/game/Effects/ZonePairEmitter/zonepairemitter.c:effect_updateTumblingProp ((modelId & ~0x8000) == 0xC:
 *      gTumblingPropTexIds[touch.i.a][0] on segment 4 with its palette on 5, [1] on 6 with its palette on 7)
 */
export function assetRuntime(ex: Explorer, mesh: DlResult, images: (DecodedImage | null)[], bank: number, index: number): ModelRuntime {
  const tables = gameTables(ex);
  const used = usedTextureSegments(mesh);
  const slots: RuntimeSlotInfo[] = [];
  const world = bank === 0x03;
  const tumble = world && index === 0xc;
  const d204 = (r: number, c: number) => textureWord(tables, US_SYMBOLS.gTumblingPropTexIds + (r * 2 + c) * 4);
  for (const seg of [...used].sort((a, b) => a - b)) {
    if (tumble && seg >= 4 && seg <= 7) {
      const col = seg < 6 ? 0 : 1;
      const tex = d204(0, col);
      slots.push({
        segment: seg, name: `tumbling prop ${seg & 1 ? 'palette' : 'texture'} (segment ${seg})`, source: 'default', texture: tex, palette: seg & 1 ? 256 : undefined, linked: seg & 1 ? seg - 1 : undefined,
        note: `zonepairemitter.c:effect_updateTumblingProp: gTumblingPropTexIds[touch.i.a][${col}]${seg & 1 ? ', its last 0x200 bytes' : ''}; touch.i.a is 0 (the only value the C writes, killrespawn.c)`,
        choices: [0, 1].map((r) => ({ texture: d204(r, col), from: `gTumblingPropTexIds[${r}][${col}]`, when: r ? 'touch.i.a == 1 (no C writer)' : 'touch.i.a == 0' })),
      });
      continue;
    }
    slots.push({
      segment: seg, name: `segment ${seg}`, source: 'none',
      note: world
        ? 'world objects: texture_emitBindings (src/game/Texture/TextureLoad/textureload.c) binds what the behaviour adds (textureanim.c, pendulum.c); the behaviour comes from the level spawn data, or the segment keeps the level bind'
        : 'bank 9 effect and HUD models: bound from particle parameters (src/game/Particle/ModelParticle/modelparticle.c, segment and segment + 1 for the palette) or by the HUD (src/game/Hud/HudOverlay/hudoverlay.c segments 6, 7; src/game/Hud/PlayerOverlay/playeroverlay.c 6, 7, 10, 11); not ported',
      choices: [],
    });
  }
  const variants = finishSlots(ex, mesh, images, slots);
  return {
    draw: world ? 'worldObject' : 'effect', slots, variants, scrolls: [],
    renderModes: { choices: RENDER_MODE_CHOICES[world ? 'worldObject' : 'effect'], initial: world ? 'gWorldObjectOpaRenderModes' : 'gEffectOpaRenderModes' },
    lights: defaultLightSetup(), tables,
  };
}

/** Level geometry (bank 04): the per-level bind functions, texture scrolls, tint, fog and lights. */
export function levelRuntime(ex: Explorer, mesh: DlResult, images: (DecodedImage | null)[], levelId: number): ModelRuntime {
  const tables = gameTables(ex);
  const header = levelHeader(ex, levelId);
  const used = usedTextureSegments(mesh);
  const program = levelProgram(levelId);
  const rng = new GameRandom(tables.seed ?? 1n);
  const state = initialLevelState(levelId, rng);
  const now = levelBindings(levelId, state, tables);
  const cands = levelCandidates(levelId, tables);
  const fnName: Record<string, string> = {
    bounceRecords: 'src/game/Effects/BounceRecords/bouncerecords.c:effect_bindBounceRecordFrames',
    flagLights: 'src/game/Effects/FlagLights/flaglights.c:effect_bindFlagLightTextures',
    materialScroll: 'src/game/Effects/MaterialScroll/materialscroll.c:effect_bindMaterialTextures',
    animatedTextures: 'src/game/Effects/TintedObject/tintedobject.c:effect_bindAnimatedTextures',
  };
  // Which object models (parts 4 and up) read each slot segment.
  const segParts = new Map<number, Set<number>>();
  for (const g of mesh.groups) {
    for (const t of mesh.materials[g.material].tiles) {
      const img = t.image >= 0 ? mesh.images[t.image] : undefined;
      for (const r of [img?.ref, img?.tlut?.ref]) {
        if (r?.kind !== 'slot') continue;
        const set = segParts.get(r.id) ?? new Set<number>();
        set.add(g.part);
        segParts.set(r.id, set);
      }
    }
  }
  // Object models with a texture animation (prop_animateTexture: segment 4, the palette of the same
  // texture on 5). The first such object stands for all: the slot map is per file.
  const animPart = [...(segParts.get(4) ?? [])].filter((p) => p >= 4).sort((x, y) => x - y).find((p) => findTexAnim(levelId, p));
  const anim = animPart !== undefined ? findTexAnim(levelId, animPart) : undefined;
  const animIds = anim ? Array.from({ length: anim.frameCount }, (_, i) => textureWord(tables, anim.frames + i * 4)) : [];
  const animFirst = anim ? stepTexAnim(anim, { tick: 0, direction: 0 }).frame : 0;
  const tumble = !anim && (segParts.get(4)?.has(0xc) || segParts.get(6)?.has(0xc));
  const d204 = (r: number, c: number) => textureWord(tables, US_SYMBOLS.gTumblingPropTexIds + (r * 2 + c) * 4);
  const slots: RuntimeSlotInfo[] = [];
  for (const seg of [...used].sort((a, b) => a - b)) {
    const b = now[seg];
    if (!b && anim && (seg === 4 || seg === 5)) {
      slots.push({
        segment: seg, name: `object texture ${seg === 5 ? 'palette ' : ''}(segment ${seg})`, source: 'game', texture: animIds[animFirst], palette: seg === 5 ? 16 : undefined, linked: seg === 5 ? 4 : undefined,
        note: `src/game/Prop/TextureAnim/textureanim.c:prop_animateTexture: gTexAnims (${anim.framesName}, ${anim.frameCount} frames, ${anim.ticksPerFrame} per frame${anim.pingPong ? ', back and forth' : ''}) for object model ${animPart}${seg === 5 ? '; segment 5 is the 16-colour palette at the end of the same texture' : ''}. Per object: other objects of the level may run another row`,
        choices: animIds.map((t, i) => ({ texture: t, from: `${anim.framesName}[${i}]` })),
      });
      continue;
    }
    if (!b && tumble && seg >= 4 && seg <= 7) {
      const col = seg < 6 ? 0 : 1;
      slots.push({
        segment: seg, name: `tumbling prop ${seg & 1 ? 'palette' : 'texture'} (segment ${seg})`, source: 'default', texture: d204(0, col), palette: seg & 1 ? 256 : undefined, linked: seg & 1 ? seg - 1 : undefined,
        note: `src/game/Effects/ZonePairEmitter/zonepairemitter.c:effect_updateTumblingProp (level model 0xC): gTumblingPropTexIds[touch.i.a][${col}]${seg & 1 ? ', its last 0x200 bytes' : ''}; touch.i.a is 0, the only value the C writes (killrespawn.c)`,
        choices: [0, 1].map((r) => ({ texture: d204(r, col), from: `gTumblingPropTexIds[${r}][${col}]`, when: r ? 'touch.i.a == 1 (no C writer)' : 'touch.i.a == 0' })),
      });
      continue;
    }
    if (b && b.texture !== undefined) {
      const live = program === 'materialScroll' ? ' (zones inactive: gameplay state)' : program === 'bounceRecords' ? ' (the records start at frame 0)' : '';
      slots.push({
        segment: seg, name: `level texture segment ${seg}`, source: program === 'materialScroll' ? 'default' : 'game', texture: b.texture,
        note: `${fnName[program]}: ${b.from}${live}`,
        choices: cands[seg] ?? [],
      });
      continue;
    }
    slots.push({
      segment: seg, name: `level texture segment ${seg}`, source: 'none',
      note: program === 'none'
        ? 'src/game/View/Projection/projection.c:view_buildWorldDisplayList binds nothing here for this level: the segment keeps an earlier draw\'s texture'
        : `${fnName[program] ?? program} does not bind this segment`,
      choices: [],
    });
  }
  const variants = finishSlots(ex, mesh, images, slots);

  // Texture scrolls registered by the setup routine, on level display lists 0 and 1.
  const scrolls: ScrollTarget[] = [];
  const parts = materialParts(mesh);
  const calls = header ? levelScrollCalls(header.setupCallback) : [];
  mesh.materials.forEach((m, i) => {
    if (!m.texture.on) return;
    const ps = parts.get(i) ?? new Set();
    for (const c of calls) {
      if (!ps.has(c.which)) continue;
      const id = scrollTexture(c, tables);
      if (id === undefined) continue;
      const img0 = m.tiles[0].image >= 0 ? mesh.images[m.tiles[0].image] : undefined;
      if (!img0 || img0.ref.kind !== 'pool' || img0.ref.id !== id || img0.ref.palette || img0.ref.offset) continue;
      m.tiles.forEach((t, k) => {
        const img = t.image >= 0 ? mesh.images[t.image] : undefined;
        if (!img || img.ref.kind !== 'pool' || img.ref.id !== id || img.ref.palette) return;
        const rect = (x: typeof t) => ({ uls: x.uls, ult: x.ult, lrs: x.lrs, lrt: x.lrt });
        // The second tile of a mip-mapped texture is level 1 of the same TexScroll: half the position of the first
        // tile's scroll, which has the first tile's size as its period (flamethrower_updateTexScrolls).
        const mip = k && m.texture.level > 0 ? 1 : 0;
        // Without mip levels the scroll has one G_SETTILESIZE, the first tile's (flamethrower_findTileSizeCmd counts
        // the tile commands that follow the G_SETTIMG: one, in every such material of the 13 US levels with
        // scrolls). The second tile is then what an earlier material left, and the game does not move it: the
        // captured frame of LEVEL_THE_WINDMILL has its file values.
        if (k && !mip) return;
        scrolls.push({ kind: 'texScroll', material: i, tile: k as 0 | 1, mip, file: rect(t), base: mip ? rect(m.tiles[0]) : undefined, doubled: !!c.doubled, speedS: c.speedS, speedT: c.speedT, src: `${c.src}:${c.fn}` });
      });
      break;
    }
    // Poo Boss: tiles 0 and 1 keep the sizes effect_setScrolledTileSizes sets, where the lists do not size them.
    if (program === 'tileScroll' && (ps.has(0) || ps.has(1)))
      m.tiles.forEach((t, k) => {
        const tileNo = (m.texture.tile + k) & 7;
        if (t.sizeFromState && tileNo <= 1) scrolls.push({ kind: 'levelTile', material: i, tile: k as 0 | 1, tileNo, file: { uls: t.uls, ult: t.ult } });
      });
    // Harbour: the G_SETTILESIZE after each segment 2-4 G_SETTIMG of list 0.
    const img0 = m.tiles[0].image >= 0 ? mesh.images[m.tiles[0].image] : undefined;
    if (program === 'materialScroll' && ps.has(0) && img0?.ref.kind === 'slot' && img0.ref.id >= 2 && img0.ref.id <= 4 && !img0.ref.offset)
      scrolls.push({ kind: 'material', material: i, tile: 0, segment: img0.ref.id, file: { uls: m.tiles[0].uls, ult: m.tiles[0].ult } });
  });
  const lights = levelLightSetup(levelZones(ex, levelId), setupRoutine(header?.setupCallback), levelLightContext(ex, levelId));
  return {
    draw: 'level', slots, variants, level: { levelId, header, objectAnim: anim ? { row: anim, ids: animIds } : undefined }, scrolls,
    renderModes: { choices: [], initial: '' },
    lights, tables, tintPreset: header?.tintPreset,
    fog: header ? { on: header.fogEnd !== 0, colour: [header.fogColour[0], header.fogColour[1], header.fogColour[2]] } : undefined,
  };
}

/** Links to the textures the runtime slots can hold. */
export function runtimeLinks(ex: Explorer, rt: ModelRuntime | undefined, known: Set<string>): { id: string; rel: string }[] {
  const out: { id: string; rel: string }[] = [];
  for (const s of rt?.slots ?? []) {
    for (const t of [s.texture, ...s.choices.map((c) => c.texture)]) {
      const id = `tex/${t}`;
      if (t === undefined || known.has(id) || !ex.asset(id)) continue;
      known.add(id);
      out.push({ id, rel: `texture (segment ${s.segment}, run time)` });
    }
  }
  return out;
}

export type { DrawKind };
