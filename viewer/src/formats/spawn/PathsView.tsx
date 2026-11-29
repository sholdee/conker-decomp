// Spawn paths view: each record's path (centre + waypoints) top-down, and the path table.

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { prettyEnum } from '../../core/banks.ts';
import { Card, DataTable, hx, type Col } from '../datakit/Table.tsx';
import { Plot, type PlotCircle, type PlotLine, type PlotPoint } from '../datakit/Plot.tsx';
import '../datakit/datakit.css';
import type { SpawnPathsValue } from './index.ts';

type Path = SpawnPathsValue['paths'][number];

export default function SpawnPathsView({ decoded }: ViewProps<SpawnPathsValue>) {
  const v = decoded.value;
  const [sel, setSel] = useState<number | undefined>(undefined);
  const withPts = v.paths.filter((p) => p.points.length);
  // One point per path: its centre (point 0).
  const points: PlotPoint[] = useMemo(
    () =>
      withPts.map((p) => {
        const r = v.records?.[p.record];
        return {
          x: p.points[0].x,
          z: p.points[0].z,
          group: p.record % 8,
          r: 4,
          label: `record ${p.record}${r?.typeName ? ' ' + prettyEnum(r.typeName) : ''}\ncentre ${p.points[0].x}, ${p.points[0].y}, ${p.points[0].z}\nradius ${p.points[0].param * 8}, ${p.count - 1} waypoints`,
        };
      }),
    [v],
  );
  const lines: PlotLine[] = useMemo(() => withPts.map((p) => ({ pts: p.points.slice(1), group: p.record % 8, arrows: true })), [v]);
  // src: include/structs.h:PathPoint - point 0's param is the area radius / 8
  const circles: PlotCircle[] = useMemo(() => withPts.filter((p) => p.points[0].param).map((p) => ({ x: p.points[0].x, z: p.points[0].z, r: p.points[0].param * 8, group: p.record % 8 })), [v]);
  const selRecord = sel === undefined ? undefined : withPts[sel]?.record;
  const cols: Col<Path>[] = [
    { key: 'record', label: 'record', get: (p) => p.record, num: true },
    { key: 'type', label: 'record type', get: (p) => (v.records?.[p.record]?.typeName ? prettyEnum(v.records[p.record].typeName!) : '') },
    { key: 'offset', label: 'offset', get: (p) => (p.offset ? hx(p.offset) : '—'), mono: true, sort: (p) => p.offset },
    { key: 'count', label: 'count', get: (p) => p.count, num: true },
    { key: 'centre', label: 'centre (x, y, z)', get: (p) => (p.points[0] ? `${p.points[0].x}, ${p.points[0].y}, ${p.points[0].z}` : ''), mono: true },
    { key: 'radius', label: 'radius', get: (p) => (p.points[0] ? p.points[0].param * 8 : ''), num: true, title: 'point 0 param * 8' },
    {
      key: 'way',
      label: 'waypoints (x, y, z @ speed)',
      get: (p) => p.points.slice(1).map((q) => `${q.x},${q.y},${q.z}@${q.param}`).join('  '),
      mono: true,
    },
  ];
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          Level <b>{v.levelName ? prettyEnum(v.levelName) : v.level}</b>
        </span>
        <span>
          <b>{v.entries}</b> entries
        </span>
        <span>
          <b>{v.withPath}</b> paths
        </span>
      </div>
      {withPts.length > 0 && (
        <Card title="Top-down (X/Z) · centres, area radius and waypoints">
          <Plot points={points} lines={lines} circles={circles} sel={sel} onSel={setSel} />
        </Card>
      )}
      <Card title="PathTableEntry[] / PathPoint[]">
        <DataTable cols={cols} rows={v.paths} sel={selRecord} rowKey={(p) => p.record} onSel={(rec) => setSel(withPts.findIndex((p) => p.record === rec))} />
      </Card>
    </div>
  );
}
