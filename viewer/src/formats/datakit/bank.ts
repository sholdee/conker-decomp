// Shared helpers for the small data banks and the script banks: match an asset by its retail bank and build
// asset ids across versions. They are thin wrappers over the version bank map (core/versions.ts `banks`,
// asset.bank, ex.retailAsset): the debug prototype and ECTS insert banks, so their bank indices differ from
// the retail (US/EU) ones (docs/formats/containers.md, "Bank map").

import type { Asset } from '../../core/asset.ts';
import type { Explorer } from '../../core/explorer.ts';

/** True when `a` is a file `depth` table levels deep in retail bank `retail` (depth 1 = t/<bank>/<i>). */
export function inBank(a: Asset, ex: Explorer, retail: number, depth: number): boolean {
  void ex;
  return a.bank === retail && !!a.path && a.path.length === depth + 1;
}

/** Asset id of retail bank `retail`, entry path `idx`, in this ROM ('t/<bank>/<i>/...'), if it exists. */
export function bankAssetId(ex: Explorer, retail: number, ...idx: number[]): string | undefined {
  return ex.retailId([retail, ...idx]);
}

/** Index below the bank (path[1]). */
export const entryIndex = (a: Asset): number => a.path![1];
