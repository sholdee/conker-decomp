// Locates the local ROMs for tests. ROMs are never committed; tests for a missing ROM are skipped.
// Default: the repo root's baserom.<ver>.z64 (symlinks are fine). Override with CONKER_ROM_DIR.

import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { loadRom, type LoadedRom } from '../src/core/rom.ts';
import type { VersionId } from '../src/core/versions.ts';
import { Explorer } from '../src/core/explorer.ts';
import { FORMATS } from '../src/formats/index.ts';

const dir = process.env.CONKER_ROM_DIR ?? resolve(import.meta.dirname, '../..');

export const romPath = (v: VersionId) => resolve(dir, `baserom.${v}.z64`);
export const hasRom = (v: VersionId) => existsSync(romPath(v));

const cache = new Map<VersionId, Promise<LoadedRom>>();
export function rom(v: VersionId): Promise<LoadedRom> {
  if (!cache.has(v)) cache.set(v, loadRom(new Uint8Array(readFileSync(romPath(v)))));
  return cache.get(v)!;
}

const exCache = new Map<VersionId, Promise<Explorer>>();
export function explorer(v: VersionId): Promise<Explorer> {
  if (!exCache.has(v)) exCache.set(v, rom(v).then((r) => new Explorer(r, FORMATS)));
  return exCache.get(v)!;
}

export const ALL: VersionId[] = ['us', 'eu', 'debug', 'ects'];
