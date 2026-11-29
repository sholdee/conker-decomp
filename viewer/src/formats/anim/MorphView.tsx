// View of a vertex morph keyframe (bank 13): the part's vertices over the model's other vertices, blended from one
// keyframe to another as anim_morphVertices does (from + (to - from) * blend).

import { useEffect, useRef, useState } from 'preact/hooks';
import * as THREE from 'three';
import { OrbitControls } from 'three/addons/controls/OrbitControls.js';
import type { ViewProps } from '../../ui/views.ts';
import type { MorphValue } from './index.ts';
import { S } from './SkeletonPlayer.tsx';

const css = (name: string) => getComputedStyle(document.documentElement).getPropertyValue(name).trim() || '#888';

export default function MorphView({ decoded }: ViewProps<MorphValue>) {
  const v = decoded.value;
  const host = useRef<HTMLDivElement>(null);
  const [from, setFrom] = useState(v.keyframe);
  const [to, setTo] = useState(v.keyframe);
  const [blend, setBlend] = useState(1);
  const live = useRef({ from, to, blend });
  live.current = { from, to, blend };

  useEffect(() => {
    const el = host.current!;
    const renderer = new THREE.WebGLRenderer({ antialias: true });
    renderer.setPixelRatio(window.devicePixelRatio);
    el.appendChild(renderer.domElement);
    renderer.domElement.setAttribute('role', 'img');
    renderer.domElement.setAttribute('aria-label', 'Vertex morph keyframes in 3D. Drag to rotate, wheel to zoom.');
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera(40, 1, 1, 50000);
    const controls = new OrbitControls(camera, renderer.domElement);
    controls.enableDamping = true;
    const kf = v.keyframes[v.keyframe]!;
    const nPart = kf.length / 3;
    // The model's own (rest) positions of the same vertices, for comparison. The model's other parts are skinned
    // in their own bone spaces, so they are not drawn here.
    const baseGeo = new THREE.BufferGeometry();
    const basePts = new Float32Array(v.base ? nPart * 3 : 0);
    if (v.base) for (let i = 0; i < nPart * 3; i++) basePts[i] = v.base.positions[v.base.start * 3 + i] ?? 0;
    baseGeo.setAttribute('position', new THREE.BufferAttribute(basePts, 3));
    const baseMat = new THREE.PointsMaterial({ size: 3, sizeAttenuation: false });
    const partGeo = new THREE.BufferGeometry();
    const partPts = new Float32Array(nPart * 3);
    partGeo.setAttribute('position', new THREE.BufferAttribute(partPts, 3));
    const partMat = new THREE.PointsMaterial({ size: 5, sizeAttenuation: false });
    scene.add(new THREE.Points(baseGeo, baseMat), new THREE.Points(partGeo, partMat));

    const box = new THREE.Box3();
    for (let i = 0; i < kf.length; i += 3) box.expandByPoint(new THREE.Vector3(kf[i], kf[i + 1], kf[i + 2]));
    const c = box.getCenter(new THREE.Vector3());
    const r = Math.max(box.getSize(new THREE.Vector3()).length() / 2, 10);
    controls.target.copy(c);
    camera.position.set(c.x + r * 0.4, c.y + r * 0.3, c.z + r * 2.2);
    camera.near = r / 100;
    camera.far = r * 100;
    camera.updateProjectionMatrix();

    const theme = () => {
      scene.background = new THREE.Color(css('--panel'));
      baseMat.color.set(css('--muted'));
      partMat.color.set(css('--accent'));
    };
    theme();
    const mo = new MutationObserver(theme);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    const mq = matchMedia('(prefers-color-scheme: dark)');
    mq.addEventListener('change', theme);
    const resize = () => {
      renderer.setSize(el.clientWidth, el.clientHeight, false);
      renderer.domElement.style.width = `${el.clientWidth}px`;
      renderer.domElement.style.height = `${el.clientHeight}px`;
      camera.aspect = el.clientWidth / Math.max(1, el.clientHeight);
      camera.updateProjectionMatrix();
    };
    const ro = new ResizeObserver(resize);
    ro.observe(el);
    resize();
    let raf = 0;
    const tick = () => {
      const { from: a, to: b, blend: t } = live.current;
      const A = v.keyframes[a] ?? kf;
      const B = v.keyframes[b] ?? kf;
      // src: vertexmorph.c:anim_morphVertices (vtx.ob = from + ((f32)to - from) * blend, stored as s16)
      for (let i = 0; i < partPts.length; i++) partPts[i] = Math.trunc(A[i] + (B[i] - A[i]) * t);
      partGeo.attributes.position.needsUpdate = true;
      partGeo.computeBoundingSphere();
      controls.update();
      renderer.render(scene, camera);
      raf = requestAnimationFrame(tick);
    };
    raf = requestAnimationFrame(tick);
    return () => {
      cancelAnimationFrame(raf);
      ro.disconnect();
      mo.disconnect();
      mq.removeEventListener('change', theme);
      controls.dispose();
      baseGeo.dispose();
      partGeo.dispose();
      baseMat.dispose();
      partMat.dispose();
      renderer.dispose();
      // Give the WebGL context back now, not at the next GC: stepping through clips would otherwise pile up
      // contexts until the browser drops the oldest ones (Chrome and Safari keep 16).
      renderer.forceContextLoss();
      renderer.domElement.remove();
    };
  }, [v]);

  const kfButtons = (cur: number, set: (k: number) => void, label: string) => (
    <div style={{ display: 'flex', alignItems: 'center', gap: '6px', flexWrap: 'wrap' }}>
      <span class="fine" style={{ minWidth: '40px' }}>
        {label}
      </span>
      <div class="seg">
        {v.keyframes.map((k, i) => (
          <button aria-pressed={i === cur} disabled={!k} onClick={() => set(i)}>
            {i}
          </button>
        ))}
      </div>
    </div>
  );
  return (
    <div style={{ display: 'flex', flexDirection: 'column', gap: '12px', padding: '16px' }}>
      <dl class="kv">
        <dt>Model</dt>
        <dd>{v.modelName}</dd>
        <dt>Morph</dt>
        <dd>
          group {v.group}, part {v.part}, keyframe {v.keyframe} of {v.frameCount}; {(v.keyframes[v.keyframe]?.length ?? 0) / 3} vertices
          {v.base ? ` (model vertices ${v.base.start} to ${v.base.start + (v.keyframes[v.keyframe]?.length ?? 0) / 3 - 1})` : ''}
        </dd>
        <dt>Points</dt>
        <dd>
          <span style={{ color: 'var(--accent)' }}>●</span> the blended keyframes · <span style={{ color: 'var(--muted)' }}>●</span> the model's rest positions of the same vertices
        </dd>
      </dl>
      <div style={S.canvas} ref={host} />
      {kfButtons(from, setFrom, 'From')}
      {kfButtons(to, setTo, 'To')}
      <div style={S.controls}>
        <span class="fine">Blend</span>
        <input style={S.scrub} type="range" min={0} max={1} step={0.01} value={blend} aria-label="Blend" onInput={(e) => setBlend(Number((e.target as HTMLInputElement).value))} />
        <span class="fine" style={S.readout}>
          {blend.toFixed(2)}
        </span>
      </div>
    </div>
  );
}
