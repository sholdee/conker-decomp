// seq/<n>: a compact MIDI sequence: tracks, piano roll, loop markers and an event list. Playback
// goes through the game's synthesizer once one is registered (synth.ts).

import { useEffect, useRef, useState } from 'preact/hooks';
import { keyProps, usePlayPause } from '../../../ui/keys.ts';
import { TimelineTools, useTimeline } from '../../../ui/Timeline.tsx';
import type { ViewProps } from '../../../ui/views.ts';
import type { SequenceValue } from '../index.ts';
import { cssVar, onThemeChange } from './common.tsx';
import { onSynthChange, sequenceSynth } from './synth.ts';
import { rowNav } from '../../../ui/rows.ts';

function PianoRoll(props: { v: SequenceValue; track: number | null; onHover: (s: string) => void }) {
  const ref = useRef<HTMLCanvasElement>(null);
  const { v, track } = props;
  // Key range of the notes, padded.
  let kmin = 127;
  let kmax = 0;
  for (let i = 0; i < v.notes.length; i += 5) {
    kmin = Math.min(kmin, v.notes[i + 2]);
    kmax = Math.max(kmax, v.notes[i + 2]);
  }
  if (kmin > kmax) {
    kmin = 48;
    kmax = 72;
  }
  kmin = Math.max(0, kmin - 2);
  kmax = Math.min(127, kmax + 2);
  const len = Math.max(1, v.length);
  const tl = useTimeline(len, { min: Math.max(1, v.division) });
  const { t0, t1 } = tl.win;
  useEffect(() => {
    const c = ref.current;
    if (!c) return;
    const draw = () => {
      const dpr = devicePixelRatio || 1;
      const w = Math.max(1, Math.round(c.clientWidth * dpr));
      const h = Math.max(1, Math.round(c.clientHeight * dpr));
      c.width = w;
      c.height = h;
      const g = c.getContext('2d')!;
      g.clearRect(0, 0, w, h);
      const rows = kmax - kmin + 1;
      const rh = h / rows;
      const x = (t: number) => ((t - t0) / (t1 - t0)) * w;
      // Octave lines (C) and bar lines every 4 quarters.
      g.fillStyle = cssVar(c, '--line');
      for (let k = kmin; k <= kmax; k++) if (k % 12 === 0) g.fillRect(0, h - (k - kmin + 1) * rh, w, Math.max(1, dpr));
      // Bar lines, thinned to keep at least 24 px between them.
      let bar = v.division * 4;
      while (bar > 0 && x(bar) < 24 * dpr) bar *= 2;
      g.globalAlpha = 0.6;
      if (bar > 0) for (let t = Math.ceil(t0 / bar) * bar || bar; t < Math.min(len, t1); t += bar) g.fillRect(x(t), 0, Math.max(1, dpr * 0.5), h);
      g.globalAlpha = 1;
      const draw = (hi: boolean) => {
        g.fillStyle = cssVar(c, hi ? '--accent' : '--muted');
        g.globalAlpha = hi ? 1 : track === null ? 0.75 : 0.25;
        for (let i = 0; i < v.notes.length; i += 5) {
          const tr = v.notes[i + 4];
          if ((track === tr) !== hi) continue;
          const n0 = v.notes[i];
          const d = v.notes[i + 1];
          if (n0 > t1 || n0 + d < t0) continue;
          const k = v.notes[i + 2];
          g.fillRect(x(n0), h - (k - kmin + 1) * rh, Math.max(dpr, x(n0 + d) - x(n0) - dpr), Math.max(dpr, rh - dpr));
        }
        g.globalAlpha = 1;
      };
      draw(false);
      if (track !== null) draw(true);
      g.fillStyle = cssVar(c, '--text');
      for (const l of v.loops) {
        if (track !== null && l.track !== track) continue;
        g.fillRect(x(l.tick) - (l.kind === 'end' ? dpr : 0), 0, Math.max(1, dpr), h);
      }
    };
    draw();
    const ro = new ResizeObserver(() => draw());
    ro.observe(c);
    const off = onThemeChange(draw);
    return () => {
      ro.disconnect();
      off();
    };
  }, [v, track, t0, t1]);
  const hover = (e: MouseEvent) => {
    const c = ref.current!;
    const r = c.getBoundingClientRect();
    const t = tl.t(e.clientX - r.left, r.width);
    const k = kmax - Math.floor(((e.clientY - r.top) / r.height) * (kmax - kmin + 1));
    let hit = '';
    for (let i = 0; i < v.notes.length; i += 5) {
      if (v.notes[i + 2] !== k || t < v.notes[i] || t > v.notes[i] + v.notes[i + 1]) continue;
      if (track !== null && v.notes[i + 4] !== track) continue;
      hit = ` · track ${v.notes[i + 4]}, note ${k}, velocity ${v.notes[i + 3]}, tick ${v.notes[i]} for ${v.notes[i + 1]}`;
      break;
    }
    props.onHover(`tick ${Math.round(t)} (bar ${Math.floor(t / (v.division * 4)) + 1}), key ${k}${hit}`);
  };
  const height = Math.min(520, Math.max(220, (kmax - kmin + 1) * 6));
  return (
    <>
      <canvas
        ref={ref}
        class="au-roll"
        tabIndex={0}
        {...tl.bind}
        style={{ height: `${height}px`, ...tl.bind.style }}
        onMouseMove={hover}
        onMouseLeave={() => props.onHover('')}
        aria-label="Piano roll. Wheel to zoom the time axis, drag to scroll."
      />
      <TimelineTools tl={tl} format={(t) => `tick ${Math.round(t)}`} label="Piano roll controls" />
    </>
  );
}

export default function SequenceView({ decoded, client, asset, open }: ViewProps<SequenceValue>) {
  const v = decoded.value;
  const [track, setTrack] = useState<number | null>(null);
  const [hover, setHover] = useState('');
  const [synth, setSynth] = useState(sequenceSynth());
  const [handle, setHandle] = useState<{ stop(): void } | null>(null);
  useEffect(() => onSynthChange(() => setSynth(sequenceSynth())), []);
  useEffect(() => () => handle?.stop(), [handle]);
  const t0 = v.tempos.find((t) => t.tick === 0);
  const bpm = t0 ? (60e6 / t0.usPerQuarter).toFixed(1) : (60e6 / (488 * v.division)).toFixed(1);
  const listing = track === null ? v.listing : v.listing.filter((e) => e.track === track);
  usePlayPause(synth ? () => void play() : undefined);
  const play = async () => {
    if (handle) {
      handle.stop();
      setHandle(null);
      return;
    }
    if (!synth) return;
    const h = await synth.play(client, asset.id, { loop: true });
    setHandle(h);
    h.onEnd?.(() => setHandle(null));
  };
  return (
    <div class="au">
      <div class="au-facts">
        <span>
          Tracks<b>{v.tracks.length}</b>
        </span>
        <span>
          Division<b>{v.division} ticks/quarter</b>
        </span>
        <span>
          Length<b>
            {v.length.toLocaleString()} ticks, {v.seconds.toFixed(1)} s
          </b>
        </span>
        <span>
          Tempo<b>
            {bpm} bpm{v.tempos.length > 1 ? ` (${v.tempos.length} changes)` : ''}
          </b>
        </span>
        <span>
          Notes<b>{(v.notes.length / 5).toLocaleString()}</b>
        </span>
        <span>
          Loops<b>{v.loops.filter((l) => l.kind === 'start').length}</b>
        </span>
      </div>
      <div class="au-tools">
        <button class="btn primary au-play" disabled={!synth} onClick={play} {...(synth ? keyProps('play', `Play through ${synth.name}`) : { title: '' })}>
          {handle ? 'Stop' : 'Play'}
        </button>
        <span class="au-note">
          {synth
            ? `Plays through ${synth.name}.`
            : "Playback needs the game's own synthesizer, which a later version adds. Export the MIDI file, or play the instruments one by one."}
        </span>
      </div>
      <div>
        <PianoRoll v={v} track={track} onHover={setHover} />
        <div class="au-hover">{hover || 'Notes of all tracks; pick a track below to highlight it. Vertical lines are loop starts and ends.'}</div>
      </div>
      <div class="au-card">
        <h3>Tracks</h3>
        <table class="au-table">
          <thead>
            <tr>
              <th>Track</th>
              <th class="num">Events</th>
              <th class="num">Notes</th>
              <th class="num">Controllers</th>
              <th class="num">Pitch bends</th>
              <th class="num">Loops</th>
              <th class="num">Back-refs</th>
              <th class="num">Ends at</th>
              <th>Programs</th>
            </tr>
          </thead>
          <tbody>
            {v.tracks.map((t) => (
              <tr
                key={t.track}
                class={track === t.track ? 'sel click' : 'click'}
                onClick={() => setTrack(track === t.track ? null : t.track)}
                {...rowNav(track === null ? t === v.tracks[0] : track === t.track, () => setTrack(track === t.track ? null : t.track))}
              >
                <td>{t.track}</td>
                <td class="num">{t.events}</td>
                <td class="num">{t.notes}</td>
                <td class="num">{t.controllers}</td>
                <td class="num">{t.pitchBends}</td>
                <td class="num">{t.loops}</td>
                <td class="num">{t.backrefs}</td>
                <td class="num">{t.endTick}</td>
                <td>
                  {t.programs.map((p) => (
                    <button
                      class="btn small"
                      key={p}
                      style={{ marginRight: '4px' }}
                      onClick={(e) => {
                        e.stopPropagation();
                        open(`inst/${p}`);
                      }}
                    >
                      {p}
                    </button>
                  ))}
                </td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
      <div class="au-card">
        <h3>Events{track === null ? '' : ` of track ${track}`} (first {listing.length})</h3>
        <div class="au-scroll" style={{ maxHeight: '360px' }}>
          <table class="au-table">
            <thead>
              <tr>
                <th class="num">Tick</th>
                <th class="num">Track</th>
                <th>Event</th>
              </tr>
            </thead>
            <tbody>
              {listing.slice(0, 600).map((e, i) => (
                <tr key={i}>
                  <td class="num">{e.tick}</td>
                  <td class="num">{e.track}</td>
                  <td>{e.text}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      </div>
    </div>
  );
}
