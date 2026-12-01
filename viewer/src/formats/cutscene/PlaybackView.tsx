// Cutscene playback: a 3D stage driven by the timeline. One clock in game ticks (playback.ts) drives the
// camera, the actors and their animations, the world objects, the subtitles (drawn with the ROM font), the
// letterbox, the voice clips and the music and sounds of the game synth. Transport: play/pause (Space),
// scrub, frame step (, and .), speed, loop (L), and the cutscene / free camera (C).

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import { saveBlob } from '../../ui/download.ts';
import { currentParams, decodeFlag, encodeFlag, writeParams } from '../../ui/hashstate.ts';
import { keyProps, useKeyScope, usePlayPause } from '../../ui/keys.ts';
import { restoreCamera, Viewport3DControls } from '../../ui/Viewport3D.tsx';
import type { ViewProps } from '../../ui/views.ts';
import { languageName, textCodes } from '../text/codes.ts';
import { TextCanvas, useFont, useThemeName } from '../font/TextCanvas.tsx';
import type { Rgb } from '../font/render.ts';
import { CutsceneAudio, type AudioOptions } from './audio.ts';
import type { CutsceneValue } from './index.ts';
import { clockOf, frameCount, frameOf, letterboxBars, sampleFrame, secondsAt, shotAt, subtitlesAt, tickAt, tickOfFrame, type StageFrame } from './playback.ts';
import { CutsceneStage3D, type CameraMode, type StageLoadProgress } from './stage3d.ts';
import { PORTED_SPAWNS } from './particles.ts';
import { activePartSets } from './stage.ts';

const SPEEDS = [0.25, 0.5, 1, 2];
/** The subtitle colours of cutscene_handleEvent1 (src: seqevents.c: colors[3][3]). Game colours, drawn over the game image. */
const SUB_INK: Rgb[] = [
  [0xff, 0xff, 0xff],
  [0xff, 0xff, 0xa0],
  [0x3c, 0x3c, 0x3c],
];

const clampPc = (x: number) => Math.max(0, Math.min(100, x));
/** gViews[0].width: the game's screen is 320 pixels wide (the text is drawn in those pixels). */
const SCREEN_W = 320;

export default function PlaybackView({ decoded, client, asset }: ViewProps<CutsceneValue>) {
  const v = decoded.value;
  const clock = useMemo(() => clockOf(v), [decoded]);
  const host = useRef<HTMLDivElement>(null);
  const stage = useRef<CutsceneStage3D | null>(null);
  const audio = useRef<CutsceneAudio | null>(null);
  const [rig, setRig] = useState<CutsceneStage3D['rig'] | null>(null);
  const [progress, setProgress] = useState<StageLoadProgress | null>({ done: 0, total: 1, what: '' });
  const [problems, setProblems] = useState<string[]>([]);
  const [backdropNote, setBackdropNote] = useState<string | null>(null);
  const p0 = currentParams();
  const [tick, setTick] = useState(() => {
    const t = Number(p0.tk);
    return Number.isFinite(t) && p0.tk ? Math.max(clock.start, Math.min(clock.end, t)) : clock.start;
  });
  const [playing, setPlaying] = useState(false);
  const [speed, setSpeed] = useState(() => (SPEEDS.includes(Number(p0.spd)) ? Number(p0.spd) : 1));
  const [loop, setLoop] = useState(() => decodeFlag(p0.loop, false));
  const [mode, setMode] = useState<CameraMode>(() => (p0.cs === 'free' ? 'free' : 'cutscene'));
  const languages = useMemo(() => [...new Set(v.timeline.subtitles.map((c) => c.language))].sort(), [decoded]);
  const [lang, setLang] = useState(() => (p0.lang && languages.includes(Number(p0.lang)) ? Number(p0.lang) : (languages[0] ?? 0)));
  const [sound, setSound] = useState<AudioOptions>(() => ({ voice: true, music: true, sounds: true }));
  const theme = useThemeName();
  const { font } = useFont(client);
  const codes = useMemo(() => textCodes(v.version as Parameters<typeof textCodes>[0]), [v.version]);
  // The ROM font at the game's scale: one screen pixel = stage width / 320.
  const [textZoom, setTextZoom] = useState(2);
  useEffect(() => {
    const el = host.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setTextZoom(Math.max(1, el.clientWidth / SCREEN_W)));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  const run = useRef({ playing: false, base: 0, baseTick: tick, tick, speed, loop, sound });
  run.current.speed = speed;
  run.current.loop = loop;
  run.current.sound = sound;

  const frame: StageFrame = useMemo(() => sampleFrame(v, tick), [decoded, tick]);

  // ---- the stage ----
  useEffect(() => {
    const el = host.current;
    if (!el) return;
    let live = true;
    const s = new CutsceneStage3D(el, v);
    stage.current = s;
    setRig(s.rig);
    if (mode === 'free') s.setMode('free');
    const offMode = s.onMode((m) => setMode(m));
    const a = new CutsceneAudio(client, v);
    audio.current = a;
    setProgress({ done: 0, total: 1, what: '' });
    s.load(client, (p) => live && setProgress(p))
      .then(() => {
        if (!live) return;
        if (mode === 'free') restoreCamera(s.rig);
        s.setFrame(sampleFrame(v, run.current.tick), frameOf(clock, run.current.tick));
        setProblems([...s.problems]);
        setBackdropNote(s.backdrop?.note ?? null);
        setProgress(null);
      })
      .catch((e) => live && setProblems([(e as Error).message]));
    a.loadVoice().then(() => live && setProblems((p) => [...p, ...a.problems]));
    return () => {
      live = false;
      offMode();
      a.dispose();
      s.dispose();
      stage.current = null;
      audio.current = null;
      setRig(null);
    };
  }, [decoded]);

  useEffect(() => stage.current?.applyTheme(), [theme]);
  useEffect(() => {
    if (!progress) stage.current?.setFrame(frame, frameOf(clock, tick));
  }, [frame, progress]);
  useEffect(() => stage.current?.setMode(mode), [mode]);
  useEffect(() => {
    writeParams(asset.id, {
      tk: tick === clock.start ? '' : String(tick),
      spd: speed === 1 ? '' : String(speed),
      loop: encodeFlag(loop, false),
      cs: mode === 'free' ? 'free' : '',
      lang: lang === (languages[0] ?? 0) ? '' : String(lang),
    });
  }, [tick, speed, loop, mode, lang]);

  // ---- the clock ----
  const seek = (t: number) => {
    const r = run.current;
    t = Math.max(clock.start, Math.min(clock.end, t));
    r.tick = t;
    r.baseTick = t;
    r.base = performance.now();
    setTick(t);
    if (r.playing) audio.current?.start(t, clock, r.speed, r.sound);
  };
  const play = (on: boolean) => {
    const r = run.current;
    if (on === r.playing) return;
    if (on && r.tick >= clock.end) r.tick = clock.start;
    r.playing = on;
    r.baseTick = r.tick;
    r.base = performance.now();
    setPlaying(on);
    if (on) audio.current?.start(r.tick, clock, r.speed, r.sound);
    else audio.current?.stop();
  };
  const toggle = () => play(!run.current.playing);
  useEffect(() => {
    // Restart the audio at the new speed / switches from where the clock is.
    const r = run.current;
    if (!r.playing) return;
    r.baseTick = r.tick;
    r.base = performance.now();
    audio.current?.start(r.tick, clock, speed, sound);
  }, [speed, sound]);
  useEffect(() => {
    if (!playing) return;
    let raf = 0;
    const step = () => {
      const r = run.current;
      const elapsed = ((performance.now() - r.base) / 1000) * r.speed;
      let t = tickAt(clock, secondsAt(clock, r.baseTick) + elapsed);
      if (t >= clock.end && r.tick >= clock.end) {
        if (r.loop) {
          r.tick = clock.start;
          r.baseTick = clock.start;
          r.base = performance.now();
          audio.current?.start(clock.start, clock, r.speed, r.sound);
          t = clock.start;
        } else {
          play(false);
          return;
        }
      }
      if (t !== r.tick) {
        audio.current?.cross(r.tick, t, r.speed, r.sound);
        r.tick = t;
        setTick(t);
      }
      raf = requestAnimationFrame(step);
    };
    raf = requestAnimationFrame(step);
    return () => cancelAnimationFrame(raf);
  }, [playing]);
  useEffect(() => () => audio.current?.stop(), []);

  const frames = frameCount(clock);
  const fi = frameOf(clock, tick);
  const stepFrame = (d: number) => {
    play(false);
    seek(tickOfFrame(clock, fi + d));
  };
  usePlayPause(toggle);
  useKeyScope({
    frameBack: () => (stepFrame(-1), true),
    frameNext: () => (stepFrame(1), true),
    loop: () => (setLoop((l) => !l), true),
    cutsceneCamera: () => (setMode((m) => (m === 'cutscene' ? 'free' : 'cutscene')), true),
  });

  const subs = subtitlesAt(v, tick, lang);
  const [lbTop, lbBottom] = letterboxBars(frame.letterbox);
  const at = frame.camera ? { shot: frame.camera, source: 'frame' as const, tick } : shotAt(v, tick, clock);
  const shot = at.shot;
  const st = v.stage;
  const loaded = !progress;
  const tps = clock.ticksPerSecond;

  return (
    <div class="csp">
      <div class="csp-main">
        <div class={`csp-stage ${mode === 'cutscene' ? 'game' : 'free'}`}>
          <div class="csp-canvas" ref={host}>
            {mode === 'free' && <Viewport3DControls rig={rig} assetId={asset.id} shot={(k) => stage.current!.screenshot(k)} shotName={`${asset.id.replace(/\//g, '_')}_${tick}`} />}
            {mode === 'cutscene' && lbTop > 0 && <div class="csp-lb top" style={{ height: `${lbTop * 100}%` }} />}
            {mode === 'cutscene' && lbBottom > 0 && <div class="csp-lb bottom" style={{ height: `${lbBottom * 100}%` }} />}
            {font && (
              <div class="csp-subs" aria-live="polite">
                {subs.map((c, i) => {
                  // The page as the text decoder split it (timeline.ts:cutsceneText): its bytes go to the ROM font.
                  const page = v.timeline.texts[c.text]?.pages[c.page];
                  if (!page) return null;
                  // text_placeBox (TEXTBOX_SCREEN_POS): the anchor is at width * x %, height * (1 - y %), with
                  // x %, y % = the track's pitch and yaw (config.screenXPercent / screenYPercent). The body's
                  // angle and the view clamp are not ported: the box keeps inside the view, in proportion.
                  const s = frame.states[c.track];
                  const [x, y] = s && (s.pitch || s.yaw) ? [clampPc(s.pitch), clampPc(100 - s.yaw)] : [50, 88];
                  return (
                    <div class="csp-sub" key={`${c.track}-${c.start}-${i}`} title={c.content} style={{ left: `${x}%`, top: `${y}%`, transform: `translate(-${x}%, -${y}%)` }}>
                      <TextCanvas font={font} bytes={page.bytes} codes={codes} ink={SUB_INK[c.color] ?? SUB_INK[0]} center zoom={textZoom} />
                    </div>
                  );
                })}
              </div>
            )}
            {progress && (
              <div class="csp-loading" role="status">
                Loading the stage… {progress.done} / {progress.total}
                {progress.what ? <span class="fine"> {progress.what}</span> : null}
              </div>
            )}
          </div>
        </div>
        <div class="csp-transport" role="toolbar" aria-label="Playback">
          <button class="btn" onClick={toggle} {...keyProps('play', playing ? 'Pause' : 'Play')} disabled={!loaded}>
            {playing ? 'Pause' : 'Play'}
          </button>
          <button class="btn" onClick={() => stepFrame(-1)} {...keyProps('frameBack', 'One game frame back')}>
            ◀|
          </button>
          <button class="btn" onClick={() => stepFrame(1)} {...keyProps('frameNext', 'One game frame forward')}>
            |▶
          </button>
          <input
            class="csp-scrub"
            type="range"
            min={0}
            max={Math.max(0, frames - 1)}
            value={fi}
            aria-label="Game frame"
            onInput={(e) => seek(tickOfFrame(clock, Number((e.currentTarget as HTMLInputElement).value)))}
          />
          <span class="mono csp-time" title={`tick ${tick}; ${clock.ticksPerFrame} ticks per game frame, ${tps} ticks a second`}>
            {secondsAt(clock, tick).toFixed(2)} / {secondsAt(clock, clock.end).toFixed(2)} s · frame {fi} · tick {tick}
          </span>
          <label class="fine">
            Speed{' '}
            <select value={speed} onChange={(e) => setSpeed(Number((e.currentTarget as HTMLSelectElement).value))}>
              {SPEEDS.map((x) => (
                <option key={x} value={x}>
                  {x}×
                </option>
              ))}
            </select>
          </label>
          <button class="btn" aria-pressed={loop} onClick={() => setLoop(!loop)} {...keyProps('loop', 'Loop')}>
            Loop
          </button>
          <div class="seg" role="group" aria-label="Camera">
            <button aria-pressed={mode === 'cutscene'} onClick={() => setMode('cutscene')} {...keyProps('cutsceneCamera', 'Cutscene camera')}>
              Cutscene cam
            </button>
            <button aria-pressed={mode === 'free'} onClick={() => setMode('free')} {...keyProps('cutsceneCamera', 'Free camera')}>
              Free cam
            </button>
          </div>
          {mode === 'cutscene' && (
            <button class="btn" disabled={!loaded} onClick={async () => saveBlob(`${asset.id.replace(/\//g, '_')}_${tick}.png`, await stage.current!.screenshot(2), 'image/png')} title="Save the stage as a PNG (rendered again at 2x)" aria-label="Save PNG">
              PNG
            </button>
          )}
        </div>
        <div class="csp-transport fine" role="group" aria-label="Sound and subtitles">
          {(['voice', 'music', 'sounds'] as const).map((k) => (
            <label key={k}>
              <input type="checkbox" checked={sound[k]} onChange={(e) => setSound({ ...sound, [k]: (e.currentTarget as HTMLInputElement).checked })} /> {k}
            </label>
          ))}
          <span>music and sounds: game synth, 1× only</span>
          {languages.length > 0 && (
            <label>
              Subtitles{' '}
              <select value={lang} onChange={(e) => setLang(Number((e.currentTarget as HTMLSelectElement).value))}>
                {languages.map((l) => (
                  <option key={l} value={l}>
                    {languageName(l)} (language {l})
                  </option>
                ))}
              </select>
            </label>
          )}
        </div>
      </div>
      <aside class="csp-side">
        <h3>Stage</h3>
        <dl class="kv">
          <dt>level</dt>
          <dd>
            {st.level}
            {st.levelName ? ` · ${st.levelName}` : ''}
          </dd>
          <dt>backdrop</dt>
          <dd>
            {st.backdrop ?? 'none'}
            {backdropNote && <div class="fine">{backdropNote}</div>}
            {(frame.world.hideWorld || frame.world.showUnboundActors || !frame.world.showUnboundObjects) && (
              <div class="fine">
                {[frame.world.hideWorld && 'level meshes hidden (0x6D)', frame.world.showUnboundActors && 'unbound characters shown (8)', !frame.world.showUnboundObjects && 'unbound objects hidden (9)'].filter(Boolean).join('; ')}
              </div>
            )}
          </dd>
          <dt>camera</dt>
          <dd>
            track {frame.cameraTrack}
            {shot ? ` · ${shot.mode === 0 ? 'look-at' : 'aim'} · FOV ${shot.fovX.toFixed(1)}×${shot.fovY.toFixed(1)} · roll ${shot.roll.toFixed(1)}` : ''}
            {at.source === 'held' && <div class="fine">track skipped: the shot of track {shot?.track} from tick {at.tick} holds</div>}
            {at.source === 'first' && <div class="fine">no cutscene camera yet (gameplay camera): shown from the first shot, tick {at.tick}</div>}
            {at.source === 'none' && <div class="fine">no cutscene camera (gameplay camera): shown from the free camera's fit</div>}
          </dd>
          <dt>clip planes</dt>
          <dd>
            {frame.world.near} – {frame.world.far}
            {(frame.world.near !== st.near || frame.world.far !== st.far) && <span class="fine"> (level: {st.near} – {st.far})</span>}
          </dd>
        </dl>
        <h3>Actors ({st.actors.length})</h3>
        <ul class="csp-list">
          {st.actors.map((a, i) => {
            const fa = frame.actors[i];
            const an = fa?.anim;
            return (
              <li key={a.id}>
                <b>id {a.id}</b> {a.typeName ?? (a.type !== undefined ? `type ${a.type}` : 'unresolved')}
                <span class="fine">
                  {' '}
                  tracks {a.tracks.join(', ')}
                  {an
                    ? an.seg.spawn
                      ? ` · anim 0 held at frame 0 (spawn: no animation event yet)`
                      : ` · anim ${an.seg.anim} frame ${an.frame.toFixed(1)}/${an.seg.numFrames}${an.blendTimer > 0 ? ' (blend)' : ''}`
                    : a.model
                      ? ' · no anim: bind pose'
                      : ' · no anim'}
                  {fa && fa.face.expression ? ` · expression ${fa.face.expression}` : ''}
                  {fa?.removed ? ` · removed at tick ${a.removedAt} (command 0x14)` : ''}
                  {fa?.attach ? ` · on bone ${fa.attach.bone} of id ${fa.attach.parent} (command 0x3D)` : ''}
                  {(() => {
                    // The part sets it has at this tick (collision_createPartSet: spawn record, event type 0xD, anim timed events).
                    const ps = activePartSets(a.partSets, tick, v.timeline.startTime).sets;
                    return ps.length ? ` · part sets ${ps.map((x) => `0x${x.toString(16).toUpperCase()}`).join(', ')}` : '';
                  })()}
                </span>
                {a.notes.map((n) => (
                  <div key={n} class="fine">
                    {n}
                  </div>
                ))}
              </li>
            );
          })}
        </ul>
        {st.objects.length > 0 && (
          <>
            <h3>World objects ({st.objects.length})</h3>
            <ul class="csp-list">
              {st.objects.map((o) => (
                <li key={o.track}>
                  <b>id {o.id}</b> <span class="fine">track {o.track} · {o.model ? `${o.model}${o.part !== undefined ? ` part ${o.part}` : ''}` : o.notes.join('; ')}</span>
                </li>
              ))}
            </ul>
          </>
        )}
        {st.effects.length > 0 && (
          <>
            <h3>Effects ({st.effects.length})</h3>
            <ul class="csp-list">
              {(() => {
                // The effect spawns of the scene (effects.ts) by C function; the particle playback draws the ported ones.
                const by = new Map<string, number[]>();
                for (const e of st.effects) by.set(e.spawn, [...(by.get(e.spawn) ?? []), e.time]);
                return [...by].map(([fn, times]) => (
                  <li key={fn}>
                    <b>{fn}</b>{' '}
                    <span class="fine">
                      {times.length} event{times.length === 1 ? '' : 's'}, from tick {times[0]} · {PORTED_SPAWNS.has(fn) ? 'drawn' : 'not ported'}
                    </span>
                  </li>
                ));
              })()}
            </ul>
          </>
        )}
        {(problems.length > 0 || st.notes.length > 0) && (
          <>
            <h3>Notes</h3>
            <ul class="csp-list fine">
              {[...st.notes, ...problems].map((p, i) => (
                <li key={i}>{p}</li>
              ))}
            </ul>
          </>
        )}
      </aside>
    </div>
  );
}
