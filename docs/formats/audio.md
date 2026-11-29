# Audio: sound bank, wave ROM and sequences

Decoder: `viewer/src/formats/audio/`. Bank 0x17 (0x18 on ECTS) entries 0–3. All values are
big-endian. Paths are relative to `conker/`.

## How the game loads them (`src/init/Audio/SeqPlayer/seqplayer.c:audio_init`)

| entry | what | stored | loaded by |
|---|---|---|---|
| 0 | `ALBankFile` ("B1") | rzip | `rom_loadPathInto`, then `alBnkfNew(bankFile, waveBase, bankAddress)` |
| 1 | bank data: instrument and sound-effect blobs | raw | never as a whole: `bankAddress = rom_findPath(0, 2, 0x17, 1)`; blobs are DMA'd on demand |
| 2 | wave ROM: VADPCM sample data | raw | `driverConfig.waveRom` / `soundConfig.waveRom`; the sample DMA cache reads it |
| 3 | `ALSeqFile` ("S1") | raw | header by `rom_readLarge`, `alSeqFileNew(gSeqFile, sequenceAddress)`; each sequence by `audio_playSequence` |

`gSoundBank = bankFile->bankArray[0]` is the only bank used. Instrument 0 is the sound-effect
"instrument" of the sound player (`n_sndplayer.c`); instruments 1..N are the music instruments of
the sequence players (`n_csplayer.c`).

## ROM references (Rare's lazy bank)

`alBnkfNew` (`src/libultra/audio/bnkf.c`) relocates `bankArray[]`, then in each bank
(`_bnkfPatchBank`):

- `percussion` and `instArray[0]` by the file address (they live in entry 0);
- every other `instArray[i]` by `(bankAddress & ~7) << 5` (it stays a "ROM reference");
- the percussion's `soundArray[0]` and every `soundArray[k]` of instrument 0, likewise
  (`func_10012B84`, `func_10012BD0`).

A ROM reference has bit 0 set. `audio_fetchBank` (`src/init/Audio/AudioMgr/audiomgr.c`) DMAs
from `(value >> 5) & ~7` and the size comes from the low byte:

| mode | used for | size |
|---|---|---|
| 0 | one sound | `(value & 0xFF) + 1` |
| 1 | one instrument | `(value & 0xFE) << 6` (a multiple of 128; the blob is often shorter) |

So in the file, `value = (offset_in_entry_1 << 5) | size_bits`, with the offset 8-aligned. The
mode-1 DMA size can run past the blob into the next one; that is harmless.

After the DMA, `audio_updateBanks` adds the buffer address to each `soundArray[]` entry of an
instrument. On a program change, `audio_loadChannelProgram` (`n_seqplayer.c`) relocates each sound
whose `envelope` is still small (`< 0x100000`) with `_bnkfPatchSound(sound, inst, waveTableBase)`.
The sound player does the same for a sound effect with `_bnkfPatchSound(snd, snd, waveBase)`
(`n_sndplayer.c:_n_handleEvent`, event 0x4000). Therefore:

- in an **instrument blob**, every offset (sounds, envelopes, key maps, wave tables, books, loops)
  is relative to the blob start;
- in a **sound blob**, every offset is relative to the sound (= the blob start);
- a wave table's `base` is relative to entry 2 (`_bnkfPatchWaveTable`: `wave->base += table`).

## Structures

`ALBankFile` (`include/2.0L/PR/libaudio.h`): `s16 revision` (0x4231 'B1'), `s16 bankCount`,
`u32 bankArray[bankCount]` (file offsets).

`ALBank`: `s16 instCount`, `u8 flags`, `u8 pad`, `s32 sampleRate` (22050 on every ROM),
`u32 percussion` (0 on every ROM), `u32 instArray[instCount]`.

`ALInstrument` (0x10 + 4 * soundCount): `u8 volume, pan, priority, flags`,
`u8 tremType, tremRate, tremDepth, tremDelay`, `u8 vibType, vibRate, vibDepth, vibDelay`,
`s16 bendRange` (cents), `s16 soundCount`, `u32 soundArray[]`.

`ALSound` (0x10): `u32 envelope, keyMap, wavetable`, `u8 samplePan, sampleVolume, flags`, 1 pad.

`ALEnvelope` (0x10): `s32 attackTime, decayTime, releaseTime` (µs; `decayTime` -1 = never ends),
`u8 attackVolume, decayVolume`, 2 pad.

`ALKeyMap` (6, padded to 8): `u8 velocityMin, velocityMax, keyMin, keyMax, keyBase`, `s8 detune`
(cents). The sequence player plays key *k* at `(k - keyBase) * 100 + detune` cents
(`n_csplayer.c:__n_CSPHandleMIDIMsg`).

`WaveTable` (Rare's 0x18-byte view, `include/2.0L/PR/n_libaudio.h`): `u32 base`, `s32 len`,
`u8 type` (0 ADPCM, 1 RAW16; only ADPCM occurs), `u8 flags`, `u8 inUse`, `u8 padB`, `u32 loop`,
`u32 book`, `u32 unk14`.

`ALADPCMBook`: `s32 order` (2 everywhere), `s32 npredictors` (1 or 4), then
`s16 book[npredictors][order][8]`. `ALADPCMloop` (0x2C): `u32 start, end, count`
(0xFFFFFFFF = forever, the only value used), `s16 state[16]`.

### The `unk14` list (dead data)

25 US wave tables (24 on ECTS; all sound effects 1331–1630) have `unk14 != 0`. It points (blob
relative) at a list of 6-byte entries `{u16 sample, u16 0x4200, u16 flag}` ended by `u16 0xFFFF`
(and zero padding). The flags alternate 1, 0, so the entries pair up into sample ranges inside the
sound. **The game never reads it**: `_bnkfPatchWaveTable` sets `unk14 = 0` while relocating, and no
other code uses the field. The decoder parses it and reports its bytes as padding (identified, unused).

### Blob layout and coverage

The bank tool wrote, in this order and with every structure 8-aligned: the instrument header and
sound array, then per sound its `ALSound`, envelope, key map, wave table, book, loop (and
`unk14` list). Sound blobs (the 1762 US sound effects) come first in entry 1, back to back, each
exactly as long as its reference says; then the 169 instrument blobs, each 8-aligned.

Coverage of entries 0 and 1 is the union of the parsed structures, plus zero gaps shorter than 16
bytes (alignment) and the `unk14` lists. Both are 100% on every ROM, with no gaps left.

## Wave ROM (entry 2)

Each wave table reads `[base, base + len / 9 * 9)` (`adpcmload.c:audio_setDecoderParam` truncates
`len` to whole 9-byte frames). Several sounds can share one range (US: 2786 sounds, 2258 distinct
ranges, none overlapping). The bytes between ranges, and the `len % 9` bytes past the last whole
frame of a range (0 or 1 on US), are zero: 8-byte alignment. Coverage: 21 697 389 bytes in wave ranges + 8 131 bytes of
verified zero fill = 100%.

### VADPCM (`viewer/src/formats/audio/vadpcm.ts`)

The CPU does not decode ADPCM: `n_alAdpcmPull` (`src/init/Audio/AdpcmLoad/adpcmload.c`) issues
`aLoadADPCM` (book, `order * 2 * npredictors * 8` bytes) and `aADPCMdec` commands for the RSP. A
9-byte frame is a header (`scale = 1 << (hi nibble)`, predictor = low nibble) and 16 signed 4-bit
residuals. Each half of 8 samples is the predictor book convolved with the last `order` outputs and
the earlier residuals, in 1/2048 fixed point (floor), plus the scaled residual, saturated to s16.
The decoder state is the last 16 outputs. This arithmetic runs in the RSP microcode, not in C
(`n_aADPCMdec` in `src/libultra/audio/n_abi.h` only builds the `A_ADPCM` command, with flag `A_INIT`
for a zero state or `A_LOOP` for the state set by `aSetLoop`); `decodeFrame` is the public VADPCM
algorithm. `decodeFrame` throws when a frame names a predictor the book does not have. The wave
ranges come from the bank, so this checks that each range really holds that table's frames: no
frame on any of the four ROMs fails it.

Loops: when the play position reaches `loop.end`, the decoder sets `dc_lastsam = loop.start & 0xF`,
`dc_memin = base + 9 * ((loop.start >> 4) + 1)` and decodes with `A_LOOP` from the loop's stored
`state`: the 16 samples of the frame that holds `loop.start`. `decodeLoopPass` emulates this. The
US bank has 491 ADPCM loops. For 486 the stored state equals our linear decode of that frame
exactly (a check of the decoder against the encoder's own). In 4 the stored state differs by 1–3
(an encoder rounding, for example -32767 where the decoder saturates to -32768).

One loop ends past the wave data: sound effect 928 has 10 400 samples and the loop 0–10 430 (on all
four ROMs). The game still loops it. In `n_alAdpcmPull` (`src/init/Audio/AdpcmLoad/adpcmload.c`)
the DMA is cut at the table's end (`overFlow`), the samples past it (`nOver`) are cleared with
`aClearBuffer`, and the loop test (`outCount + dc_sample > dc_loop.end`) jumps back at `loop.end`
as usual. So `decodeSound` zero-pads the PCM to `loop.end` (30 samples here) and the WAV `smpl`
loop, the SoundFont loop and the player all keep the loop. The loop check compares only the
decoded samples.

## Sound effects (instrument 0)

The sound player reuses key-map fields (`n_sndplayer.c`):

| field | meaning for a sound effect |
|---|---|
| `keyMin & 0x1F` | volume group: index into `D_800428B8[]` (the group volumes) |
| `keyMax & 0x0F` | added to the effect send (`<< 3`) |
| `keyMax & 0x10` | gets a voice even when the sound limit is reached (`unk53 & 0x10`) |
| `keyMax & 0x20` | pitch ignores `detune`; `audio_postSoundPitch` runs instead |
| `keyBase`, `detune` | pitch: ratio `alCents2Ratio(keyBase * 100 + detune - 6000)` of the output rate |
| `keyMax & 0xC0` | copied into `unk53` with 0x10 and 0x20, but no code tests 0x40 or 0x80 (every `unk53` test in `n_sndplayer.c` is of 0x01, 0x02, 0x04, 0x10, 0x12 or 0x20) |
| `velocityMin/Max` | 0 nearly everywhere. Not read for sound effects: only `n_seqplayer.c` (instrument key maps) compares them |

`envelope.decayTime == -1` marks a looping (sustained) sound effect. `dynamicsound.c` passes a
further pitch ratio per call (`alCents2Ratio(cents)`), and rejects sound numbers ≥ 1763 and 0.

Most sound effects have `keyBase` 50–59, so the game plays them at 0.56–0.94 of the output rate:
the samples were stored at lower rates. The **Game pitch** toggle and the "WAV (game pitch)" export
apply that ratio. The plain WAV export keeps the bank's 22050 Hz and writes the ratio as the `smpl`
unity note (`120 - keyBase - detune/100`), so a sampler that plays middle C reproduces it.

## Sequence file (entry 3)

`ALSeqFile`: `s16 revision` (0x5331 'S1'), `s16 seqCount`, `{u32 offset; s32 len}[seqCount]`
(offsets from the file start; `alSeqFileNew` adds its ROM address). `audio_init` copies `len` into
`gSeqLengths[150]`, rounded up to even. Sequences start 4-aligned; the 1–3 bytes before each one,
and the 1–7 bytes at the end of the file (padded to 8), lie in no `ALSeqData` range and are never
read (they hold stale, non-zero bytes). Coverage: header + every byte each sequence's reader reads
(that is every byte of every `[offset, offset + len)`, on all ROMs) + those alignment bytes = 100%.
The alignment bytes are taken only from gaps outside the header and every `[offset, offset + len)`,
so an unread byte inside a sequence stays uncovered, and the decoder warns about it (none on any
ROM).

### Compact sequence (`src/libultra/audio/n_csq.c`)

Header `ALCMidiHdr` (0x44): `u32 trackOffset[16]` (0 = no track), `u32 division` (ticks per
quarter). Each track is read by `__getTrackByte`:

- `FE FE` is a literal `FE`. `FE hi lo len` is a back-reference: the next `len` bytes come from
  `(offset of the FE) - (hi << 8 | lo)`; they are not checked for `FE` again.
- Each event is preceded by a MIDI variable-length delta (`__readVarLen`).
- `FF 51 t t t`: tempo (µs per quarter).
- `FF 2F`: end of track.
- `FF 2E nn xx`: loop start. Rare reads two bytes into `duration`; `audio_findLoopMarkers` uses
  `duration >> 8` (= `nn`) as the loop number. `xx` is 0xFF everywhere.
- `FF 2D cc nn oooooooo`: loop end, read straight from `curLoc` (not through the back-reference
  logic). `nn` is the counter (0xFF = forever, the only value used), `cc` its reload value, `o` a
  u32 distance back from the end of the event to the byte after the loop start. With loops off
  (`arg3 = 0`, as `audio_findLoopMarkers` scans) the reader skips the 6 bytes.
- Any other byte with bit 7 set is a status; its channel nibble is replaced by the track number.
  Running status applies otherwise. Program change (`Cx`) and channel pressure (`Dx`) take one
  data byte; the others two. A note-on is followed by its duration (variable-length, ticks); there
  are no note-offs in the data.

In 2 US tracks (sequences 3 and 58) an endless loop end is followed by a second loop end whose
offset is `0x00FFFFFF`. It is never reached, and the decoder does not warn about it.

The player (`n_csplayer.c`) starts at 488 µs per tick (`n_alCSPNew`) until the first tempo event,
then uses `uspt = (s32)(tempo / division)`. A program change selects instrument
`bank * 128 + program`, where `bank` is set by controller 0x20 (`audio_ctrlBank`, reset to 0 per
sequence). US sequences use programs 1–169 and never 0.

Rare's controllers (`src/init/Audio/SeqCtrl/seqctrl.c:gCspCtrlHandlers`): 0x07 volume, 0x0A pan,
0x10 priority, 0x1A/0x1B start an MP3 stream / pick its bank, 0x1E send a message to the game,
0x20 bank, 0x21/0x22 low-pass gain/key, 0x23 aux-bus level, 0x40 sustain, 0x41 dry-signal invert, 0x5B
effect mix, 0x5C effect bus, 0xFC–0xFF fade set/time/step/to (controller numbers above 127: not legal
MIDI; none occur in US data). Controllers without a handler (0x0B and 0x5A occur) do nothing.

What the two unnamed handlers do (`seqctrl.c`, C names `func_10019F98` and `func_1001A224`):
- **0x23** stores the value in `chanState.unk16` and posts it to each voice of the channel as filter parameter 17
  (`func_1001E350`). `n_alLoadParam` (`voicelowpass.c`) stores it in the voice's `unk99`; when a voice starts,
  `n_env.c` sets the same byte from its start parameters (`ALStartParamAlt.unk14`, not the wave table's `unk14`). `n_alAuxBusPull` (`n_auxbus.c`) pulls a voice into its aux bus
  only while that byte is 0x40 or more, and the largest value of the bus sets the bus's output gain
  (`26755 / sqrt(max − 0x3E)`, or `65536 / (max − 0x3E)` below 7).
- **0x41** sets bit 7 of the channel's `fxmix` (0x5B sets the low 7 bits and calls it). In `n_env.c` that bit goes
  into bit 0 of `em_dryamt` only while surround output is on (`D_800428C0`, set by `audio_setOutputMode` mode 4):
  the voice's dry signal is phase-inverted (`n_aSetVolume` gets the odd `dryamt`). In stereo, mono and headphones
  the bit does nothing.

## Exports

- **WAV**: mono 16-bit at the bank's 22050 Hz, `smpl` chunk with the unity note
  (`keyBase - detune/100` for an instrument sound) and the loop (end stored inclusive; play count 0
  for forever). Sound effects also have "WAV (game pitch)".
- **MIDI**: SMF format 1, division from the header. Track 0 holds the tempo map (with 488 ×
  division µs per quarter at tick 0 when the sequence has no tempo event there) and the loop markers;
  one track per sequence track on the channel of the same number. Loop start/end become marker
  events `loopStart` / `loopEnd` plus a text event with the loop number and count. Controller 0x20
  stays as is (it is also GM's bank select LSB). A note's length is fixed in ticks; the game fixes it
  in µs at note-on, so a tempo change during a note differs slightly.
  Same-key notes overlap often (US: 1081 overlaps in 39 sequences). The game gives each note its
  own voice; a note-off releases the oldest held voice with that key and channel
  (`n_seqplayer.c:__n_lookupVoice` walks `vAllocHead`, and new voices are appended at the tail), so
  the key sounds until the later of the two ends. MIDI has one voice per key and channel: the
  exporter ends the earlier note at the new note-on and holds the new note until the later end.
  Two notes on one key at the same tick (317 in US) become one MIDI note. A note with duration 0
  gets no note-off in the game (`__CSPHandleMIDIMsg` posts one only `if (midi->duration)`); the
  exporter holds it until an explicit note-off or the track's end. No US note has duration 0 or
  velocity 0.
- **SoundFont 2**: one preset per instrument 1..N (bank `n >> 7`, preset `n & 127`), one zone per
  sound with key/velocity range, root key, fine tune, loop, pan, attenuation and an approximate
  volume envelope (the N64 ramps are linear in volume). Instrument 0 is left out: its key maps hold
  other fields. US bank: 169 presets, 928 samples, 30 MB.

Music playback through the game's own synthesizer is a later wave (WASM). The sequence view has a
Play button bound to `registerSequenceSynth()` in `viewer/src/formats/audio/views/synth.ts`; it is
disabled until a synthesizer registers.

## Versions

| | US | EU | debug | ECTS |
|---|---|---|---|---|
| bank | 0x17 | 0x17 | 0x17 | **0x18** |
| instruments | 170 | 170 | 170 | 167 |
| sound effects | 1762 | 1762 | 1758 | 1572 |
| instrument sounds | 1024 | 1024 | 1014 | 900 |
| wave ranges | 2258 | 2258 | 2243 | 2021 |
| sequences | 149 | 149 | 146 | 84 |
| entry sizes (0/1/2/3) | 7768 / 430608 / 21705520 / 685656 | same | 7752 / 427944 / 21605896 / 676232 | 6992 / 382104 / 19138480 / 383216 |

EU equals US. All four use the same layout and decode with no warnings and 100% coverage. On ECTS
the files were found by their "B1"/"S1" magic as entries 0 and 3 of bank 0x18, with the same
four-entry shape; its code is not decompiled, so that the ECTS loader treats them the same way is an
assumption.

## Open questions

- The `unk14` lists: what do the sample ranges mark (all in sound effects 1331–1630), and what is
  the constant 0x4200?
- `ALSound.flags` (0 everywhere), `ALInstrument.flags` and `ALBank.flags` are the relocation flags
  `alBnkfNew` sets; the stored values are 0.
- `keyMap.velocityMax`/`velocityMin` of sound effects (2 effects have non-zero values) and `keyMax`
  bits 0x40/0x80: no reader found yet.
- Controllers 0x23 (`func_10019F98`) and 0x41 (`func_1001A224`) need names.
- The 4 loops whose stored ADPCM state differs from the decode by 1–3: encoder rounding, or a
  difference between our saturation and the RSP's?
