// 3D skeleton playback of one clip: bones as lines between joints, play/pause/scrub/speed. The pose is the port of
// the game's evaluator (eval.ts), so what plays here is what the game computes. The textured model of the skeleton
// source (render/skinned.ts) is drawn on the same matrices.

import { useEffect, useRef, useState } from 'preact/hooks';
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import type { Client } from '../../ui/client.ts';
import { effectiveTheme } from '../../ui/theme.ts';
import { buildBoneMatrices, type Bone } from './eval.ts';
import { ANIM_FPS } from './export.ts';
import { ANIM_FLAG_ROOT_MOTION } from './header.ts';
import type { AnimClipValue } from './index.ts';
import { installN64Clip } from '../../render/n64clip.ts';
import { loadSkinnedModel, type SkinnedModelHandle } from '../../render/skinned.ts';

export const S = {
  player: { display: 'flex', flexDirection: 'column', gap: '8px', minHeight: '0' },
  canvas: { height: '420px', border: '1px solid var(--line)', borderRadius: '6px', overflow: 'hidden', background: 'var(--panel)' },
  controls: { display: 'flex', alignItems: 'center', gap: '10px', flexWrap: 'wrap' },
  scrub: { flex: '1', minWidth: '160px', accentColor: 'var(--accent)' },
  readout: { fontVariantNumeric: 'tabular-nums', minWidth: '90px' },
} as const;

const css = (name: string) => getComputedStyle(document.documentElement).getPropertyValue(name).trim() || '#888';

interface Props {
  clip: AnimClipValue;
  bones: Bone[];
  client: Client;
  /** Skeleton source asset: the model drawn on the bones. */
  source?: string;
}

export function SkeletonPlayer({ clip, bones, client, source }: Props) {
  const host = useRef<HTMLDivElement>(null);
  const state = useRef({ frame: 0, playing: true, speed: 1, rootMotion: false, last: 0 });
  const [frame, setFrame] = useState(0);
  const [playing, setPlaying] = useState(true);
  const [speed, setSpeed] = useState(1);
  const [rootMotion, setRootMotion] = useState(false);
  const n = Math.max(1, clip.numFrames);
  const hasRootMotion = (clip.header.flags & ANIM_FLAG_ROOT_MOTION) !== 0;

  useEffect(() => {
    state.current.frame = 0;
    setFrame(0);
  }, [clip]);

  useEffect(() => {
    const el = host.current!;
    const renderer = new THREE.WebGLRenderer({ antialias: true, alpha: false });
    renderer.setPixelRatio(window.devicePixelRatio);
    el.appendChild(renderer.domElement);
    renderer.domElement.setAttribute('role', 'img');
    renderer.domElement.setAttribute('aria-label', 'Skeleton animation in 3D. Drag to rotate, wheel to zoom.');
    const scene = new THREE.Scene();
    const n64clip = installN64Clip(scene);
    const camera = new THREE.PerspectiveCamera(40, 1, 1, 20000);
    const controls = new OrbitControls(camera, renderer.domElement);
    controls.enableDamping = true;

    const lineGeo = new THREE.BufferGeometry();
    const linePos = new Float32Array(bones.length * 6);
    lineGeo.setAttribute('position', new THREE.BufferAttribute(linePos, 3));
    const lineMat = new THREE.LineBasicMaterial();
    const lines = new THREE.LineSegments(lineGeo, lineMat);
    const ptGeo = new THREE.BufferGeometry();
    const ptPos = new Float32Array(bones.length * 3);
    ptGeo.setAttribute('position', new THREE.BufferAttribute(ptPos, 3));
    const ptMat = new THREE.PointsMaterial({ size: 6, sizeAttenuation: false });
    const points = new THREE.Points(ptGeo, ptMat);
    scene.add(lines, points);
    let grid: THREE.GridHelper | null = null;

    const pose = (fr: number) => {
      const r = buildBoneMatrices({ h: clip.header, frames: clip.frames, numFrames: clip.numFrames, frame: fr }, bones, { sine: clip.sine ?? undefined });
      if (state.current.rootMotion && r.rootMotion) {
        const dz = r.rootMotion.value / 32768; // actor_computeBones: gAnimRootMotion / 32768
        for (const b of bones) r.matrices[b.matrix * 16 + 14] += dz;
      }
      return r.matrices;
    };

    // Frame the camera on the joints of a few frames.
    const box = new THREE.Box3();
    for (const fr of [0, n * 0.25, n * 0.5, n * 0.75]) {
      const m = pose(fr);
      for (const b of bones) box.expandByPoint(new THREE.Vector3(m[b.matrix * 16 + 12], m[b.matrix * 16 + 13], m[b.matrix * 16 + 14]));
    }
    const size = box.getSize(new THREE.Vector3());
    const center = box.getCenter(new THREE.Vector3());
    const radius = Math.max(size.length() / 2, 10);
    controls.target.copy(center);
    camera.position.set(center.x + radius * 1.6, center.y + radius * 0.9, center.z + radius * 2.2);
    camera.near = radius / 100;
    camera.far = radius * 100;
    camera.updateProjectionMatrix();

    const applyTheme = () => {
      const dark = effectiveTheme() === 'dark';
      scene.background = new THREE.Color(css('--panel'));
      lineMat.color.set(css('--text'));
      ptMat.color.set(css('--accent'));
      if (grid) scene.remove(grid);
      const span = Math.pow(10, Math.ceil(Math.log10(radius * 4)));
      grid = new THREE.GridHelper(span, 20, new THREE.Color(css('--muted')), new THREE.Color(css('--line')));
      grid.position.y = box.min.y;
      (grid.material as THREE.Material).opacity = dark ? 0.6 : 0.8;
      (grid.material as THREE.Material).transparent = true;
      scene.add(grid);
    };
    applyTheme();
    const mo = new MutationObserver(applyTheme);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    const mq = matchMedia('(prefers-color-scheme: dark)');
    mq.addEventListener('change', applyTheme);

    let skinned: SkinnedModelHandle | null = null;
    let alive = true;
    if (source) {
      loadSkinnedModel(client, source).then((h) => {
        if (!alive || !h) return h?.dispose();
        skinned = h;
        scene.add(h.object);
      });
    }

    const resize = () => {
      const w = el.clientWidth;
      const h = el.clientHeight;
      renderer.setSize(w, h, false);
      renderer.domElement.style.width = `${w}px`;
      renderer.domElement.style.height = `${h}px`;
      camera.aspect = w / Math.max(1, h);
      camera.updateProjectionMatrix();
    };
    const ro = new ResizeObserver(resize);
    ro.observe(el);
    resize();

    let raf = 0;
    let shown = -1;
    const tick = (t: number) => {
      const s = state.current;
      const dt = s.last ? Math.min(0.1, (t - s.last) / 1000) : 0;
      s.last = t;
      if (s.playing) {
        s.frame += dt * ANIM_FPS * s.speed;
        if (s.frame >= n) s.frame = s.frame % n; // anim_advance: frame = start + (time - numFrames), start 0
      }
      const m = pose(s.frame);
      bones.forEach((b, i) => {
        const o = b.matrix * 16;
        ptPos.set([m[o + 12], m[o + 13], m[o + 14]], i * 3);
        const parent = i === 0 ? -1 : b.parent;
        const po = parent >= 0 && parent * 16 + 16 <= m.length ? parent * 16 : o;
        linePos.set([m[po + 12], m[po + 13], m[po + 14], m[o + 12], m[o + 13], m[o + 14]], i * 6);
      });
      lineGeo.attributes.position.needsUpdate = true;
      ptGeo.attributes.position.needsUpdate = true;
      lineGeo.computeBoundingSphere();
      ptGeo.computeBoundingSphere();
      skinned?.setPose(m);
      controls.update();
      renderer.render(scene, camera);
      const rounded = Math.round(s.frame * 100) / 100;
      if (rounded !== shown) {
        shown = rounded;
        setFrame(rounded);
      }
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => {
      alive = false;
      cancelAnimationFrame(raf);
      ro.disconnect();
      mo.disconnect();
      mq.removeEventListener('change', applyTheme);
      n64clip.dispose();
      skinned?.dispose();
      controls.dispose();
      lineGeo.dispose();
      ptGeo.dispose();
      lineMat.dispose();
      ptMat.dispose();
      renderer.dispose();
      // Give the WebGL context back now, not at the next GC: stepping through clips would otherwise pile up
      // contexts until the browser drops the oldest ones (Chrome and Safari keep 16).
      renderer.forceContextLoss();
      renderer.domElement.remove();
    };
  }, [clip, bones, source]);

  const toggle = () => {
    state.current.playing = !state.current.playing;
    state.current.last = 0;
    setPlaying(state.current.playing);
  };
  return (
    <div style={S.player}>
      <div style={S.canvas} ref={host} />
      <div style={S.controls}>
        <button class="btn" onClick={toggle} aria-label={playing ? 'Pause' : 'Play'}>
          {playing ? 'Pause' : 'Play'}
        </button>
        <input
          style={S.scrub}
          type="range"
          min={0}
          max={n}
          step={0.01}
          value={frame}
          aria-label="Frame"
          onInput={(e) => {
            state.current.frame = Math.min(n - 0.001, Number((e.target as HTMLInputElement).value));
            if (state.current.playing) toggle();
          }}
        />
        <span class="fine" style={S.readout}>
          {frame.toFixed(2)} / {n}
        </span>
        <label class="fine">
          Speed{' '}
          <select
            value={speed}
            onChange={(e) => {
              const v = Number((e.target as HTMLSelectElement).value);
              state.current.speed = v;
              setSpeed(v);
            }}
          >
            {[0.1, 0.25, 0.5, 1, 2].map((x) => (
              <option value={x}>{x}×</option>
            ))}
          </select>
        </label>
        {hasRootMotion && (
          <label class="fine">
            <input
              type="checkbox"
              checked={rootMotion}
              onChange={(e) => {
                state.current.rootMotion = (e.target as HTMLInputElement).checked;
                setRootMotion(state.current.rootMotion);
              }}
            />{' '}
            Root motion
          </label>
        )}
      </div>
    </div>
  );
}
