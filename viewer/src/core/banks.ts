// What each root-table bank holds (retail US/EU layout), and the C that loads it. Paths are relative to
// conker/ in the repo; the dev panel links them. Sources: the loaders' rom_findPath/rom_loadPath calls.

import type { Category } from './asset.ts';
import type { BankKey, ProtoBank } from './versions.ts';
import { CHARACTER_TYPE, LEVEL_ID } from '../gen/names.ts';

export interface BankInfo {
  label: string;
  category: Category;
  src: string[];
  note?: string;
  /** What the first index below the bank means, for naming entries. */
  index?: 'character' | 'level' | 'level2';
}

export const BANKS: Record<number, BankInfo> = {
  0x00: { label: 'Particle sprite textures', category: 'textures', src: ['src/game/Sprite/LevelSpriteSetup/levelspritesetup.c:sprite_loadParticleTextures'] },
  0x01: { index: 'character', label: 'Character models', category: 'characters', src: ['src/game/Model/ModelLoad/modelload.c:model_load'], note: 'indexed by enum CharacterType' },
  0x02: { index: 'character', label: 'Character animation frames', category: 'animations', src: ['src/game/Actor/ActorMotion/actormotion.c:actor_startAnimState'] },
  0x03: { label: 'Level object models', category: 'objects', src: ['src/game/Level/LevelObjects/levelobjects.c'] },
  0x04: { index: 'level', label: 'Level geometry', category: 'levels', src: ['src/game/Level/LevelModels/levelmodels.c:level_loadModels'] },
  0x05: { index: 'level2', label: 'Collision quadtrees', category: 'collision', src: ['src/game/Collision/QuadTree/quadtree.c:collision_loadQuadNodeBitmap'] },
  0x06: { index: 'level', label: 'Cutscenes', category: 'cutscenes', src: ['src/game/Cutscene/Sequence/sequence.c:cutscene_loadFile'] },
  0x07: { label: 'Save data layout', category: 'data', src: ['src/game/Save/SaveData/savedata.c'] },
  0x08: { label: 'Task tables', category: 'scripts', src: ['src/game/Script/TaskTable/tasktable.c'] },
  0x09: { label: 'Attachment, particle & HUD models', category: 'objects', src: ['src/game/Attach/Attachment/attachment.c', 'src/game/Effects/DynModel/dynmodel.c'] },
  0x0a: { label: 'Object animation frames', category: 'animations', src: ['src/game/Anim/AnimInstance/animinstance.c'] },
  0x0b: { index: 'level', label: 'Level object spawns', category: 'levels', src: ['src/game/Level/LevelObjects/levelobjects.c'] },
  0x0c: { index: 'level', label: 'Level placement data', category: 'levels', src: ['src/game/Level/LevelObjects/levelobjects.c'] },
  0x0d: { label: 'Sky data', category: 'levels', src: ['src/game/Env/Sky/sky.c'] },
  0x0e: { index: 'level', label: 'Spawn records', category: 'levels', src: ['src/game/Level/SpawnTable/spawntable.c'] },
  0x0f: { index: 'character', label: 'Model animation tables', category: 'animations', src: ['src/game/Model/ModelLoad/modelload.c:model_loadAnimTable'] },
  0x10: { index: 'level', label: 'Level spawn tables', category: 'levels', src: ['src/game/Level/SpawnTable/spawntable.c'] },
  0x11: { index: 'character', label: 'Model definitions', category: 'characters', src: ['src/game/Model/ModelLoad/modelload.c:model_loadDef'] },
  0x12: { index: 'character', label: 'Spawn table data', category: 'levels', src: ['src/game/Level/SpawnTable/spawntable.c'] },
  0x13: { label: 'Vertex morphs', category: 'animations', src: ['src/game/Anim/VertexMorph/vertexmorph.c'] },
  0x14: { label: 'Script task nodes', category: 'scripts', src: ['src/game/Script/TaskSet/taskset.c'] },
  0x15: { index: 'level', label: 'Level settings', category: 'levels', src: ['src/game/Collision/QuadTree/quadtree.c:collision_loadMapSettings'] },
  0x16: { label: 'Voice (MP3 streams)', category: 'voice', src: ['src/init/Audio/Mp3Stream/mp3stream.c:mp3_startTrack'] },
  0x17: { label: 'Audio banks', category: 'sounds', src: ['src/init/Audio/SeqPlayer/seqplayer.c', 'src/game/Audio/Mp3Player/mp3player.c'] },
  0x18: { label: 'HUD water-stage shapes', category: 'data', src: ['src/game/Hud/PlayerOverlay/playeroverlay.c'] },
  0x19: { index: 'level', label: 'Path graphs', category: 'levels', src: ['src/game/Path/PathGraph/pathgraph.c'] },
  0x1a: { label: 'Context text', category: 'text', src: ['src/game/Text/ContextText/contexttext.c'] },
  0x1b: { label: 'Camera shake tables', category: 'data', src: ['src/game/Camera/ViewMatrix/viewmatrix.c'] },
  0x1c: { label: 'Menu & credits strings', category: 'text', src: ['src/game/Save/FrontEnd/frontend.c'] },
  0x1d: { label: 'HUD image panel texture ids', category: 'data', src: ['src/game/Hud/HudOverlay/hudoverlay.c'] },
};

/**
 * The banks that only the prototypes have. No C in the decomp loads them (it is the retail code), so they
 * carry no source and no meaning yet; see docs/formats/containers.md.
 */
export const PROTO_BANKS: Record<ProtoBank, BankInfo> = {
  before00: {
    label: 'Prototype bank (before 00)',
    category: 'data',
    src: [],
    note: 'ECTS bank 00: 71 compressed files of 0x80 bytes; no retail counterpart',
  },
  after17: {
    label: 'Prototype bank (after 17)',
    category: 'data',
    src: [],
    note: 'debug bank 18, ECTS bank 19 (identical): 6 compressed files; no retail counterpart',
  },
};

/** The description of a bank, by its version-independent key. */
export function bankInfo(key: BankKey | undefined): BankInfo | undefined {
  if (key === undefined) return undefined;
  return typeof key === 'number' ? BANKS[key] : PROTO_BANKS[key];
}

/** 'LEVEL_W1_BULL_PADDOCK' -> 'W1 Bull Paddock', 'MODEL_CONKER_LOD1' -> 'Conker Lod1'. */
export function prettyEnum(name: string): string {
  return name
    .replace(/^(MODEL|LEVEL)_+/, '')
    .split('_')
    .filter(Boolean)
    .map((w) => (/^W\d$/.test(w) ? w : w[0] + w.slice(1).toLowerCase()))
    .join(' ');
}

/**
 * Enum name for a table path, when the bank is indexed by an enum. `key` is the bank's version-independent key
 * (default: path[0], right for US and EU). The enums come from the retail headers; the other ROMs index the
 * same banks the same way (docs/formats/containers.md, "Bank map").
 */
export function enumNameOf(path: number[], key: BankKey | undefined = path[0]): string | undefined {
  const b = bankInfo(key);
  if (!b?.index || path.length < 2) return undefined;
  const i = path[1];
  if (b.index === 'character') return CHARACTER_TYPE[i];
  if (b.index === 'level') return LEVEL_ID[i];
  const lvl = LEVEL_ID[i >> 1];
  return lvl && `${lvl} (${i & 1 ? 'second' : 'first'} bitmap)`;
}
