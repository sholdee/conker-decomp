# Save data layout (bank 0x07)

Decoder: `viewer/src/formats/savedata/index.ts`. Format `savedata`. Source:
`src/game/Save/SaveData/savedata.c`.

`save_readFile` and `save_writeSlot` load `gSaveEntryBits = (u8 *)rom_loadPath(NULL, 1, 7) + 8`. With
depth 1 the loader loads bank 0x07's own table; `+ 8` skips its single `RomTableEntry`, so the data is
the bank's only file (`t/7/0`). It is `LEVEL_COUNT` (69) bytes: entry `i` is the number of bits of
`gPlayedCutscenes[i]` (an `s64` mask) stored in a save file.

## The EEPROM save file

From the store order in `save_writeSlot` (and `save_readFile`), one 0x80-byte file:

| offset | size | field |
|---|---|---|
| 0x00 | 2 | checksum: the sum of bytes 2..0x7F, each shifted left by `i & 3`, seeded with 0xCC |
| 0x02 | 1 | save slot (0-2) |
| 0x03 | 4 | sequence (the newest file of a slot wins) |
| 0x07 | 27 | `gTaskDoneBits` |
| 0x22 | 9 | `gSeenTextBits` |
| 0x2B | 1 | `gCheckpointLevel` |
| 0x2C | 1 | `gCheckpointSpawn` |
| 0x2D | 2 | `D_800BE3E4` (score) |
| 0x2F | 4 | `gPlayTime` (seconds) |
| 0x33 | 69 | each level's `gPlayedCutscenes` entry, MSB first, in `gSaveEntryBits[i]` bits |

## Evidence: one bit per cutscene

On every ROM, `gSaveEntryBits[level]` equals 1 + the index of the level's last cutscene in bank 0x06
(0 when the level has none). So each bit of `gPlayedCutscenes[level]` marks one cutscene as played.
The tests check this. The total is 546 bits = 69 bytes on US and EU, exactly the 69 bytes
`save_writeSlot` clears (debug 514 bits, ECTS 435).

## Views and exports

A table of levels with their bit count, the byte and bit where the entry starts in the save file and the
cutscene count; a table of the save file's fields. Exports: JSON, CSV.

## Versions

All four ROMs: one 69-byte file (ECTS: bank 0x08). Fully covered.

## Rename candidate

`gSaveEntryBits` → `gLevelCutsceneCounts` (or `gPlayedCutsceneBits`): the count of cutscenes per level,
one saved bit each (evidence above).
