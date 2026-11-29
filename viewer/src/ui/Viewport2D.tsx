// The 2D viewport that every image, glyph sheet and plot uses: drag to pan, wheel or pinch to zoom
// toward the cursor, a trackpad's two-finger scroll pans, double-click fits, the shared buttons
// (pan, zoom, Fit, 100%, PNG) and hotkeys, and the view kept in the URL hash.
//
// The owner draws its content in world units through `draw`; the viewport owns the canvas, its size
// and the view (pure math in ui/view2d.ts). For pixel art, `pixelArt` turns smoothing off, rounds
// the origin to device pixels and adds the 100% button (one texel per device pixel).

import type { ComponentChildren } from 'preact';
import { useEffect, useLayoutEffect, useMemo, useRef, useState } from 'preact/hooks';
import { currentParams, decodeView2D, encodeView2D, parseHash, writeParams } from './hashstate.ts';
import { useKeyScope } from './keys.ts';
import { useThemeTick } from './theme.ts';
import { actualSize, fitView, panBy, PAN_STEP, pinchOf, snappedOrigin, toScreen, toWorld, WheelGesture, wheelPixels, wheelZoom, zoomAt, type Bounds, type Size, type View2D } from './view2d.ts';
import { NavButtons } from './ViewportControls.tsx';

export interface Frame2D {
  v: View2D;
  size: Size;
  /** Device pixels per CSS pixel of this drawing (2x a screenshot doubles it). */
  dpr: number;
  toScreen(wx: number, wy: number): [number, number];
  toWorld(px: number, py: number): [number, number];
  /** Sets the transform to world units (origin on a device pixel; no smoothing for pixel art). */
  world(g: CanvasRenderingContext2D): void;
  /** Sets the transform back to CSS pixels. */
  screen(g: CanvasRenderingContext2D): void;
  /** A CSS variable of the current theme. */
  css(name: string): string;
}

export interface PointerInfo {
  /** World position. */
  wx: number;
  wy: number;
  /** Screen position (CSS px from the viewport's corner). */
  px: number;
  py: number;
  /** Scale (CSS px per world unit) and viewport size, to turn pixel distances into world ones. */
  s: number;
  size: Size;
}

export interface Viewport2DProps {
  /** Extent of the content in world units (what Fit shows). */
  bounds: Bounds | null;
  draw: (g: CanvasRenderingContext2D, f: Frame2D) => void;
  /** aria-label of the canvas. */
  label: string;
  pixelArt?: boolean;
  /** What is behind the content: a checkerboard (transparent pixels; PNGs keep alpha), the page colour, or nothing. */
  background?: 'checker' | 'bg' | 'none';
  /** CSS height (the viewport can be resized by its corner). */
  height?: string;
  /** Keep the view in the URL hash under this key. */
  hashKey?: string;
  /** The asset whose link holds the view (default: the asset of the route when the data was set). */
  assetId?: string;
  /** A change of this value fits the view again (new data). */
  resetKey?: unknown;
  /** Start at 100% instead of Fit (pixel art that is larger than the viewport). */
  initial?: 'fit' | 'actual';
  /** Largest scale Fit may choose, in CSS pixels per world unit. */
  maxFit?: number;
  onHover?: (p: PointerInfo | null) => void;
  onClick?: (p: PointerInfo) => void;
  /** File name stem of screenshots. */
  shotName?: string;
  /** Register the hotkeys (default true). */
  keys?: boolean;
  /** Extra buttons shown with the navigation buttons. */
  tools?: ComponentChildren;
  /** Absolutely positioned overlays (tooltips). */
  children?: ComponentChildren;
  class?: string;
}

const cssOf = (el: Element) => {
  const cs = getComputedStyle(el);
  return (name: string) => cs.getPropertyValue(name).trim() || '#888';
};

export function Viewport2D(p: Viewport2DProps) {
  const wrap = useRef<HTMLDivElement>(null);
  const cv = useRef<HTMLCanvasElement>(null);
  const [size, setSize] = useState<Size>({ w: 0, h: 0 });
  const dpr = typeof devicePixelRatio === 'number' && devicePixelRatio > 0 ? devicePixelRatio : 1;
  // null: automatic (Fit or 100%), so a resize keeps the content fitted until the user moves the view.
  const [view, setViewState] = useState<View2D | null>(() => (p.hashKey ? decodeView2D(currentParams(), p.hashKey) : null));
  const theme = useThemeTick();
  const assetId = useMemo(() => {
    if (p.assetId) return p.assetId;
    const r = typeof location === 'undefined' ? '' : parseHash(location.hash).route;
    return r.startsWith('/a/') ? r.slice(3) : undefined;
  }, [p.assetId, p.resetKey]);

  const auto = (): View2D => {
    const b = p.bounds ?? { x0: 0, y0: 0, x1: 1, y1: 1 };
    if (!size.w || !size.h) return { x: (b.x0 + b.x1) / 2, y: (b.y0 + b.y1) / 2, s: 1 };
    const fit = fitView(b, size, { dpr, pixelArt: p.pixelArt, maxScale: p.maxFit });
    return p.initial === 'actual' ? actualSize(fit, dpr) : fit;
  };
  const v = view ?? auto();
  const vRef = useRef(v);
  vRef.current = v;
  const setView = (n: View2D | null) => {
    if (n) vRef.current = n;
    setViewState(n);
  };

  // Size of the viewport.
  useLayoutEffect(() => {
    const el = wrap.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setSize({ w: el.clientWidth, h: el.clientHeight }));
    ro.observe(el);
    setSize({ w: el.clientWidth, h: el.clientHeight });
    return () => ro.disconnect();
  }, []);

  // New data: fit again (not on the first run, which may restore a view from the link).
  const first = useRef(true);
  const lastAsset = useRef(assetId);
  useEffect(() => {
    if (first.current) {
      first.current = false;
      return;
    }
    // Another asset (the view stayed mounted): take its link's view, if any; the same asset with new
    // data (a format override): fit.
    const moved = assetId !== lastAsset.current;
    lastAsset.current = assetId;
    setView((moved && p.hashKey && decodeView2D(currentParams(), p.hashKey)) || null);
  }, [p.resetKey]);

  // The URL: write the view while it moves; follow a link pasted for the same asset.
  useEffect(() => {
    if (!p.hashKey || !assetId) return;
    writeParams(assetId, view ? encodeView2D(view, p.hashKey) : { [p.hashKey]: '' });
  }, [view, p.hashKey, assetId]);
  useEffect(() => {
    if (!p.hashKey) return;
    const f = () => {
      const h = parseHash(location.hash);
      if (h.route !== '/a/' + assetId) return;
      const s = decodeView2D(h.params, p.hashKey);
      if (s) setView(s);
    };
    addEventListener('hashchange', f);
    return () => removeEventListener('hashchange', f);
  }, [p.hashKey, assetId]);

  const frame = (k: number): Frame2D => {
    const d = dpr * k;
    const cur = vRef.current;
    return {
      v: cur,
      size,
      dpr: d,
      toScreen: (x, y) => toScreen(cur, size, x, y),
      toWorld: (x, y) => toWorld(cur, size, x, y),
      world: (g) => {
        const [ox, oy] = p.pixelArt ? snappedOrigin(cur, size, d) : toScreen(cur, size, 0, 0);
        g.setTransform(d * cur.s, 0, 0, d * cur.s, d * ox, d * oy);
        g.imageSmoothingEnabled = !p.pixelArt;
      },
      screen: (g) => g.setTransform(d, 0, 0, d, 0, 0),
      css: cssOf(cv.current ?? document.documentElement),
    };
  };

  const paint = (c: HTMLCanvasElement, k: number) => {
    const f = frame(k);
    const W = Math.max(1, Math.round(size.w * f.dpr));
    const H = Math.max(1, Math.round(size.h * f.dpr));
    if (c.width !== W) c.width = W;
    if (c.height !== H) c.height = H;
    const g = c.getContext('2d');
    if (!g) return;
    g.setTransform(1, 0, 0, 1, 0, 0);
    g.clearRect(0, 0, W, H);
    f.screen(g);
    if (p.background === 'bg') {
      g.fillStyle = f.css('--bg');
      g.fillRect(0, 0, size.w, size.h);
    }
    g.imageSmoothingEnabled = !p.pixelArt;
    p.draw(g, f);
  };

  // Draw after every render: the owner's draw closure may have changed.
  useEffect(() => {
    if (cv.current && size.w && size.h) paint(cv.current, 1);
  });
  void theme;

  // ---- navigation ----
  const hovered = useRef(false);
  const near = () => hovered.current || !!wrap.current?.contains(document.activeElement);
  const pan = (fx: number, fy: number) => setView(panBy(vRef.current, -fx * size.w * PAN_STEP, fy * size.h * PAN_STEP));
  const zoom = (k: number) => setView(zoomAt(vRef.current, size, k, size.w / 2, size.h / 2));
  const fit = () => setView(p.initial === 'actual' ? fitView(p.bounds ?? { x0: 0, y0: 0, x1: 1, y1: 1 }, size, { dpr, pixelArt: p.pixelArt, maxScale: p.maxFit }) : null);
  const actual = () => setView(actualSize(vRef.current, dpr));
  const promote = useKeyScope(
    {
      fit: () => fit(),
      reset: () => (p.pixelArt ? actual() : fit()),
      zoomIn: () => zoom(1.5),
      zoomOut: () => zoom(1 / 1.5),
      // The arrows pan only while the pointer or the focus is on the viewport (else they scroll the page).
      panLeft: () => near() && (pan(-1, 0), true),
      panRight: () => near() && (pan(1, 0), true),
      panUp: () => near() && (pan(0, 1), true),
      panDown: () => near() && (pan(0, -1), true),
    },
    p.keys !== false,
  );

  // ---- pointer, wheel, pinch ----
  const pointers = useRef(new Map<number, { x: number; y: number }>());
  const gesture = useRef<{ moved: boolean; sx: number; sy: number; pinch?: { cx: number; cy: number; d: number } } | null>(null);
  const wheel = useRef(new WheelGesture());
  const local = (e: { clientX: number; clientY: number }) => {
    const r = cv.current!.getBoundingClientRect();
    return { x: e.clientX - r.left, y: e.clientY - r.top };
  };
  const info = (x: number, y: number): PointerInfo => {
    const [wx, wy] = toWorld(vRef.current, size, x, y);
    return { wx, wy, px: x, py: y, s: vRef.current.s, size };
  };
  const two = () => {
    const [a, b] = [...pointers.current.values()];
    return pinchOf(a, b);
  };

  const onPointerDown = (e: PointerEvent) => {
    if (e.pointerType === 'mouse' && e.button !== 0) return;
    (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
    const q = local(e);
    pointers.current.set(e.pointerId, q);
    if (pointers.current.size === 1) gesture.current = { moved: false, sx: q.x, sy: q.y };
    else if (pointers.current.size === 2 && gesture.current) {
      gesture.current.moved = true;
      gesture.current.pinch = two();
    }
  };
  const onPointerMove = (e: PointerEvent) => {
    const q = local(e);
    const prev = pointers.current.get(e.pointerId);
    const g = gesture.current;
    if (!prev || !g) {
      p.onHover?.(info(q.x, q.y));
      return;
    }
    pointers.current.set(e.pointerId, q);
    if (pointers.current.size === 1) {
      if (Math.abs(q.x - g.sx) + Math.abs(q.y - g.sy) > 3) g.moved = true;
      if (g.moved) setView(panBy(vRef.current, q.x - prev.x, q.y - prev.y));
    } else if (pointers.current.size === 2 && g.pinch) {
      const n = two();
      let nv = zoomAt(vRef.current, size, g.pinch.d > 0 ? n.d / g.pinch.d : 1, n.cx, n.cy);
      nv = panBy(nv, n.cx - g.pinch.cx, n.cy - g.pinch.cy);
      g.pinch = n;
      setView(nv);
    }
  };
  const onPointerUp = (e: PointerEvent) => {
    const had = pointers.current.delete(e.pointerId);
    const g = gesture.current;
    if (pointers.current.size < 2 && g) g.pinch = undefined;
    if (pointers.current.size === 0) {
      gesture.current = null;
      if (had && g && !g.moved && e.type === 'pointerup' && p.onClick) {
        const q = local(e);
        p.onClick(info(q.x, q.y));
      }
    }
  };
  const onWheel = (e: WheelEvent) => {
    e.preventDefault();
    const q = local(e);
    if (wheel.current.classify(e) === 'pan') {
      const [dx, dy] = wheelPixels(e);
      setView(panBy(vRef.current, -dx, -dy));
    } else setView(zoomAt(vRef.current, size, wheelZoom(e), q.x, q.y));
  };

  const shot = async (k: number) => {
    const c = document.createElement('canvas');
    paint(c, k);
    return await new Promise<Blob>((res, rej) => c.toBlob((b) => (b ? res(b) : rej(new Error('toBlob failed'))), 'image/png'));
  };

  const pct = Math.round(v.s * dpr * 100);
  return (
    <div
      ref={wrap}
      class={`vp2d${p.background === 'checker' ? ' vp-checker' : ''}${p.class ? ' ' + p.class : ''}`}
      style={{ height: p.height ?? '420px' }}
      onPointerEnter={() => {
        hovered.current = true;
        promote();
      }}
      onPointerLeave={() => (hovered.current = false)}
      onFocusCapture={promote}
    >
      <canvas
        ref={cv}
        tabIndex={0}
        role="img"
        aria-label={`${p.label}. Drag to pan, wheel to zoom. Press ? for the keys.`}
        style={{ width: `${size.w}px`, height: `${size.h}px`, imageRendering: p.pixelArt ? 'pixelated' : undefined }}
        onPointerDown={onPointerDown}
        onPointerMove={onPointerMove}
        onPointerUp={onPointerUp}
        onPointerCancel={onPointerUp}
        onPointerLeave={() => p.onHover?.(null)}
        onWheel={onWheel}
        onDblClick={fit}
      />
      {p.children}
      {p.pixelArt && (
        <span class="vp-zoom fine" title="Device pixels per texel">
          {pct}%
        </span>
      )}
      <NavButtons pan={pan} zoom={zoom} fit={fit} reset={p.pixelArt ? { label: '100%: one texel per screen pixel', text: '100%', run: actual } : undefined} shot={shot} shotName={p.shotName}>
        {p.tools}
      </NavButtons>
    </div>
  );
}

export type { Bounds } from './view2d.ts';
