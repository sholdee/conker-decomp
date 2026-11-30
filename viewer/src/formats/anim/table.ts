// Bank 0F: a model's animation table (gModelAnimTables[id]) and the data stored around it.
//
// src: src/game/Model/ModelLoad/modelload.c:model_loadAnimTable (AnimHeaderRaw; scripts, hits and reactions are
//      offsets from the file start; the script list's offsets and the anim entries' event offsets are relative to the
//      table, the file + 0x10), model_relocateAnimTable (entries up to unk0 == 999), model_getAnimGroupLeader
// src: src/game/Actor/ActorMotion/actormotion.c:actor_playAnim (entry[0] >= 30000 stops), actor_startAnimState
//      (entry[0]: the clip in bank 02 [baseCharacterType]; entry[1]: gAnimStateProcs index; +4: TimedEvent list),
//      ActorReaction, actor_findReaction (reactionsSize / 0x18 entries)
// src: src/game/Event/TimedEvent/timedevent.c:event_runTimedEvents (TimedEvent; the list ends at a time >= 900)
// src: src/game/Script/ObjScript/objscript.c:script_getScript (ScriptEntry {script, id}, ended by a NULL script),
//      script_runActor (5-byte commands; a byte >= 247 is a one-byte label)
// src: include/structs.h:HitReaction (0x28 bytes; actor_getHitReactions)

import { f32, isFill, mergeRanges, s16, s32, u16, type Range } from '../../core/bytes.ts';

export const ANIM_TABLE_END = 999; // src: modelload.c:model_relocateAnimTable
export const ANIM_STOP = 30000; // src: actormotion.c:actor_playAnim (entry[0] >= 30000: actor_stopAnim)

export interface TimedEvent {
  time: number;
  id: number;
  parameter: number;
}

export interface AnimEntry {
  /** entry[0]: the clip's header index in bank 02 [baseCharacterType] (its frames are the next entry). */
  asset: number;
  /** entry[1]: index into gAnimStateProcs (called when the clip reaches its last frame). */
  state: number;
  /** Byte offset of the event list in the file, or 0. */
  eventsAt: number;
  events: TimedEvent[];
}

export interface ReactionStep {
  anim: number;
  speed: number;
  flags: number;
}

/** ActorReaction (0x18 bytes). */
export interface ActorReaction {
  kind: number;
  sound: number;
  unk8: number;
  steps: ReactionStep[];
}

/** HitReaction (0x28 bytes), the fields include/structs.h names. */
export interface HitReaction {
  kind: number;
  sound: number;
  handler: number;
  unk9: number;
  unkA: number;
  offsetY: number;
  unkE: number;
  unkF: number;
  headingOffset: number;
  xzVelocity: number;
  yVelocity: number;
  gravity: number;
  unk20: number;
  /** HitReaction.pad21: never read (proven unused; counted as padding whatever it holds). */
  pad21: number;
  immunity: number;
  flags: number;
}

export type ScriptToken = { label: number } | { op: number; args: [number, number, number, number] };

export interface ObjScript {
  id: number;
  at: number;
  tokens: ScriptToken[];
}

export interface AnimTable {
  entries: AnimEntry[];
  reactions: ActorReaction[];
  hits: HitReaction[];
  scripts: ObjScript[];
  /** Event lists that no entry points at (left in the file). */
  orphanEvents: TimedEvent[][];
  /** ActorReaction entries that the header does not point at (reactions = 0), left in the file. */
  orphanReactions: ActorReaction[];
  /** Raw offsets of the header. */
  header: { scripts: number; hits: number; reactions: number; reactionsSize: number };
}

interface Section {
  name: string;
  start: number;
  end: number;
}

export function decodeAnimTable(b: Uint8Array): { table: AnimTable; covered: Range[]; padding: Range[]; warnings: string[] } {
  const warnings: string[] = [];
  const covered: Range[] = [];
  const padding: Range[] = [];
  /** The pad bytes inside the sections: padding when 0, else left uncovered (no code reads them). */
  const pads: Range[] = [];
  const sections: Section[] = [];
  if (b.length < 0x18) throw new Error('anim table too short');
  const header = { scripts: s32(b, 0), hits: s32(b, 4), reactions: s32(b, 8), reactionsSize: s32(b, 12) };
  sections.push({ name: 'header', start: 0, end: 0x10 });
  const T = 0x10;

  // The entries.
  const entries: AnimEntry[] = [];
  let o = T;
  for (;;) {
    if (o + 8 > b.length) throw new Error('anim table runs past the file without the 999 entry');
    const asset = u16(b, o);
    if (asset === ANIM_TABLE_END) break;
    const ev = s32(b, o + 4);
    entries.push({ asset, state: u16(b, o + 2), eventsAt: ev ? ev + T : 0, events: [] });
    o += 8;
  }
  sections.push({ name: 'entries', start: T, end: o + 8 });

  // Timed event lists (several entries can share one). The header's sections bound them: in two ECTS tables
  // (prototype data) a list has no 999 entry before the reactions, and event_runTimedEvents would read on into them.
  const bounds = [header.scripts, header.hits, header.reactions].filter((x) => x > 0);
  const lists = new Map<number, TimedEvent[]>();
  for (const e of entries) {
    if (!e.eventsAt) continue;
    let list = lists.get(e.eventsAt);
    if (!list) {
      list = [];
      let p = e.eventsAt;
      for (;;) {
        if (p + 12 > b.length) throw new Error(`event list at 0x${e.eventsAt.toString(16)} has no end`);
        if (p > e.eventsAt && bounds.includes(p)) {
          warnings.push(`event list at 0x${e.eventsAt.toString(16)} has no end entry (time >= 900) before the section at 0x${p.toString(16)}; the game reads on into it`);
          break;
        }
        const time = f32(b, p);
        list.push({ time, id: b[p + 7], parameter: s32(b, p + 8) });
        pads.push({ start: p + 4, end: p + 7 }); // TimedEvent.pad[3]
        if (!isFill(b, p + 4, p + 7, 0)) warnings.push(`event at 0x${p.toString(16)}: non-zero padding`);
        p += 12;
        if (time >= 900) break; // src: timedevent.c:event_runTimedEvents (time < 900.0f runs; 999.0f ends)
      }
      lists.set(e.eventsAt, list);
      sections.push({ name: 'events', start: e.eventsAt, end: p });
    }
    e.events = list;
  }

  // Reactions.
  const reactions: ActorReaction[] = [];
  if (header.reactions && header.reactionsSize) {
    const n = Math.floor(header.reactionsSize / 0x18);
    const r = reactionsAt(b, header.reactions, n, pads, false)!;
    if (r.some((x) => x.padNonZero)) warnings.push('reaction padding bytes are not 0');
    reactions.push(...r.map(({ padNonZero, ...x }) => x));
    sections.push({ name: 'reactions', start: header.reactions, end: header.reactions + header.reactionsSize });
  }

  // The script list and the scripts.
  const scripts: ObjScript[] = [];
  let listEnd = 0;
  if (header.scripts) {
    let p = header.scripts;
    for (;;) {
      if (p + 8 > b.length) throw new Error('script list has no end');
      const off = s32(b, p);
      if (off === 0) break; // src: modelload.c:model_relocateOffsetList, objscript.c:script_getScript
      scripts.push({ id: b[p + 4], at: off + T, tokens: [] });
      pads.push({ start: p + 5, end: p + 8 }); // ScriptEntry.pad[3]
      if (!isFill(b, p + 5, p + 8, 0)) warnings.push(`script list entry at 0x${p.toString(16)}: pad bytes are not 0`);
      p += 8;
    }
    listEnd = p + 8;
    sections.push({ name: 'script list', start: header.scripts, end: listEnd });
  }

  // Hits: up to the next section (the table has no count; actor_resolveHit indexes it by attack).
  const starts = () => [...sections.map((s) => s.start), ...scripts.map((s) => s.at), b.length].sort((x, y) => x - y);
  const hits: HitReaction[] = [];
  if (header.hits) {
    const next = starts().find((s) => s > header.hits)!;
    const n = Math.floor((next - header.hits) / 0x28);
    if ((next - header.hits) % 0x28) warnings.push(`hit table of ${next - header.hits} bytes is not a multiple of 0x28`);
    for (let i = 0; i < n; i++) {
      const p = header.hits + i * 0x28;
      hits.push({
        kind: b[p],
        sound: s32(b, p + 4),
        handler: b[p + 8],
        unk9: b[p + 9],
        unkA: b[p + 0xa],
        offsetY: s16(b, p + 0xc),
        unkE: b[p + 0xe],
        unkF: b[p + 0xf],
        headingOffset: b[p + 0x10],
        xzVelocity: f32(b, p + 0x14),
        yVelocity: f32(b, p + 0x18),
        gravity: f32(b, p + 0x1c),
        unk20: b[p + 0x20],
        pad21: b[p + 0x21],
        immunity: b[p + 0x22],
        flags: u16(b, p + 0x24),
      });
      // HitReaction.pad21 (include/structs.h: u8 unk20 at 0x20, u8 pad21, u8 immunity at 0x22) is dead whatever it holds:
      // no C names it, and the readers (actormotion.c: actor_applyHit, actor_resolveHit, actor_testAttack,
      // actor_hitScripted, actor_startKnockback; the handlers get only the u8 reaction kind) load 0x20, 0x22 and 0x24 but
      // never 0x21. In the game code from 0x15059000 to 0x15060000 (the actor code of every version) the only loads at
      // offset 0x21 are the US ones of actor_moveHorizontal and actor_updatePlayerControls (fields of Actor.mv, an ActorCtl) and
      // their debug and ECTS counterparts (docs/formats/anim.md, "Anomalies"). The other pads count as padding when 0.
      pads.push({ start: p + 0x21, end: p + 0x22 });
      padding.push({ start: p + 0x21, end: p + 0x22 });
      for (const [s, e] of [[1, 4], [0xb, 0xc], [0x11, 0x14], [0x23, 0x24], [0x26, 0x28]]) {
        pads.push({ start: p + s, end: p + e });
        if (!isFill(b, p + s, p + e, 0)) warnings.push(`hit ${i}: HitReaction pad +0x${s.toString(16)} is not 0`);
      }
    }
    sections.push({ name: 'hits', start: header.hits, end: header.hits + n * 0x28 });
  }

  // Script bodies: each runs to the next script or section; a short zero tail is alignment.
  const bodies = [...new Set(scripts.map((s) => s.at))].sort((x, y) => x - y);
  for (const at of bodies) {
    const end = starts().find((s) => s > at)!;
    const tokens: ScriptToken[] = [];
    let p = at;
    while (p < end) {
      if (b[p] >= 247) {
        tokens.push({ label: b[p] });
        p += 1;
      } else if (end - p >= 5) {
        tokens.push({ op: b[p], args: [b[p + 1], b[p + 2], b[p + 3], b[p + 4]] });
        p += 5;
      } else break;
    }
    for (const s of scripts) if (s.at === at) s.tokens = tokens;
    sections.push({ name: 'script', start: at, end: p });
    if (p < end) {
      if (isFill(b, p, end, 0)) padding.push({ start: p, end });
      else warnings.push(`script at 0x${at.toString(16)}: ${end - p} bytes after its last command`);
    }
  }

  // Coverage: the sections, and zero fill between them and at the end. A gap that is exactly a run of event lists
  // (12-byte events, each list ended by a time >= 900) is an event list that no entry uses any more.
  sections.sort((x, y) => x.start - y.start || x.end - y.end);
  const orphans: TimedEvent[][] = [];
  const orphanReactions: ActorReaction[] = [];
  let at = 0;
  for (const s of sections) {
    if (s.start < at) {
      if (s.end > at && s.name !== 'events') warnings.push(`${s.name} at 0x${s.start.toString(16)} overlaps the data before it`);
    } else if (s.start > at) {
      const lists = (s.start - at) % 12 === 0 ? eventLists(b, at, s.start, pads) : null;
      const reacts = !lists && (s.start - at) % 0x18 === 0 ? reactionsAt(b, at, (s.start - at) / 0x18, pads, true) : null;
      if (lists) {
        orphans.push(...lists);
        covered.push({ start: at, end: s.start });
      } else if (reacts) {
        orphanReactions.push(...reacts.map(({ padNonZero, ...x }) => x));
        covered.push({ start: at, end: s.start });
      } else if (isFill(b, at, s.start, 0) && s.start - at < 16) padding.push({ start: at, end: s.start });
      else warnings.push(`${s.start - at} unknown bytes at 0x${at.toString(16)}`);
    }
    covered.push({ start: s.start, end: s.end });
    at = Math.max(at, s.end);
  }
  if (at < b.length) {
    if (isFill(b, at, b.length, 0) && b.length - at < 16) padding.push({ start: at, end: b.length });
    else warnings.push(`${b.length - at} unknown bytes at the end (0x${at.toString(16)})`);
  }
  // The pad bytes come out of the sections: zero ones are padding, the others stay uncovered.
  for (const r of pads) if (isFill(b, r.start, r.end, 0)) padding.push(r);
  return { table: { entries, reactions, hits, scripts, header, orphanEvents: orphans, orphanReactions }, covered: subtract(covered, pads), padding, warnings };
}

/** `ranges` without the bytes of `holes`. */
function subtract(ranges: Range[], holes: Range[]): Range[] {
  const hs = mergeRanges(holes);
  const out: Range[] = [];
  for (const r of mergeRanges(ranges)) {
    let at = r.start;
    for (const h of hs) {
      if (h.end <= at || h.start >= r.end) continue;
      if (h.start > at) out.push({ start: at, end: h.start });
      at = Math.max(at, h.end);
    }
    if (at < r.end) out.push({ start: at, end: r.end });
  }
  return out;
}

/**
 * `n` ActorReaction entries at `start` (src: actormotion.c:ActorReaction); their pad bytes go to `pads`. `strict` (the
 * search for reactions that the header does not point at): null when a pad byte is not 0.
 */
function reactionsAt(b: Uint8Array, start: number, n: number, pads: Range[], strict: boolean): (ActorReaction & { padNonZero: boolean })[] | null {
  const out: (ActorReaction & { padNonZero: boolean })[] = [];
  const mine: Range[] = [];
  for (let i = 0; i < n; i++) {
    const p = start + i * 0x18;
    if (p + 0x18 > b.length) return null;
    let padNonZero = false;
    for (const [s, e] of [[1, 4], [9, 10], [0x16, 0x18]]) {
      mine.push({ start: p + s, end: p + e });
      if (!isFill(b, p + s, p + e, 0)) padNonZero = true;
    }
    if (padNonZero && strict) return null;
    const steps: ReactionStep[] = [];
    for (let k = 0; k < 3; k++) steps.push({ anim: u16(b, p + 10 + k * 4), speed: b[p + 12 + k * 4], flags: b[p + 13 + k * 4] });
    out.push({ kind: b[p], sound: s32(b, p + 4), unk8: b[p + 8], steps, padNonZero });
  }
  pads.push(...mine);
  return out;
}

/** Event lists filling [start, end) exactly, or null. */
function eventLists(b: Uint8Array, start: number, end: number, pads: Range[]): TimedEvent[][] | null {
  const out: TimedEvent[][] = [];
  const mine: Range[] = [];
  let list: TimedEvent[] = [];
  for (let p = start; p < end; p += 12) {
    const time = f32(b, p);
    if (!(time >= 0 && time < 1000) || !isFill(b, p + 4, p + 7, 0)) return null;
    list.push({ time, id: b[p + 7], parameter: s32(b, p + 8) });
    mine.push({ start: p + 4, end: p + 7 });
    if (time >= 900) {
      out.push(list);
      list = [];
    }
  }
  if (list.length) return null;
  pads.push(...mine);
  return out;
}
