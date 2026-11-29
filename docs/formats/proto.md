# Prototype-only banks and layouts

The debug (Oct 2000) and ECTS (Aug 2000) ROMs have banks and record layouts that the retail ROMs do not have. The
decomp is of the US build, so no C exists for the prototype builds. The layouts on this page come from ROM evidence,
except bank `after17`, whose record and replay code the US C still has (retail dropped only the bank). Each section
says what the evidence is and which US C it is compared with. Field meanings that the evidence does not fix are
marked "inferred" or "unknown".

Decoders: `viewer/src/formats/proto/` (the two prototype banks) and `viewer/src/formats/leveldata/structs.ts` (the
level data layouts). Test: `viewer/test/proto.test.ts`.

## Bank `before00`: view settings (ECTS bank 00, format `protoviews`)

71 compressed files of 0x80 bytes. 70 of them are byte-identical; entry 6 differs in two words of section 0.

| offset | size | contents |
|---|---|---|
| 0x00 | 0x20 | a section table: four `RomTableEntry {s32 offset; u32 info}` (as `rom_relocateTable` in `romtable.c` reads them: bits 0-27 size, bit 31 last): (0x20, 0x1E), (0x40, 0), (0x40, 0x40), (0x80, last) |
| 0x20 | 0x1E | section 0: 15 u16. Meaning unknown |
| 0x3E | 0x02 | zero (alignment; counted as padding) |
| 0x40 | 0x40 | section 2: four records `{f32 fovX, f32 fovY, f32 unk8, f32 unkC}` |

Evidence for section 2: record 0 starts with fovX 60.6 and fovY 50.0, the values that the US `view_setupView`
(`src/game/View/Views/views.c`) sets for a one-player view, and record 1 has a wider fovX, as the two-player layout
has there. `view_setupView` also sets `RenderView.unk64` per layout from `D_80082FA8[layout]` and `unk68` to one
constant; in the records unk8 varies by record and unkC is the same in all four. So the records are read as one per
screen layout, with unk8 and unkC in the roles of unk64 and unk68 (inferred). Section 1 is empty and section 3 is the
end marker. Every byte is accounted for: the table and both sections are covered and the gap is zero.

## Bank `after17`: attract-demo input (debug bank 18, ECTS bank 19, format `protoinput`)

The same 6 compressed files in both ROMs: three of 3600 bytes and three of 3008 bytes. Each file is an array of the
US C's `struct DemoInput` (`src/game/Os/EepromWrite/eepromwrite.c`):

| offset | type | field | use (`os_playDemoInput`) |
|---|---|---|---|
| 0x0 | s8 | x | `gPads[0].stick_x` |
| 0x1 | s8 | y | `gPads[0].stick_y` |
| 0x2 | u16 | time | `gFrameTicks`: the VI ticks this game frame lasts |
| 0x4 | u16 | buttons | `gPads[0].button` (`CONT_*` bits), with a live Start kept |

The replay code is in the US build. `padread.c` calls `os_playDemoInput` every game frame while `gFrontEndState` (or
the previous state) is 2, the attract demo. Each call copies record `gDemoInputIndex` into controller 1, sets
`gFrameTicks` to its `time`, sets `D_800E0BD2` to how many ticks the next record's `time` exceeds this one, and
advances the index, which stops at 0x1F3. So the replay reads records 0-499 (the C comment on `gDemoInput` says 500
frames), and one record is one game frame. `hudoverlay.c` fades the screen out at `0x1EA - gDemoInputIndex`;
`mainloop.c` and `gamemain.c` reseed the random generator with 0x81280783 in state 2, so a replay is deterministic;
`levelstart.c` and `frontend.c` take the spawn point from `D_800E0BD1` in demo mode. Nothing in US sets `gDemoInput`:
retail kept the code and dropped the bank.

The prototypes' own game code replays the bank with the same function. Found by its US shape (the record index
times 6, the stores to `gPads[0]`, the live Start kept), it is the US `os_playDemoInput` instruction for instruction in
both builds, with the same bound (`DEMO_REPLAY` in the decoder; `test/proto.test.ts` checks every row of this table):

| | debug | ECTS |
|---|---|---|
| `os_playDemoInput` | 0x151DFDF0 | 0x151C3770 |
| `slti $at, $v1, 0x1F3` (read `e[1].time` only below 0x1F3) | 0x151DFE2C | 0x151C37AC |
| `slti $at, $t5, 0x1F3`, `addiu $t7, $zero, 0x1F3` (the index stops at 0x1F3) | 0x151DFE80, 0x151DFE8C | 0x151C3800, 0x151C380C |
| `gDemoInput`, `gDemoInputIndex` (.bss) | 0x800C1440, 0x800C1444 | 0x800D0B50, 0x800D0B54 |
| loads of `gDemoInput` (every %hi/%lo pair in the game code) | 0x151DFE10, in the replay | 0x151C3790, in the replay |
| stores to `gDemoInput` | none | 0x151CA328, the loader |

The only other pair that builds the address of `gDemoInput` is the `addiu` that ends the unit's .bss clear loop
(`__osEepPifRam` comes before it). No load or store in the debugger segment or the init code has the low half of either
variable. The ECTS loader (0x151CA2FC) sets `gDemoInputIndex = 0` and `gDemoInput = rom_loadPath(NULL, 2, 0x19, demo)`
(0x150280D4, which walks the root table at 0xB802E0; ECTS bank 0x19 is `after17`), with `demo` the byte at
0x800D0D35. That byte is set at 0x151CA738 to a random demo that has not played yet, `(random >> 3) % 5`, with a
mask of the demos not yet played at 0x800D0B70 (refilled with 0x1F when it is 0); so ECTS plays files 0-4. Two 5-byte `.data` tables indexed by
the demo number (0x800912BC, 0x800912C4) give the values for 0x80077100 and 0x800D0D36 (the place of the US
`D_800E0BD1`, the demo spawn point); their meaning is not checked. ECTS also ends the demo when the index reaches 0x1F3
(0x151C44AC: `lw` the index, `addiu $at, $zero, 0x1F3`, `bne`, then `jal 0x151CA64C`, which sets `gFrontEndState` to
7). The debug build stores to `gDemoInput` nowhere, so it never loads the bank.

Coverage: the first 500 records of each file are covered. Files 0-2 hold 600 records. No code of either build reads a
record past 0x1F3 (the table above), so the last 100 (600 bytes per file, 1,800 per ROM) are dead data: the decoder
reads them as records (`unread`; the view lists them apart, and they pass the same checks as the read records) and
counts them as padding. Files 3-5 hold 500 records and 8 zero bytes (checked zero padding). The bank is 100% on both
ROMs.

ROM evidence that agrees: every buttons word is a combination of the libultra button masks
(`include/2.0L/PR/os_cont.h`; A, B, Z, R, C-left and C-right occur), the stick values stay within -71..73, and every
`time` is 1-8. The 500 read records add up to 1498-2100 ticks, 25 to 35 seconds at 60 Hz. Nothing in a record names a
level or a character.

## Retail banks with a prototype layout

| what | version | layout | evidence |
|---|---|---|---|
| `LevelHeader` (bank 15 `[level][0]`) | debug | no `unk11`: taskCount, unk13, hasCameraLimit at 0x11-0x13; 0x14-0x15 pad | taskCount at 0x11 equals each level's task list length (see [leveldata.md](leveldata.md)) |
| `LevelHeader` | ECTS | the debug layout, 0x4B bytes: no `assetList` (0x4B) | every ECTS header is 0x4B bytes; the values differ from debug in most levels (24 of 67 headers are equal), but bytes 0x46-0x4A equal the debug ones with no shift in 66 of 67, and taskCount at 0x11 equals each level's task list length |
| `SpawnPoint` (bank 0C `[level][6]`) | ECTS | 0x10 bytes: s16 pos[3] (0x0), s16 cameraEye[3] (0x6), u8 tilt (0xC), u8 facing (0xD), s8 doorWalkTime (0xE), pad (0xF); no unk14 or link | of the 308 records whose pos equals a US record's, 308 have the US tilt and facing, 246 the US cameraEye (f32 in US) rounded to s16, and every non-zero 0xE is the US doorWalkTime; 0xF is 0 in all 363 records |
| placement index 0 (bank 0C `[level][0]`) | ECTS | records of 0x24 bytes: three s16 (0x0), u8 (0x6, always 1), 29 zero bytes | levels 11, 19 and 23 only (4, 8, 9 records); index 0 is empty in every retail and debug ROM and no C reads it. Each record's s16s are the x, y, z of one of the level's aim points (21 of 21; all of radius 300): all 4 of level 11, all 9 of level 23, the last 8 of level 19's 20. What used them is unknown |
| particle files (bank 00) | ECTS | files 17 and 18 hold 6 and 8 frames where the ECTS `gParticleTexInfos` (0x8007D8D0) says 5; the US table says 6 and 8 | both are whole multiples of frameSize (3520). No ECTS level's particle slot list (retail bank 0C `[level][10]`, ECTS bank 0D) names 17 or 18, and the only ECTS read of the particle bank is `rom_findPath(&size, 2, 1, id)` with an id from that list. So the game never loads either file, and the 4 extra frames (14,080 bytes) count as dead data. The proof is in [textures.md](textures.md), "ECTS files 17 and 18" |
| `gGroupedObjectDefaults` | debug, ECTS | 113 and 104 records (US 114) | the records after them are f32 data (see [containers.md](containers.md)) |
| text icon chain (`D_800915DC`) | ECTS | 17 TextureDescs: the US chain without the 10-frame 0xB1 one and the two after 0xB9; 0xA8, 0xA9 are RGBA16 | the TextureDescs link to their id arrays as in US; `text_getIconSize` has 0x12 cases (0xA8-0xB9). Which case draws which desc is inferred (US order) |
| `texturetables.c` | ECTS | a different layout: 36 runs map US words to ECTS words | see "Tables in the .data of other versions" in [containers.md](containers.md) |
| bank 09 model ids | debug, ECTS | shifted (debug -1 from 0x83, -2 from 0xE6; ECTS -4 to +4 below 0x77, -7 to -11 from 0x83, -6 to -8 from 0xAD, -45/-46 from 0x10D, -55/-56 from 0x1AA, with gaps) | identical files, or the same size and header, and the bone counts of the 0A sets; see [anim.md](anim.md), "Versions" |
| clip headers (bank 02) | all; ECTS has more | 2/82/0 in every ROM, and in ECTS also 2/0/310, 312, 314, 2/21/4, 2/24/4 and 2/30/4, have an early header with no bytes 8-9 (step 1, descriptors from 0x8) | under the retail layout their descriptors run 2 bytes past the entry; from 0x8 they end at its data, a frame's bits fill header[5] exactly, and the frames entries hold the header's frame count at step 1. No anim table plays them. See [anim.md](anim.md), "Early header layout" |
| anim tables (bank 0F) | ECTS | two event lists have no end entry before the reactions | the decoder stops the list at the section; the game would read on |
| cutscenes (bank 06) | ECTS | uncompressed SeqFiles, so the table walk splits them into parts | see [cutscene.md](cutscene.md) |

## Open questions

- What reads `before00`, and what section 0's u16 words mean (one of them, 4, may be the record count of section 2).
- Which level and character each `after17` recording plays: in ECTS the two 5-byte tables at 0x800912BC and 0x800912C4
  (indexed by the demo number) choose them, but what their values mean is not checked; the debug build loads no demo.
  Why files 0-2 store 100 records more than the replay reads (no code of either build writes records through
  `gDemoInput`, so the recorder is not in either build), and why ECTS never picks file 5.
- What ECTS placement index 0 is for: a second list of some of the level's aim points, as s16, with a flag of 1.
- Which ECTS text code draws which icon.
- ECTS bank 09: 61 of its 422 models have no US id (`instance.ts` `BANK09_IDS`), so an attachment among them gets no
  game-logic runtime. US 0x39, 0x9C, 0x9F, 0xA3 and 0xA5 have no ECTS model, so INSTANCE_MODELS sets 8, 23, 25 and 28
  lose one model each on ECTS (set 28 its only one).
