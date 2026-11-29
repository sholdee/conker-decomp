// ROM intake: byte-order normalization (.z64/.v64/.n64) and version detection by SHA-1.

import { versionBySha1, type VersionInfo } from './versions.ts';

export type ByteOrder = 'z64' | 'v64' | 'n64';

export function detectByteOrder(b: Uint8Array): ByteOrder | null {
  const m = (b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3];
  if (m === (0x80371240 | 0)) return 'z64'; // big-endian, native
  if (m === 0x37804012) return 'v64'; // 16-bit byteswapped
  if (m === 0x40123780) return 'n64'; // 32-bit little-endian
  return null;
}

/** Converts in place to big-endian (z64) order. */
export function toBigEndian(b: Uint8Array, order: ByteOrder): Uint8Array {
  if (order === 'v64') {
    for (let i = 0; i + 1 < b.length; i += 2) {
      const t = b[i];
      b[i] = b[i + 1];
      b[i + 1] = t;
    }
  } else if (order === 'n64') {
    for (let i = 0; i + 3 < b.length; i += 4) {
      let t = b[i];
      b[i] = b[i + 3];
      b[i + 3] = t;
      t = b[i + 1];
      b[i + 1] = b[i + 2];
      b[i + 2] = t;
    }
  }
  return b;
}

export async function sha1Hex(b: Uint8Array): Promise<string> {
  const digest = await crypto.subtle.digest('SHA-1', b as Uint8Array<ArrayBuffer>);
  return Array.from(new Uint8Array(digest), (x) => x.toString(16).padStart(2, '0')).join('');
}

export interface LoadedRom {
  bytes: Uint8Array;
  order: ByteOrder;
  sha1: string;
  version: VersionInfo;
  /** Internal name from the header (0x20, 20 chars). */
  title: string;
  /** Milliseconds for the byte-order pass and the SHA-1. */
  timings: { normalize: number; sha1: number };
}

export class RomError extends Error {}

/** Normalizes and identifies a ROM image. Takes ownership of `raw` (it is byteswapped in place). */
export async function loadRom(raw: Uint8Array): Promise<LoadedRom> {
  const order = detectByteOrder(raw);
  if (!order) throw new RomError('Not an N64 ROM: unknown header magic.');
  const t0 = performance.now();
  const bytes = toBigEndian(raw, order);
  const t1 = performance.now();
  const sha1 = await sha1Hex(bytes);
  const timings = { normalize: t1 - t0, sha1: performance.now() - t1 };
  const version = versionBySha1(sha1);
  const title = String.fromCharCode(...bytes.subarray(0x20, 0x34)).trim();
  if (!version) {
    throw new RomError(
      `Unrecognized ROM (SHA-1 ${sha1}, title "${title}"). Conker Explorer supports the US, EU, ` +
        'debug (Oct 2000) and ECTS (Aug 2000) ROMs of Conker’s Bad Fur Day.',
    );
  }
  return { bytes, order, sha1, version, title, timings };
}
