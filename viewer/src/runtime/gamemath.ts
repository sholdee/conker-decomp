// The game's sine and cosine, in f32 as the console computes them: libultra's sinf and cosf (what the C calls) and
// math_sin and math_cos (src/game/Math/SinCos/sincos.s, what math_mtxRotateRPYF calls). They differ from Math.sin
// in the last bits, which an s16 or u8 store can show.
//
// src: src/libultra/gu/sinf.c, src/libultra/gu/cosf.c, src/game/Math/SinCos/sincos.s
// src: src/game/Math/AcosTable/acostable.c, src/game/Math/AcosLookup/acoslookup.c, src/game/Math/Atan2/atan2.c

import { ACOS_TABLES } from '../gen/particles.ts';

const f = Math.fround;
const buf = new DataView(new ArrayBuffer(4));
const bitsOf = (x: number) => {
  buf.setFloat32(0, x);
  return buf.getInt32(0);
};
const fromBits = (b: number) => {
  buf.setInt32(0, b);
  return buf.getFloat32(0);
};

// libultra: P[] of sinf.c and cosf.c, rpi, pihi, pilo
const P1 = fromBits(0xbe2aaaa6 | 0), P2 = fromBits(0x3c088769), P3 = fromBits(0xb94fb7fd | 0), P4 = fromBits(0x362edefa);
const RPI = f(0.3183099031), PIHI = f(3.141592979), PILO = f(3.178650942e-8);
const poly = (y: number, ysq: number, p1: number, p2: number, p3: number, p4: number) => {
  const r = f(f(f(f(f(f(f(p4 * ysq) + p3) * ysq) + p2) * ysq) + p1));
  return f(f(f(y * ysq) * r) + y);
};

/** libultra sinf. src: src/libultra/gu/sinf.c */
export function sinf(x: number): number {
  x = f(x);
  const m = (bitsOf(x) >> 22) & 0x1ff;
  if (m < 0xff) return m >= 0xe6 ? poly(x, f(x * x), P1, P2, P3, P4) : x;
  if (m < 0x136) {
    let fn = f(x * RPI);
    const n = Math.trunc(0 <= fn ? f(fn + 0.5) : f(fn - 0.5));
    fn = f(n);
    let y = f(x - f(fn * PIHI));
    y = f(y - f(fn * PILO));
    const r = poly(y, f(y * y), P1, P2, P3, P4);
    return n & 1 ? -r : r;
  }
  return x !== x ? NaN : 0;
}

/** libultra cosf: the sine of |x| + pi/2 by a reduction to the nearest half integer. src: src/libultra/gu/cosf.c */
export function cosf(x: number): number {
  x = f(x);
  if (((bitsOf(x) >> 22) & 0x1ff) < 0x136) {
    const xa = 0 < x ? x : -x;
    let t = f(f(xa * RPI) + 0.5);
    const n = Math.trunc(0 <= t ? f(t + 0.5) : f(t - 0.5));
    t = f(f(n) - 0.5);
    let y = f(xa - f(t * PIHI));
    y = f(y - f(t * PILO));
    const r = poly(y, f(y * y), P1, P2, P3, P4);
    return n & 1 ? -r : r;
  }
  return x !== x ? NaN : 0;
}

// sincos.s: gCosHalfPi, gSinCoef9-gSinCoef3 (and the same at gSinReducedCoef9), gSinInvPi, gSinPiHi, gSinPiLo
const HALF_PI = fromBits(0x3fc90fdb);
const S4 = fromBits(0x362edef8), S3 = fromBits(0xb94fb7ff | 0), S2 = fromBits(0x3c08876a), S1 = fromBits(0xbe2aaaa6 | 0);
const INV_PI = fromBits(0x3ea2f983), PI_HI = fromBits(0x40490fdb), PI_LO = fromBits(0x330885a3);
/** cvt.w.s in the default rounding mode: to the nearest, ties to even. */
const rint = (x: number) => {
  const r = Math.round(x);
  return r - x === 0.5 && r % 2 !== 0 ? r - 1 : r;
};

/** math_sin. src: src/game/Math/SinCos/sincos.s */
export function mathSin(x: number): number {
  x = f(x);
  const m = (bitsOf(x) >> 22) & 0x1ff;
  if (m < 0xff) return m < 0xe6 ? x : poly(x, f(x * x), S1, S2, S3, S4);
  if (!(m < 0x136)) return 0;
  const n = rint(f(INV_PI * x));
  const k = f(n);
  let y = f(x - f(PI_HI * k));
  y = f(y - f(PI_LO * k));
  // The reduced path multiplies in another order than the small one: ((r * y^2) * y) + y (sincos.s 0x150AD880-88).
  const ysq = f(y * y);
  const r = f(f(f(f(f(f(f(f(f(S4 * ysq) + S3) * ysq) + S2) * ysq) + S1) * ysq) * y) + y);
  return n & 1 ? -r : r;
}

/** math_cos: math_sin(x + pi/2). src: src/game/Math/SinCos/sincos.s */
export const mathCos = (x: number): number => mathSin(f(f(x) + HALF_PI));

/**
 * math_acosFixedAbs: acos of 0 <= x <= 0x7FFF, interpolated in the table of its range. For x from 32760 the C reads one
 * entry past gAcosTableFine: the .data padding of acostable.c, 0.
 */
function acosFixedAbs(x: number): number {
  let table: readonly number[];
  let shift: number;
  let mask: number;
  if (x >= 32736) {
    [table, shift, mask, x] = [ACOS_TABLES.fine, 3, 7, x - 32736];
  } else if (x >= 30720) {
    [table, shift, mask, x] = [ACOS_TABLES.medium, 5, 31, x - 30720];
  } else [table, shift, mask] = [ACOS_TABLES.coarse, 9, 511];
  const index = x >> shift;
  const lo = table[index];
  const hi = table[index + 1] ?? 0;
  return lo - (((lo - hi) * (x & mask)) >> shift);
}

/** math_acosFixed: acos of an s16 as a u16 (0x8000 = pi / 2), acos(-x) = 0xFFFF - acos(x). */
export function acosFixed(x: number): number {
  const a = acosFixedAbs(x >= 0 ? x : -x);
  return (x < 0 ? 0xffff - a : a) & 0xffff;
}

const PI = f(3.1415927410125732);
const ACOS_UNIT = f(PI / 65535);

/** math_acosLookup: acos in radians, x clamped to [-1, 1] and taken as an s16 (x * 32767, truncated). */
export function acosLookup(x: number): number {
  x = f(x);
  const fixed = x >= 1 ? 0x7fff : x <= -1 ? -0x7fff : Math.trunc(f(x * 32767));
  return f(acosFixed(fixed) * ACOS_UNIT);
}

/** math_atan2(y, x): the angle of (x, y) in radians, 0 to 2 pi, by the arc cosine table. */
export function mathAtan2(y: number, x: number): number {
  y = f(y);
  x = f(x);
  if (y === 0) return x >= 0 ? 0 : PI;
  if (x === 0) return y > 0 ? f(PI / 2) : f((3 * PI) / 2);
  let r = f(Math.sqrt(f(f(y * y) + f(x * x))));
  if (x < y) {
    r = acosLookup(f(x / r));
    if (y < 0) r = f(f(2 * PI) - r);
  } else {
    r = f(f(PI / 2) - acosLookup(f(y / r)));
    if (x < 0) r = f(PI - r);
    if (r < 0) r = f(r + f(2 * PI));
  }
  return r;
}
