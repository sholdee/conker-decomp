// The 3D viewport of the model views: a three.js renderer, the shared camera rig (render/camera.ts:
// orbit, presets, ortho, fly, pivot), a skeleton overlay and the display toggles. Draws only when
// something changes. Level scenes can reuse it by passing their own DlResult.

import * as THREE from 'three';
import type { Bone } from '../formats/model/common.ts';
import type { DlResult } from '../n64/dl.ts';
import type { DecodedImage } from '../n64/texprovider.ts';
import type { CameraState } from '../ui/hashstate.ts';
import { CameraRig } from './camera.ts';
import { buildScene, type BuiltScene, type SceneOptions } from './scene.ts';

export interface ViewerOptions extends SceneOptions {
  skeleton: boolean;
  /** Part labels to hide. */
  hiddenParts: Set<number>;
  /** Material index to highlight (others dim), or -1. */
  soloMaterial: number;
  theme: 'light' | 'dark';
  /** CSS colour of the viewport background. */
  background: string;
}

export class ModelViewer {
  built: BuiltScene;
  private opts?: ViewerOptions;
  readonly rig: CameraRig;
  private renderer: THREE.WebGLRenderer;
  private scene = new THREE.Scene();
  private skeleton?: THREE.Group;
  private observer: ResizeObserver;
  private frame = 0;
  private host: HTMLElement;
  private offChange: () => void;
  private bones: Bone[];
  private posed: { matrices: Float32Array | null; morph: Float32Array | null; offset: [number, number, number] } | null = null;

  constructor(host: HTMLElement, mesh: DlResult, images: (DecodedImage | null)[], bones: Bone[], opts: ViewerOptions) {
    this.host = host;
    this.bones = bones;
    this.renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    // The combiner works on the console's raw colour values: no colour management.
    this.renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
    const canvas = this.renderer.domElement;
    host.appendChild(canvas);
    canvas.style.display = 'block';
    canvas.tabIndex = 0;
    canvas.setAttribute('role', 'img');
    canvas.setAttribute('aria-label', '3D view. Drag to rotate, right-drag to pan, wheel to zoom. Press ? for the keys.');
    this.built = buildScene(mesh, images);
    this.scene.add(this.built.root);
    if (bones.length) {
      this.skeleton = makeSkeleton(bones);
      this.scene.add(this.skeleton);
    }
    this.rig = new CameraRig(canvas, {
      bounds: () => this.visibleBounds().getBoundingSphere(new THREE.Sphere()),
      pickables: () => this.built.groups.map((g) => g.mesh),
    });
    this.offChange = this.rig.onChange(() => this.requestRender());
    this.observer = new ResizeObserver(() => this.resize());
    this.observer.observe(host);
    this.resize();
    this.setOptions(opts);
    this.rig.reset();
  }

  get canvas(): HTMLCanvasElement {
    return this.renderer.domElement;
  }

  /** Bounds of the parts that are shown. */
  private visibleBounds(): THREE.Box3 {
    const box = new THREE.Box3();
    for (const g of this.built.groups) if (g.mesh.visible && g.mesh.geometry.boundingBox && !g.mesh.geometry.boundingBox.isEmpty()) box.union(g.mesh.geometry.boundingBox);
    if (box.isEmpty()) box.copy(this.built.bounds);
    if (box.isEmpty()) box.set(new THREE.Vector3(-1, -1, -1), new THREE.Vector3(1, 1, 1));
    return box;
  }

  /** Puts the camera where the whole visible model is in view (keeps the direction). */
  frameAll() {
    this.rig.fit();
  }

  getCamera(): CameraState {
    return this.rig.getState();
  }

  setCamera(s: CameraState) {
    this.rig.setState(s);
  }

  /**
   * Rebuilds the scene from new materials or images (another render mode table), keeping the camera.
   * The caller re-applies its run-time state afterwards.
   */
  setMesh(mesh: DlResult, images: (DecodedImage | null)[]) {
    this.scene.remove(this.built.root);
    this.built.dispose();
    this.built = buildScene(mesh, images);
    this.scene.add(this.built.root);
    if (this.opts) this.setOptions(this.opts);
    if (this.posed) this.setPose(this.posed.matrices, this.posed.morph, this.posed.offset);
    this.requestRender();
  }

  /**
   * Poses the model and the skeleton overlay on bone matrices (16 floats per matrix slot, row-major, v' = v * M, as
   * anim_buildBoneMatrices writes them; null: the bind pose), with optional vertex morph offsets and a translation of
   * the whole model (root motion).
   */
  setPose(matrices: Float32Array | null, morph: Float32Array | null = null, offset: [number, number, number] = [0, 0, 0]) {
    this.posed = { matrices, morph, offset };
    this.built.pose(this.bones, matrices, morph);
    this.built.root.position.set(...offset);
    if (this.skeleton) {
      poseSkeleton(this.skeleton, this.bones, matrices);
      this.skeleton.position.set(...offset);
    }
    this.requestRender();
  }

  setOptions(o: ViewerOptions) {
    this.opts = o;
    this.built.setOptions(o);
    for (const g of this.built.groups) {
      g.mesh.visible = !o.hiddenParts.has(g.part) && (o.soloMaterial < 0 || g.material === o.soloMaterial);
    }
    if (this.skeleton) this.skeleton.visible = o.skeleton;
    // The renderer writes raw values (see the constructor), so the CSS colour must not be converted
    // to linear either.
    this.scene.background = new THREE.Color().setStyle(o.background, THREE.LinearSRGBColorSpace);
    this.requestRender();
  }

  requestRender() {
    if (this.frame) return;
    this.frame = requestAnimationFrame(() => {
      this.frame = 0;
      this.renderer.render(this.scene, this.rig.camera);
      // The first frame: the e2e tour (scripts/e2e.ts) waits for this attribute and times it.
      const c = this.renderer.domElement;
      if (!c.dataset.rendered) {
        c.dataset.rendered = String(Math.round(performance.now()));
        performance.mark?.('conker:first-render');
      }
    });
  }

  /**
   * The view as a PNG at `scale` times the on-screen size in device pixels (CSS size x
   * devicePixelRatio). It renders the scene again into an offscreen target of that size, so 2x has
   * twice the detail; it is not an upscaled copy of the screen.
   */
  async screenshot(scale: number): Promise<Blob> {
    const w0 = Math.max(1, this.host.clientWidth);
    const h0 = Math.max(1, this.host.clientHeight);
    const max = Math.min(this.renderer.capabilities.maxTextureSize, 8192);
    const k = Math.min(scale * (devicePixelRatio || 1), max / w0, max / h0);
    const w = Math.round(w0 * k);
    const h = Math.round(h0 * k);
    const rt = new THREE.WebGLRenderTarget(w, h, { samples: 4, colorSpace: THREE.NoColorSpace });
    // Skeleton points are sized in pixels: keep them the same size relative to the image.
    const pts = this.skeleton?.children[1] as THREE.Points | undefined;
    const pm = pts?.material as THREE.PointsMaterial | undefined;
    const ps = pm?.size ?? 0;
    if (pm) pm.size = ps * (k / this.renderer.getPixelRatio());
    // The level of detail of mip-mapped and detail textures follows the on-screen size, not the size of this target.
    this.built.setLodScale(k / this.renderer.getPixelRatio());
    try {
      this.renderer.setRenderTarget(rt);
      this.renderer.render(this.scene, this.rig.camera);
      const px = new Uint8Array(w * h * 4);
      this.renderer.readRenderTargetPixels(rt, 0, 0, w, h, px);
      // WebGL rows go bottom to top.
      const flipped = new Uint8ClampedArray(w * h * 4);
      for (let y = 0; y < h; y++) flipped.set(px.subarray((h - 1 - y) * w * 4, (h - y) * w * 4), y * w * 4);
      const c = new OffscreenCanvas(w, h);
      c.getContext('2d')!.putImageData(new ImageData(flipped, w, h), 0, 0);
      return await c.convertToBlob({ type: 'image/png' });
    } finally {
      this.renderer.setRenderTarget(null);
      this.built.setLodScale(1);
      rt.dispose();
      if (pm) pm.size = ps;
      this.requestRender();
    }
  }

  private resize() {
    const w = Math.max(1, this.host.clientWidth);
    const h = Math.max(1, this.host.clientHeight);
    this.renderer.setSize(w, h, false);
    this.renderer.domElement.style.width = `${w}px`;
    this.renderer.domElement.style.height = `${h}px`;
    this.rig.resize(w, h);
    this.requestRender();
  }

  dispose() {
    cancelAnimationFrame(this.frame);
    this.observer.disconnect();
    this.offChange();
    this.rig.dispose();
    this.built.dispose();
    this.skeleton?.traverse((o) => {
      const m = o as THREE.Mesh;
      m.geometry?.dispose();
      (m.material as THREE.Material | undefined)?.dispose();
    });
    this.renderer.dispose();
    this.renderer.forceContextLoss();
    this.renderer.domElement.remove();
  }
}

/** Moves the skeleton overlay's joints to the translations of `matrices` (null: the bind pose). */
export function poseSkeleton(group: THREE.Group, bones: Bone[], matrices: Float32Array | null) {
  const bySlot = new Map<number, Bone>();
  for (const b of bones) bySlot.set(b.matrix, b);
  const at = (b: Bone): [number, number, number] => {
    const o = b.matrix * 16;
    return matrices && o + 16 <= matrices.length ? [matrices[o + 12], matrices[o + 13], matrices[o + 14]] : b.world;
  };
  const lines: number[] = [];
  const points: number[] = [];
  for (const b of bones) {
    points.push(...at(b));
    const p = b.parent === 0xff ? undefined : bySlot.get(b.parent);
    if (p && p !== b) lines.push(...at(p), ...at(b));
  }
  const [l, pt] = group.children as [THREE.LineSegments, THREE.Points];
  l.geometry.setAttribute('position', new THREE.Float32BufferAttribute(lines, 3));
  pt.geometry.setAttribute('position', new THREE.Float32BufferAttribute(points, 3));
  l.geometry.computeBoundingSphere();
  pt.geometry.computeBoundingSphere();
}

/** Bind-pose skeleton: a line from each bone to its parent and a point per bone, drawn over the model. */
export function makeSkeleton(bones: Bone[]): THREE.Group {
  const group = new THREE.Group();
  const bySlot = new Map<number, Bone>();
  for (const b of bones) bySlot.set(b.matrix, b);
  const lines: number[] = [];
  const points: number[] = [];
  for (const b of bones) {
    points.push(...b.world);
    const p = b.parent === 0xff ? undefined : bySlot.get(b.parent);
    if (p && p !== b) lines.push(...p.world, ...b.world);
  }
  const lg = new THREE.BufferGeometry();
  lg.setAttribute('position', new THREE.Float32BufferAttribute(lines, 3));
  const lm = new THREE.LineBasicMaterial({ color: 0xffb000, depthTest: false, transparent: true });
  const l = new THREE.LineSegments(lg, lm);
  l.renderOrder = 1e7;
  const pg = new THREE.BufferGeometry();
  pg.setAttribute('position', new THREE.Float32BufferAttribute(points, 3));
  const pm = new THREE.PointsMaterial({ color: 0xff3d71, size: 6, sizeAttenuation: false, depthTest: false, transparent: true });
  const p = new THREE.Points(pg, pm);
  p.renderOrder = 1e7 + 1;
  group.add(l, p);
  return group;
}
