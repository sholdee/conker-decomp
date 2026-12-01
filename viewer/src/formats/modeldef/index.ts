// Bank 0x11: model definitions, one per character model id. docs/formats/models.md is the spec.
//
// src: src/game/Model/ModelLoad/modelload.c:model_loadDef (a two-entry table: the ModelDef, then the
//      expression records)
// src: include/structs.h:ModelDef, include/conker/face.h:ExpressionRecord

import type { Range } from '../../core/bytes.ts';
import { s16, s8, u16, u32 } from '../../core/bytes.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { CHARACTER_TYPE } from '../../gen/names.ts';
import { classifyRest, readSections } from '../model/common.ts';

export interface DefField {
  offset: number;
  name: string;
  value: number | string;
  note?: string;
}

/** src: include/conker/face.h:ExpressionRecord (10 bytes) */
export interface ExpressionRecord {
  eyeCode: [number, number];
  morphTarget: number;
  morphDuration: number;
  action: number;
  pad5: number;
  actionParam: number;
  swapTexture: [number, number];
}

export interface ModelDefValue {
  /** Eye texture per slot and state (open, half, closed): indices into the model's texture table. */
  eyeTextures: [number[], number[]];
  /** Default Actor.swapTexture[0..1]: indices into the model's texture table. */
  swapDefaults: [number, number];
  fields: DefField[];
  expressions: ExpressionRecord[];
  model?: string;
}

export const MODEL_DEF_SIZE = 0x40;

/** Reads the 0x40-byte ModelDef at `o`. Every byte gets a field. */
export function readModelDef(b: Uint8Array, o: number): Pick<ModelDefValue, 'eyeTextures' | 'swapDefaults' | 'fields'> {
  const f: DefField[] = [];
  const add = (offset: number, name: string, value: number | string, note?: string) => f.push({ offset, name, value, note });
  add(0x00, 'aimHeight', s16(b, o), 'aim top point, above the aim bone');
  add(0x02, 'shadowSize', s16(b, o + 2));
  add(0x04, 'subModelCount', b[o + 4]);
  add(0x05, 'subModelList', b[o + 5], 'index into gSubModelLists');
  add(0x06, 'rootOffsetY', s16(b, o + 6));
  add(0x08, 'texture[0]', [b[o + 8], b[o + 9], b[o + 10]].join(', '), 'eye slot 0 (segment 6): texture table index per eye state');
  add(0x0b, 'texture[1]', [b[o + 11], b[o + 12], b[o + 13]].join(', '), 'eye slot 1 (segment 7)');
  add(0x0e, 'bodyRadius', u16(b, o + 0x0e));
  add(0x10, 'bodyHeight', s16(b, o + 0x10));
  add(0x12, 'drawType', b[o + 0x12]);
  add(0x13, 'pad13', b[o + 0x13]);
  add(0x14, 'headHeight', s16(b, o + 0x14));
  add(0x16, 'pad16', b[o + 0x16]);
  add(0x17, 'viewAngle', b[o + 0x17], 'spotting cone width, in 1/256 turns');
  add(0x18, 'unk18', b[o + 0x18]);
  add(0x19, 'unk19', b[o + 0x19]);
  add(0x1a, 'unk1A', s16(b, o + 0x1a), 'unscaled body cylinder (with unk1C, unk1E)');
  add(0x1c, 'unk1C', s16(b, o + 0x1c));
  add(0x1e, 'unk1E', s16(b, o + 0x1e));
  add(0x20, 'hitRadius', s16(b, o + 0x20));
  add(0x22, 'hitHeight', s16(b, o + 0x22));
  add(0x24, 'hitOffsetY', s16(b, o + 0x24));
  add(0x26, 'aimBone', b[o + 0x26]);
  add(0x27, 'headBone', b[o + 0x27]);
  add(0x28, 'flags', '0x' + b[o + 0x28].toString(16));
  add(0x29, 'boneRemapList', b[o + 0x29], '1-based index into gBoneRemapLists, 0 = none');
  add(0x2a, 'defaultCullDistance', u16(b, o + 0x2a));
  add(0x2c, 'headYaw', `${s8(b, o + 0x2c)}, ${s8(b, o + 0x2d)}`);
  add(0x2e, 'headPitch', `${s8(b, o + 0x2e)}, ${s8(b, o + 0x2f)}`);
  add(0x30, 'aimReach', s8(b, o + 0x30));
  add(0x31, 'pad31', `${b[o + 0x31]}, ${b[o + 0x32]}`);
  add(0x33, 'bouncePercent', s8(b, o + 0x33));
  add(0x34, 'impactSound', u32(b, o + 0x34) | 0);
  add(0x38, 'extraModelCount', b[o + 0x38]);
  add(0x39, 'unk39', b[o + 0x39]);
  add(0x3a, 'aimHalfWidth', b[o + 0x3a]);
  add(0x3b, 'swapTextureDefault', `${b[o + 0x3b]}, ${b[o + 0x3c]}`, 'default swap textures (segments 10, 11): texture table indices');
  add(0x3d, 'pad3D', b[o + 0x3d]);
  add(0x3e, 'cullDistance', u16(b, o + 0x3e));
  return {
    eyeTextures: [
      [b[o + 8], b[o + 9], b[o + 10]],
      [b[o + 11], b[o + 12], b[o + 13]],
    ],
    swapDefaults: [b[o + 0x3b], b[o + 0x3c]],
    fields: f,
  };
}

/** Decodes a bank 0x11 file. */
/**
 * ModelDef.rootOffsetY of character type `type` (bank 0x11 [type], s16 at +0x06 of the ModelDef entry), 0 when it has
 * none: collision_setObjectModel copies it into the actor, and actor_emitModel lifts the root by scale_y * it.
 * src: include/structs.h:ModelDef; src/game/Collision/Spawn/spawn.c:collision_spawnObject
 */
export function rootOffsetYOf(ex: Explorer, type: number): number {
  return ex.memo(`modeldef:rootOffsetY:${type}`, (ex) => {
    const a = ex.retailAsset([0x11, type]);
    if (!a) return 0;
    try {
      const b = ex.unpacked(a);
      const sec = readSections(b, 0, 2)[0];
      return sec.size >= 8 ? s16(b, sec.offset + 6) : 0;
    } catch {
      return 0;
    }
  });
}

/**
 * The expression records' morph fields of a model (ExpressionRecord.morphTarget, morphDuration), in table order: what
 * face_applyExpression copies into the actor. Empty for a model without a table.
 * src: src/game/Face/Expression/expression.c:face_getExpressionRecord, face_getExpressionCount
 */
export function expressionMorphsOf(ex: Explorer, type: number): { morphTarget: number; morphDuration: number }[] {
  return ex.memo(`modeldef:expressionMorphs:${type}`, (ex) => {
    const a = ex.retailAsset([0x11, type]);
    if (!a) return [];
    try {
      return decodeModelDef(ex.unpacked(a)).value.expressions.map((e) => ({ morphTarget: e.morphTarget, morphDuration: e.morphDuration }));
    } catch {
      return [];
    }
  });
}

export function decodeModelDef(b: Uint8Array): { value: ModelDefValue; covered: Range[]; padding: Range[]; warnings: string[] } {
  const warnings: string[] = [];
  const sec = readSections(b, 0, 2);
  const covered: Range[] = [{ start: 0, end: 0x10 }];
  if (sec[0].size < MODEL_DEF_SIZE) throw new Error('model definition is shorter than a ModelDef');
  if (sec[0].size !== MODEL_DEF_SIZE) warnings.push(`ModelDef section is ${sec[0].size} bytes, expected ${MODEL_DEF_SIZE}`);
  const def = readModelDef(b, sec[0].offset);
  covered.push({ start: sec[0].offset, end: sec[0].offset + MODEL_DEF_SIZE });
  const expressions: ExpressionRecord[] = [];
  if (sec[1].size) {
    const n = Math.floor(sec[1].size / 10);
    for (let i = 0; i < n; i++) {
      const o = sec[1].offset + i * 10;
      expressions.push({
        eyeCode: [b[o], b[o + 1]],
        morphTarget: b[o + 2],
        morphDuration: b[o + 3],
        action: b[o + 4],
        pad5: b[o + 5],
        actionParam: u16(b, o + 6),
        swapTexture: [b[o + 8], b[o + 9]],
      });
    }
    covered.push({ start: sec[1].offset, end: sec[1].offset + n * 10 });
  }
  const rest = classifyRest(b, 0, b.length, covered);
  if (rest.unknown.length) warnings.push(`${rest.unknown.length} unexplained byte range(s)`);
  return { value: { ...def, expressions }, covered, padding: rest.padding, warnings };
}

export const modeldef: FormatModule<ModelDefValue> = {
  id: 'modeldef',
  label: 'Model definition',
  match: (a) => a.bank === 0x11 && a.path?.length === 2,
  describe: (a) => ({ note: `ModelDef of ${CHARACTER_TYPE[a.path![1]] ?? 'model ' + a.path![1]} (gModelDefs)` }),
  decode(b, a, ex) {
    const d = decodeModelDef(b);
    const model = ex.retailId([0x01, a.path![1]]);
    const has = !!model;
    return {
      value: { ...d.value, model: has ? model : undefined },
      covered: d.covered,
      padding: d.padding,
      warnings: d.warnings.length ? d.warnings : undefined,
      links: model ? [{ id: model, rel: 'model' }] : [],
    };
  },
};
