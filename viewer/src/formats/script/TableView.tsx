// Task table view: one row per scene of the front end's list, with its start task and dependencies.

import type { ViewProps } from '../../ui/views.ts';
import { prettyEnum } from '../../core/banks.ts';
import { Card, DataTable, hx, type Col } from '../datakit/Table.tsx';
import '../datakit/datakit.css';
import type { TaskTableValue } from './index.ts';

type Scene = TaskTableValue['scenes'][number];

export default function TaskTableView({ decoded, open }: ViewProps<TaskTableValue>) {
  const v = decoded.value;
  const task = (s: Scene, k: number) => {
    const r = s.tasks[k];
    if (!r) return '';
    const text = `${r.index}${r.name ? ` · ${r.name}` : ''}`;
    return r.asset ? (
      <button class="dk-link" onClick={() => open(r.asset!)}>
        {text}
      </button>
    ) : (
      text
    );
  };
  const cols: Col<Scene>[] = [
    { key: 'slot', label: 'Slot', get: (s) => s.slot, num: true },
    ...(v.scenes.some((s) => s.name !== undefined) ? [{ key: 'name', label: 'Name (ECTS)', get: (s: Scene) => s.name ?? '' }] : []),
    { key: 'start', label: 'Start task (dependencies[0])', get: (s) => task(s, 0), sort: (s) => s.dependencies[0] ?? -1 },
    { key: 'level', label: 'Level', get: (s) => (s.tasks[0]?.levelName ? prettyEnum(s.tasks[0].levelName) : ''), sort: (s) => s.tasks[0]?.levelId ?? -1 },
    { key: 'spawn', label: 'Spawn point', get: (s) => s.tasks[0]?.spawnPoint ?? '', num: true },
    { key: 'score', label: 'Start score (unk0[0])', get: (s) => s.startScore ?? '', num: true },
    {
      key: 'more',
      label: 'Other dependencies',
      get: (s) => (
        <span class="dk-chips">
          {s.tasks.slice(1).map((_, k) => (
            <span key={k}>{task(s, k + 1)}</span>
          ))}
        </span>
      ),
      sort: (s) => s.dependencies.length,
    },
    { key: 'block', label: 'Block', get: (s) => `${hx(s.offset)} (${s.size} B, ${s.pairs.length} fixups)`, mono: true, sort: (s) => s.offset },
  ];
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          Category <b>{v.category}</b>
        </span>
        {v.title && (
          <span>
            title <b>{v.title}</b>
          </span>
        )}
        <span>
          <b>{v.scenes.length}</b> scenes in <b>{v.slots}</b> slots
        </span>
      </div>
      <Card title="Scenes (LoadedResource)">
        <DataTable cols={cols} rows={v.scenes} />
      </Card>
      <p class="fine" style={{ margin: 0 }}>
        A scene is selectable once every dependency's done bit is set (script_areResourceDepsLoaded). Starting it runs
        dependencies[0] at its level and spawn point and sets the score to unk0[0] (save_startListSelection).
      </p>
    </div>
  );
}
