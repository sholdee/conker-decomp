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

/** Files of other parts of the page that hold game data: Export All's scratch zip (ExportAll.tsx). */
const OTHERS = ['export.zip.part'];

/** Deletes the saved ROM, and the game data other parts of the page left in OPFS ("Forget ROM"). */
export async function forgetCachedRom(): Promise<void> {
  const d = await dir();
  for (const n of [NAME, ...OTHERS]) await d?.removeEntry(n).catch(() => undefined);
}
