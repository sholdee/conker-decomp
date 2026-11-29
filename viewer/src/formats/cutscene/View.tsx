// Cutscene view: a timeline (camera shots, subtitles, voice, sounds and one lane per track with its
// channel keys and events), a top-down plot of the paths with every track's position at the playhead,
// and the details of the selected item. All decoding happened in the worker; the view only samples
// the ported evaluator (evaluate.ts) at the playhead.

import { Fragment } from 'preact';
import { useEffect, useLayoutEffect, useMemo, useRef, useState } from 'preact/hooks';
import type { ComponentType } from 'preact';
import { currentParams, writeParams } from '../../ui/hashstate.ts';
import type { ViewProps } from '../../ui/views.ts';
import { channelMeaning } from './commands.ts';
import { evalTrack, type TrackState } from './evaluate.ts';
import type { CutsceneValue } from './index.ts';
import type { SubtitleCue, TimelineEvent, TrackTimeline, VoiceClip } from './timeline.ts';
import { voicePlayer } from './voice.ts';
import './cutscene.css';
import { rowNav } from '../../ui/rows.ts';

type Sel =
  | { kind: 'track'; track: number }
  | { kind: 'event'; track: number; index: number }
  | { kind: 'key'; track: number; channel: number; key: number }
  | { kind: 'sub'; i: number }
  | { kind: 'voice'; i: number };

const LABEL_W = 168;
const fmtS = (ticks: number, tps: number) => `${(ticks / tps).toFixed(2)} s`;
const kindClass = (t: TrackTimeline) => `k-${(t.info?.type ?? 0)}`;

/** The cutscene's two views: the 3D playback stage (PlaybackView.tsx, loaded on use) and the timeline. */
export default function CutsceneTabs(props: ViewProps<CutsceneValue>) {
  const [tab, setTab] = useState<'play' | 'timeline'>(() => (currentParams().tab === 'timeline' ? 'timeline' : 'play'));
  const [Play, setPlay] = useState<ComponentType<ViewProps<CutsceneValue>> | null>(null);
  useEffect(() => {
    if (tab !== 'play' || Play) return;
    import('./PlaybackView.tsx').then((m) => setPlay(() => m.default));
  }, [tab]);
  useEffect(() => writeParams(props.asset.id, { tab: tab === 'play' ? '' : tab }), [tab]);
  return (
    <div class="cs">
      <div class="cs-tabs" role="tablist" aria-label="Cutscene view">
        <button role="tab" aria-selected={tab === 'play'} onClick={() => setTab('play')}>
          Playback
        </button>
        <button role="tab" aria-selected={tab === 'timeline'} onClick={() => setTab('timeline')}>
          Timeline
        </button>
      </div>
      {tab === 'play' ? Play ? <Play {...props} /> : <div class="cs-details fine">Loading the playback view…</div> : <CutsceneView {...props} />}
    </div>
  );
}

function CutsceneView({ decoded, open, client }: ViewProps<CutsceneValue>) {
  const v = decoded.value;
  const tl = v.timeline;
  const tps = tl.ticksPerSecond;
  const end = Math.max(1, tl.endTime, ...tl.tracks.flatMap((t) => t.events.map((e) => e.end ?? e.time)));
  const [time, setTime] = useState(tl.startTime);
  const [zoom, setZoom] = useState(1);
  const [sel, setSel] = useState<Sel>({ kind: 'track', track: tl.initialCamera });
  const scroller = useRef<HTMLDivElement>(null);
  const [width, setWidth] = useState(900);

  useLayoutEffect(() => {
    const el = scroller.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setWidth(el.clientWidth));
    ro.observe(el);
    setWidth(el.clientWidth);
    return () => ro.disconnect();
  }, []);
  useEffect(() => {
    setTime(tl.startTime);
    setSel({ kind: 'track', track: tl.initialCamera });
  }, [decoded]);

  const pxPerTick = (Math.max(300, width - 16) / end) * zoom;
  const X = (t: number) => t * pxPerTick;
  const totalW = Math.ceil(X(end)) + 16;

  const states = useMemo(() => tl.tracks.map((t) => evalTrack(v.file, v.paths, t.index, time)), [decoded, time]);
  const camAt = (t: number) => {
    let cam = tl.initialCamera;
    for (const c of tl.cameraCuts) if (c.time <= t) cam = c.track;
    return cam;
  };
  const camNow = camAt(time);

  const onLaneClick = (e: MouseEvent) => {
    const el = e.currentTarget as HTMLElement;
    const x = e.clientX - el.getBoundingClientRect().left;
    setTime(Math.max(0, Math.min(end, Math.round(x / pxPerTick))));
  };

  // Camera shots: [time, next cut) per active camera track.
  const shots = useMemo(() => {
    const out: { start: number; end: number; track: number }[] = [];
    let cur = tl.initialCamera;
    let t0 = 0;
    for (const c of tl.cameraCuts) {
      out.push({ start: t0, end: c.time, track: cur });
      cur = c.track;
      t0 = c.time;
    }
    out.push({ start: t0, end: tl.endTime, track: cur });
    return out.filter((s) => s.end > s.start);
  }, [decoded]);

  const secTicks = useMemo(() => {
    const secs = end / tps;
    const step = [0.5, 1, 2, 5, 10, 20, 30, 60].find((s) => (s * tps * pxPerTick) >= 60) ?? 60;
    const out: number[] = [];
    for (let s = 0; s <= secs + 1e-9; s += step) out.push(s);
    return out;
  }, [end, pxPerTick]);

  return (
    <div class="cs">
      <div class="cs-sum">
        <span>
          <b>{fmtS(tl.endTime, tps)}</b> <span class="fine" title={tl.timingNote}>({tl.endTime} ticks at {tps}/s{tl.timingNote ? ', unverified' : ''})</span>
        </span>
        <span>{tl.tracks.length} tracks</span>
        <span>{tl.stats.events} events</span>
        <span>{tl.stats.keys} keys</span>
        <span>{tl.subtitles.length} subtitle cues</span>
        <span>{tl.voice.length} voice clips</span>
        {tl.startTime > 0 && <span>starts at {tl.startTime}</span>}
        {Object.entries(tl.flags)
          .filter(([, on]) => on)
          .map(([k]) => (
            <code class="badge" key={k}>
              {k}
            </code>
          ))}
        {(tl.unusedChannelLists.length > 0 || tl.unusedEventLists.length > 0) && (
          <span class="fine">unused lists: {[...tl.unusedChannelLists.map((i) => `ch ${i}`), ...tl.unusedEventLists.map((i) => `ev ${i}`)].join(', ')}</span>
        )}
      </div>
      <div class="cs-controls">
        <input
          type="range"
          min={0}
          max={end}
          value={time}
          onInput={(e) => setTime(Number((e.currentTarget as HTMLInputElement).value))}
          aria-label="Playhead"
        />
        <span class="mono cs-time">
          {time} · {fmtS(time, tps)}
        </span>
        <span class="fine">camera: track {camNow}</span>
        <span class="spacer" />
        <div class="seg">
          {[1, 2, 4, 8].map((z) => (
            <button key={z} aria-pressed={zoom === z} onClick={() => setZoom(z)}>
              {z === 1 ? 'Fit' : `${z}×`}
            </button>
          ))}
        </div>
      </div>

      <div class="cs-tl">
        <div class="cs-labels" style={{ width: `${LABEL_W}px` }}>
          <div class="cs-lab ruler-lab" />
          <div class="cs-lab">Camera</div>
          <div class="cs-lab">Subtitles</div>
          <div class="cs-lab">Voice</div>
          <div class="cs-lab">Sound · music</div>
          {tl.tracks.map((t) => (
            <div
              key={t.index}
              class={`cs-lab track ${kindClass(t)} ${sel.kind !== 'sub' && sel.kind !== 'voice' && sel.track === t.index ? 'sel' : ''}`}
              onClick={() => setSel({ kind: 'track', track: t.index })}
              {...rowNav(sel.kind === 'track' ? sel.track === t.index : t === tl.tracks[0], () => setSel({ kind: 'track', track: t.index }))}
              title={trackTitle(t)}
            >
              <i class="sw" />
              <span>
                {t.index} · {laneName(t)}
              </span>
            </div>
          ))}
        </div>
        <div class="cs-scroll" ref={scroller}>
          <div class="cs-lanes" style={{ width: `${totalW}px` }}>
            <div class="cs-lane ruler" onClick={onLaneClick}>
              {secTicks.map((s) => (
                <span key={s} class="tick" style={{ left: `${X(s * tps)}px` }}>
                  {s}s
                </span>
              ))}
            </div>
            <div class="cs-lane" onClick={onLaneClick}>
              {shots.map((s, i) => (
                <div
                  key={i}
                  class={`blk shot ${s.track === camNow && time >= s.start && time < s.end ? 'on' : ''}`}
                  style={{ left: `${X(s.start)}px`, width: `${Math.max(2, X(s.end - s.start))}px` }}
                  title={`track ${s.track}: ${s.start}–${s.end}`}
                  onClick={(e) => {
                    e.stopPropagation();
                    setSel({ kind: 'track', track: s.track });
                    setTime(s.start);
                  }}
                >
                  T{s.track}
                </div>
              ))}
            </div>
            <div class="cs-lane" onClick={onLaneClick}>
              {tl.subtitles.map((c, i) => (
                <div
                  key={i}
                  class={`blk sub ${sel.kind === 'sub' && sel.i === i ? 'sel' : ''}`}
                  style={{ left: `${X(c.start)}px`, width: `${Math.max(3, X(c.end - c.start))}px` }}
                  title={c.content}
                  onClick={(e) => {
                    e.stopPropagation();
                    setSel({ kind: 'sub', i });
                    setTime(c.start);
                  }}
                >
                  {c.content.replace(/\n/g, ' ')}
                </div>
              ))}
            </div>
            <div class="cs-lane" onClick={onLaneClick}>
              {tl.voice.map((c, i) => (
                <div
                  key={i}
                  class={`blk voice ${c.exists ? '' : 'missing'} ${sel.kind === 'voice' && sel.i === i ? 'sel' : ''}`}
                  style={{ left: `${X(c.start)}px`, width: `${Math.max(3, X((c.until ?? Math.min(end, c.start + 3 * tps)) - c.start))}px` }}
                  title={`voice ${c.mp3} (track ${c.track})`}
                  onClick={(e) => {
                    e.stopPropagation();
                    setSel({ kind: 'voice', i });
                    setTime(c.start);
                  }}
                >
                  ♪ {c.mp3}
                </div>
              ))}
            </div>
            <div class="cs-lane" onClick={onLaneClick}>
              {tl.sounds.map((c, i) => (
                <span
                  key={`s${i}`}
                  class="mark sound"
                  style={{ left: `${X(c.start)}px` }}
                  title={`sound ${c.sound} (track ${c.track})`}
                  onClick={(e) => {
                    e.stopPropagation();
                    pickEvent(tl.tracks[c.track], c.start, (ev) => ev.type === c.type && ev.value === c.sound, setSel);
                  }}
                />
              ))}
              {tl.music.map((c, i) => (
                <span
                  key={`m${i}`}
                  class="mark music"
                  style={{ left: `${X(c.time)}px` }}
                  title={c.label}
                  onClick={(e) => {
                    e.stopPropagation();
                    pickEvent(tl.tracks[c.track], c.time, (ev) => ev.type === 8 && ev.value === c.tune, setSel);
                  }}
                />
              ))}
            </div>
            {tl.tracks.map((t) => (
              <TrackLane key={t.index} t={t} X={X} sel={sel} setSel={setSel} setTime={setTime} onClick={onLaneClick} />
            ))}
            <div class="playhead" style={{ left: `${X(time)}px` }} />
          </div>
        </div>
      </div>

      <div class="cs-bottom">
        <TopDown v={v} states={states} time={time} sel={sel} camNow={camNow} onPick={(track) => setSel({ kind: 'track', track })} />
        <Details v={v} sel={sel} states={states} time={time} open={open} play={(c) => voicePlayer.play(client, c.asset, 0)} />
      </div>
    </div>
  );
}

function pickEvent(t: TrackTimeline | undefined, time: number, pred: (e: TimelineEvent) => boolean, setSel: (s: Sel) => void) {
  const e = t?.events.find((x) => x.time === time && pred(x));
  if (t && e) setSel({ kind: 'event', track: t.index, index: e.index });
}

/** Short lane name: what the track drives (cutscene_applyTracks: camera targetId 0 aims by its own
 *  angles, 1 looks at track refId, 2 at object refId, 3 at world object refId). */
function laneName(t: TrackTimeline) {
  const i = t.info;
  if (!i) return t.kind;
  if (i.type === 1) return ['camera · aim', `camera → T${(i.refId << 24) >> 24}`, `camera → obj ${i.refId}`, `camera → wobj ${i.refId}`][i.targetId] ?? `camera ${i.targetId}`;
  if (i.type === 2) return `object ${i.targetId}`;
  if (i.type === 3) return `world obj ${i.targetId}`;
  return t.kind;
}

function trackTitle(t: TrackTimeline) {
  const i = t.info;
  return i ? `type ${i.type}, targetId ${i.targetId}, refId ${i.refId}, yOffset ${i.yOffset}` : 'no SeqTrackInfo';
}

function TrackLane(props: {
  t: TrackTimeline;
  X: (t: number) => number;
  sel: Sel;
  setSel: (s: Sel) => void;
  setTime: (t: number) => void;
  onClick: (e: MouseEvent) => void;
}) {
  const { t, X, sel, setSel, setTime } = props;
  const span = t.start !== null && t.end !== null ? [t.start, t.end] : null;
  const isSel = (s: Sel) => JSON.stringify(s) === JSON.stringify(sel);
  return (
    <div class={`cs-lane track ${kindClass(t)}`} onClick={props.onClick}>
      {span && <div class="span" style={{ left: `${X(span[0])}px`, width: `${Math.max(1, X(span[1] - span[0]))}px` }} />}
      {t.channels.map((c) =>
        c.keys.map((k, j) => {
          const s: Sel = { kind: 'key', track: t.index, channel: c.channel, key: j };
          return (
            <span
              key={`${c.channel}-${j}`}
              class={`key ${k.interp === 0 ? 'curve' : ''} ${isSel(s) ? 'sel' : ''}`}
              style={{ left: `${X(k.time)}px`, top: `${3 + (c.channel % 5) * 2}px` }}
              title={`${c.meaning} = ${k.value} @ ${k.time} (${k.interp === 0 ? 'Catmull-Rom' : 'linear'})`}
              onClick={(e) => {
                e.stopPropagation();
                setSel(s);
                setTime(k.time);
              }}
            />
          );
        }),
      )}
      {t.events
        .filter((e) => !e.marker)
        .map((e) => {
          const s: Sel = { kind: 'event', track: t.index, index: e.index };
          return (
            <Fragment key={e.index}>
              {e.end !== undefined && e.end > e.time && (
                <span class={`ebar e-${e.kind}`} style={{ left: `${X(e.time)}px`, width: `${X(e.end - e.time)}px` }} />
              )}
              <span
                class={`ev e-${e.kind} ${isSel(s) ? 'sel' : ''}`}
                style={{ left: `${X(e.time)}px` }}
                title={`${e.time}: ${e.label}`}
                onClick={(ev) => {
                  ev.stopPropagation();
                  setSel(s);
                  setTime(e.time);
                }}
              />
            </Fragment>
          );
        })}
    </div>
  );
}

function TopDown(props: { v: CutsceneValue; states: TrackState[]; time: number; sel: Sel; camNow: number; onPick: (t: number) => void }) {
  const { v, states, sel, camNow } = props;
  const tracks = v.timeline.tracks;
  const svgRef = useRef<SVGSVGElement>(null);
  const [size, setSize] = useState<[number, number]>([500, 320]);
  useLayoutEffect(() => {
    const el = svgRef.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setSize([el.clientWidth, el.clientHeight]));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  const selTrack = sel.kind === 'sub' || sel.kind === 'voice' ? -1 : sel.track;
  const pts: [number, number][] = [];
  v.plots.forEach((p) => p?.forEach((q) => pts.push([q[0], q[2]])));
  tracks.forEach((t) => t.path.forEach((k) => pts.push([k.x, k.z])));
  if (!pts.length) return <div class="cs-plot empty">No paths</div>;
  let [x0, z0, x1, z1] = [Infinity, Infinity, -Infinity, -Infinity];
  for (const [x, z] of pts) {
    x0 = Math.min(x0, x);
    x1 = Math.max(x1, x);
    z0 = Math.min(z0, z);
    z1 = Math.max(z1, z);
  }
  const pad = Math.max(40, (x1 - x0 + z1 - z0) * 0.05);
  x0 -= pad;
  z0 -= pad;
  x1 += pad;
  z1 += pad;
  const w = x1 - x0, h = z1 - z0;
  // World units per screen pixel, so markers keep their pixel size at any zoom.
  const unit = Math.max(w / Math.max(1, size[0]), h / Math.max(1, size[1]));
  return (
    <div class="cs-plot">
      <div class="cs-plot-head">
        <span>Top-down (x →, z ↓)</span>
        <span class="fine">
          {Math.round(w)} × {Math.round(h)} units
        </span>
      </div>
      <svg ref={svgRef} viewBox={`${x0} ${z0} ${w} ${h}`} preserveAspectRatio="xMidYMid meet">
        {tracks.map((t) => {
          const plot = v.plots[t.index];
          const cls = `p ${kindClass(t)} ${t.index === selTrack ? 'sel' : ''} ${t.index === camNow ? 'cam' : ''}`;
          return (
            <g key={t.index} class={cls} onClick={() => props.onPick(t.index)}>
              {plot && <polyline points={plot.map((q) => `${q[0]},${q[2]}`).join(' ')} style={{ strokeWidth: `${unit * (t.index === selTrack ? 3 : 1.5)}px` }} />}
              {t.path.map((k, i) => (
                <circle key={i} class="pk" cx={k.x} cy={k.z} r={unit * 2.5} />
              ))}
            </g>
          );
        })}
        {tracks.map((t) => {
          const s = states[t.index];
          const info = t.info;
          if (!t.path.length) return null;
          // A look-at camera (targetId 1) aims at another track's position (cutscene_applyTracks).
          const look = info?.type === 1 && info.targetId === 1 ? states[(info.refId << 24) >> 24] : undefined;
          return (
            <g key={`n${t.index}`} class={`now ${kindClass(t)} ${t.index === selTrack ? 'sel' : ''}`} onClick={() => props.onPick(t.index)}>
              {look && t.index === camNow && <line x1={s.x} y1={s.z} x2={look.x} y2={look.z} style={{ strokeWidth: `${unit}px` }} class="look" />}
              <circle cx={s.x} cy={s.z} r={unit * (t.index === selTrack ? 6 : 4.5)} />
              <text x={s.x + unit * 7} y={s.z - unit * 5} style={{ fontSize: `${unit * 11}px` }}>
                {t.index}
              </text>
            </g>
          );
        })}
      </svg>
    </div>
  );
}

const num = (n: number) => (n === -9999 ? 'unset' : Number.isInteger(n) ? String(n) : n.toFixed(3));

function Details(props: { v: CutsceneValue; sel: Sel; states: TrackState[]; time: number; open: (id: string) => void; play: (c: VoiceClip) => void }) {
  const { v, sel, states, open } = props;
  const tl = v.timeline;
  const tps = tl.ticksPerSecond;
  const rows: [string, string | preact.JSX.Element][] = [];
  let title = '';
  let track: TrackTimeline | undefined;
  if (sel.kind === 'sub') {
    const c: SubtitleCue = tl.subtitles[sel.i];
    title = `Subtitle cue (text ${c.text}, page ${c.page + 1})`;
    rows.push(['track', String(c.track)], ['time', `${c.start}–${c.end} (${fmtS(c.end - c.start, tps)})`], ['language', String(c.language)], ['colour', ['white', 'light yellow', 'dark grey'][c.color] ?? String(c.color)]);
    rows.push(['text', <span class="cs-text">{c.content}</span>]);
  } else if (sel.kind === 'voice') {
    const c = tl.voice[sel.i];
    title = `Voice clip ${c.mp3}`;
    rows.push(['track', String(c.track)], ['start', `${c.start} (${fmtS(c.start, tps)})`], ['until', c.until !== undefined ? String(c.until) : 'stream end'], ['volume', String(c.volume)]);
    rows.push([
      'asset',
      c.exists ? (
        <span class="btns">
          <button class="btn small" onClick={() => open(c.asset)}>
            Open {c.asset}
          </button>
          <button class="btn small" disabled={!voicePlayer.available} onClick={() => props.play(c)} title={voicePlayer.available ? '' : 'Playback arrives with the voice decoder'}>
            ▶ Play
          </button>
        </span>
      ) : (
        <span class="fine">bank 0x16 entry {c.mp3} is empty</span>
      ),
    ]);
  } else {
    track = tl.tracks[sel.track];
    if (!track) return <div class="cs-details empty">Nothing selected</div>;
    if (sel.kind === 'event') {
      const e = track.events.find((x) => x.index === sel.index)!;
      title = `Event ${e.index} of track ${track.index}: ${e.label}`;
      rows.push(['time', `${e.time} (${fmtS(e.time, tps)})${e.end !== undefined ? ` → ${e.end}` : ''}`]);
      rows.push(['raw', `type ${e.type}, delta ${e.delta}, value ${e.value}, unk4 ${e.a4}, unk5 ${e.a5}, unk6 ${e.a6}`]);
      if (e.detail) rows.push(['detail', e.detail]);
      for (const r of e.refs ?? [])
        rows.push([
          r.rel,
          <button class="btn small" onClick={() => open(r.id)}>
            {r.id}
          </button>,
        ]);
    } else if (sel.kind === 'key') {
      const c = track.channels.find((x) => x.channel === sel.channel)!;
      const k = c.keys[sel.key];
      title = `Key ${sel.key} of channel ${c.channel} (${c.meaning}), track ${track.index}`;
      rows.push(['time', `${k.time} (${fmtS(k.time, tps)})`], ['value', num(k.value)], ['to next', k.interp === 0 ? 'Catmull-Rom' : `linear (interp ${k.interp})`], ['field', `SeqTrackState.${c.field}`]);
    } else title = `Track ${track.index}: ${track.kind}`;
  }
  if (track) {
    const i = track.info;
    const s = states[track.index];
    rows.push(['track info', i ? `type ${i.type}, targetId ${i.targetId}, refId ${i.refId}, yOffset ${i.yOffset}, unk6 ${i.unk6}` : 'none']);
    rows.push(['span', `${track.start ?? '–'} – ${track.end ?? '–'}${track.sceneLength !== null && track.sceneLength !== -9999 ? `, scene length ${track.sceneLength}` : ''}`]);
    rows.push(['path', `${track.path.length} keys${v.paths[track.index] ? `, length ${v.paths[track.index]!.length.toFixed(1)}` : ''}`]);
    rows.push(['channels', track.channels.map((c) => `${c.channel} ${c.meaning} (${c.keys.length})`).join(', ') || 'none']);
    rows.push([`at ${props.time}`, `pos ${num(s.x)}, ${num(s.y)}, ${num(s.z)} · path ${num(s.pathPercent)}% · pitch ${num(s.pitch)} yaw ${num(s.yaw)} roll ${num(s.roll)}`]);
    const extra = (['unk18', 'unk1C', 'unk20', 'unk24', 'unk28', 'unk2C', 'unk30', 'unk34', 'yOffset', 'unk3C', 'unk40'] as const)
      .filter((k) => s[k] !== -9999 && s[k] !== 0)
      .map((k) => `${channelMeaning(track!.info?.type ?? 0, k)} ${num(s[k])}`);
    if (extra.length) rows.push(['state', extra.join(' · ')]);
  }
  return (
    <div class="cs-details">
      <h3>{title}</h3>
      <dl class="kv">
        {rows.map(([k, val], i) => (
          <Fragment key={i}>
            <dt>{k}</dt>
            <dd>{val}</dd>
          </Fragment>
        ))}
      </dl>
      {track && sel.kind === 'track' && (
        <div class="cs-evlist">
          {track.events.map((e) => (
            <div key={e.index} class={`cs-evrow e-${e.kind}`}>
              <span class="mono">{e.time}</span> <i class="dot" /> {e.label}
              {e.end !== undefined ? <span class="fine"> → {e.end}</span> : null}
            </div>
          ))}
        </div>
      )}
    </div>
  );
}
