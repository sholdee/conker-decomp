// inst/<n>: an instrument: its key map across the keyboard, and each sound with waveform and play.

import { useState } from 'preact/hooks';
import { usePlayPause } from '../../../ui/keys.ts';
import type { ViewProps } from '../../../ui/views.ts';
import type { InstrumentValue } from '../index.ts';
import { hex, KeyBar, loopOf, secs, SoundFacts, usePlayer, us, Waveform } from './common.tsx';
import { rowNav } from '../../../ui/rows.ts';

export default function InstrumentView({ decoded, open }: ViewProps<InstrumentValue>) {
  const v = decoded.value;
  const i = v.info;
  const [sel, setSel] = useState(0);
  const { playing, toggle } = usePlayer();
  const cur = v.sounds[sel];
  // Space plays the selected sound (as its Play button does).
  usePlayPause(cur ? () => toggle(String(sel), cur, { loop: true, gamePitch: true }) : undefined);
  return (
    <div class="au">
      <div class="au-facts">
        <span>
          Program<b>{i.index & 127}</b>
        </span>
        <span>
          Bank<b>{i.index >> 7}</b>
        </span>
        <span>
          Volume<b>{i.volume}</b>
        </span>
        <span>
          Pan<b>{i.pan}</b>
        </span>
        <span>
          Priority<b>{i.priority}</b>
        </span>
        <span>
          Bend range<b>{i.bendRange} cents</b>
        </span>
        <span>
          Tremolo<b>{i.trem.join(' / ')}</b>
        </span>
        <span>
          Vibrato<b>{i.vib.join(' / ')}</b>
        </span>
        <span>
          Blob<b>
            {hex(i.at)}
            {i.dmaSize ? `, DMA ${i.dmaSize} B` : ''}
          </b>
        </span>
      </div>
      <div class="au-card">
        <h3>Sounds ({v.sounds.length})</h3>
        <table class="au-table">
          <thead>
            <tr>
              <th />
              <th>#</th>
              <th class="keys">Keys (0–127)</th>
              <th class="num">Base</th>
              <th class="num">Detune</th>
              <th>Velocity</th>
              <th class="num">Length</th>
              <th>Loop</th>
              <th>Attack / decay / release</th>
            </tr>
          </thead>
          <tbody>
            {v.sounds.map((s, k) =>
              s ? (
                <tr key={k} class={k === sel ? 'sel click' : 'click'} onClick={() => setSel(k)} {...rowNav(k === sel, () => setSel(k))}>
                  <td>
                    <button
                      class="btn small"
                      onClick={(e) => {
                        e.stopPropagation();
                        setSel(k);
                        toggle(String(k), s, { loop: true, gamePitch: true });
                      }}
                    >
                      {playing === String(k) ? 'Stop' : 'Play'}
                    </button>
                  </td>
                  <td>{k}</td>
                  <td>
                    <KeyBar keyMin={s.keyMap.keyMin} keyMax={s.keyMap.keyMax} keyBase={s.keyMap.keyBase} />
                  </td>
                  <td class="num">{s.keyMap.keyBase}</td>
                  <td class="num">{s.keyMap.detune}</td>
                  <td>
                    {s.keyMap.velocityMin}–{s.keyMap.velocityMax}
                  </td>
                  <td class="num">{secs(s.pcm.length, s.rate)}</td>
                  <td>{loopOf(s) ? 'yes' : '–'}</td>
                  <td>
                    {us(s.envelope.attackTime)} / {us(s.envelope.decayTime)} / {us(s.envelope.releaseTime)}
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
        <p class="au-note">Play uses the sound's base key (detune applied) and holds its loop, as a held note does.</p>
      </div>
      {cur && (
        <div class="au-card">
          <h3>Sound {sel}</h3>
          <Waveform pcm={cur.pcm} loop={loopOf(cur)} playing={playing === String(sel)} rate={cur.rate} />
          <SoundFacts s={cur} rate={cur.rate} sfx={false} />
        </div>
      )}
      <div class="au-card">
        <h3>Used by</h3>
        {v.usedBy.length ? (
          <div class="btns">
            {v.usedBy.map((n) => (
              <button class="btn small" key={n} onClick={() => open(`seq/${n}`)}>
                Sequence {n}
              </button>
            ))}
          </div>
        ) : (
          <span class="au-note">No sequence selects this program.</span>
        )}
      </div>
    </div>
  );
}
