import { useCallback, useEffect, useMemo, useState } from 'preact/hooks';
import type { CoverageReport, Decoded, TreeNode } from '../core/asset.ts';
import type { AssetInfo, RomSummary } from '../worker/protocol.ts';
import { createClient, type Client } from './client.ts';
import { forgetCachedRom, loadCachedRom, saveCachedRom } from './romcache.ts';
import { applyTheme, getTheme, type ThemeChoice } from './theme.ts';
import { Tree } from './Tree.tsx';
import { DropScreen } from './DropScreen.tsx';
import { AssetPane } from './AssetPane.tsx';
import { Inspector } from './Inspector.tsx';
import { CoveragePage, CoverageBar } from './Coverage.tsx';
import { ExportAllDialog, type ExportJob } from './ExportAll.tsx';
import { CATEGORY_LABELS, type Category } from '../core/asset.ts';

type SideMode = 'library' | 'rom';
const DEV_KEY = 'conker-explorer.dev';

/** Route from the URL hash: #/a/<asset id> or #/coverage. */
function readHash(): { asset?: string; page?: 'coverage' } {
  const h = decodeURIComponent(location.hash.slice(1));
  if (h.startsWith('/a/')) return { asset: h.slice(3) };
  if (h === '/coverage') return { page: 'coverage' };
  return {};
}

export function App() {
  const client = useMemo<Client>(() => createClient(), []);
  const [summary, setSummary] = useState<RomSummary | null>(null);
  const [busy, setBusy] = useState<string | null>('Looking for a saved ROM…');
  const [error, setError] = useState<string | null>(null);
  const [theme, setTheme] = useState<ThemeChoice>(getTheme());
  const [dev, setDev] = useState(localStorage.getItem(DEV_KEY) === '1');
  const [mode, setMode] = useState<SideMode>('library');
  const [trees, setTrees] = useState<Partial<Record<SideMode, TreeNode>>>({});
  const [route, setRoute] = useState(readHash());
  const [info, setInfo] = useState<AssetInfo | null>(null);
  const [decoded, setDecoded] = useState<Decoded | null>(null);
  const [decodeError, setDecodeError] = useState<string | null>(null);
  const [query, setQuery] = useState('');
  const [results, setResults] = useState<TreeNode | null>(null);
  const [coverage, setCoverage] = useState<CoverageReport | null>(null);
  const [covProgress, setCovProgress] = useState<number | null>(null);
  const [exportJob, setExportJob] = useState<ExportJob | null>(null);

  useEffect(() => applyTheme(theme), [theme]);
  useEffect(() => localStorage.setItem(DEV_KEY, dev ? '1' : '0'), [dev]);
  useEffect(() => {
    const f = () => setRoute(readHash());
    addEventListener('hashchange', f);
    return () => removeEventListener('hashchange', f);
  }, []);

  const openRom = useCallback(
    async (bytes: Uint8Array, fromCache: boolean) => {
      setBusy('Reading ROM…');
      setError(null);
      try {
        const s = await client.open(bytes);
        const normalized = s.normalized;
        delete s.normalized;
        if (!fromCache && normalized) await saveCachedRom(normalized);
        const [lib, rom] = await Promise.all([client.tree('library'), client.tree('rom')]);
        setTrees({ library: lib, rom });
        setSummary(s);
        setCoverage(null);
      } catch (e) {
        if (fromCache) await forgetCachedRom();
        setError((e as Error).message);
      } finally {
        setBusy(null);
      }
    },
    [client],
  );

  useEffect(() => {
    loadCachedRom().then((b) => (b ? openRom(b, true) : setBusy(null)));
  }, []);

  // Load the routed asset.
  useEffect(() => {
    if (!summary || !route.asset) {
      setInfo(null);
      setDecoded(null);
      return;
    }
    let live = true;
    setDecoded(null);
    setDecodeError(null);
    client
      .asset(route.asset)
      .then((a) => {
        if (!live) return;
        setInfo(a);
        return client.decode(a.id).then((d) => live && setDecoded(d));
      })
      .catch((e) => live && setDecodeError((e as Error).message));
    return () => {
      live = false;
    };
  }, [summary, route.asset]);

  useEffect(() => {
    if (!summary) return;
    const q = query.trim();
    if (!q) return setResults(null);
    const t = setTimeout(async () => {
      const hits = await client.search(q, 500);
      setResults({
        id: 'search',
        label: 'Results',
        children: hits.map((a) => ({ id: 's/' + a.id, label: a.label, asset: a.id, badge: a.format === 'raw' ? undefined : a.format })),
      });
    }, 150);
    return () => clearTimeout(t);
  }, [query, summary]);

  const openAsset = (id: string) => (location.hash = '#/a/' + encodeURIComponent(id).replace(/%2F/g, '/'));

  const runCoverage = async () => {
    location.hash = '#/coverage';
    if (covProgress !== null) return;
    setCovProgress(0);
    try {
      setCoverage(await client.coverageWithProgress((d, t) => setCovProgress(d / t)));
    } finally {
      setCovProgress(null);
    }
  };

  const forget = async () => {
    await forgetCachedRom();
    location.hash = '';
    location.reload();
  };

  if (!summary) {
    return <DropScreen busy={busy} error={error} onFile={(b) => openRom(b, false)} theme={theme} setTheme={setTheme} />;
  }

  const tree = results ?? trees[mode];

  return (
    <div class="shell">
      <header class="topbar">
        <a class="brand" href="#" style={{ color: 'inherit', textDecoration: 'none' }}>
          <span class="acorn" aria-hidden="true">{'◆'}</span> Conker Explorer
        </a>
        <span class={`badge${summary.verified ? '' : ' warn'}`} title={`SHA-1 ${summary.sha1}`}>
          {summary.versionName}
          {summary.verified ? '' : ' · work in progress'}
        </span>
        {summary.issues.length > 0 && (
          <span class="badge warn" title={summary.issues.join('\n')}>
            {summary.issues.length} issue{summary.issues.length > 1 ? 's' : ''}
          </span>
        )}
        <span class="spacer" />
        <div class="meter" onClick={runCoverage} title="Decode every asset and measure ROM coverage">
          {coverage ? (
            <>
              <CoverageBar report={coverage} />
              <span>{identifiedPct(coverage)} identified</span>
            </>
          ) : covProgress !== null ? (
            <span>Scanning… {Math.round(covProgress * 100)}%</span>
          ) : (
            <span class="btn small">Measure coverage</span>
          )}
        </div>
        <button class="btn small" onClick={() => setExportJob({ category: null })} title="Export every asset into one zip">
          Export all
        </button>
        <button class="btn small" aria-pressed={dev} onClick={() => setDev(!dev)} title="Show offsets, hex and source links">
          Dev panel
        </button>
        <div class="seg" role="group" aria-label="Theme">
          {(['system', 'light', 'dark'] as ThemeChoice[]).map((t) => (
            <button aria-pressed={theme === t} onClick={() => setTheme(t)} key={t}>
              {t[0].toUpperCase() + t.slice(1)}
            </button>
          ))}
        </div>
        <button class="btn small" onClick={forget} title="Delete the ROM saved in this browser">
          Forget ROM
        </button>
      </header>
      <div class={`main${info && route.page !== 'coverage' ? '' : ' no-insp'}`}>
        <aside class="sidebar">
          <div class="side-head">
            <div class="seg" role="tablist">
              <button aria-pressed={mode === 'library'} onClick={() => setMode('library')}>
                Library
              </button>
              <button aria-pressed={mode === 'rom'} onClick={() => setMode('rom')}>
                ROM
              </button>
            </div>
            <input
              class="search"
              type="search"
              placeholder="Search assets (name, id, format)"
              value={query}
              onInput={(e) => setQuery((e.currentTarget as HTMLInputElement).value)}
            />
          </div>
          {tree && (
            <Tree
              key={results ? 'search' : mode}
              root={tree}
              selected={route.asset}
              onOpen={(n) => n.asset && openAsset(n.asset)}
              initiallyOpen={mode === 'rom' && !results ? ['tbl/'] : []}
              rowAction={(n) =>
                n.id.startsWith('cat/') ? { label: 'Export', title: `Export every ${n.label} asset into one zip`, run: () => setExportJob({ category: n.id.slice(4) as Category }) } : undefined
              }
            />
          )}
        </aside>
        <main class="center">
          {route.page === 'coverage' ? (
            <CoveragePage report={coverage} progress={covProgress} onRun={runCoverage} open={openAsset} />
          ) : info ? (
            <AssetPane client={client} asset={info} decoded={decoded} error={decodeError} open={openAsset} dev={dev} />
          ) : (
            <div class="empty">
              <div>
                <p>
                  <strong>{summary.assets.toLocaleString()}</strong> assets indexed from {summary.title || 'the ROM'}.
                </p>
                <p>Pick one from the Library or the ROM tree, or search.</p>
                <div class="btns" style={{ justifyContent: 'center', maxWidth: '640px', marginTop: '16px' }}>
                  <button class="btn small primary" onClick={() => setExportJob({ category: null })}>
                    Export all
                  </button>
                  {(trees.library?.children ?? []).map((c) => (
                    <button class="btn small" key={c.id} onClick={() => setExportJob({ category: c.id.slice(4) as Category })}>
                      Export {CATEGORY_LABELS[c.id.slice(4) as Category] ?? c.label}
                    </button>
                  ))}
                </div>
              </div>
            </div>
          )}
        </main>
        {info && route.page !== 'coverage' && (
          <Inspector client={client} asset={info} decoded={decoded} dev={dev} open={openAsset} />
        )}
      </div>
      {exportJob && <ExportAllDialog client={client} job={exportJob} romTag={summary.version} onClose={() => setExportJob(null)} />}
    </div>
  );
}

export function identifiedPct(r: CoverageReport): string {
  const b = r.bytes;
  return ((100 * (b.decoded + b.padding + b.code + b.meta)) / r.romSize).toFixed(2) + '%';
}
