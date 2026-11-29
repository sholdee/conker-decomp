// Animation playback on a character model in the model view: the list of the model's anims (its bank 0F table and
// bank 02 clips, formats/anim/character.ts) for the side panel, and the transport under the viewport (play and
// pause on Space, a zoomable frame lane on the shared timeline, a scrub slider, speed, root motion and the vertex
// morph keyframe). The pose is the port of the game's evaluator (formats/anim/eval.ts), skinned on the CPU
// (render/pose.ts) onto the textured, lit model. The link keeps the anim (`clip`) and the frame (`t`).

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import type { AnimClipValue, MorphValue } from '../anim/index.ts';
import { evalBones, morphDeltas, type CharacterAnim } from '../anim/character.ts';
import { buildBoneMatrices } from '../anim/eval.ts';
import { ANIM_FPS } from '../anim/export.ts';
import { flagNames } from '../anim/ClipView.tsx';
import type { ModelViewer } from '../../render/viewer.ts';
import type { Client } from '../../ui/client.ts';
import { currentParams, writeParams } from '../../ui/hashstate.ts';
import { keyProps, usePlayPause } from '../../ui/keys.ts';
import { TimelineTools, useTimeline } from '../../ui/Timeline.tsx';
import type { DecodedModel } from './common.ts';

const SPEEDS = [0.1, 0.25, 0.5, 1, 2];

/** The anim the link names (`clip`), if the model has it. */
export function linkedAnim(v: DecodedModel): string | null {
  const k = currentParams().clip;
  return k && v.anims?.anims.some((a) => a.key === k) ? k : null;
}

/** The side panel list: every anim the model can play, with a filter. */
export function AnimList(props: { v: DecodedModel; selected: string | null; select: (key: string | null) => void; open: (id: string) => void }) {
  const list = props.v.anims!;
  const [q, setQ] = useState('');
  // The anim the link opened is scrolled into view once.
  const seen = useRef(false);
  const shown = useMemo(() => {
    const s = q.trim().toLowerCase();
    return s ? list.anims.filter((a) => `${a.name} ${a.stateProc ?? ''} ${a.clip}`.toLowerCase().includes(s)) : list.anims;
  }, [list, q]);
  return (
    <div class="mv-anims">
      <div class="mv-row">
        <input type="search" class="mv-anim-q" placeholder="Filter anims" aria-label="Filter the anims" value={q} onInput={(e) => setQ((e.target as HTMLInputElement).value)} />
        <button class="btn small" aria-pressed={props.selected === null} onClick={() => props.select(null)} title="Show the bind pose">
          Bind pose
        </button>
      </div>
      <p class="fine">
        {list.anims.length} anims from{' '}
        {list.table ? (
          <a
            href="#"
            onClick={(e) => {
              e.preventDefault();
              props.open(list.table!);
            }}
          >
            {list.table}
          </a>
        ) : (
          'no anim table'
        )}{' '}
        and bank 02 [{list.leader}], at {ANIM_FPS} frames per second.
      </p>
      <div role="group" aria-label="Anims">
        {shown.map((a) => (
          <button
            key={a.key}
            class="mv-anim"
            ref={
              props.selected === a.key
                ? (el) => {
                    if (!el || seen.current) return;
                    seen.current = true;
                    el.scrollIntoView({ block: 'nearest' });
                  }
                : undefined
            }
            aria-pressed={props.selected === a.key} onClick={() => props.select(a.key)} title={`clip ${a.clip} · ${flagNames(a.flags & 0xf0)}${a.stateProc ? ` · then ${a.stateProc}` : ''}`}>
            <span class="lbl">{a.name}</span>
            <span class="meta">
              {a.flags & 0x40 ? 'root motion · ' : ''}
              {a.numFrames} f
            </span>
          </button>
        ))}
      </div>
      {list.skipped.length > 0 && (
        <p class="fine">
          Not playable on this model: {list.skipped.map((s) => `${s.name} (${s.reason})`).join('; ')}.
        </p>
      )}
    </div>
  );
}

/** The morph offsets of keyframe `k` for this model's mesh, from the bank 13 files of its group. */
async function loadMorph(client: Client, v: DecodedModel, k: number): Promise<Float32Array | null> {
  if (!v.morph) return null;
  const parts: { start: number; count: number; positions: Int16Array | null }[] = [];
  let file: Int16Array | null = null;
  for (let p = 0; ; p++) {
    let d: MorphValue;
    try {
      d = (await client.decode(`t/19/${v.morph.group}/${p}/${k}`)).value as MorphValue;
    } catch {
      break;
    }
    if (!d.base) continue;
    file = d.base.positions;
    const pos = d.keyframes[k];
    parts.push({ start: d.base.start, count: pos ? pos.length / 3 : 0, positions: pos });
  }
  return file ? morphDeltas(v.mesh, file, parts) : null;
}

export function AnimTransport(props: { v: DecodedModel; anim: CharacterAnim | null; client: Client; assetId: string; viewer: () => ModelViewer | null }) {
  const { v, anim } = props;
  const [clip, setClip] = useState<AnimClipValue | null>(null);
  const [error, setError] = useState<string | null>(null);
  const n = anim?.numFrames ?? 1;
  const st = useRef({ frame: 0, playing: false, speed: 1, rootMotion: false, last: 0, dirty: true, wrote: 0 });
  const [frame, setFrame] = useState(0);
  const [playing, setPlaying] = useState(false);
  const [speed, setSpeed] = useState(1);
  const [rootMotion, setRootMotion] = useState(false);
  const [morphKey, setMorphKey] = useState(-1);
  const morph = useRef<Float32Array | null>(null);
  const bones = useMemo(() => evalBones(v.bones), [v]);
  const tl = useTimeline(Math.max(1, n), { min: Math.min(4, n), keys: false });

  // A new anim: load its clip, start at the link's frame (paused) or at 0 (playing).
  useEffect(() => {
    setClip(null);
    setError(null);
    if (!anim) {
      st.current.playing = false;
      setPlaying(false);
      return;
    }
    let alive = true;
    const t = Number(currentParams().t);
    const fromLink = currentParams().clip === anim.key && Number.isFinite(t) && t > 0;
    st.current.frame = fromLink ? Math.min(t, n - 0.001) : 0;
    st.current.playing = !fromLink;
    st.current.dirty = true;
    setPlaying(!fromLink);
    setFrame(st.current.frame);
    props.client
      .decode(anim.header)
      .then((d) => alive && setClip(d.value as AnimClipValue))
      .catch((e) => alive && setError((e as Error).message));
    return () => {
      alive = false;
    };
  }, [anim, v]);

  useEffect(() => {
    let alive = true;
    if (morphKey < 0) {
      morph.current = null;
      st.current.dirty = true;
      return;
    }
    loadMorph(props.client, v, morphKey).then((m) => {
      if (!alive) return;
      morph.current = m;
      st.current.dirty = true;
    });
    return () => {
      alive = false;
    };
  }, [morphKey, v]);

  // The clock: anim_advance adds speed * gFrameDelta per frame (30 frames per second) and wraps at numFrames.
  useEffect(() => {
    let raf = 0;
    const s = st.current;
    s.last = 0;
    s.dirty = true;
    const tick = (t: number) => {
      const dt = s.last ? Math.min(0.1, (t - s.last) / 1000) : 0;
      s.last = t;
      if (s.playing && clip) {
        s.frame += dt * ANIM_FPS * s.speed;
        if (s.frame >= n) s.frame %= n;
        s.dirty = true;
      }
      const vw = props.viewer();
      // After a switch, the clip of the anim before stays loaded until the new one arrives: wait for it.
      const ready = !anim || clip?.clip === anim.clip;
      if (s.dirty && vw && ready) {
        s.dirty = false;
        if (clip && anim) {
          const r = buildBoneMatrices({ h: clip.header, frames: clip.frames, numFrames: n, frame: s.frame }, bones, { sine: clip.sine ?? undefined });
          // src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_computeBones (D_80088554 / 32768: the actor moves)
          const dz = s.rootMotion && r.rootMotion && clip.header.rootMotionEnd ? r.rootMotion.value / 32768 : 0;
          vw.setPose(r.matrices, morph.current, [0, 0, dz]);
        } else vw.setPose(null, morph.current);
        const shown = Math.round(s.frame * 100) / 100;
        setFrame(shown);
        // The link: the anim and, unless at 0, the frame (at most every 0.5 s while playing).
        if (anim && (!s.playing || t - s.wrote > 500)) {
          s.wrote = t;
          writeParams(props.assetId, { clip: anim.key, t: shown > 0 ? String(shown) : '' });
        }
      }
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => cancelAnimationFrame(raf);
  }, [clip, anim, bones]);

  useEffect(() => {
    if (!anim) writeParams(props.assetId, { clip: '', t: '' });
  }, [anim]);

  const toggle = () => {
    if (!anim) return;
    st.current.playing = !st.current.playing;
    st.current.last = 0;
    st.current.dirty = true;
    setPlaying(st.current.playing);
  };
  usePlayPause(anim ? toggle : undefined);
  const seek = (f: number) => {
    st.current.frame = Math.max(0, Math.min(n - 0.001, f));
    st.current.dirty = true;
    if (st.current.playing) toggle();
  };

  // The frame lane: ticks, the timed events and the playhead.
  const lane = useRef<HTMLCanvasElement>(null);
  const [w, setW] = useState(600);
  useEffect(() => {
    const el = lane.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setW(el.clientWidth || 600));
    ro.observe(el);
    return () => ro.disconnect();
  }, [anim]);
  useEffect(() => {
    const el = lane.current;
    if (!el || !anim) return;
    const h = 40;
    const dpr = window.devicePixelRatio || 1;
    el.width = Math.round(w * dpr);
    el.height = Math.round(h * dpr);
    const g = el.getContext('2d')!;
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    const css = getComputedStyle(el);
    const col = (k: string) => css.getPropertyValue(k).trim() || '#888';
    g.clearRect(0, 0, w, h);
    const { t0, t1 } = tl.win;
    const every = [1, 2, 5, 10, 20, 50, 100, 200, 500].find((e) => (t1 - t0) / e <= w / 40) ?? 1000;
    g.font = '10.5px system-ui, sans-serif';
    g.fillStyle = col('--muted');
    g.strokeStyle = col('--line');
    g.beginPath();
    for (let f = Math.ceil(t0 / every) * every; f <= t1; f += every) {
      const x = Math.round(tl.x(f, w)) + 0.5;
      g.moveTo(x, 22);
      g.lineTo(x, h);
      g.fillText(String(f), x + 2, 33);
    }
    g.stroke();
    g.fillStyle = col('--accent-soft');
    g.fillRect(tl.x(0, w), 2, tl.x(n, w) - tl.x(0, w), 16);
    g.fillStyle = col('--text');
    for (const e of anim.events) {
      const x = tl.x(e.time, w);
      g.beginPath();
      g.moveTo(x, 4);
      g.lineTo(x + 4, 10);
      g.lineTo(x, 16);
      g.lineTo(x - 4, 10);
      g.fill();
    }
    const x = Math.round(tl.x(frame, w)) + 0.5;
    g.strokeStyle = col('--accent');
    g.lineWidth = 2;
    g.beginPath();
    g.moveTo(x, 0);
    g.lineTo(x, h);
    g.stroke();
  }, [anim, w, frame, tl.win.t0, tl.win.t1]);

  const hasRoot = !!anim && (anim.flags & 0x40) !== 0 && !!clip?.header.rootMotionEnd;
  if (!anim && !v.morph) return null;
  return (
    <div class="mv-transport">
      {anim && (
        <>
          <div class="mv-row">
            <button class="btn small" {...keyProps('play', playing ? 'Pause' : 'Play')} onClick={toggle} disabled={!clip}>
              {playing ? 'Pause' : 'Play'}
            </button>
            <strong>{anim.name}</strong>
            <span class="fine">
              clip {anim.clip}
              {anim.flags & 0xf0 ? ` · ${flagNames(anim.flags & 0xf0)}` : ''}
              {anim.stateProc ? ` · then ${anim.stateProc}` : ''}
            </span>
            <span class="spacer" />
            <span class="fine mv-frame">
              frame {frame.toFixed(2)} / {n} · {(frame / ANIM_FPS).toFixed(2)} s
            </span>
          </div>
          <canvas
            ref={lane}
            class="mv-lane"
            tabIndex={0}
            aria-label={`Frames of ${anim.name}. Click to go to a frame, wheel to zoom, drag to scroll.`}
            {...tl.bind}
            style={{ ...tl.bind.style }}
            onClick={(e) => {
              if (tl.wasDrag()) return;
              const r = (e.currentTarget as HTMLCanvasElement).getBoundingClientRect();
              seek(tl.t(e.clientX - r.left, r.width));
            }}
          >
            {anim.events.map((e) => `${e.time}: ${e.proc}`).join(', ')}
          </canvas>
        </>
      )}
      <div class="mv-row">
        {anim && (
          <>
            <input
              class="mv-scrub"
              type="range"
              min={0}
              max={n}
              step={0.01}
              value={frame}
              aria-label="Frame"
              onInput={(e) => seek(Number((e.target as HTMLInputElement).value))}
            />
            <TimelineTools tl={tl} format={(t) => `frame ${Math.round(t)}`} label="Frame lane controls" />
            <label class="fine">
              Speed{' '}
              <select
                value={speed}
                onChange={(e) => {
                  const x = Number((e.target as HTMLSelectElement).value);
                  st.current.speed = x;
                  setSpeed(x);
                }}
              >
                {SPEEDS.map((x) => (
                  <option key={x} value={x}>
                    {x}×
                  </option>
                ))}
              </select>
            </label>
            {hasRoot && (
              <label class="fine" title="Move the model by the clip's root motion, as the game moves the actor">
                <input
                  type="checkbox"
                  checked={rootMotion}
                  onChange={(e) => {
                    st.current.rootMotion = (e.target as HTMLInputElement).checked;
                    st.current.dirty = true;
                    setRootMotion(st.current.rootMotion);
                  }}
                />{' '}
                Root motion
              </label>
            )}
          </>
        )}
        {v.morph && (
          <label class="fine" title="Vertex morph keyframe (bank 13), as anim_morphVertices writes it at blend 1">
            Morph{' '}
            <select value={morphKey} onChange={(e) => setMorphKey(Number((e.target as HTMLSelectElement).value))}>
              <option value={-1}>model vertices</option>
              {Array.from({ length: v.morph.keyframes }, (_, k) => (
                <option key={k} value={k}>
                  keyframe {k}
                </option>
              ))}
            </select>
          </label>
        )}
        {error && <span class="fine warn">{error}</span>}
      </div>
    </div>
  );
}
