// From the captures of tools/fidelity (frame buffer, Z buffer, RDRAM) to what the comparison needs: for
// each scene of the scenes file, the reference image and its mask, and the explorer scenes to render with
// the camera and the state that the capture's display list gave the RSP.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { RENDER_MODE_TABLES } from '../../src/gen/rendermodes.ts';
import { cosf, sinf } from '../../src/runtime/gamemath.ts';
import { readMtx } from '../../src/n64/dl.ts';
import { GM } from '../../src/n64/gbi.ts';
import { walkFrame, type Draw, type FrameState, type FrameWalk } from './framedl.ts';
import type { SceneSpec } from './harness.ts';
import { frameBuffer, zBuffer, type Image } from './lib.ts';

/** One entry of captures.json (tools/fidelity/fidrun.py). */
export interface Capture {
  name: string;
  /** Game frames since the boot of the test ROM, which starts in the level (fidelity.c: one per actor_updateAll). */
  gameFrame?: number;
  level: number;
  width: number;
  height: number;
  displayList: number;
  displayListEnd: number;
  flags: number;
  layers: number;
  camera: { eye: number[]; at: number[] } | null;
  player?: { addr: number };
  focus: null | { addr: number; slot: number; characterType: number; boneMatrices: number; hiddenParts: number; alpha: number; pos: number[] };
  error?: string;
}

/** A scene of the scenes file: which captures it compares with which explorer asset. */
export interface SceneDef {
  id: string;
  kind: 'level' | 'actor';
  run: string;
  /** level: the capture with only the level mesh and the sky. actor: the capture with the actor. */
  capture: string;
  /** level: the capture of the full frame (optional). actor: the capture without the actor. */
  other?: string;
  note?: string;
}

/** The lights of a draw, decoded. src: docs/formats/runtime.md ("The light record and the lighting formula") */
export interface GameLights {
  /** 0-255. */
  ambient: number[];
  directional: { colour: number[]; direction: number[] };
  /** Point lights: colour 0-255, position (s16, the space of the microcode's light table), radius byte. */
  points: { colour: number[]; position: number[]; radius: number; direction: number[] }[];
}

export function gameLights(st: FrameState): GameLights {
  // The table: look-at vectors at 0x00 and 0x30, point lights from 0x60, then the directional light, then the
  // ambient. G_MW_NUMLIGHT holds (point lights) * 0x30 + 0x30.
  const n = Math.max(0, st.numLight / 0x30 - 1);
  const at = (o: number) => st.lights.find((l) => l.offset === o)?.bytes;
  const s8 = (v: number) => (v << 24) >> 24;
  const s16 = (b: number[], o: number) => ((b[o] << 24) >> 16) | b[o + 1];
  const points: GameLights['points'] = [];
  for (let i = 0; i < n; i++) {
    const b = at(0x60 + i * 0x30);
    if (!b || b.length < 0x30) continue;
    points.push({ colour: [b[0], b[1], b[2]], direction: [s8(b[8]), s8(b[9]), s8(b[10])], radius: b[12], position: [s16(b, 0x20), s16(b, 0x22), s16(b, 0x24)] });
  }
  const d = at(0x60 + n * 0x30);
  const a = at(0x60 + (n + 1) * 0x30);
  return {
    ambient: a ? [a[0], a[1], a[2]] : [255, 255, 255],
    directional: d ? { colour: [d[0], d[1], d[2]], direction: [s8(d[8]), s8(d[9]), s8(d[10])] } : { colour: [0, 0, 0], direction: [0, 0, 127] },
    points,
  };
}

/** The name of the render mode table at `addr` in RDRAM (24 gsDPSetOtherMode + gsSPEndDisplayList pairs), if it is a known one. */
export function renderModeTableAt(ram: Uint8Array, addr: number): string | undefined {
  const u32 = (o: number) => ((ram[o] << 24) | (ram[o + 1] << 16) | (ram[o + 2] << 8) | ram[o + 3]) >>> 0;
  for (const [name, t] of Object.entries(RENDER_MODE_TABLES)) {
    let ok = true;
    for (let k = 0; k < t.length && ok; k++) ok = (u32(addr + k * 16) & 0xffffff) === t[k][0] && u32(addr + k * 16 + 4) === t[k][1];
    if (ok) return name;
  }
  return undefined;
}

export interface SceneJob {
  def: SceneDef;
  width: number;
  height: number;
  /** The game frame to compare with, and the pixels of it that the explorer asset should cover. */
  reference: Image;
  mask: Uint8Array;
  /** level: the full frame, when the scene has one. */
  full?: Image;
  /** Explorer renders, by variant name. */
  variants: Record<string, SceneSpec>;
  /** What the capture's display list said (numbers only), for the report. */
  info: Record<string, unknown>;
}

function loadCapture(dir: string, c: Capture, frameStep?: number): { ram: Uint8Array; fb: Image; z: Uint16Array; walk: FrameWalk } {
  const ram = new Uint8Array(readFileSync(join(dir, `${c.name}.ram.bin`)));
  const fb = frameBuffer(new Uint8Array(readFileSync(join(dir, `${c.name}.fb.bin`))), c.width, c.height, frameStep);
  const z = zBuffer(new Uint8Array(readFileSync(join(dir, `${c.name}.z.bin`))), c.width, c.height);
  return { ram, fb, z, walk: walkFrame(ram, c.displayList, c.displayListEnd) };
}

const Z_CLEAR = 0xfffc;

/** The test ROM's symbol table (DIR/symbols.txt), by name. */
const symbolCache = new Map<string, Map<string, number>>();
function symbols(capturesDir: string): Map<string, number> {
  let m = symbolCache.get(capturesDir);
  if (!m) {
    m = new Map();
    for (const line of readFileSync(join(capturesDir, 'symbols.txt'), 'utf8').split('\n')) {
      const [addr, , name] = line.split(' ');
      if (name) m.set(name, parseInt(addr, 16));
    }
    symbolCache.set(capturesDir, m);
  }
  return m;
}

/**
 * The direction of player 0's directional light as light_easePlayerLight puts it at rest for the game's own camera:
 * Camera.CameraPitch (0x388) and Camera.TrueCameraAngle (0x380) of camera_global_Cameras[0] (a pointer), in degrees,
 * as the s8 vector (sin yaw cos pitch, -sin pitch, cos yaw cos pitch) * 127, truncated. The capture code moves the view matrix, not
 * these fields, so this is the light the game gives an actor in the capture (eased 3 % a frame: a camera that turned
 * just before the capture leaves gPlayerLightDirs behind it, which `eased` gives for comparison).
 * src: src/game/Lighting/PlayerLight/playerlight.c:light_easePlayerLight, include/structs.h:Camera
 */
export function gameLightDir(capturesDir: string, ram: Uint8Array): { dir: number[]; pitch: number; yaw: number; eased: number[] } {
  const sym = symbols(capturesDir);
  const at = (name: string) => {
    const a = sym.get(name);
    if (a === undefined) throw new Error(`no symbol ${name} in symbols.txt`);
    return a & 0x7fffff;
  };
  const dv = new DataView(ram.buffer, ram.byteOffset, ram.byteLength);
  const cam = dv.getUint32(at('camera_global_Cameras')) & 0x7fffff;
  let pitch = dv.getFloat32(cam + 0x388);
  const yaw = dv.getFloat32(cam + 0x380);
  if (pitch < 0) pitch += 360;
  else if (pitch >= 360) pitch -= 360;
  if (pitch > 180) pitch -= 360;
  // (sinf and cosf of libultra; the s8 store of gPlayerLightDirs truncates x * 127)
  const f = Math.fround;
  const d2r = f(0.01745329238);
  const p = f(pitch * d2r);
  const y = f(yaw * d2r);
  const horiz = cosf(p);
  const s8 = (v: number) => (Math.trunc(f(v * 127)) << 24) >> 24;
  const dir = [s8(f(sinf(y) * horiz)), s8(-sinf(p)), s8(f(cosf(y) * horiz))].map((v) => v / 127);
  const l = at('gPlayerLightDirs');
  return { dir, pitch, yaw, eased: [dv.getInt8(l) / 127, dv.getInt8(l + 1) / 127, dv.getInt8(l + 2) / 127] };
}
const unit = (c: number[]) => c.map((x) => x / 255);

/**
 * The capture's lights as the harness takes them. An actor's point lights carry the direction from the
 * actor to the light (light_fillGfxLight with flags & 2); the lights of the world have (0, 0, 127) there.
 * The microcode uses the direction only under geometry mode bit 0x400000 (docs/formats/gfx-ucode.md, rule 4).
 */
function specLights(l: GameLights): NonNullable<SceneSpec['lights']> {
  return {
    ambient: unit(l.ambient),
    directional: unit(l.directional.colour),
    direction: l.directional.direction,
    points: l.points.map((p) => ({ color: unit(p.colour), position: p.position, radius: p.radius, direction: p.direction })),
  };
}

/** The game draws nothing outside the scissor rectangle (the frame buffer keeps old pixels there). */
const inScissor = (st: FrameState, x: number, y: number) => !st.scissor || (x >= st.scissor.ulx && x < st.scissor.lrx && y >= st.scissor.uly && y < st.scissor.lry);

/** The draws of the world: those whose projection was built as "load P, multiply V" (view_emitRspSetup). */
const worldDraws = (w: FrameWalk): Draw[] => w.draws.filter((d) => d.state.view);

function baseSpec(c: Capture, st: FrameState, ss: number): Omit<SceneSpec, 'asset'> {
  return {
    width: c.width,
    height: c.height,
    ss,
    proj: st.projLoad,
    view: st.view!,
    viewport: st.viewport!,
    scissor: st.scissor ?? undefined,
  };
}

const stateInfo = (st: FrameState) => ({
  geometryMode: st.geometryMode,
  fog: { mul: st.fogMul, offset: st.fogOffset, colour: st.fog },
  prim: st.prim,
  env: st.env,
  convert: st.convert,
  primLod: st.primLod,
  lights: gameLights(st),
  ucode: st.ucode,
});

/** The state render again with plain bilinear and with nearest texel sampling, to show what the texture filter contributes. */
function addFilterVariants(job: SceneJob) {
  job.variants['state-bilinear'] = { ...job.variants.state, filter: 'bilinear' };
  job.variants['state-nearest'] = { ...job.variants.state, filter: 'nearest' };
}

/**
 * The clock of the 'view' render: the capture's game frame count, or 0 with FIDELITY_VIEW_CLOCK=0 (to tell what the
 * clock alone changes).
 */
const viewClock = (c: Capture) => (process.env.FIDELITY_VIEW_CLOCK === '0' ? 0 : (c.gameFrame ?? 0));

/** `frameStep`: the value of one 5-bit step of the game frame (default: lib.ts:FRAME_STEP). */
export function buildScene(capturesDir: string, def: SceneDef, ss: number, frameStep?: number): SceneJob {
  const dir = join(capturesDir, 'runs', def.run);
  const caps: Capture[] = JSON.parse(readFileSync(join(dir, 'captures.json'), 'utf8'));
  const find = (name: string) => {
    const c = caps.find((x) => x.name === name);
    if (!c || c.error) throw new Error(`scene ${def.id}: no capture ${name} in run ${def.run}${c?.error ? ` (${c.error})` : ''}`);
    return c;
  };
  const cap = find(def.capture);
  const main = loadCapture(dir, cap, frameStep);
  const n = cap.width * cap.height;
  const mask = new Uint8Array(n);

  if (def.kind === 'level') {
    // The level mesh: the world draw with the most triangles (the culled copy of level display list 0).
    const world = worldDraws(main.walk);
    if (!world.length) throw new Error(`scene ${def.id}: the frame has no world draw`);
    const level = world.reduce((a, b) => (b.triangles > a.triangles ? b : a));
    const st = level.state;
    for (let i = 0; i < n; i++) mask[i] = main.z[i] < Z_CLEAR && inScissor(st, i % cap.width, Math.floor(i / cap.width)) ? 1 : 0;
    const base = { asset: `t/4/${cap.level}`, ...baseSpec(cap, st, ss) };
    const lights = gameLights(st);
    const job: SceneJob = {
      def,
      width: cap.width,
      height: cap.height,
      reference: main.fb,
      mask,
      variants: {
        // what the level geometry view shows, from the capture's camera, with its clock at the capture's frame count
        view: { ...base, clock: { frames: viewClock(cap) } },
        // with the state of the capture: its ambient and point lights, its prim, env and fog colours. (The
        // geometry mode at entry, G_LIGHTING on, is the view's own: formats/model/common.ts:LEVEL_STATE.)
        state: {
          ...base,
          lights: specLights(lights),
          fog: { multiplier: st.fogMul, offset: st.fogOffset },
          colours: { prim: st.prim, env: st.env, fog: st.fog },
          // The level clock: the harness takes the tick count at which the level's texture scrolls give the tile
          // sizes of this frame, nearest to the game frames counted (two ticks each at 30 frames a second).
          clock: { frames: cap.gameFrame ?? 0, tileSizes: main.walk.tileSizeCmds.map((c) => c.slice(1)) },
        },
      },
      info: { level: cap.level, gameFrame: cap.gameFrame, triangles: main.walk.triangles, worldDraws: world.length, ...stateInfo(st) },
    };
    addFilterVariants(job);
    if (def.other) job.full = loadCapture(dir, find(def.other), frameStep).fb;
    return job;
  }

  // An actor: the draws that have the actor's bone matrices on segment 3.
  if (!cap.focus) throw new Error(`scene ${def.id}: capture ${cap.name} has no focus actor`);
  const seg3 = cap.focus.boneMatrices & 0x7fffff;
  const draws = worldDraws(main.walk).filter((d) => d.state.segments[3] === seg3);
  if (!draws.length) throw new Error(`scene ${def.id}: no draw uses the actor's bone matrices`);
  // (a leftover binding of segment 3 can reach later draws: the model's own draw has the most triangles)
  const st = draws.reduce((a, b) => (b.triangles > a.triangles ? b : a)).state;
  if (!def.other) throw new Error(`scene ${def.id}: an actor scene needs the capture without the actor`);
  const off = loadCapture(dir, find(def.other), frameStep);
  // The actor's pixels: where the frame with the actor is clearly nearer than the frame without it. (A colour
  // difference is no good sign: lights that flicker change the whole frame between the two captures. And the
  // camera can move a little between them, which moves every depth by a few steps.)
  for (let i = 0; i < n; i++) {
    // (the top 14 bits of a Z buffer word are the depth; a lower word is nearer)
    mask[i] = (main.z[i] >> 2) + 8 < off.z[i] >> 2 && inScissor(st, i % cap.width, Math.floor(i / cap.width)) ? 1 : 0;
  }
  const pose: number[][] = [];
  for (let k = 0; k < 64; k++) pose.push(readMtx(main.ram, seg3 + k * 0x40));
  const parts: number[] = [];
  for (let k = 0; k < 32; k++) if (!(cap.focus.hiddenParts & (1 << k))) parts.push(k);
  const base = { asset: `t/1/${cap.focus.characterType}`, ...baseSpec(cap, st, ss), pose, parts };
  const lights = gameLights(st);
  const table = renderModeTableAt(main.ram, st.segments[8]);
  const light = gameLightDir(capturesDir, main.ram);
  const job: SceneJob = {
    def,
    width: cap.width,
    height: cap.height,
    reference: main.fb,
    mask,
    full: off.fb,
    variants: {
      // the model view's state, in the capture's pose
      view: base,
      // lit as the assembled level lights the character's placement (formats/level/lights3d.ts), at the capture's clock,
      // with the directional light from the game's own camera at rest (FIDELITY_LIGHT_DIR=view: from the capture's
      // camera; =eased: gPlayerLightDirs of the capture, the eased state, to tell what the easing leaves)
      level: {
        ...base,
        clock: { frames: viewClock(cap) },
        placement: {
          level: cap.level, type: cap.focus.characterType, pos: cap.focus.pos, player: cap.focus.addr === cap.player?.addr,
          lightDir: process.env.FIDELITY_LIGHT_DIR === 'view' ? undefined : process.env.FIDELITY_LIGHT_DIR === 'eased' ? light.eased : light.dir,
        },
      },
      state: {
        ...base,
        renderModeTable: table,
        // actor_emitModel sets or clears G_LIGHTING and bit 0x400000 by the actor's light mode
        geometryModeSet: { mask: GM.LIGHTING | GM.RARE_400000, value: st.geometryMode },
        lights: specLights(lights),
        fog: { multiplier: st.fogMul, offset: st.fogOffset },
        colours: { prim: st.prim, env: st.env, fog: st.fog },
      },
    },
    info: {
      level: cap.level,
      characterType: cap.focus.characterType,
      hiddenParts: cap.focus.hiddenParts,
      triangles: draws.reduce((s, d) => s + d.triangles, 0),
      renderModeTable: table ?? 'unknown',
      segments: { 6: st.segments[6], 7: st.segments[7], 10: st.segments[10], 11: st.segments[11] },
      tileSizes: { 4: st.tileSizes[4], 5: st.tileSizes[5] },
      // the camera fields light_easePlayerLight reads, the light direction at rest for them and gPlayerLightDirs[0]
      gameCamera: { pitch: light.pitch, yaw: light.yaw, lightDir: light.dir, eased: light.eased },
      ...stateInfo(st),
    },
  };
  addFilterVariants(job);
  return job;
}
