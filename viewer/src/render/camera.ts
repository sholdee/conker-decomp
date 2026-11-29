// The 3D camera of every viewport: orbit (three's OrbitControls: drag rotates, right-drag or
// shift-drag pans, the wheel zooms toward the cursor, touch pinches and pans), a perspective and an
// orthographic camera, Blender-style view presets, fit / reset, double-click to orbit around the
// surface point under the cursor, trackpad two-finger pan, and a fly mode for levels.
//
// It knows nothing about models: the owner gives it the bounds of the visible content and the objects
// to raycast. Clip planes and speeds scale with those bounds, so the same rig works for a 30-unit
// character and a level thousands of units across.

import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import type { CameraState, Preset } from '../ui/hashstate.ts';
import { isTyping } from '../ui/keys.ts';
import { PAN_STEP, WheelGesture, wheelPixels } from '../ui/view2d.ts';

export interface RigScene {
  /** Bounding sphere of what is visible now (Fit and Reset frame it). */
  bounds(): THREE.Sphere;
  /** Objects a double-click can hit. */
  pickables(): THREE.Object3D[];
}

const FOV = 40;
/** Default (Reset) direction from the target to the camera: a little right of and above the front. */
const HOME = new THREE.Vector3(0.45, 0.3, 1).normalize();
/** Direction from the target to the camera per preset. Models face +Z, so "front" looks at them from +Z. */
const PRESET_DIR: Record<Preset, THREE.Vector3> = {
  front: new THREE.Vector3(0, 0, 1),
  back: new THREE.Vector3(0, 0, -1),
  right: new THREE.Vector3(1, 0, 0),
  left: new THREE.Vector3(-1, 0, 0),
  // Straight up/down would leave the azimuth undefined: a tiny +Z part keeps the front at the bottom
  // of the top view (as in Blender).
  top: new THREE.Vector3(0, 1, 1e-6).normalize(),
  bottom: new THREE.Vector3(0, -1, 1e-6).normalize(),
};

const tmp = new THREE.Vector3();
const tmp2 = new THREE.Vector3();

/** The preset whose direction is within half a degree of `dir`, if any. */
export function presetOf(dir: THREE.Vector3): Preset | undefined {
  const d = tmp2.copy(dir).normalize();
  for (const [p, v] of Object.entries(PRESET_DIR) as [Preset, THREE.Vector3][]) if (d.dot(v) > Math.cos((0.5 * Math.PI) / 180)) return p;
  return undefined;
}

export class CameraRig {
  readonly persp = new THREE.PerspectiveCamera(FOV, 1, 0.1, 1e5);
  readonly orthoCam = new THREE.OrthographicCamera(-1, 1, 1, -1, -1e5, 1e5);
  readonly controls: OrbitControls;
  /** Half the height of the orthographic frustum at zoom 1. */
  private orthoHeight = 1;
  private isOrtho = false;
  private aspect = 1;
  private el: HTMLElement;
  private scene: RigScene;
  private listeners = new Set<() => void>();
  private wheel = new WheelGesture();
  private fly: FlyMode | null = null;
  private tween = 0;
  private flyListeners = new Set<(on: boolean) => void>();
  private off: (() => void)[] = [];
  private userMoved = false;
  private quiet = false;

  constructor(el: HTMLElement, scene: RigScene) {
    this.el = el;
    this.scene = scene;
    this.controls = new OrbitControls(this.persp, el);
    this.controls.zoomToCursor = true;
    this.controls.screenSpacePanning = true;
    this.controls.minZoom = 1e-4;
    this.controls.maxZoom = 1e5;
    this.controls.addEventListener('change', () => this.changed());
    // Stop a pivot animation when the user takes over.
    this.controls.addEventListener('start', () => cancelAnimationFrame(this.tween));
    // A trackpad's two-finger scroll pans; the mouse wheel and pinch go on to OrbitControls (zoom).
    // Capture phase on the parent: runs before the controls' own listener on the canvas.
    const parent = el.parentElement ?? el;
    const onWheel = (e: WheelEvent) => {
      if (e.target !== el) return;
      if (this.fly) {
        e.preventDefault();
        e.stopPropagation();
        this.fly.wheel(e);
        return;
      }
      if (this.wheel.classify(e) !== 'pan') return;
      e.preventDefault();
      e.stopPropagation();
      const [dx, dy] = wheelPixels(e);
      this.controls.pan(-dx, -dy);
    };
    parent.addEventListener('wheel', onWheel, { capture: true, passive: false });
    const onDbl = (e: MouseEvent) => this.pivotAt(e.clientX, e.clientY);
    el.addEventListener('dblclick', onDbl);
    this.off.push(
      () => parent.removeEventListener('wheel', onWheel, { capture: true }),
      () => el.removeEventListener('dblclick', onDbl),
    );
  }

  get camera(): THREE.PerspectiveCamera | THREE.OrthographicCamera {
    return this.isOrtho ? this.orthoCam : this.persp;
  }
  get ortho() {
    return this.isOrtho;
  }
  get flying() {
    return !!this.fly;
  }
  /** False until the user (or a link) moves the camera away from the default; Reset clears it. */
  get moved() {
    return this.userMoved;
  }

  /** Called on every camera change (render, write the URL). Returns the unsubscribe function. */
  onChange(f: () => void): () => void {
    this.listeners.add(f);
    return () => this.listeners.delete(f);
  }
  onFlyChange(f: (on: boolean) => void): () => void {
    this.flyListeners.add(f);
    return () => this.flyListeners.delete(f);
  }

  private changed() {
    if (!this.quiet) this.userMoved = true;
    this.updateClip();
    for (const f of this.listeners) f();
  }

  private silently(f: () => void) {
    const q = this.quiet;
    this.quiet = true;
    try {
      f();
    } finally {
      this.quiet = q;
    }
  }

  resize(w: number, h: number) {
    this.aspect = w / Math.max(1, h);
    this.persp.aspect = this.aspect;
    this.persp.updateProjectionMatrix();
    this.updateOrthoFrustum();
    this.silently(() => this.changed());
  }

  private updateOrthoFrustum() {
    const h = this.orthoHeight;
    this.orthoCam.left = -h * this.aspect;
    this.orthoCam.right = h * this.aspect;
    this.orthoCam.top = h;
    this.orthoCam.bottom = -h;
    this.orthoCam.updateProjectionMatrix();
  }

  /** Near and far planes from the content's size and the camera's distance to it. */
  private updateClip() {
    const s = this.scene.bounds();
    const r = Math.max(s.radius, 1e-3);
    const cam = this.camera;
    const toCenter = cam.position.distanceTo(s.center);
    const far = toCenter + r * 2.5;
    if (cam === this.persp) {
      const toTarget = this.fly ? r * 0.05 : cam.position.distanceTo(this.controls.target);
      const near = Math.max(far * 1e-5, Math.min(toTarget, toCenter) * 0.004, 1e-3);
      if (near !== this.persp.near || far !== this.persp.far) {
        this.persp.near = near;
        this.persp.far = far;
        this.persp.updateProjectionMatrix();
      }
    } else {
      // An orthographic camera sees behind its position too: no surface is cut off when zoomed in.
      this.orthoCam.near = -far;
      this.orthoCam.far = far;
      this.orthoCam.updateProjectionMatrix();
    }
    this.controls.minDistance = r * 1e-4;
    this.controls.maxDistance = r * 200 + toCenter;
  }

  /** Distance that shows a sphere of radius r whole, for this aspect. */
  private fitDistance(r: number): number {
    const v = (FOV * Math.PI) / 360;
    const hf = Math.atan(Math.tan(v) * this.aspect);
    return r / Math.sin(Math.min(v, hf));
  }

  private place(target: THREE.Vector3, dir: THREE.Vector3, dist: number, orthoHalfHeight?: number) {
    cancelAnimationFrame(this.tween);
    this.controls.target.copy(target);
    for (const c of [this.persp, this.orthoCam]) {
      c.position.copy(target).addScaledVector(dir, dist);
      c.lookAt(target);
    }
    if (orthoHalfHeight !== undefined) {
      this.orthoHeight = orthoHalfHeight;
      this.orthoCam.zoom = 1;
      this.updateOrthoFrustum();
    }
    this.controls.update();
    this.changed();
  }

  private dir(): THREE.Vector3 {
    const d = tmp.copy(this.camera.position).sub(this.controls.target);
    return d.lengthSq() > 0 ? d.normalize().clone() : HOME.clone();
  }

  /** Frames the visible content, keeping the viewing direction. */
  fit() {
    this.exitFly();
    const s = this.scene.bounds();
    const r = Math.max(s.radius, 1e-3) * 1.05;
    const d = this.fitDistance(r);
    this.place(s.center, this.dir(), d, r / Math.min(1, this.aspect));
  }

  /** The default camera: perspective, from the front-right, framing the content. */
  reset() {
    this.userMoved = false;
    this.silently(() => {
      this.exitFly();
      if (this.isOrtho) this.setOrtho(false);
      const s = this.scene.bounds();
      const r = Math.max(s.radius, 1e-3) * 1.05;
      this.place(s.center, HOME, this.fitDistance(r), r / Math.min(1, this.aspect));
    });
    // Tell the listeners again now that `moved` is false (the URL drops the camera).
    for (const f of this.listeners) f();
  }

  /** Looks from a side, keeping the target and the distance. */
  preset(p: Preset) {
    this.exitFly();
    const dist = this.camera.position.distanceTo(this.controls.target) || this.fitDistance(this.scene.bounds().radius);
    const z = this.orthoCam.zoom;
    this.place(this.controls.target.clone(), PRESET_DIR[p], dist);
    this.orthoCam.zoom = z;
    this.orthoCam.updateProjectionMatrix();
    this.changed();
  }

  /** The preset the camera looks from now, if any. */
  currentPreset(): Preset | undefined {
    return presetOf(this.dir());
  }

  /** Looks from the opposite side (Blender's numpad 9). */
  opposite() {
    this.exitFly();
    const dist = this.camera.position.distanceTo(this.controls.target);
    const d = this.dir().negate();
    const z = this.orthoCam.zoom;
    this.place(this.controls.target.clone(), d, dist);
    this.orthoCam.zoom = z;
    this.orthoCam.updateProjectionMatrix();
    this.changed();
  }

  /** Switches the projection, keeping the size of things at the target. */
  setOrtho(on: boolean) {
    if (on === this.isOrtho) return;
    this.exitFly();
    const t = this.controls.target;
    const tan = Math.tan((FOV * Math.PI) / 360);
    if (on) {
      const dist = this.persp.position.distanceTo(t);
      this.orthoHeight = dist * tan;
      this.orthoCam.zoom = 1;
      this.orthoCam.position.copy(this.persp.position);
      this.orthoCam.quaternion.copy(this.persp.quaternion);
      this.updateOrthoFrustum();
      this.isOrtho = true;
      this.controls.object = this.orthoCam;
    } else {
      const dist = this.orthoHeight / this.orthoCam.zoom / tan;
      const d = this.dir();
      this.persp.position.copy(t).addScaledVector(d, dist);
      this.persp.lookAt(t);
      this.isOrtho = false;
      this.controls.object = this.persp;
    }
    this.controls.update();
    this.changed();
  }

  /** Pans by a fraction of the viewport (+x: look further right, +y: look further up). */
  panStep(fx: number, fy: number) {
    if (this.fly) return;
    const px = (this.el.clientHeight || 1) * PAN_STEP;
    this.controls.pan(-fx * px, fy * px);
  }

  /** Zooms by k (> 1 zooms in) toward the target. */
  zoom(k: number) {
    if (this.fly) return;
    this.controls.dollyIn(1 / k);
  }

  /** Moves the orbit pivot to the surface under a client point (a short animation; the camera stays). */
  pivotAt(clientX: number, clientY: number): boolean {
    if (this.fly) return false;
    const r = this.el.getBoundingClientRect();
    const ndc = new THREE.Vector2(((clientX - r.left) / r.width) * 2 - 1, -((clientY - r.top) / r.height) * 2 + 1);
    const ray = new THREE.Raycaster();
    ray.setFromCamera(ndc, this.camera);
    const hit = ray.intersectObjects(this.scene.pickables().filter((o) => o.visible), false)[0];
    if (!hit) return false;
    const from = this.controls.target.clone();
    const to = hit.point.clone();
    const t0 = performance.now();
    cancelAnimationFrame(this.tween);
    const step = () => {
      const k = Math.min(1, (performance.now() - t0) / 220);
      const e = 1 - (1 - k) ** 3;
      this.controls.target.lerpVectors(from, to, e);
      this.controls.update();
      if (k < 1) this.tween = requestAnimationFrame(step);
    };
    step();
    return true;
  }

  // ---- state for the URL -------------------------------------------------------------------------

  getState(): CameraState {
    const c = this.camera;
    const t = this.controls.target;
    const s: CameraState = { pos: [c.position.x, c.position.y, c.position.z], target: [t.x, t.y, t.z], ortho: this.isOrtho, preset: this.currentPreset() };
    if (this.isOrtho) {
      s.height = this.orthoHeight;
      s.zoom = this.orthoCam.zoom;
    }
    return s;
  }

  setState(s: CameraState) {
    this.exitFly();
    const t = new THREE.Vector3(...s.target);
    const p = new THREE.Vector3(...s.pos);
    if (s.ortho !== this.isOrtho) {
      this.isOrtho = s.ortho;
      this.controls.object = this.camera;
    }
    if (s.ortho) {
      this.orthoHeight = s.height ?? 1;
      this.orthoCam.zoom = s.zoom ?? 1;
      this.updateOrthoFrustum();
    }
    cancelAnimationFrame(this.tween);
    this.controls.target.copy(t);
    for (const c of [this.persp, this.orthoCam]) {
      c.position.copy(p);
      c.lookAt(t);
    }
    this.controls.update();
    this.changed();
  }

  // ---- fly mode ---------------------------------------------------------------------------------

  setFly(on: boolean) {
    if (on === !!this.fly) return;
    if (on) {
      if (this.isOrtho) this.setOrtho(false);
      cancelAnimationFrame(this.tween);
      this.controls.enabled = false;
      const r = Math.max(this.scene.bounds().radius, 1e-3);
      this.fly = new FlyMode(this.persp, this.el, r, this.persp.position.distanceTo(this.controls.target), () => this.changed(), () => this.exitFly());
    } else {
      const f = this.fly!;
      f.dispose();
      this.fly = null;
      // Orbit again around a point straight ahead, at the old orbit distance (or a sensible one).
      const dist = Math.max(this.scene.bounds().radius * 0.25, 1e-3);
      const fwd = new THREE.Vector3(0, 0, -1).applyQuaternion(this.persp.quaternion);
      this.controls.target.copy(this.persp.position).addScaledVector(fwd, f.startDistance || dist);
      this.controls.enabled = true;
      this.controls.update();
      this.changed();
    }
    for (const l of this.flyListeners) l(on);
  }

  exitFly() {
    if (this.fly) this.setFly(false);
  }

  dispose() {
    cancelAnimationFrame(this.tween);
    this.fly?.dispose();
    this.fly = null;
    for (const f of this.off) f();
    this.controls.dispose();
    this.listeners.clear();
  }
}

/**
 * First-person flying: WASD or the arrow keys move, Q/E down/up, Shift faster, the mouse looks
 * (pointer lock, or drag-to-look when the lock is refused). Speed is a fraction of the content's
 * radius per second; the wheel changes it. Esc (or losing the pointer lock) leaves.
 */
class FlyMode {
  private keys = new Set<string>();
  private yaw: number;
  private pitch: number;
  private raf = 0;
  private last = 0;
  private speed: number;
  private dragging = false;
  private locked = false;
  readonly startDistance: number;
  private cam: THREE.PerspectiveCamera;
  private el: HTMLElement;
  private onMove: () => void;
  private onExit: () => void;
  private off: (() => void)[] = [];

  constructor(cam: THREE.PerspectiveCamera, el: HTMLElement, radius: number, startDistance: number, onMove: () => void, onExit: () => void) {
    this.cam = cam;
    this.el = el;
    this.onMove = onMove;
    this.onExit = onExit;
    this.speed = radius * 0.5;
    this.startDistance = startDistance;
    const e = new THREE.Euler().setFromQuaternion(cam.quaternion, 'YXZ');
    this.yaw = e.y;
    this.pitch = e.x;
    const doc = el.ownerDocument;
    const MOVE = new Set(['w', 'a', 's', 'd', 'q', 'e', 'arrowup', 'arrowdown', 'arrowleft', 'arrowright', 'shift']);
    const down = (ev: KeyboardEvent) => {
      // Esc leaves fly mode before it does anything else (close the overlay, clear the search).
      if (ev.key === 'Escape' && !ev.defaultPrevented) {
        ev.preventDefault();
        ev.stopPropagation();
        this.onExit();
        return;
      }
      if (ev.ctrlKey || ev.metaKey || ev.altKey || isTyping(ev.target)) return;
      const k = ev.key.toLowerCase();
      if (!MOVE.has(k)) return;
      // Taken here, so the keymap (and the tree) do not act on it too.
      ev.preventDefault();
      ev.stopPropagation();
      this.keys.add(k);
      this.loop();
    };
    const up = (ev: KeyboardEvent) => {
      this.keys.delete(ev.key.toLowerCase());
      if (ev.key === 'Shift') this.keys.delete('shift');
    };
    const blur = () => this.keys.clear();
    const look = (dx: number, dy: number) => {
      const k = 0.0025;
      this.yaw -= dx * k;
      this.pitch = Math.max(-Math.PI / 2 + 0.01, Math.min(Math.PI / 2 - 0.01, this.pitch - dy * k));
      this.apply();
      this.onMove();
    };
    const mm = (ev: MouseEvent) => {
      if (this.locked) look(ev.movementX, ev.movementY);
      else if (this.dragging) look(ev.movementX, ev.movementY);
    };
    const pd = (ev: PointerEvent) => {
      if (this.locked) return;
      this.dragging = true;
      el.setPointerCapture?.(ev.pointerId);
      // A click in the viewport retries the lock (the first request may have come without a gesture).
      this.requestLock();
    };
    const pu = () => (this.dragging = false);
    const lockChange = () => {
      const was = this.locked;
      this.locked = doc.pointerLockElement === el;
      // The browser releases the lock on Esc and does not pass the key on: leave fly mode then.
      if (was && !this.locked) this.onExit();
    };
    addEventListener('keydown', down, true);
    addEventListener('keyup', up, true);
    addEventListener('blur', blur);
    doc.addEventListener('mousemove', mm);
    el.addEventListener('pointerdown', pd);
    addEventListener('pointerup', pu);
    addEventListener('pointercancel', pu);
    doc.addEventListener('pointerlockchange', lockChange);
    this.off.push(
      () => removeEventListener('keydown', down, true),
      () => removeEventListener('keyup', up, true),
      () => removeEventListener('blur', blur),
      () => doc.removeEventListener('mousemove', mm),
      () => el.removeEventListener('pointerdown', pd),
      () => removeEventListener('pointerup', pu),
      () => removeEventListener('pointercancel', pu),
      () => doc.removeEventListener('pointerlockchange', lockChange),
    );
    el.style.cursor = 'crosshair';
    this.requestLock();
  }

  private requestLock() {
    const el = this.el as HTMLElement & { requestPointerLock?: () => Promise<void> | void };
    try {
      const p = el.requestPointerLock?.();
      if (p && typeof (p as Promise<void>).catch === 'function') (p as Promise<void>).catch(() => {});
    } catch {
      /* no pointer lock: drag to look */
    }
  }

  private apply() {
    this.cam.quaternion.setFromEuler(new THREE.Euler(this.pitch, this.yaw, 0, 'YXZ'));
  }

  wheel(e: WheelEvent) {
    const [, dy] = wheelPixels(e);
    this.speed *= Math.exp(-dy * 0.002);
  }

  private loop() {
    if (this.raf) return;
    this.last = performance.now();
    const step = () => {
      const now = performance.now();
      const dt = Math.min(0.1, (now - this.last) / 1000);
      this.last = now;
      const k = this.keys;
      const v = new THREE.Vector3((k.has('d') || k.has('arrowright') ? 1 : 0) - (k.has('a') || k.has('arrowleft') ? 1 : 0), (k.has('e') ? 1 : 0) - (k.has('q') ? 1 : 0), (k.has('s') || k.has('arrowdown') ? 1 : 0) - (k.has('w') || k.has('arrowup') ? 1 : 0));
      if (v.lengthSq() === 0) {
        this.raf = 0;
        return;
      }
      v.normalize().multiplyScalar(this.speed * dt * (k.has('shift') ? 4 : 1));
      // Forward and strafe follow the view; up and down follow the world.
      const up = v.y;
      v.y = 0;
      v.applyQuaternion(this.cam.quaternion);
      v.y += up;
      this.cam.position.add(v);
      this.onMove();
      this.raf = requestAnimationFrame(step);
    };
    this.raf = requestAnimationFrame(step);
  }

  dispose() {
    cancelAnimationFrame(this.raf);
    for (const f of this.off) f();
    this.el.style.cursor = '';
    if (this.el.ownerDocument.pointerLockElement === this.el) this.el.ownerDocument.exitPointerLock();
  }
}
