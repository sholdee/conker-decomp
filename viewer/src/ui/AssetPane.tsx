// The center pane: the format's own view when it has one, otherwise (or on request) the hex view.

import type { ComponentType } from 'preact';
import { useEffect, useState } from 'preact/hooks';
import type { Decoded } from '../core/asset.ts';
import type { AssetInfo } from '../worker/protocol.ts';
import type { Client } from './client.ts';
import { HexView } from './HexView.tsx';
import { VIEWS, type ViewProps } from './views.ts';

export function AssetPane(props: {
  client: Client;
  asset: AssetInfo;
  decoded: Decoded | null;
  error: string | null;
  open: (id: string) => void;
  dev: boolean;
}) {
  const { asset } = props;
  const hasView = asset.format in VIEWS;
  const [tab, setTab] = useState<'view' | 'hex'>(hasView ? 'view' : 'hex');
  const [which, setWhich] = useState<'stored' | 'unpacked'>('unpacked');
  const [View, setView] = useState<ComponentType<ViewProps> | null>(null);

  useEffect(() => setTab(asset.format in VIEWS ? 'view' : 'hex'), [asset.id]);
  useEffect(() => {
    setView(null);
    const load = VIEWS[asset.format];
    if (load) load().then((m) => setView(() => m.default));
  }, [asset.format]);

  // An asset inside the game's .data has no ROM bytes of its own: show its .data slice and offset.
  const inData = asset.inData;
  const stored = inData ? inData.end - inData.start : asset.rom.end - asset.rom.start;
  const size = which === 'stored' ? stored : asset.unpackedSize;
  const where = inData ? ` at .data +0x${inData.start.toString(16).toUpperCase()}` : ` at ROM 0x${asset.rom.start.toString(16).toUpperCase()}`;
  return (
    <>
      <div class="viewer-head">
        <h2 title={asset.label}>{asset.label}</h2>
        {asset.name && <code class="badge">{asset.name}</code>}
        <span class="spacer" />
        {hasView && (
          <div class="seg">
            <button aria-pressed={tab === 'view'} onClick={() => setTab('view')}>
              View
            </button>
            <button aria-pressed={tab === 'hex'} onClick={() => setTab('hex')}>
              Hex
            </button>
          </div>
        )}
      </div>
      {props.error && <div class="empty error">{props.error}</div>}
      {!props.error && tab === 'view' && hasView && (
        props.decoded && View ? (
          <div class="viewer-body">
            <View asset={asset} decoded={props.decoded} client={props.client} open={props.open} />
          </div>
        ) : (
          <div class="empty">Decoding…</div>
        )
      )}
      {!props.error && tab === 'hex' && (
        <>
          <div class="hex-tools">
            {asset.compressed && (
              <div class="seg">
                <button aria-pressed={which === 'unpacked'} onClick={() => setWhich('unpacked')}>
                  Unpacked
                </button>
                <button aria-pressed={which === 'stored'} onClick={() => setWhich('stored')}>
                  Stored (rzip)
                </button>
              </div>
            )}
            <span class="fine">
              {size.toLocaleString()} bytes{which === 'stored' || !asset.compressed ? where : ''}
            </span>
          </div>
          <HexView
            client={props.client}
            id={asset.id}
            which={asset.compressed ? which : 'stored'}
            size={asset.compressed ? size : stored}
            base={inData ? inData.start : which === 'stored' || !asset.compressed ? asset.rom.start : 0}
            covered={which === 'unpacked' || !asset.compressed ? props.decoded?.covered : undefined}
            padding={which === 'unpacked' || !asset.compressed ? props.decoded?.padding : undefined}
          />
        </>
      )}
    </>
  );
}
