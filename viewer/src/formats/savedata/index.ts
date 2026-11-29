// Bank 0x07: the save data layout. One file of LEVEL_COUNT bytes: gSaveEntryBits, the number of bits each
// level's gPlayedCutscenes entry takes in an EEPROM save file.
//
// src: src/game/Save/SaveData/savedata.c:save_readFile - `gSaveEntryBits = (u8 *)rom_loadPath(NULL, 1, 7) + 8;`
// The loader loads the bank's own table (depth 1) and skips its one 8-byte RomTableEntry, so the bytes start
// at the bank's only file (t/7/0). save_writeSlot packs each level's entry MSB first in gSaveEntryBits[i]
// bits after the fixed fields of the 0x80-byte save file; save_readFile unpacks them the same way.
// Game quirk: save_writeSlot never writes the last partial byte, so the final totalBits % 8 bits are lost.

import type { FormatModule } from '../../core/format.ts';
import { LEVEL_ID } from '../../gen/names.ts';
import { prettyEnum } from '../../core/banks.ts';
import { inBank, versionBank } from '../datakit/bank.ts';
import { baseName, csvFile, jsonFile } from '../datakit/export.ts';

/** One field of the 0x80-byte EEPROM save file (save_writeSlot order). */
export interface SaveField {
  offset: number;
  size: number;
  name: string;
  what: string;
}

export interface SaveEntry {
  level: number;
  levelName?: string;
  /** gSaveEntryBits[level]: bits of gPlayedCutscenes[level] kept in the save file. */
  bits: number;
  /** First bit of the entry, counted MSB first from the start of the packed area. */
  bitOffset: number;
  /** 1 + the index of the level's last cutscene in bank 0x06 (not read by the game here). It equals `bits` on
   *  every ROM: one bit per cutscene, the bit of gPlayedCutscenes[level] that marks it played. */
  cutscenes?: number;
}

export interface SaveLayout {
  entries: SaveEntry[];
  totalBits: number;
  /** Bits save_writeSlot actually stores: it writes a byte only when the byte fills (`if (bit == 1) *p++ = byte`)
   *  and never flushes the last partial byte, so this is floor(totalBits / 8) * 8. */
  storedBits: number;
  /** totalBits - storedBits: the trailing bits that are never written and always read back as 0. */
  lostBits: number;
  /** The entry bits that are lost: level and the bit of gPlayedCutscenes[level] (= the cutscene index). */
  lost: { level: number; levelName?: string; bit: number }[];
  /** Save-file bytes save_writeSlot writes for the packed entries (it clears 69). */
  packedBytes: number;
  /** The fixed fields of the save file and the packed area. */
  fields: SaveField[];
}

// src: src/game/Save/SaveData/savedata.c:save_writeSlot (the order of the *p++ stores) and save_readFile.
const PACKED_AT = 0x33;
export const SAVE_FIELDS: SaveField[] = [
  { offset: 0x00, size: 2, name: 'checksum', what: 'u16 sum of bytes 2..0x7F, each << (i & 3), seeded with 0xCC' },
  { offset: 0x02, size: 1, name: 'saveSlot', what: 'save slot 0-2 the file belongs to' },
  { offset: 0x03, size: 4, name: 'sequence', what: 'u32 write counter; the newest file of a slot wins' },
  { offset: 0x07, size: 27, name: 'gTaskDoneBits', what: 'one bit per task id (done flags)' },
  { offset: 0x22, size: 9, name: 'gSeenTextBits', what: 'seen text ids; [8] also holds flags' },
  { offset: 0x2b, size: 1, name: 'gCheckpointLevel', what: 'enum LevelId' },
  { offset: 0x2c, size: 1, name: 'gCheckpointSpawn', what: 'spawn point' },
  { offset: 0x2d, size: 2, name: 'D_800BE3E4', what: 'score (player stat 6 on write, stat 9 on read)' },
  { offset: 0x2f, size: 4, name: 'gPlayTime', what: 'play time, seconds' },
  { offset: PACKED_AT, size: 69, name: 'gPlayedCutscenes', what: 'per level, gSaveEntryBits[i] bits, MSB first' },
];

/** Index of the last non-empty entry (-1 if none). */
const lastFilled = (c: { empty: boolean }[]) => c.reduce((m, x, i) => (x.empty ? m : i), -1);

export const savedata: FormatModule<SaveLayout> = {
  id: 'savedata',
  label: 'Save data layout (gSaveEntryBits)',
  category: 'data',
  match: (a, ex) => inBank(a, ex, 0x07, 1),
  describe: () => ({ label: 'Save data layout · gSaveEntryBits', name: 'gSaveEntryBits' }),
  decode(b, _a, ex) {
    const warnings: string[] = [];
    const entries: SaveEntry[] = [];
    let bit = 0;
    for (let i = 0; i < b.length; i++) {
      // src: src/game/Save/SaveData/savedata.c:save_readFile - mask = 1 << (gSaveEntryBits[i] - 1)
      const bits = b[i];
      if (bits > 64) warnings.push(`level ${i}: ${bits} bits is more than the s64 entry holds`);
      const cut = ex.node([versionBank(ex.version.id, 0x06), i]);
      entries.push({
        level: i,
        levelName: LEVEL_ID[i],
        bits,
        bitOffset: bit,
        cutscenes: cut?.isTable ? lastFilled(cut.children!) + 1 : undefined,
      });
      bit += bits;
    }
    // src: src/game/Save/SaveData/savedata.c:save_writeSlot - `if (bit == 1) { *p++ = byte; ... }`: a byte is
    // stored only once it fills; the loop has no final flush, so the last totalBits % 8 bits are dropped.
    const packedBytes = Math.floor(bit / 8);
    const storedBits = packedBytes * 8;
    const lost: SaveLayout['lost'] = [];
    for (const e of entries)
      for (let j = 0; j < e.bits; j++) {
        // MSB first: entry bit j of the stream is gPlayedCutscenes bit (bits - 1 - j)
        if (e.bitOffset + j >= storedBits) lost.push({ level: e.level, levelName: e.levelName, bit: e.bits - 1 - j });
      }
    if (packedBytes > 69) warnings.push(`the entries need ${packedBytes} bytes; save_writeSlot clears only 69`);
    if (b.length !== 69) warnings.push(`expected LEVEL_COUNT (69) entries, found ${b.length}`);
    return {
      value: { entries, totalBits: bit, storedBits, lostBits: bit - storedBits, lost, packedBytes, fields: SAVE_FIELDS },
      covered: [{ start: 0, end: b.length }],
      warnings: warnings.length ? warnings : undefined,
    };
  },
  exporters: [
    { id: 'json', label: 'JSON', run: (v, a) => [jsonFile(`${baseName(a)}_savedata.json`, v)] },
    {
      id: 'csv',
      label: 'CSV',
      run: (v, a) => [
        csvFile(
          `${baseName(a)}_save_entry_bits.csv`,
          v.entries.map((e) => ({ ...e, levelName: e.levelName ? prettyEnum(e.levelName) : '' })),
          ['level', 'levelName', 'bits', 'bitOffset', 'cutscenes'],
        ),
      ],
    },
  ],
};
