// Virtualized hex dump of an asset's stored or unpacked bytes, fetched from the worker in 64 KB pages.
// Bytes a decoder accounts for are tinted (green: decoded, grey: padding).

import { useEffect, useRef, useState } from 'preact/hooks';
import type { Range } from '../core/bytes.ts';
import type { Client } from './client.ts';

const LINE = 20;
const PAGE = 0x10000;

export function HexView(props: {
  client: Client;
  id: string;
  which: 'stored' | 'unpacked';
  size: number;
  /** Address shown for offset 0 (the ROM address for stored bytes). */
  base: number;
  covered?: Range[];
  padding?: Range[];
}) {
  const [pages, setPages] = useState<Map<number, Uint8Array>>(new Map());
  const [scroll, setScroll] = useState(0);
  const [height, setHeight] = useState(600);
  const ref = useRef<HTMLDivElement>(null);
  const loading = useRef(new Set<number>());

  useEffect(() => {
    setPages(new Map());
    loading.current.clear();
    if (ref.current) ref.current.scrollTop = 0;
    setScroll(0);
  }, [props.id, props.which]);

  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setHeight(el.clientHeight));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  const lines = Math.ceil(props.size / 16);
  const first = Math.max(0, Math.floor(scroll / LINE) - 5);
  const last = Math.min(lines, Math.ceil((scroll + height) / LINE) + 5);

  useEffect(() => {
    for (let p = Math.floor((first * 16) / PAGE); p <= Math.floor((last * 16) / PAGE); p++) {
      if (p * PAGE >= props.size || pages.has(p) || loading.current.has(p)) continue;
      loading.current.add(p);
      const id = props.id;
      props.client.bytes(id, props.which, p * PAGE, PAGE).then((b) => {
        if (id !== props.id) return;
        setPages((m) => new Map(m).set(p, b));
      });
    }
  }, [first, last, props.id, props.which, pages]);

  const byteAt = (o: number): number | undefined => pages.get(Math.floor(o / PAGE))?.[o % PAGE];
  const inR = (rs: Range[] | undefined, o: number) => !!rs && rs.some((r) => o >= r.start && o < r.end);
  const w = Math.max(6, (props.base + props.size).toString(16).length);

  const rows = [];
  for (let l = first; l < last; l++) {
    const o = l * 16;
    const hexParts = [];
    let asc = '';
    for (let k = 0; k < 16; k++) {
      const b = o + k < props.size ? byteAt(o + k) : undefined;
      const txt = b === undefined ? (o + k < props.size ? '..' : '  ') : b.toString(16).padStart(2, '0');
      const cls = inR(props.covered, o + k) ? 'cov' : inR(props.padding, o + k) ? 'pad' : undefined;
      hexParts.push(
        <span class={cls} key={k}>
          {txt}
        </span>,
        k === 7 ? '  ' : k < 15 ? ' ' : '',
      );
      asc += b === undefined ? ' ' : b >= 0x20 && b < 0x7f ? String.fromCharCode(b) : '·';
    }
    rows.push(
      <div class="hrow" style={{ top: `${l * LINE}px` }} key={l}>
        <span class="off">{(props.base + o).toString(16).toUpperCase().padStart(w, '0')}</span>
        <span>{hexParts}</span>
        <span class="asc">{asc}</span>
      </div>,
    );
  }

  return (
    <div class="viewer-body hex" ref={ref} onScroll={(e) => setScroll((e.currentTarget as HTMLDivElement).scrollTop)}>
      <div style={{ height: `${lines * LINE + 8}px`, position: 'relative' }}>{rows}</div>
    </div>
  );
}
