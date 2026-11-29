// Views of the ROM structure assets: the cartridge header's fields, and the game code page table with a link from
// each page into the code view (game/code at the page's VRAM).

import { assetRoute, formatHash } from '../../ui/hashstate.ts';
import type { ViewProps } from '../../ui/views.ts';
import { Card, DataTable, hx } from '../datakit/Table.tsx';
import '../datakit/datakit.css';
import type { PageTable, RomHeader } from './index.ts';

export default function RomStructView(props: ViewProps<RomHeader | PageTable>) {
  const v = props.decoded.value;
  return v.kind === 'header' ? <HeaderView v={v} /> : <PageTableView v={v} open={props.open} />;
}

function HeaderView({ v }: { v: RomHeader }) {
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          <b>{v.title}</b> {v.gameCode} v{v.version}
        </span>
        <span>
          entry <b>{hx(v.entry, 8)}</b>
        </span>
        <span title="tools/n64crc.py's algorithm over ROM 0x1000-0x101000">
          CIC-6105 CRC <b>{v.crc.ok ? 'matches' : 'does not match'}</b>
        </span>
      </div>
      <Card title="Cartridge header (0x40 bytes)">
        <DataTable
          cols={[
            { key: 'o', label: 'offset', get: (f) => hx(f.offset, 2), mono: true, sort: (f) => f.offset },
            { key: 's', label: 'size', get: (f) => f.size, num: true },
            { key: 'n', label: 'field', get: (f) => <code>{f.name}</code> },
            { key: 'v', label: 'value', get: (f) => f.value, mono: true },
            { key: 'm', label: 'meaning', get: (f) => f.meaning },
            { key: 'r', label: 'read by', get: (f) => (f.reader === 'none' ? <span class="dk-muted">nothing</span> : f.reader) },
          ]}
          rows={v.fields}
        />
      </Card>
    </div>
  );
}

function PageTableView({ v, open }: { v: PageTable; open: (id: string) => void }) {
  const goto = (vram: number) => {
    // The code view reads `at` when it mounts (formats/code/View.tsx).
    location.hash = formatHash(assetRoute('game/code'), { at: vram.toString(16).toUpperCase() });
  };
  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          <b>{v.pages.length}</b> pages of 4 KB, VRAM {hx(v.pages[0]?.vram ?? 0, 8)}-{hx((v.pages.at(-1)?.vram ?? 0) + 0x1000, 8)}
        </span>
        <span>
          offsets XOR <b>{hx(v.key, 8)}</b>, relative to {hx(v.base, 6)}
        </span>
        <span>
          .data rzip at +{hx(v.dataOffset)} (ROM{' '}
          <button class="dk-link" onClick={() => open('game/data')}>
            {hx(v.dataRom, 6)}
          </button>
          )
        </span>
      </div>
      <Card title="Page offsets (gChunk0Offsets)">
        <DataTable
          cols={[
            { key: 'i', label: 'page', get: (p) => p.index, num: true },
            {
              key: 'va',
              label: 'VRAM',
              get: (p) => (
                <button class="dk-link" onClick={() => goto(p.vram)} title="Open this page in the code view">
                  {hx(p.vram, 8)}
                </button>
              ),
              sort: (p) => p.vram,
              mono: true,
            },
            { key: 'w', label: 'stored word', get: (p) => hx(p.word, 8), mono: true, sort: (p) => p.word },
            { key: 'o', label: 'offset', get: (p) => hx(p.offset, 6), mono: true, sort: (p) => p.offset },
            { key: 'r', label: 'ROM', get: (p) => hx(p.rom, 6), mono: true, sort: (p) => p.rom },
            { key: 's', label: 'stored', get: (p) => p.stored, num: true },
            { key: 'u', label: 'unpacked', get: (p) => p.unpacked, num: true },
          ]}
          rows={v.pages}
          maxHeight={640}
        />
      </Card>
    </div>
  );
}
