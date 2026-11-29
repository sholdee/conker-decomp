// The hook for music playback through the game's own synthesizer (UI side).
//
// Sequences are not played with a generic General MIDI synth: the music only sounds right through
// the game's n_audio player (n_csplayer.c, Rare's controllers in seqctrl.c, the envelopes, the
// reverb in n_reverb.c). A later wave compiles that code to WASM and registers it here; until then
// the sequence view shows its Play button disabled.
//
// What a synth gets: the Client (worker RPC) and the sequence's asset id. The bytes it needs are all
// reachable through client.bytes(): the bank file (t/23/0, unpacked), the bank data (t/23/1),
// the wave ROM (t/23/2) and the sequence itself (seq/<n>, its bytes in t/23/3), on ECTS bank 0x18.

import type { Client } from '../../../ui/client.ts';

export interface SequenceSynth {
  /** Shown next to the Play button. */
  name: string;
  /** Starts the sequence; resolves to a handle that stops it. */
  play(client: Client, seqAsset: string, opts: { loop: boolean }): Promise<{ stop(): void; onEnd?: (cb: () => void) => void }>;
}

let synth: SequenceSynth | null = null;
const listeners = new Set<() => void>();

export function registerSequenceSynth(s: SequenceSynth | null) {
  synth = s;
  for (const l of listeners) l();
}

export function sequenceSynth(): SequenceSynth | null {
  return synth;
}

export function onSynthChange(l: () => void): () => void {
  listeners.add(l);
  return () => listeners.delete(l);
}
