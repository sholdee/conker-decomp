// Segments 6 and 7 of attachment models: texture_getAddress(att->seg6Id / seg7Id), which the
// attachment's hook sets. docs/formats/runtime.md.
//
// src: src/game/Attach/Attachment/attachment.c (attach_add sets both ids to 0, attach_applyOwnerEffects,
//      gAttachHooks, attach_draw binds a segment only when its id is nonzero)
// src: src/game/Collision/PartSets/partsets.c (PartDef.handler: the only source of ModelAttachment.handler)
// seg7Id is set only by cutscene events (src/game/Cutscene/SeqEvents/seqevents.c), from cutscene data.

import { US_SYMBOLS } from '../gen/symbols.us.ts';
import { textureWord, type GameTables } from './tables.ts';

export interface AttachTexture {
  /** The texture bound to segment 6, or undefined when the game binds nothing. */
  texture: number | undefined;
  /** The table word it comes from. */
  from: string;
  /** How the C picks it, and whether it is a gameplay default. */
  note: string;
  /** Other textures the same hook binds over time or with other state. */
  others: { texture: number | undefined; from: string; when: string }[];
}

const w = (t: GameTables, sym: keyof typeof US_SYMBOLS, i: number) => textureWord(t, US_SYMBOLS[sym] + i * 4);

/**
 * The segment 6 texture of attachment model `model` (its bank 9 index) as first drawn. The hooks
 * run before the first draw (attach_draw skips an attachment until the update pass has run).
 */
export function attachSeg6(model: number, t: GameTables): AttachTexture | undefined {
  switch (model) {
    case 0x13:
      // Part set 0x09, handler 1. src: src/game/Attach/TextureScroll/texturescroll.c:attach_hookScrollTexH
      return {
        texture: w(t, 'D_80090298', 6), from: 'D_80090298[6]', note: 'attach_hookScrollTexH (handler 1), every frame',
        others: [{ texture: w(t, 'D_80090298', 7), from: 'D_80090298[7]', when: 'owner action 13, animation frames 23-40' }],
      };
    case 0x19:
      // Part set 0x15, handler 2. src: attachment.c:attach_hookCycleTexture (one step per update: 0 1 2 2 1 0)
      return {
        texture: w(t, 'gAttachCycleTexIds', 0), from: 'gAttachCycleTexIds[0]', note: 'attach_hookCycleTexture (handler 2): cycles one step per frame',
        others: [1, 2].map((i) => ({ texture: w(t, 'gAttachCycleTexIds', i), from: `gAttachCycleTexIds[${i}]`, when: 'cycle step' })),
      };
    case 0x31:
      // Part set 0x4C, handler 4. src: src/game/Beam/ModelBeam/modelbeam.c:beam_hookFrameTexture (frame 6 by default)
      return {
        texture: w(t, 'gBeamFrameTexIds', 6), from: 'gBeamFrameTexIds[6]', note: 'beam_hookFrameTexture (handler 4): frame 6 outside owner state 0xAE',
        others: [0, 1, 2, 3, 4, 5, 7, 8].map((i) => ({ texture: w(t, 'gBeamFrameTexIds', i), from: `gBeamFrameTexIds[${i}]`, when: 'owner state 0xAE, frames 36-150' })),
      };
    case 0x99:
      // Part set 0x1A, handler 15. src: attachment.c:attach_hookToggleTexture (every 16 ticks)
      return {
        texture: w(t, 'gAttachToggleTexIds', 0), from: 'gAttachToggleTexIds[0]', note: 'attach_hookToggleTexture (handler 15): toggles every 16 ticks',
        others: [{ texture: w(t, 'gAttachToggleTexIds', 1), from: 'gAttachToggleTexIds[1]', when: 'every other 16 ticks' }],
      };
    case 0x50:
      // Part set 0x66, handler 19. src: texturescroll.c:attach_hookScrollTexV. Its D_80090298[27] and
      // [28] are past the declared [8]: they are the words of gAttachToggleTexIds[2] and [3].
      return {
        texture: w(t, 'D_80090298', 27), from: 'D_80090298[27]', note: 'attach_hookScrollTexV (handler 19), phase 0',
        others: [{ texture: w(t, 'D_80090298', 28), from: 'D_80090298[28]', when: 'once owner action 0x18D reaches frame 46' }],
      };
    case 0x8d:
      // Part sets 0x3B and 0xAC. src: attachment.c:attach_applyOwnerEffects, case 0x8D: by
      // player_getStat(0, 6) (the cash), checked once when attached. A new game has no cash.
      return {
        texture: w(t, 'gAttachCashLowTexId', 0), from: 'gAttachCashLowTexId', note: 'attach_applyOwnerEffects: cash below 100 (gameplay default: a new game)',
        others: [{ texture: w(t, 'gAttachCashHighTexId', 0), from: 'gAttachCashHighTexId', when: 'cash 100 or more' }],
      };
  }
  return undefined;
}

/**
 * Handler 5 (attach_hookHeldProp) on a Tediz owner sets seg6Id to D_800902D0 (owner taskint[1] == 0,
 * the default) or D_800902D4, whatever the model. Which part set a Tediz carries comes from the
 * level's spawn data, so the viewer offers these as choices for the handler 5 models.
 * src: attachment.c:attach_hookHeldProp (MODEL_TEDIZ, MODEL_TEDIZ_VARIANT_1, MODEL_TEDIZ_VARIANT_3)
 */
export const HELD_PROP_MODELS = new Set([0x83, 0x85, 0x87, 0x88, 0x89, 0x8d, 0x8e, 0x8f, 0x90, 0x91, 0x92, 0x93, 0x94, 0x98, 0x9a, 0x9b, 0x9c, 0x9d, 0x9e, 0x9f]);

export function tedizHeldPropTextures(t: GameTables): { texture: number | undefined; from: string; when: string }[] {
  return [
    { texture: w(t, 'D_800902D0', 0), from: 'D_800902D0', when: 'held by a Tediz, taskint[1] == 0' },
    { texture: w(t, 'D_800902D4', 0), from: 'D_800902D4', when: 'held by a Tediz, taskint[1] != 0' },
  ];
}

/** The cutscene table seqevents.c indexes for seg6Id / seg7Id (gCutsceneAttachTexIds, 5 words; 5 and 6 run into gAttachCashLowTexId/C). */
export function cutsceneAttachTextures(t: GameTables): { texture: number | undefined; from: string; when: string }[] {
  return [0, 1, 2, 3, 4].map((i) => ({ texture: w(t, 'gCutsceneAttachTexIds', i), from: `gCutsceneAttachTexIds[${i}]`, when: 'cutscene event (action 2 or 3)' }));
}
