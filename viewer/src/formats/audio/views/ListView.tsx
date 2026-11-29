// Bank data, wave ROM and sequence file: a summary and a table whose rows open the derived assets.

import { useState } from 'preact/hooks';
import type { ViewProps } from '../../../ui/views.ts';
import type { ListValue } from '../index.ts';
import './audio.css';
import { rowNav } from '../../../ui/rows.ts';

const PAGE = 300;

export default function ListView({ decoded, open }: ViewProps<ListValue>) {
  const v = decoded.value;
  const [limit, setLimit] = useState(PAGE);
  const firstId = v.rows.findIndex((r) => r.id);
  return (
    <div class="au">
      <div>
        {v.summary.map((s) => (
          <p class="au-note" style={{ margin: '0 0 4px' }} key={s}>
            {s}
          </p>
        ))}
      </div>
      <div class="au-scroll">
        <table class="au-table">
          <thead>
            <tr>
              {v.columns.map((c) => (
                <th key={c}>{c}</th>
              ))}
              <th />
            </tr>
          </thead>
          <tbody>
            {v.rows.slice(0, limit).map((r, i) => (
              <tr key={i} class={r.id ? 'click' : ''} onClick={() => r.id && open(r.id)} {...(r.id ? rowNav(i === firstId, () => open(r.id!), false) : {})}>
                {r.cells.map((c, j) => (
                  <td key={j} class={typeof c === 'number' ? 'num' : ''}>
                    {typeof c === 'number' ? c.toLocaleString() : c}
                  </td>
                ))}
                <td>{r.id && <code>{r.id}</code>}</td>
              </tr>
            ))}
          </tbody>
        </table>
        {v.rows.length > limit && (
          <div style={{ padding: '8px' }}>
            <button class="btn small" onClick={() => setLimit(limit + PAGE)}>
              Show more ({v.rows.length - limit} left)
            </button>
          </div>
        )}
      </div>
    </div>
  );
}
