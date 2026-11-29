// Safari on macOS reports a trackpad pinch as GestureEvents (gesturestart, gesturechange, gestureend), not as
// the ctrl+wheel events that Chrome and Firefox send. Without this file a pinch on a viewport zooms the whole
// page in Safari. installSafariPinch() turns each gesturechange into the ctrl+wheel event that the other
// browsers send, at the same target, so Viewport2D, the 3D camera rig and the timelines handle it as a pinch.
//
// A ctrl+wheel event with deltaY 0 goes first, at gesturestart: when no handler calls preventDefault on it, the
// pinch is not over a viewport, and Safari zooms the page as usual.
//
// The deltaY is chosen so that view2d.wheelZoom (gain 0.01 for a pinch) zooms by the gesture's own scale ratio.

interface GestureLike extends Event {
  scale: number;
  clientX: number;
  clientY: number;
}

/** The ctrl+wheel deltaY that zooms by `ratio` (view2d.wheelZoom: exp(-deltaY * 0.01)). */
export const pinchDelta = (ratio: number): number => -100 * Math.log(ratio);

export function installSafariPinch(root: EventTarget = document): () => void {
  if (!('GestureEvent' in globalThis) || typeof WheelEvent === 'undefined') return () => undefined;
  let last = 1;
  let target: EventTarget | null = null;
  const wheel = (g: GestureLike, deltaY: number) =>
    new WheelEvent('wheel', { deltaY, deltaMode: 0, ctrlKey: true, clientX: g.clientX, clientY: g.clientY, bubbles: true, cancelable: true, composed: true });
  const start = (e: Event) => {
    const g = e as GestureLike;
    last = 1;
    const probe = wheel(g, 0);
    (g.target ?? root).dispatchEvent(probe);
    target = probe.defaultPrevented ? g.target : null;
    if (target) g.preventDefault();
  };
  const change = (e: Event) => {
    const g = e as GestureLike;
    if (!target || !(g.scale > 0)) return;
    g.preventDefault();
    const ratio = g.scale / last;
    last = g.scale;
    if (Math.abs(ratio - 1) > 1e-4) target.dispatchEvent(wheel(g, pinchDelta(ratio)));
  };
  const end = (e: Event) => {
    if (target) e.preventDefault();
    target = null;
  };
  const opts = { capture: true, passive: false } as const;
  root.addEventListener('gesturestart', start, opts);
  root.addEventListener('gesturechange', change, opts);
  root.addEventListener('gestureend', end, opts);
  return () => {
    root.removeEventListener('gesturestart', start, opts);
    root.removeEventListener('gesturechange', change, opts);
    root.removeEventListener('gestureend', end, opts);
  };
}
