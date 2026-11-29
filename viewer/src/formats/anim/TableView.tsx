// View of a model's anim table (bank 0F): the character's clip list with playback, and the reactions, hit reactions
// and object scripts stored with it.

import { useEffect, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { ClipSummary, ClipUses } from './ClipView.tsx';
import type { AnimClipValue, AnimTableValue } from './index.ts';
import { SkeletonPlayer } from './SkeletonPlayer.tsx';
import { rowNav } from '../../ui/rows.ts';

const wrap = { display: 'flex', flexDirection: 'column', gap: '12px', padding: '16px' } as const;
const cols = { display: 'grid', gridTemplateColumns: 'minmax(260px, 340px) 1fr', gap: '16px', alignItems: 'start' } as const;
const list = { maxHeight: '560px', overflow: 'auto', border: '1px solid var(--line)', borderRadius: '6px' } as const;
const row = (sel: boolean) =>
  ({
    display: 'grid',
    gridTemplateColumns: '52px 1fr auto',
    gap: '8px',
    padding: '2px 8px',
    cursor: 'pointer',
    background: sel ? 'var(--sel)' : 'transparent',
    fontSize: '13px',
    fontVariantNumeric: 'tabular-nums',
  }) as const;
const table = { borderCollapse: 'collapse', fontSize: '13px', fontVariantNumeric: 'tabular-nums' } as const;
const cell = { padding: '2px 10px 2px 0', borderBottom: '1px solid var(--line)', textAlign: 'left', verticalAlign: 'top' } as const;
const hex = (n: number) => '0x' + n.toString(16).toUpperCase();

type Tab = 'clips' | 'reactions' | 'hits' | 'scripts';

export default function TableView({ decoded, client, open }: ViewProps<AnimTableValue>) {
  const v = decoded.value;
  const t = v.table;
  const [tab, setTab] = useState<Tab>('clips');
  const [sel, setSel] = useState(() => v.clipIds.findIndex(Boolean));
  const [clip, setClip] = useState<AnimClipValue | null>(null);
  const [err, setErr] = useState<string | null>(null);
  useEffect(() => {
    setClip(null);
    setErr(null);
    const id = v.clipIds[sel];
    if (!id) return;
    let live = true;
    client
      .decode(id)
      .then((d) => live && setClip(d.value as AnimClipValue))
      .catch((e: Error) => live && setErr(e.message));
    return () => {
      live = false;
    };
  }, [v, sel]);

  return (
    <div style={wrap}>
      <div class="fine">
        {v.modelName}: {t.entries.length} anims
        {v.group.length > 1 ? `, shared by ${v.group.map((g) => g.name).join(', ')}` : ''}
      </div>
      <div class="seg" role="group" aria-label="Table part">
        {(['clips', 'reactions', 'hits', 'scripts'] as Tab[]).map((k) => (
          <button aria-pressed={tab === k} onClick={() => setTab(k)}>
            {k[0].toUpperCase() + k.slice(1)} ({k === 'clips' ? t.entries.length : k === 'reactions' ? t.reactions.length : k === 'hits' ? t.hits.length : t.scripts.length})
          </button>
        ))}
      </div>
      {tab === 'clips' && (
        <div style={cols}>
          <div style={list} role="listbox" aria-label="Anims">
            {t.entries.map((e, i) => (
              <div role="option" aria-selected={i === sel} style={row(i === sel)} onClick={() => setSel(i)} {...rowNav(i === Math.max(0, sel), () => setSel(i))}>
                <span>{hex(i)}</span>
                <span>{e.asset >= 30000 ? <span class="fine">stop</span> : v.clipIds[i] ? `clip ${e.asset >> 1}` : <span class="fine">no clip {e.asset}</span>}</span>
                <span class="fine">{e.events.length > 1 ? `${e.events.length - 1} ev` : ''}</span>
              </div>
            ))}
          </div>
          <div style={{ display: 'flex', flexDirection: 'column', gap: '12px', minWidth: '0' }}>
            {err && <div class="empty error">{err}</div>}
            {!v.clipIds[sel] && <div class="empty">This entry has no clip.</div>}
            {clip && (
              <>
                <div class="fine">
                  Anim {hex(sel)}:{' '}
                  <a href="#" onClick={(e) => (e.preventDefault(), open(v.clipIds[sel]))}>
                    {v.clipIds[sel]}
                  </a>
                  {' · state proc '}
                  <code>{v.procs.state[t.entries[sel].state] || `#${t.entries[sel].state}`}</code>
                </div>
                <ClipSummary v={clip} />
                {clip.skeleton ? <SkeletonPlayer clip={clip} bones={clip.skeleton.bones} client={client} source={clip.skeleton.source} /> : <div class="empty">No skeleton.</div>}
                <ClipUses v={clip} />
              </>
            )}
          </div>
        </div>
      )}
      {tab === 'reactions' && (
        <table style={table}>
          <thead>
            <tr>
              {['#', 'Kind', 'Sound', 'unk8', 'Steps (anim, speed %, flags)'].map((x) => (
                <th style={cell}>{x}</th>
              ))}
            </tr>
          </thead>
          <tbody>
            {[...t.reactions, ...t.orphanReactions].map((r, i) => (
              <tr>
                <td style={cell}>{i < t.reactions.length ? i : `${i} (unused)`}</td>
                <td style={cell}>{r.kind}</td>
                <td style={cell}>{hex(r.sound)}</td>
                <td style={cell}>{r.unk8}</td>
                <td style={cell}>{r.steps.filter((s) => s.anim || s.speed).map((s) => `${hex(s.anim)} ${s.speed}% ${hex(s.flags)}`).join(' · ')}</td>
              </tr>
            ))}
          </tbody>
        </table>
      )}
      {tab === 'hits' && (
        <table style={table}>
          <thead>
            <tr>
              {['#', 'Kind', 'Handler', 'Sound', 'Damage/flags', 'XZ vel', 'Y vel', 'Gravity', 'Flags'].map((x) => (
                <th style={cell}>{x}</th>
              ))}
            </tr>
          </thead>
          <tbody>
            {t.hits.map((h, i) => (
              <tr>
                <td style={cell}>{i}</td>
                <td style={cell}>{hex(h.kind)}</td>
                <td style={cell}>
                  <code>{v.procs.hit[h.handler] || `#${h.handler}`}</code>
                </td>
                <td style={cell}>{hex(h.sound)}</td>
                <td style={cell}>{hex(h.unkF)}</td>
                <td style={cell}>{h.xzVelocity.toFixed(2)}</td>
                <td style={cell}>{h.yVelocity.toFixed(2)}</td>
                <td style={cell}>{h.gravity.toFixed(2)}</td>
                <td style={cell}>{hex(h.flags)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      )}
      {tab === 'scripts' && (
        <div style={{ display: 'flex', flexDirection: 'column', gap: '12px' }}>
          {t.scripts.map((s) => (
            <div>
              <div class="fine">
                Script id {s.id} at {hex(s.at)}
              </div>
              <pre style={{ margin: '0', fontFamily: 'var(--mono)', fontSize: '12px' }}>
                {s.tokens
                  .map((k) => ('label' in k ? `label ${hex(k.label)}:` : `  ${(v.procs.script[k.op] || `op ${k.op}`).padEnd(34)} ${k.args.map((x) => x.toString(16).padStart(2, '0')).join(' ')}`))
                  .join('\n')}
              </pre>
            </div>
          ))}
        </div>
      )}
    </div>
  );
}
