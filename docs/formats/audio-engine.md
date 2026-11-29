# The game-accurate audio engine

Conker Explorer plays music and sound with the game's own code. The sequence player and the
synthesizer are the decompiled C of this repository, compiled to WebAssembly without changes. The
mixing is done by Rare's audio microcode, read from the user's ROM and run on an RSP interpreter.
Nothing here is an emulation of the audio command set written by hand.

Code: `viewer/wasm/` (C), `viewer/src/audio/` (TypeScript), `viewer/scripts/build-wasm.sh`.
Tests: `viewer/test/rsp.test.ts`, `viewer/test/audioengine.test.ts`, `viewer/test/audioucode.test.ts`.
Console check: `viewer/scripts/acmd-console.ts` (see "Checked against the console").

## Architecture

```
 ROM ──────────────┐ bank file, instruments, wave table, sequences (bank 0x17 files 0-3)
                   ▼
 ┌──────────────────────────────────────────────────────────────────────────────────┐
 │ conker_audio.wasm (one module, one linear memory = the console's RDRAM)          │
 │                                                                                  │
 │  game C, unchanged                 shims (viewer/wasm/audio/)                    │
 │  ─────────────────                 ───────────────────────────                   │
 │  audio_init, audio_handleFrame ──► osPiStartDma, queues, heap, AI model          │
 │  n_alAudioFrame, n_alCSP*, …       typed byte-swap of ROM structures (swap.c)    │
 │        │ Acmd list                 task boundary (task.c)                        │
 │        ▼                                  │                                      │
 │  osSendMesg(gSchedAudioTaskQueue) ────────┘                                      │
 │                                           ▼                                      │
 │  RSP interpreter (viewer/wasm/rsp/, ported from ares)                            │
 │   rspboot ► Rare's audio microcode ► PCM in the frame's output buffer            │
 │        │                                                                         │
 │        ▼ osAiSetNextBuffer                                                       │
 └────────┼─────────────────────────────────────────────────────────────────────────┘
          ▼
 engine.ts (AudioEngine) ► engine.worker.ts ► synth.ts (AudioContext) ► PlayWithGameSynth
```

### What is compiled
`build-wasm.sh` lists the files. From `conker/src`, unchanged:
- `libultra/audio/`: Rare's copy of the n_audio library (`n_synthesizer.c`, `n_csplayer.c`,
  `n_seqplayer.c`, `n_sndplayer.c`, `n_env.c`, `n_reverb.c`, `n_resample.c`, `n_auxbus.c`,
  `n_mainbus.c`, the `n_syn*.c` and `n_csp*.c` files, `bnkf.c`, `osc.c`, `heap.c`, `cents2ratio.c`).
- `init/Audio/`: `AudioMgr`, `SeqPlayer`, `AdpcmLoad`, `VoiceLowPass`, `OutputMode`, `SeqChannel`,
  `SeqCtrl`, `SeqFxMix`, `SeqFxParam`, `SeqPause`, `SynLowPassCount`, `SynLowPassCutoff`,
  `SynLowPassGain`.
- the math they call: `libultra/gu/sinf.c`, `game/Math/Atan2`, `game/Math/AcosLookup`,
  `game/Math/AcosTable`.

Not compiled: `init/Audio/Tune` (the music manager), `DynamicSound`, `SoundPan` and `MixSelector`.
They need the game's actors, zones and camera. The MP3 player (`game/Audio/Mp3Player`,
`init/Audio/Mp3Stream`) is a stand-in; see "What remains". The stand-in for `mp3_initStream` takes the
three audio heap blocks that `mp3_initVoice` takes (0x50, 0x440 and 8 bytes: 0x4A0 with the heap's
16-byte alignment), so every later block of the audio heap is at the console's offset.

### The shims (`viewer/wasm/audio/`)
| file | what it replaces |
|---|---|
| `platform.c` | libultra: message queues, `osPiStartDma`, `osAiSetFrequency`, `osAiSetNextBuffer`, caches, threads, `bcopy`/`bzero` |
| `game.c` | the general heap (`allocate_memory`, `heap_free`), the ROM table reads (`rom_findPath`, `rom_loadPathInto`, `rom_read`, `rom_readLarge`), debug traps, the MP3 hooks (with the MP3 voice's heap blocks), the memory that the linker script provides |
| `implicit.c` | two functions that the C calls with no prototype (see "K&R calls") |
| `audiomgr_unit.c`, `seqplayer_unit.c` | wrapper units: they `#include` the game's `.c` file and add functions that need its static variables |
| `swap.c` | the typed byte-swap (see "Endianness") |
| `task.c` | `osSpTaskLoad`/`osSpTaskStartGo` on the interpreter, and the byte-order boundary of the task |
| `engine.c` | the exported API |

There is one thread. On the console the audio thread, the scheduler thread and the PI manager talk
through message queues. Here a DMA finishes inside `osPiStartDma`, and the audio task runs to its
`BREAK` inside the `osSendMesg` that hands it to the scheduler. The queues are real FIFOs with the
`OSMesgQueue` layout, so the game's own `osRecvMesg` calls get the same messages in the same order.

`audiomgr_threadStep` is the body of `audio_threadMain` for one retrace message: it calls
`audio_handleFrame(gAudioMgr.audioInfo[gAudioFrameCount % 3], lastInfo)` and then takes the previous
task's done message. As on the console, the buffer that goes to the AI in a step is the output of the
task from two steps before.

**AI model.** `audio_handleFrame` reads `AI_LEN_REG` and makes a short frame (552 sample pairs
instead of 736) when the AI is ahead. `platform.c` models the AI's two buffers: the DAC plays
`outputRate * 2 / fieldsPerSecond` samples per step. The test checks that 30 s of steps make 30 s of
samples and that no buffer is dropped.

### Memory layout: pointers are KSEG0 addresses
The module is linked with `--global-base=0x80000400`. Its data, bss and stack are in
`[0x80000400, 0x80800000)`, and the linear memory is declared as 0x80800000 bytes. Every C pointer is
then a KSEG0 address of an 8 MB RDRAM, as on the console, and the physical address that the RSP uses
is the pointer with the top bits masked off (`osVirtualToPhysical`, `K0_TO_PHYS`).

The reason is Rare's bank loader. It tells a loaded structure from a ROM reference by the pointer
value, in three places (`adpcmload.c:audio_setDecoderParam`, `n_seqplayer.c:audio_loadInstrument`,
`n_sndplayer.c:_n_handleEvent`):
```c
if (((u32)addr & 0xFF000003) != 0x80000000) { /* not loaded yet */ }
```
With small WebAssembly addresses these tests always fail. With the KSEG0 layout the C runs
unmodified.

Cost: the browser must reserve 2 GB + 8 MB of address space. It commits only the pages that are
touched, and the module touches a few megabytes. Node 26 and Chromium accept it. A 32-bit browser or a phone can refuse; `instantiateEngine` then throws "cannot
reserve the 2 GB address space". The alternative is a build step that rewrites those three tests.

### Three places where the C depends on the console's compiler
The decomp reproduces IDO's output, and three constructs do not survive another compiler. None
needed a change to the C:
1. **`BANK_STATE`** (`audiomgr.c`). Five separate `static` variables are read as one struct through
   `(*(BankState *)&gBankListsReady)`: on the console they are adjacent in `.bss`. clang drops the two
   that are never named. `audiomgr_unit.c` defines each name as `(*pointer)` before the include. That
   is valid where the file defines the variable (it then declares the pointer) and where it uses it.
   The pointers are bound to the fields of one real `BankState`.
   This couples the wrapper to five names of `audiomgr.c`. If one of them is renamed only there, the
   `#define` does nothing and the bank lists go wrong at run time. Three guards turn that into a
   failure: the wrapper uses each pointer before it defines it (an undeclared name does not compile),
   `build-wasm.sh` stops when `audiomgr.c` no longer has the `BANK_STATE` definition and the five
   declarations, and `ae_selfCheck` (tested without a ROM, so in CI too) checks that `BANK_STATE` is
   the wrapper's struct. `tools/rename.py` also rewrites `viewer/wasm`; see `tools/RENAMING.md`.
2. **`IO_READ(AI_LEN_REG)`** (`audiomgr.c`) is a load from `0xA4500004`. `audiomgr_unit.c` redefines
   `IO_READ` after `<ultra64.h>` to call the AI model.
3. **`rspbootTextStart` / `rspbootTextEnd`** are linker symbols 0xD0 bytes apart. `audiomgr_unit.c`
   defines them as two addresses in one buffer, which the host fills from the ROM.

**K&R calls.** WebAssembly checks the signature of every call. The build links with
`--fatal-warnings`, so a call through a wrong or missing prototype is a build error, not a trap at
run time. Two functions are called with no prototype in scope and so must return `int`:
`__osRestoreInt` (`n_sndplayer.c`) and `mp3_startTrack` (`seqctrl.c`). They are in `implicit.c`.

**Floating point.** `-ffp-contract=off`, single-precision arithmetic as written, `sqrtf` as
`f32.sqrt`. `sinf` and `atan2` are the game's own C. A float-to-int conversion of an out-of-range
value saturates in WebAssembly and does not on the R4300; no such case was seen.

## Endianness
The console is big-endian. WebAssembly is little-endian. The C is not changed, so the strategy is:
**memory holds host-order data wherever the C reads it; ROM structures are swapped once at load by a
typed description; the RSP sees RDRAM in big-endian byte order; the two kinds of data that the C
writes and the RSP reads are converted at the task boundary.**

### 1. ROM structures that the C reads: swapped at load (`swap.c`)
Each function in `swap.c` describes one structure with the game's own struct definitions
(`libaudio.h`, `n_libaudio.h`) and swaps exactly its multi-byte fields. A field of the wrong width is
a compile error. It runs right after the load, before the game relocates offsets into pointers.

| loaded by | bytes | description |
|---|---|---|
| `rom_loadPathInto(…, 0x17, 0)` (`audio_init`) | bank file | `ALBankFile` → `ALBank` → the `ALInstrument` headers in the file (instrument 0 and percussion). Their `soundArray[]` and the other `instArray[]` entries are ROM references: plain words. |
| `audio_fetchBank(slot, 1)` → `osPiStartDma` | an instrument | `ALInstrument`, `soundArray[]`, then each `ALSound` → `ALEnvelope`, `ALKeyMap` (bytes), `WaveTable` → `ALADPCMBook`, loop |
| `audio_fetchBank(slot, 0)` → `osPiStartDma` | a sound | the same from the `ALSound` down |
| `rom_readLarge` (`audio_init`, twice) | sequence table | `ALSeqFile`: revision, count, {offset, length} pairs |
| `rom_read` (`audio_playSequence`) | one sequence | `ALCMidiHdr`: 16 track offsets and the division. The tracks are a byte stream. |

`osPiStartDma` learns which case it has from the audio manager's own records
(`audiomgr_pendingBankMode`): a buffer of a pending `BankRecord` is an instrument or a sound, anything
else is a sample window.

Shared sub-structures (two sounds with one envelope or one wave table) are swapped once. Every swap
is logged as (offset, width, count). The test replays the description on **every instrument blob,
every sound blob, the bank file and the sequence table of every local ROM** (1,933 blobs and more
than 50,000 fields on US) and checks that each logged field is the byte-reversed original, that no byte
is swapped twice, and that no byte outside a described field changed.

### 2. What is never swapped
- Sample data (`audio_dmaSample`): ADPCM frames. Only the RSP reads them.
- `ALADPCMloop.state`: the C copies it with `bcopy` to the voice's loop state, and only the RSP reads
  that.
- Everything the RSP owns in RDRAM: decoder, resampler, envelope and filter states, the reverb delay
  lines, the output buffers.

### 3. Written by the C, read by the RSP: converted at the task boundary (`task.c`)
- **The command list**: 32-bit words. Swapped in place before the task and back after it.
- **Tables loaded by `A_LOADADPCM`**: 16-bit coefficients. These are the ADPCM predictors of the bank
  (swapped to host order at load, so that every such table has one representation) and the low-pass
  coefficients that the C computes (`init_lpfilter`, `audio_updateLowPassCoefs`,
  `audio_pullLowPass`). `task.c` collects the distinct operands of `A_LOADADPCM` in the list, swaps
  each table in place for the task and swaps it back after. This rule also covers the tables of the
  MP3 player when it is added.

`osAiSetNextBuffer` converts the big-endian output to host order for the caller.

### How it is checked end to end
The test plays a one-shot sound at its recorded pitch and correlates the engine's output with a plain
VADPCM decode of the same wave, written for the test. A wrong byte order in the predictors, the
sample data, the command list or a state would give noise. The correlation is 0.991 (the microcode's
resampler filters even at ratio 1, so it is not 1.0), at a lag of 1,475 samples: two frames of 736
and 3 more.

## Checked against the console
Task: the engine must build the command lists that the game builds. `viewer/scripts/acmd-console.ts`
checks this against a test build of the US ROM that runs in an emulator (`tools/dyntrace`). Only the
CPU side matters: the list is copied before the task goes to the RSP.

**Method.** The script writes five statement probes for `tools/dyntrace`:
- `music_update` (`tune.c`) returns at once, so the game starts no music. On its 60th call it starts
  one sequence on player 0 with the three calls that `playSequence` makes: `audio_playSequence`,
  `audio_setSeqVolume(0x7FFF)`, `audio_playSeqIfStopped`.
- `audio_playSound` returns `NULL` and `n_alMainBusPull` clears `D_800E0D80.unk84`, so the lists have no
  sound effect and no MP3 frame (the game tried to start an MP3 track in both runs).
- `audio_handleFrame` logs for each frame the sample count it read from `AI_LEN_REG` and the output
  mode flags (`D_800428C0`, `D_800428C1`, `D_800428C4`, `D_800428C6`). It copies the list of the first
  frames, of 6 frames from the start of the sequence, and then of every power of two and every 50th
  frame.

The script then replays the run in the engine with the same inputs: the `AI_LEN_REG` value of each
frame, the output mode, the bus reverb flags in the frame where the game changes them, and the start
of the sequence in the same audio frame. It compares each command: the opcode and every operand bit
that is not an RDRAM address must be equal. An address must be in the same class on both sides: in
the audio heap (then the offset from the heap's base is compared) or outside it.

```
cd viewer && node scripts/acmd-console.ts probes 1 > /tmp/acmd.tsv
cd .. && TOOLCHAIN_IMAGE=conker-tc tools/dyntrace/dyntrace.sh --probes /tmp/acmd.tsv --frames 3000 \
    --out build/dyntrace-acmd attract
cd viewer && node scripts/acmd-console.ts compare ../build/dyntrace-acmd/runs/attract/trace.bin
```
The dump holds addresses and mixer parameters of the running game. Do not commit it.

**Result** (US, 3,000 rendered frames, about 2 minutes of audio, the sequence starts in audio frame 116):

| | sequence 1 | sequence 2 |
|---|---|---|
| lists compared (7 before the start, the others up to 3,500 and 3,450 frames after it) | 92 | 91 |
| commands compared | 55,829 | 40,039 |
| lists that are equal | 92 | 91 |
| different list lengths, opcodes, operands, address classes | 0, 0, 0, 0 | 0, 0, 0, 0 |
| audio heap addresses, all at the same offset in the heap | 36,066 | 24,418 |
| addresses outside the audio heap: uses, distinct addresses on each side | 4,044 of 43 | 1,128 of 11 |

The addresses outside the audio heap are in the instrument blobs, which the general heap holds
(ADPCM books and loop states). The general heaps differ, so the check is that each console address
always meets the same engine address, and the reverse. This holds for every use.

**The differences that remain**, all outside the engine's control:
- *The first frame.* The audio thread starts inside `audio_createAudioMgr`, before `audio_init` has
  made the players. Its first retrace came during `audio_init`: `n_alAudioFrame` found no client and
  returned an empty list, and `audio_handleFrame` sent no task. The frame counter still advanced
  (`audio_clearDma`). The engine makes its first frame after `audio_init`, so the replay gives that
  console frame no engine frame. One effect is left: the console uses output buffer
  `gAudioFrameCount % 3`, so its frame goes to the next buffer of the three (the save addresses are
  3,424 bytes later or 6,848 earlier: 4 x `gMaxFrameSamples` + `sizeof(AudioInfo)`). Inside a frame the
  four saves have the same distances.
- *`w1` of `A_INTERLEAVE`.* `n_aInterleave` writes only `w0`. `w1` keeps what an earlier list left in
  that place. It differs in 187 and 141 commands; the microcode does not read it.
- *The output buffer shift* (`(end & 0x1FFF) == 0` in `audio_handleFrame`) depends on addresses. It did
  not occur in 3,645 console frames, and the engine's buffers do not meet the condition either.

Other facts from the runs:
- The audio heap has 976 of 0x3E000 bytes free after `audio_init` on the console. The engine has the
  same, and the test checks the number.
- The output mode is 4 (surround) from `audio_init` until the game reads its settings. The game set
  aux bus 1 to a second delay line (`D_800428C4[1]`) in audio frame 1,451 (`levelmusic.c`); the lists
  have 32 to 38 more commands from there, and the engine's lists follow when the script calls
  `setBusReverbMode`.
- A frame is 736 samples; one of the compared frames was a short one (552).

**Not checked on the console:** sound effects (`audio_playSound`) and the note API, the MP3 voice, the
other three versions, and what `tune.c` does for a level (channel masks, fades, markers). For sounds,
the test "plays a sound whose samples match a reference ADPCM decode" is the evidence.

## The RSP interpreter (`viewer/wasm/rsp/`)
Ported from ares (`ares/n64/rsp/`, ISC, commit `1875ec6e`): the scalar unit, the vector unit (the
scalar "SISD" paths), vector loads and stores, DMEM/IMEM, the SP DMA and the SP status registers.

**Why C and not TypeScript.**
- The port is close to line for line: C++ templates on the element field became a function argument.
  Integer semantics are the same (48-bit accumulators in `uint64_t`, wrapping 32-bit arithmetic). In
  TypeScript each of these needs care (`Math.imul`, BigInt or split accumulators).
- It shares the linear memory with the game's C. RDRAM is the module's own memory, so a DMA is a copy
  inside one address space and nothing is marshalled per frame.
- Speed: the audio task of a busy sequence is 200,000 to 480,000 RSP instructions per frame.
- One toolchain builds everything.

**Left out**, with no effect on a task that runs to its `BREAK` without the CPU in between: the
pipeline model (stalls, dual issue) and all clocks, DMA timing (a transfer completes at the register
write, so `SP_STATUS` never shows DMA busy), the recompiler, the debugger, the emux extensions.
`VRSQ`'s table is built by bisection instead of ares's counting loop; the values are the same.

The DP command registers (COP0 8-15) are there for the graphics microcodes ([gfx-ucode.md](gfx-ucode.md)):
a `DPC_END` write hands the new RDP commands to a sink function and the RDP is never busy. The audio
engine sets no sink, and the audio microcode does not touch these registers.

`rsp.test.ts` has 16 cases with hand-computed expectations: scalar arithmetic, branch delay slots and
links, big-endian DMEM with wrap, `VADD`/`VADDC` carry and saturation, element selection, `VMULF`,
the multiply-accumulate family across the 48-bit accumulator, compares and merges, the `VCH`/`VCL`
clamp idiom, `VRCP`, `MTC2`/`MFC2`, unaligned `LQV`/`LRV`/`SQV`, and DMA with row count and skip.

## The microcode, as observed
| | US | EU | debug | ECTS |
|---|---|---|---|---|
| rspboot (0xD0 bytes) | 0x290D0 | 0x29400 | 0xA4E0 | 0x9DB0 |
| audio microcode text (0x1930 bytes) | 0x291A0 | 0x294D0 | 0xA5B0 | 0x9E80 |
| audio microcode data (0xB50 bytes) | 0x2C960 | 0x2CCC0 | 0xC760 | 0xBFA0 |
| audio bank | 0x17 | 0x17 | 0x17 | 0x18 |

US addresses are `rspbootTextStart` and `D_8002C960` of `audiomgr.c:audio_handleFrame`. The others
are found by structure (`src/audio/locate.ts`): rspboot by its second and third instructions
(`addi $at, $zero, 0xFC0`; `lw $v0, 0x10($at)`), the data by a zero word followed, at +0x10, by 16
word-aligned IMEM addresses. Each search has exactly one hit in each ROM.

**The data is 0xB50 bytes.** In the US build `D_8002C960` is the whole rodata slice 0x2C960-0x2D4B0
(`conker.us.yaml`), and the same 0xB50 bytes are in all four ROMs, followed by the next microcode's
text. rspboot loads the first 0x800 (`SP_UCODE_DATA_SIZE`) to DMEM. Nothing in the C names the other
0x350 bytes. With them cleared, sequences and sounds render the same PCM, so no command of a sequence
or a sound reads them. They are 16-bit values, and the MP3 commands are the only ones left that can
use them; this was not checked.

**The task** (`audio_handleFrame`): `ucode_boot` = rspboot, `ucode` = rspboot + 0xD0, `ucode_data` =
`D_8002C960`, `ucode_data_size` = 0x800, `data_ptr` = the command list. `ucode_size` is not set:
rspboot always copies 0xF80 bytes.

**The text is longer than IMEM.** The data starts with a table of two parts,
{u32 offset in the text; u16 size - 1; u16 IMEM address}:

| part | offset | size | IMEM | |
|---|---|---|---|---|
| 0 | 0x0000 | 0xF70 | 0x1080 | loaded by rspboot |
| 1 | 0x0F70 | 0x9C0 | 0x1238 | loaded by the microcode over part 0, for commands 7 and 8 |

The table is identical in all four ROMs. The engine keeps the whole text and the whole data in RDRAM
so that part 1 can be loaded.

**Dispatch table** (data + 0x10, 16 handlers; US values):

| cmd | handler | name (C that emits it) |
|---|---|---|
| 0 | 0x1AB0 | **Rare.** `w0` = DMEM address, `w1` = gain << 16 \| count. Scales a bus or a voice by the number of low-pass voices on it (`n_auxbus.c`, `voicelowpass.c`). `A_SPNOOP` in the SDK. |
| 1 | 0x140C | `A_ADPCM` (`adpcmload.c`) |
| 2 | 0x1240 | `A_CLEARBUFF` |
| 3 | 0x1D40 | `A_ENVMIXER` (`n_env.c`) |
| 4 | 0x1268 | `A_LOADBUFF` |
| 5 | 0x1AE8 | `A_RESAMPLE` |
| 6 | 0x129C | `A_SAVEBUFF` |
| 7 | 0x1214 | **Rare, MP3.** Emitted only by `game/Audio/Mp3Player/mp3player.c`. The handler sits just below part 1's load address. `A_SEGMENT` in the SDK. |
| 8 | 0x13FC | **Rare, MP3.** Emitted only by `mp3player.c`. `A_SETBUFF` in the SDK (n_audio has fixed buffers and does not need it). |
| 9 | 0x12FC | `A_SETVOL` |
| 10 | 0x13B4 | `A_DMEMMOVE` |
| 11 | 0x12D0 | `A_LOADADPCM` |
| 12 | 0x1FA4 | `A_MIXER` |
| 13 | 0x1340 | `A_INTERLEAVE` |
| 14 | 0x16B8 | `A_POLEF`: the pole filter of the reverb sections, of each aux bus on the main outs, and of a voice (`n_reverb.c`, `n_mainbus.c`, `voicelowpass.c`) |
| 15 | 0x13EC | `A_SETLOOP` |

A sequence uses commands 1-6 and 9-15 (the test checks this set). Command 0 needs a voice with a
low-pass count, which only some sequence controllers set; it was not seen in the tested sequences.
Each 184-sample pull ends with `w0 = 0x0D000000` (interleave; `n_alAudioFrame` does not set its `w1`)
and `w0 = 0x062E0000`, `w1` = the output address (save 0x2E0 bytes).

**Frame size.** 22,018 Hz (`osAiSetFrequency(22020)` with the NTSC clock; 22,020 Hz PAL). A frame is
4 pulls of 184 samples (736), or 3 (552) when the AI is ahead. With nothing playing the list still
has about 355 commands, almost all reverb.

## JavaScript API (`viewer/src/audio/`)
- `locate.ts`: `locateAudio(read, rootTable)` and `loadAudioPack(read, rootTable, pal)`. The pack is
  the ROM slices the engine needs. It is game data: it stays in the browser.
- `engine.ts`: `AudioEngine.create(wasm, pack)`, then
  - `frame()`: one audio thread step, returns the PCM that went to the AI; `render(seconds)`;
  - `playSequence(n, {player, volume, mutedChannels})`, `stopSequence()`, `sequenceState()`,
    `setChannelsEnabled(mask, on)`, `channelsInUse()`;
  - `playSound(index, {volume, pan, pitch, fxMix, bus})`, `stopSound(handle)`, `stopAllSounds()`;
  - `noteOn(program, key, velocity, channel)`, `noteOff(key, channel)`;
  - `setOutputMode(mono | stereo | headphones | surround)`, `setBusReverbMode(bus, mode)`, `stats()`,
    `captureCommands()`, `lastCommands()`, and for the console check `forceAiLen(samples)`, `audioHeap()`.
- `engine.worker.ts`: the engine in a Web Worker, pulled a quarter of a second ahead.
- `synth.ts`: `GameSynth.shared(client)`: one worker and one `AudioContext` per page.
- `PlayWithGameSynth.tsx`: the component that views embed (see `viewer/AGENTS.md`).
- `register.ts`: registers the game synth with the sequence view's hook
  (`formats/audio/views/synth.ts`), so the Play button of a sequence uses it. The sound and instrument
  views still play their own VADPCM decode; they can embed `PlayWithGameSynth` to add the game's path.
- WAV files come from the shared writer `src/formats/audio/wav.ts` (`writeWav` with `channels: 2`).

`playSequence` follows the tune manager (`tune.c:music_updateChannel`): stop the player, and when it
has stopped, `audio_playSequence`, `audio_setSeqVolume`, `audio_playSeqIfStopped`, and then
`audio_setChannelsEnabled(player, mutedChannels, 0)` when channels start muted (the tune manager's
`tuneOffChannels`). The default volume is the sequence's `gMusicInfo` volume, read from the ROM when
the table is found (US and EU).

**Mutes and the start.** `audio_playSequence` ends with `audio_enableAllCspChannels`, which enables all
16 channels. The stop before it takes a few frames, so the start happens inside a later `frame()`. A
mute sent to the player between `playSequence` and that frame would be undone. So the engine keeps
the start mask with the pending start, `setChannelsEnabled` changes that mask while the start is
pending, and the mask is applied after the play call, as in `tune.c`. The offline render
(`RenderWhat.mutedChannels`) and the live player use the same path. The test renders a sequence with
every channel muted from the start (peak below 8) and checks the other cases.

Notes go through sequence player 2. A player sounds MIDI events only while it plays a sequence, so
the engine gives it one that does nothing (one track that loops around a rest). The game then loads
the instrument on demand and holds the note until it is there, as it does for a sequence.

## Performance
Measured on the development machine (x86-64, 32 threads).

| | real-time factor |
|---|---|
| Node 26, sequence 1 (16 channels, avg 230,000 RSP instructions per frame), 60 s | 15× |
| Node 26, sequence 2 (4 channels, avg 105,000), 60 s | 37× |
| Node 26, nothing playing (55,000 per frame: the reverb) | 60× |
| headless Chromium, in the worker, sequence 1, 60 s offline while the same sequence plays live | 16× |

The interpreter runs about 105 million RSP instructions per second. Engine creation takes about
12 ms. The module is 97 KB (33 KB gzipped).

## Versions
| | status |
|---|---|
| US | everything above; hashes of rendered PCM are pinned in the test snapshot |
| EU | plays; PAL clock and field rate are passed in, but the C is the US build's, so the frame length is computed as for NTSC |
| debug, ECTS | play with the US C on their own bank, sequences and microcode (the microcode tables are identical). `gMusicInfo` is not found, so sequences play at full volume. Not checked against the prototypes' own audio code. |

## What remains
- **MP3 voice in the mix.** `mp3_pullFrame` is a stand-in that returns 0, and `D_800E0D80.unk84`
  stays 0, so `n_alMainBusPull` never asks for an MP3 frame. A frame's list is the console's only
  while no MP3 track plays (the console check clears the flag for this reason). A sequence can start a track
  (`seqctrl.c` calls `mp3_startTrack`); the engine records these requests in
  `AudioEngine.mp3Requests`. To finish: compile `game/Audio/Mp3Player` and `init/Audio/Mp3Stream`
  into the module. The microcode side is ready (the whole text is in RDRAM for part 1, and the
  `A_LOADADPCM` rule covers the player's tables).
- **The music manager** (`tune.c`): channel masks, fades and markers per level. Without it a sequence
  plays with all 16 channels, which is every layer at once, unless the caller gives `mutedChannels`.
  The view has channel mute buttons. The lists are the console's for the same calls into the sequence
  player; which calls the game makes for a level is the part that is not here.
- **Sound effects as the game plays them** (`dynamicsound.c`, `soundpan.c`): distance, pan and the
  per-sound tables. `playSound` calls `audio_playSound` with the arguments it is given.
- **A disassembly of the microcode.** The view shows the two tables of the data; the text is not
  decoded. Coverage counts these regions as code.
- **AudioWorklet.** Playback schedules buffers from a worker, a quarter of a second ahead. A worklet
  would lower the latency of notes.

## Open questions
- What exactly command 0 computes on the RSP (the C side is clear, the handler was not disassembled).
- Whether the EU build computes its frame length differently (it must: 736 samples per 1/25 s is not
  enough for 22,020 Hz).
- The record layout of `gMusicInfo` in the debug and ECTS builds.
- What reads the last 0x350 bytes of the microcode data (see "The data is 0xB50 bytes").
- The console check ran in an emulator, with the US build only. The lists do not depend on the RSP
  or on the DAC, but the AI_LEN_REG values that steer the frame length come from the emulator; the
  replay takes them as input.

## Rename candidates for the C
Found while building the engine. None was applied (the C is not changed here).

| symbol or field | proposed | evidence |
|---|---|---|
| `D_8002C960` | `gAudioUcodeData` (SDK style: `n_aspMainDataStart`) | `audiomgr.c:audio_handleFrame` gives it to the task as `ucode_data` with `SP_UCODE_DATA_SIZE`. It starts with the table of the two text parts and the dispatch table of the 16 commands. `conker/audio.h` already comments it as "data of the audio microcode". |
| `(u8 *)rspbootTextStart + 0xD0` | a symbol `gAudioUcodeText` (SDK style: `n_aspMainTextStart`) at 0x800291A0 | `audio_handleFrame` gives it to the task as `ucode`. The text is 0x1930 bytes (ROM 0x291A0-0x2AAD0), in two parts. |
| `D_80044B20` | `gAudioHeapMemory` | `seqplayer.c:audio_init`: `alHeapInit(&gAudioHeap, D_80044B20, 0x3E000)`. On the console 976 bytes of it stay free. |
| `D_800E0D80` | `gMp3Voice` | The `StreamVoice` that `mp3voice.c:mp3_initVoice` sets up and `n_mainbus.c:n_alMainBusPull` mixes. |
| `StreamVoice.unk84` | `playState` | `n_alMainBusPull` pulls an MP3 frame only while it is not 0. `mp3player.c` and `mp3frame.c` set it to 2 to 7. In the console runs it became non-zero: the game started a track. |
| `D_800428C0`, `D_800428C1`, `D_800428C2` | `gOutputSurround`, `gOutputMono`, `gOutputHeadphones` | `outputmode.c:audio_setOutputMode` sets exactly one of them for mode 4, 1 and 3. The front end calls it with 1, 2 or 4. |
| `D_800428C4[2]`, `D_800428C6[2]` | `gBusSecondDelayLine`, `gBusInvertFeed` (medium) | `outputmode.c:audio_setBusReverbMode`; the comment there gives the meaning from `n_reverb.c`. Observed: when `D_800428C4[1]` became 1, each list gained 32 to 38 commands. |
| `D_800428C8[2]` (static) | `gBusReverbModes` | `audio_setBusReverbMode` stores the mode last set for each bus and uses it for mode 0. |
| `MusicInfo.unkC` | `markerCount` | `tune.c:music_updateChannel` passes it to `audio_findSeqLoopMarkers(player, count, 100)` when it is not 0. |
| `SndState.unk44`, `unk46`, `unk4F`, `unk50`, `unk51` | `volume`, `envVolume`, `pan`, `fxMix`, `fxBus` | The struct's own comments in `n_sndplayer.c`; `SND_VOL` multiplies the first two, and `_n_handleEvent` puts the others into the voice config (`vc.fxBus = state->unk51`). |
| `audio_playSound(bank, arg1 ... arg7)` | `id, volume, pan, pitch, fxMix, fxBus, handle` | It stores them in the fields above (`state->unk44 = arg2`, `unk4F = arg3`, `pitch = arg4`, `unk50 = arg5`, `unk51 = arg6`); `id` is 1-based (`arg1 - 1` is the sound index). |
| `gDmaBanks` | `gPendingBanks` (low priority) | `BankState` calls the same list `pendingList`. |

`init_data_VRAM` 0x800290D0 is `rspbootTextStart` (already named in `undefined_syms.us.txt`): the first
0xD0 bytes of the init data segment are rspboot.
