import { useCallback, useEffect, useMemo, useRef, useState } from 'preact/hooks';
import type { CoverageReport, Decoded, TreeNode } from '../core/asset.ts';
import type { AssetInfo, RomSummary } from '../worker/protocol.ts';
import { createClient, type Client } from './client.ts';
import { forgetCachedRom, sweepScratch } from './romcache.ts';
import { applyTheme, getTheme, type ThemeChoice } from './theme.ts';
import { Tree } from './Tree.tsx';
import { DropScreen } from './DropScreen.tsx';
import { AssetPane } from './AssetPane.tsx';
import { Inspector } from './Inspector.tsx';
import { CoveragePage, CoverageBar } from './Coverage.tsx';
import { ExportAllDialog, type ExportJob } from './ExportAll.tsx';
import { CATEGORY_LABELS, type Category } from '../core/asset.ts';
import { assetRoute, parseHash } from './hashstate.ts';
import { HelpOverlay } from './HelpOverlay.tsx';
import { installKeymap, keyProps, useKeyScope } from './keys.ts';
import { installSafariPinch } from './safaripinch.ts';
import { REPO } from './links.ts';

type SideMode = 'library' | 'rom';
const DEV_KEY = 'conker-explorer.dev';

/** Route from the URL hash: #/a/<asset id>[?view state] or #/coverage. The view state belongs to the views (ui/hashstate.ts). */
function readHash(): { asset?: string; page?: 'coverage' } {
  const h = parseHash(location.hash).route;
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
  const [help, setHelp] = useState(false);
  const search = useRef<HTMLInputElement>(null);

  useEffect(installKeymap, []);
  // Safari sends a trackpad pinch as gesture events: turn them into the ctrl+wheel the viewports read.
  useEffect(() => installSafariPinch(), []);

  useEffect(() => applyTheme(theme), [theme]);
  useEffect(() => localStorage.setItem(DEV_KEY, dev ? '1' : '0'), [dev]);
  useEffect(() => {
    const f = () => setRoute(readHash());
    addEventListener('hashchange', f);
    return () => removeEventListener('hashchange', f);
  }, []);

  /** Opens the dropped file, or (no file) the ROM saved in OPFS. The worker reads, checks and saves the bytes. */
  const openRom = useCallback(
    async (file: Blob | null) => {
      const fromCache = !file;
      setBusy(fromCache ? 'Looking for a saved ROM…' : 'Reading ROM…');
      setError(null);
      try {
        // The page never holds the ROM: the worker reads the File (or the OPFS copy), byteswaps it in place and
        // saves it in OPFS itself (romcache.ts).
        const s = file ? await client.open(file, true) : await client.openCached();
        if (!s) return;
        const [lib, rom] = await Promise.all([client.tree('library'), client.tree('rom')]);
        setTrees({ library: lib, rom });
        setSummary(s);
        // A handle for the devtools console and the e2e tour (scripts/e2e.ts): conker.client.stats() and so on.
        (globalThis as { conker?: unknown }).conker = { client, summary: s };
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
    openRom(null);
    // Export All's scratch zips that a closed tab left in OPFS (ExportAll.tsx). An hour old: a download from
    // another open tab is long done by then.
    void sweepScratch(60 * 60_000);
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

  const openAsset = (id: string) => (location.hash = '#' + assetRoute(id));

  // The app's own keys (the bottom scope; views push theirs on top).
  const focusTree = () => document.querySelector<HTMLElement>('.sidebar .tree')?.focus();
  // Clearing the search swaps the results tree for the main one (a new element): focus it after that render.
  const treeFocus = useRef(false);
  useEffect(() => {
    if (treeFocus.current && !results) {
      treeFocus.current = false;
      focusTree();
    }
  });
  const tree = results ?? (summary ? trees[mode] : undefined);
  const order = useMemo(() => {
    const ids: string[] = [];
    const walk = (n: TreeNode) => {
      if (n.asset) ids.push(n.asset);
      for (const c of n.children ?? []) walk(c);
    };
    if (tree) walk(tree);
    return ids;
  }, [tree]);
  const step = (d: number) => {
    if (!order.length) return;
    const i = route.asset ? order.indexOf(route.asset) : -1;
    const j = i < 0 ? (d > 0 ? 0 : order.length - 1) : Math.max(0, Math.min(order.length - 1, i + d));
    if (order[j] !== route.asset) openAsset(order[j]);
  };
  useKeyScope({
    search: () => {
      search.current?.focus();
      search.current?.select();
    },
    escape: () => {
      if (query) {
        setQuery('');
        treeFocus.current = true;
      }
      focusTree();
    },
    help: () => setHelp((h) => !h),
    prev: () => step(-1),
    next: () => step(1),
  });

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
    return <DropScreen busy={busy} error={error} onFile={(f) => openRom(f)} theme={theme} setTheme={setTheme} />;
  }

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
        <button class="meter" onClick={runCoverage} title="Decode every asset and measure ROM coverage">
          {coverage ? (
            <>
              <CoverageBar report={coverage} />
              <span>{identifiedPct(coverage)} identified</span>
            </>
          ) : covProgress !== null ? (
            <span role="status">Scanning… {Math.round(covProgress * 100)}%</span>
          ) : (
            <span class="btn small">Measure coverage</span>
          )}
        </button>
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
        <button class="btn small" {...keyProps('help', 'Keyboard shortcuts')} onClick={() => setHelp(true)}>
          ?
        </button>
        <a class="btn small icon" href={REPO} target="_blank" rel="noreferrer" title="Source on GitHub" aria-label="Source on GitHub">
          <GitHubMark />
        </a>
      </header>
      <div class={`main${info && route.page !== 'coverage' ? '' : ' no-insp'}`}>
        <aside class="sidebar">
          <div class="side-head">
            <div class="seg" role="group" aria-label="Sidebar view">
              <button aria-pressed={mode === 'library'} onClick={() => setMode('library')}>
                Library
              </button>
              <button aria-pressed={mode === 'rom'} onClick={() => setMode('rom')}>
                ROM
              </button>
            </div>
            <input
              ref={search}
              class="search"
              type="search"
              aria-label="Search assets"
              title="Search assets (/)"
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
      {help && <HelpOverlay onClose={() => setHelp(false)} />}
      {exportJob && <ExportAllDialog client={client} job={exportJob} romTag={summary.version} onClose={() => setExportJob(null)} />}
    </div>
  );
}

export function identifiedPct(r: CoverageReport): string {
  const b = r.bytes;
  return ((100 * (b.decoded + b.padding + (b.dead ?? 0) + b.code + b.meta)) / r.romSize).toFixed(2) + '%';
}

/** The GitHub mark: mark-github-16 of Primer Octicons, Copyright (c) GitHub Inc., MIT licence
 *  (https://github.com/primer/octicons/blob/main/LICENSE). */
function GitHubMark() {
  return (
    <svg viewBox="0 0 16 16" aria-hidden="true">
      <path d="M6.766 11.328c-2.063-.25-3.516-1.734-3.516-3.656 0-.781.281-1.625.75-2.188-.203-.515-.172-1.609.063-2.062.625-.078 1.468.25 1.968.703.594-.187 1.219-.281 1.985-.281.765 0 1.39.094 1.953.265.484-.437 1.344-.765 1.969-.687.218.422.25 1.515.046 2.047.5.593.766 1.39.766 2.203 0 1.922-1.453 3.375-3.547 3.64.531.344.89 1.094.89 1.954v1.625c0 .468.391.734.86.547C13.781 14.359 16 11.53 16 8.03 16 3.61 12.406 0 7.984 0 3.563 0 0 3.61 0 8.031a7.88 7.88 0 0 0 5.172 7.422c.422.156.828-.125.828-.547v-1.25c-.219.094-.5.156-.75.156-1.031 0-1.64-.562-2.078-1.609-.172-.422-.36-.672-.719-.719-.187-.015-.25-.093-.25-.187 0-.188.313-.328.625-.328.453 0 .844.281 1.25.86.313.452.64.655 1.031.655s.641-.14 1-.5c.266-.265.47-.5.657-.656" />
    </svg>
  );
}
