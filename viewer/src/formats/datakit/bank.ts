// Shared helpers for the small data banks and the script banks: which bank of a version holds a retail
// bank's data, and asset ids across versions.
//
// The debug prototype and ECTS insert banks, so their bank numbers differ from retail (US/EU). ROM evidence
// (entry counts and sizes of every bank, checked by the tests): debug adds one bank at 0x18 (6 entries of
// 3600/3008 bytes), so retail 0x18.. are debug 0x19..; ECTS adds one bank at 0x00 (71 entries of 128 bytes)
// and the same new bank as debug at 0x19, so retail 0x00..0x17 are ECTS 0x01..0x18 and retail 0x18.. are
// ECTS 0x1A...

import type { Asset } from '../../core/asset.ts';
import type { Explorer } from '../../core/explorer.ts';
import type { VersionId } from '../../core/versions.ts';

/** This version's bank number for a retail bank. */
export function versionBank(v: VersionId, retail: number): number {
  if (v === 'debug') return retail >= 0x18 ? retail + 1 : retail;
  if (v === 'ects') return retail >= 0x18 ? retail + 2 : retail + 1;
  return retail;
}

/** The retail bank a version's bank holds, or undefined for a bank retail does not have. */
export function retailBank(v: VersionId, bank: number): number | undefined {
  if (v === 'debug') return bank === 0x18 ? undefined : bank > 0x18 ? bank - 1 : bank;
  if (v === 'ects') return bank === 0 || bank === 0x19 ? undefined : bank > 0x19 ? bank - 2 : bank - 1;
  return bank;
}

/** True when `a` is a file `depth` table levels deep in retail bank `retail` (depth 1 = t/<bank>/<i>). */
export function inBank(a: Asset, ex: Explorer, retail: number, depth: number): boolean {
  return !!a.path && a.path.length === depth + 1 && retailBank(ex.version.id, a.path[0]) === retail;
}

/** Asset id of retail bank `retail`, entry path `idx`, in this ROM ('t/<bank>/<i>/...'), if it exists. */
export function bankAssetId(ex: Explorer, retail: number, ...idx: number[]): string | undefined {
  const id = `t/${versionBank(ex.version.id, retail)}/${idx.join('/')}`;
  return ex.asset(id) ? id : undefined;
}

/** Index below the bank (path[1]). */
export const entryIndex = (a: Asset): number => a.path![1];
