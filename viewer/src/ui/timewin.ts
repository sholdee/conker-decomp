// Pure math of the timeline viewports (waveforms, piano rolls, cue and event lanes): a visible window
// [t0, t1] of a time axis [0, len]. ui/Timeline.tsx binds it to the pointer, wheel and keys.

export interface Win {
  t0: number;
  t1: number;
}

/** Keeps a window inside [0, len] and at least `min` long. */
export function clampWin(w: Win, len: number, min: number): Win {
  const L = Math.max(len, 1e-9);
  let span = Math.min(L, Math.max(Math.min(min, L), w.t1 - w.t0));
  let t0 = w.t0;
  if (!Number.isFinite(t0)) t0 = 0;
  t0 = Math.max(0, Math.min(L - span, t0));
  if (!Number.isFinite(span)) span = L;
  return { t0, t1: t0 + span };
}

/** Zooms by k (> 1 zooms in) keeping the time at `frac` (0 = left edge, 1 = right edge) in place. */
export function zoomWin(w: Win, len: number, k: number, frac: number, min: number): Win {
  const span = w.t1 - w.t0;
  const t = w.t0 + frac * span;
  const ns = Math.min(len, Math.max(Math.min(min, len), span / k));
  return clampWin({ t0: t - frac * ns, t1: t - frac * ns + ns }, len, min);
}

/** Scrolls by dt (positive: later). */
export function panWin(w: Win, len: number, dt: number, min: number): Win {
  return clampWin({ t0: w.t0 + dt, t1: w.t1 + dt }, len, min);
}

export const fullWin = (len: number): Win => ({ t0: 0, t1: Math.max(len, 1e-9) });

/** Time at x (CSS px) of a lane `width` wide, and back. */
export const timeAt = (w: Win, x: number, width: number) => w.t0 + (x / Math.max(1, width)) * (w.t1 - w.t0);
export const xAt = (w: Win, t: number, width: number) => ((t - w.t0) / Math.max(1e-12, w.t1 - w.t0)) * width;
