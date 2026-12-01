// Jaw bones: how most characters other than Conker move their mouth while they speak. Each model names up to two
// animation channels (ModelHeader.levelChannels, model_getLevelChannel); every frame bone_addLevelCommands turns
// the actor's "level" (0-255) into a bone command that turns that channel by up to levelRange degrees, and moves
// the level: closed (mode 0), open (mode 2), or a random walk (mode 1, or mode 3 for levelTimer ticks) while it
// speaks. The second channel (level2) works the same way with its own rules. Cutscene commands 0x17 and 0x16 set
// the modes; the anim timed event event_moveMouthForTicks sets mode 3. Pure functions over plain objects that mirror
// the Actor fields. docs/formats/runtime.md, "Jaw bones".
//
// src: src/game/Bone/BoneChannels/bonechannels.c:bone_addLevelCommands, bone_lowerBones
// src: src/game/Bone/BoneCommands/bonecommands.c:bone_buildCommands, bone_updateObject
// src: src/game/Model/ModelLoad/modelload.c:model_getLevelChannel
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent1 (event->value == 0x17, 0x16)
// src: src/game/Event/TimedEvent/timedevent.c:event_moveMouthForTicks

import { CHARACTER_TYPE } from '../gen/names.ts';
import type { GameRandom } from './random.ts';

const f = Math.fround;
const s8 = (x: number) => (x << 24) >> 24;
const s16 = (x: number) => (x << 16) >> 16;
const u8 = (x: number) => x & 0xff;

const model = (name: string): number => {
  for (const [k, v] of Object.entries(CHARACTER_TYPE)) if (v === name) return Number(k);
  return -1;
};
const MODEL_GREGG_THE_GRIM_REAPER_SCYTHE = model('MODEL_GREGG_THE_GRIM_REAPER_SCYTHE');
const MODEL_POPPET = model('MODEL_POPPET');
const MODEL_JUGGA = model('MODEL_JUGGA');
const MODEL_SHC_SERGEANT = model('MODEL_SHC_SERGEANT');
const MODEL_FLAMETHROWER_IMP = model('MODEL_FLAMETHROWER_IMP');

/** The Actor fields of bone_addLevelCommands. src: include/structs.h:Actor (0x1FE-0x209) */
export interface LevelState {
  /** u8 0-255. */
  level: number;
  /** u8: 0 fall, 2 rise, else a random walk (3: until levelTimer runs out). */
  levelMode: number;
  levelTimer: number;
  /** u8 degrees, 0 = 45. */
  levelRange: number;
  levelJitter: number;
  levelStep: number;
  /** s16 -255-255, its direction the sign of level2Range. */
  level2: number;
  level2Mode: number;
  level2Timer: number;
  /** s8 degrees, 0 = 45. */
  level2Range: number;
  level2Step: number;
}

/** A spawned actor (its fields start at 0). */
export const spawnLevel = (): LevelState => ({
  level: 0,
  levelMode: 0,
  levelTimer: 0,
  levelRange: 0,
  levelJitter: 0,
  levelStep: 0,
  level2: 0,
  level2Mode: 0,
  level2Timer: 0,
  level2Range: 0,
  level2Step: 0,
});

/** model_getLevelChannel(id, index): entry `index` of the model's levelChannels section, or 0xFF. */
export function levelChannel(table: ArrayLike<number> | null | undefined, index: number): number {
  return table && table.length >= index + 1 ? table[index] : 0xff;
}

/**
 * Command 0x17 (`second` false) or 0x16 (true): levelMode = !unk4, plus unk5 when that is set; with unk4 0 the range
 * is unk6 too.
 */
export function levelCommandEvent(s: LevelState, second: boolean, unk4: number, unk5: number, unk6: number): void {
  let mode = unk4 ? 0 : 1;
  if (mode !== 0) mode = u8(mode + unk5);
  if (second) {
    s.level2Mode = mode;
    if (unk4 === 0) s.level2Range = s8(unk6);
  } else {
    s.levelMode = mode;
    if (unk4 === 0) s.levelRange = u8(unk6);
  }
}

/** event_moveMouthForTicks: mode 3 for `ticks` (levelTimer is a u8). */
export function moveMouthForTicks(s: LevelState, ticks: number): void {
  s.levelMode = 3;
  s.levelTimer = u8(ticks);
}

export interface LevelOutput {
  /** GameCommand pairs (opcode, value): byte offsets into the decoded rotations of anim_buildBoneMatrices. */
  commands: number[];
  /** gBoneLastChannelLevel when the first channel ran this frame (bone_lowerBones reads it). */
  lastLevel?: number;
}

/**
 * bone_addLevelCommands(cmd, actor, channel, channel2): the commands of this frame from the current levels, then the
 * levels' next step (math_random from `rng`). Mutates `s`.
 */
export function addLevelCommands(s: LevelState, type: number, channel: number, channel2: number, frameTicks: number, rng: GameRandom): LevelOutput {
  const out: LevelOutput = { commands: [] };
  const skipChannel = type === MODEL_GREGG_THE_GRIM_REAPER_SCYTHE;
  let levelOp = 0;
  let maxStep = 2;
  if (type === MODEL_POPPET) {
    levelOp = 4;
    maxStep = 0;
  }
  const jitter = type === MODEL_JUGGA || type === MODEL_POPPET || type === MODEL_SHC_SERGEANT ? 0 : 10;
  if (channel !== 0xff) {
    const scale = s.levelRange === 0 ? 8191.875 : f(s.levelRange * f(182.04444885));
    let value = s16(Math.trunc(f(f(s.level * scale) * f(1 / 255))));
    if (!skipChannel) out.commands.push(channel * 6 + levelOp, value);
    out.lastLevel = value;
    value = s16(Math.trunc(f(f(Math.trunc((s.levelJitter * s.level) / 255) * 65535) * f(1 / 255))));
    // The second opcode's offset is maxStep before it is set below (2, or 0 for the Poppet).
    if (!skipChannel) out.commands.push(channel * 6 + maxStep, value);
    let minStep: number;
    if (type === MODEL_FLAMETHROWER_IMP) {
      minStep = 80;
      maxStep = 120;
    } else {
      maxStep = 60;
      minStep = 40;
    }
    if (s.levelMode === 0) s.levelStep = s8(-maxStep);
    else if (s.levelMode === 2) {
      s.levelStep = s8(maxStep);
      s.levelJitter = 0;
    } else if (s.levelStep === 0 || s.level === 0 || s.level === 0xff) {
      s.levelStep = s8((rng.next() % (maxStep - minStep)) + minStep);
      if (s.level === 0xff) s.levelStep = s8(-s.levelStep);
      else if (s.level === 0 && jitter !== 0) s.levelJitter = s8(((rng.next() % (jitter * 2)) - jitter) >>> 0);
    }
    const sum = s16(s.level + s.levelStep);
    s.level = sum < 0 ? 0 : sum >= 0x100 ? 0xff : sum;
    if (s.levelMode === 3) {
      if (s.levelTimer >= frameTicks) s.levelTimer -= frameTicks;
      else {
        s.levelTimer = 0;
        s.levelMode = 0;
      }
    }
  }
  if (channel2 !== 0xff) {
    let scale = s.level2Range === 0 ? 8191.875 : f(s.level2Range * f(182.04444885));
    const sign = scale < 0 ? -1 : 1;
    scale = Math.abs(scale);
    const sum = s16(Math.trunc(f(f(s.level2 * scale) * f(1 / 255))));
    out.commands.push(channel2 * 6 + levelOp, s16(-sum));
    let reroll = false;
    let reverse = false;
    const mode = s.level2Mode;
    if (mode === 0) s.level2Step = sign > 0 ? -60 : 60;
    else if (mode === 2) s.level2Step = sign > 0 ? 60 : -60;
    else if (s.level2Step === 0) reroll = true;
    else {
      const step = s.level2Step;
      const pos = s.level2;
      if (sign > 0) {
        if (pos < 0 && step < 0) reverse = true;
        else if (pos === 0 && step < 0) reroll = true;
        else if (pos === 0xff) reverse = reroll = true;
      } else {
        if (pos > 0 && step > 0) reverse = true;
        else if (pos === 0 && step > 0) reroll = true;
        else if (pos === -0xff) reverse = reroll = true;
      }
    }
    if (reroll) s.level2Step = s8(s8((rng.next() % 20) + 40) * sign);
    if (reverse) s.level2Step = s8(-s.level2Step);
    s.level2 = s16(s.level2 + s.level2Step);
    if (sign > 0) {
      if (s.level2 < 0 && s.level2Step < 0) s.level2 = 0;
      else if (s.level2 >= 0x100) s.level2 = 0xff;
    } else {
      if (s.level2 > 0 && s.level2Step > 0) s.level2 = 0;
      else if (s.level2 < -0xff) s.level2 = -0xff;
    }
    if (s.level2Mode === 3) {
      if (s.level2Timer >= frameTicks) s.level2Timer -= frameTicks;
      else {
        s.level2Timer = 0;
        s.level2Mode = 0;
      }
    }
  }
  return out;
}

/** The models whose bone_updateObject lowers bones 10 and 11 by gBoneLastChannelLevel (the scythe of Gregg). */
export const lowersBones = (type: number) => type === MODEL_GREGG_THE_GRIM_REAPER_SCYTHE;

/**
 * bone_lowerBones(actor, first, second): moves bone matrices `first` and `second` (-1: none) down by
 * `level * 0.0007629627362 * scale_xz` (the y of their translation row). `pose`: 16 floats per matrix slot.
 */
export function lowerBones(pose: Float32Array, level: number, scaleXZ: number, first: number, second: number): void {
  if (level === 0) return;
  const amount = f(f(level * f(0.0007629627362)) * scaleXZ);
  for (const m of [first, second]) {
    if (m < 0 || m * 16 + 16 > pose.length) continue;
    pose[m * 16 + 13] = f(pose[m * 16 + 13] - amount);
  }
}
