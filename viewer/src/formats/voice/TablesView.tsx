// MP3 decoder tables view: the 34 Huffman tables (offsets, 8-bit lookup and trees) as tables.

import { useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import type { HuffTablesValue } from './huffman.ts';
import { rowNav } from '../../ui/rows.ts';

const cell = { padding: '3px 8px' };
const mono = { ...cell, fontFamily: 'var(--mono)' };

export default function TablesView({ asset, decoded, open }: ViewProps<HuffTablesValue>) {
  const v = decoded.value;
  const [sel, setSel] = useState(1);
  const [tab, setTab] = useState<'codes' | 'lookup'>(v.part === 'fast' ? 'lookup' : 'codes');
  const t = v.tables[sel];
  const showLookup = tab === 'lookup' && !!t.fast;
  const PART: Record<string, string> = {
    offsets: 's32 tree offsets, one per table (gMp3HuffTreeRoots, relocated by mp3_initTables)',
    fast: '8-bit lookup: value (y << 4 | x) and code length per table and next 8 bits (gMp3HuffLookup)',
    trees: '4-byte tree nodes {child0, child1, x, y}, walked bit by bit for codes over 8 bits (gMp3HuffTrees)',
    combined: 'offsets (0x0), 8-bit lookup (0x88) and trees (0x4488) in one file',
  };
  return (
    <div style={{ padding: '16px 20px', display: 'flex', flexDirection: 'column', gap: '14px' }}>
      <p class="fine" style={{ margin: 0 }}>
        {PART[v.part]}. The set decodes the 34 MPEG layer III Huffman tables: {v.treeBytes.toLocaleString()} bytes of trees
        {v.sentinel ? ', then one node no tree reaches {0, 0, −1, −1}' : ''}.
        {v.part !== 'combined' && (
          <>
            {' '}
            Other parts:{' '}
            {[4, 5, 6].map((i) => `t/${asset.path?.[0] ?? 23}/${i}`).map((id) => (
              <button class="btn small" style={{ marginRight: '4px' }} onClick={() => open(id)} key={id}>
                {id}
              </button>
            ))}
          </>
        )}
      </p>
      <div style={{ display: 'grid', gridTemplateColumns: 'minmax(460px, 1fr) minmax(320px, 1fr)', gap: '16px', alignItems: 'start' }}>
        <div style={{ border: '1px solid var(--line)', borderRadius: '6px', overflow: 'auto', maxHeight: '70vh' }}>
          <table style={{ borderCollapse: 'collapse', width: '100%', fontSize: '12.5px' }}>
            <thead>
              <tr style={{ position: 'sticky', top: '0', background: 'var(--panel-2)', textAlign: 'left' }}>
                {['Table', 'Tree offset', 'Nodes', 'Codes', 'Max len', 'Linbits', '8-bit hits'].map((h) => (
                  <th style={{ ...cell, fontWeight: 600 }} key={h}>
                    {h}
                  </th>
                ))}
              </tr>
            </thead>
            <tbody>
              {v.tables.map((r) => (
                <tr
                  key={r.index}
                  onClick={() => setSel(r.index)}
                  {...rowNav(r.index === sel, () => setSel(r.index))}
                  style={{ borderTop: '1px solid var(--line)', cursor: 'pointer', background: r.index === sel ? 'var(--sel)' : undefined }}
                >
                  <td style={cell}>
                    {r.label}
                    {r.sameTreeAs !== undefined ? <span class="fine"> = tree of {r.sameTreeAs}</span> : null}
                  </td>
                  <td style={mono}>{r.treeOffset === null ? '—' : '0x' + r.treeOffset.toString(16).toUpperCase()}</td>
                  <td style={mono}>{r.nodes || '—'}</td>
                  <td style={mono}>{r.codes.length || '—'}</td>
                  <td style={mono}>{r.maxLength || '—'}</td>
                  <td style={mono}>{r.linbits < 0 ? 'count1' : r.linbits}</td>
                  <td style={mono}>
                    {r.fastHits}
                    {r.fastMismatches ? <span class="error"> ({r.fastMismatches} bad)</span> : null}
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
        <div style={{ border: '1px solid var(--line)', borderRadius: '6px', overflow: 'auto', maxHeight: '70vh' }}>
          <div style={{ padding: '6px 10px', background: 'var(--panel-2)', fontSize: '13px', fontWeight: 600, position: 'sticky', top: '0', display: 'flex', alignItems: 'center', gap: '8px' }}>
            <span>
              {t.label}: {showLookup ? `${t.fastHits} of 256 lookup rows resolve a code` : `${t.codes.length} codes`}
            </span>
            <span class="spacer" />
            {t.fast && (
              <>
                <button class={'btn small' + (tab === 'codes' ? ' primary' : '')} onClick={() => setTab('codes')}>
                  Codes
                </button>
                <button class={'btn small' + (tab === 'lookup' ? ' primary' : '')} onClick={() => setTab('lookup')}>
                  8-bit lookup
                </button>
              </>
            )}
          </div>
          {showLookup && t.index === 0 ? (
            <div class="fine" style={{ padding: '10px' }}>
              Table 0's 256 rows are zero and never read: mp3_decodeHuffman zero-fills table 0 before any lookup (padding).
            </div>
          ) : showLookup ? (
            <table style={{ borderCollapse: 'collapse', width: '100%', fontSize: '12.5px' }}>
              <thead>
                <tr style={{ textAlign: 'left' }}>
                  {['Next 8 bits', 'Len', t.linbits < 0 ? 'vwxy' : 'x', t.linbits < 0 ? '' : 'y'].map((h, i) => (
                    <th style={{ ...cell, fontWeight: 600 }} key={i}>
                      {h}
                    </th>
                  ))}
                </tr>
              </thead>
              <tbody>
                {t.fast!.map((e) => {
                  const b = e.peek.toString(2).padStart(8, '0');
                  return (
                    <tr key={e.peek} style={{ borderTop: '1px solid var(--line)' }}>
                      <td style={mono}>
                        <b>{b.slice(0, e.length)}</b>
                        <span style={{ color: 'var(--muted)' }}>{b.slice(e.length)}</span>
                      </td>
                      {e.length === 0 ? (
                        <td style={{ ...cell, color: 'var(--muted)' }} colSpan={3}>
                          0: code longer than 8 bits, walk the tree
                        </td>
                      ) : (
                        <>
                          <td style={mono}>{e.length}</td>
                          <td style={mono}>{t.linbits < 0 ? e.x.toString(2).padStart(4, '0') : e.x}</td>
                          <td style={mono}>{t.linbits < 0 ? '' : e.y}</td>
                        </>
                      )}
                    </tr>
                  );
                })}
              </tbody>
            </table>
          ) : t.codes.length === 0 ? (
            <div class="fine" style={{ padding: '10px' }}>
              {t.index === 0 ? 'Table 0 has no codes: mp3_decodeHuffman zero-fills its region.' : t.fast ? 'Tree data is in t/23/6 (open it to list the codes). The rows of this file are under "8-bit lookup".' : 'Tree data is in t/23/6 (open it to list the codes).'}
            </div>
          ) : (
            <table style={{ borderCollapse: 'collapse', width: '100%', fontSize: '12.5px' }}>
              <thead>
                <tr style={{ textAlign: 'left' }}>
                  {[t.linbits < 0 ? 'vwxy' : 'x', t.linbits < 0 ? '' : 'y', 'Len', 'Code (first bit first)'].map((h, i) => (
                    <th style={{ ...cell, fontWeight: 600 }} key={i}>
                      {h}
                    </th>
                  ))}
                </tr>
              </thead>
              <tbody>
                {t.codes.map((c) => (
                  <tr key={c.bits} style={{ borderTop: '1px solid var(--line)' }}>
                    <td style={mono}>{t.linbits < 0 ? c.x.toString(2).padStart(4, '0') : c.x}</td>
                    <td style={mono}>{t.linbits < 0 ? '' : c.y}</td>
                    <td style={mono}>{c.bits.length}</td>
                    <td style={mono}>{c.bits}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          )}
        </div>
      </div>
    </div>
  );
}
