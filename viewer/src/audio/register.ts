// Plugs the game synth into the sequence view's hook (formats/audio/views/synth.ts). Loaded with that
// view (see ui/views.ts), so the Play button of a sequence goes through the game's own player.

import { registerSequenceSynth } from '../formats/audio/views/synth.ts';
import { GameSynth } from './synth.ts';

registerSequenceSynth({
  name: "the game's own synthesizer and Rare's audio microcode",
  async play(client, seqAsset) {
    // Sequence assets are 'seq/<n>' (formats/audio/shared.ts:seqId); n indexes the sequence table.
    const sequence = Number(seqAsset.split('/').pop());
    const synth = GameSynth.shared(client);
    await synth.playSequence(sequence);
    let ended: (() => void) | undefined;
    let live = true;
    // The shared synth is playing something else, or went idle: this handle's sequence is over.
    const off = synth.subscribe((s) => {
      if (!live || s.phase === 'loading') return;
      if (!s.running || s.current !== `sequence:${sequence}`) {
        live = false;
        queueMicrotask(() => off());
        ended?.();
      }
    });
    return {
      stop() {
        if (!live) return;
        live = false;
        off();
        synth.stop();
      },
      onEnd(cb) {
        ended = cb;
      },
    };
  },
});
