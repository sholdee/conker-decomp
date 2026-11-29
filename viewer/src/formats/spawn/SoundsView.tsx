// Model sound table view (bank 0x12): the gSpawnModelData entries event sound ids 2000+ resolve to.

import type { ViewProps } from '../../ui/views.ts';
import { prettyEnum } from '../../core/banks.ts';
import { Card, DataTable, hx } from '../datakit/Table.tsx';
import '../datakit/datakit.css';
import type { SoundTableValue } from './index.ts';

export default function SpawnSoundsView({ decoded }: ViewProps<SoundTableValue>) {
  const v = decoded.value;
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          Model <b>{v.typeName ? prettyEnum(v.typeName) : v.type}</b> ({v.type})
        </span>
        <span>
          <b>{v.sounds.filter((s) => s.raw).length}</b> of {v.sounds.length} slots set
        </span>
      </div>
      <Card title="Sound commands (event_resolveSoundCommand)">
        <DataTable
          cols={[
            { key: 'slot', label: 'slot', get: (s) => s.slot, num: true },
            { key: 'ev', label: 'event id', get: (s) => s.eventId, num: true },
            { key: 'raw', label: 'word', get: (s) => hx(s.raw, 8), mono: true },
            { key: 'snd', label: 'sound', get: (s) => (s.raw ? s.sound : '—'), num: true },
            { key: 'var', label: 'variants', get: (s) => (s.raw ? s.variants : ''), num: true },
            { key: 'ch', label: 'chance /256', get: (s) => (s.raw && s.raw >>> 16 ? s.chance : ''), num: true },
            { key: 'b21', label: 'bit 21', get: (s) => (s.skipIfBusy ? 'set' : ''), title: 'skip-while-busy on the event word; no effect in an entry' },
          ]}
          rows={v.sounds}
        />
      </Card>
    </div>
  );
}
