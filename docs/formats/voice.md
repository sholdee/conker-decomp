# Voice streams and the MP3 decoder tables

Decoder: `viewer/src/formats/voice/` (`stream.ts`, `huffman.ts`, `index.ts`). Formats `voice` and
`mp3tables`.

## Where they are

| what | retail (US, EU) | debug | ECTS |
|---|---|---|---|
| voice streams | bank 0x16, `t/22/N`, 453 files (ids 0–461, 9 empty) | bank 0x16, 450 files (12 empty) | bank 0x17, `t/23/N`, 377 files |
| Huffman tree offsets | `t/23/4` (144 B) | `t/23/4`, one combined file (59,552 B, rzip) | none found |
| Huffman 8-bit lookup | `t/23/5` (17,408 B) | (in `t/23/4`) | none found |
| Huffman trees | `t/23/6` (42,000 B) | (in `t/23/4`) | none found |

`mp3_startTrack(id, volume, pan)` (`init/Audio/Mp3Stream/mp3stream.c`) calls
`rom_findPath(&size, 2, 22, id)` and passes the ROM address and size to `mp3_playStream`
(`game/Audio/Mp3Player/mp3player.c`). The stream is read straight from ROM by `mp3_readStream`, so
the files are stored uncompressed. Every read is clamped to the file size.

The ECTS prototype has its streams in bank 0x17 (same format). Its bank 0x16 holds something else.
No copy of the Huffman tables was found in the ECTS assets or as raw bytes anywhere in its ROM, so
its decoder must build or store them differently (open question). The ECTS track numbering is
assumed to be the file index; we have no ECTS code to confirm it.

## Stream framing

A stream is a run of MPEG audio frames as `mp3_syncFrame` / `mp3_decodeFrame`
(`game/Audio/Mp3Frame/mp3frame.c`) read them:

1. **Sync.** Bytes are read one at a time. A byte that is neither `0xFF` nor `0xF3` **ends the
   stream** (there is no resync over other bytes). The first byte must be `0xFF` and the second must
   have its top nibble set, so in practice the sync is `FF F3` (or `FF FF`, whose layer field ends
   the stream).
2. **Header**: the standard 4-byte MPEG header, read with `mp3_getBits` field by field into
   `Mp3Decoder.id … emphasis`. A header with `bitrateIndex == 15` or `sampleRateIndex == 3`, or one
   that differs from the first frame's `id`, `layer`, `protectionBit`, `sampleRateIndex`, `mode` or
   `original`, is skipped and the search restarts at the next byte. (`copyright` and `privateBit`
   are not compared.)
3. **CRC**: 2 bytes when `protectionBit == 0`.
4. **Layer**: layer field 1 (layer III) only; 2 and 3 (layers II and I) end the stream.
5. **Side info** (`mp3_readSideInfo`, `game/Audio/Mp3Decoder/mp3decoder.c`): 9 bytes for MPEG-2
   mono, 17 for MPEG-2 stereo or MPEG-1 mono, 32 for MPEG-1 stereo.
6. **Main data**: `mainDataSize = frameSize + paddingBit − (headerLen + sideInfoLen)`, with
   `frameSize = bitrate * 72 / sampleRate` (MPEG-2; `* 144` for MPEG-1), integer division. These are
   the standard sizes: a frame is `frameSize + paddingBit` bytes in all.
7. **Cue** (Rare's addition): when the frame's **`copyright` bit** is set, a NUL-terminated string
   follows the frame. `mp3_decodeFrame` reads it a byte at a time into a 0x100-byte stack buffer
   (no bounds check) and passes it, NUL included, to `D_800E0D80.tagCallback`, which is
   `mp3_pushMessage`: it goes into a 64-byte message ring (`text_ringPush`). The private bit is not
   used.

Exception: the first frame never has its cue read. `mp3_open` syncs frame 0, then the first
`mp3_decodeFrame` syncs it again and `mp3_decodeLayer3` returns 0 for it (its main data starts at
reservoir offset 0), so `mp3_decodeFrame` skips the cue read. A cue after frame 0 would be read as
the next sync and end the stream. No frame 0 in any ROM has the copyright bit.

The game decodes granule 0 only (`mp3_decodeLayer3`), 576 samples per frame, which is the whole
frame for MPEG-2 LSF. The side-info arrays in `struct Mp3Decoder` overlap for granule 1 and
channel 1 (see `conker/mp3.h`), so only MPEG-2 mono decodes correctly.

### What the ROMs hold

Every frame of every stream on all four ROMs is MPEG-2 layer III, 22,050 Hz, mono, no CRC,
`modeExtension 0`, `original 0`, `emphasis 0`, private bit 0. Bitrates: 24 kbps mostly
(`FF F3 30 C0`), then 40, 32 and 48 kbps. Each stream keeps one bitrate. US and EU are identical: 282,715
frames (24 kbps 257,953; 40 kbps 23,548; 32 kbps 1,075; 48 kbps 139) and 9,856 cues in 220 streams.
Debug: 283,911 frames, 9,801 cues in 219 streams. ECTS: 232,419 frames, 5,105 cues in 134 streams.

### Cue strings

Every cue in the ROMs is 8 bytes plus the NUL:

| byte | value | meaning (C: `face_processMessages`, `game/Face/ScriptedExpression/scriptedexpression.c`) |
|---|---|---|
| 0 | `0x4C` ('L') | message type. Only type 0x4C is acted on. |
| 1 | `0x3A` (':') always | not read by the C |
| 2 | 1 (9,837×) or 2 (19×) in US | not read by the C (open question: a channel or speaker?) |
| 3 | 1–90 | expression + 1: `face_applyScriptedExpression(&movement_obj[gExpressionTarget], message[3] - 1, d)` |
| 4–7 | `0x80`–`0xFF` | a 28-bit value, 7 bits per byte, most significant first. The top bit of each byte is set so no byte is NUL. |
| 8 | 0 | terminator |

`d = value / 367`, or 20 when that is 0. `face_applyScriptedExpression` then does:

- expression 0: ends the scripted mode and sets expression 0 over 10 ticks;
- expression 1: starts mode 2, where `face_updateScripted` cycles the actor's `morphTarget` through
  5 values while `D_800427F0 > 1000`;
- expression ≥ 2: `face_setExpression(actor, expression, d)` with `d` clamped to 1–20;
- an actor with no expression table: mode 1 when the expression is not 0 (`levelMode` follows
  `D_800427F0 < 1000`), off otherwise.

The expression index is into the speaking character's expression table (`ExpressionRecord[]` in front
of the model definition, `face_getExpressionRecord`, `game/Face/Expression/expression.c`). The
speaker is `gExpressionTarget`, set by cutscene command event 0x7E
(`game/Cutscene/SeqEvents/seqevents.c`). Cues are processed only while a cutscene runs and the stream
plays (`face_processMessages` is called from `game/Cutscene/Sequence/sequence.c`).

**ROM evidence for the value:** in every stream, the value is the number of samples until the next
cue (the median ratio of value to the next cue's distance, `(frame[i+1] − frame[i]) × 576`, is
1.001; 5th–95th percentile 0.88–1.17). 367 is about 22,050 / 60, so `value / 367` presumably turns
samples into 1/60 s ticks. The last cue of a phrase (often expression 0) carries the length of the
silence after it. The cue's own time is its frame's start: `frame × 576 / 22050` s. The game pushes
the cue when it decodes that frame, one decode ahead of playback.

Expression numbers come in groups: 5–10, 15–21, 25–30, 35–40, 85–90 (and a few others). This
suggests per-character mouth-shape sets, but nothing in the C names them.

### After the stream

Every stream file is longer than its frames. What follows the last frame (or its cue) is never read:
the next sync byte is not `0xFF`/`0xF3`, so the stream ends there.

- 156 of the 453 US files end with an **ID3v1 tag** (`TAG`, 128 bytes: title, artist, album, year,
  comment, genre). The decoder parses it. Its fields are leftovers of the encoding tool, not game
  text. (EU 156, debug 159, ECTS 189.)
- The rest (1 to about 1,000 bytes per file; 140,337 bytes in US) is **never read** by the game. It
  looks like stale buffer contents of the tool that built the files: it does not repeat any data
  elsewhere in the ROM, and contains fragments like `C0 30 F3 FF` (a frame header, byte-reversed).
  The decoder reports these bytes as `padding` (verified unread, not verified filler).

`Decoded.covered` = frames (header, side info, main data) + cue strings + ID3v1 tag.
`Decoded.padding` = the unread bytes after the stream.

### Exports

- **MP3 (clean)**: the frames back to back, without the cue strings and the trailer, with each
  frame's copyright bit cleared (in these files it means "a cue follows"). A standard MPEG-2 layer III
  stream: every player and `decodeAudioData` take it.
- **Cues .json**: frame, sample, time, expression, value, morph duration and the raw bytes of each cue.
- **WAV** (UI-side, `src/ui/uiexport.ts`): the clean MP3 decoded by the browser
  (`OfflineAudioContext.decodeAudioData` at 22,050 Hz) and written as 16-bit PCM.

## The decoder's Huffman tables (bank 0x17 entries 4–6)

`mp3_playStream` loads them the first time a stream starts:
`D_800E0E20 = rom_loadPath(0, 2, 0x17, 4)`, `D_800E0E24 = …5`, `D_800E0E28 = …6`.
`mp3_initTables` relocates `D_800E0E20[i] += D_800E0E28` for i = 1..33. `D_800E0E2C` notes that they
are loaded. `mp3_pullFrame` frees them when the stream stops (except on level 0x35).

### 0x17/4: tree offsets (`D_800E0E20`)

`s32 treeOffset[34]`, one per Huffman table number (`tableSelect` 0–31, count1 tables A/B = 32/33),
relative to the tree data, then 8 zero bytes that no loop reads (padding). Entry 0 is 0 and is not
relocated: `mp3_decodeHuffman` sees a null pointer and zero-fills that region. Tables 4 and 14 (not
used by valid MPEG streams) have trees of their own, copies of tables 5 and 15, as in the C list
`gMp3HuffTables`.

### 0x17/5: 8-bit lookup (`D_800E0E24`)

`u8 value[34][256]` then `u8 length[34][256]` (the `+ 0x2200` in `mp3_decodeHuffCode`,
`game/Audio/Mp3Decoder/mp3huffman.s`). The index is `table * 256 + next 8 bits`. A non-zero length
gives the code length and `value = y << 4 | x` (for the count1 tables the low nibble is `vwxy`). A
zero length means the code is longer than 8 bits. Table 0's rows are zero and never read (padding).

### 0x17/6: trees (`D_800E0E28`)

4-byte nodes `{u8 child0, u8 child1, s8 x, s8 y}`. `x == -1` marks an inner node; its children are
`child0` / `child1` nodes (4 bytes each) after it, for bit 0 / bit 1. Other nodes are leaves
giving `(x, y)`. The walk starts at the root (`treeOffset[table]`) with the code's first bit
(`mp3_decodeHuffCode` takes this path only when the lookup length is 0). Each tree has `2 × codes −
1` nodes and every node is reached. After the last tree (table 33, ending at 0xA40C) there is one
more node `{0, 0, −1, −1}` that no tree reaches, likely an end marker (padding).

The trees decode to exactly the codes of the C's own (unreferenced) lists `gMp3HuffCodes1 …
gMp3HuffCodesB` in `mp3decoder.c`, whose `code` field is the code bit-reversed; `test/voice.test.ts`
checks this for all 33 tables, and checks every lookup entry against the trees.

### Debug ROM

The debug ROM has one file, `t/23/4` (rzip): `treeOffset[34]` at 0 (relative to the file start: the
first tree is at 0x4488), the lookup at 0x88, the trees at 0x4488, then the end-marker node and 8 zero
bytes. The lookup and trees are byte-identical to US entries 5 and 6. The debug loader is not
decompiled; the layout comes from the offsets.

## What starts a stream (links for other formats)

| caller | track id | source |
|---|---|---|
| cutscene event type 0xB, `u.mp3.action == 0` | `event->value` | `game/Cutscene/SeqEvents/seqevents.c:cutscene_handleEvent2` |
| context-text sound list | `TextResource.sounds[i]` (u16), one per text-box event 0x20 | `game/Text/ContextText/contexttext.c:text_playNextSound` |
| script command handler 5, opcode 0 | `track` | `game/Script/MusicCmd/musiccmd.c:script_streamCommand` |
| object script | `(gScriptArg0 << 8) + gScriptArg1`, positional | `game/Script/ObjScript/objscript.c:script_startTrackAt` |
| timed event | `gEventParam`, positional | `game/Event/TimedEvent/timedevent.c:event_startMp3Track` |
| music sequence controllers 0x1B / 0x1A | `mpegBank * 100 + value` | `init/Audio/SeqCtrl/seqctrl.c:audio_ctrlMp3Start` |
| front-end menu page change | 0xBE–0xC0, 0xC8–0xC9 (random) | `game/Save/FrontEnd/frontend.c:save_updateSettingsAndCodesPage` |
| cheat code entry | 0xC1–0xC7 | `game/Hud/HudOverlay/hudoverlay.c:hud_updateCodeEntry` |

Special ids: 210 plays without the low-pass filter (`mp3_startTrack`); 125–128, 368, 369 and ≥ 457
do not duck the music (`init/Audio/Tune/tune.c`). The text and cutscene decoders can link to
`t/22/<id>`.

## Open questions

- Who writes `D_800427F0` (read and cleared in `scriptedexpression.c`, compared with 1000)? No C or
  `.s` file writes it; perhaps nothing does, and modes 1 and 2 never trigger.
- Cue byte 2 (1 or 2) and byte 1 (`:`) are not read by the C. Byte 2 may tell two speakers apart.
- The meaning of the expression numbers per character (the model definitions' expression tables).
- Where ECTS keeps its Huffman tables, and how ECTS maps track ids to bank 0x17.
- The origin of the unread bytes after each stream.
