// Takes what a model decoder hands to runDisplayLists and replays it on the microcode the game would
// use for that draw. Shared by scripts/gfx-ucode.ts and test/gfxucode.test.ts.

import type { Asset } from '../core/asset.ts';
import type { Explorer } from '../core/explorer.ts';
import { FORMATS } from '../formats/index.ts';
import { runRecorder, type RunOptions } from '../formats/model/common.ts';
import type { DlInitialState, DlResult, Segment } from '../n64/dl.ts';
import { GM } from '../n64/gbi.ts';
import { lightingVariant, type LightingVariant } from '../n64/vertexlight.ts';
import type { GfxMachine } from './machine.ts';
import { REPLAY_LOOKAT, replay, type ReplayLights, type ReplayList, type ReplayResult } from './replay.ts';

/** Consecutive display lists of one decoder run that the game draws the same way. */
export interface RunPart {
  /** 'character', 'attachment', 'world object', 'effect model', 'swarm model', 'level mesh', 'level object'. */
  kind: string;
  /** gUcodeRomTable index of the microcode that draws it. */
  ucode: number;
  segments: (Segment | undefined)[];
  initial: DlInitialState;
  lists: ReplayList[];
}

export interface RecordedRun {
  asset: Asset;
  opts: RunOptions;
  parts: RunPart[];
}

/** Decodes an asset and returns the display-list runs its decoder made, split by how the game draws them. */
export async function recordRuns(ex: Explorer, asset: Asset): Promise<RecordedRun[]> {
  const f = FORMATS.find((m) => m.id === asset.format);
  if (!f) throw new Error(`no format module ${asset.format}`);
  const seen: RunOptions[] = [];
  runRecorder.fn = (o) => seen.push(o);
  try {
    // The module directly, not ex.decode(): a cached result would make no run.
    await f.decode(ex.unpacked(asset), asset, ex);
  } finally {
    runRecorder.fn = undefined;
  }
  return seen.map((opts) => ({ asset, opts, parts: splitRun(asset, opts) }));
}

function splitRun(asset: Asset, opts: RunOptions): RunPart[] {
  const kindOf = (index: number): string => {
    switch (asset.format) {
      case 'model':
        return 'character';
      case 'attachmodel':
        return 'attachment';
      case 'swarmmodel':
        return 'swarm model';
      case 'levelmodels':
        // src: src/game/Level/LevelModels/levelmodels.c:level_loadModels (models 0-3 are gLevelDisplayLists)
        return index < 4 ? 'level mesh' : 'level object';
      default:
        return asset.bank === 0x03 ? 'world object' : 'effect model';
    }
  };
  const parts: RunPart[] = [];
  const segs = opts.segments.slice();
  let initial = opts.initial;
  for (const l of opts.lists) {
    const kind = kindOf(l.index);
    if (l.initial) initial = l.initial;
    // The decoder names the microcode in the state it gives the list (runtime/level.ts:levelUcodes).
    const ucode = initial.ucode ?? 0;
    let part = parts[parts.length - 1];
    if (!part || part.kind !== kind || part.ucode !== ucode) {
      // A new part starts with the segment table and the initial state as they are at this point.
      parts.push((part = { kind, ucode, segments: segs.slice(), initial, lists: [] }));
      part.lists.push({ ...l, reset: true });
    } else part.lists.push(l);
    for (const [n, s] of Object.entries(l.segments ?? {})) segs[Number(n)] = s;
  }
  return parts;
}

export type SweepLights = 'test' | 'white' | 'points';

/**
 * Light sets for a replay.
 * - white: light_reset, the game's default (white ambient, no directional light).
 * - test: a coloured ambient and a coloured directional light from an oblique direction, so that every
 *   term of the lighting shows in the result.
 * - points: the same with two point lights near the model (their strength depends on the distance).
 */
export const SWEEP_LIGHTS: Record<SweepLights, (mesh: DlResult) => ReplayLights> = {
  white: () => ({ ambient: [255, 255, 255], directional: { col: [0, 0, 0], dir: [0, 0, 127] }, points: [], lookAt: REPLAY_LOOKAT }),
  test: () => ({ ambient: [96, 120, 144], directional: { col: [150, 130, 100], dir: [50, 90, 70] }, points: [], lookAt: REPLAY_LOOKAT }),
  points: (mesh) => {
    const lo = [Infinity, Infinity, Infinity];
    const hi = [-Infinity, -Infinity, -Infinity];
    for (let i = 0; i < mesh.positions.length; i++) {
      const a = i % 3;
      if (mesh.positions[i] < lo[a]) lo[a] = mesh.positions[i];
      if (mesh.positions[i] > hi[a]) hi[a] = mesh.positions[i];
    }
    if (!Number.isFinite(lo[0])) lo.fill(0), hi.fill(0);
    const c = [0, 1, 2].map((a) => (lo[a] + hi[a]) / 2);
    const size = Math.max(8, Math.hypot(hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]));
    // Full strength within sqrt(radius * 2048) units: about a third of the model's size.
    const radius = Math.max(1, Math.min(255, Math.round((size * size) / 9 / 2048)));
    const at = (x: number, y: number, z: number): [number, number, number] => [Math.round(c[0] + x * size), Math.round(c[1] + y * size), Math.round(c[2] + z * size)];
    return {
      ambient: [60, 70, 80],
      directional: { col: [90, 80, 70], dir: [50, 90, 70] },
      points: [
        { col: [255, 200, 120], dir: [80, 60, 75], radius, pos: at(0.45, 0.3, 0.4) },
        { col: [60, 140, 255], dir: [-90, 40, -80], radius, pos: at(-0.5, 0.1, -0.35) },
      ],
      lookAt: REPLAY_LOOKAT,
    };
  },
};

/** Replays one part of a decoder run. */
export function replayRun(
  machine: GfxMachine,
  run: RecordedRun,
  part: RunPart,
  lights: (mesh: DlResult) => ReplayLights,
  o: { cull?: boolean; ucode?: number; bs?: boolean; before?: boolean } = {},
): { result: ReplayResult; lights: ReplayLights; variant: LightingVariant } {
  void run;
  // `bs`: the microcodes of a level with LevelHeader.ucode 1 (the odd table entries).
  const ucode = o.ucode ?? (o.bs ? part.ucode | 1 : part.ucode);
  // `before`: the viewer entered the level meshes unlit before the entry state was read from the C.
  const viewerInitial = o.before && part.kind === 'level mesh' ? (i: DlInitialState): DlInitialState => ({ ...i, geometryMode: (i.geometryMode ?? 0) & ~GM.LIGHTING }) : undefined;
  const result = replay(machine, { segments: part.segments, initial: part.initial, lists: part.lists, ucode, lights, cull: o.cull, viewerInitial });
  return { result, lights: result.lights, variant: lightingVariant(ucode) };
}
