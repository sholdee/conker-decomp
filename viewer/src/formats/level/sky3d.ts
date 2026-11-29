// The sky of a level scene as a three.js scene of its own, drawn before the level with a camera that has the view's
// rotation and no translation (the game draws the sky with a rotation-only matrix: env_buildCameraRotation).
//
// src: src/game/Env/Sky/sky.c:env_drawSkybox, env_drawSkyFace (mode 4), src/game/Env/SkyGradient/skygradient.c (mode 2),
//      src/game/Screen/StarSky/starsky.c:screen_drawStarSky (mode 1), sky.c:env_drawBackgroundFill (mode 0)

import * as THREE from 'three';
import { skyExtent, skyRows, SKY_TILE } from './env.ts';
import type { SkyInfo } from './types.ts';

/** gSkyFaces: two opposite corners per face (the axis whose coordinates match is the face's plane). */
const SKY_FACES = [
  [-180, 180, -180, 180, -180, -180],
  [-180, 180, -180, -180, -180, 180],
  [-180, 180, 180, 180, -180, 180],
  [180, 180, -180, 180, -180, 180],
  [-180, 180, 180, 180, 180, -180],
  [-180, -180, 180, 180, -180, -180],
];

export interface SkyPass {
  scene: THREE.Scene;
  camera: THREE.PerspectiveCamera;
  /** Clear colour (0-1) behind the sky, or null to clear with the viewer's background. */
  clear: THREE.Color | null;
  /** Follows the view: copies the camera rotation and updates what depends on it. */
  update(cam: THREE.Camera, eye: THREE.Vector3): void;
  dispose(): void;
}

/**
 * env_drawSkyFace's quads of one face (60 x 30 units, x 8 in the vertex coordinates), ordered by row so that a draw
 * range shows the first rows. Texture coordinates follow the vertex order of the C: tc (0.5, 0.5) at (u, v - 30),
 * (60.5, 0.5) at (u + 60, v - 30), (60.5, 30.5) at (u + 60, v), (0.5, 30.5) at (u, v).
 */
function faceGeometry(face: number): THREE.BufferGeometry {
  const [fx0, fy0, fz0, fx1] = SKY_FACES[face];
  const axis = fx0 === fx1 ? 'x' : SKY_FACES[face][1] === SKY_FACES[face][4] ? 'y' : 'z';
  const x = fx0 * 8, y = fy0 * 8, z = fz0 * 8;
  const startU = axis === 'x' ? z : x;
  const startV = axis === 'y' ? z : y;
  const tw = 60 * 8, th = 30 * 8;
  const pos: number[] = [];
  const uv: number[] = [];
  const idx: number[] = [];
  const W = SKY_TILE.w * SKY_TILE.cols, H = SKY_TILE.h * SKY_TILE.rows;
  for (let row = 0; row < SKY_TILE.rows; row++) {
    const curV = startV - th * (row + 1);
    for (let col = 0; col < SKY_TILE.cols; col++) {
      const u = startU + tw * col;
      // (u0, v0) bottom-left .. as env_drawSkyFace's x0..x3 for each axis
      let q: [number, number, number][];
      const ext = axis === 'y' && (col === 0 || col === SKY_TILE.cols - 1) ? 3 : 0;
      if (axis === 'x') q = [[x, curV, u], [x, curV + th, u + tw], [x, curV, u + tw], [x, curV + th, u]];
      else if (axis === 'y') q = [[u - ext, y, curV - ext], [u + tw + ext, y, curV + th + ext], [u + tw + ext, y, curV - ext], [u - ext, y, curV + th + ext]];
      else q = [[u, curV, z], [u + tw, curV + th, z], [u + tw, curV, z], [u, curV + th, z]];
      // quad[0] = 0, quad[1] = 2, quad[2] = 1, quad[3] = 3 (sky.c), with (s, t) in texels
      const st: [number, number][] = [[0.5, 0.5], [60.5, 30.5], [60.5, 0.5], [0.5, 30.5]];
      const order = [0, 2, 1, 3];
      const base = pos.length / 3;
      for (const k of order) {
        pos.push(...q[k]);
        uv.push((col * SKY_TILE.w + st[k][0]) / W, (row * SKY_TILE.h + st[k][1]) / H);
      }
      // gSP1Triangle(i + 2, i, i + 1), gSP1Triangle(i + 3, i, i + 2)
      idx.push(base + 2, base, base + 1, base + 3, base, base + 2);
    }
  }
  const g = new THREE.BufferGeometry();
  g.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
  g.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
  g.setIndex(idx);
  return g;
}

const GRADIENT_VERT = `
out vec2 vNdc;
void main() {
  vNdc = position.xy;
  gl_Position = vec4(position.xy, 0.0, 1.0);
}`;
// The game's quad spans y = -1750..1750 at view z = -1000 (collision_initMapBackground) and its t window runs from
// row `top` to row `bottom + 255` (+ pitch * 81 / 32 rows, env_drawSkyGradient). Per pixel: the view-space height of
// the ray where it meets that plane gives the row; the camera pitch is the game's 360 - CameraPitch, wrapped.
const GRADIENT_FRAG = `
precision highp float;
in vec2 vNdc;
uniform mat4 uInvProj;
uniform float uTop;
uniform float uBottom;
uniform float uPitchRows;
uniform sampler2D uGradient;
out vec4 fragColor;
void main() {
  vec4 p = uInvProj * vec4(vNdc, 1.0, 1.0);
  vec3 d = p.xyz / p.w;
  float yq = 1000.0 * d.y / max(1e-4, -d.z);
  float row = uTop + (1750.0 - yq) / 3500.0 * (uBottom + 255.0 - uTop) + uPitchRows;
  float r = clamp(row, 0.0, 255.0);
  fragColor = vec4(texture(uGradient, vec2(0.5, (r + 0.5) / 256.0)).rgb, 1.0);
}`;

export function buildSky(sky: SkyInfo, level: number): SkyPass {
  const scene = new THREE.Scene();
  const camera = new THREE.PerspectiveCamera(40, 1, 1, 1e5);
  const disposers: (() => void)[] = [];
  let clear: THREE.Color | null = null;
  let update: SkyPass['update'] = () => {};
  const rgb = (c: [number, number, number]) => new THREE.Color(c[0] / 255, c[1] / 255, c[2] / 255);

  if (sky.mode === 0 || sky.mode === 3) clear = rgb(sky.colour);
  else if (sky.mode === 1) {
    clear = new THREE.Color(0, 0, 0);
    const g = new THREE.BufferGeometry();
    g.setAttribute('position', new THREE.BufferAttribute(sky.stars.map((x) => x * 40), 3));
    const col = new Float32Array(sky.brightness.length * 3);
    sky.brightness.forEach((b, i) => col.fill(b / 255, i * 3, i * 3 + 3));
    g.setAttribute('color', new THREE.BufferAttribute(col, 3));
    const m = new THREE.PointsMaterial({ size: 1.5, sizeAttenuation: false, vertexColors: true, depthTest: false, depthWrite: false });
    scene.add(new THREE.Points(g, m));
    disposers.push(() => (g.dispose(), m.dispose()));
  } else if (sky.mode === 2) {
    const data = new Uint8Array(256 * 4);
    for (let i = 0; i < 256; i++) data.set([sky.gradient[i * 3], sky.gradient[i * 3 + 1], sky.gradient[i * 3 + 2], 255], i * 4);
    const tex = new THREE.DataTexture(data, 1, 256, THREE.RGBAFormat);
    tex.magFilter = tex.minFilter = THREE.LinearFilter;
    tex.colorSpace = THREE.NoColorSpace;
    tex.needsUpdate = true;
    const mat = new THREE.ShaderMaterial({
      glslVersion: THREE.GLSL3,
      vertexShader: GRADIENT_VERT,
      fragmentShader: GRADIENT_FRAG,
      depthTest: false,
      depthWrite: false,
      uniforms: { uInvProj: { value: new THREE.Matrix4() }, uTop: { value: sky.top }, uBottom: { value: sky.bottom }, uPitchRows: { value: 0 }, uGradient: { value: tex } },
    });
    const quad = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), mat);
    quad.frustumCulled = false;
    scene.add(quad);
    const dir = new THREE.Vector3();
    update = (cam) => {
      const pc = cam as THREE.PerspectiveCamera;
      mat.uniforms.uInvProj.value.copy(pc.projectionMatrixInverse);
      cam.getWorldDirection(dir);
      // The game's pitch argument is 360 - CameraPitch (wrapped): looking up gives a negative pitch, fewer rows.
      const up = THREE.MathUtils.radToDeg(Math.asin(Math.max(-1, Math.min(1, dir.y))));
      mat.uniforms.uPitchRows.value = (-up * 81) / 32;
    };
    disposers.push(() => (tex.dispose(), mat.dispose(), quad.geometry.dispose()));
  } else if (sky.mode === 4) {
    clear = new THREE.Color(0, 0, 0);
    const root = new THREE.Group();
    // LEVEL_W3_HORROR_INTRO: env_drawSkybox subtracts 119 degrees from the yaw (the sky turns with it).
    root.rotation.y = THREE.MathUtils.degToRad(-sky.yawOffset);
    scene.add(root);
    const faces: { mesh: THREE.Mesh; face: number }[] = [];
    for (const f of sky.faces) {
      if (sky.topOnly && f.face !== 4) continue;
      const tex = new THREE.DataTexture(f.rgba, f.width, f.height, THREE.RGBAFormat);
      tex.magFilter = tex.minFilter = THREE.LinearFilter;
      tex.colorSpace = THREE.NoColorSpace;
      tex.needsUpdate = true;
      const mat = new THREE.MeshBasicMaterial({ map: tex, color: sky.tint ? rgb(sky.tint) : 0xffffff, side: THREE.DoubleSide, depthTest: false, depthWrite: false });
      const mesh = new THREE.Mesh(faceGeometry(f.face), mat);
      mesh.frustumCulled = false;
      root.add(mesh);
      faces.push({ mesh, face: f.face });
      disposers.push(() => (tex.dispose(), mat.dispose(), mesh.geometry.dispose()));
    }
    const dir = new THREE.Vector3();
    update = (cam, eye) => {
      cam.getWorldDirection(dir);
      const up = THREE.MathUtils.radToDeg(Math.asin(Math.max(-1, Math.min(1, dir.y))));
      // env_getSkyExtent with the game's pitch (360 - CameraPitch: negative when looking up).
      const extent = Math.max(0, skyExtent(level, eye.x, eye.y, eye.z, -up));
      const rows = skyRows(extent);
      for (const { mesh, face } of faces) {
        // Faces 0-3 and the bottom face (texSet 0) are cut at the extent; the bottom shows only from an extent of 300.
        const n = face === 4 ? SKY_TILE.rows : face === 5 && extent < 300 ? 0 : rows;
        mesh.geometry.setDrawRange(0, n * SKY_TILE.cols * 6);
      }
    };
  }
  return {
    scene,
    camera,
    clear,
    update(cam, eye) {
      const c = cam as THREE.PerspectiveCamera;
      camera.quaternion.copy(c.quaternion);
      camera.position.set(0, 0, 0);
      if (c.isPerspectiveCamera) {
        camera.fov = c.fov;
        camera.aspect = c.aspect;
      }
      camera.updateProjectionMatrix();
      camera.updateMatrixWorld(true);
      update(camera, eye);
    },
    dispose() {
      for (const d of disposers) d();
    },
  };
}
