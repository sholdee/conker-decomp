// A top-down 2D plot (canvas) of placement data: points, lines, links and circles in game X/Z.
// +X points right, +Z points down. It sits in the shared 2D viewport (ui/Viewport2D.tsx): drag pans,
// wheel or pinch zooms toward the cursor, double-click or F fits, click selects a point, and the
// view is kept in the link. Colours come from the CSS variables of ui/styles.css, so the plot follows
// the light and dark themes.

import { useMemo, useState } from 'preact/hooks';
import { Viewport2D, type Frame2D } from '../../ui/Viewport2D.tsx';
import './datakit.css';

export { useThemeTick } from '../../ui/theme.ts';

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

const NO_POINTS: PlotPoint[] = [];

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
  /** Key of the view in the link (default 'v'; give a second plot on the same page another one). */
  hashKey?: string;
}) {
  const [hover, setHover] = useState<{ i: number; px: number; py: number; w: number } | null>(null);
  const pts = props.points ?? NO_POINTS;
  // World y is game z, flipped for an up-pointing axis (screen y grows downwards).
  const dz = props.up ? -1 : 1;

  const bounds = useMemo(() => {
    let x0 = Infinity, x1 = -Infinity, y0 = Infinity, y1 = -Infinity;
    const take = (x: number, z: number) => {
      const y = dz * z;
      x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y);
    };
    for (const p of pts) take(p.x, p.z);
    for (const l of props.lines ?? []) for (const p of l.pts) take(p.x, p.z);
    for (const c of props.circles ?? []) { take(c.x - c.r, c.z - c.r); take(c.x + c.r, c.z + c.r); }
    if (!isFinite(x0)) { x0 = -100; x1 = 100; y0 = -100; y1 = 100; }
    // At least 50 units across, so a single point is not magnified without end.
    const cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    const hw = Math.max((x1 - x0) / 2, 25), hh = Math.max((y1 - y0) / 2, 25);
    return { x0: cx - hw, y0: cy - hh, x1: cx + hw, y1: cy + hh };
  }, [pts, props.lines, props.circles, dz]);

  const draw = (g: CanvasRenderingContext2D, f: Frame2D) => {
    const { size } = f;
    const toPx = (x: number, z: number) => f.toScreen(x, dz * z);
    const col = f.css;
    const pal = (gr = 0) => col(groupVar(gr));

    // Grid
    const [wx0, wy0] = f.toWorld(0, 0);
    const [wx1, wy1] = f.toWorld(size.w, size.h);
    const step = niceStep(Math.max(wx1 - wx0, wy1 - wy0), 8);
    g.strokeStyle = col('--line');
    g.lineWidth = 1;
    g.fillStyle = col('--muted');
    g.font = '11px ' + (col('--mono') || 'monospace');
    for (let x = Math.ceil(wx0 / step) * step; x <= wx1; x += step) {
      const [px] = toPx(x, 0);
      g.globalAlpha = x === 0 ? 1 : 0.55;
      g.beginPath(); g.moveTo(px + 0.5, 0); g.lineTo(px + 0.5, size.h); g.stroke();
      g.globalAlpha = 1;
      g.fillText(String(Math.round(x)), px + 3, size.h - 5);
    }
    for (let y = Math.ceil(wy0 / step) * step; y <= wy1; y += step) {
      const z = dz * y;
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
      g.beginPath(); g.arc(px, py, Math.max(1, c.r * f.v.s), 0, Math.PI * 2); g.stroke();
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
  };

  /** The point within 10 px of a screen position, or -1. */
  const nearest = (wx: number, wy: number, s: number): number => {
    let best = -1, bd = (10 / s) ** 2;
    pts.forEach((p, i) => {
      const d = (p.x - wx) ** 2 + (dz * p.z - wy) ** 2;
      if (d < bd) { bd = d; best = i; }
    });
    return best;
  };

  const hp = hover ? pts[hover.i] : undefined;
  return (
    <div>
      <Viewport2D
        class="dk-plot"
        label={`Plot of ${pts.length} points, ${props.axes?.[0] ?? 'X'} across and ${props.axes?.[1] ?? 'Z'} ${props.up ? 'up' : 'down'}`}
        bounds={bounds}
        draw={draw}
        background="bg"
        height={`${props.height ?? 420}px`}
        hashKey={props.hashKey ?? 'v'}
        resetKey={bounds}
        shotName="plot"
        onHover={(p) => {
          if (!p) return setHover(null);
          const i = nearest(p.wx, p.wy, p.s);
          setHover((h) => (i < 0 ? (h ? null : h) : h && h.i === i && h.px === p.px && h.py === p.py ? h : { i, px: p.px, py: p.py, w: p.size.w }));
        }}
        onClick={(p) => {
          const i = nearest(p.wx, p.wy, p.s);
          if (i >= 0) props.onSel?.(i);
        }}
      >
        {hp?.label && hover && (
          <div class="dk-tip" style={{ left: `${Math.min(hover.px + 12, hover.w - 180)}px`, top: `${hover.py + 12}px`, zIndex: 3 }}>
            {hp.label}
          </div>
        )}
      </Viewport2D>
      {props.legend && props.legend.length > 0 && (
        <div class="dk-legend">
          {props.legend.map((l) => (
            <span key={l.group}>
              <i style={{ background: groupColor(l.group) }} />
              {l.label}
            </span>
          ))}
          <span class="spacer" />
          <span>wheel: zoom · drag: pan · double-click or F: fit · ? for all keys</span>
        </div>
      )}
    </div>
  );
}
