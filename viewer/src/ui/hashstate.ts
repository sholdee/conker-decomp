// Shareable view state in the URL hash: #/a/<asset id>?<params>. The route part is what App reads;
// views keep their camera, 2D pan/zoom and display options in the params, so a copied link opens the
// same view. Writes use history.replaceState (throttled), so moving the camera adds no history entries
// and fires no hashchange. The encoders here are pure (tested in test/viewport.test.ts).

export type Params = Record<string, string>;

/** Splits '#/a/tex/12?v=1,2,3' into the route ('/a/tex/12', decoded) and its params. */
export function parseHash(hash: string): { route: string; params: Params } {
  const h = hash.startsWith('#') ? hash.slice(1) : hash;
  const q = h.indexOf('?');
  const rawRoute = q < 0 ? h : h.slice(0, q);
  let route = rawRoute;
  try {
    route = decodeURIComponent(rawRoute);
  } catch {
    /* keep it raw */
  }
  const params: Params = {};
  if (q >= 0) for (const [k, v] of new URLSearchParams(h.slice(q + 1))) params[k] = v;
  return { route, params };
}

/** Encodes an asset route the way App.openAsset does (slashes stay readable). */
export function assetRoute(id: string): string {
  return '/a/' + encodeURIComponent(id).replace(/%2F/g, '/');
}

/** '#'+route+'?'+params, with the params sorted for stable links and commas left readable. */
export function formatHash(route: string, params: Params): string {
  const keys = Object.keys(params)
    .filter((k) => params[k] !== '')
    .sort();
  if (!keys.length) return '#' + route;
  const q = keys.map((k) => `${encodeURIComponent(k)}=${encodeURIComponent(params[k]).replace(/%2C/g, ',')}`).join('&');
  return `#${route}?${q}`;
}

/** A number in few characters: 0.1 units past 1000, 0.001 past 1, else `digits` significant digits. */
export function num(x: number, digits = 4): string {
  if (!Number.isFinite(x)) return '0';
  const a = Math.abs(x);
  const s = a >= 1000 ? x.toFixed(1) : a >= 1 ? x.toFixed(3) : a < 1e-9 ? '0' : x.toPrecision(digits);
  // Drop trailing zeros and a bare point; '-0' -> '0'.
  const t = s.includes('.') && !s.includes('e') ? s.replace(/0+$/, '').replace(/\.$/, '') : s;
  return t === '-0' ? '0' : t;
}

function nums(s: string | undefined, n: number): number[] | null {
  if (!s) return null;
  const a = s.split(',').map(Number);
  return a.length === n && a.every(Number.isFinite) ? a : null;
}

// ---- 3D camera --------------------------------------------------------------------------------------

export type Preset = 'front' | 'back' | 'left' | 'right' | 'top' | 'bottom';
export const PRESETS: Preset[] = ['front', 'back', 'left', 'right', 'top', 'bottom'];

export interface CameraState {
  pos: [number, number, number];
  target: [number, number, number];
  ortho: boolean;
  /** Orthographic zoom factor (1 = the frustum set when switching to ortho). */
  zoom?: number;
  /** Half the height of the orthographic frustum at zoom 1, in world units. */
  height?: number;
  /** The preset the camera was last snapped to, while it has not been rotated since. */
  preset?: Preset;
}

/** cam=px,py,pz,tx,ty,tz[,o,height,zoom]&pre=front */
export function encodeCamera(c: CameraState): Params {
  const v = [...c.pos, ...c.target].map((x) => num(x));
  if (c.ortho) v.push('o', num(c.height ?? 1), num(c.zoom ?? 1));
  const p: Params = { cam: v.join(',') };
  if (c.preset) p.pre = c.preset;
  return p;
}

export function decodeCamera(p: Params): CameraState | null {
  const parts = (p.cam ?? '').split(',');
  const pre = PRESETS.includes(p.pre as Preset) ? (p.pre as Preset) : undefined;
  const six = nums(parts.slice(0, 6).join(','), 6);
  if (!six) return null;
  const c: CameraState = { pos: [six[0], six[1], six[2]], target: [six[3], six[4], six[5]], ortho: parts[6] === 'o', preset: pre };
  if (c.ortho) {
    const hz = nums(parts.slice(7, 9).join(','), 2);
    c.height = hz && hz[0] > 0 ? hz[0] : 1;
    c.zoom = hz && hz[1] > 0 ? hz[1] : 1;
  }
  return c;
}

/** A preset alone in the link (#…?pre=top, with or without &o=1): the viewer frames the model from that side. */
export function decodePresetOnly(p: Params): { preset: Preset; ortho: boolean } | null {
  if (p.cam || !PRESETS.includes(p.pre as Preset)) return null;
  return { preset: p.pre as Preset, ortho: p.o === '1' };
}

// ---- 2D view ------------------------------------------------------------------------------------

export interface View2DState {
  /** World point at the centre of the viewport. */
  x: number;
  y: number;
  /** CSS pixels per world unit. */
  s: number;
}

/** v=x,y,scale */
export function encodeView2D(v: View2DState, key = 'v'): Params {
  return { [key]: [num(v.x), num(v.y), num(v.s, 5)].join(',') };
}

export function decodeView2D(p: Params, key = 'v'): View2DState | null {
  const a = nums(p[key], 3);
  return a && a[2] > 0 ? { x: a[0], y: a[1], s: a[2] } : null;
}

// ---- flags and lists ----------------------------------------------------------------------------

export const encodeFlag = (on: boolean, dflt: boolean): string => (on === dflt ? '' : on ? '1' : '0');
export const decodeFlag = (s: string | undefined, dflt: boolean): boolean => (s === '1' ? true : s === '0' ? false : dflt);
/** A set of small integers as '1,4-7,9' (ranges keep long part lists short). */
export function encodeList(xs: Iterable<number>): string {
  const a = [...new Set(xs)].sort((x, y) => x - y);
  const out: string[] = [];
  for (let i = 0; i < a.length; ) {
    let j = i;
    while (j + 1 < a.length && a[j + 1] === a[j] + 1) j++;
    out.push(j > i + 1 ? `${a[i]}-${a[j]}` : j === i + 1 ? `${a[i]},${a[j]}` : `${a[i]}`);
    i = j + 1;
  }
  return out.join(',');
}
export function decodeList(s: string | undefined): number[] | null {
  if (s === undefined) return null;
  if (s === '' || s === '-') return [];
  const out: number[] = [];
  for (const part of s.split(',')) {
    const m = /^(\d+)(?:-(\d+))?$/.exec(part);
    if (!m) return null;
    const a = Number(m[1]);
    const b = m[2] === undefined ? a : Number(m[2]);
    if (b < a || b - a > 100000) return null;
    for (let i = a; i <= b; i++) out.push(i);
  }
  return out;
}

// ---- browser side -------------------------------------------------------------------------------

/** The params of the current location (empty outside a browser). */
export function currentParams(): Params {
  return typeof location === 'undefined' ? {} : parseHash(location.hash).params;
}

let pending: { route: string; patch: Params } | null = null;
let timer: ReturnType<typeof setTimeout> | null = null;
let lastWrite = 0;
const THROTTLE = 250;

function flush() {
  timer = null;
  if (!pending) return;
  const { route, patch } = pending;
  pending = null;
  const cur = parseHash(location.hash);
  // The user opened another asset since: the state belongs to the old one.
  if (cur.route !== route) return;
  const next = { ...cur.params };
  for (const [k, v] of Object.entries(patch)) {
    if (v === '') delete next[k];
    else next[k] = v;
  }
  const h = formatHash(cur.route, next);
  if (h !== location.hash) history.replaceState(history.state, '', h);
  lastWrite = Date.now();
}

/**
 * Merges `patch` into the params of the hash (an empty string removes a key), throttled, with
 * replaceState. `assetId` guards against writing onto the link of an asset opened since.
 */
export function writeParams(assetId: string, patch: Params) {
  if (typeof location === 'undefined') return;
  const route = '/a/' + assetId;
  if (pending && pending.route === route) Object.assign(pending.patch, patch);
  else {
    if (pending) flush();
    pending = { route, patch: { ...patch } };
  }
  if (timer) return;
  timer = setTimeout(flush, Math.max(0, THROTTLE - (Date.now() - lastWrite)));
}
