// Pure math of the 2D viewport (ui/Viewport2D.tsx) and the wheel/gesture rules that the 2D, 3D and
// timeline viewports share. No DOM here, so the tests can run it in Node.
//
// A view is the world point at the centre of the viewport and a scale in CSS pixels per world unit.
// Screen coordinates are CSS pixels from the viewport's top-left corner. World y grows downwards, as
// on the screen; a plot whose axis points up flips its own coordinates.

import type { View2DState } from './hashstate.ts';

export type View2D = View2DState;
export interface Size {
  w: number;
  h: number;
}
export interface Bounds {
  x0: number;
  y0: number;
  x1: number;
  y1: number;
}

export const MIN_SCALE = 1e-6;
export const MAX_SCALE = 1e4;
/** Each zoom button press or +/- key. */
export const ZOOM_STEP = 1.5;
/** Each pan button press or arrow key, as a fraction of the viewport. */
export const PAN_STEP = 0.15;

const clampS = (s: number, lo = MIN_SCALE, hi = MAX_SCALE) => Math.min(hi, Math.max(lo, s));

export function toScreen(v: View2D, size: Size, wx: number, wy: number): [number, number] {
  return [size.w / 2 + (wx - v.x) * v.s, size.h / 2 + (wy - v.y) * v.s];
}

export function toWorld(v: View2D, size: Size, px: number, py: number): [number, number] {
  return [v.x + (px - size.w / 2) / v.s, v.y + (py - size.h / 2) / v.s];
}

/** Zooms by `k` keeping the world point under the screen point (px, py) in place. */
export function zoomAt(v: View2D, size: Size, k: number, px: number, py: number, lo?: number, hi?: number): View2D {
  const s = clampS(v.s * k, lo, hi);
  const [wx, wy] = toWorld(v, size, px, py);
  return { s, x: wx - (px - size.w / 2) / s, y: wy - (py - size.h / 2) / s };
}

/** Moves the content by (dx, dy) screen pixels (a drag to the right moves the content right). */
export function panBy(v: View2D, dx: number, dy: number): View2D {
  return { s: v.s, x: v.x - dx / v.s, y: v.y - dy / v.s };
}

/**
 * The view that shows all of `b` with a margin (a fraction of the viewport on each side).
 * `pixelArt`: a scale of one or more device pixels per texel is rounded down to a whole number of
 * device pixels, so every texel has the same size on screen.
 */
export function fitView(b: Bounds, size: Size, opts: { margin?: number; dpr?: number; pixelArt?: boolean; maxScale?: number } = {}): View2D {
  const m = opts.margin ?? 0.04;
  const bw = Math.max(b.x1 - b.x0, 1e-9);
  const bh = Math.max(b.y1 - b.y0, 1e-9);
  let s = Math.min((size.w * (1 - 2 * m)) / bw, (size.h * (1 - 2 * m)) / bh);
  if (opts.maxScale) s = Math.min(s, opts.maxScale);
  if (opts.pixelArt) {
    const dpr = opts.dpr ?? 1;
    const dev = s * dpr;
    if (dev >= 1) s = Math.floor(dev) / dpr;
  }
  return { x: (b.x0 + b.x1) / 2, y: (b.y0 + b.y1) / 2, s: clampS(s) };
}

/** 100%: one texel (world unit) per device pixel, keeping the centre. */
export function actualSize(v: View2D, dpr: number): View2D {
  return { ...v, s: 1 / (dpr || 1) };
}

/**
 * The translation that draws world (0, 0), rounded to whole device pixels so a pixel-art image keeps
 * square texels. Returns [tx, ty] in CSS pixels.
 */
export function snappedOrigin(v: View2D, size: Size, dpr: number): [number, number] {
  const [x, y] = toScreen(v, size, 0, 0);
  return [Math.round(x * dpr) / dpr, Math.round(y * dpr) / dpr];
}

// ---- wheel and pinch ----------------------------------------------------------------------------

export interface WheelLike {
  deltaX: number;
  deltaY: number;
  deltaMode: number;
  ctrlKey?: boolean;
  metaKey?: boolean;
  shiftKey?: boolean;
  /** Non-standard (Chrome, Safari, Firefox): -120 per notch of a mouse wheel, -3 x deltaY on a trackpad. */
  wheelDeltaY?: number;
  timeStamp?: number;
}

/** Wheel delta in pixels (line and page modes scaled). */
export function wheelPixels(e: WheelLike): [number, number] {
  const k = e.deltaMode === 1 ? 16 : e.deltaMode === 2 ? 400 : 1;
  return [e.deltaX * k, e.deltaY * k];
}

/** Zoom factor of one wheel event: a pinch (ctrl+wheel) is finer-grained, so it gets more gain. */
export function wheelZoom(e: WheelLike): number {
  const [, dy] = wheelPixels(e);
  const gain = e.ctrlKey || e.metaKey ? 0.01 : 0.0015;
  return Math.exp(-Math.max(-400, Math.min(400, dy)) * gain);
}

/**
 * What a wheel event means. A pinch on a trackpad arrives as ctrl+wheel: zoom. A two-finger scroll
 * on a trackpad pans; a mouse wheel zooms. They are told apart by a horizontal component (mice do not
 * have one) or by wheelDeltaY being -3 x deltaY (Chrome and Safari trackpads). `sticky` is the kind of
 * the previous event of the same gesture (under 300 ms ago), so a scroll that starts horizontal and
 * turns vertical keeps panning.
 */
export function wheelKind(e: WheelLike, sticky?: 'pan' | 'zoom'): 'pan' | 'zoom' {
  if (e.ctrlKey || e.metaKey) return 'zoom';
  if (sticky) return sticky;
  if (e.deltaMode === 0 && e.deltaX !== 0) return 'pan';
  if (e.deltaMode === 0 && e.wheelDeltaY !== undefined && e.wheelDeltaY !== 0 && e.wheelDeltaY === -3 * e.deltaY) return 'pan';
  return 'zoom';
}

/** Keeps the kind of a wheel gesture across its events. */
export class WheelGesture {
  private kind: 'pan' | 'zoom' | undefined;
  private last = -1e9;
  classify(e: WheelLike, now = e.timeStamp ?? Date.now()): 'pan' | 'zoom' {
    const sticky = now - this.last < 300 ? this.kind : undefined;
    // A pinch is always a zoom; do not let it turn the rest of a scroll into one.
    const k = wheelKind(e, e.ctrlKey || e.metaKey ? undefined : sticky);
    if (!(e.ctrlKey || e.metaKey)) this.kind = k;
    this.last = now;
    return k;
  }
}

/** Two pointers: their centre and distance. */
export function pinchOf(a: { x: number; y: number }, b: { x: number; y: number }): { cx: number; cy: number; d: number } {
  return { cx: (a.x + b.x) / 2, cy: (a.y + b.y) / 2, d: Math.hypot(a.x - b.x, a.y - b.y) };
}
