// "Export all": walks every asset (or one category), takes each one's first exporter (raw .bin when it has
// none, plus the stored .rzip on request) and streams the files into a zip on disk with fflate's streaming
// Zip. Writes through showSaveFilePicker where the browser has it, otherwise collects the zip into a Blob.

import { useEffect, useRef, useState } from 'preact/hooks';
import { CATEGORY_LABELS, type Category, type ExportFile } from '../core/asset.ts';
import type { Client } from './client.ts';
import { saveBlob } from './download.ts';
import { scratchName } from './romcache.ts';

const enc = new TextEncoder();
const safe = (s: string) => s.replace(/[^A-Za-z0-9._-]+/g, '_');
/** Formats that are already compressed are stored, not deflated again. */
const STORED_EXT = /\.(png|mp3|rzip|zip|jpg)$/i;

interface Sink {
  write(chunk: Uint8Array): Promise<void>;
  close(): Promise<void>;
  abort(): Promise<void>;
}

async function openSink(name: string): Promise<Sink> {
  const picker = (globalThis as unknown as { showSaveFilePicker?: (o: unknown) => Promise<{ createWritable(): Promise<any> }> }).showSaveFilePicker;
  if (picker) {
    const handle = await picker({ suggestedName: name, types: [{ description: 'Zip archive', accept: { 'application/zip': ['.zip'] } }] });
    const w = await handle.createWritable();
    return { write: (c) => w.write(c), close: () => w.close(), abort: () => w.abort() };
  }
  // No picker (Firefox, Safari): stream the zip into a scratch file in OPFS and download that file, so a
  // multi-hundred-MB export is on disk, not in memory. Each export has its own scratch file. The download reads
  // it after close() returns, so it is deleted later: SCRATCH_LIFE after the download, or, when the tab closes
  // first, by the sweep at the next start (App.tsx) or by Forget ROM. Without OPFS, collect the zip in memory.
  const tmp = await scratchFile();
  if (tmp) {
    const w = await tmp.handle.createWritable();
    const remove = () => tmp.dir.removeEntry(tmp.name).catch(() => undefined);
    return {
      write: (c) => w.write(c as Uint8Array<ArrayBuffer>),
      close: async () => {
        await w.close();
        saveBlob(name, await tmp.handle.getFile(), 'application/zip');
        setTimeout(remove, SCRATCH_LIFE);
      },
      abort: async () => {
        await w.abort().catch(() => undefined);
        await remove();
      },
    };
  }
  const parts: Uint8Array[] = [];
  return {
    write: async (c) => void parts.push(c),
    close: async () => saveBlob(name, new Blob(parts as BlobPart[], { type: 'application/zip' }), 'application/zip'),
    abort: async () => void (parts.length = 0),
  };
}

/** How long a downloaded scratch zip stays in OPFS: time for the browser to copy it into the downloads. */
const SCRATCH_LIFE = 10 * 60_000;

async function scratchFile(): Promise<{ dir: FileSystemDirectoryHandle; handle: FileSystemFileHandle; name: string } | null> {
  try {
    if (typeof FileSystemFileHandle === 'undefined' || !('createWritable' in FileSystemFileHandle.prototype)) return null;
    const dir = await navigator.storage.getDirectory();
    const name = scratchName();
    return { dir, name, handle: await dir.getFileHandle(name, { create: true }) };
  } catch {
    return null; // no OPFS (private browsing)
  }
}

const hasPicker = () => 'showSaveFilePicker' in globalThis;

export interface ExportJob {
  /** null: every category. */
  category: Category | null;
}

type State =
  | { phase: 'setup' }
  | { phase: 'running'; done: number; total: number; current: string; bytes: number }
  | { phase: 'done'; total: number; bytes: number; errors: string[] }
  | { phase: 'cancelled' }
  | { phase: 'error'; message: string };

export function ExportAllDialog(props: { client: Client; job: ExportJob; romTag: string; onClose: () => void }) {
  const [state, setState] = useState<State>({ phase: 'setup' });
  const [stored, setStored] = useState(false);
  const cancel = useRef(false);

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => e.key === 'Escape' && state.phase !== 'running' && props.onClose();
    addEventListener('keydown', onKey);
    return () => removeEventListener('keydown', onKey);
  }, [state.phase]);

  const what = props.job.category ? CATEGORY_LABELS[props.job.category] : 'All assets';
  const zipName = `conker-${props.romTag}-${props.job.category ?? 'all'}.zip`;

  const run = async () => {
    cancel.current = false;
    let sink: Sink;
    try {
      sink = await openSink(zipName);
    } catch (e) {
      if ((e as DOMException).name === 'AbortError') return; // picker dismissed
      return setState({ phase: 'error', message: (e as Error).message });
    }
    // fflate loads with the first export, not with the page.
    const { Zip, ZipDeflate, ZipPassThrough } = await import('fflate');
    const list = await props.client.assetList(props.job.category);
    let written = 0;
    let pending: Promise<void> = Promise.resolve();
    let failure: Error | null = null;
    const zip = new Zip((err, chunk, final) => {
      if (err) failure = err;
      else {
        written += chunk.length;
        pending = pending.then(() => sink.write(chunk));
      }
      if (final) pending = pending.then(() => sink.close());
    });
    const errors: string[] = [];
    const manifest: { id: string; label: string; format: string; files: string[] }[] = [];
    const addFile = (path: string, data: Uint8Array) => {
      const f = STORED_EXT.test(path) ? new ZipPassThrough(path) : new ZipDeflate(path, { level: 6 });
      zip.add(f);
      f.push(data, true);
    };
    try {
      for (let i = 0; i < list.length; i++) {
        if (cancel.current) {
          zip.terminate();
          await pending.catch(() => {});
          await sink.abort();
          return setState({ phase: 'cancelled' });
        }
        const a = list[i];
        if (i % 8 === 0) setState({ phase: 'running', done: i, total: list.length, current: a.label, bytes: written });
        let files: ExportFile[];
        try {
          files = await props.client.exportBundle(a.id, stored);
        } catch (e) {
          errors.push(`${a.id}: ${(e as Error).message}`);
          continue;
        }
        const dir = `${a.category}/${safe(a.id)}`;
        const paths = files.map((f) => (files.length === 1 ? `${a.category}/${safe(a.id)}${ext(f.name)}` : `${dir}/${f.name}`));
        files.forEach((f, k) => addFile(paths[k], typeof f.data === 'string' ? enc.encode(f.data) : f.data));
        manifest.push({ id: a.id, label: a.label, format: a.format, files: paths });
        if (failure) throw failure;
        // Let the writes drain now and then so memory stays bounded and the page stays responsive.
        if (i % 32 === 31) await pending;
      }
      addFile('manifest.json', enc.encode(JSON.stringify({ rom: props.romTag, what, assets: manifest, errors }, null, 1)));
      zip.end();
      await pending;
      if (failure) throw failure;
      setState({ phase: 'done', total: list.length, bytes: written, errors });
    } catch (e) {
      zip.terminate();
      await sink.abort().catch(() => {});
      setState({ phase: 'error', message: (e as Error).message });
    }
  };

  const mb = (n: number) => `${(n / 1024 / 1024).toFixed(1)} MB`;
  return (
    <div
      role="dialog"
      aria-modal="true"
      aria-label={`Export ${what}`}
      style={{ position: 'fixed', inset: '0', background: 'color-mix(in srgb, var(--bg) 70%, transparent)', display: 'grid', placeItems: 'center', zIndex: '50' }}
    >
      <div style={{ background: 'var(--panel)', border: '1px solid var(--line)', borderRadius: '12px', padding: '20px 24px', width: 'min(520px, calc(100vw - 32px))' }}>
        <h3 style={{ margin: '0 0 6px' }}>Export: {what}</h3>
        {state.phase === 'setup' && (
          <>
            <p class="fine" style={{ margin: '0 0 12px' }}>
              Every asset goes into one zip, in a folder per category: its format&rsquo;s first export (PNG for textures), or
              the raw unpacked .bin when it has none, and a manifest.json. Unexplained leftover pieces are included as raw
              .bin; only verified 00/FF padding is left out.
            </p>
            <label class="fine" style={{ display: 'block', marginBottom: '14px' }}>
              <input type="checkbox" checked={stored} onChange={(e) => setStored((e.currentTarget as HTMLInputElement).checked)} /> Also include the
              stored .rzip originals
            </label>
            <div class="btns" style={{ justifyContent: 'flex-end' }}>
              <button class="btn small" onClick={props.onClose}>
                Close
              </button>
              <button class="btn small primary" onClick={run}>
                {hasPicker() ? 'Choose file and export' : 'Export'}
              </button>
            </div>
          </>
        )}
        {state.phase === 'running' && (
          <>
            <div class="covbar" style={{ margin: '10px 0' }}>
              <span style={{ width: `${(100 * state.done) / Math.max(1, state.total)}%`, background: 'var(--accent)' }} />
            </div>
            <p class="fine" style={{ margin: '0 0 12px', overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' }}>
              {state.done.toLocaleString()} / {state.total.toLocaleString()} · {mb(state.bytes)} · {state.current}
            </p>
            <div class="btns" style={{ justifyContent: 'flex-end' }}>
              <button class="btn small" onClick={() => (cancel.current = true)}>
                Cancel
              </button>
            </div>
          </>
        )}
        {state.phase === 'done' && (
          <>
            <p>
              Exported {state.total.toLocaleString()} assets ({mb(state.bytes)}).
            </p>
            {state.errors.length > 0 && (
              <ul class="warnings">
                {state.errors.slice(0, 20).map((e) => (
                  <li key={e}>{e}</li>
                ))}
              </ul>
            )}
            <div class="btns" style={{ justifyContent: 'flex-end' }}>
              <button class="btn small primary" onClick={props.onClose}>
                Close
              </button>
            </div>
          </>
        )}
        {(state.phase === 'cancelled' || state.phase === 'error') && (
          <>
            <p class={state.phase === 'error' ? 'error' : 'fine'}>{state.phase === 'error' ? state.message : 'Export cancelled.'}</p>
            <div class="btns" style={{ justifyContent: 'flex-end' }}>
              <button class="btn small" onClick={() => setState({ phase: 'setup' })}>
                Back
              </button>
              <button class="btn small" onClick={props.onClose}>
                Close
              </button>
            </div>
          </>
        )}
      </div>
    </div>
  );
}

/** '.png' from 'tex_0001.png'; '' when there is none. */
function ext(name: string): string {
  const m = /\.[A-Za-z0-9]+$/.exec(name);
  return m ? m[0] : '';
}
