// Save data layout view: the bits each level's played-cutscene mask takes in a save file, and the save file's fields.

import type { ViewProps } from '../../ui/views.ts';
import { prettyEnum } from '../../core/banks.ts';
import { Card, DataTable, hx } from '../datakit/Table.tsx';
import '../datakit/datakit.css';
import type { SaveLayout } from './index.ts';

export default function SaveDataView({ decoded }: ViewProps<SaveLayout>) {
  const v = decoded.value;
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          <b>{v.entries.length}</b> levels
        </span>
        <span>
          <b>{v.totalBits}</b> bits; save_writeSlot stores <b>{v.packedBytes}</b> full bytes of the 69 it clears
        </span>
        {v.lostBits > 0 && (
          <span title="save_writeSlot writes a byte only when it fills and never flushes the last partial byte">
            <b>{v.lostBits}</b> trailing bits never saved:{' '}
            {v.lost.map((x) => `${x.levelName ? prettyEnum(x.levelName) : x.level} bit ${x.bit}`).join(', ')}
          </span>
        )}
      </div>
      <div class="dk-grid2">
        <Card title="gSaveEntryBits (per level)">
          <DataTable
            cols={[
              { key: 'l', label: 'level', get: (e) => e.level, num: true },
              { key: 'n', label: 'LevelId', get: (e) => (e.levelName ? prettyEnum(e.levelName) : '') },
              { key: 'b', label: 'bits', get: (e) => e.bits, num: true },
              { key: 'o', label: 'save byte.bit', get: (e) => (e.bits ? `${hx(0x33 + (e.bitOffset >> 3), 2)}.${7 - (e.bitOffset & 7)}` : ''), mono: true, sort: (e) => e.bitOffset },
              { key: 'c', label: 'cutscene slots (bank 0x06)', get: (e) => e.cutscenes ?? '', num: true, title: '1 + index of the last cutscene of the level' },
            ]}
            rows={v.entries}
            maxHeight={640}
          />
        </Card>
        <Card title="EEPROM save file (0x80 bytes)">
          <DataTable
            cols={[
              { key: 'o', label: 'offset', get: (f) => hx(f.offset, 2), mono: true, sort: (f) => f.offset },
              { key: 's', label: 'size', get: (f) => f.size, num: true },
              { key: 'n', label: 'field', get: (f) => <code>{f.name}</code> },
              { key: 'w', label: 'meaning', get: (f) => f.what },
            ]}
            rows={v.fields}
          />
        </Card>
      </div>
    </div>
  );
}
