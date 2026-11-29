// Pieces the audio views share: waveform canvas, play button, sound detail tables.

import { useEffect, useRef, useState } from 'preact/hooks';
import { TimelineTools, useTimeline } from '../../../ui/Timeline.tsx';
import type { PlayableSound, SoundInfo } from '../index.ts';
import { playheadSample, playPcm, stopAll } from './player.ts';
import './audio.css';

export const hex = (n: number) => '0x' + n.toString(16).toUpperCase();
export const us = (t: number) => (t === -1 ? 'forever' : t >= 1e6 ? `${(t / 1e6).toFixed(2)} s` : `${(t / 1e3).toFixed(1)} ms`);
export const secs = (samples: number, rate: number) => `${(samples / rate).toFixed(2)} s`;

/** Reads a theme variable off an element (works for both themes). */
export const cssVar = (el: Element, name: string) => getComputedStyle(el).getPropertyValue(name).trim() || '#888';

/**
 * Calls `cb` when the theme showing changes: the toggle (data-theme on <html>, see ui/theme.ts) or
 * the system scheme. Canvases read their colors when they draw, so they redraw on this.
 * Returns the unsubscribe function.
 */
export function onThemeChange(cb: () => void): () => void {
  const mo = new MutationObserver(cb);
  mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
  const mq = matchMedia('(prefers-color-scheme: dark)');
  mq.addEventListener('change', cb);
  return () => {
    mo.disconnect();
    mq.removeEventListener('change', cb);
  };
}

/**
 * Waveform of a sample with its loop shaded; a playhead while it plays. The time axis zooms and
 * scrolls like every timeline (ui/Timeline.tsx); `mini` is a fixed overview.
 */
export function Waveform(props: { pcm: Int16Array; loop?: { start: number; end: number }; mini?: boolean; playing?: boolean; rate?: number }) {
  const ref = useRef<HTMLCanvasElement>(null);
  const { pcm, loop } = props;
  const tl = useTimeline(Math.max(1, pcm.length), { min: 32, keys: !props.mini });
  const { t0, t1 } = tl.win;
  useEffect(() => {
    const c = ref.current;
    if (!c) return;
    let raf = 0;
    const draw = () => {
      const dpr = devicePixelRatio || 1;
      const w = Math.max(1, Math.round(c.clientWidth * dpr));
      const h = Math.max(1, Math.round(c.clientHeight * dpr));
      if (c.width !== w || c.height !== h) {
        c.width = w;
        c.height = h;
      }
      const g = c.getContext('2d')!;
      g.clearRect(0, 0, w, h);
      const n = pcm.length || 1;
      const x = (s: number) => ((s - t0) / (t1 - t0)) * w;
      if (loop && loop.end > loop.start) {
        g.fillStyle = cssVar(c, '--accent-soft');
        g.fillRect(x(loop.start), 0, Math.max(1, x(loop.end) - x(loop.start)), h);
      }
      g.strokeStyle = cssVar(c, '--line');
      g.lineWidth = 1;
      g.beginPath();
      g.moveTo(0, h / 2);
      g.lineTo(w, h / 2);
      g.stroke();
      g.fillStyle = cssVar(c, '--accent');
      const per = (t1 - t0) / w;
      for (let px = 0; px < w; px++) {
        const a = Math.floor(t0 + px * per);
        if (a >= pcm.length) break;
        const b = Math.min(pcm.length, Math.max(a + 1, Math.floor(t0 + (px + 1) * per)));
        let lo = 0;
        let hi = 0;
        for (let i = a; i < b; i++) {
          const v = pcm[i];
          if (v < lo) lo = v;
          if (v > hi) hi = v;
        }
        const y0 = h / 2 - (hi / 32768) * (h / 2 - 2);
        const y1 = h / 2 - (lo / 32768) * (h / 2 - 2);
        g.fillRect(px, y0, 1, Math.max(1, y1 - y0));
      }
      if (loop && loop.end > loop.start) {
        g.fillStyle = cssVar(c, '--text');
        g.fillRect(Math.round(x(loop.start)), 0, Math.max(1, dpr), h);
        g.fillRect(Math.round(x(loop.end)) - 1, 0, Math.max(1, dpr), h);
      }
      if (props.playing) {
        let s = playheadSample();
        if (s >= 0) {
          if (loop && loop.end > loop.start && s >= loop.end) s = loop.start + ((s - loop.start) % (loop.end - loop.start));
          g.fillStyle = cssVar(c, '--text');
          g.fillRect(x(Math.min(s, n)), 0, Math.max(1, 2 * dpr), h);
        }
        raf = requestAnimationFrame(draw);
      }
    };
    draw();
    const ro = new ResizeObserver(() => draw());
    ro.observe(c);
    // While playing, the animation frame loop redraws anyway.
    const off = onThemeChange(() => props.playing || draw());
    return () => {
      cancelAnimationFrame(raf);
      ro.disconnect();
      off();
    };
  }, [pcm, loop?.start, loop?.end, props.playing, t0, t1]);
  if (props.mini) return <canvas ref={ref} class="au-wave mini" aria-label="waveform" />;
  const rate = props.rate;
  return (
    <div>
      <canvas ref={ref} class="au-wave" tabIndex={0} aria-label="Waveform. Wheel to zoom the time axis, drag to scroll." {...tl.bind} />
      <TimelineTools tl={tl} format={(s) => (rate ? `${(s / rate).toFixed(3)} s` : `sample ${Math.round(s)}`)} label="Waveform controls" />
    </div>
  );
}

/** The loop of a sound if it fits its samples (decodeSound zero-pads an ADPCM loop that ends past the data). */
export function loopOf(s: SoundInfo & { pcm?: Int16Array }) {
  const l = s.wave.loop;
  const n = s.pcm?.length ?? (s.wave.type === 0 ? Math.max(s.wave.samples, l?.end ?? 0) : s.wave.samples);
  return l && l.end <= n && l.start < l.end ? { start: l.start, end: l.end } : undefined;
}

/** Play/stop for one sound; `looping` plays its loop forever, as the game does. */
export function usePlayer() {
  const [playing, setPlaying] = useState<string | null>(null);
  useEffect(() => () => stopAll(), []);
  const toggle = (key: string, s: PlayableSound, opt: { loop: boolean; gamePitch: boolean }) => {
    if (playing === key) {
      stopAll();
      return;
    }
    const loop = opt.loop ? loopOf(s) : undefined;
    playPcm(s.pcm, s.rate, { ratio: opt.gamePitch ? s.ratio : 1, loop, onEnd: () => setPlaying((p) => (p === key ? null : p)) });
    setPlaying(key);
  };
  return { playing, toggle, stop: stopAll };
}

export function SoundFacts(props: { s: SoundInfo; rate: number; sfx: boolean }) {
  const { s, rate } = props;
  const e = s.envelope;
  const k = s.keyMap;
  const w = s.wave;
  return (
    <div class="au-grid">
      <div class="au-card">
        <h3>Wave table</h3>
        <dl class="kv">
          <dt>Data</dt>
          <dd>
            {hex(w.base)} + {w.len} bytes
          </dd>
          <dt>Type</dt>
          <dd>{w.type === 0 ? `VADPCM, order ${w.order}, ${w.predictors} predictor${w.predictors === 1 ? '' : 's'}` : 'raw 16-bit'}</dd>
          <dt>Samples</dt>
          <dd>
            {w.samples.toLocaleString()} ({secs(w.samples, rate)} at {rate} Hz)
          </dd>
          <dt>Loop</dt>
          <dd>{w.loop ? `${w.loop.start}–${w.loop.end}, ${w.loop.count === 0xffffffff ? 'forever' : w.loop.count + ' times'}` : 'none'}</dd>
          {w.ext !== undefined && (
            <>
              <dt>unk14 list</dt>
              <dd>{w.ext} entries (never read by the game)</dd>
            </>
          )}
        </dl>
      </div>
      <div class="au-card">
        <h3>Envelope</h3>
        <dl class="kv">
          <dt>Attack</dt>
          <dd>
            {us(e.attackTime)} to {e.attackVolume}
          </dd>
          <dt>Decay</dt>
          <dd>
            {us(e.decayTime)} to {e.decayVolume}
          </dd>
          <dt>Release</dt>
          <dd>{us(e.releaseTime)}</dd>
        </dl>
      </div>
      <div class="au-card">
        <h3>Key map</h3>
        {props.sfx ? (
          <dl class="kv">
            <dt>Pitch</dt>
            <dd>
              keyBase {k.keyBase}
              {k.keyMax & 0x20 ? ' (detune ignored)' : `, detune ${k.detune} cents`}
            </dd>
            <dt>Volume group</dt>
            <dd>{k.keyMin & 0x1f} (keyMin & 0x1F)</dd>
            <dt>FX send</dt>
            <dd>+{(k.keyMax & 0xf) << 3} (keyMax & 0xF)</dd>
            <dt>Flags</dt>
            <dd>{hex(k.keyMax & 0xf0)} (keyMax & 0xF0)</dd>
            <dt>Velocity</dt>
            <dd>
              {k.velocityMin}–{k.velocityMax}
            </dd>
          </dl>
        ) : (
          <dl class="kv">
            <dt>Keys</dt>
            <dd>
              {k.keyMin}–{k.keyMax}, base {k.keyBase}
            </dd>
            <dt>Detune</dt>
            <dd>{k.detune} cents</dd>
            <dt>Velocity</dt>
            <dd>
              {k.velocityMin}–{k.velocityMax}
            </dd>
          </dl>
        )}
        <dl class="kv">
          <dt>Pan / volume</dt>
          <dd>
            {s.samplePan} / {s.sampleVolume}
          </dd>
        </dl>
      </div>
    </div>
  );
}

/** Key range bars over the 128 MIDI keys (a marker at the base key). */
export function KeyBar(props: { keyMin: number; keyMax: number; keyBase: number }) {
  const pct = (k: number) => `${(k / 128) * 100}%`;
  return (
    <div class="au-keys" title={`keys ${props.keyMin}–${props.keyMax}, base ${props.keyBase}`}>
      <i style={{ left: pct(props.keyMin), width: pct(Math.max(1, props.keyMax - props.keyMin + 1)) }} />
      <b style={{ left: pct(props.keyBase) }} />
    </div>
  );
}
