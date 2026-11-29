// Views of the prototype-only banks: the view settings of ECTS bank before00 (tables) and the controller input
// recordings of bank after17 (the stick and the buttons over time, and the steps).

import { useEffect, useRef, useState } from 'preact/hooks';
import { TimelineTools, useTimeline } from '../../ui/Timeline.tsx';
import type { ViewProps } from '../../ui/views.ts';
import { groupVar, useThemeTick } from '../datakit/Plot.tsx';
import { Card, DataTable, hx } from '../datakit/Table.tsx';
import '../datakit/datakit.css';
import { BUTTONS, buttonNames, type InputStep, type ProtoInputValue, type ProtoViewsValue } from './index.ts';

const NOTE = 'Prototype only: no C in the decomp loads this bank. The layout comes from ROM evidence; field meanings are inferred (docs/formats/proto.md).';

function ViewsView({ decoded }: ViewProps<ProtoViewsValue>) {
  const v = decoded.value;
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          ECTS bank 00 entry <b>{v.index}</b>
        </span>
        <span>
          <b>{v.views.length}</b> view records
        </span>
      </div>
      <p class="fine" style={{ margin: 0 }}>
        {NOTE}
      </p>
      <Card title="View records (section 2): one per screen layout (inferred)">
        <DataTable
          cols={[
            { key: 'i', label: 'record', get: (r: { i: number }) => r.i, num: true },
            { key: 'fovX', label: 'fovX (deg)', get: (r: ProtoViewsValue['views'][number]) => r.fovX, num: true },
            { key: 'fovY', label: 'fovY (deg)', get: (r: ProtoViewsValue['views'][number]) => r.fovY, num: true },
            { key: 'unk8', label: 'unk8 (as RenderView.unk64?)', get: (r: ProtoViewsValue['views'][number]) => r.unk8, num: true },
            { key: 'unkC', label: 'unkC (as RenderView.unk68?)', get: (r: ProtoViewsValue['views'][number]) => r.unkC, num: true },
          ]}
          rows={v.views.map((r, i) => ({ ...r, i }))}
        />
      </Card>
      <Card title="Section 0: u16 words (meaning unknown)">
        <DataTable
          cols={[
            { key: 'i', label: 'index', get: (r: { i: number; w: number }) => r.i, num: true },
            { key: 'off', label: 'offset', get: (r: { i: number; w: number }) => hx(v.sections[0].offset + r.i * 2, 2), mono: true },
            { key: 'w', label: 'value', get: (r: { i: number; w: number }) => `${r.w} (${hx(r.w, 4)})`, mono: true, sort: (r: { i: number; w: number }) => r.w },
          ]}
          rows={v.words.map((w, i) => ({ i, w }))}
        />
      </Card>
      <Card title="Section table (RomTableEntry, rom_relocateTable)">
        <DataTable
          cols={[
            { key: 'i', label: 'section', get: (r: { i: number }) => r.i, num: true },
            { key: 'offset', label: 'offset', get: (r: ProtoViewsValue['sections'][number]) => hx(r.offset, 2), mono: true },
            { key: 'size', label: 'size', get: (r: ProtoViewsValue['sections'][number]) => hx(r.size, 2), mono: true },
            { key: 'last', label: 'last (bit 31)', get: (r: ProtoViewsValue['sections'][number]) => (r.last ? 'yes' : '') },
          ]}
          rows={v.sections.map((s, i) => ({ ...s, i }))}
        />
      </Card>
    </div>
  );
}

/** Stick X and Y over frames (lines) with one lane per button that the recording presses. */
function InputChart(props: { steps: InputStep[]; total: number }) {
  const cv = useRef<HTMLCanvasElement>(null);
  const [w, setW] = useState(800);
  const used = BUTTONS.filter(([m]) => props.steps.some((s) => s.buttons & m));
  const lane = 14;
  const plotH = 180;
  const h = plotH + 24 + used.length * lane + 18;
  const theme = useThemeTick();
  const tl = useTimeline(Math.max(1, props.total), { min: 10 });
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
    const pad = 64;
    const X = (t: number) => pad + ((t - t0) / Math.max(1e-9, t1 - t0)) * (w - pad - 8);
    const Y = (v: number) => 8 + (1 - (v + 80) / 160) * (plotH - 16);
    g.font = '11px monospace';
    g.fillStyle = col('--muted');
    g.strokeStyle = col('--line');
    g.beginPath();
    g.moveTo(pad, Y(0) + 0.5);
    g.lineTo(w - 8, Y(0) + 0.5);
    g.stroke();
    g.fillText('+80', 4, Y(80) + 8);
    g.fillText('0', 4, Y(0) + 4);
    g.fillText('-80', 4, Y(-80));
    const every = Math.max(10, Math.ceil((t1 - t0) / 10 / 10) * 10);
    for (let t = Math.ceil(t0 / every) * every; t <= t1; t += every) g.fillText(String(t), X(t) - 6, h - 4);
    g.save();
    g.beginPath();
    g.rect(pad, 0, w - pad - 8, h);
    g.clip();
    // Stick: a step holds its value for `frames` frames.
    (['stickX', 'stickY'] as const).forEach((k, gi) => {
      g.strokeStyle = col(groupVar(gi));
      g.lineWidth = 1.5;
      g.beginPath();
      let t = 0;
      props.steps.forEach((s, i) => {
        const y = Y(s[k]);
        if (i === 0) g.moveTo(X(t), y);
        else g.lineTo(X(t), y);
        t += s.frames;
        g.lineTo(X(t), y);
      });
      g.stroke();
    });
    // Buttons: a bar per held run.
    used.forEach(([m], li) => {
      const y = plotH + 24 + li * lane;
      g.fillStyle = col(groupVar(li + 2));
      // One bar per run of steps that hold the button.
      let t = 0;
      let from = -1;
      const bar = (a: number, b: number) => g.fillRect(X(a), y, Math.max(1, X(b) - X(a)), lane - 4);
      for (const s of props.steps) {
        if (s.buttons & m) {
          if (from < 0) from = t;
        } else if (from >= 0) {
          bar(from, t);
          from = -1;
        }
        t += s.frames;
      }
      if (from >= 0) bar(from, t);
    });
    g.restore();
    g.fillStyle = col('--muted');
    used.forEach(([, n], li) => g.fillText(n, 4, plotH + 24 + li * lane + 9));
  }, [props.steps, w, h, theme, t0, t1]);
  return (
    <>
      <canvas
        ref={cv}
        tabIndex={0}
        aria-label="Stick X and Y and the held buttons over frames. Wheel to zoom the frame axis, drag to scroll."
        {...tl.bind}
        style={{ width: '100%', height: `${h}px`, display: 'block', ...tl.bind.style }}
      />
      <TimelineTools tl={tl} format={(t) => `frame ${Math.round(t)}`} label="Chart controls" />
    </>
  );
}

function InputView({ decoded }: ViewProps<ProtoInputValue>) {
  const v = decoded.value;
  let t = 0;
  const rows = v.steps.map((s, i) => {
    const r = { ...s, i, start: t };
    t += s.frames;
    return r;
  });
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          entry <b>{v.index}</b>
        </span>
        <span>
          <b>{v.steps.length}</b> steps
        </span>
        <span>
          <b>{v.totalFrames}</b> frames (<b>{(v.totalFrames / 60).toFixed(1)}</b> s at 60 Hz)
        </span>
        <span>{v.terminated ? 'ends with an all-zero step' : 'no end step'}</span>
      </div>
      <p class="fine" style={{ margin: 0 }}>
        {NOTE}
      </p>
      <Card
        title="Stick and buttons over frames"
        right={
          <span class="dk-chips">
            <span class="dk-chip">
              <i style={{ display: 'inline-block', width: '8px', height: '8px', borderRadius: '50%', marginRight: '5px', background: `var(${groupVar(0)})` }} />
              stick X
            </span>
            <span class="dk-chip">
              <i style={{ display: 'inline-block', width: '8px', height: '8px', borderRadius: '50%', marginRight: '5px', background: `var(${groupVar(1)})` }} />
              stick Y
            </span>
          </span>
        }
      >
        <div style={{ padding: '8px 12px' }}>
          <InputChart steps={v.steps} total={v.totalFrames} />
        </div>
      </Card>
      <Card title="Steps {s8 stickX, s8 stickY, u16 frames, u16 buttons}">
        <DataTable
          maxHeight={420}
          cols={[
            { key: 'i', label: 'step', get: (r: (typeof rows)[number]) => r.i, num: true },
            { key: 'start', label: 'from frame', get: (r: (typeof rows)[number]) => r.start, num: true },
            { key: 'frames', label: 'frames', get: (r: (typeof rows)[number]) => r.frames, num: true },
            { key: 'x', label: 'stick X', get: (r: (typeof rows)[number]) => r.stickX, num: true },
            { key: 'y', label: 'stick Y', get: (r: (typeof rows)[number]) => r.stickY, num: true },
            { key: 'b', label: 'buttons', get: (r: (typeof rows)[number]) => `${hx(r.buttons, 4)} ${buttonNames(r.buttons).join(' ')}`, mono: true, sort: (r: (typeof rows)[number]) => r.buttons },
          ]}
          rows={rows}
        />
      </Card>
    </div>
  );
}

export default function ProtoView(props: ViewProps<ProtoViewsValue | ProtoInputValue>) {
  const v = props.decoded.value;
  if ('steps' in v) return <InputView {...(props as ViewProps<ProtoInputValue>)} />;
  return <ViewsView {...(props as ViewProps<ProtoViewsValue>)} />;
}
