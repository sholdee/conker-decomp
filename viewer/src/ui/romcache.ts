// Keeps the user's ROM in the browser's origin-private file system (OPFS), so a reload does not ask
// for it again. Nothing leaves the machine. "Forget ROM" deletes it.
//
// The explorer worker saves the ROM (saveCachedRom runs there, on the bytes it already holds), so the page
// never needs a second 64 MB copy. In a dedicated worker the write uses createSyncAccessHandle, which every
// current browser has; createWritable is the fallback (Safari before 26 has no createWritable at all).
// Load and forget run on the page and in workers alike.

const NAME = 'rom.z64';

async function dir(): Promise<FileSystemDirectoryHandle | null> {
  try {
    return await navigator.storage.getDirectory();
  } catch {
    return null; // OPFS unavailable (e.g. private browsing)
  }
}

export async function loadCachedRom(): Promise<Uint8Array | null> {
  const d = await dir();
  if (!d) return null;
  try {
    const f = await (await d.getFileHandle(NAME)).getFile();
    return new Uint8Array(await f.arrayBuffer());
  } catch {
    return null;
  }
}

/** The sync access handle of a worker's OPFS file (not in the DOM typings of every TS lib). */
interface SyncHandle {
  truncate(size: number): void;
  write(b: Uint8Array, o: { at: number }): number;
  flush(): void;
  close(): void;
}

export async function saveCachedRom(bytes: Uint8Array): Promise<boolean> {
  const d = await dir();
  if (!d) return false;
  try {
    const h = await d.getFileHandle(NAME, { create: true });
    const sync = (h as unknown as { createSyncAccessHandle?: () => Promise<SyncHandle> }).createSyncAccessHandle;
    if (sync) {
      const s = await sync.call(h);
      try {
        s.truncate(0);
        if (s.write(bytes, { at: 0 }) !== bytes.length) throw new Error('short write');
        s.flush();
      } finally {
        s.close();
      }
      return true;
    }
    if (!('createWritable' in h)) return false;
    const w = await h.createWritable();
    await w.write(bytes as Uint8Array<ArrayBuffer>);
    await w.close();
    return true;
  } catch {
    // A half-written file would fail the SHA-1 check on the next load and be forgotten then; remove it now.
    await d.removeEntry(NAME).catch(() => undefined);
    return false;
  }
}

/**
 * Export All's scratch zips (ExportAll.tsx): `export.<id>.part`, one per export, so two tabs never share one.
 * (`export.zip.part`, the single name of earlier builds, matches too.)
 */
export const SCRATCH = /^export\.[\w.-]+\.part$/;
export const scratchName = () => `export.${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 8)}.part`;

/** The names in the OPFS root (the directory iterator is not in the DOM typings of every TS lib). */
async function names(d: FileSystemDirectoryHandle): Promise<string[]> {
  const out: string[] = [];
  try {
    for await (const n of (d as unknown as { keys(): AsyncIterable<string> }).keys()) out.push(n);
  } catch {
    // no iterator: nothing to sweep
  }
  return out;
}

/**
 * Deletes the scratch zips that were last written more than `olderThanMs` ago: what a closed tab left behind,
 * and every one with 0. A zip that another tab still writes is locked, and its removeEntry fails.
 */
export async function sweepScratch(olderThanMs: number): Promise<number> {
  const d = await dir();
  if (!d) return 0;
  let n = 0;
  for (const name of await names(d)) {
    if (!SCRATCH.test(name)) continue;
    try {
      if (olderThanMs > 0) {
        const f = await (await d.getFileHandle(name)).getFile();
        if (Date.now() - f.lastModified < olderThanMs) continue;
      }
      await d.removeEntry(name);
      n++;
    } catch {
      // locked by a running export, or gone already
    }
  }
  return n;
}

/** Deletes the saved ROM, and the game data other parts of the page left in OPFS ("Forget ROM"). */
export async function forgetCachedRom(): Promise<void> {
  const d = await dir();
  await d?.removeEntry(NAME).catch(() => undefined);
  await sweepScratch(0);
}
