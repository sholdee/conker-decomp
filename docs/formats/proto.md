# Prototype-only banks and layouts

The debug (Oct 2000) and ECTS (Aug 2000) ROMs have banks and record layouts that the retail ROMs do not have. The
decomp is of the US build, so no C exists for any of them. Every layout on this page comes from ROM evidence only. Each
section says what the evidence is and which US C it is compared with. Field meanings that the evidence does not fix are
marked "inferred" or "unknown".

Decoders: `viewer/src/formats/proto/` (the two prototype banks) and `viewer/src/formats/leveldata/structs.ts` (the
level data layouts). Test: `viewer/test/proto.test.ts`.

## Bank `before00`: view settings (ECTS bank 00, format `protoviews`)

71 compressed files of 0x80 bytes. 70 of them are byte-identical; entry 6 differs in two words.

| offset | size | contents |
|---|---|---|
| 0x00 | 0x20 | a section table: four `RomTableEntry {s32 offset; u32 info}` (as `rom_relocateTable` in `romtable.c` reads them: bits 0-27 size, bit 31 last): (0x20, 0x1E), (0x40, 0), (0x40, 0x40), (0x80, last) |
| 0x20 | 0x1E | section 0: 15 u16 (2, 1, 0x4E, 0, 0, 0, 0, 0x40, 0, 0xF, 0, 0, 0, 0, 4 in 70 files; entry 6 has 3 for the first and 0 for the eighth). Meaning unknown |
| 0x3E | 0x02 | zero (alignment; counted as padding) |
| 0x40 | 0x40 | section 2: four records `{f32 fovX, f32 fovY, f32 unk8, f32 unkC}` |

Section 2 holds {60.6, 50.0, 1.96, 2.9}, {87.899, 40.0, 1.23, 2.9}, {60.6, 50.0, 1.96, 2.9}, {60.6, 50.0, 1.96, 2.9}. The
US `view_setupView` (`src/game/View/Views/views.c`) sets fovX 60.6 and fovY 50.0 for a one-player view and a wider fovX
for the two-player layout, and sets `RenderView.unk64` per layout from `D_80082FA8[layout]` (1.66, 0.83, 1.68, 1.68,
1.66) and `unk68` to the constant 2.0. So the records are read as one per screen layout, with unk8 and unkC in the
roles of unk64 and unk68 (inferred). Section 1 is empty and section 3 is the end marker. Every byte is accounted for:
the table and both sections are covered and the gap is zero.

## Bank `after17`: controller input recordings (debug bank 18, ECTS bank 19, format `protoinput`)

The same 6 compressed files in both ROMs: three of 3600 bytes and three of 3008 bytes. Each file is a run of 6-byte
steps:

| offset | type | field |
|---|---|---|
| 0x0 | s8 | stickX |
| 0x1 | s8 | stickY |
| 0x2 | u16 | frames (how long the step is held) |
| 0x4 | u16 | buttons (`CONT_*` bits) |

Files 0-2 hold exactly 600 steps. Files 3-5 hold 500 steps, then an all-zero step and two zero bytes (padding).

Evidence: every buttons word is a combination of the libultra button masks (`include/PR/os_cont.h`: A 0x8000, B
0x4000, Z 0x2000, R 0x0010, C-left 0x0002, C-right 0x0001 occur), the stick values stay within -71..73 (the range of an
N64 stick), and frames is 1-8 in every step but the terminator. The steps of a file add up to 1505-2423 frames, 25 to
40 seconds at 60 Hz. So the files are taken to be recorded play, as an attract-mode demo would replay it (inferred:
nothing in the US code replays input, and the code that reads the bank is not decompiled). Nothing in a step names a
level or a character.

## Retail banks with a prototype layout

| what | version | layout | evidence |
|---|---|---|---|
| `LevelHeader` (bank 15 `[level][0]`) | debug | no `unk11`: taskCount, unk13, hasCameraLimit at 0x11-0x13; 0x14-0x15 pad | taskCount at 0x11 equals each level's task list length (see [leveldata.md](leveldata.md)) |
| `LevelHeader` | ECTS | the debug layout, 0x4B bytes: no `assetList` (0x4B) | every ECTS header is 0x4B bytes; bytes 0x00-0x4A match the debug header in most levels (1, 0x1E, ...); taskCount at 0x11 equals each level's task list length |
| `SpawnPoint` (bank 0C `[level][6]`) | ECTS | 0x10 bytes: s16 pos[3] (0x0), s16 cameraEye[3] (0x6), u8 tilt (0xC), u8 facing (0xD), s8 doorWalkTime (0xE), pad (0xF); no unk14 or link | of the 308 records whose pos equals a US record's, 308 have the US tilt and facing, 246 the US cameraEye (f32 in US) rounded to s16, and every non-zero 0xE is the US doorWalkTime; 0xF is 0 in all 363 records |
| placement index 0 (bank 0C `[level][0]`) | ECTS | records of 0x24 bytes: three s16 (0x0), u8 (0x6, always 1), 29 zero bytes | levels 11, 19 and 23 only (4, 8, 9 records); index 0 is empty in every retail and debug ROM and no C reads it. Each record's s16s are the x, y, z of one of the level's aim points (21 of 21; all of radius 300): all 4 of level 11, all 9 of level 23, the last 8 of level 19's 20. What used them is unknown |
| particle files (bank 00) | ECTS | files 17 and 18 hold 6 and 8 frames where `gParticleTexInfos` says 5 | both are whole multiples of frameSize (3520); the game draws `frameCount` frames (`sprite_setupParticleSlot`), so the extra frames are shown but not counted as covered |
| `gGroupedObjectDefaults` | debug, ECTS | 113 and 104 records (US 114) | the records after them are f32 data (see [containers.md](containers.md)) |
| text icon chain (`D_800915DC`) | ECTS | 17 TextureDescs: the US chain without the 10-frame 0xB1 one and the two after 0xB9; 0xA8, 0xA9 are RGBA16 | the TextureDescs link to their id arrays as in US; `text_getIconSize` has 0x12 cases (0xA8-0xB9). Which case draws which desc is inferred (US order) |
| `texturetables.c` | ECTS | a different layout: 36 runs map US words to ECTS words | see "Tables in the .data of other versions" in [containers.md](containers.md) |
| bank 09 model ids | debug, ECTS | shifted (debug -1 from 0x83, -2 from 0xE6; ECTS -4 to +4 below 0x77, -7 to -11 from 0x83, -6 from 0xAD, with gaps) | identical files, or the same size and section table, and the bone counts of the 0A sets; see [anim.md](anim.md), "Versions" |
| anim tables (bank 0F) | ECTS | two event lists have no end entry before the reactions | the decoder stops the list at the section; the game would read on |
| cutscenes (bank 06) | ECTS | uncompressed SeqFiles, so the table walk splits them into parts | see [cutscene.md](cutscene.md) |

## Open questions

- What reads `before00`, and what section 0's u16 words mean (one of them, 4, may be the record count of section 2).
- Whether `after17` is replayed by an attract mode, and for which level and character.
- What ECTS placement index 0 is for: a second list of some of the level's aim points, as s16, with a flag of 1.
- Which ECTS text code draws which icon.
