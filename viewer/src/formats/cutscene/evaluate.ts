// Track evaluation, ported from src/game/Cutscene/Sequence/sequence.c so that playback can sample any
// track at any time: channel interpolation (cutscene_evalTracks), path arc length (cutscene_measurePath,
// cutscene_cacheSegment), position and heading along the path (cutscene_findPathSegment,
// cutscene_getTrackPos, cutscene_getTrackHeading, cutscene_getSegmentKeys).
//
// The game computes in f32; Math.fround keeps the steps that decide control flow (the 0.01 t steps,
// the arc-length sums) in single precision. math_atan2 uses an acos lookup table in the game; the port
// uses Math.acos, so headings can differ in the last fraction of a degree.
//
// Runtime-only inputs are not modelled: cutscene_anchorPaths moves type-6 / type-7 paths to a live
// object or to the anchor gCutsceneAnchorPos (the identity when no anchor is set, which is what a
// standalone view shows), and gCutsceneAnchorTurn (the default yaw) is 0.

import { CHANNEL_FIELDS } from './commands.ts';
import type { PathKey, SeqFile } from './seqfile.ts';
import { timeEvents } from './timeline.ts';

const f = Math.fround;
const UNSET = -9999;

/** SeqTrackState (include/structs.h). */
export interface TrackState {
  x: number;
  y: number;
  z: number;
  pitch: number;
  yaw: number;
  roll: number;
  unk18: number;
  unk1C: number;
  unk20: number;
  unk24: number;
  unk28: number;
  unk2C: number;
  unk30: number;
  unk34: number;
  yOffset: number;
  unk3C: number;
  unk40: number;
  /** Channel 10 after evaluation (not stored by the game). */
  pathPercent: number;
}

/** SeqTrackPath without the per-segment cache (computed on demand). */
export interface MeasuredPath {
  length: number;
  keyDistance: number[];
}

type Vec3 = [number, number, number];

/** cutscene_getSegmentKeys: keys key-1 .. key+2 as points; a missing end repeats the nearest key. */
export function segmentKeys(keys: PathKey[], key: number): [Vec3, Vec3, Vec3, Vec3] {
  // src: src/game/Cutscene/Sequence/sequence.c:cutscene_getSegmentKeys
  const n = keys.length;
  const p = (i: number): Vec3 => {
    const k = keys[Math.max(0, Math.min(n - 1, i))];
    return [k.x, k.y, k.z];
  };
  const p1 = p(key);
  const p2 = p(key + 1);
  const p0 = key - 1 >= 0 ? p(key - 1) : p1;
  const p3 = key + 2 < n ? p(key + 2) : p2;
  return [p0, p1, p2, p3];
}

/** Cubic coefficients of a Catmull-Rom segment: point = ((a t + b) t + c) t + d. */
function cubic(pts: [Vec3, Vec3, Vec3, Vec3]) {
  // src: sequence.c:cutscene_cacheSegment (same as math_catmullRom per axis)
  const a: Vec3 = [0, 0, 0], b: Vec3 = [0, 0, 0], c: Vec3 = [0, 0, 0], d: Vec3 = [0, 0, 0];
  for (let j = 0; j < 3; j++) {
    a[j] = f(f(f(f(-0.5 * pts[0][j]) + f(1.5 * pts[1][j])) + f(-1.5 * pts[2][j])) + f(0.5 * pts[3][j]));
    b[j] = f(f(f(pts[0][j] + f(-2.5 * pts[1][j])) + f(pts[2][j] + pts[2][j])) + f(-0.5 * pts[3][j]));
    c[j] = f(f(-0.5 * pts[0][j]) + f(0.5 * pts[2][j]));
    d[j] = pts[1][j];
  }
  return { a, b, c, d };
}

const at = (q: ReturnType<typeof cubic>, t: number): Vec3 =>
  [0, 1, 2].map((j) => f(f(f(f(f(q.a[j] * t) + q.b[j]) * t) + q.c[j]) * t + q.d[j])) as Vec3;

const T_STEP = f(0.009999999776);

/** cutscene_measurePath: distance at each key and the total length. */
export function measurePath(keys: PathKey[]): MeasuredPath | null {
  // src: sequence.c:cutscene_measurePath
  const n = keys.length;
  if (n < 2) return null;
  let len = 0;
  const keyDistance: number[] = [];
  for (let i = 0; i < n - 1; i++) {
    keyDistance[i] = len;
    const pts = segmentKeys(keys, i);
    if (keys[i].linear === 0) {
      const q = cubic(pts);
      let prev: Vec3 = q.d;
      for (let t = f(0.01); t <= 1; t = f(t + f(0.01))) {
        const cur = at(q, t);
        const d = f(f(f(cur[0] - prev[0]) ** 2) + f(f(f(cur[1] - prev[1]) ** 2) + f(f(cur[2] - prev[2]) ** 2)));
        if (d !== 0) len = f(len + f(Math.sqrt(d)));
        prev = cur;
      }
    } else {
      const dx = f(pts[2][0] - pts[1][0]), dy = f(pts[2][1] - pts[1][1]), dz = f(pts[2][2] - pts[1][2]);
      len = f(len + f(Math.sqrt(f(f(dz * dz) + f(f(dx * dx) + f(dy * dy))))));
    }
  }
  keyDistance[n - 1] = len;
  return { length: len, keyDistance };
}

/** cutscene_cacheSegment: the cubic and the 101-sample arc-length table (absolute distances). */
function segmentArc(keys: PathKey[], path: MeasuredPath, segment: number) {
  // src: sequence.c:cutscene_cacheSegment
  const q = cubic(segmentKeys(keys, segment));
  const arc: number[] = [path.keyDistance[segment]];
  let total = arc[0];
  let prev: Vec3 = q.d;
  for (let t = T_STEP; t <= 1; t = f(t + T_STEP)) {
    const cur = at(q, t);
    const d = f(f(f(cur[0] - prev[0]) ** 2) + f(f(f(cur[1] - prev[1]) ** 2) + f(f(cur[2] - prev[2]) ** 2)));
    if (d !== 0) total = f(total + f(Math.sqrt(d)));
    arc.push(total);
    prev = cur;
  }
  return { q, arc };
}

function binarySearch(table: number[], last: number, dist: number): number {
  // The search of cutscene_findPathSegment: stops at the first visited i with table[i] <= dist <= table[i+1].
  let lo = 0, hi = last, i = 0;
  do {
    i = (lo + hi) >> 1;
    if (dist < table[i]) hi = i - 1;
    else lo = i + 1;
    if (table[i] <= dist && dist <= table[i + 1]) break;
  } while (hi >= lo);
  // The C can stop on the last entry and then read one past it; keep the last real segment.
  return Math.max(0, Math.min(i, last - 1));
}

/** cutscene_findPathSegment: the two points bracketing distance `dist` and the segment index. */
function findSegment(keys: PathKey[], path: MeasuredPath, dist: number) {
  // src: sequence.c:cutscene_findPathSegment
  const key = binarySearch(path.keyDistance, keys.length - 1, dist);
  const pts = segmentKeys(keys, key);
  if (keys[key].linear === 0) {
    const { q, arc } = segmentArc(keys, path, key);
    const sample = binarySearch(arc, arc.length - 1, dist);
    const a = at(q, f(sample * 0.01));
    const b = at(q, f((sample + 1) * 0.01));
    return { key, linear: false, a, b, arc0: arc[sample], arc1: arc[sample + 1] };
  }
  const span = f(path.keyDistance[key + 1] - path.keyDistance[key]);
  const u = span !== 0 ? f(f(dist - path.keyDistance[key]) / span) : 0;
  const p: Vec3 = [0, 1, 2].map((j) => f(f(f(pts[2][j] - pts[1][j]) * u) + pts[1][j])) as Vec3;
  return { key, linear: true, a: p, b: p, arc0: 0, arc1: 0, p1: pts[1], p2: pts[2] };
}

/** cutscene_getTrackPos: position at `percent` (0-100) of the path length. */
export function pathPosition(keys: PathKey[], path: MeasuredPath | null, percent: number): Vec3 | null {
  // src: sequence.c:cutscene_getTrackPos
  if (!path || keys.length < 2) return null;
  const pc = Math.min(100, Math.max(0, percent));
  const dist = f(f(path.length * pc) * f(0.009999999776));
  const s = findSegment(keys, path, dist);
  if (s.linear) return s.a;
  const span = f(s.arc1 - s.arc0);
  const r = span !== 0 ? f(f(dist - s.arc0) / span) : 0;
  return [0, 1, 2].map((j) => f(s.a[j] + f(f(s.b[j] - s.a[j]) * r))) as Vec3;
}

/** math_atan2(x, z): the angle from +z towards +x in [0, 2pi). */
export function gameAtan2(x: number, z: number): number {
  // src: src/game/Math/Atan2/atan2.c:math_atan2 (acos lookup replaced by Math.acos)
  if (x === 0) return z >= 0 ? 0 : Math.PI;
  if (z === 0) return x > 0 ? Math.PI / 2 : (3 * Math.PI) / 2;
  const a = Math.atan2(x, z);
  return a < 0 ? a + 2 * Math.PI : a;
}

/** cutscene_getTrackHeading: heading in degrees at `percent` of the path. On a curved segment the C
 *  takes start - end of the arc sample (the reverse direction); on a straight one end - start. */
export function pathHeading(keys: PathKey[], path: MeasuredPath | null, percent: number): number | null {
  // src: sequence.c:cutscene_getTrackHeading
  if (!path || keys.length < 2) return null;
  const pc = Math.min(100, Math.max(0, percent));
  const dist = f(f(path.length * pc) * f(0.009999999776));
  const s = findSegment(keys, path, dist);
  let dx: number, dz: number;
  if (!s.linear) {
    dx = s.a[0] - s.b[0];
    dz = s.a[2] - s.b[2];
  } else {
    dx = s.p2![0] - s.p1![0];
    dz = s.p2![2] - s.p1![2];
  }
  return f(gameAtan2(dx, dz) * 57.29577637);
}

/** math_catmullRom over p[0..3]. */
export function catmullRom(p: number[], t: number): number {
  // src: src/game/Math/CatmullRom/catmullrom.c:math_catmullRom
  const a = f(f(f(f(-0.5 * p[0]) + f(1.5 * p[1])) + f(-1.5 * p[2])) + f(0.5 * p[3]));
  const b = f(f(f(p[0] + f(-2.5 * p[1])) + f(p[2] + p[2])) + f(-0.5 * p[3]));
  const c = f(f(-0.5 * p[0]) + f(0.5 * p[2]));
  return f(f(f(f(f(a * t) + b) * t) + c) * t + p[1]);
}

/** Channel values of a track at `time` (cutscene_evalTracks' inner loop); -9999 = no key. */
export function channelValues(file: SeqFile, track: number, time: number): number[] {
  // src: sequence.c:cutscene_evalTracks
  const keys = file.channels[track] ?? [];
  const prevTime = new Array(15).fill(UNSET), nextTime = new Array(15).fill(UNSET), nextKey = new Array(15).fill(UNSET);
  const prevInterp = new Array(15).fill(1), numKeys = new Array(15).fill(0);
  const first = new Array(15).fill(UNSET), last = new Array(15).fill(UNSET);
  for (const k of keys) {
    const ch = k.channel;
    if (ch >= 15) continue;
    if (nextKey[ch] === UNSET) {
      if (k.time >= time) {
        nextKey[ch] = numKeys[ch];
        nextTime[ch] = k.time;
      } else {
        prevInterp[ch] = k.interp;
        prevTime[ch] = k.time;
      }
    }
    last[ch] = k.value;
    if (first[ch] === UNSET) first[ch] = k.value;
    numKeys[ch]++;
  }
  const value = new Array(15).fill(UNSET);
  const byChannel = (j: number) => keys.filter((k) => k.channel === j);
  for (let j = 0; j < 15; j++) {
    if (prevTime[j] === UNSET && nextTime[j] === UNSET) continue;
    if (prevTime[j] === UNSET) value[j] = first[j];
    else if (nextTime[j] === UNSET) value[j] = last[j];
    else {
      const t = f((time - prevTime[j]) / (nextTime[j] - prevTime[j]));
      const list = byChannel(j);
      const n = nextKey[j];
      if (prevInterp[j] === 0) {
        // Up to 4 keys n-2 .. n+1; a missing end repeats its neighbour.
        const p1 = list[n - 1].value, p2 = list[n].value;
        const p0 = n - 2 >= 0 ? list[n - 2].value : p1;
        const p3 = n + 1 < numKeys[j] ? list[n + 1].value : p2;
        value[j] = catmullRom([p0, p1, p2, p3], t);
      } else {
        const a = list[n - 1].value, b = list[n].value;
        value[j] = f(f(f(b - a) * t) + a);
      }
    }
  }
  return value;
}

/** Whether slot `slot` of gSeqActiveEvents is set for the track at `time` (type 0x11 events,
 *  dispatched in order: the last one at or before `time` decides). */
export function activeSlot(file: SeqFile, track: number, slot: number, time: number): boolean {
  // src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2 (type 0x11)
  let on = false;
  for (const e of timeEvents(file.events[track] ?? [])) {
    if (e.type !== 0x11 || e.value !== slot || e.time > time) continue;
    on = e.a4 !== 0;
  }
  return on;
}

/** cutscene_evalTracks for one track at `time`. */
export function evalTrack(file: SeqFile, paths: (MeasuredPath | null)[], track: number, time: number): TrackState {
  // src: sequence.c:cutscene_evalTracks
  const keys = file.paths[track] ?? [];
  const type = file.infos[track]?.type ?? 0;
  const s: TrackState = {
    x: keys.length ? keys[0].x : 0,
    y: keys.length ? keys[0].y : 0,
    z: keys.length ? keys[0].z : 0,
    pitch: 0, yaw: 0, roll: 0,
    unk18: UNSET, unk1C: UNSET, unk20: UNSET, unk24: 0, unk28: 0, unk2C: 0,
    unk30: UNSET, unk34: 0, yOffset: 0, unk3C: UNSET, unk40: UNSET, pathPercent: 0,
  };
  if (type === 4) Object.assign(s, { pitch: 64, yaw: 0, roll: 20, unk18: 255, unk1C: 62.5, unk20: 50, unk24: 0, unk28: 0, unk2C: 0, unk34: 0 });
  if (type === 1) s.unk34 = UNSET;
  else if (type === 2) s.unk34 = 255;
  else if (type === 5) Object.assign(s, { unk18: 32, unk1C: 32, unk34: 1 });
  else if (type === 3) Object.assign(s, { unk18: UNSET, unk1C: UNSET, unk20: UNSET, unk34: 255 });
  // The game leaves unk34 (and for lights unk30/unk3C/unk40) as they were for the other types; the
  // port starts them at 0 / -9999. Tracks past numChannelLists, or with a missing list, get no
  // channel evaluation here (the game may see a stale list pointer with 0 keys).
  if (!file.channels[track]) return s;
  const v = channelValues(file, track, time);
  if (v[10] === UNSET) v[10] = 0;
  s.pathPercent = v[10];
  if (activeSlot(file, track, 0, time)) {
    const h = pathHeading(keys, paths[track], v[10]);
    if (h !== null) s.yaw = h;
  } else if (v[7] !== UNSET) s.yaw = v[7];
  const set = (j: number, field: keyof TrackState) => {
    if (v[j] !== UNSET) s[field] = v[j];
  };
  for (let j = 0; j < 15; j++) if (j !== 7 && j !== 10) set(j, CHANNEL_FIELDS[j] as keyof TrackState);
  const p = pathPosition(keys, paths[track], v[10]);
  if (p) [s.x, s.y, s.z] = p;
  return s;
}

/** Everything evalTrack needs that does not depend on time. */
export function measureAll(file: SeqFile): (MeasuredPath | null)[] {
  return file.paths.map((k) => (k ? measurePath(k) : null));
}
