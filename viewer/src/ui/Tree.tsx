// A virtualized tree (thousands of rows): only the visible window is rendered.
// Keyboard: Up/Down move, Right/Left expand/collapse, Enter opens.

import { useEffect, useId, useMemo, useRef, useState } from 'preact/hooks';
import type { TreeNode } from '../core/asset.ts';

const ROW = 24;

interface Row {
  node: TreeNode;
  depth: number;
}

export function Tree(props: {
  root: TreeNode;
  selected?: string;
  onOpen: (node: TreeNode) => void;
  /** Ids to expand initially. */
  initiallyOpen?: string[];
  /** An optional small button at the end of a row (e.g. "Export" on a Library category). */
  rowAction?: (node: TreeNode) => { label: string; title?: string; run: () => void } | undefined;
}) {
  const [open, setOpen] = useState<Set<string>>(() => new Set(props.initiallyOpen ?? []));
  const [scroll, setScroll] = useState(0);
  const [height, setHeight] = useState(600);
  const [focus, setFocus] = useState(0);
  const ref = useRef<HTMLDivElement>(null);
  // Screen readers follow the keyboard focus row through aria-activedescendant (the focus stays on the tree).
  const rowId = useId();

  const rows = useMemo(() => {
    const out: Row[] = [];
    const walk = (n: TreeNode, depth: number) => {
      out.push({ node: n, depth });
      if (n.children && open.has(n.id)) for (const c of n.children) walk(c, depth + 1);
    };
    for (const c of props.root.children ?? []) walk(c, 0);
    return out;
  }, [props.root, open]);

  // Reveal the selected asset: expand its ancestors.
  useEffect(() => {
    if (!props.selected) return;
    const chain: string[] = [];
    const find = (n: TreeNode): boolean => {
      if (n.id === props.selected || n.asset === props.selected) return true;
      for (const c of n.children ?? []) if (find(c)) return chain.push(n.id), true;
      return false;
    };
    if (find(props.root) && chain.some((id) => !open.has(id) && id !== props.root.id)) {
      setOpen((o) => new Set([...o, ...chain]));
    }
  }, [props.selected, props.root]);

  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setHeight(el.clientHeight));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  useEffect(() => {
    const i = rows.findIndex((r) => r.node.asset === props.selected || r.node.id === props.selected);
    if (i < 0 || !ref.current) return;
    setFocus(i);
    const top = i * ROW;
    const el = ref.current;
    if (top < el.scrollTop || top + ROW > el.scrollTop + el.clientHeight) el.scrollTop = Math.max(0, top - el.clientHeight / 3);
  }, [props.selected, rows.length]);

  const toggle = (n: TreeNode) =>
    setOpen((o) => {
      const s = new Set(o);
      if (s.has(n.id)) s.delete(n.id);
      else s.add(n.id);
      return s;
    });

  const activate = (r: Row) => {
    if (r.node.children) toggle(r.node);
    if (r.node.asset) props.onOpen(r.node);
  };

  const onKey = (e: KeyboardEvent) => {
    const r = rows[focus];
    if (!r) return;
    if (e.key === 'ArrowDown') setFocus(Math.min(rows.length - 1, focus + 1));
    else if (e.key === 'ArrowUp') setFocus(Math.max(0, focus - 1));
    else if (e.key === 'ArrowRight' && r.node.children && !open.has(r.node.id)) toggle(r.node);
    else if (e.key === 'ArrowLeft' && r.node.children && open.has(r.node.id)) toggle(r.node);
    else if (e.key === 'Enter') activate(r);
    else return;
    e.preventDefault();
  };

  useEffect(() => {
    const el = ref.current;
    if (!el) return;
    const top = focus * ROW;
    if (top < el.scrollTop) el.scrollTop = top;
    else if (top + ROW > el.scrollTop + el.clientHeight) el.scrollTop = top + ROW - el.clientHeight;
  }, [focus]);

  const first = Math.max(0, Math.floor(scroll / ROW) - 10);
  const last = Math.min(rows.length, Math.ceil((scroll + height) / ROW) + 10);
  const visible = rows.slice(first, last);

  return (
    <div
      class="tree"
      ref={ref}
      tabIndex={0}
      role="tree"
      aria-label="Assets"
      aria-activedescendant={rows[focus] && focus >= first && focus < last ? `${rowId}-${focus}` : undefined}
      onScroll={(e) => setScroll((e.currentTarget as HTMLDivElement).scrollTop)}
      onKeyDown={onKey}
    >
      <div style={{ height: `${rows.length * ROW}px` }} />
      {visible.map((r, k) => {
        const i = first + k;
        const n = r.node;
        const sel = n.asset !== undefined && n.asset === props.selected;
        return (
          <div
            key={n.id}
            id={`${rowId}-${i}`}
            role="treeitem"
            aria-level={r.depth + 1}
            aria-expanded={n.children ? open.has(n.id) : undefined}
            aria-selected={sel}
            class={`row${sel ? ' sel' : ''}`}
            style={{ top: `${i * ROW}px`, paddingLeft: `${6 + r.depth * 14}px`, outline: i === focus ? '1px dotted var(--muted)' : undefined }}
            onClick={() => {
              setFocus(i);
              activate(r);
            }}
            title={n.label}
          >
            <span class="tw">{n.children ? (open.has(n.id) ? '▾' : '▸') : ''}</span>
            <span class="lbl">{n.label}</span>
            {n.badge && <span class="meta">{n.badge}</span>}
            {!n.badge && n.bytes !== undefined && <span class="meta">{fmtBytes(n.bytes)}</span>}
            {(() => {
              const act = props.rowAction?.(n);
              return (
                act && (
                  <button
                    class="btn small"
                    style={{ padding: '0 6px', fontSize: '11.5px', lineHeight: '18px' }}
                    title={act.title}
                    onClick={(e) => {
                      e.stopPropagation();
                      act.run();
                    }}
                  >
                    {act.label}
                  </button>
                )
              );
            })()}
          </div>
        );
      })}
    </div>
  );
}

export function fmtBytes(n: number): string {
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`;
  return `${(n / 1024 / 1024).toFixed(2)} MB`;
}
