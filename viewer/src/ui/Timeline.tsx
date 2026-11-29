// The shared timeline viewport: wheel and pinch zoom the time axis toward the cursor, drag (or a
// trackpad's sideways scroll, or Shift+wheel) scrolls, and the −, + and Fit buttons and keys work as
// on the other viewports. A view keeps drawing its own lanes; it maps time to x with `tl.x()` and
// spreads `tl.bind` on the lane element.

import { useEffect, useRef, useState } from 'preact/hooks';
import { keyProps, useKeyScope } from './keys.ts';
import { clampWin, fullWin, panWin, timeAt, xAt, zoomWin, type Win } from './timewin.ts';
import { PAN_STEP, WheelGesture, wheelPixels, wheelZoom } from './view2d.ts';

export interface TimelineApi {
  win: Win;
  len: number;
  /** x (CSS px) of time t on a lane `width` wide. */
  x: (t: number, width: number) => number;
  /** Time at x on a lane `width` wide. */
  t: (x: number, width: number) => number;
  zoom: (k: number, frac?: number) => void;
  /** Scrolls by a fraction of the window (positive: later). */
  scroll: (frac: number) => void;
  fit: () => void;
  /** The whole axis is in view. */
  fitted: boolean;
  /** True when the last press on the lane was a drag (its click should not seek). */
  wasDrag: () => boolean;
  /** Handlers for the lane element (a canvas). */
  bind: {
    onWheel: (e: WheelEvent) => void;
    onPointerDown: (e: PointerEvent) => void;
    onPointerMove: (e: PointerEvent) => void;
    onPointerUp: (e: PointerEvent) => void;
    onPointerCancel: (e: PointerEvent) => void;
    onPointerEnter: (e: PointerEvent) => void;
    onPointerLeave: () => void;
    onFocus: (e: FocusEvent) => void;
    style: { touchAction: string };
  };
}

/**
 * A zoomable window over [0, len]. `min` is the shortest window (in the same units). Registers F,
 * 0, + and - and the arrow keys unless `keys` is false.
 */
export function useTimeline(len: number, opts: { min?: number; keys?: boolean } = {}): TimelineApi {
  const min = opts.min ?? len / 2000;
  const [win, setWinState] = useState<Win>(() => fullWin(len));
  const ref = useRef(win);
  ref.current = win;
  const setWin = (w: Win) => {
    ref.current = w;
    setWinState(w);
  };
  useEffect(() => setWin(fullWin(len)), [len]);

  const wheel = useRef(new WheelGesture());
  const pointers = useRef(new Map<number, number>());
  const drag = useRef<{ x: number; moved: boolean; pinch?: number } | null>(null);
  const dragged = useRef(false);

  const hovered = useRef(false);
  const lane = useRef<Element | null>(null);
  const near = () => hovered.current || (!!lane.current && document.activeElement === lane.current);
  const zoom = (k: number, frac = 0.5) => setWin(zoomWin(ref.current, len, k, frac, min));
  const scroll = (f: number) => setWin(panWin(ref.current, len, f * (ref.current.t1 - ref.current.t0), min));
  const fit = () => setWin(fullWin(len));

  const promote = useKeyScope(
    {
      fit: () => fit(),
      reset: () => fit(),
      zoomIn: () => zoom(1.5),
      zoomOut: () => zoom(1 / 1.5),
      // The arrows scroll only while the pointer or the focus is on the lane.
      panLeft: () => near() && (scroll(-PAN_STEP), true),
      panRight: () => near() && (scroll(PAN_STEP), true),
    },
    opts.keys !== false,
  );

  const width = (e: Event) => (e.currentTarget as HTMLElement).clientWidth || 1;
  const localX = (e: PointerEvent | WheelEvent) => e.clientX - (e.currentTarget as HTMLElement).getBoundingClientRect().left;

  const bind: TimelineApi['bind'] = {
    style: { touchAction: 'pan-y' },
    onPointerEnter: (e) => {
      hovered.current = true;
      lane.current = e.currentTarget as Element;
      promote();
    },
    onPointerLeave: () => (hovered.current = false),
    onFocus: (e) => {
      lane.current = e.currentTarget as Element;
      promote();
    },
    onWheel: (e) => {
      const w = width(e);
      const kind = e.shiftKey ? 'pan' : wheel.current.classify(e);
      if (kind === 'zoom') {
        e.preventDefault();
        zoom(wheelZoom(e), Math.max(0, Math.min(1, localX(e) / w)));
        return;
      }
      const [dx, dy] = wheelPixels(e);
      const d = e.shiftKey ? dx || dy : dx;
      // A vertical trackpad scroll over a lane scrolls the page.
      if (!d) return;
      e.preventDefault();
      const cur = ref.current;
      setWin(panWin(cur, len, (d / w) * (cur.t1 - cur.t0), min));
    },
    onPointerDown: (e) => {
      if (e.pointerType === 'mouse' && e.button !== 0) return;
      (e.currentTarget as HTMLElement).setPointerCapture?.(e.pointerId);
      pointers.current.set(e.pointerId, localX(e));
      dragged.current = false;
      if (pointers.current.size === 1) drag.current = { x: localX(e), moved: false };
      else if (pointers.current.size === 2 && drag.current) {
        const [a, b] = [...pointers.current.values()];
        drag.current.pinch = Math.abs(a - b);
        drag.current.moved = true;
      }
    },
    onPointerMove: (e) => {
      const d = drag.current;
      if (!d || !pointers.current.has(e.pointerId)) return;
      const x = localX(e);
      const w = width(e);
      const prev = pointers.current.get(e.pointerId)!;
      pointers.current.set(e.pointerId, x);
      if (pointers.current.size === 1) {
        if (Math.abs(x - d.x) > 3) d.moved = true;
        if (!d.moved) return;
        const cur = ref.current;
        setWin(panWin(cur, len, (-(x - prev) / w) * (cur.t1 - cur.t0), min));
      } else if (pointers.current.size === 2 && d.pinch) {
        const [a, b] = [...pointers.current.values()];
        const dist = Math.abs(a - b);
        if (dist > 4) zoom(dist / d.pinch, Math.max(0, Math.min(1, (a + b) / 2 / w)));
        d.pinch = dist;
      }
    },
    onPointerUp: (e) => {
      pointers.current.delete(e.pointerId);
      if (pointers.current.size === 0) {
        dragged.current = !!drag.current?.moved;
        drag.current = null;
      }
    },
    onPointerCancel: (e) => {
      pointers.current.delete(e.pointerId);
      if (pointers.current.size === 0) drag.current = null;
    },
  };

  const w = clampWin(win, len, min);
  return {
    win: w,
    len,
    x: (t, width) => xAt(w, t, width),
    t: (x, width) => timeAt(w, x, width),
    zoom,
    scroll,
    fit,
    fitted: w.t0 <= 0 && w.t1 >= len,
    wasDrag: () => dragged.current,
    bind,
  };
}

/** −, + and Fit for a timeline, with a readout of the visible part. */
export function TimelineTools(props: { tl: TimelineApi; format?: (t: number) => string; label?: string }) {
  const { tl } = props;
  const f = props.format ?? ((t: number) => String(Math.round(t)));
  return (
    <div class="vp-bar vp-tl" role="toolbar" aria-label={props.label ?? 'Timeline controls'}>
      <div class="seg vp-seg" role="group" aria-label="Zoom the time axis">
        <button {...keyProps('zoomOut', 'Zoom out the time axis')} onClick={() => tl.zoom(1 / 1.5)}>
          −
        </button>
        <button {...keyProps('zoomIn', 'Zoom in the time axis')} onClick={() => tl.zoom(1.5)}>
          +
        </button>
        <button {...keyProps('fit', 'Show the whole time axis')} onClick={tl.fit} disabled={tl.fitted}>
          Fit
        </button>
      </div>
      <span class="fine">{tl.fitted ? 'wheel to zoom, drag to scroll' : `${f(tl.win.t0)} – ${f(tl.win.t1)}`}</span>
    </div>
  );
}
