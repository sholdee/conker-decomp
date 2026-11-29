// A plain sortable table for decoded records. Rows are small (at most a few hundred), so no virtualization.

import type { ComponentChildren } from 'preact';
import { useEffect, useRef, useState } from 'preact/hooks';
import './datakit.css';

export interface Col<R> {
  key: string;
  label: string;
  /** Cell value; numbers right-align. */
  get: (r: R) => ComponentChildren;
  /** Sort key (defaults to the cell when it is a string or number). */
  sort?: (r: R) => number | string;
  num?: boolean;
  mono?: boolean;
  title?: string;
}

export function DataTable<R>(props: {
  cols: Col<R>[];
  rows: R[];
  sel?: number;
  onSel?: (i: number) => void;
  /** Index of a row (for selection) - defaults to the row's position. */
  rowKey?: (r: R, i: number) => number;
  maxHeight?: number;
}) {
  const [sort, setSort] = useState<{ key: string; dir: 1 | -1 } | null>(null);
  const wrap = useRef<HTMLDivElement>(null);
  const keyOf = props.rowKey ?? ((_r: R, i: number) => i);
  let order = props.rows.map((r, i) => ({ r, k: keyOf(r, i) }));
  if (sort) {
    const c = props.cols.find((x) => x.key === sort.key);
    if (c) {
      const sk = (r: R) => {
        if (c.sort) return c.sort(r);
        const v = c.get(r);
        return typeof v === 'number' || typeof v === 'string' ? v : '';
      };
      order = [...order].sort((a, b) => {
        const x = sk(a.r);
        const y = sk(b.r);
        return (x < y ? -1 : x > y ? 1 : 0) * sort.dir;
      });
    }
  }
  useEffect(() => {
    if (props.sel === undefined || !wrap.current) return;
    const tr = wrap.current.querySelector<HTMLTableRowElement>(`tr[data-k="${props.sel}"]`);
    tr?.scrollIntoView({ block: 'nearest' });
  }, [props.sel]);
  return (
    <div class="dk-tablewrap" ref={wrap} style={props.maxHeight ? { '--dk-max': `${props.maxHeight}px` } : undefined}>
      <table class="dk-table">
        <thead>
          <tr>
            {props.cols.map((c) => (
              <th
                key={c.key}
                class={c.num ? 'num' : undefined}
                title={c.title ?? 'Sort'}
                style={{ cursor: 'pointer' }}
                onClick={() => setSort((s) => (s?.key === c.key ? (s.dir === 1 ? { key: c.key, dir: -1 } : null) : { key: c.key, dir: 1 }))}
              >
                {c.label}
                {sort?.key === c.key ? (sort.dir === 1 ? ' ▲' : ' ▼') : ''}
              </th>
            ))}
          </tr>
        </thead>
        <tbody>
          {order.map(({ r, k }) => (
            <tr
              key={k}
              data-k={k}
              class={(props.sel === k ? 'sel ' : '') + (props.onSel ? 'clickable' : '')}
              onClick={() => props.onSel?.(k)}
              // A selectable row takes the keyboard focus and Enter or Space, like a button.
              tabIndex={props.onSel ? 0 : undefined}
              aria-selected={props.onSel ? props.sel === k : undefined}
              onKeyDown={props.onSel ? (e) => (e.key === 'Enter' || e.key === ' ') && (e.preventDefault(), props.onSel!(k)) : undefined}
            >
              {props.cols.map((c) => (
                <td key={c.key} class={c.num ? 'num' : c.mono ? 'mono' : undefined}>
                  {c.get(r)}
                </td>
              ))}
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}

export function Card(props: { title: ComponentChildren; right?: ComponentChildren; children: ComponentChildren }) {
  return (
    <section class="dk-card">
      <div class="dk-card-head">
        <h3>{props.title}</h3>
        <span class="spacer" />
        {props.right}
      </div>
      {props.children}
    </section>
  );
}

export const hx = (n: number, w = 0) => '0x' + (n >>> 0).toString(16).toUpperCase().padStart(w, '0');
