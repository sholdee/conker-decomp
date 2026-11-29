// The 3D viewport: a three.js renderer with orbit controls, auto-framing, a skeleton overlay and the
// display toggles. Draws only when something changes.

import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import type { Bone } from '../formats/model/common.ts';
import type { DlResult } from '../n64/dl.ts';
import type { DecodedImage } from '../n64/texprovider.ts';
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
  private renderer: THREE.WebGLRenderer;
  private scene = new THREE.Scene();
  private camera = new THREE.PerspectiveCamera(40, 1, 1, 10000);
  private controls: OrbitControls;
  private skeleton?: THREE.Group;
  private observer: ResizeObserver;
  private frame = 0;
  private host: HTMLElement;

  constructor(host: HTMLElement, mesh: DlResult, images: (DecodedImage | null)[], bones: Bone[], opts: ViewerOptions) {
    this.host = host;
    this.renderer = new THREE.WebGLRenderer({ antialias: true, preserveDrawingBuffer: true });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    // The combiner works on the console's raw colour values: no colour management.
    this.renderer.outputColorSpace = THREE.LinearSRGBColorSpace;
    host.appendChild(this.renderer.domElement);
    this.renderer.domElement.style.display = 'block';
    this.built = buildScene(mesh, images);
    this.scene.add(this.built.root);
    if (bones.length) {
      this.skeleton = makeSkeleton(bones);
      this.scene.add(this.skeleton);
    }
    this.controls = new OrbitControls(this.camera, this.renderer.domElement);
    this.controls.addEventListener('change', () => this.requestRender());
    this.observer = new ResizeObserver(() => this.resize());
    this.observer.observe(host);
    this.resize();
    this.setOptions(opts);
    this.frameAll();
  }

  /** Bounds of the parts that are shown. */
  private visibleBounds(): THREE.Box3 {
    const box = new THREE.Box3();
    for (const g of this.built.groups) if (g.mesh.visible && g.mesh.geometry.boundingBox && !g.mesh.geometry.boundingBox.isEmpty()) box.union(g.mesh.geometry.boundingBox);
    if (box.isEmpty()) box.copy(this.built.bounds);
    if (box.isEmpty()) box.set(new THREE.Vector3(-1, -1, -1), new THREE.Vector3(1, 1, 1));
    return box;
  }

  /** Puts the camera where the whole model is in view. */
  frameAll() {
    const box = this.visibleBounds();
    const sphere = box.getBoundingSphere(new THREE.Sphere());
    const r = Math.max(sphere.radius, 1e-3);
    const dist = r / Math.sin((this.camera.fov * Math.PI) / 360);
    const dir = new THREE.Vector3(0.45, 0.3, 1).normalize();
    this.camera.position.copy(sphere.center).addScaledVector(dir, dist * 1.08);
    this.camera.near = Math.max(dist / 500, 0.01);
    this.camera.far = dist * 20 + r * 4;
    this.camera.updateProjectionMatrix();
    this.controls.target.copy(sphere.center);
    this.controls.update();
    this.requestRender();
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
      this.renderer.render(this.scene, this.camera);
    });
  }

  private resize() {
    const w = Math.max(1, this.host.clientWidth);
    const h = Math.max(1, this.host.clientHeight);
    this.renderer.setSize(w, h, false);
    this.renderer.domElement.style.width = `${w}px`;
    this.renderer.domElement.style.height = `${h}px`;
    this.camera.aspect = w / h;
    this.camera.updateProjectionMatrix();
    this.requestRender();
  }

  dispose() {
    cancelAnimationFrame(this.frame);
    this.observer.disconnect();
    this.controls.dispose();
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
