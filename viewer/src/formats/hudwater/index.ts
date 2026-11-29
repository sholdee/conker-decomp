// Bank 0x18: the HUD water-stage shapes. One file (t/18/0): the WaterBase array the drowning overlay blends to.
//
// src: src/game/Hud/PlayerOverlay/playeroverlay.c:hud_updateWaterSurface - the first time it runs it loads model
//      0xB9 (attach_loadModel, bank 0x09), copies its vertices into shapes[0] (the rest shape), then
//      `rom_loadPathTo(&gHudWaterStage.shapes[i], 2, 0x18, i - 1)` for i = 1: shapes[1] = t/18/0. Each frame every
//      vertex's ob[] is shapes[0] + (shapes[1] - shapes[0]) * blend. count = the model's vertex count.
// src: include/structs.h:WaterBase - { s16 ob[3]; u8 cn[4]; } (0xA bytes). The loaded cn[] of shapes[1] is
//      never read: the colours come from shapes[0] (the model's own vertex colours).

import type { FormatModule } from '../../core/format.ts';
import { s16 } from '../../core/bytes.ts';
import { bankAssetId, entryIndex, inBank } from '../datakit/bank.ts';
import { bank09Id } from '../anim/instance.ts';
import { baseName, csvFile, jsonFile, objFile } from '../datakit/export.ts';

export interface WaterBase {
  ob: [number, number, number];
  cn: [number, number, number, number];
}

export interface WaterShape {
  /** shapes[index + 1] of gHudWaterStage. */
  index: number;
  verts: WaterBase[];
  /** Model whose vertices this shape replaces (attach_loadModel(0xB9)). */
  model: number;
}

const SIZE = 0xa;
const MODEL = 0xb9;

export const hudwater: FormatModule<WaterShape> = {
  id: 'hudwater',
  label: 'HUD water-stage shape (WaterBase[])',
  category: 'data',
  match: (a, ex) => inBank(a, ex, 0x18, 1),
  describe: (a) => ({ label: `HUD water-stage shapes · ${entryIndex(a)}`, name: `gHudWaterStage.shapes[${entryIndex(a) + 1}]` }),
  decode(b, a, ex) {
    const n = Math.floor(b.length / SIZE);
    const verts: WaterBase[] = [];
    for (let i = 0; i < n; i++) {
      const o = i * SIZE;
      verts.push({ ob: [s16(b, o), s16(b, o + 2), s16(b, o + 4)], cn: [b[o + 6], b[o + 7], b[o + 8], b[o + 9]] });
    }
    // MODEL is a US id; the prototypes number bank 09 differently (anim/instance.ts bank09Id).
    const id = bank09Id(ex, MODEL);
    const model = id === undefined ? undefined : bankAssetId(ex, 0x09, id);
    return {
      value: { index: entryIndex(a), verts, model: MODEL },
      covered: [{ start: 0, end: n * SIZE }],
      warnings: b.length % SIZE ? [`${b.length % SIZE} bytes after the last WaterBase`] : undefined,
      links: model ? [{ id: model, rel: 'rest shape (model 0xB9)' }] : undefined,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_water_shape.json`, v)] },
    {
      id: 'csv',
      label: 'CSV',
      run: (v, a) => [
        csvFile(
          `${baseName(a)}_water_shape.csv`,
          v.verts.map((p, i) => ({ vertex: i, x: p.ob[0], y: p.ob[1], z: p.ob[2], r: p.cn[0], g: p.cn[1], b: p.cn[2], a: p.cn[3] })),
        ),
      ],
    },
    {
      id: 'obj',
      label: 'OBJ points',
      run: (v, a) => [objFile(`${baseName(a)}_water_shape.obj`, v.verts.map((p) => p.ob), [], 'HUD water-stage target shape (vertices of model 0xB9)')],
    },
  ],
};
