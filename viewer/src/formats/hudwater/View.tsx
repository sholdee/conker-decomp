// HUD water-stage shape view: the target vertex positions (front X/Y and top X/Z) and the table.

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { Card, DataTable } from '../datakit/Table.tsx';
import { Plot, type PlotPoint } from '../datakit/Plot.tsx';
import '../datakit/datakit.css';
import type { WaterShape, WaterBase } from './index.ts';

export default function HudWaterView({ decoded, open }: ViewProps<WaterShape>) {
  const v = decoded.value;
  const [sel, setSel] = useState<number | undefined>(undefined);
  const label = (p: WaterBase, i: number) => `vertex ${i}\nob ${p.ob.join(', ')}\ncn ${p.cn.join(', ')}`;
  // Vertex colour bands (hud_updateWaterSurface): < 208 tinted from the model, 208-219 and >= 220 set flat.
  const band = (i: number) => (i < 208 ? 0 : i < 220 ? 1 : 2);
  const front: PlotPoint[] = useMemo(() => v.verts.map((p, i) => ({ x: p.ob[0], z: p.ob[1], group: band(i), r: 2.5, label: label(p, i) })), [v]);
  const top: PlotPoint[] = useMemo(() => v.verts.map((p, i) => ({ x: p.ob[0], z: p.ob[2], group: band(i), r: 2.5, label: label(p, i) })), [v]);
  const legend = [
    { group: 0, label: 'vertices 0-207' },
    { group: 1, label: '208-219' },
    { group: 2, label: '220+' },
  ];
  const model = decoded.links?.[0];
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          <b>{v.verts.length}</b> vertices (WaterBase)
        </span>
        <span>
          blended from the rest shape of model <b>0x{v.model.toString(16).toUpperCase()}</b>
          {model && (
            <>
              {' '}
              <button class="dk-link" onClick={() => open(model.id)}>
                open
              </button>
            </>
          )}
        </span>
      </div>
      <div class="dk-grid2">
        <Card title="Front (X/Y)">
          <Plot points={front} sel={sel} onSel={setSel} legend={legend} axes={['X', 'Y']} up height={360} />
        </Card>
        <Card title="Top (X/Z)">
          <Plot points={top} sel={sel} onSel={setSel} legend={legend} height={360} hashKey="v2" />
        </Card>
      </div>
      <Card title="WaterBase[]">
        <DataTable
          cols={[
            { key: 'i', label: '#', get: (p: WaterBase & { i: number }) => p.i, num: true },
            { key: 'x', label: 'ob[0]', get: (p) => p.ob[0], num: true },
            { key: 'y', label: 'ob[1]', get: (p) => p.ob[1], num: true },
            { key: 'z', label: 'ob[2]', get: (p) => p.ob[2], num: true },
            { key: 'cn', label: 'cn (unused)', get: (p) => p.cn.join(' '), mono: true },
          ]}
          rows={v.verts.map((p, i) => ({ ...p, i }))}
          sel={sel}
          onSel={setSel}
          rowKey={(p) => p.i}
        />
      </Card>
    </div>
  );
}
