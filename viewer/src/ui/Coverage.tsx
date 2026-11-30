// The coverage meter and page: how much of the ROM is identified, by status and by format.

import type { CoverageReport, ByteStatus } from '../core/asset.ts';

const ORDER: { s: ByteStatus; label: string; color: string }[] = [
  { s: 'decoded', label: 'Decoded', color: 'var(--cov-decoded)' },
  { s: 'code', label: 'Code', color: 'var(--cov-code)' },
  { s: 'meta', label: 'Tables & headers', color: 'var(--cov-meta)' },
  { s: 'padding', label: 'Padding', color: 'var(--cov-padding)' },
  { s: 'dead', label: 'Dead data (proven unused, not decoded)', color: 'var(--cov-dead)' },
  { s: 'undecoded', label: 'Not decoded yet', color: 'var(--cov-undecoded)' },
  { s: 'unknown', label: 'Unknown', color: 'var(--cov-unknown)' },
];

export function CoverageBar(props: { report: CoverageReport; height?: number }) {
  const r = props.report;
  return (
    <div class="covbar" style={{ height: props.height ? `${props.height}px` : undefined }} aria-label="ROM coverage">
      {ORDER.map((o) => (
        <span key={o.s} style={{ width: `${(100 * r.bytes[o.s]) / r.romSize}%`, background: o.color }} title={`${o.label}: ${r.bytes[o.s].toLocaleString()} bytes`} />
      ))}
    </div>
  );
}

const pct = (n: number, d: number) => (d ? ((100 * n) / d).toFixed(2) : '0.00') + '%';

export function CoveragePage(props: { report: CoverageReport | null; progress: number | null; onRun: () => void; open: (id: string) => void }) {
  const r = props.report;
  return (
    <div class="viewer-body">
      <div class="cov-page">
        <h2 style={{ marginTop: '0' }}>ROM coverage</h2>
        <p class="fine">
          Every byte of the ROM is decoded asset data, code, table structure, padding, dead data (proven never used, its
          format not proven: identified, not decoded), a known asset that isn&rsquo;t decoded yet, or unknown. The goal is
          100% identified.
        </p>
        {props.progress !== null && <p>Decoding every asset… {Math.round(props.progress * 100)}%</p>}
        {!r && props.progress === null && (
          <button class="btn primary" onClick={props.onRun}>
            Measure coverage
          </button>
        )}
        {r && (
          <>
            <CoverageBar report={r} height={16} />
            <div class="legend" style={{ margin: '10px 0 18px' }}>
              {ORDER.map((o) => (
                <span key={o.s}>
                  <i style={{ background: o.color }} />
                  {o.label} {pct(r.bytes[o.s], r.romSize)}
                </span>
              ))}
            </div>
            <table>
              <thead>
                <tr>
                  <th>Format</th>
                  <th class="num">Assets</th>
                  <th class="num">Stored</th>
                  <th class="num">Unpacked</th>
                  <th class="num">Decoded</th>
                  <th class="num">Dead data</th>
                  <th class="num">Errors</th>
                </tr>
              </thead>
              <tbody>
                {Object.entries(r.formats)
                  .sort((a, b) => b[1].stored - a[1].stored)
                  .map(([id, f]) => (
                    <tr key={id}>
                      <td>
                        <code>{id}</code>
                      </td>
                      <td class="num">{f.assets.toLocaleString()}</td>
                      <td class="num">{f.stored.toLocaleString()}</td>
                      <td class="num">{f.unpacked.toLocaleString()}</td>
                      <td class="num">{pct(f.coveredUnpacked, f.unpacked)}</td>
                      <td class="num">{f.deadUnpacked ? pct(f.deadUnpacked, f.unpacked) : ''}</td>
                      <td class="num">{f.errors || ''}</td>
                    </tr>
                  ))}
              </tbody>
            </table>
            {r.errors.length > 0 && (
              <>
                <h3>Decode errors</h3>
                <ul>
                  {r.errors.slice(0, 100).map((e) => (
                    <li key={e.id}>
                      <a href="#" onClick={(ev) => (ev.preventDefault(), props.open(e.id))}>
                        <code>{e.id}</code>
                      </a>
                      : {e.message}
                    </li>
                  ))}
                </ul>
              </>
            )}
            {r.unknown.length > 0 && (
              <>
                <h3>Unknown ROM ranges ({r.unknown.length})</h3>
                <p class="mono">
                  {r.unknown.slice(0, 200).map((u) => `${u.start.toString(16).toUpperCase()}–${u.end.toString(16).toUpperCase()}`).join('  ')}
                </p>
              </>
            )}
          </>
        )}
      </div>
    </div>
  );
}
