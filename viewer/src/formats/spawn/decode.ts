// Pure decoders of the three spawn banks. See docs/formats/spawn.md.

import { f32, s16, s32, u16, u32 } from '../../core/bytes.ts';
import { ACTOR_TYPE, CHARACTER_TYPE, PART_SET_ID } from '../../gen/names.ts';

// ---- bank 0x0E: SpawnRecord[] ------------------------------------------------------------------------------

/** include/structs.h:SpawnRecord, field names as in the header. */
export interface SpawnRecord {
  index: number;
  flags: number;
  removed: number;
  interaction_state: number;
  interactionName?: string;
  type: number;
  typeName?: string;
  unk5: number;
  x: number;
  y: number;
  z: number;
  angle: number;
  /** angle as degrees (high byte of a 16-bit binary angle). */
  angleDeg: number;
  intelwalk: number;
  unkE: number;
  turnRate: number;
  unk10: number;
  family: number;
  unk12: number;
  attachedObject: number;
  unk14: number;
  pad16: number;
  objFlags: number;
  nearRangeDefault: number;
  sightRange: number;
  pad1E: number;
  xz_scale: number;
  y_scale: number;
  unique_id: number;
  partSet: number;
  partSetName?: string;
  cullRadius: number;
  cullDistance: number;
  keepTime: number;
  maxLights: number;
}

export const SPAWN_RECORD_SIZE = 0x30;

export function readSpawnRecord(b: Uint8Array, o: number, index: number): SpawnRecord {
  // src: include/structs.h:SpawnRecord (size 0x30)
  const type = b[o + 4];
  const st = b[o + 3];
  const ps = b[o + 0x29];
  return {
    index,
    flags: u16(b, o),
    removed: b[o + 2],
    interaction_state: st,
    interactionName: ACTOR_TYPE[st],
    type,
    typeName: type === 0xff ? undefined : CHARACTER_TYPE[type],
    unk5: b[o + 5],
    x: s16(b, o + 6),
    y: s16(b, o + 8),
    z: s16(b, o + 0xa),
    angle: b[o + 0xc],
    angleDeg: (b[o + 0xc] * 360) / 256,
    intelwalk: b[o + 0xd],
    unkE: b[o + 0xe],
    turnRate: b[o + 0xf],
    unk10: b[o + 0x10],
    family: b[o + 0x11],
    unk12: b[o + 0x12],
    attachedObject: b[o + 0x13],
    unk14: s16(b, o + 0x14),
    pad16: u16(b, o + 0x16),
    objFlags: s32(b, o + 0x18) >>> 0,
    nearRangeDefault: b[o + 0x1c],
    sightRange: b[o + 0x1d],
    pad1E: u16(b, o + 0x1e),
    xz_scale: f32(b, o + 0x20),
    y_scale: f32(b, o + 0x24),
    unique_id: b[o + 0x28],
    partSet: ps,
    // partSet is 1-based (0 = none); PartSetId values are that 1-based index.
    partSetName: ps ? PART_SET_ID[ps] : undefined,
    cullRadius: u16(b, o + 0x2a),
    cullDistance: u16(b, o + 0x2c),
    keepTime: b[o + 0x2e],
    maxLights: b[o + 0x2f],
  };
}

export function readSpawnRecords(b: Uint8Array): { records: SpawnRecord[]; rest: number } {
  const n = Math.floor(b.length / SPAWN_RECORD_SIZE);
  const records: SpawnRecord[] = [];
  for (let i = 0; i < n; i++) records.push(readSpawnRecord(b, i * SPAWN_RECORD_SIZE, i));
  return { records, rest: b.length - n * SPAWN_RECORD_SIZE };
}

// ---- bank 0x10: the level's spawn paths -----------------------------------------------------------------------

/** include/structs.h:PathPoint. Point 0 is the path's centre (param = area radius / 8), later points waypoints (param = speed). */
export interface PathPoint {
  x: number;
  y: number;
  z: number;
  param: number;
}

export interface SpawnPath {
  /** Index into the level's own spawn records (bank 0x0E): gSpawnRecords[gSpawnFirstCount + record]. */
  record: number;
  /** PathTableEntry.offset (0 = the record keeps no path). */
  offset: number;
  /** PathTableEntry.count: points including the centre. */
  count: number;
  points: PathPoint[];
}

export interface SpawnPathTable {
  entries: number;
  paths: SpawnPath[];
  /** Records with a path. */
  withPath: number;
}

/**
 * src: src/game/Level/SpawnTable/spawntable.c:level_allocSpawnPaths - table[i - gSpawnFirstCount] for each of
 * the level's own records; an entry with offset != 0 gives gSpawnPathCounts[i] = count and gSpawnPaths[i] =
 * table + offset. The table has one 8-byte PathTableEntry per record of bank 0x0E; its length is not stored, so
 * it is taken from the record count when known, else from the first nonzero offset.
 */
export function readSpawnPaths(b: Uint8Array, recordCount: number | undefined, used: boolean[], warnings: string[]): SpawnPathTable {
  let entries = recordCount;
  if (entries === undefined) {
    let first = b.length;
    for (let i = 0; i * 8 + 8 <= first; i++) {
      const off = s32(b, i * 8);
      if (off > 0) first = Math.min(first, off);
    }
    entries = Math.floor(first / 8);
  }
  if (entries * 8 > b.length) {
    warnings.push(`table needs ${entries} entries but the file has ${b.length} bytes`);
    entries = Math.floor(b.length / 8);
  }
  for (let i = 0; i < entries * 8; i++) used[i] = true;
  const paths: SpawnPath[] = [];
  let withPath = 0;
  for (let i = 0; i < entries; i++) {
    const offset = s32(b, i * 8);
    const count = s32(b, i * 8 + 4);
    const points: PathPoint[] = [];
    if (offset !== 0) {
      withPath++;
      if (offset < entries * 8 || offset + count * 8 > b.length || count < 0) {
        warnings.push(`record ${i}: path at 0x${offset.toString(16)} (${count} points) is outside the file`);
      } else {
        for (let k = 0; k < count; k++) {
          const o = offset + k * 8;
          points.push({ x: s16(b, o), y: s16(b, o + 2), z: s16(b, o + 4), param: u16(b, o + 6) });
          for (let j = o; j < o + 8; j++) used[j] = true;
        }
      }
    } else if (count !== 0) {
      warnings.push(`record ${i}: no path but count ${count}`);
    }
    paths.push({ record: i, offset, count, points });
  }
  return { entries, paths, withPath };
}

// ---- bank 0x12: per-model sound tables (gSpawnModelData) ---------------------------------------------------

/**
 * One sound command of a model's table. event_resolveSoundCommand replaces an event's sound command whose id
 * (bits 0-14) is >= 2000 with gSpawnModelData[model][id - 2000]: an entry of 0 plays nothing. When the event's
 * own word has no flags (bits 21 and 24-31 clear) the entry is used whole, else only its low 24 bits. Then, if
 * bits 16-31 are not all zero, the sound plays only when bits 24-31 (chance) >= a random byte, and bits 16-20
 * pick one of that many variants (sound_pickVariant). The skip-while-busy test (bit 21) runs on the event's
 * word before the lookup, so bit 21 of an entry has no effect.
 */
export interface SoundCommand {
  slot: number;
  /** Event sound id that selects this slot (2000 + slot). */
  eventId: number;
  raw: number;
  sound: number;
  variants: number;
  skipIfBusy: boolean;
  chance: number;
}

export function readSoundTable(b: Uint8Array): SoundCommand[] {
  const out: SoundCommand[] = [];
  for (let i = 0; i + 4 <= b.length; i += 4) {
    // src: src/game/Event/TimedEvent/timedevent.c:event_resolveSoundCommand
    const raw = u32(b, i);
    out.push({
      slot: i / 4,
      eventId: 2000 + i / 4,
      raw,
      sound: raw & 0x7fff,
      variants: (raw >>> 16) & 0x1f,
      skipIfBusy: (raw & 0x200000) !== 0,
      chance: raw >>> 24,
    });
  }
  return out;
}
