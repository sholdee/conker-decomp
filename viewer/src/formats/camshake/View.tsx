// Camera shake view: the six channels of the CamOffset table as a line chart over frames, and the table.

import { useEffect, useRef, useState } from 'preact/hooks';
import { TimelineTools, useTimeline } from '../../ui/Timeline.tsx';
import type { ViewProps } from '../../ui/views.ts';
import { Card, DataTable } from '../datakit/Table.tsx';
import { groupColor, groupVar, useThemeTick } from '../datakit/Plot.tsx';
import '../datakit/datakit.css';
import type { CamShake, CamOffset } from './index.ts';

const CHANNELS: { key: string; label: string; get: (f: CamOffset) => number }[] = [
  { key: 'x', label: 'pos.x (DeltaX)', get: (f) => f.pos.x },
  { key: 'y', label: 'pos.y (DeltaY)', get: (f) => f.pos.y },
  { key: 'z', label: 'pos.z (DeltaZ)', get: (f) => f.pos.z },
  { key: 'rx', label: 'rot.x (DeltaRoll)', get: (f) => f.rot.x },
  { key: 'ry', label: 'rot.y (DeltaPitch)', get: (f) => f.rot.y },
  { key: 'rz', label: 'rot.z (DeltaYaw)', get: (f) => f.rot.z },
];

function Chart(props: { frames: CamOffset[]; on: boolean[] }) {
  const cv = useRef<HTMLCanvasElement>(null);
  const [w, setW] = useState(800);
  const h = 260;
  const theme = useThemeTick();
  const tl = useTimeline(Math.max(1, props.frames.length - 1), { min: 4 });
  const { t0, t1 } = tl.win;
  useEffect(() => {
    const el = cv.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setW(el.clientWidth));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  useEffect(() => {
    const el = cv.current;
    if (!el) return;
    const dpr = window.devicePixelRatio || 1;
    el.width = Math.round(w * dpr);
    el.height = Math.round(h * dpr);
    const g = el.getContext('2d')!;
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    const css = getComputedStyle(el);
    const col = (n: string) => css.getPropertyValue(n).trim() || '#888';
    g.clearRect(0, 0, w, h);
    const fr = props.frames;
    let lo = 0, hi = 0;
    CHANNELS.forEach((c, k) => {
      if (!props.on[k]) return;
      for (const f of fr) {
        lo = Math.min(lo, c.get(f));
        hi = Math.max(hi, c.get(f));
      }
    });
    if (hi === lo) hi = lo + 1;
    const pad = 28;
    const X = (i: number) => pad + ((i - t0) / Math.max(1e-9, t1 - t0)) * (w - pad - 8);
    const Y = (v: number) => 8 + (1 - (v - lo) / (hi - lo)) * (h - 30);
    g.strokeStyle = col('--line');
    g.fillStyle = col('--muted');
    g.font = '11px monospace';
    g.beginPath(); g.moveTo(pad, Y(0) + 0.5); g.lineTo(w - 8, Y(0) + 0.5); g.stroke();
    g.fillText(hi.toFixed(2), 2, 14);
    g.fillText(lo.toFixed(2), 2, h - 24);
    const every = Math.max(1, Math.ceil((t1 - t0) / 10 / 5) * 5);
    for (let i = Math.ceil(t0 / every) * every; i <= t1; i += every) g.fillText(String(i), X(i) - 4, h - 6);
    g.save();
    g.beginPath();
    g.rect(pad, 0, w - pad - 8, h);
    g.clip();
    CHANNELS.forEach((c, k) => {
      if (!props.on[k]) return;
      g.strokeStyle = col(groupVar(k));
      g.lineWidth = 1.5;
      g.beginPath();
      fr.forEach((f, i) => (i ? g.lineTo(X(i), Y(c.get(f))) : g.moveTo(X(i), Y(c.get(f)))));
      g.stroke();
    });
    g.restore();
  }, [props.frames, props.on, w, theme, t0, t1]);
  return (
    <>
      <canvas ref={cv} tabIndex={0} aria-label="Per-frame deltas. Wheel to zoom the frame axis, drag to scroll." {...tl.bind} style={{ width: '100%', height: `${h}px`, display: 'block', ...tl.bind.style }} />
      <TimelineTools tl={tl} format={(t) => `frame ${Math.round(t)}`} label="Chart controls" />
    </>
  );
}

export default function CamShakeView({ decoded }: ViewProps<CamShake>) {
  const v = decoded.value;
  const [on, setOn] = useState(CHANNELS.map(() => true));
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          gCameraShakeTables[<b>{v.index}</b>]
        </span>
        <span>
          <b>{v.frames.length}</b> frames (gCameraShakeLengths)
        </span>
        <span>{v.startedBy?.length ? `started by ${v.startedBy.join('; ')}` : 'no code starts this table'}</span>
      </div>
      <Card
        title="Per-frame deltas"
        right={
          <span class="dk-chips">
            {CHANNELS.map((c, k) => (
              <button class={'dk-chip' + (on[k] ? ' on' : '')} key={c.key} onClick={() => setOn(on.map((x, j) => (j === k ? !x : x)))}>
                <i style={{ display: 'inline-block', width: '8px', height: '8px', borderRadius: '50%', marginRight: '5px', background: groupColor(k) }} />
                {c.label}
              </button>
            ))}
          </span>
        }
      >
        <div style={{ padding: '8px 12px' }}>
          <Chart frames={v.frames} on={on} />
        </div>
      </Card>
      <Card title="CamOffset[]">
        <DataTable
          cols={[
            { key: 'i', label: 'frame', get: (f: CamOffset & { i: number }) => f.i, num: true },
            ...CHANNELS.map((c) => ({ key: c.key, label: c.label, get: (f: CamOffset & { i: number }) => +c.get(f).toFixed(5), num: true })),
          ]}
          rows={v.frames.map((f, i) => ({ ...f, i }))}
        />
      </Card>
    </div>
  );
}
