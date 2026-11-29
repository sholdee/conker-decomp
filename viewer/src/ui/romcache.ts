// Keeps the user's ROM in the browser's origin-private file system (OPFS), so a reload does not ask
// for it again. Nothing leaves the machine. "Forget ROM" deletes it.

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

export async function saveCachedRom(bytes: Uint8Array): Promise<boolean> {
  const d = await dir();
  if (!d) return false;
  try {
    const h = await d.getFileHandle(NAME, { create: true });
    const w = await h.createWritable();
    await w.write(bytes as Uint8Array<ArrayBuffer>);
    await w.close();
    return true;
  } catch {
    return false;
  }
}

export async function forgetCachedRom(): Promise<void> {
  const d = await dir();
  await d?.removeEntry(NAME).catch(() => undefined);
}
