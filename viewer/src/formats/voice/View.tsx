// Voice stream view: waveform (decoded on the main thread with decodeAudioData), the lip-sync cue
// timeline, play/stop, stream facts and the cue list.

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import { effectiveTheme } from '../../ui/theme.ts';
import { keyProps, usePlayPause } from '../../ui/keys.ts';
import { TimelineTools, useTimeline } from '../../ui/Timeline.tsx';
import type { ViewProps } from '../../ui/views.ts';
import { cleanMp3Of, decodeMp3 } from './audio.ts';
import type { VoiceValue } from './index.ts';
import type { Cue } from './stream.ts';
import { rowNav } from '../../ui/rows.ts';

// Colors come from the theme's CSS variables only; cue expressions cycle through these.
const CUE_VARS = ['--cov-decoded', '--cov-code', '--accent', '--cov-meta', '--cov-undecoded', '--ok', '--warn', '--cov-padding'];
const css = (name: string) => getComputedStyle(document.documentElement).getPropertyValue(name).trim() || '#888';

/** The theme showing now; changes when App sets data-theme or the system scheme flips (so the
 *  canvas, which reads CSS variables once per draw, redraws). */
function useTheme() {
  const [t, setT] = useState(effectiveTheme);
  useEffect(() => {
    const update = () => setT(effectiveTheme());
    const mo = new MutationObserver(update);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    const mq = matchMedia('(prefers-color-scheme: dark)');
    mq.addEventListener('change', update);
    return () => {
      mo.disconnect();
      mq.removeEventListener('change', update);
    };
  }, []);
  return t;
}

const fmtTime = (s: number) => `${Math.floor(s / 60)}:${(s % 60).toFixed(2).padStart(5, '0')}`;

/** What face_processMessages / face_applyScriptedExpression do with a cue. */
export function cueMeaning(c: Cue): string {
  if (c.kind !== 'expression') return `type 0x${c.type.toString(16)}: ignored by face_processMessages`;
  const e = c.expression!;
  // src: src/game/Face/ScriptedExpression/scriptedexpression.c:face_applyScriptedExpression, face_updateScripted
  if (e === 0) return 'ends scripted mode, expression 0 over 10 ticks';
  if (e === 1) return 'mode 2: would step through expressions 0–4 while D_800427F0 > 1000, but nothing sets D_800427F0, so it never steps';
  const d = Math.min(20, Math.max(1, c.morphDuration!));
  return `expression ${e}, morph over ${d} tick${d === 1 ? '' : 's'}`;
}

function useWidth(ref: { current: HTMLElement | null }) {
  const [w, setW] = useState(800);
  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setW(Math.max(200, Math.floor(el.clientWidth))));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  return w;
}

export default function VoiceView({ asset, decoded, client }: ViewProps<VoiceValue>) {
  const v = decoded.value;
  const [buf, setBuf] = useState<AudioBuffer | null>(null);
  const [err, setErr] = useState<string | null>(null);
  const [playing, setPlaying] = useState(false);
  const [pos, setPos] = useState(0);
  const [hover, setHover] = useState<Cue | null>(null);
  const wrap = useRef<HTMLDivElement>(null);
  const canvas = useRef<HTMLCanvasElement>(null);
  const audio = useRef<{ ctx: AudioContext; src: AudioBufferSourceNode; t0: number; from: number } | null>(null);
  const width = useWidth(wrap);
  const theme = useTheme();
  const H = 160;
  const LANE = 30;

  useEffect(() => {
    let live = true;
    setBuf(null);
    setErr(null);
    setPos(0);
    cleanMp3Of(asset.id, client)
      .then((mp3) => decodeMp3(mp3, v.sampleRate))
      .then((b) => live && setBuf(b))
      .catch((e) => live && setErr(`decodeAudioData failed: ${(e as Error).message ?? e}`));
    return () => {
      live = false;
      stop();
    };
  }, [asset.id]);

  const duration = buf ? buf.duration : v.duration;
  // The time axis zooms and scrolls like every timeline (ui/Timeline.tsx).
  const tl = useTimeline(duration, { min: 0.01 });
  const { t0, t1 } = tl.win;
  const tx = (t: number) => tl.x(t, width);

  // Peaks per pixel column of the visible window.
  const peaks = useMemo(() => {
    if (!buf) return null;
    const d = buf.getChannelData(0);
    const out = new Float32Array(width * 2);
    const per = ((t1 - t0) * buf.sampleRate) / width;
    const first = t0 * buf.sampleRate;
    for (let x = 0; x < width; x++) {
      let lo = 0, hi = 0;
      const s = Math.floor(first + x * per), e = Math.min(d.length, Math.floor(first + (x + 1) * per) + 1);
      for (let i = s; i < e; i++) {
        const q = d[i];
        if (q < lo) lo = q;
        if (q > hi) hi = q;
      }
      out[2 * x] = lo;
      out[2 * x + 1] = hi;
    }
    return out;
  }, [buf, width, t0, t1]);

  useEffect(() => {
    const c = canvas.current;
    if (!c) return;
    const dpr = window.devicePixelRatio || 1;
    c.width = width * dpr;
    c.height = (H + LANE) * dpr;
    const g = c.getContext('2d')!;
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, width, H + LANE);
    g.fillStyle = css('--panel-2');
    g.fillRect(0, 0, width, H);
    g.strokeStyle = css('--line');
    g.beginPath();
    g.moveTo(0, H / 2 + 0.5);
    g.lineTo(width, H / 2 + 0.5);
    g.stroke();
    if (peaks) {
      g.fillStyle = css('--accent');
      for (let x = 0; x < width; x++) {
        const lo = peaks[2 * x], hi = peaks[2 * x + 1];
        const y0 = H / 2 - hi * (H / 2 - 4), y1 = H / 2 - lo * (H / 2 - 4);
        g.fillRect(x, y0, 1, Math.max(1, y1 - y0));
      }
    }
    // cue lane: each cue spans to the next one
    g.fillStyle = css('--panel');
    g.fillRect(0, H, width, LANE);
    const cues = v.cues;
    for (let i = 0; i < cues.length; i++) {
      const c = cues[i];
      const x0 = tx(c.time);
      const x1 = i + 1 < cues.length ? tx(cues[i + 1].time) : tx(c.time + (c.value ?? 0) / v.sampleRate);
      if (x1 < 0 || x0 > width) continue;
      const e = c.expression ?? 0;
      g.fillStyle = css(CUE_VARS[e % CUE_VARS.length]);
      g.globalAlpha = c === hover ? 1 : 0.75;
      g.fillRect(x0, H + 4, Math.max(2, Math.min(width, x1) - x0 - 1), LANE - 8);
      g.globalAlpha = 1;
      if (x1 - x0 > 18) {
        g.fillStyle = css('--panel');
        g.font = '11px ' + css('--mono');
        g.fillText(String(e), x0 + 3, H + LANE / 2 + 4);
      }
      g.fillStyle = css('--text');
      g.fillRect(x0, H, 1, 4);
    }
    // playhead
    if (pos > 0) {
      g.fillStyle = css('--text');
      g.fillRect(tx(pos), 0, 1.5, H + LANE);
    }
  }, [peaks, width, pos, hover, v, theme, t0, t1]);

  function stop() {
    const a = audio.current;
    if (a) {
      try {
        a.src.stop();
      } catch {
        /* already stopped */
      }
      a.ctx.close();
      audio.current = null;
    }
    setPlaying(false);
  }

  function play(from = 0) {
    if (!buf) return;
    stop();
    const ctx = new AudioContext();
    const src = ctx.createBufferSource();
    src.buffer = buf;
    src.connect(ctx.destination);
    src.start(0, from);
    audio.current = { ctx, src, t0: ctx.currentTime, from };
    src.onended = () => {
      if (audio.current?.src === src) stop();
    };
    setPlaying(true);
    const tick = () => {
      const a = audio.current;
      if (!a || a.src !== src) return;
      setPos(a.from + (a.ctx.currentTime - a.t0));
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }

  const toggle = () => (playing ? stop() : play(pos >= duration ? 0 : pos));
  usePlayPause(buf ? toggle : undefined);

  const cueAt = (x: number) => {
    const t = tl.t(x, width);
    let best: Cue | null = null;
    for (const c of v.cues) if (c.time <= t) best = c;
    return best;
  };

  const kbps = Object.entries(v.bitrates)
    .sort((a, b) => b[1] - a[1])
    .map(([k, n]) => `${k} kbps × ${n}`)
    .join(', ');
  const b = v.bytes;
  const pct = (n: number) => `${((100 * n) / b.total).toFixed(2)}%`;

  return (
    <div style={{ padding: '16px 20px', display: 'flex', flexDirection: 'column', gap: '16px' }}>
      <div style={{ display: 'flex', alignItems: 'center', gap: '10px', flexWrap: 'wrap' }}>
        <button class="btn primary" disabled={!buf} onClick={toggle} {...keyProps('play', playing ? 'Stop' : 'Play')}>
          {playing ? 'Stop' : 'Play'}
        </button>
        <button class="btn" disabled={!buf} onClick={() => { stop(); setPos(0); }}>
          Rewind
        </button>
        <span class="fine" style={{ fontFamily: 'var(--mono)' }}>
          {fmtTime(pos)} / {fmtTime(duration)}
        </span>
        <span class="spacer" />
        <span class="fine">
          {v.cues.length} lip-sync cue{v.cues.length === 1 ? '' : 's'} · {v.frameCount} frames · {v.sampleRate} Hz mono
        </span>
      </div>
      {err && <div class="error">{err}</div>}
      <div ref={wrap} style={{ width: '100%', position: 'relative' }}>
        <canvas
          ref={canvas}
          tabIndex={0}
          aria-label="Waveform and lip-sync cues. Click to play from a point; wheel to zoom the time axis, drag to scroll."
          {...tl.bind}
          style={{ width: `${width}px`, height: `${H + LANE}px`, display: 'block', borderRadius: '6px', border: '1px solid var(--line)', cursor: buf ? 'pointer' : 'default', ...tl.bind.style }}
          onClick={(e) => {
            if (tl.wasDrag()) return;
            const r = (e.currentTarget as HTMLCanvasElement).getBoundingClientRect();
            const t = tl.t(e.clientX - r.left, width);
            setPos(t);
            play(t);
          }}
          onMouseMove={(e) => {
            const r = (e.currentTarget as HTMLCanvasElement).getBoundingClientRect();
            setHover(e.clientY - r.top > H ? cueAt(e.clientX - r.left) : null);
          }}
          onMouseLeave={() => setHover(null)}
        />
        {!buf && !err && <div class="fine" style={{ position: 'absolute', left: '12px', top: '10px' }}>Decoding audio…</div>}
        <TimelineTools tl={tl} format={fmtTime} label="Waveform controls" />
        <div class="fine" style={{ minHeight: '18px', marginTop: '4px' }}>
          {hover ? `frame ${hover.frame} · ${hover.time.toFixed(3)} s · ${cueMeaning(hover)} · value ${hover.value} samples` : v.cues.length ? 'Lane: lip-sync cues, coloured and numbered by expression index. Click the waveform to play from there.' : 'No lip-sync cues in this stream.'}
        </div>
      </div>

      <div style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fit, minmax(300px, 1fr))', gap: '16px' }}>
        <section>
          <h3 style={{ margin: '0 0 8px', fontSize: '13px' }}>Stream</h3>
          <dl class="kv">
            <dt>Format</dt>
            <dd>MPEG-2 layer III, {v.sampleRate} Hz, mono, {v.samplesPerFrame} samples/frame</dd>
            <dt>Bitrate</dt>
            <dd>{kbps || '—'}</dd>
            <dt>Duration</dt>
            <dd>{v.duration.toFixed(3)} s ({v.totalSamples.toLocaleString()} samples)</dd>
            <dt>Ends</dt>
            <dd>
              at 0x{v.streamEnd.toString(16).toUpperCase()}: {v.endReason}
              {v.endByte !== undefined ? ` (byte 0x${v.endByte.toString(16).toUpperCase().padStart(2, '0')})` : ''}
            </dd>
            {v.notes.length > 0 && (
              <>
                <dt>Used by</dt>
                <dd>{v.notes.join('; ')}</dd>
              </>
            )}
          </dl>
        </section>
        <section>
          <h3 style={{ margin: '0 0 8px', fontSize: '13px' }}>Bytes</h3>
          <dl class="kv">
            <dt>Frames</dt>
            <dd>{b.frames.toLocaleString()} ({pct(b.frames)})</dd>
            <dt>Cue strings</dt>
            <dd>{b.cues.toLocaleString()} ({pct(b.cues)})</dd>
            <dt>ID3v1 tag</dt>
            <dd>{b.id3 ? `128 (${pct(128)})` : 'none'}</dd>
            <dt>Never read</dt>
            <dd>
              {b.unread.toLocaleString()} ({pct(b.unread)}) after the stream's end
              {b.unread > 0 && `; ${b.mirrored.toLocaleString()} of them a byte-reversed copy of earlier bytes of this file`}
            </dd>
            {v.mirror.length > 0 && (
              <>
                <dt>Reversed from</dt>
                <dd style={{ fontFamily: 'var(--mono)' }}>
                  {v.mirror.map((r) => `0x${r.at.toString(16).toUpperCase()}+${r.length} ← 0x${r.source.toString(16).toUpperCase()}`).join(', ')}
                </dd>
              </>
            )}
            {v.id3 && (
              <>
                <dt>ID3 title</dt>
                <dd>{v.id3.title || '—'}</dd>
                <dt>ID3 comment</dt>
                <dd>
                  <code>{v.id3.comment || '—'}</code>
                </dd>
              </>
            )}
          </dl>
        </section>
      </div>

      {v.cues.length > 0 && (
        <section>
          <h3 style={{ margin: '0 0 8px', fontSize: '13px' }}>Lip-sync cues</h3>
          <div style={{ maxHeight: '320px', overflow: 'auto', border: '1px solid var(--line)', borderRadius: '6px' }}>
            <table style={{ borderCollapse: 'collapse', width: '100%', fontSize: '12.5px' }}>
              <thead>
                <tr style={{ position: 'sticky', top: '0', background: 'var(--panel-2)', textAlign: 'left' }}>
                  {['#', 'Frame', 'Time', 'Expr', 'Value', 'Meaning', 'Bytes'].map((h) => (
                    <th style={{ padding: '4px 8px', fontWeight: 600 }} key={h}>
                      {h}
                    </th>
                  ))}
                </tr>
              </thead>
              <tbody>
                {v.cues.map((c, i) => (
                  <tr
                    key={c.start}
                    style={{ borderTop: '1px solid var(--line)', cursor: 'pointer', background: c === hover ? 'var(--sel)' : undefined }}
                    onClick={() => { setPos(c.time); play(c.time); }}
                    // Up and Down move between the cues; Enter plays from the cue.
                    {...rowNav(i === 0, () => { setPos(c.time); play(c.time); }, false)}
                  >
                    <td style={{ padding: '3px 8px', color: 'var(--muted)' }}>{i}</td>
                    <td style={{ padding: '3px 8px' }}>{c.frame}</td>
                    <td style={{ padding: '3px 8px', fontFamily: 'var(--mono)' }}>{c.time.toFixed(3)}</td>
                    <td style={{ padding: '3px 8px' }}>
                      <span style={{ display: 'inline-block', width: '9px', height: '9px', borderRadius: '2px', marginRight: '6px', background: `var(${CUE_VARS[(c.expression ?? 0) % CUE_VARS.length]})` }} />
                      {c.expression ?? '—'}
                    </td>
                    <td style={{ padding: '3px 8px', fontFamily: 'var(--mono)' }}>{c.value ?? '—'}</td>
                    <td style={{ padding: '3px 8px' }}>{cueMeaning(c)}</td>
                    <td style={{ padding: '3px 8px', fontFamily: 'var(--mono)', color: 'var(--muted)' }}>{c.bytes.map((x) => x.toString(16).padStart(2, '0')).join(' ')}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
          <p class="fine" style={{ margin: '6px 0 0' }}>
            A cue follows each frame whose copyright bit is set. Byte 3 − 1 is the expression index in the speaking character's expression table; bytes 4–7 hold a 28-bit value (7 bits each)
            that in the ROMs matches the samples until the next cue. face_processMessages divides it by 367 (about 22050 / 60, so presumably samples to 1/60 s ticks) for the morph time.
            If the speaker has no expression table, any expression but 0 sets mode 1 (levelMode follows D_800427F0 &lt; 1000; nothing sets D_800427F0, so levelMode stays 0) and 0 turns it off.
          </p>
        </section>
      )}
    </div>
  );
}
