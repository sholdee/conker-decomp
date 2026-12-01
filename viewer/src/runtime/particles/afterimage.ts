// Afterimages: the bone-matrix trails (type 0) that draw an actor again at its bone matrices of the three frames before,
// fainter the older they are (cutscene command 0x2D). docs/formats/runtime.md, "Particles".
//
// src: src/game/Effects/Trail/Afterimage/afterimage.c (trail_startActorAfterimage, trail_removeActorAfterimages,
//      trail_updateBoneTrails, trail_shiftActorHistory, trail_limitHistorySpacing, trail_drawActorAfterimage)
// src: src/game/Game/MainLoop/mainloop.c (trail_updateBoneTrails(0) before actor_updateObjects;
//      trail_limitHistorySpacing(0) after the frame is drawn and actor_flushBoneMatrices)
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_drawModel (mode 4: gBoneTrailMtxs, gAfterimageAlpha)

import type { ParticleWorld } from './world.ts';

const f = Math.fround;

/** A type-0 BoneTrail (gBoneTrailLists[0]): an actor's afterimage. */
export interface BoneTrail {
  /** The owner: the actor's unique_id. */
  actor: number;
  /** numFrames: always 3. */
  numFrames: number;
  numFilled: number;
  /** 0-255: 20 at the start, up by 16 a tick while the timer runs, then down by 8 a tick. */
  alpha: number;
  /** The largest distance between the root bones of two history frames that follow each other; 0: no limit. */
  maxDist: number;
  /** Ticks left. */
  timer: number;
  numBones: number;
  /** The history, double-buffered on gDrawBufferIndex: frames[half][i], numBones matrices (row-major MtxF) each,
   *  frame numFrames - 1 the newest. The C clears them (bzero): all-zero matrices draw nothing. */
  frames: Float32Array[][];
  /** The owner's hiddenParts while its afterimage draws: 0 (event_setAfterimageHiddenParts is not in any cutscene). */
  hiddenParts: number;
}

/**
 * trail_startActorAfterimage(object, duration, maxDist): a new trail at the end of the list, or, when the actor has one
 * already, that trail with its timer raised to `duration` (never lowered) and the new maxDist. `bones` are the actor's
 * matrices now, for their count (actor_getBoneMatrixCount): without them there is no trail.
 */
export function startActorAfterimage(w: ParticleWorld, actor: number, bones: Float32Array | null | undefined, duration: number, maxDist: number): void {
  const old = w.boneTrails.find((t) => t.actor === actor);
  if (old) {
    if (old.timer < duration) old.timer = duration;
    old.maxDist = maxDist;
    return;
  }
  const numBones = bones ? bones.length >> 4 : 0;
  if (numBones === 0) return;
  const numFrames = 3;
  const frames = [0, 1].map(() => Array.from({ length: numFrames }, () => new Float32Array(numBones * 16)));
  w.boneTrails.push({ actor, numFrames, numFilled: 0, alpha: 20, maxDist, timer: duration, numBones, frames, hiddenParts: 0 });
}

/** trail_removeActorAfterimages: the actor's trails go at once (actor_remove calls it). */
export function removeActorAfterimages(w: ParticleWorld, actor: number): void {
  w.boneTrails = w.boneTrails.filter((t) => t.actor !== actor);
}

/** The owner's ob_matrix_ptr as a trail copies it: its matrices and the hiddenBones that bone_collapseAllMaskedBones
 *  collapsed in them at the end of their frame. */
export interface CapturedBones {
  bones: Float32Array;
  hiddenBones: number;
}

/**
 * trail_updateBoneTrails(0) for a frame of `ticks` ticks (gFrameTicks), drawn into history half `w.drawBuffer`: each trail's timer
 * counts down, its history shifts (trail_shiftActorHistory) and its alpha moves. `before(actor)` is the owner's
 * ob_matrix_ptr at that point of the frame: actor_updateObjects has not run yet, so these are the matrices of the frame
 * before, already collapsed by that frame's hiddenBones (null: none; the history then counts as empty). So each history
 * frame keeps the hidden bones it had when it was captured.
 */
export function updateBoneTrails(w: ParticleWorld, ticks: number, before: (actor: number) => CapturedBones | null | undefined): void {
  const keep: BoneTrail[] = [];
  for (const t of w.boneTrails) {
    if (t.timer !== 0) t.timer -= ticks;
    if (t.timer < 0) t.timer = 0;
    shiftActorHistory(t, w.drawBuffer, before(t.actor));
    let alpha = t.alpha;
    if (t.timer !== 0) {
      if (alpha !== 255) {
        alpha += ticks * 16;
        if (alpha >= 256) alpha = 255;
        t.alpha = alpha;
      }
    } else if (alpha !== 0) {
      alpha -= ticks * 8;
      if (alpha < 0) alpha = 0;
      // At 0 the trail goes (trail_freeActorAfterimage).
      if (alpha === 0) continue;
      t.alpha = alpha;
    }
    keep.push(t);
  }
  w.boneTrails = keep;
}

/** trail_shiftActorHistory: frame i of this half takes frame i + 1 of the other half; the last takes the owner's
 *  matrices. Without them numFilled goes back to 0 (the frames already moved stay). */
function shiftActorHistory(t: BoneTrail, half: number, owner: CapturedBones | null | undefined): void {
  const cur = t.frames[half];
  const prev = t.frames[half ^ 1];
  for (let i = 0; i < t.numFrames; i++) {
    if (i === t.numFrames - 1) {
      if (!owner) {
        t.numFilled = 0;
        return;
      }
      const b = owner.bones;
      cur[i].set(b.length > cur[i].length ? b.subarray(0, cur[i].length) : b);
      collapseMasked(cur[i], t.numBones, owner.hiddenBones);
    } else cur[i].set(prev[i + 1]);
  }
  if (t.numFilled !== t.numFrames) t.numFilled++;
}

/** bone_collapseMaskedBones: the 3x3 part of each bone in `hidden` (up to bone 31 and the last bone) is zeroed. */
function collapseMasked(m: Float32Array, numBones: number, hidden: number): void {
  if (!hidden) return;
  for (let bone = Math.min(31, numBones - 1); bone >= 0; bone--) {
    if (!(hidden & (1 << bone))) continue;
    for (let r = 0; r < 3; r++) for (let c = 0; c < 3; c++) m[bone * 16 + r * 4 + c] = 0;
  }
}

const s16 = (x: number) => (x << 16) >> 16;

/**
 * trail_limitHistorySpacing(0), after the display list of the frame of half `half` is built and before its task is sent
 * (so that frame draws the result), `bonesNow(actor)` the owner's matrices of that frame: from the newest filled frame back, a frame whose root bone is more than maxDist from the next newer frame (for
 * frame numFilled - 1 the owner's matrices) has every bone's translation pulled towards that frame's to maxDist times the
 * ratio of the root bones. The C writes the integer part (an s16) and clears the fraction.
 */
export function limitHistorySpacing(w: ParticleWorld, half: number, bonesNow: (actor: number) => Float32Array | null | undefined): void {
  for (const t of w.boneTrails) {
    if (t.maxDist === 0) continue;
    const maxDist = f(t.maxDist);
    const frames = t.frames[half];
    for (let i = t.numFilled - 1; i >= 0; i--) {
      const cur = frames[i];
      let newer: Float32Array;
      if (i + 1 === t.numFilled) {
        const owner = bonesNow(t.actor);
        if (!owner) {
          t.numFilled = 0;
          break;
        }
        newer = owner;
      } else newer = frames[i + 1];
      const dx = f(cur[12] - newer[12]);
      const dy = f(cur[13] - newer[13]);
      const dz = f(cur[14] - newer[14]);
      const dist = f(Math.sqrt(f(f(f(dx * dx) + f(dy * dy)) + f(dz * dz))));
      if (maxDist < dist && dist !== 0) {
        const ratio = f(maxDist / dist);
        for (let j = 0; j < t.numBones && j * 16 + 15 < newer.length; j++) {
          const o = j * 16;
          for (let c = 0; c < 3; c++) {
            const n = newer[o + 12 + c];
            cur[o + 12 + c] = s16(Math.trunc(f(f(f(cur[o + 12 + c] - n) * ratio) + n)));
          }
        }
      }
    }
  }
}

/** One draw of an afterimage (trail_drawActorAfterimage): the owner at history frame `matrices`, gAfterimageAlpha
 *  `alpha` (actor_drawModel multiplies it with the actor's own alpha: (alpha * actorAlpha) >> 8). */
export interface AfterimageDraw {
  actor: number;
  matrices: Float32Array;
  alpha: number;
  hiddenParts: number;
}

/** The draws of the trails in list order, each trail's oldest frame first: frame i of half `w.drawBuffer` at alpha
 *  ((i + 3) * 32 * alpha) >> 8, for i below numFilled. */
export function afterimageDraws(w: ParticleWorld): AfterimageDraw[] {
  const out: AfterimageDraw[] = [];
  for (const t of w.boneTrails)
    for (let i = 0; i < t.numFilled; i++) out.push({ actor: t.actor, matrices: t.frames[w.drawBuffer][i], alpha: (((i + 3) * 32 * t.alpha) >> 8) & 0xff, hiddenParts: t.hiddenParts });
  return out;
}

/** actor_drawModel's alpha of a mode-4 draw: gAfterimageAlpha times the actor's alpha, >> 8 (0: not drawn). */
export function afterimageAlpha(alpha: number, actorAlpha: number): number {
  return (alpha * actorAlpha) >> 8;
}
