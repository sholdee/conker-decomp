// Views of the prototype-only banks: the view settings of ECTS bank before00 (tables) and the controller input
// recordings of bank after17 (struct DemoInput: the stick and the buttons over VI ticks, and the records).

import { useEffect, useRef, useState } from 'preact/hooks';
import { TimelineTools, useTimeline } from '../../ui/Timeline.tsx';
import type { ViewProps } from '../../ui/views.ts';
import { groupVar, useThemeTick } from '../datakit/Plot.tsx';
import { Card, DataTable, hx } from '../datakit/Table.tsx';
import '../datakit/datakit.css';
import { BUTTONS, buttonNames, DEMO_RECORDS, type DemoInput, type ProtoInputValue, type ProtoViewsValue } from './index.ts';

const VIEWS_NOTE = 'Prototype only: no C in the decomp loads this bank. The layout comes from ROM evidence; field meanings are inferred (docs/formats/proto.md).';
const INPUT_NOTE =
  'Prototype bank, US code: each record is a struct DemoInput (eepromwrite.c). os_playDemoInput replays one record per game frame into controller 1 during the attract demo (gFrontEndState 2) and sets gFrameTicks to its time. Retail kept the code but not the bank.';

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
        {VIEWS_NOTE}
      </p>
      <Card title="View records (section 2): one per screen layout (inferred)">
        <DataTable
          cols={[
            { key: 'i', label: 'record', get: (r: { i: number }) => r.i, num: true },
            { key: 'fovX', label: 'fovX (deg)', get: (r: ProtoViewsValue['views'][number]) => r.fovX, num: true },
            { key: 'fovY', label: 'fovY (deg)', get: (r: ProtoViewsValue['views'][number]) => r.fovY, num: true },
            { key: 'unk8', label: 'unk8 (as RenderView.frustumSlopeX?)', get: (r: ProtoViewsValue['views'][number]) => r.unk8, num: true },
            { key: 'unkC', label: 'unkC (as RenderView.frustumSlopeY?)', get: (r: ProtoViewsValue['views'][number]) => r.unkC, num: true },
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

/** Stick X and Y over VI ticks (lines) with one lane per button that the recording presses. */
function InputChart(props: { steps: DemoInput[]; total: number }) {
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
    // Stick: a record holds its value for the `time` VI ticks of its game frame.
    (['x', 'y'] as const).forEach((k, gi) => {
      g.strokeStyle = col(groupVar(gi));
      g.lineWidth = 1.5;
      g.beginPath();
      let t = 0;
      props.steps.forEach((s, i) => {
        const y = Y(s[k]);
        if (i === 0) g.moveTo(X(t), y);
        else g.lineTo(X(t), y);
        t += s.time;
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
        t += s.time;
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
        aria-label="Stick X and Y and the held buttons over VI ticks. Wheel to zoom the tick axis, drag to scroll."
        {...tl.bind}
        style={{ width: '100%', height: `${h}px`, display: 'block', ...tl.bind.style }}
      />
      <TimelineTools tl={tl} format={(t) => `tick ${Math.round(t)}`} label="Chart controls" />
    </>
  );
}

type Row = DemoInput & { i: number; start: number | null };

const recordCols = (withStart: boolean) => [
  { key: 'i', label: 'record', get: (r: Row) => r.i, num: true },
  ...(withStart ? [{ key: 'start', label: 'from tick', get: (r: Row) => r.start ?? '', num: true }] : []),
  { key: 'time', label: 'time (ticks)', get: (r: Row) => r.time, num: true },
  { key: 'x', label: 'x', get: (r: Row) => r.x, num: true },
  { key: 'y', label: 'y', get: (r: Row) => r.y, num: true },
  { key: 'b', label: 'buttons', get: (r: Row) => `${hx(r.buttons, 4)} ${buttonNames(r.buttons).join(' ')}`, mono: true, sort: (r: Row) => r.buttons },
];

function InputView({ decoded }: ViewProps<ProtoInputValue>) {
  const v = decoded.value;
  let t = 0;
  const rows: Row[] = v.records.map((s, i) => {
    const r = { ...s, i, start: t };
    t += s.time;
    return r;
  });
  const unread: Row[] = v.unread.map((s, i) => ({ ...s, i: DEMO_RECORDS + i, start: null }));
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          entry <b>{v.index}</b>
        </span>
        <span>
          <b>{v.records.length}</b> records read
        </span>
        <span>
          <b>{v.totalTicks}</b> VI ticks (<b>{(v.totalTicks / 60).toFixed(1)}</b> s at 60 Hz)
        </span>
        {!!unread.length && (
          <span>
            <b>{unread.length}</b> stored records never read
          </span>
        )}
      </div>
      <p class="fine" style={{ margin: 0 }}>
        {INPUT_NOTE}
      </p>
      <Card
        title="Stick and buttons over VI ticks"
        right={
          <span class="dk-chips">
            <span class="dk-chip">
              <i style={{ display: 'inline-block', width: '8px', height: '8px', borderRadius: '50%', marginRight: '5px', background: `var(${groupVar(0)})` }} />
              stick x
            </span>
            <span class="dk-chip">
              <i style={{ display: 'inline-block', width: '8px', height: '8px', borderRadius: '50%', marginRight: '5px', background: `var(${groupVar(1)})` }} />
              stick y
            </span>
          </span>
        }
      >
        <div style={{ padding: '8px 12px' }}>
          <InputChart steps={v.records} total={v.totalTicks} />
        </div>
      </Card>
      <Card title="Records read by os_playDemoInput (struct DemoInput {s8 x, s8 y, u16 time, u16 buttons})">
        <DataTable maxHeight={420} cols={recordCols(true)} rows={rows} />
      </Card>
      {!!unread.length && (
        <Card title={`Stored after record ${DEMO_RECORDS - 1}, never read (${unread.length}; the replay stops at record ${DEMO_RECORDS - 1}, counted as padding)`}>
          <DataTable maxHeight={300} cols={recordCols(false)} rows={unread} />
        </Card>
      )}
    </div>
  );
}

export default function ProtoView(props: ViewProps<ProtoViewsValue | ProtoInputValue>) {
  const v = props.decoded.value;
  if ('records' in v) return <InputView {...(props as ViewProps<ProtoInputValue>)} />;
  return <ViewsView {...(props as ViewProps<ProtoViewsValue>)} />;
}
