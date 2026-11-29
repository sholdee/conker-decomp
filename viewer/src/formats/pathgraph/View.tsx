// Path graph view: nodes and links top-down (coloured by layer) and the node table.

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { prettyEnum } from '../../core/banks.ts';
import { Card, DataTable } from '../datakit/Table.tsx';
import { Plot, type PlotPoint } from '../datakit/Plot.tsx';
import '../datakit/datakit.css';
import type { PathGraph } from './index.ts';

export default function PathGraphView({ decoded }: ViewProps<PathGraph>) {
  const v = decoded.value;
  const [sel, setSel] = useState<number | undefined>(undefined);
  const points: PlotPoint[] = useMemo(
    () =>
      v.nodes.map((n) => ({
        x: n.x,
        z: n.z,
        group: n.layer,
        r: 4,
        label: `node ${n.index}  id ${n.id}\nx ${n.x}  y ${n.y}  z ${n.z}\nlayer ${n.layer}  type ${n.type}  param ${n.param}  unk8 ${n.unk8}\nlinks ${n.links.join(' ') || 'none'}`,
      })),
    [v],
  );
  const links = useMemo(() => v.edges.filter(([a, b]) => a < v.nodes.length && b < v.nodes.length), [v]);
  const layers = [...new Set(v.nodes.map((n) => n.layer))].sort((a, b) => a - b);
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          Level <b>{v.levelName ? prettyEnum(v.levelName) : v.level}</b>
        </span>
        <span>
          <b>{v.count}</b> nodes
        </span>
        <span>
          <b>{v.edges.length}</b> links ({v.oneWay} one-way)
        </span>
        <span>
          unk2 <b>{v.unk2}</b>
        </span>
        {v.badLinks > 0 && (
          <span>
            <b>{v.badLinks}</b> links past the end
          </span>
        )}
      </div>
      {v.nodes.length === 0 ? (
        <div class="dk-muted">This graph has no nodes.</div>
      ) : (
        <>
          <Card title="Top-down (X/Z)">
            <Plot points={points} links={links} sel={sel} onSel={setSel} legend={layers.map((l) => ({ group: l, label: `layer ${l}` }))} />
          </Card>
          <Card title="PathNode[]">
            <DataTable
              cols={[
                { key: 'i', label: '#', get: (n) => n.index, num: true },
                { key: 'x', label: 'x', get: (n) => n.x, num: true },
                { key: 'y', label: 'y', get: (n) => n.y, num: true },
                { key: 'z', label: 'z', get: (n) => n.z, num: true },
                { key: 'layer', label: 'layer', get: (n) => n.layer, num: true },
                { key: 'id', label: 'id', get: (n) => n.id, num: true },
                { key: 'unk8', label: 'unk8', get: (n) => n.unk8, num: true, title: 'path_getNextNode: unk8 * 2 is the node size' },
                { key: 'links', label: 'links', get: (n) => n.rawLinks.map((l) => (l === 0xff ? '·' : l)).join(' '), mono: true, sort: (n) => n.links.length },
                { key: 'type', label: 'type', get: (n) => n.type, num: true },
                { key: 'param', label: 'param', get: (n) => n.param, num: true },
              ]}
              rows={v.nodes}
              sel={sel}
              onSel={setSel}
              rowKey={(n) => n.index}
            />
          </Card>
        </>
      )}
    </div>
  );
}
