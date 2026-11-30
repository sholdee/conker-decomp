// Code view: a virtualized disassembly / data listing (hundreds of thousands of rows), symbol search,
// go-to address, cross-references and source links. The worker sends the analysed listing; rows are
// turned into text here, only for the visible window (render.ts).

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import { currentParams } from '../../ui/hashstate.ts';
import { srcLink } from '../../ui/links.ts';
import type { ViewProps } from '../../ui/views.ts';
import { Lister, hex8, type Tok } from './render.ts';
import { R, type CodeListing, type LocalSym } from './types.ts';
import './code.css';

const ROW = 20;
const XREF_KIND = ['call', 'jump', '%hi/%lo', 'data word'];

/** A go-to that crosses assets: set before open(id), consumed when that asset's view mounts. */
let pending: { id: string; addr: number } | null = null;

const segOf = (l: CodeListing, a: number) => l.segs.find((s) => a >= s.vram && a < s.vram + s.size);

export default function CodeView({ asset, decoded, open }: ViewProps<CodeListing>) {
  const l = decoded.value;
  const x = useMemo(() => new Lister(l), [l]);
  const ref = useRef<HTMLDivElement>(null);
  const [scroll, setScroll] = useState(0);
  const [height, setHeight] = useState(600);
  const [hl, setHl] = useState(-1);
  const [sel, setSel] = useState<LocalSym | null>(null);
  const [query, setQuery] = useState('');
  const [addr, setAddr] = useState('');
  const [msg, setMsg] = useState('');
  const [back, setBack] = useState<number[]>([]);

  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setHeight(el.clientHeight));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  const scrollToRow = (row: number, remember = true) => {
    const el = ref.current;
    if (!el) return;
    if (remember) setBack((b) => [...b.slice(-50), Math.floor(el.scrollTop / ROW)]);
    el.scrollTop = Math.max(0, row * ROW - el.clientHeight / 3);
    setScroll(el.scrollTop);
    setHl(row);
  };

  /** Rows of a symbol header at this offset come first: land on the header when there is one. */
  const rowForOffset = (off: number) => {
    let r = x.rowOfOffset(off);
    while (r > 0 && x.offset(r - 1) === off) r--;
    let first = -1;
    for (let k = r; k < x.rowCount && x.offset(k) === off; k++) {
      if (x.kind(k) === R.SYM) return k;
      if (first < 0 && x.kind(k) !== R.BLANK && x.kind(k) !== R.REGION && x.kind(k) !== R.OBJ) first = k;
    }
    return first >= 0 ? first : x.rowOfOffset(off);
  };

  const goto = (a: number, remember = true): boolean => {
    a = (a - x.aliasOf(a >>> 0)) >>> 0; // a KSEG0/TLB view goes to the primary address
    const off = x.offsetOfAddr(a);
    if (off >= 0) {
      scrollToRow(rowForOffset(off), remember);
      const s = symContaining(a);
      if (s) setSel(s);
      setMsg('');
      return true;
    }
    const seg = segOf(l, a);
    if (seg?.id && seg.id !== asset.id) {
      pending = { id: seg.id, addr: a };
      open(seg.id);
      return true;
    }
    setMsg(seg ? `0x${hex8(a)} is in ${seg.label} (no bytes in the ROM)` : `0x${hex8(a)} is not in a known segment`);
    return false;
  };

  const symContaining = (a: number): LocalSym | undefined => {
    let best: LocalSym | undefined;
    for (const s of l.local) if (s.vram <= a && a < s.vram + Math.max(1, s.size)) best = s;
    return best;
  };

  // Reset per asset; consume a cross-asset go-to.
  useEffect(() => {
    setSel(null);
    setHl(-1);
    setBack([]);
    if (ref.current) ref.current.scrollTop = 0;
    setScroll(0);
    if (pending && pending.id === asset.id) {
      const p = pending;
      pending = null;
      requestAnimationFrame(() => goto(p.addr, false));
    } else {
      // A link can name an address: #/a/game/code?at=15001000 (the page table view links each page this way).
      const at = parseInt(currentParams().at ?? '', 16);
      if (Number.isFinite(at)) requestAnimationFrame(() => goto(at >>> 0, false));
    }
  }, [asset.id, l]);

  // Symbol search: local symbols first, then the rest of the address space.
  const hits = useMemo(() => {
    const q = query.trim().toLowerCase();
    if (q.length < 2) return [];
    const out: { name: string; vram: number; local: boolean }[] = [];
    for (const s of l.local) if (s.name.toLowerCase().includes(q) && out.length < 40) out.push({ name: s.name, vram: s.vram, local: true });
    const seen = new Set(out.map((o) => o.name));
    for (let k = 0; k < l.sym.names.length && out.length < 60; k++) {
      const n = l.sym.names[k];
      if (!seen.has(n) && n.toLowerCase().includes(q) && segOf(l, l.sym.addrs[k])?.id) out.push({ name: n, vram: l.sym.addrs[k], local: false });
    }
    return out;
  }, [query, l]);

  const onAddr = (e: Event) => {
    e.preventDefault();
    const t = addr.trim().replace(/^0x/i, '');
    if (t.startsWith('+')) {
      const off = parseInt(t.slice(1), 16);
      if (Number.isFinite(off) && off >= 0 && off < l.bytes.length) scrollToRow(rowForOffset(off));
      else setMsg('offset outside the asset');
      return;
    }
    const exact = l.sym.names.indexOf(addr.trim());
    if (exact >= 0) return void goto(l.sym.addrs[exact]);
    const a = parseInt(t, 16);
    if (!Number.isFinite(a)) return setMsg('type a hex address (8015ABCD), +offset or a symbol name');
    goto(a);
  };

  const total = x.rowCount;
  const first = Math.max(0, Math.floor(scroll / ROW) - 10);
  const last = Math.min(total, Math.ceil((scroll + height) / ROW) + 10);
  const romCol = l.romBase !== undefined;

  const tok = (t: Tok, k: number) =>
    t.ref !== undefined ? (
      <a
        key={k}
        class={`cv-${t.c ?? 'sym'}`}
        href="#"
        onClick={(e) => {
          e.preventDefault();
          goto(t.ref!);
        }}
        title={`0x${hex8(t.ref)}`}
      >
        {t.s}
      </a>
    ) : (
      <span key={k} class={t.c ? `cv-${t.c}` : undefined}>
        {t.s}
      </span>
    );

  const rows = [];
  for (let i = first; i < last; i++) {
    const ln = x.line(i);
    const isSym = ln.kind === R.SYM;
    rows.push(
      <div
        key={i}
        class={`cv-row${i === hl ? ' cv-hl' : ''}${isSym ? ' cv-symrow' : ''}`}
        style={{ top: `${i * ROW}px` }}
        onClick={isSym ? () => setSel(l.local[x.extra(i)]) : undefined}
      >
        {romCol && <span class="cv-rom">{ln.rom ?? ''}</span>}
        <span class="cv-addr">{ln.addr}</span>
        <span class="cv-raw">{ln.raw ?? ''}</span>
        <span class="cv-text" style={{ paddingLeft: `${ln.indent * 0.6}em` }}>
          {ln.kind === R.OBJ && l.objs[x.extra(i)].path.startsWith('src/') ? (
            <a class="cv-cmt" href={srcLink(l.objs[x.extra(i)].path).url} target="_blank" rel="noreferrer" title="Source on GitHub">
              {ln.text.map((t) => t.s).join('')}
            </a>
          ) : (
            ln.text.map(tok)
          )}
          {ln.comment && <span class="cv-cmt"> {ln.comment.map(tok)}</span>}
        </span>
      </div>,
    );
  }

  const xrefs = sel ? x.xrefsTo(sel.vram, sel.kind === 'func' ? 1 : sel.size) : [];
  const obj = sel?.obj !== undefined ? l.objs[sel.obj] : undefined;
  const link = obj && obj.path.startsWith('src/') ? srcLink(`${obj.path}${sel!.kind === 'func' ? ':' + sel!.name : ''}`) : undefined;

  return (
    <div class="cv">
      <div class="cv-tools">
        <div class="cv-search">
          <input class="search" type="search" aria-label="Find symbol" placeholder="Find symbol" value={query} onInput={(e) => setQuery((e.currentTarget as HTMLInputElement).value)} />
          {hits.length > 0 && (
            <div class="cv-hits">
              {hits.map((h) => (
                <button
                  key={h.name + h.vram}
                  onClick={() => {
                    setQuery('');
                    goto(h.vram);
                  }}
                >
                  <code>{h.name}</code> <span class="fine">{hex8(h.vram)}{h.local ? '' : ` · ${segOf(l, h.vram)?.label ?? ''}`}</span>
                </button>
              ))}
            </div>
          )}
        </div>
        <form onSubmit={onAddr} class="cv-goto">
          <input class="search" aria-label="Go to address, +offset or symbol" placeholder="Go to address / +offset" value={addr} onInput={(e) => setAddr((e.currentTarget as HTMLInputElement).value)} />
        </form>
        <select
          class="btn small"
          aria-label="Jump to a region"
          onChange={(e) => {
            const r = l.regions[Number((e.currentTarget as HTMLSelectElement).value)];
            if (r) scrollToRow(x.rowOfOffset(r.start));
          }}
        >
          <option value="">Regions ({l.regions.length})</option>
          {l.regions.map((r, i) => (
            <option value={i} key={i}>
              {r.label}
            </option>
          ))}
        </select>
        <button class="btn small" disabled={!back.length} onClick={() => {
          const b = back[back.length - 1];
          setBack(back.slice(0, -1));
          scrollToRow(b, false);
        }} title="Back to where the last jump started">
          Back
        </button>
        <span class="fine cv-stat">
          {msg || `${total.toLocaleString()} rows · ${l.stats.insns + l.stats.rsp ? `${(l.stats.insns + l.stats.rsp).toLocaleString()} instructions · ` : ''}${l.local.length.toLocaleString()} symbols${l.mapped ? '' : ' (no map: symbol_addrs names, others made up)'}`}
        </span>
      </div>
      <div class="cv-main">
        <div class="cv-list" ref={ref} onScroll={(e) => setScroll((e.currentTarget as HTMLDivElement).scrollTop)}>
          <div style={{ height: `${total * ROW + 8}px`, position: 'relative' }}>{rows}</div>
        </div>
        {sel && (
          <aside class="cv-side">
            <div class="cv-side-head">
              <code class="cv-sym">{sel.name}</code>
              <button class="btn small" onClick={() => setSel(null)} title="Close">
                ×
              </button>
            </div>
            <dl class="kv">
              <dt>Kind</dt>
              <dd>{sel.kind === 'func' ? 'function' : 'data'}{sel.synthetic ? ' (name made up)' : ''}</dd>
              <dt>Address</dt>
              <dd>
                <code>0x{hex8(sel.vram)}</code>
              </dd>
              <dt>Size</dt>
              <dd>0x{sel.size.toString(16).toUpperCase()} bytes</dd>
              {obj && (
                <>
                  <dt>Object</dt>
                  <dd>
                    {link ? (
                      <a href={link.url} target="_blank" rel="noreferrer">
                        <code>{obj.path.split('/').pop()}</code>
                      </a>
                    ) : (
                      <code>{obj.path}</code>
                    )}{' '}
                    <span class="fine">{obj.section}</span>
                  </dd>
                </>
              )}
            </dl>
            {sel.links && (
              <>
                <h4>Assets ({sel.links.length})</h4>
                <div class="btns">
                  {sel.links.slice(0, 40).map((k) => (
                    <button class="btn small" key={k.id + k.rel} title={k.rel} onClick={() => open(k.id)}>
                      {k.id}
                    </button>
                  ))}
                  {sel.links.length > 40 && <span class="fine">and {sel.links.length - 40} more</span>}
                </div>
              </>
            )}
            <h4>References ({xrefs.length})</h4>
            <div class="cv-xrefs">
              {xrefs.length === 0 && <span class="fine">none found</span>}
              {xrefs.slice(0, 500).map((r, k) => (
                <a
                  key={k}
                  href="#"
                  onClick={(e) => {
                    e.preventDefault();
                    goto(r.from);
                  }}
                >
                  <code>{x.nameOf(r.from) ?? hex8(r.from)}</code> <span class="fine">{XREF_KIND[r.kind]}{r.to !== sel.vram ? ` +0x${(r.to - sel.vram).toString(16).toUpperCase()}` : ''}</span>
                </a>
              ))}
            </div>
          </aside>
        )}
      </div>
    </div>
  );
}
