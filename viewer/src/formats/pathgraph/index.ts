// Bank 0x19: path graphs, one per level (a navigation graph for bots, races and path-following actors).
//
// src: src/game/Path/PathGraph/pathgraph.c:path_load - graph = rom_loadPath(NULL, 2, 25, id); gPathNodeCount =
//      graph->count; gPathNodes = graph->nodes. Layout: pathgraph.c:PathGraph {s16 count; s16 unk2; PathNode
//      nodes[];}, include/structs.h:PathNode (0x10 bytes). The file is padded to 8 bytes.
// src: pathgraph.c:path_search / path_getNextNode - links[0..4] are neighbour node indices, 0xFF = none; the
//      edge cost is the 3D distance. path_getNextNode treats unk8 * 2 as the node's size.
// src: pathgraph.c:path_splitBands / path_getLayerAt - layer picks one of up to six height bands.

import type { FormatModule } from '../../core/format.ts';
import { isFill, s16 } from '../../core/bytes.ts';
import { LEVEL_ID } from '../../gen/names.ts';
import { prettyEnum } from '../../core/banks.ts';
import { bankAssetId, entryIndex, inBank } from '../datakit/bank.ts';
import { baseName, csvFile, jsonFile, objFile } from '../datakit/export.ts';

export interface PathNode {
  index: number;
  x: number;
  y: number;
  z: number;
  /** Height band (path_getLayerAt). */
  layer: number;
  /** The node's level/script id (mp_findNodeById). */
  id: number;
  /** path_getNextNode: unk8 * 2 is the node's size. */
  unk8: number;
  /** Neighbour indices; 0xFF entries are dropped here (see `rawLinks`). */
  links: number[];
  rawLinks: number[];
  type: number;
  param: number;
}

export interface PathGraph {
  level: number;
  levelName?: string;
  count: number;
  unk2: number;
  nodes: PathNode[];
  /** Undirected edge list (each linked pair once), for drawing. */
  edges: [number, number][];
  /** Links that are not returned by the other node (one-way). */
  oneWay: number;
  /** Links to nodes past the end. */
  badLinks: number;
}

const NODE = 0x10;

export const pathgraph: FormatModule<PathGraph> = {
  id: 'pathgraph',
  label: 'Path graph (PathGraph / PathNode[])',
  category: 'levels',
  match: (a, ex) => inBank(a, ex, 0x19, 1),
  describe: (a) => ({ label: `Path graph · ${LEVEL_ID[entryIndex(a)] ? prettyEnum(LEVEL_ID[entryIndex(a)]) : entryIndex(a)}`, name: LEVEL_ID[entryIndex(a)] }),
  decode(b, a, ex) {
    const level = entryIndex(a);
    const warnings: string[] = [];
    if (b.length < 4) {
      const value = { level, levelName: LEVEL_ID[level], count: 0, unk2: 0, nodes: [], edges: [], oneWay: 0, badLinks: 0 };
      return { value, covered: [], warnings: ['path graph shorter than its 4-byte header'] };
    }
    let count = s16(b, 0);
    const unk2 = s16(b, 2);
    if (count < 0 || 4 + count * NODE > b.length) {
      warnings.push(`count ${count} does not fit the ${b.length}-byte file`);
      count = Math.max(0, Math.floor((b.length - 4) / NODE));
    }
    const nodes: PathNode[] = [];
    for (let i = 0; i < count; i++) {
      const o = 4 + i * NODE;
      const rawLinks = [...b.subarray(o + 9, o + 14)];
      nodes.push({
        index: i,
        x: s16(b, o),
        y: s16(b, o + 2),
        z: s16(b, o + 4),
        layer: b[o + 6],
        id: b[o + 7],
        unk8: b[o + 8],
        links: rawLinks.filter((l) => l !== 0xff),
        rawLinks,
        type: b[o + 14],
        param: b[o + 15],
      });
    }
    let oneWay = 0;
    let badLinks = 0;
    const edges: [number, number][] = [];
    for (const n of nodes) {
      for (const l of n.links) {
        if (l >= count) {
          badLinks++;
          continue;
        }
        if (!nodes[l].links.includes(n.index)) oneWay++;
        if (l > n.index || !nodes[l].links.includes(n.index)) edges.push([n.index, l]);
      }
      // path_splitBands indexes minY/maxY[6] by layer
      if (n.layer >= 6) warnings.push(`node ${n.index}: layer ${n.layer} is outside the 6 bands`);
    }
    if (badLinks) warnings.push(`${badLinks} links point past the last node`);
    const end = 4 + count * NODE;
    const padding = end < b.length && isFill(b, end, b.length, 0) ? [{ start: end, end: b.length }] : [];
    if (end < b.length && !padding.length) warnings.push(`${b.length - end} bytes after the nodes are not zero`);
    const links: { id: string; rel: string }[] = [];
    const sp = bankAssetId(ex, 0x0e, level);
    if (sp) links.push({ id: sp, rel: 'spawn records' });
    const geo = bankAssetId(ex, 0x04, level);
    if (geo) links.push({ id: geo, rel: 'level geometry' });
    return {
      value: { level, levelName: LEVEL_ID[level], count, unk2, nodes, edges, oneWay, badLinks },
      covered: [{ start: 0, end }],
      padding,
      warnings: warnings.length ? warnings : undefined,
      links,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_path_graph.json`, { ...v, edges: undefined })] },
    {
      id: 'csv',
      label: 'CSV',
      run: (v, a) => [
        csvFile(
          `${baseName(a)}_path_graph.csv`,
          v.nodes.map((n) => ({ ...n, links: n.links.join(' '), rawLinks: undefined })),
          ['index', 'x', 'y', 'z', 'layer', 'id', 'unk8', 'links', 'type', 'param'],
        ),
      ],
    },
    {
      id: 'obj',
      label: 'OBJ graph',
      run: (v, a) => [objFile(`${baseName(a)}_path_graph.obj`, v.nodes.map((n) => [n.x, n.y, n.z]), v.edges, `path graph of ${v.levelName ?? v.level}`)],
    },
  ],
};
