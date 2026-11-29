// Promise-based client for the explorer worker.

import type { Api, Method, Response } from '../worker/protocol.ts';

type Promisified = {
  [K in Method]: (...args: Parameters<Api[K]>) => Promise<ReturnType<Api[K]>>;
};

export interface Client extends Promisified {
  /** Like coverage(), with progress callbacks. */
  coverageWithProgress(onProgress: (done: number, total: number) => void): Promise<ReturnType<Api['coverage']>>;
}

export function createClient(): Client {
  const worker = new Worker(new URL('../worker/worker.ts', import.meta.url), { type: 'module' });
  let next = 1;
  const pending = new Map<number, { resolve: (v: unknown) => void; reject: (e: Error) => void; progress?: (d: number, t: number) => void }>();
  worker.onmessage = (ev: MessageEvent<Response>) => {
    const r = ev.data;
    const p = pending.get(r.id);
    if (!p) return;
    if ('progress' in r) return p.progress?.(r.progress.done, r.progress.total);
    pending.delete(r.id);
    if (r.ok) p.resolve(r.value);
    else p.reject(new Error(r.error));
  };
  const call = (method: Method, args: unknown[], progress?: (d: number, t: number) => void, transfer: Transferable[] = []) =>
    new Promise((resolve, reject) => {
      const id = next++;
      pending.set(id, { resolve, reject, progress });
      worker.postMessage({ id, method, args }, transfer);
    });
  const methods: Method[] = ['open', 'openCached', 'tree', 'asset', 'bytes', 'decode', 'export', 'search', 'coverage', 'assetList', 'exportBundle', 'audioPack', 'stats'];
  const c = Object.fromEntries(
    methods.map((m) => [
      m,
      (...args: unknown[]) =>
        call(m, args, undefined, m === 'open' && args[0] instanceof Uint8Array ? [(args[0] as Uint8Array).buffer as ArrayBuffer] : []),
    ]),
  ) as unknown as Client;
  c.coverageWithProgress = (onProgress) => call('coverage', [], onProgress) as Promise<ReturnType<Api['coverage']>>;
  return c;
}
