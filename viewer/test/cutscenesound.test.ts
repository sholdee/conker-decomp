// Cutscene sounds (event types 6 and 10): the 1-based game sound id and the instrument-0 sound it plays.
// src: src/game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent3 -> sound_addDynamicSound(value, ...);
//      src/init/Audio/DynamicSound/dynamicsound.c:sound_startVoice -> audio_playSound(gSoundBank, sound, ...);
//      src/libultra/audio/n_sndplayer.c:audio_playSound -> audio_allocSoundState(bank, soundId - 1)

import { describe, expect, it } from 'vitest';
import type { CutsceneValue } from '../src/formats/cutscene/index.ts';
import { SOUND_ID_LIMIT, soundBankIndex } from '../src/formats/cutscene/timeline.ts';
import { bankOf } from '../src/formats/audio/shared.ts';
import { explorer, hasRom } from './roms.ts';

describe('soundBankIndex (sound_startVoice, audio_playSound)', () => {
  it('maps the 1-based id to soundArray[id - 1] and drops 0 and ids >= 1763', () => {
    expect(soundBankIndex(0)).toBeNull();
    expect(soundBankIndex(1)).toBe(0);
    expect(soundBankIndex(92)).toBe(91);
    expect(soundBankIndex(SOUND_ID_LIMIT - 1)).toBe(SOUND_ID_LIMIT - 2);
    expect(soundBankIndex(SOUND_ID_LIMIT)).toBeNull();
    // sound_startVoice masks bit 15 off before the limit test and the call.
    expect(soundBankIndex(0x8001)).toBe(0);
  });
});

describe.skipIf(!hasRom('us'))('cutscene sounds on US', () => {
  it('plays a looping sample for most span sounds (type 10) and links snd/<id - 1>', async () => {
    const ex = await explorer('us');
    const sounds = bankOf(ex).banks[0]!.instruments[0]!.sounds;
    // A sample loops for ever when its ADPCM loop count is -1 (ALADPCMloop.count).
    const loops = (k: number | null) => k !== null && !!sounds[k]?.wave.loop && (sounds[k]!.wave.loop!.count | 0) === -1;
    const n = { span: 0, spanLoops: 0, spanLoopsNext: 0, toEnd: 0, toEndLoops: 0, toEndLoopsNext: 0, linked: 0, none: 0 };
    for (const a of ex.assets.values()) {
      if (a.format !== 'cutscene') continue;
      const v = (await ex.decode(a)).value as CutsceneValue;
      for (const c of v.timeline.sounds) {
        expect(c.bankIndex).toBe(soundBankIndex(c.sound));
        if (c.bankIndex === null) n.none++;
        else expect(c.bankIndex).toBeLessThan(sounds.length);
        const next = c.bankIndex === null ? null : c.bankIndex + 1;
        if (c.type === 10) {
          n.span++;
          if (loops(c.bankIndex)) n.spanLoops++;
          if (loops(next)) n.spanLoopsNext++;
        } else {
          n.toEnd++;
          if (loops(c.bankIndex)) n.toEndLoops++;
          if (loops(next)) n.toEndLoopsNext++;
        }
      }
      for (const t of v.timeline.tracks)
        for (const e of t.events) {
          if ((e.type !== 6 && e.type !== 10) || !e.refs) continue;
          expect(e.refs).toEqual([{ id: `snd/${soundBankIndex(e.value)}`, rel: 'sound' }]);
          n.linked++;
        }
    }
    // The span sounds, which the game stops at their end event, are the looping samples under id - 1; one sound
    // further on (the explorer's earlier reading of the id) far fewer are, and many more of the sounds that play to
    // their end would loop for ever. 7 events name id 0 or an id of 1763 or more, which sound_startVoice drops.
    expect(n).toEqual({ span: 341, spanLoops: 279, spanLoopsNext: 115, toEnd: 5027, toEndLoops: 179, toEndLoopsNext: 472, linked: 5361, none: 7 });
  });
});
