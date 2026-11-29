// The game's matrix builders for placed things, in its own MtxF order (m[row * 4 + col], points are row vectors:
// v' = v * M, translation in row 3). three.js reads such a matrix unchanged: Matrix4.fromArray(m).
//
// src: src/game/Math/MtxRotateRPYF/mtxrotaterpyf.s:math_mtxRotateRPYF
// src: src/game/Math/MtxRotScaleF/mtxrotscalef.s:math_mtxRotScaleF
// src: src/game/Math/MtxMulF/mtxmulf.s:math_mtxMulF (out = a * b), src/game/Math/MtxScaleF/mtxscalef.s:math_mtxScaleF
// src: src/game/Gfx/WorldObject/worldobject.c:gfx_getObjectRotationMtx, gfx_getObjectModelMtx

import type { Mtx } from './types.ts';

const DEG = Math.fround(0.017453292); // gRotateRPYFDegToRad, gRotScaleFDegToRad (0x3C8EFA35)

export const identity = (): Mtx => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];

/** math_mtxMulF: out = a * b (a's rows times b). */
export function mul(a: Mtx, b: Mtx): Mtx {
  const o = new Array<number>(16);
  for (let r = 0; r < 4; r++)
    for (let c = 0; c < 4; c++) o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + a[r * 4 + 3] * b[12 + c];
  return o;
}

/** math_mtxScaleF. */
export const scaleMtx = (x: number, y: number, z: number): Mtx => [x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1];

/** math_mtxRotateRPYF(mtx, rx, ry, rz), angles in degrees. */
export function rotateRPY(rx: number, ry: number, rz: number): Mtx {
  const a = rx * DEG;
  const b = ry * DEG;
  const c = rz * DEG;
  const cx = Math.cos(a), sx = Math.sin(a);
  const cy = Math.cos(b), sy = Math.sin(b);
  const cz = Math.cos(c), sz = Math.sin(c);
  return [
    cy * cz, cy * sz, -sy, 0,
    sx * sy * cz - cx * sz, sx * sy * sz + cx * cz, sx * cy, 0,
    cx * sy * cz + sx * sz, cx * sy * sz - sx * cz, cx * cy, 0,
    0, 0, 0, 1,
  ];
}

/**
 * gfx_getObjectModelMtx: rotation = RPY(t, 0, v) * RPY(0, u, 0) (gfx_getObjectRotationMtx), translation (x, y + yOffset,
 * z), then scale * that. yOffset is 0 at load (level_spawnObjects).
 */
export function objectModelMtx(x: number, y: number, z: number, t: number, u: number, v: number, sx: number, sy: number, sz: number): Mtx {
  const rot = mul(rotateRPY(t, 0, v), rotateRPY(0, u, 0));
  rot[12] = x;
  rot[13] = y;
  rot[14] = z;
  return mul(scaleMtx(sx, sy, sz), rot);
}

/**
 * math_mtxRotScaleF(mtx, rx, ry, rz, sx, sy, sz): the 3x3 part only (the caller sets row 3). Rows are scaled by sx, sy,
 * sz in turn. With one angle it equals math_mtxRotateRPYF's rotation; with several the asm composes them in another
 * order (its row 1 column 0 is sx sy - cx sz cy, RPY's is sx sy cz - cx sz), so it is ported as written.
 */
export function rotScale(rx: number, ry: number, rz: number, sx: number, sy: number, sz: number): Mtx {
  const a = rx * DEG;
  const b = ry * DEG;
  const c = rz * DEG;
  const cx = Math.cos(a), sxn = Math.sin(a);
  const cy = Math.cos(b), syn = Math.sin(b);
  const cz = Math.cos(c), szn = Math.sin(c);
  return [
    cz * cy * sx, szn * sx, -cz * syn * sx, 0,
    (sxn * syn - cx * szn * cy) * sy, cx * cz * sy, (cx * szn * syn + sxn * cy) * sy, 0,
    (sxn * szn * cy + cx * syn) * sz, -sxn * cz * sz, (cx * cy - sxn * szn * syn) * sz, 0,
    0, 0, 0, 1,
  ];
}

/**
 * actor_buildRootMatrix for an actor that rides nothing: math_mtxRotScaleF(vtilt, theta, lean_angle, scale_xz,
 * scale_y, scale_xz) at (xpos, ypos + scale_y * rootOffsetY, zpos). heightOffset is 0 at spawn.
 * src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_buildRootMatrix
 */
export function actorRootMtx(x: number, y: number, z: number, vtilt: number, theta: number, lean: number, scaleXz: number, scaleY: number, rootOffsetY: number): Mtx {
  const m = rotScale(vtilt, theta, lean, scaleXz || 0.1, scaleY || 0.1, scaleXz || 0.1);
  m[12] = x;
  m[13] = y + (scaleY || 0.1) * rootOffsetY;
  m[14] = z;
  return m;
}

/** Applies M to a point (row vector). */
export function transformPoint(m: Mtx, x: number, y: number, z: number): [number, number, number] {
  return [x * m[0] + y * m[4] + z * m[8] + m[12], x * m[1] + y * m[5] + z * m[9] + m[13], x * m[2] + y * m[6] + z * m[10] + m[14]];
}

export const finiteMtx = (m: Mtx): boolean => m.length === 16 && m.every(Number.isFinite);
