// snd/<k>: one sound effect: waveform, loop, playback and its bank fields.

import { useState } from 'preact/hooks';
import { keyProps, usePlayPause } from '../../../ui/keys.ts';
import type { ViewProps } from '../../../ui/views.ts';
import type { SoundValue } from '../index.ts';
import { loopOf, secs, SoundFacts, usePlayer, Waveform } from './common.tsx';

export default function SoundView({ decoded, open }: ViewProps<SoundValue>) {
  const v = decoded.value;
  const s = v.sound;
  const [loop, setLoop] = useState(true);
  const [game, setGame] = useState(true);
  const { playing, toggle } = usePlayer();
  const lp = loopOf(s);
  const check = s.loopCheck;
  const play = () => toggle('x', s, { loop: loop && !!lp, gamePitch: game });
  usePlayPause(play);
  return (
    <div class="au">
      <div class="au-facts">
        <span>
          Length<b>{secs(s.pcm.length, s.rate)}</b>
        </span>
        <span>
          Rate<b>{s.rate} Hz</b>
        </span>
        <span>
          Game pitch<b>×{s.ratio.toFixed(3)}</b>
        </span>
        <span>
          Loop<b>{lp ? `${lp.start}–${lp.end}` : 'none'}</b>
        </span>
      </div>
      <Waveform pcm={s.pcm} loop={lp} playing={playing === 'x'} rate={s.rate} />
      <div class="au-tools">
        <button class="btn primary au-play" onClick={play} {...keyProps('play', playing === 'x' ? 'Stop' : 'Play')}>
          {playing === 'x' ? 'Stop' : 'Play'}
        </button>
        <button class="btn small" aria-pressed={loop} disabled={!lp} onClick={() => setLoop(!loop)}>
          Loop
        </button>
        <div class="seg">
          <button aria-pressed={game} onClick={() => setGame(true)} title="the sound player's pitch ratio from keyBase and detune">
            Game pitch
          </button>
          <button aria-pressed={!game} onClick={() => setGame(false)}>
            Stored rate
          </button>
        </div>
        {s.padded && (
          <span class="au-note">
            The loop ends {s.padded} samples past the wave data; the game plays zeros there, as here.
          </span>
        )}
        {check && (
          <span class="au-note">
            {'error' in check
              ? check.error
              : check.maxDiff === 0
                ? 'Loop state matches the linear decode exactly.'
                : `Stored loop state differs from the linear decode by up to ${check.maxDiff}.`}
          </span>
        )}
      </div>
      <SoundFacts s={s} rate={s.rate} sfx />
      {v.sharedWith.length > 0 && (
        <div class="au-card">
          <h3>Same wave data</h3>
          <div class="btns">
            {v.sharedWith.map((u) => {
              const [kind, n] = u.split(' ');
              const id = kind === 'sound' ? `snd/${n}` : `inst/${n}`;
              return (
                <button class="btn small" key={u} onClick={() => open(id)}>
                  {u}
                </button>
              );
            })}
          </div>
        </div>
      )}
    </div>
  );
}
