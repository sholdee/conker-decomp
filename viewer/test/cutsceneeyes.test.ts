// Eye codes: an eye code of 10 or more binds texture table entry code - 10 on the eye segment
// (actor_bindSwapTextures). A cutscene's eye event (type 9) sets any code (eyeCode[unk4] = value + 10), so the
// model's run-time variants must hold every entry of its texture table, not only the eye states and expressions.
// src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_bindSwapTextures; src/game/Cutscene/SeqEvents/seqevents.c (type 9)

import { describe, expect, it } from 'vitest';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import type { DecodedModel } from '../src/formats/model/common.ts';
import { faceCandidates, type FaceDef } from '../src/runtime/face.ts';
import { explorer, hasRom } from './roms.ts';

describe('faceCandidates', () => {
  const def: FaceDef = {
    model: 121,
    eyeTextures: [
      [4, 3, 5],
      [4, 3, 5],
    ],
    swapTextureDefault: [0, 0],
    expressions: [{ eyeCode: [7, 7], morphTarget: 0, morphDuration: 0, action: 0, swapTexture: [0, 0] }],
  };
  it('lists the eye states and expressions first, then every texture table entry', () => {
    expect([...faceCandidates(def).eye[0]]).toEqual([4, 3, 5, 7]);
    expect([...faceCandidates(def, 9).eye[1]]).toEqual([4, 3, 5, 7, 0, 1, 2, 6, 8]);
    expect([...faceCandidates(def, 9).swap[0]]).toEqual([0]);
  });
});

describe.skipIf(!hasRom('us'))('cutscene eye codes on US', () => {
  it('have a decoded variant on their eye segment for every code inside the texture table', async () => {
    const ex = await explorer('us');
    const models = new Map<string, DecodedModel>();
    const n = { events: 0, pastTable: 0, noSegment: 0, missing: 0 };
    for (const a of ex.assets.values()) {
      if (a.format !== 'cutscene') continue;
      const v = (await ex.decode(a)).value as CutsceneValue;
      for (const act of v.stage.actors) {
        if (!act.model || !act.eyes.length) continue;
        let d = models.get(act.model);
        if (!d) models.set(act.model, (d = (await ex.decode(act.model)).value as DecodedModel));
        const rt = d.runtime;
        if (!rt?.face) continue;
        for (const e of act.eyes) {
          n.events++;
          const tex = rt.face.textureIds[(e.code - 10) & 0xff];
          // The game reads past the table for these: no texture to show.
          if (tex === undefined) n.pastTable++;
          // The model draws nothing from that eye segment.
          else if (!rt.slots.some((x) => x.segment === 6 + e.eye)) n.noSegment++;
          else if (!rt.variants.some((x) => x.segment === 6 + e.eye && x.texture === tex)) n.missing++;
        }
      }
    }
    // Before every entry was a candidate, 120 of these codes (32 files) had no variant and drew black (6 more are on models without that eye segment).
    expect(n).toEqual({ events: 2831, pastTable: 4, noSegment: 6, missing: 0 });
  });
});
