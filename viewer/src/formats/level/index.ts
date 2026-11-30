// Level scenes (format `levelscene`): one derived asset per LevelId, lvl/<level>, that assembles the level the way the
// game does when it loads it (assemble.ts). The asset is derived from the level's settings header (bank 0x15 entry
// <level>/0, which every loadable level has and which is stored uncompressed) with an empty ROM range: a scene owns
// no bytes of its own, every byte it shows is decoded and counted by the formats of the banks it reads.
// docs/formats/levels.md is the spec.

import type { Asset, Decoded, ExportFile } from '../../core/asset.ts';
import { prettyEnum } from '../../core/banks.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { FormatModule } from '../../core/format.ts';
import { LEVEL_ID } from '../../gen/names.ts';
import { assembleLevel } from './assemble.ts';
import type { LevelScene } from './types.ts';

export type { LevelScene } from './types.ts';

export const sceneId = (level: number): string => `lvl/${level}`;
export const sceneLevel = (id: string): number | undefined => {
  const m = /^lvl\/(\d+)$/.exec(id);
  return m ? Number(m[1]) : undefined;
};

/** derive() for the level header format (bank 0x15 entry L/0): the scene of level L. */
export function deriveLevelScene(a: Asset, ex: Explorer): Asset[] {
  if (!a.path || a.path.length !== 3 || a.path[2] !== 0) return [];
  const level = a.path[1];
  const name = LEVEL_ID[level] ?? `level ${level}`;
  const geo = ex.retailAsset([0x04, level]);
  return [
    {
      id: sceneId(level),
      label: `Level · ${prettyEnum(name)}`,
      name,
      category: 'levels',
      format: 'levelscene',
      rom: { start: a.rom.start, end: a.rom.start },
      compressed: false,
      note: geo ? 'the assembled level: geometry, placed objects and characters, sky, collision and markers' : 'this level has no geometry (bank 0x04): markers only',
      src: [
        'src/game/Level/LevelModels/levelmodels.c:level_loadModels',
        'src/game/Level/LevelObjects/levelobjects.c:level_spawnObjects',
        'src/game/Level/SpawnTable/spawntable.c:level_loadSpawnTable',
        'src/game/View/Projection/projection.c:view_buildWorldDisplayList',
      ],
    },
  ];
}

/** The level header module with the scene derivation added (formats/index.ts registers it in its place). */
export function withLevelScenes(f: FormatModule): FormatModule {
  return f.id === 'levelheader' ? { ...f, derive: deriveLevelScene } : f;
}

/** The scene without its big arrays (sky images, collision triangles, star positions), for the JSON export. */
export function sceneJson(v: LevelScene): unknown {
  return {
    ...v,
    sky: v.sky && {
      ...v.sky,
      ...('faces' in v.sky ? { faces: v.sky.faces.map((f) => ({ face: f.face, firstTexture: f.firstTexture, width: f.width, height: f.height })) } : {}),
      ...('stars' in v.sky ? { stars: `${v.sky.stars.length / 3} stars`, brightness: undefined } : {}),
      ...('gradient' in v.sky ? { gradient: Array.from(v.sky.gradient) } : {}),
    },
    characters: v.characters.map((c) => ({
      ...c,
      pose: { ...c.pose, matrices: c.pose.matrices ? `${c.pose.matrices.length / 16} matrices` : undefined },
      gamePose: c.gamePose && { ...c.gamePose, matrices: c.gamePose.matrices ? `${c.gamePose.matrices.length / 16} matrices` : undefined },
      lodModels: c.lodModels?.map((l) => l && { type: l.type, asset: l.asset, matrix: l.matrix }),
    })),
    zoneTree: v.zoneTree && { nodes: v.zoneTree.x.length, leaves: v.zoneTree.leafNode.length, bitmap: !!v.zoneTree.pvs, culled: v.zoneTree.culled },
    collision: {
      map0: v.collision.map0 && { triangles: v.collision.map0.triangles.length / 9 },
      map1: v.collision.map1 && { triangles: v.collision.map1.triangles.length / 9 },
      map2: v.collision.map2 && { triangles: v.collision.map2.objects.length },
      cells: v.collision.cells.length,
    },
  };
}

const json = (name: string, v: unknown): ExportFile => ({ name, mime: 'application/json', data: JSON.stringify(v, null, 1) });

export const levelScene: FormatModule<LevelScene> = {
  id: 'levelscene',
  label: 'Level scene',
  category: 'levels',
  // Derived from the level headers only (deriveLevelScene): no match() pass is made for a derived asset.
  match: () => false,
  async decode(_bytes, asset, ex): Promise<Decoded<LevelScene>> {
    const level = sceneLevel(asset.id);
    if (level === undefined) throw new Error(`${asset.id} is not a level scene id`);
    const v = await assembleLevel(ex, level);
    const links: { id: string; rel: string }[] = [];
    const add = (id: string | null | undefined, rel: string) => {
      if (id && ex.asset(id) && !links.some((l) => l.id === id)) links.push({ id, rel });
    };
    add(v.geometry, 'level geometry (bank 0x04)');
    add(asset.parent, 'level header');
    for (const o of v.objects) if (o.model.kind === 'object') add(o.model.asset, `object model ${o.model.id}`);
    for (const c of v.characters) add(c.asset, `character ${prettyEnum(c.typeName)}`);
    add(v.pathGraph?.asset, 'path graph (bank 0x19)');
    return {
      value: v,
      // A scene owns no bytes: the formats of the banks it reads cover them.
      covered: [],
      warnings: v.warnings.length ? v.warnings : undefined,
      links,
    };
  },
  exporters: [{ id: 'scene-json', label: 'Placements (JSON)', run: (v, a) => [json(`${a.id.replace(/\//g, '_')}_${v.levelName}.json`, sceneJson(v))] }],
};
