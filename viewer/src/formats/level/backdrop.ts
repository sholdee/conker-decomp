// The assembled level as the backdrop of a cutscene (formats/cutscene/backdrop.ts): the level scene's content
// (scene3d.ts LevelContent: the level meshes, the placed objects and characters, the sky, the run-time materials and
// the level's lights), shown the way the game draws it while a cutscene plays. Importing this module registers it.
//
// Which characters and objects of the level show while the scene plays (the ones the stage draws itself are hidden,
// and the commands 8, 9 and 0x6D) is cutscene/playback.ts:levelVisibilityAt.

import type { Client } from '../../ui/client.ts';
import { setLevelBackdropProvider, type LevelBackdrop, type LevelBackdropProvider } from '../cutscene/backdrop.ts';
import { levelVisibilityAt, worldAt, type WorldState } from '../cutscene/playback.ts';
import { LevelContent, levelLights, levelModelJobs, loadLevelModels } from './scene3d.ts';
import type { LevelScene } from './types.ts';
import { floorBelow } from './floor.ts';

const flagsKey = (w: WorldState) => `${+w.showUnboundActors}${+w.showUnboundObjects}${+w.hideWorld}`;

export const levelSceneBackdrop: LevelBackdropProvider = {
  async load(client: Client, req) {
    if (!req.assetId) return null;
    const v = (await client.decode(req.assetId)).value as LevelScene;
    const st = req.stage;
    let key = '';
    const content = new LevelContent(v, { filter: 'n64', lighting: true }, levelVisibilityAt(st, worldAt(st, 0)));
    // The level's other characters show only while command 8 lets them: load their models only for a scene that does.
    const characters = st.world.showUnboundActors.some((x) => x.value);
    // Their part sets come with them (LevelContent.loadParts): the table, then each rig's models.
    const [problems, partErr] = await Promise.all([
      loadLevelModels(client, levelModelJobs(v, content, { characters }), () => true),
      characters ? content.loadParts(client) : Promise.resolve(null),
    ]);
    if (partErr) problems.push(partErr);
    if (characters) problems.push(...(await content.partsSettled()));
    const drawn = v.objects.filter((o) => o.drawn && !o.skipped).length;
    const backdrop: LevelBackdrop = {
      root: content.root,
      bounds: content.bounds,
      pickables: () => content.pickables(),
      levelModel: (part) => content.levelPart(part),
      setFrame(frame, world) {
        content.seek(frame);
        const k = flagsKey(world);
        if (k !== key) {
          key = k;
          content.setVisibility(levelVisibilityAt(st, world));
        }
      },
      drawBackground(r, cam, background, drawDistance) {
        content.cull(cam, { drawDistance, budget: Infinity });
        content.drawBackground(r, cam, true, background);
      },
      lights: levelLights(v),
      actorLights: (pos, maxLights) => content.actorLightsAt(pos, maxLights),
      floorBelow: (pos, bottom) => (v.collision.map0 ? floorBelow(v.collision.map0, pos, bottom) : null),
      problems,
      note: `the assembled level (${req.assetId}): its meshes, ${drawn} placed objects, sky ${v.sky?.modeName ?? 'none'}${characters ? ', and its characters (with their part sets) while command 8 shows them' : ''}`,
      dispose: () => content.dispose(),
    };
    return backdrop;
  },
};

setLevelBackdropProvider(levelSceneBackdrop);
