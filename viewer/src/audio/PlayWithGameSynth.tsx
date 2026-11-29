// "Play with game synth": a button pair that any view can embed to hear something through the game's own
// synthesizer and Rare's microcode (src/audio/engine.ts), and to save it as WAV.
//
//   <PlayWithGameSynth client={props.client} what={{ sequence: 12 }} />
//   <PlayWithGameSynth client={props.client} what={{ sound: 40 }} seconds={3} />
//   <PlayWithGameSynth client={props.client} what={{ note: { program: 5, key: 60, seconds: 1 } }} />
//
// All instances on a page share one engine (GameSynth.shared), so starting one stops the other's sequence.

import { useEffect, useState } from 'preact/hooks';
import type { Client } from '../ui/client.ts';
import { saveBlob } from '../ui/download.ts';
import type { RenderWhat } from './engine.worker.ts';
import { GameSynth, type SynthState } from './synth.ts';
import './synth.css';

export interface PlayWithGameSynthProps {
  client: Client;
  what: RenderWhat;
  /** Length of the WAV export. Default: 60 s for a sequence, 4 s otherwise. */
  seconds?: number;
  /** File name stem of the WAV export. */
  name?: string;
  /** Button text. Default "Play with game synth". */
  label?: string;
}

const keyOf = (w: RenderWhat): string =>
  'sequence' in w ? `sequence:${w.sequence}` : 'sound' in w ? `sound:${w.sound}` : `note:${w.note.program}:${w.note.key}`;

/** Subscribes a component to the shared synth's state. */
export function useGameSynth(client: Client): [GameSynth, SynthState] {
  const synth = GameSynth.shared(client);
  const [state, setState] = useState<SynthState>(synth.state);
  useEffect(() => synth.subscribe(setState), [synth]);
  return [synth, state];
}

export function PlayWithGameSynth(props: PlayWithGameSynthProps) {
  const { what } = props;
  const [synth, state] = useGameSynth(props.client);
  const [busy, setBusy] = useState(false);
  const [done, setDone] = useState<string | null>(null);
  const key = keyOf(what);
  const active = state.running && state.current === key;
  const seconds = props.seconds ?? ('sequence' in what ? 60 : 4);

  const play = () => {
    if (active) return synth.stop();
    // A failed load rejects; the shared state shows the error, and the next click tries again.
    const shown = () => undefined;
    if ('sequence' in what) {
      synth.playSequence(what.sequence, { volume: what.volume, mutedChannels: what.mutedChannels }).catch(shown);
    } else if ('sound' in what) {
      synth.playSound(what.sound, what.opts).catch(shown);
    } else {
      const n = what.note;
      synth.noteOn(n.program, n.key, n.velocity).then(() => setTimeout(() => synth.noteOff(n.key), n.seconds * 1000), shown);
    }
  };
  const save = async () => {
    setBusy(true);
    setDone(null);
    try {
      const r = await synth.renderWav(what, seconds);
      saveBlob(`${props.name ?? key.replace(/:/g, '_')}.wav`, r.wav, 'audio/wav');
      setDone(`${seconds} s rendered in ${(r.ms / 1000).toFixed(2)} s (${(seconds / (r.ms / 1000)).toFixed(0)}× real time)`);
    } catch {
      /* the shared state shows the error */
    }
    setBusy(false);
  };

  return (
    <span class="gsynth">
      <button class="btn small" onClick={play} disabled={state.phase === 'loading'} aria-pressed={active}>
        {state.phase === 'loading' ? 'Loading…' : active ? '■ Stop' : `▶ ${props.label ?? 'Play with game synth'}`}
      </button>
      <button class="btn small" onClick={save} disabled={busy || state.phase === 'loading'} title={`Render ${seconds} s offline and save a WAV`}>
        {busy ? 'Rendering…' : 'WAV'}
      </button>
      {state.phase === 'error' && <span class="fine error">{state.error}</span>}
      {done && <span class="fine gsynth-done">{done}</span>}
    </span>
  );
}
