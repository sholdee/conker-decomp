// Spawn records view: a top-down plot of the level's records (with their bank 0x10 paths) and the full table.

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { prettyEnum } from '../../core/banks.ts';
import { Card, DataTable, hx, type Col } from '../datakit/Table.tsx';
import { Plot, type PlotLine, type PlotPoint } from '../datakit/Plot.tsx';
import '../datakit/datakit.css';
import type { SpawnRecord, SpawnRecordsValue } from './index.ts';

const nm = (s?: string) => (s ? prettyEnum(s) : '');

export default function SpawnRecordsView({ decoded, open }: ViewProps<SpawnRecordsValue>) {
  const v = decoded.value;
  const [sel, setSel] = useState<number | undefined>(undefined);
  // Colour by model type: the most common types get their own colour.
  const groups = useMemo(() => {
    const top = [...v.types].sort((a, b) => b.count - a.count).slice(0, 7);
    const m = new Map(top.map((t, i) => [t.type, i]));
    return { m, legend: [...top.map((t, i) => ({ group: i, label: `${nm(t.name) || t.type} (${t.count})` })), ...(v.types.length > 7 ? [{ group: 7, label: 'other' }] : [])] };
  }, [v]);
  const points: PlotPoint[] = useMemo(
    () =>
      v.records.map((r) => ({
        x: r.x,
        z: r.z,
        group: groups.m.get(r.type) ?? 7,
        heading: r.angleDeg,
        label: `#${r.index} ${nm(r.typeName) || 'type ' + r.type}\nx ${r.x}  y ${r.y}  z ${r.z}\nunique_id ${r.unique_id}  ${nm(r.interactionName) || 'state ' + r.interaction_state}`,
      })),
    [v, groups],
  );
  const lines: PlotLine[] = useMemo(
    () =>
      (v.paths?.paths ?? [])
        .filter((p) => p.points.length > 1)
        .map((p) => ({ pts: p.points.slice(1), group: groups.m.get(v.records[p.record]?.type) ?? 7, dashed: true, arrows: true })),
    [v, groups],
  );
  const cols: Col<SpawnRecord>[] = [
    { key: 'index', label: '#', get: (r) => r.index, num: true },
    { key: 'type', label: 'type', get: (r) => (r.type === 0xff ? 'none' : `${nm(r.typeName) || '?'} (${r.type})`), sort: (r) => r.type },
    { key: 'x', label: 'x', get: (r) => r.x, num: true },
    { key: 'y', label: 'y', get: (r) => r.y, num: true },
    { key: 'z', label: 'z', get: (r) => r.z, num: true },
    { key: 'angle', label: 'angle', get: (r) => r.angle, num: true, title: 'high byte of the facing angle' },
    { key: 'uid', label: 'unique_id', get: (r) => r.unique_id, num: true, title: 'script id (collision_findSpawnById)' },
    { key: 'state', label: 'interaction_state', get: (r) => `${nm(r.interactionName?.replace(/^ACTOR_TYPE_/, ''))} (${r.interaction_state})`, sort: (r) => r.interaction_state },
    { key: 'flags', label: 'flags', get: (r) => hx(r.flags, 4), mono: true },
    { key: 'removed', label: 'removed', get: (r) => r.removed, num: true },
    { key: 'unk5', label: 'unk5', get: (r) => r.unk5, num: true },
    { key: 'intelwalk', label: 'intelwalk', get: (r) => r.intelwalk, num: true },
    { key: 'unkE', label: 'unkE', get: (r) => hx(r.unkE, 2), mono: true },
    { key: 'turn', label: 'turnRate', get: (r) => r.turnRate, num: true },
    { key: 'unk10', label: 'unk10', get: (r) => r.unk10, num: true },
    { key: 'family', label: 'family', get: (r) => r.family, num: true },
    { key: 'unk12', label: 'unk12', get: (r) => r.unk12, num: true },
    { key: 'att', label: 'attachedObject', get: (r) => r.attachedObject, num: true },
    { key: 'unk14', label: 'unk14', get: (r) => r.unk14, num: true },
    { key: 'objFlags', label: 'objFlags', get: (r) => hx(r.objFlags, 8), mono: true },
    { key: 'near', label: 'nearRangeDefault', get: (r) => r.nearRangeDefault, num: true },
    { key: 'sight', label: 'sightRange', get: (r) => r.sightRange, num: true },
    { key: 'xzs', label: 'xz_scale', get: (r) => +r.xz_scale.toFixed(4), num: true },
    { key: 'ys', label: 'y_scale', get: (r) => +r.y_scale.toFixed(4), num: true },
    { key: 'ps', label: 'partSet', get: (r) => (r.partSet ? `${r.partSet}${r.partSetName ? ' ' + nm(r.partSetName.replace(/^PART_SET_/, '')) : ''}` : ''), sort: (r) => r.partSet },
    { key: 'cr', label: 'cullRadius', get: (r) => r.cullRadius, num: true },
    { key: 'cd', label: 'cullDistance', get: (r) => r.cullDistance, num: true },
    { key: 'keep', label: 'keepTime', get: (r) => r.keepTime, num: true },
    { key: 'ml', label: 'maxLights', get: (r) => r.maxLights, num: true },
    { key: 'pad', label: 'pad16/pad1E', get: (r) => `${hx(r.pad16, 4)} ${hx(r.pad1E, 4)}`, mono: true },
  ];
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          Level <b>{nm(v.levelName) || v.level}</b>
        </span>
        <span>
          <b>{v.records.length}</b> records
        </span>
        <span>
          <b>{v.types.length}</b> model types
        </span>
        {v.paths && (
          <span>
            <b>{v.paths.withPath}</b> with a path
          </span>
        )}
      </div>
      {v.records.length === 0 ? (
        <div class="dk-muted">This level has no spawn records of its own.</div>
      ) : (
        <>
          <Card title="Top-down (X/Z)">
            <Plot points={points} lines={lines} sel={sel} onSel={setSel} legend={groups.legend} />
          </Card>
          <Card title="SpawnRecord[]">
            <DataTable cols={cols} rows={v.records} sel={sel} onSel={setSel} rowKey={(r) => r.index} />
          </Card>
          <Card title="Model types">
            <DataTable
              cols={[
                { key: 'type', label: 'type', get: (t) => t.type, num: true },
                { key: 'name', label: 'CharacterType', get: (t) => nm(t.name) },
                { key: 'count', label: 'records', get: (t) => t.count, num: true },
                {
                  key: 'snd',
                  label: 'sound table (bank 0x12)',
                  get: (t) =>
                    t.soundTable ? (
                      <button class="dk-link" onClick={() => open(t.soundTable!)}>
                        {t.soundTable}
                      </button>
                    ) : (
                      ''
                    ),
                },
              ]}
              rows={v.types}
            />
          </Card>
        </>
      )}
    </div>
  );
}
