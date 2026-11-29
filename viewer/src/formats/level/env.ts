// Level-wide state the environment code sets at load: the fog (and with it the near and far planes), the sky of each
// sky mode and how much of a skybox shows. Pure: no DOM; the sky images are built in the worker.
//
// src: src/game/Env/Fog/fog.c:env_initFog, env_blendFog (gFogPresets, generated into src/gen/levelscene.ts)
// src: src/game/View/Projection/projection.c:view_initDefaultProjection (gDefaultNear/Far = gFogNear/Far)
// src: src/game/Collision/MapBackground/mapbackground.c:collision_initMapBackground (gBackgroundColour, the gradient)
// src: src/game/Env/Sky/sky.c:env_drawSky, env_getSkyExtent, env_drawSkybox, env_drawSkyFace, env_initStars
// src: src/game/Env/SkyGradient/skygradient.c:env_drawSkyGradient

import { FMT, SIZ, decodePalette, decodeTexels } from '../../n64/texels.ts';
import { FOG_PRESETS } from '../../gen/levelscene.ts';
import { LEVEL_ID } from '../../gen/names.ts';
import { GameRandom } from '../../runtime/random.ts';
import type { LevelHeader } from '../leveldata/structs.ts';
import type { SkyData } from '../leveldata/sky.ts';
import type { FogState, SkyFaceImage, SkyInfo } from './types.ts';

const levelId = (name: string): number => {
  for (const [k, v] of Object.entries(LEVEL_ID)) if (v === name) return Number(k);
  return -1;
};
const L = (name: string) => levelId(name);

/** env_initFog then env_blendFog(p, p, level, 0, -1): the fog globals at load. */
export function levelFog(h: LevelHeader): FogState {
  // src: fog.c:env_initFog (preset 0 from the header; unk40 becomes 100 when it and unk3C are both 0)
  const row0 = {
    colour: [...h.fogColour] as [number, number, number, number],
    fogStart: h.fogStart,
    fogEnd: h.fogEnd,
    nearPlane: h.nearPlane,
    farPlane: h.farPlane,
  };
  const preset = h.fogPreset;
  const p = preset >= 0 && preset < FOG_PRESETS.length && preset !== 0 ? FOG_PRESETS[preset] : row0;
  // src: fog.c:env_blendFog: a plane of -1 takes the level header's
  const near = p.nearPlane === -1 ? h.nearPlane : p.nearPlane;
  const far = p.farPlane === -1 ? h.farPlane : p.farPlane;
  const known = preset === -1 || (preset >= 0 && preset < FOG_PRESETS.length);
  return {
    preset,
    colour: [...p.colour] as [number, number, number, number],
    near,
    far,
    start: p.fogStart & 0xffff,
    end: p.fogEnd & 0xffff,
    onActors: h.fogEnd !== 0,
    note: known
      ? `${preset === -1 ? 'no fog preset: preset 0 (the header fields)' : `gFogPresets[${preset}]`}; near/far planes ${near}/${far} (view_initDefaultProjection). ${h.fogEnd !== 0 ? 'Actors fade to the fog colour (actor_getFogAlpha).' : 'LevelHeader.fogEnd is 0: actors are not fogged, and no C sets a fog position for the level and world object geometry (G_FOG with no G_MW_FOG)'}`
      : `fog preset ${preset} is past gFogPresets[${FOG_PRESETS.length}]`,
  };
}

/** env_getSkyExtent for the camera at (x, y, z) with the game's pitch: 0 hides the sky, 320 draws all of it. */
export function skyExtent(level: number, x: number, y: number, z: number, pitch: number): number {
  switch (level) {
    case L('LEVEL_THE_WINDMILL'):
    case L('LEVEL_W1_WINDMILL_EXPLODED'):
      return Math.trunc((y * 40) / 1800 + 200);
    case L('LEVEL_W1_DINO_ARENA'):
      return Math.trunc((y * 22) / 1800 + 113);
    case L('LEVEL_W1_BARN_OUTSIDE'):
      return Math.trunc((y * 90) / 1800 + 150);
    case L('LEVEL_W1_BULL_PADDOCK'):
      return y < 1600 && pitch > 26 ? 0 : Math.trunc((y * 51) / 1800 + 134);
    case L('LEVEL_W1_DOG_FISH'):
      return z < -1100 ? 320 : pitch > 20 ? 0 : Math.trunc((y * 54) / 1800 + 167);
    case L('LEVEL_W3_HORROR_INTRO'):
      return 137;
    case L('LEVEL_W3_HAUNTED_HOUSE'):
      return z < -1650 || (x > 3495 && x < 4578 && z < 2960) ? 320 : 0;
    case L('LEVEL_W1_COG_LAND'):
      // The C asks zone_isActorOutsideId(0, 0x18) and (0, 0x2E) first (gameplay state); this is the by-height branch.
      return y < 1218 ? 30 : y < 2000 ? 160 : 320;
    case L('LEVEL_W2_HARBOUR'):
      return y < 1900 ? 270 : 320;
    case L('LEVEL_W2_CANYON'):
      return Math.trunc((y * 34) / 1800 + 130);
    case L('LEVEL_W2_TANK_FACTORY'):
      return 165;
    case L('LEVEL_W5_BANK_ENTRANCE'):
      return 84;
    case L('LEVEL_WMP_MAIN_WAR'):
    case L('LEVEL_WMP_BEACH_WAR'):
      return Math.trunc((y * 53) / 1800 + 139);
  }
  return 320;
}

/** env_drawSkyFace: how many of a side face's 12 rows show for an extent (faces 4 and 5 always show all). */
export const skyRows = (extent: number): number => {
  const e = Math.min(320, Math.max(0, extent));
  return Math.trunc((e * 12 + 319) / 320);
};

export const SKY_MODE_NAMES = ['env_drawBackgroundFill', 'screen_drawStarSky', 'env_drawSkyGradient', 'env_drawMapBackgroundFill', 'env_drawSkybox'];

/** The gradient rows collision_initMapBackground writes for sky mode 2 (four colour bands, chosen by level). */
export function skyGradient(level: number): Uint8Array {
  type Band = { end: number; to: [number, number, number] };
  let from: [number, number, number];
  let bands: Band[];
  switch (level) {
    case L('LEVEL_W1_BULL_PADDOCK'):
    case L('LEVEL_W1_TRAINING'):
    case L('LEVEL_WMP_MAIN_WAR'):
    case L('LEVEL_WMP_BEACH_WAR'):
      from = [0, 0, 0xbf];
      bands = [{ end: 0xa7, to: [0xd0, 0xd5, 0xff] }, { end: 0xb1, to: [0x12, 0x4e, 0x19] }, { end: 0xdd, to: [0, 0xc7, 0] }];
      break;
    case L('LEVEL_WMP_BEACH'):
      from = [0, 0, 0];
      bands = [{ end: 0x85, to: [0, 0, 0x5d] }, { end: 0x9c, to: [0x1c, 0x15, 0x93] }, { end: 0xb4, to: [0xa, 0x22, 0xff] }];
      break;
    case L('LEVEL_WMP_TANK'):
      from = [0, 0, 0];
      bands = [{ end: 0x7b, to: [0, 0, 0x1f] }, { end: 0xa2, to: [0x3, 0x1c, 0x36] }, { end: 0xb7, to: [0x21, 0x24, 0x31] }];
      break;
    default:
      from = [0, 0x67, 0x38];
      bands = [{ end: 0x23, to: [0xc8, 0xd5, 0x2e] }, { end: 0x63, to: [0xff, 0x3e, 0x12] }, { end: 0xc8, to: [0, 0, 0] }];
  }
  const out = new Uint8Array(256 * 3);
  let start = 0;
  for (const b of bands) {
    // src: mapbackground.c: cur = (to - from) * (i - start) / (end - start) + from, C integer division
    for (let i = start; i < b.end; i++)
      for (let j = 0; j < 3; j++) out[i * 3 + j] = Math.trunc(((b.to[j] - from[j]) * (i - start)) / (b.end - start)) + from[j];
    from = b.to;
    start = b.end;
  }
  for (let i = start; i < 256; i++) for (let j = 0; j < 3; j++) out[i * 3 + j] = from[j];
  return out;
}

/** The t window of env_drawSkyGradient: the quad's top and bottom rows before the pitch scroll. */
export function skyGradientWindow(level: number): { top: number; bottom: number } {
  if (level === L('LEVEL_WMP_VOLCANO_RACE') || level === L('LEVEL_W1_VOLCANO_RACE') || level === L('LEVEL_WMP_RAPTOR')) return { top: -98, bottom: 39 };
  return { top: -19, bottom: 101 };
}

/**
 * env_initStars: 8000 stars on a sphere of radius 256, latitudes within 89 degrees, with the game's random generator
 * from its initial state (the game's state at level load depends on everything that ran before).
 */
export function skyStars(seed: bigint): { stars: Float32Array; brightness: Uint8Array } {
  const rng = new GameRandom(seed);
  const n = 8000;
  const stars = new Float32Array(n * 3);
  const brightness = new Uint8Array(n);
  for (let i = 0; i < n; i++) {
    const lon = (rng.next() % 36000) * 0.0001745329209;
    const v = (((rng.next() % 1584400) - 792100) | 0) * 0.01;
    let lat = v >= 0 ? 89 - Math.sqrt(v) : Math.sqrt(-v) - 89;
    lat *= 0.01745329238;
    const height = Math.trunc(Math.sin(lat) * 256);
    const ring = Math.sqrt(0x10000 - height * height);
    stars[i * 3] = Math.trunc(Math.sin(lon) * ring);
    stars[i * 3 + 1] = height;
    stars[i * 3 + 2] = Math.trunc(Math.cos(lon) * ring);
    brightness[i] = (rng.next() % 191) + 64;
    rng.next(); // colourIndex
  }
  return { stars, brightness };
}

export const SKY_TILE = { w: 64, h: 32, cols: 6, rows: 12 } as const;

/**
 * The tiles of one skybox face as one image (6 x 12 tiles of 64 x 32 texels). Each tile is loaded with one
 * G_LOADBLOCK (dxt 0), so its odd rows are word-swapped; CI8 with a 256-colour palette at +0x800 or CI4 with 16 at
 * +0x400 (gSkyFormatPalOffsets), RGBA16 palette (other mode G_TT_RGBA16).
 */
export function skyFaceImage(face: number, firstTexture: number, formats: number[], texture: (id: number) => Uint8Array | undefined): { image: SkyFaceImage; missing: number } {
  const W = SKY_TILE.w * SKY_TILE.cols;
  const H = SKY_TILE.h * SKY_TILE.rows;
  const rgba = new Uint8Array(W * H * 4);
  let missing = 0;
  for (let col = 0; col < SKY_TILE.cols; col++)
    for (let row = 0; row < SKY_TILE.rows; row++) {
      const k = col * SKY_TILE.rows + row;
      const b = texture(firstTexture + k);
      if (!b) {
        missing++;
        continue;
      }
      const ci4 = formats[k] === 1;
      const palette = decodePalette(b, ci4 ? 0x400 : 0x800, ci4 ? 16 : 256);
      const px = decodeTexels(b, 0, FMT.CI, ci4 ? SIZ.b4 : SIZ.b8, SKY_TILE.w, SKY_TILE.h, { interleaved: true, palette });
      for (let y = 0; y < SKY_TILE.h; y++) {
        const d = ((row * SKY_TILE.h + y) * W + col * SKY_TILE.w) * 4;
        rgba.set(px.subarray(y * SKY_TILE.w * 4, (y + 1) * SKY_TILE.w * 4), d);
      }
    }
  return { image: { face, width: W, height: H, rgba, firstTexture }, missing };
}

/** Builds the sky of a level (sky mode 4 needs its bank 0x0D data). */
export function levelSky(level: number, h: LevelHeader, sky: SkyData | null, seed: bigint, texture: (id: number) => Uint8Array | undefined, warnings: string[]): SkyInfo {
  const bg: [number, number, number] = [h.backgroundRed, h.backgroundGreen, h.backgroundBlue];
  const modeName = SKY_MODE_NAMES[h.skyMode] ?? `sky mode ${h.skyMode}`;
  switch (h.skyMode) {
    case 1: {
      const s = skyStars(seed);
      return { mode: 1, modeName, ...s, note: 'env_initStars: 8000 random stars over black; the star colours of effect_drawStarField are not ported (white)' };
    }
    case 2: {
      const w = skyGradientWindow(level);
      return { mode: 2, modeName, gradient: skyGradient(level), ...w, note: 'collision_initMapBackground: a 256-row gradient; env_drawSkyGradient scrolls it with the camera pitch (81/32 rows per degree)' };
    }
    case 4: {
      if (!sky?.firstTextures) {
        warnings.push(`sky set ${h.skyTextureSet}: no sky data or no gSkyTextureSets in this ROM`);
        return { mode: 0, modeName, colour: bg, note: 'sky data missing: background colour' };
      }
      const faces: SkyFaceImage[] = [];
      let missing = 0;
      const barnOutside = level === L('LEVEL_W1_BARN_OUTSIDE');
      for (let f = 0; f < (barnOutside ? 6 : 5); f++) {
        // Face 5 (the bottom, LEVEL_W1_BARN_OUTSIDE only) draws face 0's textures and format bytes (texSet = 0).
        const src = f === 5 ? 0 : f;
        const formats = sky.faces[src].flat().map((t) => t.format);
        const r = skyFaceImage(f, sky.firstTextures[src], formats, texture);
        missing += r.missing;
        faces.push(r.image);
      }
      if (missing) warnings.push(`sky: ${missing} tile textures missing`);
      const white = bg[0] + bg[1] + bg[2] === 3 * 255;
      return {
        mode: 4,
        modeName,
        set: h.skyTextureSet,
        // src: sky.c:env_drawSkybox: G_CC_DECALRGBA for a white background colour, else TEXEL0 * ENVIRONMENT (the colour)
        tint: white ? null : bg,
        faces,
        drawBottom: barnOutside,
        topOnly: level === L('LEVEL_W1_VOLCANO_INSIDE'),
        yawOffset: level === L('LEVEL_W3_HORROR_INTRO') ? -119 : 0,
        note: `gSkyTextureSets[${h.skyTextureSet}]: 6 x 12 tiles of 60 x 30 units per face${white ? '' : ', tinted by the background colour'}; env_getSkyExtent cuts the side faces by camera height`,
      };
    }
    case 3:
      return { mode: 3, modeName, colour: bg, note: 'env_drawMapBackgroundFill fills only in LEVEL_W2_LIFTTUNNEL, LEVEL_W2_FLAMETUNNEL (and LEVEL_W1_ROCK_SOLID in one context); elsewhere nothing is drawn behind the level (shown: the background colour)' };
    default:
      return { mode: 0, modeName, colour: bg, note: 'env_drawBackgroundFill: the background colour' };
  }
}
