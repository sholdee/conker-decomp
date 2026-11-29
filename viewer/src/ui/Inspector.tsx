// Right-hand inspector: what the asset is, exports, and (dev panel) where it lives and what loads it.

import type { Decoded } from '../core/asset.ts';
import { CATEGORY_LABELS } from '../core/asset.ts';
import { rangeBytes } from '../core/bytes.ts';
import type { AssetInfo } from '../worker/protocol.ts';
import type { Client } from './client.ts';
import { safeName, saveBlob, saveFiles } from './download.ts';
import { UI_EXPORTERS, type UiExporter } from './exporters.ts';
import { srcLink } from './links.ts';
import { fmtBytes } from './Tree.tsx';
import { UI_EXPORTERS } from './uiexport.ts';

const h = (n: number) => '0x' + n.toString(16).toUpperCase();

export function Inspector(props: { client: Client; asset: AssetInfo; decoded: Decoded | null; dev: boolean; open: (id: string) => void }) {
  const { asset: a, decoded: d, client } = props;
  const stored = a.rom.end - a.rom.start;
  const covered = d ? rangeBytes([...d.covered, ...(d.padding ?? [])]) : 0;
  const pct = a.unpackedSize ? (100 * covered) / a.unpackedSize : 0;

  const raw = async (which: 'stored' | 'unpacked') => {
    const len = which === 'stored' ? stored : a.unpackedSize;
    const b = await client.bytes(a.id, which, 0, len);
    saveBlob(`${safeName(a.id)}${which === 'stored' && a.compressed ? '.rzip' : ''}.bin`, b);
  };
  const run = async (x: string) => saveFiles(await client.export(a.id, x), `${safeName(a.id)}.zip`);
  // Exports that need the browser (a canvas, ...) run here, on the decoded value: see exporters.ts.
  const runUi = async (x: UiExporter) => {
    if (!d) return;
    try {
      saveFiles(await x.run(a, d, client), `${safeName(a.id)}.zip`);
    } catch (e) {
      alert(`Export failed: ${(e as Error).message}`);
    }
  };
  const uiExporters = UI_EXPORTERS[a.format] ?? [];

  return (
    <aside class="inspector">
      <section class="insp-sec">
        <h3>Asset</h3>
        <dl class="kv">
          <dt>Type</dt>
          <dd>{a.formatLabel}</dd>
          <dt>Category</dt>
          <dd>{CATEGORY_LABELS[a.category]}</dd>
          {a.name && (
            <>
              <dt>Name</dt>
              <dd>
                <code>{a.name}</code>
              </dd>
            </>
          )}
          <dt>Size</dt>
          <dd>
            {fmtBytes(a.unpackedSize)}
            {a.compressed ? ` (${fmtBytes(stored)} compressed)` : ''}
            {a.inData ? ` in the game's .data at +${h(a.inData.start)}` : ''}
          </dd>
          {a.note && (
            <>
              <dt>Note</dt>
              <dd>{a.note}</dd>
            </>
          )}
        </dl>
        {d?.warnings && d.warnings.length > 0 && (
          <ul class="warnings">
            {d.warnings.map((w) => (
              <li key={w}>{w}</li>
            ))}
          </ul>
        )}
      </section>
      <section class="insp-sec">
        <h3>Export</h3>
        <div class="btns">
          {a.exporters.map((x) => (
            <button class="btn small primary" onClick={() => run(x.id)} key={x.id}>
              {x.label}
            </button>
          ))}
          {(UI_EXPORTERS[a.format] ?? []).map((x) => (
            <button class="btn small primary" disabled={!d} onClick={() => runUi(x)} key={x.id} data-export={x.id}>
          {uiExporters.map((x) => (
            <button class="btn small primary" onClick={async () => saveFiles(await x.run(a, client), `${safeName(a.id)}.zip`)} key={'ui:' + x.id}>
              {x.label}
            </button>
          ))}
          <button class="btn small" onClick={() => raw('unpacked')}>
            Raw .bin
          </button>
          {a.compressed && (
            <button class="btn small" onClick={() => raw('stored')}>
              Stored .rzip
            </button>
          )}
        </div>
      </section>
      {d?.links && d.links.length > 0 && (
        <section class="insp-sec">
          <h3>Uses</h3>
          <div class="btns">
            {d.links.slice(0, 200).map((l) => (
              <button class="btn small" onClick={() => props.open(l.id)} key={l.id + l.rel} title={l.rel}>
                {l.id}
              </button>
            ))}
          </div>
        </section>
      )}
      {props.dev && (
        <section class="insp-sec">
          <h3>Dev</h3>
          <dl class="kv">
            <dt>Id</dt>
            <dd>
              <code>{a.id}</code>
            </dd>
            {a.path && (
              <>
                <dt>Table path</dt>
                <dd>
                  <code>rom_findPath(&amp;size, {a.path.length}, {a.path.map((p, i) => (i === 0 ? h(p) : String(p))).join(', ')})</code>
                </dd>
              </>
            )}
            {a.inData ? (
              <>
                <dt>.data</dt>
                <dd>
                  <code>
                    +{h(a.inData.start)}–+{h(a.inData.end)}
                  </code>
                </dd>
              </>
            ) : (
              <>
                <dt>ROM</dt>
                <dd>
                  <code>
                    {h(a.rom.start)}–{h(a.rom.end)}
                  </code>
                </dd>
                <dt>Stored</dt>
                <dd>
                  {stored.toLocaleString()} B{a.compressed ? ', rzip' : ''}
                </dd>
              </>
            )}
            <dt>Format</dt>
            <dd>
              <code>{a.format}</code>
            </dd>
            <dt>Coverage</dt>
            <dd>{d ? `${pct.toFixed(1)}% of ${a.unpackedSize.toLocaleString()} B` : '…'}</dd>
            {a.src && (
              <>
                <dt>Loaded by</dt>
                <dd>
                  {a.src.map((s) => {
                    const l = srcLink(s);
                    return (
                      <div key={s}>
                        <a href={l.url} target="_blank" rel="noreferrer">
                          <code>{l.file.split('/').pop()}</code>
                        </a>
                        {l.func && <code> {l.func}</code>}
                      </div>
                    );
                  })}
                </dd>
              </>
            )}
          </dl>
        </section>
      )}
    </aside>
  );
}
