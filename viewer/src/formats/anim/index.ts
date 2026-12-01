// Animation formats: clips (banks 02 and 0A), model animation tables (bank 0F) and vertex morphs (bank 13).
// See docs/formats/anim.md.

import type { Asset, Decoded } from '../../core/asset.ts';
import { prettyEnum } from '../../core/banks.ts';
import { isFill, type Range } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { CHARACTER_TYPE } from '../../gen/names.ts';
import { ANIM_STATE_PROCS, HIT_REACTION_PROCS, OBJ_SCRIPT_HANDLERS, TIMED_EVENT_PROCS } from '../../gen/procs.ts';
import type { Bone } from './eval.ts';
import { clipJson, clipGltf } from './export.ts';
import { frameCountFor, framesLayout, parseAnimHeader, readRawFrame, type AnimHeader } from './header.ts';
import { instanceModels } from './instance.ts';
import { decodeMorph, modelVertices, VTX_MORPH_GROUPS } from './morph.ts';
import { attachSkeleton, characterSkeleton } from './skeleton.ts';
import { sineTable } from './sine.ts';
import { decodeAnimTable, type AnimTable } from './table.ts';

/** gModelAnimGroups: models that share the anim table (and clip bank) of the first one, as the C writes them. */
// src: src/game/Model/ModelLoad/modelload.c:gModelAnimGroup0..4
const GROUP_NAMES: (string | number)[][] = [
  ['MODEL_CONKER', 'MODEL_CONKER_LOD1', 'MODEL_CONKER_LOD2', 'MODEL_CONKER_LOD3', 'MODEL_CONKER_LOD4',
    'MODEL_WEASEL_PATTERNED_SHIRT', 'MODEL_CONKER_MECH_SUIT', 'MODEL_UGA_BUGA_RED_TUNIC', 'MODEL_UGA_BUGA_SUNGLASSES',
    'MODEL_CONKER_MATRIX_OUTFIT', 'MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM', 'MODEL_VILLAGER_BROWN_HAT',
    'MODEL_VILLAGER_STRIPED_BONNET', 'MODEL_ZOMBIE_DARK_SUIT', 'MODEL_ZOMBIE_PURPLE_DRESS',
    'MODEL_SHC_SERGEANT_VARIANT', 'MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT',
    'MODEL_GREGG_THE_GRIM_REAPER_HOODED', 'MODEL_TEDIZ_VARIANT_2', 'MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE'],
  ['MODEL_WOODEN_CRATE', 'MODEL_METAL_BOX', 'MODEL_GIANT_FEMALE_BOX'],
  ['MODEL_FIRE_IMP', 'MODEL_EXTINGUISHED_FIRE_IMP'],
  ['MODEL_TEDIZ', 'MODEL_TEDIZ_VARIANT_1', 'MODEL_TEDIZ_VARIANT_1', 'MODEL_TEDIZ_AMMUNITION_BELT', 'MODEL_TEDIZ_DOCTOR'],
  ['MODEL_WASP', 'MODEL_WASP_WAYNE', 'MODEL_LARGE_WASP', 'MODEL_THIN_WASP'],
];
/**
 * gCharacterTypeGroups: the rows player_getBaseCharacterType searches for Actor.baseCharacterType, the bank 02 index
 * an actor's clips come from (a different table from gModelAnimGroups, which picks the bank 0F anim table).
 */
// src: src/game/Player/SpawnPoint/spawnpoint.c:gCharacterTypeGroupConker..gCharacterTypeGroupWasp, gCharacterTypeGroupLengths
const CHARACTER_TYPE_GROUP_NAMES: (string | number)[][] = [
  ['MODEL_CONKER', 'MODEL_CONKER_LOD1', 'MODEL_CONKER_LOD2', 'MODEL_CONKER_LOD3', 'MODEL_CONKER_LOD4',
    'MODEL_WEASEL_PATTERNED_SHIRT', 'MODEL_TEDIZ_VARIANT_2', 'MODEL_SHC_SOLDIER_VARIANT', 'MODEL_CONKER_MECH_SUIT',
    'MODEL_UGA_BUGA_RED_TUNIC', 'MODEL_UGA_BUGA_SUNGLASSES', 'MODEL_CONKER_MATRIX_OUTFIT',
    'MODEL_WEASEL_BLACK_HELMET_AND_UNIFORM', 'MODEL_VILLAGER_BROWN_HAT', 'MODEL_VILLAGER_STRIPED_BONNET',
    'MODEL_ZOMBIE_DARK_SUIT', 'MODEL_ZOMBIE_PURPLE_DRESS', 'MODEL_SHC_SERGEANT_VARIANT',
    'MODEL_TEDIZ_BROAD_SHOULDERED_VARIANT', 'MODEL_GREGG_THE_GRIM_REAPER_HOODED', 'MODEL_GREGG_THE_GRIM_REAPER_WITHOUT_ROBE'],
  ['MODEL_TEDIZ', 'MODEL_TEDIZ_AMMUNITION_BELT', 'MODEL_TEDIZ_VARIANT_1', 'MODEL_TEDIZ_VARIANT_3', 'MODEL_TEDIZ_DOCTOR'],
  ['MODEL_FIRE_IMP', 'MODEL_EXTINGUISHED_FIRE_IMP'],
  ['MODEL_BAT_BROWN', 'MODEL_CONKER_BAT', 'MODEL_ENEMY_BAT'],
  ['MODEL_ROCKMAN', 'MODEL_ROCKMAN_BOW_TIE'],
  ['MODEL_RAPTOR', 'MODEL_RAPTOR_RED'],
  ['MODEL_WASP', 'MODEL_WASP_WAYNE', 'MODEL_LARGE_WASP', 'MODEL_THIN_WASP'],
];
const BY_NAME = new Map(Object.entries(CHARACTER_TYPE).map(([v, n]) => [n, Number(v)]));
const ids = (rows: (string | number)[][]): number[][] =>
  rows.map((g) =>
    g.map((n) => {
      if (typeof n === 'number') return n;
      const v = BY_NAME.get(n);
      if (v === undefined) throw new Error(`enum CharacterType has no ${n}`);
      return v;
    }),
  );
export const MODEL_ANIM_GROUPS: number[][] = ids(GROUP_NAMES);
export const CHARACTER_TYPE_GROUPS: number[][] = ids(CHARACTER_TYPE_GROUP_NAMES);

/** player_getBaseCharacterType: the first model of the gCharacterTypeGroups row that holds `id`, else `id`. */
export function baseCharacterType(id: number): number {
  return CHARACTER_TYPE_GROUPS.find((g) => g.includes(id))?.[0] ?? id;
}

/** The model ids whose anim table lives at this bank 0F / 02 index (the group leader and its members). */
export function groupOf(leader: number): number[] {
  return MODEL_ANIM_GROUPS.find((g) => g[0] === leader) ?? [leader];
}

const typeName = (t: number) => CHARACTER_TYPE[t] ?? `model 0x${t.toString(16).toUpperCase()}`;

// ---- clips -----------------------------------------------------------------------------------------------------

export interface ClipUse {
  /** Index in the model's anim table (the anim id the game plays). */
  anim: number;
  state: number;
  stateProc: string;
  events: { time: number; id: number; proc: string; parameter: number }[];
}

export interface AnimClipValue {
  role: 'header' | 'frames';
  /** 0x02 (actor clips, by CharacterType) or 0x0A (AnimInstance sets). */
  bank: number;
  /** The CharacterType (bank 02) or the animation set (bank 0A). */
  owner: number;
  ownerName: string;
  /** Clip number: table entry / 2. */
  clip: number;
  header: AnimHeader;
  headerBytes: Uint8Array;
  frames: Uint8Array;
  numFrames: number;
  storedFrames: number;
  /** Stored frames the game reads (at numFrames and the step). */
  playedFrames: number;
  /** Anim table entries that play this clip (bank 02). */
  uses: ClipUse[];
  /** The bones the clip plays on; candidates: the other models of the set (or, inferred, of the bone count). */
  skeleton?: { source: string; bones: Bone[]; inferred?: boolean; candidates?: Record<string, Bone[]> };
  sine: Float32Array | null;
  /** Packed channels that vary (bits > 0), of all. */
  animatedChannels: number;
  totalChannels: number;
  /** Bytes that hold data but that the game provably never uses (counted as padding): frame tails, skipped header words. */
  dead: string[];
}

const tableCache = new WeakMap<Explorer, Map<number, AnimTable | null>>();
function tableOf(ex: Explorer, type: number): AnimTable | null {
  let m = tableCache.get(ex);
  if (!m) tableCache.set(ex, (m = new Map()));
  if (!m.has(type)) {
    const a = ex.retailAsset([0x0f, type]);
    let t: AnimTable | null = null;
    try {
      t = a ? decodeAnimTable(ex.unpacked(a)).table : null;
    } catch {
      t = null;
    }
    m.set(type, t);
  }
  return m.get(type)!;
}

function clipUses(ex: Explorer, type: number, asset: number): ClipUse[] {
  try {
    const t = tableOf(ex, type);
    if (!t) return [];
    return t.entries
      .map((e, anim) => ({ e, anim }))
      .filter(({ e }) => e.asset === asset)
      .map(({ e, anim }) => ({
        anim,
        state: e.state,
        stateProc: ANIM_STATE_PROCS[e.state] ?? '',
        events: e.events.map((v) => ({ ...v, proc: TIMED_EVENT_PROCS[v.id] ?? '' })),
      }));
  } catch {
    return [];
  }
}

function clipSkeleton(ex: Explorer, bank: number, owner: number, nb: number): AnimClipValue['skeleton'] {
  if (bank === 0x02) {
    const s = characterSkeleton(ex, owner);
    return s && { source: s.source, bones: s.bones };
  }
  const known = instanceModels(ex, owner);
  const withBones = (models: number[]) => {
    const out: Record<string, Bone[]> = {};
    for (const m of models) {
      const s = attachSkeleton(ex, m);
      if (s) out[s.source] = s.bones;
    }
    return out;
  };
  if (known) {
    const s = attachSkeleton(ex, known[0]);
    if (s) return { source: s.source, bones: s.bones, candidates: known.length > 1 ? withBones(known) : undefined };
  }
  // No pair in the C: offer the attachment models with the clip's bone count (inferred).
  const cands = attachBoneCounts(ex).get(nb) ?? [];
  if (!cands.length) return undefined;
  const first = attachSkeleton(ex, cands[0])!;
  return { source: first.source, bones: first.bones, inferred: true, candidates: withBones(cands) };
}

const boneCountCache = new WeakMap<Explorer, Map<number, number[]>>();
/** Bone count -> the bank 09 models with that many bones (for the 0A sets the C pairs with no model). */
function attachBoneCounts(ex: Explorer): Map<number, number[]> {
  let m = boneCountCache.get(ex);
  if (!m) {
    m = new Map();
    const b9 = ex.retailNode([0x09]);
    for (let i = 0; i < (b9?.children?.length ?? 0); i++) {
      try {
        const s = attachSkeleton(ex, i);
        if (s) (m.get(s.bones.length) ?? m.set(s.bones.length, []).get(s.bones.length)!).push(i);
      } catch {
        // not a model with a bone table
      }
    }
    boneCountCache.set(ex, m);
  }
  return m;
}

/** The warning on a clip decoded with the early header layout (header.ts parseAnimHeader). */
export const EARLY_LAYOUT_NOTE =
  'early header layout (no bytes 8-9): decoded at step 1 with the descriptors from 0x8, which fit the entry exactly; the game code reads header[8] as the step and the descriptors from 0xA';

export const animClip: FormatModule<AnimClipValue> = {
  id: 'anim-clip',
  label: 'Animation clip',
  category: 'animations',
  match: (a) => !!a.path && a.path.length === 3 && (a.bank === 0x02 || a.bank === 0x0a),
  describe: (a) => {
    const [, owner, k] = a.path!;
    const bank = a.bank as number;
    const who = bank === 0x02 ? (CHARACTER_TYPE[owner] ? prettyEnum(CHARACTER_TYPE[owner]) : `model 0x${owner.toString(16).toUpperCase()}`) : `set ${owner}`;
    return {
      label: `${bank === 0x02 ? 'Anim' : 'Object anim'} · ${who} · clip ${k >> 1} · ${k & 1 ? 'frames' : 'header'}`,
      name: bank === 0x02 ? CHARACTER_TYPE[owner] : undefined,
    };
  },
  decode(bytes, asset, ex): Decoded<AnimClipValue> {
    const [, owner, k] = asset.path!;
    const bank = asset.bank as number;
    const hk = k & ~1;
    const ha = ex.retailAsset([bank, owner, hk]);
    const fa = ex.retailAsset([bank, owner, hk + 1]);
    if (!ha) throw new Error('the clip has no header entry');
    const hb = ex.unpacked(ha);
    const fb = fa ? ex.unpacked(fa) : new Uint8Array(0);
    const h = parseAnimHeader(hb);
    const uses = bank === 0x02 ? clipUses(ex, owner, hk) : [];
    const numFrames = frameCountFor(h, bank === 0x02 ? owner : undefined, uses.find((u) => u.anim >= 20 && u.anim < 24)?.anim);
    const lay = framesLayout(h, fb, numFrames);
    const warnings = [...lay.warnings];
    const dead = [...lay.notes];
    const covered: Range[] = [];
    const padding: Range[] = [];
    if (k & 1) {
      // Decode every stored frame: the packed values are what the coverage claims.
      for (let i = 0; i < lay.stored; i++) readRawFrame(h, bytes, i * h.frameSize);
      covered.push(...lay.covered);
      padding.push(...lay.padding);
    } else {
      // Retail: 0-8 (header[8] the step), header[9] below. Early layout: 0-7, the descriptors from 0x8.
      covered.push({ start: 0, end: h.layout === 'retail' ? 9 : 8 });
      // descStart..used, without the bytes that no code reads: those are padding when 0, else uncovered.
      let at = h.descStart;
      // h.unread lists header bytes that no reader reaches (header.ts: the skipped word of a 0x40 + 0x20 header, a
      // 0x20 high byte): proven unused, so padding whatever they hold.
      for (const r of h.unread) {
        if (r.start > at) covered.push({ start: at, end: r.start });
        padding.push(r);
        if (!isFill(bytes, r.start, r.end, 0)) dead.push(`header bytes 0x${r.start.toString(16).toUpperCase()}-0x${(r.end - 1).toString(16).toUpperCase()} are not 0, but no code reads them`);
        at = r.end;
      }
      if (h.used > at) covered.push({ start: at, end: h.used });
      warnings.push(...h.notes);
      if (h.layout === 'early') warnings.push(EARLY_LAYOUT_NOTE + (uses.length ? `; played by ${uses.length} anim table entries` : '; no anim table plays the clip'));
      // src: no code reads header[9]: bonemtxeval.s reads header bytes 0-8 and 0xA on (lbu/lb/lh off $a3), and the C
      // reads header[i][1], [3], [5], [7], [8] and [0xB] (actormotion.c, objectupdate.c, attachment.c).
      else if (bytes[9] === 0) padding.push({ start: 9, end: 10 });
      else warnings.push(`header[9] = ${bytes[9]} (no code reads it)`);
      if (h.used < bytes.length) {
        if (isFill(bytes, h.used, bytes.length, 0) && bytes.length - h.used < 8) padding.push({ start: h.used, end: bytes.length });
        else warnings.push(`${bytes.length - h.used} bytes after the descriptors`);
      }
    }
    if (h.overrun) warnings.push(`the descriptors run ${h.overrun} bytes past the header entry (the game reads the rest of AnimInstance.header there; read as 0)`);
    const skeleton = clipSkeleton(ex, bank, owner, h.numBones);
    if (skeleton && skeleton.bones.length !== h.numBones) warnings.push(`the clip animates ${h.numBones} bones, the skeleton (${skeleton.source}) has ${skeleton.bones.length}`);
    if (skeleton?.inferred) warnings.push(`no model is paired with set ${owner} in the C; the skeleton is picked by bone count`);
    if (h.frameCountByte === 0xff && numFrames === 0xff) warnings.push('header frame count 0xFF and no long-anim entry in the C: the game plays 255 frames');
    const animated = h.root.filter((c) => c.bits).length + h.rotations.reduce((n, c) => n + (c.bits ? 1 : 0) + (c.scale?.bits ? 1 : 0), 0);
    const total = 3 + h.rotations.length + h.rotations.filter((c) => c.scale).length;
    const links = [
      { id: ex.retailId([bank, owner, k & 1 ? hk : hk + 1]) ?? '', rel: k & 1 ? 'header' : 'frames' },
      ...(bank === 0x02 ? [{ id: ex.retailId([0x0f, owner]) ?? '', rel: 'anim table' }] : []),
      ...(skeleton ? [{ id: skeleton.source, rel: 'skeleton model' }] : []),
    ].filter((l) => l.id && ex.asset(l.id));
    return {
      value: {
        role: k & 1 ? 'frames' : 'header',
        bank,
        owner,
        ownerName: bank === 0x02 ? typeName(owner) : `animation set ${owner}`,
        clip: hk >> 1,
        header: h,
        headerBytes: hb.slice(),
        frames: fb.slice(),
        numFrames,
        storedFrames: lay.stored,
        playedFrames: lay.played,
        uses,
        skeleton,
        sine: sineTable(ex),
        animatedChannels: animated,
        totalChannels: total,
        dead,
      },
      covered,
      padding,
      warnings: warnings.length ? warnings : undefined,
      links,
    };
  },
  exporters: [
    { id: 'clip-json', label: 'Clip (JSON: channels and bone matrices per frame)', run: (v, a) => clipJson(v, a) },
    { id: 'clip-gltf', label: 'Skeleton animation (glTF, no mesh)', run: (v, a) => clipGltf(v, a) },
  ],
};

// ---- anim tables -----------------------------------------------------------------------------------------------

export interface AnimTableValue {
  model: number;
  modelName: string;
  group: { id: number; name: string }[];
  table: AnimTable;
  procs: { state: string[]; event: string[]; hit: string[]; script: string[] };
  /** Clip header asset id per entry ('' when missing). */
  clipIds: string[];
}

export const animTable: FormatModule<AnimTableValue> = {
  id: 'anim-table',
  label: 'Model animation table',
  category: 'animations',
  match: (a) => a.bank === 0x0f && !!a.path && a.path.length === 2,
  describe: (a) => ({ label: `Anim table · ${CHARACTER_TYPE[a.path![1]] ? prettyEnum(CHARACTER_TYPE[a.path![1]]) : typeName(a.path![1])}`, name: CHARACTER_TYPE[a.path![1]] }),
  decode(bytes, asset, ex): Decoded<AnimTableValue> {
    const model = asset.path![1];
    const r = decodeAnimTable(bytes);
    // The clips are in bank 02 [baseCharacterType] of the model (spawn.c:collision_setObjectModel), not 02 [model].
    const bank = baseCharacterType(model);
    const clipIds = r.table.entries.map((e) => (e.asset < 30000 ? (ex.retailAsset([0x02, bank, e.asset])?.id ?? '') : ''));
    const uniq = [...new Set(clipIds.filter(Boolean))];
    // Names of the handlers the table indexes (only those used, to keep the value small).
    const pick = (names: readonly string[], idx: number[]) => {
      const out: string[] = [];
      for (const i of idx) out[i] = names[i] ?? '';
      return out;
    };
    const t = r.table;
    const events = [...t.entries.flatMap((e) => e.events), ...t.orphanEvents.flat()];
    return {
      value: {
        model,
        modelName: typeName(model),
        group: groupOf(model).filter((v, i, a) => a.indexOf(v) === i).map((id) => ({ id, name: typeName(id) })),
        table: t,
        procs: {
          state: pick(ANIM_STATE_PROCS, t.entries.map((e) => e.state)),
          event: pick(TIMED_EVENT_PROCS, events.map((e) => e.id)),
          hit: pick(HIT_REACTION_PROCS, t.hits.map((h) => h.handler)),
          script: pick(OBJ_SCRIPT_HANDLERS, t.scripts.flatMap((s) => s.tokens.flatMap((k) => ('op' in k ? [k.op] : [])))),
        },
        clipIds,
      },
      covered: r.covered,
      padding: r.padding,
      warnings: r.warnings.length ? r.warnings : undefined,
      links: [
        ...(ex.retailId([0x01, model]) ? [{ id: ex.retailId([0x01, model])!, rel: 'model' }] : []),
        ...uniq.slice(0, 64).map((id) => ({ id, rel: 'clip' })),
      ],
    };
  },
  exporters: [{ id: 'table-json', label: 'Anim table (JSON)', run: (v, a) => [{ name: `${a.id.replace(/\//g, '_')}.json`, mime: 'application/json', data: JSON.stringify(v, null, 1) }] }],
};

// ---- vertex morphs ---------------------------------------------------------------------------------------------

export interface MorphValue {
  group: number;
  part: number;
  keyframe: number;
  model: number;
  modelName: string;
  frameCount: number;
  /** Every keyframe of this part (x, y, z per vertex), for scrubbing; this one is keyframes[keyframe]. */
  keyframes: (Int16Array | null)[];
  /** The model's vertices and where this part starts in them (the character model parser: morph.ts:modelVertices). */
  base?: { positions: Int16Array; start: number };
}

export const vertexMorph: FormatModule<MorphValue> = {
  id: 'vertex-morph',
  label: 'Vertex morph keyframe',
  category: 'animations',
  match: (a) => a.bank === 0x13 && !!a.path && a.path.length === 4,
  describe: (a) => {
    const [, g, p, k] = a.path!;
    const grp = VTX_MORPH_GROUPS[g];
    return { label: `Morph · ${grp ? prettyEnum(grp.name) : `group ${g}`} · part ${p} · keyframe ${k}`, name: grp?.name };
  },
  decode(bytes, asset, ex): Decoded<MorphValue> {
    const [, g, p, k] = asset.path!;
    const grp = VTX_MORPH_GROUPS[g];
    const r = decodeMorph(bytes, g, p);
    const frameCount = grp?.frameCount ?? 0;
    const keyframes: (Int16Array | null)[] = [];
    for (let i = 0; i < Math.max(frameCount, k + 1); i++) {
      if (i === k) {
        keyframes.push(r.positions);
        continue;
      }
      const a = ex.retailAsset([0x13, g, p, i]);
      try {
        keyframes.push(a ? decodeMorph(ex.unpacked(a), g, p).positions : null);
      } catch {
        keyframes.push(null);
      }
    }
    const mv = grp ? modelVertices(ex, grp.kind) : undefined;
    const base = mv && mv.partStarts[p] !== undefined ? { positions: mv.positions, start: mv.partStarts[p] } : undefined;
    return {
      value: { group: g, part: p, keyframe: k, model: grp?.kind ?? -1, modelName: grp ? typeName(grp.kind) : '?', frameCount, keyframes, base },
      covered: r.covered,
      padding: r.padding,
      warnings: r.warnings.length ? r.warnings : undefined,
      links: grp && ex.retailId([0x01, grp.kind]) ? [{ id: ex.retailId([0x01, grp.kind])!, rel: 'model' }] : [],
    };
  },
  exporters: [
    {
      id: 'morph-obj',
      label: 'Keyframe points (OBJ)',
      run: (v, a) => {
        const pts = v.keyframes[v.keyframe]!;
        let s = `# ${v.modelName} morph group ${v.group} part ${v.part} keyframe ${v.keyframe}\n`;
        for (let i = 0; i < pts.length; i += 3) s += `v ${pts[i]} ${pts[i + 1]} ${pts[i + 2]}\n`;
        return [{ name: `${a.id.replace(/\//g, '_')}.obj`, mime: 'text/plain', data: s }];
      },
    },
  ],
};

export const ANIM_FORMATS: FormatModule[] = [animClip as FormatModule, animTable as FormatModule, vertexMorph as FormatModule];
export type { Asset };
