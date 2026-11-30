// Which render mode table the draw code binds to segment 8, and the materials as they come out with
// another table bound. docs/formats/runtime.md.

import { RENDER_MODE_TABLES } from '../gen/rendermodes.ts';
import type { DlMaterial } from '../n64/dl.ts';

/** The draw paths that bind segment 8, each with its own rule. */
export type DrawKind = 'actor' | 'worldObject' | 'effect';

export interface RenderModeInput {
  /** Alpha the object is drawn with (0-255). */
  alpha: number;
  /** actor_emitModel's draw mode: 0 normal, 3 the real-time shadow, 5 (also gModelShadowRenderModes). */
  mode?: number;
  /** Effect models: ModelEffect flags bit 0x40 (no depth test). */
  noZ?: boolean;
}

/** The tables a draw path can bind, in the order the UI offers them. */
export const RENDER_MODE_CHOICES: Record<DrawKind, string[]> = {
  actor: ['gModelOpaRenderModes', 'gModelXluRenderModes', 'gModelShadowRenderModes'],
  worldObject: ['gWorldObjectOpaRenderModes', 'gWorldObjectXluRenderModes'],
  effect: ['gEffectOpaRenderModes', 'gEffectXluRenderModes', 'gEffectOpaNoZRenderModes', 'gEffectXluNoZRenderModes'],
};

/** The table the game binds. */
export function renderModeTable(kind: DrawKind, s: RenderModeInput): string {
  switch (kind) {
    case 'actor':
      // src: src/game/Actor/ObjectUpdate/objectupdate.c:actor_emitModel
      if (s.mode === 3 || s.mode === 5) return 'gModelShadowRenderModes';
      return s.alpha < 0xff ? 'gModelXluRenderModes' : 'gModelOpaRenderModes';
    case 'worldObject':
      // src: src/game/Gfx/WorldObject/worldobject.c:gfx_drawObject
      return s.alpha < 0xff ? 'gWorldObjectXluRenderModes' : 'gWorldObjectOpaRenderModes';
    case 'effect':
      // src: src/game/Effects/ModelEffect/modeleffect.c (either colour alpha below 255 picks Xlu)
      if (s.alpha < 0xff) return s.noZ ? 'gEffectXluNoZRenderModes' : 'gEffectXluRenderModes';
      return s.noZ ? 'gEffectOpaNoZRenderModes' : 'gEffectOpaRenderModes';
  }
}

/**
 * The materials with `table` bound to segment 8: a material whose other modes came from render mode
 * table entry n gets entry n of the new table. The rest of the state does not depend on segment 8
 * (no asset display list changes the other modes after calling an entry: renderMode is -1 then).
 */
export function withRenderModeTable(materials: readonly DlMaterial[], table: string): DlMaterial[] {
  const t = RENDER_MODE_TABLES[table];
  if (!t) throw new Error(`no render mode table ${table}`);
  return materials.map((m) => {
    if (m.renderMode < 0 || !t[m.renderMode]) return m;
    const [h, l] = t[m.renderMode];
    return h === m.otherModeH && l === m.otherModeL ? m : { ...m, otherModeH: h, otherModeL: l };
  });
}
