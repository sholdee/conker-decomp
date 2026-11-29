// Locates the built audio engine module for tests. It is a build artefact (npm run build:wasm). Tests that
// need it are skipped when it is missing, except in CI, where a missing module is an error: the workflow
// builds it before the tests.

import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';

export const wasmPath = resolve(import.meta.dirname, '../src/wasm/conker_audio.wasm');

export function hasWasm(): boolean {
  const ok = existsSync(wasmPath);
  if (!ok && process.env.CI) throw new Error(`${wasmPath} is missing: run scripts/build-wasm.sh before the tests`);
  return ok;
}

export const wasmBytes = (): Uint8Array<ArrayBuffer> => new Uint8Array(readFileSync(wasmPath));
