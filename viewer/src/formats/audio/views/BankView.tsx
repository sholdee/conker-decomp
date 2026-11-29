// The ALBankFile: instrument list -> sounds -> key map / envelope / sample, with playback.

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../../ui/views.ts';
import type { BankValue, InstrumentValue, SoundInfo, SoundValue } from '../index.ts';
import { KeyBar, secs, SoundFacts, usePlayer, us } from './common.tsx';
import { rowNav } from '../../../ui/rows.ts';

const PAGE = 250;

export default function BankView({ decoded, client, open }: ViewProps<BankValue>) {
  const v = decoded.value;
  const [inst, setInst] = useState(v.instruments.findIndex((x, i) => x && i > 0) > 0 ? 1 : 0);
  const [filter, setFilter] = useState('');
  const [limit, setLimit] = useState(PAGE);
  const [detail, setDetail] = useState<number | null>(null);
  const { playing, toggle, stop } = usePlayer();
  const info = v.instruments[inst];
  const sfx = inst === 0;

  const rows = useMemo(() => {
    const all = (info?.sounds ?? []).map((s, k) => ({ s, k }));
    const q = filter.trim();
    return q ? all.filter(({ k }) => String(k).startsWith(q)) : all;
  }, [info, filter]);
  // The tab stop of the sound rows: the open one, else the first shown.
  const shown = rows.slice(0, limit).filter((r) => r.s);
  const tabK = shown.some((r) => r.k === detail) ? detail : shown[0]?.k;

  const play = async (s: SoundInfo, k: number) => {
    const key = `${inst}/${k}`;
    if (playing === key) return stop();
    const d = await client.decode(s.asset);
    const p = sfx ? (d.value as SoundValue).sound : (d.value as InstrumentValue).sounds[k];
    if (p) toggle(key, p, { loop: true, gamePitch: true });
  };

  return (
    <div class="au">
      <div class="au-facts">
        <span>
          Revision<b>'B1'</b>
        </span>
        <span>
          Banks<b>{v.banks}</b>
        </span>
        <span>
          Instruments<b>{v.instCount}</b>
        </span>
        <span>
          Sample rate<b>{v.sampleRate} Hz</b>
        </span>
        <span>
          Sound effects<b>{v.instruments[0]?.sounds.length ?? 0}</b>
        </span>
      </div>
      <div class="au-split">
        <div class="au-list" role="listbox" aria-label="instruments">
          {v.instruments.map((x, i) =>
            x ? (
              <button
                key={i}
                aria-pressed={i === inst}
                onClick={() => {
                  setInst(i);
                  setDetail(null);
                  setLimit(PAGE);
                }}
              >
                {i === 0 ? 'Sound effects' : `Instrument ${i}`}
                <span class="m">{x.sounds.length}</span>
              </button>
            ) : (
              <button key={i} disabled>
                {i} (empty)
              </button>
            ),
          )}
        </div>
        <div style={{ minWidth: 0, display: 'flex', flexDirection: 'column', gap: '10px' }}>
          {info && (
            <div class="au-tools">
              <b>{sfx ? 'Instrument 0: sound effects' : `Instrument ${inst}`}</b>
              {!sfx && (
                <>
                  <span class="au-note">
                    program {inst & 127}, bank {inst >> 7} · volume {info.volume} · pan {info.pan} · bend {info.bendRange} cents
                  </span>
                  <button class="btn small" onClick={() => open(`inst/${inst}`)}>
                    Open instrument
                  </button>
                </>
              )}
              {sfx && (
                <input class="search" style={{ maxWidth: '160px' }} placeholder="Sound number…" value={filter} onInput={(e) => setFilter((e.target as HTMLInputElement).value)} />
              )}
              {!sfx && (v.usedBy[inst]?.length ?? 0) > 0 && <span class="au-note">used by {v.usedBy[inst].length} sequences</span>}
            </div>
          )}
          <div class="au-scroll">
            <table class="au-table">
              <thead>
                <tr>
                  <th />
                  <th>#</th>
                  {sfx ? <th class="num">keyBase</th> : <th class="keys">Keys</th>}
                  <th class="num">Detune</th>
                  <th class="num">Length</th>
                  <th>Loop</th>
                  <th>Envelope (A / D / R)</th>
                  <th>Wave</th>
                  <th />
                </tr>
              </thead>
              <tbody>
                {rows.slice(0, limit).map(({ s, k }) =>
                  s ? (
                    <tr
                      key={k}
                      class={detail === k ? 'sel click' : 'click'}
                      onClick={() => setDetail(detail === k ? null : k)}
                      {...rowNav(k === tabK, () => setDetail(detail === k ? null : k))}
                    >
                      <td>
                        <button
                          class="btn small"
                          onClick={(e) => {
                            e.stopPropagation();
                            void play(s, k);
                          }}
                        >
                          {playing === `${inst}/${k}` ? 'Stop' : 'Play'}
                        </button>
                      </td>
                      <td>{k}</td>
                      {sfx ? (
                        <td class="num">{s.keyMap.keyBase}</td>
                      ) : (
                        <td>
                          <KeyBar keyMin={s.keyMap.keyMin} keyMax={s.keyMap.keyMax} keyBase={s.keyMap.keyBase} />
                        </td>
                      )}
                      <td class="num">{s.keyMap.detune}</td>
                      <td class="num">{secs(s.wave.samples, v.sampleRate)}</td>
                      <td>{s.wave.loop ? 'yes' : '–'}</td>
                      <td>
                        {us(s.envelope.attackTime)} / {us(s.envelope.decayTime)} / {us(s.envelope.releaseTime)}
                      </td>
                      <td class="mono">0x{s.wave.base.toString(16)}</td>
                      <td>
                        <button
                          class="btn small"
                          onClick={(e) => {
                            e.stopPropagation();
                            open(s.asset);
                          }}
                        >
                          Open
                        </button>
                      </td>
                    </tr>
                  ) : (
                    <tr key={k}>
                      <td />
                      <td>{k}</td>
                      <td colSpan={7} class="error">
                        did not parse
                      </td>
                    </tr>
                  ),
                )}
              </tbody>
            </table>
            {rows.length > limit && (
              <div style={{ padding: '8px' }}>
                <button class="btn small" onClick={() => setLimit(limit + PAGE)}>
                  Show more ({rows.length - limit} left)
                </button>
              </div>
            )}
          </div>
          {detail !== null && info?.sounds[detail] && <SoundFacts s={info.sounds[detail]!} rate={v.sampleRate} sfx={sfx} />}
        </div>
      </div>
    </div>
  );
}
