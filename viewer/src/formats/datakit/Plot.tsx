// A top-down 2D plot (canvas) of placement data: points, lines, links and circles in game X/Z.
// +X points right, +Z points down. Wheel zooms, drag pans, double-click resets, click selects a point.
// Colours come from the CSS variables of ui/styles.css, so the plot follows the light and dark themes.

import { useEffect, useRef, useState } from 'preact/hooks';
import './datakit.css';

export interface PlotPoint {
  x: number;
  z: number;
  /** Tooltip text (several lines allowed). */
  label?: string;
  group?: number;
  /** Radius in pixels (default 3.5). */
  r?: number;
  /** Heading in degrees (0 = +Z, as the game's binary angle); draws a tick. */
  heading?: number;
}

export interface PlotLine {
  pts: { x: number; z: number }[];
  group?: number;
  dashed?: boolean;
  /** Draw arrowheads along the line. */
  arrows?: boolean;
}

export interface PlotCircle {
  x: number;
  z: number;
  /** Radius in game units. */
  r: number;
  group?: number;
}

/** Palette: CSS variables that both themes define. */
const PALETTE = ['--accent', '--cov-meta', '--cov-code', '--ok', '--warn', '--bad', '--cov-undecoded', '--cov-padding'];

/** The CSS variable name of a group's colour. */
export function groupVar(g: number): string {
  return PALETTE[((g % PALETTE.length) + PALETTE.length) % PALETTE.length];
}

export function groupColor(g: number): string {
  return `var(${groupVar(g)})`;
}

/** Bumps when the theme changes (data-theme or the OS scheme), so canvas views can re-read their CSS colours. */
export function useThemeTick(): number {
  const [n, setN] = useState(0);
  useEffect(() => {
    const mo = new MutationObserver(() => setN((x) => x + 1));
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    const mq = matchMedia('(prefers-color-scheme: dark)');
    const on = () => setN((x) => x + 1);
    mq.addEventListener('change', on);
    return () => {
      mo.disconnect();
      mq.removeEventListener('change', on);
    };
  }, []);
  return n;
}

function niceStep(span: number, target: number): number {
  const raw = span / target;
  const p = Math.pow(10, Math.floor(Math.log10(raw || 1)));
  const m = raw / p;
  return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p;
}

export function Plot(props: {
  points?: PlotPoint[];
  lines?: PlotLine[];
  /** Links between points (indices into `points`). */
  links?: [number, number][];
  circles?: PlotCircle[];
  sel?: number;
  onSel?: (i: number) => void;
  legend?: { group: number; label: string }[];
  height?: number;
  /** Axis names (default X / Z). */
  axes?: [string, string];
  /** The second axis points up (a front view) instead of down. */
  up?: boolean;
}) {
  const cv = useRef<HTMLCanvasElement>(null);
  const tick = useThemeTick();
  const [size, setSize] = useState({ w: 600, h: props.height ?? 420 });
  const [view, setView] = useState<{ cx: number; cz: number; s: number } | null>(null);
  const [hover, setHover] = useState<{ i: number; px: number; py: number } | null>(null);
  const drag = useRef<{ x: number; y: number; moved: boolean } | null>(null);
  const pts = props.points ?? [];

  // Fit view to the data.
  const fit = (): { cx: number; cz: number; s: number } => {
    let x0 = Infinity, x1 = -Infinity, z0 = Infinity, z1 = -Infinity;
    const take = (x: number, z: number) => {
      x0 = Math.min(x0, x); x1 = Math.max(x1, x); z0 = Math.min(z0, z); z1 = Math.max(z1, z);
    };
    for (const p of pts) take(p.x, p.z);
    for (const l of props.lines ?? []) for (const p of l.pts) take(p.x, p.z);
    for (const c of props.circles ?? []) { take(c.x - c.r, c.z - c.r); take(c.x + c.r, c.z + c.r); }
    if (!isFinite(x0)) { x0 = -100; x1 = 100; z0 = -100; z1 = 100; }
    const span = Math.max(x1 - x0, z1 - z0, 50);
    const s = Math.min(size.w / ((x1 - x0 || span) * 1.12), size.h / ((z1 - z0 || span) * 1.12), size.w / 50);
    return { cx: (x0 + x1) / 2, cz: (z0 + z1) / 2, s };
  };

  useEffect(() => {
    const el = cv.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setSize({ w: el.clientWidth, h: el.clientHeight }));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  // Reset the view when the data changes.
  useEffect(() => setView(null), [props.points, props.lines, props.circles]);

  const v = view ?? fit();
  const dz = props.up ? -1 : 1;
  const toPx = (x: number, z: number): [number, number] => [size.w / 2 + (x - v.cx) * v.s, size.h / 2 + dz * (z - v.cz) * v.s];
  const toWorld = (px: number, py: number): [number, number] => [v.cx + (px - size.w / 2) / v.s, v.cz + (dz * (py - size.h / 2)) / v.s];

  useEffect(() => {
    const el = cv.current;
    if (!el) return;
    const dpr = window.devicePixelRatio || 1;
    el.width = Math.max(1, Math.round(size.w * dpr));
    el.height = Math.max(1, Math.round(size.h * dpr));
    const g = el.getContext('2d');
    if (!g) return;
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    const css = getComputedStyle(el);
    const col = (name: string) => css.getPropertyValue(name).trim() || '#888';
    const pal = (gr = 0) => col(groupVar(gr));
    g.clearRect(0, 0, size.w, size.h);

    // Grid
    const [wx0, wz0] = toWorld(0, 0);
    const [wx1, wz1] = toWorld(size.w, size.h);
    const step = niceStep(Math.max(wx1 - wx0, wz1 - wz0), 8);
    g.strokeStyle = col('--line');
    g.lineWidth = 1;
    g.fillStyle = col('--muted');
    g.font = '11px ' + (css.getPropertyValue('--mono') || 'monospace');
    for (let x = Math.ceil(wx0 / step) * step; x <= wx1; x += step) {
      const [px] = toPx(x, 0);
      g.globalAlpha = x === 0 ? 1 : 0.55;
      g.beginPath(); g.moveTo(px + 0.5, 0); g.lineTo(px + 0.5, size.h); g.stroke();
      g.globalAlpha = 1;
      g.fillText(String(Math.round(x)), px + 3, size.h - 5);
    }
    for (let z = Math.ceil(Math.min(wz0, wz1) / step) * step; z <= Math.max(wz0, wz1); z += step) {
      const [, py] = toPx(0, z);
      g.globalAlpha = z === 0 ? 1 : 0.55;
      g.beginPath(); g.moveTo(0, py + 0.5); g.lineTo(size.w, py + 0.5); g.stroke();
      g.globalAlpha = 1;
      g.fillText(String(Math.round(z)), 4, py - 3);
    }
    const [ax, az] = props.axes ?? ['X', 'Z'];
    g.fillText(`+${ax} →   +${az} ${props.up ? '↑' : '↓'}`, size.w - 90, 14);

    // Circles
    for (const c of props.circles ?? []) {
      const [px, py] = toPx(c.x, c.z);
      g.strokeStyle = pal(c.group);
      g.globalAlpha = 0.5;
      g.setLineDash([4, 4]);
      g.beginPath(); g.arc(px, py, Math.max(1, c.r * v.s), 0, Math.PI * 2); g.stroke();
      g.setLineDash([]);
      g.globalAlpha = 1;
    }
    // Lines
    for (const l of props.lines ?? []) {
      if (l.pts.length < 2) continue;
      g.strokeStyle = pal(l.group);
      g.lineWidth = 1.5;
      g.setLineDash(l.dashed ? [5, 4] : []);
      g.beginPath();
      l.pts.forEach((p, i) => {
        const [px, py] = toPx(p.x, p.z);
        if (i) g.lineTo(px, py); else g.moveTo(px, py);
      });
      g.stroke();
      g.setLineDash([]);
      if (l.arrows) {
        g.fillStyle = pal(l.group);
        for (let i = 1; i < l.pts.length; i++) {
          const [ax0, ay0] = toPx(l.pts[i - 1].x, l.pts[i - 1].z);
          const [ax1, ay1] = toPx(l.pts[i].x, l.pts[i].z);
          const len = Math.hypot(ax1 - ax0, ay1 - ay0);
          if (len < 14) continue;
          const ux = (ax1 - ax0) / len, uy = (ay1 - ay0) / len;
          const mx = (ax0 + ax1) / 2, my = (ay0 + ay1) / 2;
          g.beginPath();
          g.moveTo(mx + ux * 5, my + uy * 5);
          g.lineTo(mx - ux * 4 - uy * 4, my - uy * 4 + ux * 4);
          g.lineTo(mx - ux * 4 + uy * 4, my - uy * 4 - ux * 4);
          g.fill();
        }
      }
    }
    // Links
    g.strokeStyle = col('--muted');
    g.lineWidth = 1.2;
    g.globalAlpha = 0.8;
    for (const [a, b] of props.links ?? []) {
      const p = pts[a], q = pts[b];
      if (!p || !q) continue;
      const [x0, y0] = toPx(p.x, p.z);
      const [x1, y1] = toPx(q.x, q.z);
      g.beginPath(); g.moveTo(x0, y0); g.lineTo(x1, y1); g.stroke();
    }
    g.globalAlpha = 1;
    // Points
    pts.forEach((p, i) => {
      const [px, py] = toPx(p.x, p.z);
      const r = p.r ?? 3.5;
      g.fillStyle = pal(p.group);
      g.beginPath(); g.arc(px, py, r, 0, Math.PI * 2); g.fill();
      if (p.heading !== undefined) {
        const a = (p.heading * Math.PI) / 180;
        g.strokeStyle = pal(p.group);
        g.lineWidth = 1.5;
        g.beginPath(); g.moveTo(px, py); g.lineTo(px + Math.sin(a) * (r + 7), py + Math.cos(a) * (r + 7)); g.stroke();
      }
      if (i === props.sel || i === hover?.i) {
        g.strokeStyle = col('--text');
        g.lineWidth = 2;
        g.beginPath(); g.arc(px, py, r + 3.5, 0, Math.PI * 2); g.stroke();
      }
    });
  }, [size, v.cx, v.cz, v.s, pts, props.lines, props.links, props.circles, props.sel, hover?.i, tick]);

  const nearest = (px: number, py: number): number => {
    let best = -1, bd = 10 * 10;
    pts.forEach((p, i) => {
      const [x, y] = toPx(p.x, p.z);
      const d = (x - px) ** 2 + (y - py) ** 2;
      if (d < bd) { bd = d; best = i; }
    });
    return best;
  };
  const local = (e: MouseEvent): [number, number] => {
    const r = cv.current!.getBoundingClientRect();
    return [e.clientX - r.left, e.clientY - r.top];
  };

  const hp = hover ? pts[hover.i] : undefined;
  return (
    <div>
      <div class="dk-plot" style={{ '--dk-plot-h': `${props.height ?? 420}px` }}>
        <canvas
          ref={cv}
          onWheel={(e) => {
            e.preventDefault();
            const [px, py] = local(e);
            const [wx, wz] = toWorld(px, py);
            const k = Math.exp(-e.deltaY * 0.0015);
            const s = v.s * k;
            setView({ s, cx: wx - (px - size.w / 2) / s, cz: wz - (dz * (py - size.h / 2)) / s });
          }}
          onMouseDown={(e) => (drag.current = { x: e.clientX, y: e.clientY, moved: false })}
          onMouseMove={(e) => {
            const d = drag.current;
            if (d && e.buttons & 1) {
              const dx = e.clientX - d.x, dy = e.clientY - d.y;
              if (Math.abs(dx) + Math.abs(dy) > 2) d.moved = true;
              d.x = e.clientX;
              d.y = e.clientY;
              setView({ s: v.s, cx: v.cx - dx / v.s, cz: v.cz - (dz * dy) / v.s });
              return;
            }
            const [px, py] = local(e);
            const i = nearest(px, py);
            setHover(i >= 0 ? { i, px, py } : null);
          }}
          onMouseUp={(e) => {
            const d = drag.current;
            drag.current = null;
            if (d && !d.moved && props.onSel) {
              const [px, py] = local(e);
              const i = nearest(px, py);
              if (i >= 0) props.onSel(i);
            }
          }}
          onMouseLeave={() => setHover(null)}
          onDblClick={() => setView(null)}
        />
        {hp?.label && hover && (
          <div class="dk-tip" style={{ left: `${Math.min(hover.px + 12, size.w - 180)}px`, top: `${hover.py + 12}px` }}>
            {hp.label}
          </div>
        )}
      </div>
      {props.legend && props.legend.length > 0 && (
        <div class="dk-legend">
          {props.legend.map((l) => (
            <span key={l.group}>
              <i style={{ background: groupColor(l.group) }} />
              {l.label}
            </span>
          ))}
          <span class="spacer" />
          <span>wheel: zoom · drag: pan · double-click: reset</span>
        </div>
      )}
    </div>
  );
}
