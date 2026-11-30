// The clipped pass: draws, for the current camera, what the microcode's clipper makes of the triangles that
// leave its clip volume (n64/clip.ts), in place of the triangles themselves.
//
// The game's microcodes have no near plane. A triangle that reaches behind the camera, or out of the guard
// band (three times the view), is cut into a fan, and the RDP shades each triangle of the fan with its own
// plane. A floor polygon under the camera is the usual case: its shade near the camera is the one of the cut,
// not the one of the far-away vertex behind the camera. A GPU cannot do this by itself, so:
//
// - the plain vertex shader marks every vertex that would send a triangle to the clipper, and the fragment
//   shader drops the triangles that have one (n64/combiner.ts: n64Flagged, vClipped);
// - this file finds those triangles on the CPU before each frame, clips them the microcode's way and puts the
//   fans into one small mesh per drawn mesh. Their vertex shader (ShaderSource.vertexClipped) lights the
//   triangle's three vertices and mixes them with the corner's weights.
//
// Use: `installN64Clip(scene)` once per THREE.Scene that draws N64 materials. It hooks scene.onBeforeRender,
// so every render of the scene (any camera, any target) gets the fans of that camera. Without it nothing
// changes: the materials keep uN64Clip 0 and draw every triangle themselves.
//
// The fans depend on the viewport only through the projection: the guard band is three times the clip
// volume of the camera, as the game's is three times its viewport.
//
// Cost: the CPU side takes 0.2 to 0.9 ms for a frame in which the camera moved, for the level files of the US
// ROM (0.9 ms: the largest, 7,221 triangles in 196 meshes; measured in Node). A mesh whose bounding sphere is
// inside the clip volume costs one test, and a frame with the same camera and positions as the last costs
// one comparison per mesh.

import * as THREE from 'three';
import { CLIP_RATIO, clipTriangle } from '../n64/clip.ts';

/** What makeMaterial (render/scene.ts) leaves on a material for this pass. */
export interface N64MaterialData {
  /** ShaderSource.vertexClipped. */
  clipVertex: string;
  /** The material of the clipped pass, made at first use: the same uniforms object, fragment shader and GL state. */
  clipMaterial?: THREE.ShaderMaterial;
}

export interface N64Clip {
  /** False: no clipped pass (the materials draw every triangle themselves, as without this file). */
  enabled: boolean;
  /** Triangles that went through the clipper at the last render, and the triangles of their fans. */
  readonly stats: { clipped: number; drawn: number };
  dispose(): void;
}

/** Clip coordinates of the vertices of one position attribute for one matrix, worked out as triangles ask for them. */
interface ClipCache {
  mvp: Float32Array;
  version: number;
  gen: number;
  stamp: Uint32Array;
  clip: Float32Array;
  flag: Uint8Array;
}

interface Companion {
  mesh: THREE.Mesh;
  geometry: THREE.BufferGeometry;
  capacity: number;
  /** What the fans were made for: the matrix, the position data and the index. */
  mvp: Float32Array;
  version: number;
  index: THREE.BufferAttribute | null;
  position: THREE.BufferAttribute | null;
  count: number;
  used: boolean;
  /** Renders since the mesh was last drawn. */
  idle: number;
}

// The attributes of a corner (n64/combiner.ts, vertexClipped): for each vertex j of its triangle, aPj is the
// position and the "unlit" flag, aNj the normal and the corner's weight of that vertex. `position` is the corner's
// own place in model space, for anything that draws the mesh with another material.
const FLOATS: [string, number][] = [
  ['position', 3],
  ['aP0', 4],
  ['aP1', 4],
  ['aP2', 4],
  ['aN0', 4],
  ['aN1', 4],
  ['aN2', 4],
  ['aUv0', 2],
  ['aUv1', 2],
  ['aUv2', 2],
];
const COLOURS = ['aC0', 'aC1', 'aC2'];

function clipMaterial(base: THREE.ShaderMaterial, data: N64MaterialData): THREE.ShaderMaterial {
  if (data.clipMaterial) return data.clipMaterial;
  const m = new THREE.ShaderMaterial({
    glslVersion: base.glslVersion,
    vertexShader: data.clipVertex,
    fragmentShader: base.fragmentShader,
    side: base.side,
    depthTest: base.depthTest,
    depthWrite: base.depthWrite,
    transparent: base.transparent,
    polygonOffset: base.polygonOffset,
    polygonOffsetFactor: base.polygonOffsetFactor,
    polygonOffsetUnits: base.polygonOffsetUnits,
    blending: base.blending,
    blendEquation: base.blendEquation,
    blendSrc: base.blendSrc,
    blendDst: base.blendDst,
  });
  m.blendSrcAlpha = base.blendSrcAlpha;
  m.blendDstAlpha = base.blendDstAlpha;
  // The same uniforms object: every colour, light, texture and offset the scene sets reaches both passes.
  m.uniforms = base.uniforms;
  base.addEventListener('dispose', () => m.dispose());
  data.clipMaterial = m;
  return m;
}

/** True when a sphere (model space) has no point at or beyond a clip plane of `e` (model to clip, column-major). */
function sphereInside(e: ArrayLike<number>, s: THREE.Sphere, ratio: number): boolean {
  const c = s.center;
  // A plane of clip space is a combination of the rows of the matrix: a * x + b * y + cz * z + d * w.
  const side = (a: number, b: number, cz: number, d: number): number => {
    const px = a * e[0] + b * e[1] + cz * e[2] + d * e[3];
    const py = a * e[4] + b * e[5] + cz * e[6] + d * e[7];
    const pz = a * e[8] + b * e[9] + cz * e[10] + d * e[11];
    const pw = a * e[12] + b * e[13] + cz * e[14] + d * e[15];
    const len = Math.hypot(px, py, pz);
    if (len === 0) return pw > 0 ? Infinity : -Infinity;
    return (px * c.x + py * c.y + pz * c.z + pw) / len;
  };
  const r = s.radius * 1.001 + 1e-6;
  // inside: w > 0, z < w, |x| < ratio * w, |y| < ratio * w (the last four imply the first)
  return side(0, 0, -1, 1) > r && side(-1, 0, 0, ratio) > r && side(1, 0, 0, ratio) > r && side(0, -1, 0, ratio) > r && side(0, 1, 0, ratio) > r;
}

export function installN64Clip(scene: THREE.Scene): N64Clip {
  const group = new THREE.Group();
  group.name = 'n64-clip';
  scene.add(group);
  const companions = new Map<THREE.Mesh, Companion>();
  const caches = new WeakMap<THREE.BufferAttribute | THREE.InterleavedBufferAttribute, ClipCache>();
  const seen = new Set<THREE.ShaderMaterial>();
  const vp = new THREE.Matrix4();
  const mvp = new THREE.Matrix4();
  const stats = { clipped: 0, drawn: 0 };
  let lastRatio = -1;

  const cacheFor = (pos: THREE.BufferAttribute, e: ArrayLike<number>): ClipCache => {
    let c = caches.get(pos);
    if (!c || c.stamp.length !== pos.count) {
      c = { mvp: new Float32Array(16), version: -1, gen: 0, stamp: new Uint32Array(pos.count), clip: new Float32Array(pos.count * 4), flag: new Uint8Array(pos.count) };
      caches.set(pos, c);
    }
    let same = c.version === pos.version;
    for (let i = 0; i < 16 && same; i++) same = c.mvp[i] === e[i];
    if (!same) {
      c.mvp.set(e as ArrayLike<number>);
      c.version = pos.version;
      c.gen++;
      if (c.gen >= 0xffffffff) {
        c.gen = 1;
        c.stamp.fill(0);
      }
    }
    return c;
  };

  const grow = (k: Companion, corners: number) => {
    if (corners <= k.capacity) return;
    const cap = Math.max(96, corners * 2);
    k.geometry.dispose();
    const g = new THREE.BufferGeometry();
    for (const [name, size] of FLOATS) {
      const a = new THREE.BufferAttribute(new Float32Array(cap * size), size);
      a.setUsage(THREE.DynamicDrawUsage);
      g.setAttribute(name, a);
    }
    for (const name of COLOURS) {
      const a = new THREE.BufferAttribute(new Uint8Array(cap * 4), 4, true);
      a.setUsage(THREE.DynamicDrawUsage);
      g.setAttribute(name, a);
    }
    k.geometry = g;
    k.mesh.geometry = g;
    k.capacity = cap;
  };

  const tri = new Float32Array(12);
  /** Builds the fans of one mesh. Returns the number of corners. */
  const build = (src: THREE.Mesh, k: Companion, e: ArrayLike<number>, ratio: number): number => {
    const sg = src.geometry;
    const pos = sg.attributes.position as THREE.BufferAttribute;
    const index = sg.index;
    if (!pos || !index) return 0;
    const cache = cacheFor(pos, e);
    const P = pos.array as Float32Array;
    const I = index.array as ArrayLike<number>;
    const { stamp, clip, flag, gen } = cache;
    const range = sg.drawRange;
    const first = Math.max(0, range.start);
    const end = Math.min(I.length, range.count === Infinity ? I.length : range.start + range.count);
    const need = (v: number) => {
      if (stamp[v] === gen) return;
      stamp[v] = gen;
      const x = P[v * 3];
      const y = P[v * 3 + 1];
      const z = P[v * 3 + 2];
      const cx = e[0] * x + e[4] * y + e[8] * z + e[12];
      const cy = e[1] * x + e[5] * y + e[9] * z + e[13];
      const cz = e[2] * x + e[6] * y + e[10] * z + e[14];
      const cw = e[3] * x + e[7] * y + e[11] * z + e[15];
      clip[v * 4] = cx;
      clip[v * 4 + 1] = cy;
      clip[v * 4 + 2] = cz;
      clip[v * 4 + 3] = cw;
      // A little wider than the shader's own test (n64Flagged): the shader decides which triangles are drawn
      // here, with its own arithmetic; this side only has to offer every triangle it can pick.
      const m = 1e-4 * (Math.abs(cw) + Math.abs(cx) + Math.abs(cy) + Math.abs(cz)) + 1e-6;
      flag[v] = cz >= cw - m || Math.max(Math.abs(cx), Math.abs(cy)) >= ratio * cw - m ? 1 : 0;
    };
    // First the fans, as weights; then the attributes.
    const out: { v: [number, number, number]; fan: [number, number, number][][] }[] = [];
    let corners = 0;
    for (let i = first; i + 2 < end; i += 3) {
      const a = I[i];
      const b = I[i + 1];
      const c = I[i + 2];
      need(a);
      need(b);
      need(c);
      if (!(flag[a] | flag[b] | flag[c])) continue;
      tri.set(clip.subarray(a * 4, a * 4 + 4), 0);
      tri.set(clip.subarray(b * 4, b * 4 + 4), 4);
      tri.set(clip.subarray(c * 4, c * 4 + 4), 8);
      // (a triangle that the microcode would not clip, within the margin above, goes in whole: the shader may pick it)
      const fan = clipTriangle(tri, 0, ratio) ?? [[[1, 0, 0], [0, 1, 0], [0, 0, 1]]];
      if (!fan.length) continue;
      out.push({ v: [a, b, c], fan });
      corners += fan.length * 3;
      stats.clipped++;
      stats.drawn += fan.length;
    }
    if (!corners) return 0;
    grow(k, corners);
    const g = k.geometry;
    const N = (sg.attributes.normal as THREE.BufferAttribute | undefined)?.array as Float32Array | undefined;
    const C = (sg.attributes.aColor as THREE.BufferAttribute | undefined)?.array as Uint8Array | undefined;
    const U = (sg.attributes.aUv as THREE.BufferAttribute | undefined)?.array as Float32Array | undefined;
    const L = (sg.attributes.aUnlit as THREE.BufferAttribute | undefined)?.array as Float32Array | undefined;
    const arr = (name: string) => (g.attributes[name] as THREE.BufferAttribute).array as Float32Array | Uint8Array;
    const oPos = arr('position');
    const oP = [arr('aP0'), arr('aP1'), arr('aP2')];
    const oN = [arr('aN0'), arr('aN1'), arr('aN2')];
    const oC = [arr('aC0'), arr('aC1'), arr('aC2')];
    const oU = [arr('aUv0'), arr('aUv1'), arr('aUv2')];
    let n = 0;
    for (const t of out)
      for (const f of t.fan)
        for (const w of f) {
          for (let j = 0; j < 3; j++) {
            const v = t.v[j];
            for (let d = 0; d < 3; d++) {
              oP[j][n * 4 + d] = P[v * 3 + d];
              oN[j][n * 4 + d] = N ? N[v * 3 + d] : 0;
            }
            oP[j][n * 4 + 3] = L ? L[v] : 0;
            oN[j][n * 4 + 3] = w[j];
            for (let d = 0; d < 4; d++) oC[j][n * 4 + d] = C ? C[v * 4 + d] : 255;
            for (let d = 0; d < 2; d++) oU[j][n * 2 + d] = U ? U[v * 2 + d] : 0;
          }
          for (let d = 0; d < 3; d++) oPos[n * 3 + d] = w[0] * P[t.v[0] * 3 + d] + w[1] * P[t.v[1] * 3 + d] + w[2] * P[t.v[2] * 3 + d];
          n++;
        }
    for (const a of Object.values(g.attributes)) (a as THREE.BufferAttribute).needsUpdate = true;
    g.setDrawRange(0, n);
    return n;
  };

  const update = (camera: THREE.Camera) => {
    stats.clipped = 0;
    stats.drawn = 0;
    for (const k of companions.values()) k.used = false;
    const pe = camera.projectionMatrix.elements;
    // Only a perspective view has the microcode's clip volume (three.js: w = -z, so element 11 is -1).
    const ratio = api.enabled && pe[11] !== 0 ? CLIP_RATIO : 0;
    if (ratio !== lastRatio) {
      for (const m of seen) m.uniforms.uN64Clip.value = 0;
      seen.clear();
      lastRatio = ratio;
    }
    vp.multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse);
    const walk = (o: THREE.Object3D) => {
      if (!o.visible || o === group) return;
      const src = o as THREE.Mesh;
      const mat = src.isMesh && !Array.isArray(src.material) ? (src.material as THREE.ShaderMaterial) : undefined;
      const data = mat?.userData.n64 as N64MaterialData | undefined;
      if (mat && data && mat.visible) {
        const on = ratio > 0 && !mat.wireframe;
        mat.uniforms.uN64Clip.value = on ? ratio : 0;
        seen.add(mat);
        if (on) {
          mvp.multiplyMatrices(vp, src.matrixWorld);
          const e = mvp.elements;
          const sg = src.geometry;
          const pos = sg.attributes.position as THREE.BufferAttribute | undefined;
          // A posed mesh (BuiltScene.pose) has dynamic positions; its bounding sphere is the bind pose's.
          const sphere = pos && pos.usage !== THREE.DynamicDrawUsage ? sg.boundingSphere : null;
          if (pos && !(sphere && sphereInside(e, sphere, ratio))) {
            let k = companions.get(src);
            if (!k) {
              const geometry = new THREE.BufferGeometry();
              const mesh = new THREE.Mesh(geometry, clipMaterial(mat, data));
              mesh.frustumCulled = false;
              mesh.matrixAutoUpdate = false;
              mesh.matrixWorldAutoUpdate = false;
              mesh.raycast = () => {};
              mesh.visible = false;
              group.add(mesh);
              k = { mesh, geometry, capacity: 0, mvp: new Float32Array(16), version: -1, index: null, position: null, count: 0, used: false, idle: 0 };
              companions.set(src, k);
            }
            let same = k.version === pos.version && k.index === sg.index && k.position === pos;
            for (let i = 0; i < 16 && same; i++) same = k.mvp[i] === e[i];
            if (!same) {
              k.count = build(src, k, e, ratio);
              k.mvp.set(e);
              k.version = pos.version;
              k.index = sg.index;
              k.position = pos;
            }
            if (k.count) {
              k.used = true;
              k.mesh.material = clipMaterial(mat, data);
              k.mesh.matrixWorld.copy(src.matrixWorld);
              k.mesh.renderOrder = src.renderOrder;
              k.mesh.layers.mask = src.layers.mask;
              // A source that sets its own uniforms per draw (a level's characters: per-actor lights, the shared
              // uniforms object of an instanced material) sets them for its fans too.
              k.mesh.onBeforeRender = src.onBeforeRender;
            }
          }
        }
      }
      for (const c of o.children) walk(c);
    };
    walk(scene);
    for (const [src, k] of companions) {
      k.mesh.visible = k.used;
      k.idle = k.used ? 0 : k.idle + 1;
      // A mesh that left the scene, or was not drawn for a long time: free its fans (they are made again when needed).
      if (!k.used && (!src.parent || k.idle > 600)) {
        group.remove(k.mesh);
        k.geometry.dispose();
        companions.delete(src);
      }
    }
  };

  const before = scene.onBeforeRender;
  // (for a Scene the renderer passes itself, the scene, the camera and the render target)
  scene.onBeforeRender = function (...args: Parameters<THREE.Scene['onBeforeRender']>) {
    before.apply(this, args);
    update(args[2]);
  };
  const api: N64Clip = {
    enabled: true,
    stats,
    dispose() {
      scene.onBeforeRender = before;
      for (const m of seen) m.uniforms.uN64Clip.value = 0;
      seen.clear();
      for (const k of companions.values()) k.geometry.dispose();
      companions.clear();
      scene.remove(group);
    },
  };
  return api;
}
