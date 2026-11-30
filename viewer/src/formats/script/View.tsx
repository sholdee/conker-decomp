// Task script view: header, manifest entry, dependencies and a virtualized disassembly listing with
// clickable jump/call targets and links to the assets the commands refer to.

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { prettyEnum } from '../../core/banks.ts';
import { Card, hx } from '../datakit/Table.tsx';
import '../datakit/datakit.css';
import type { TaskScriptValue, TaskRef } from './index.ts';
import { opcodeText, type InsnRow } from './disasm.ts';
import { OP } from './vm.ts';

const ROW = 20;

type Line =
  | { t: 'label'; text: string; off: number; fn: boolean }
  | { t: 'insn'; i: InsnRow }
  | { t: 'data'; off: number; text: string };

function TaskChips(props: { refs: TaskRef[]; open: (id: string) => void; empty: string }) {
  if (!props.refs.length) return <span class="dk-muted">{props.empty}</span>;
  return (
    <span class="dk-chips">
      {props.refs.map((r) =>
        r.asset ? (
          <button class="dk-chip dk-link" key={r.index} onClick={() => props.open(r.asset!)} title={r.levelName}>
            {r.index}
            {r.name ? ` · ${r.name}` : ''}
          </button>
        ) : (
          <span class="dk-chip" key={r.index}>
            {r.index}
            {r.name ? ` · ${r.name}` : ''}
          </span>
        ),
      )}
    </span>
  );
}

export default function TaskScriptView({ decoded, open }: ViewProps<TaskScriptValue>) {
  const v = decoded.value;
  const scroller = useRef<HTMLDivElement>(null);
  const [scroll, setScroll] = useState(0);
  const [height, setHeight] = useState(640);
  const [hit, setHit] = useState<number | null>(null);

  const lines = useMemo(() => {
    const out: Line[] = [];
    for (const i of v.insns) {
      if (i.label) out.push({ t: 'label', text: i.label, off: i.off, fn: i.op === OP.ENTER });
      out.push({ t: 'insn', i });
    }
    if (v.data.length) {
      out.push({ t: 'label', text: 'data', off: v.codeEnd, fn: true });
      for (const x of v.data) {
        const body = x.kind === 'string' ? `.asciz ${JSON.stringify(x.text)}` : `${x.kind === 'words' ? '.word' : '.byte'} ${x.words!.map((w) => hx(w)).join(', ')}`;
        out.push({ t: 'data', off: x.off, text: `data[${hx(x.dataOff)}]  ${body}` });
      }
    }
    return out;
  }, [v]);
  const rowOf = useMemo(() => {
    const m = new Map<number, number>();
    lines.forEach((l, k) => {
      const off = l.t === 'insn' ? l.i.off : l.off;
      if (!m.has(off)) m.set(off, k);
    });
    return m;
  }, [lines]);

  useEffect(() => {
    const el = scroller.current;
    if (!el) return;
    const ro = new ResizeObserver(() => setHeight(el.clientHeight));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);
  useEffect(() => {
    scroller.current?.scrollTo({ top: 0 });
    setHit(null);
  }, [v]);

  const goto = (off: number) => {
    const k = rowOf.get(off);
    if (k === undefined || !scroller.current) return;
    scroller.current.scrollTo({ top: Math.max(0, k * ROW - 60) });
    setHit(off);
  };

  const first = Math.max(0, Math.floor(scroll / ROW) - 10);
  const last = Math.min(lines.length, Math.ceil((scroll + height) / ROW) + 10);
  const info = v.info;
  const fns = v.labels.filter(([, n]) => !n.startsWith('L_'));

  const stats = Object.entries(v.stats).filter(([k]) => k.includes(':')).sort((a, b) => b[1] - a[1]);

  return (
    <div class="dk">
      <div class="dk-sum">
        <span>
          Task <b>{v.task}</b>
        </span>
        {info?.name && (
          <span>
            name <b>{info.name}</b>
          </span>
        )}
        {v.levelName && (
          <span>
            level <b>{prettyEnum(v.levelName)}</b>
          </span>
        )}
        {info && (
          <span>
            spawn point <b>{info.spawnPoint}</b>
          </span>
        )}
        <span>
          flags <b>{v.flags.join(' | ') || 'none'}</b>
        </span>
        <span>
          <b>{v.insns.length}</b> instructions in <b>{v.functions}</b> functions
        </span>
        <span>
          BSS <b>{hx(v.header.BSSSize)}</b> bytes
        </span>
        {v.data.length > 0 && (
          <span>
            data <b>{v.data.length}</b> items
          </span>
        )}
      </div>
      {info && (
        <Card title="Manifest (gTaskManifest)">
          <div style={{ padding: '8px 12px', display: 'grid', gridTemplateColumns: 'auto 1fr', gap: '6px 14px', fontSize: '13px' }}>
            <span class="dk-muted">needs (dependencies)</span>
            <TaskChips refs={v.dependencies} open={open} empty="none" />
            <span class="dk-muted">marks done (related)</span>
            <TaskChips refs={v.related} open={open} empty="none" />
            <span class="dk-muted">packedId</span>
            <span class="mono">
              {hx(info.packedId, 8)} (id {info.id}, flags {info.idFlags}{info.idFlags & 4 ? ': marked in the debug task menu' : ''})
            </span>
            {info.unkC !== undefined && (
              <>
                <span class="dk-muted">ECTS unkC / unkE / unk10</span>
                <span class="mono">
                  {hx(info.unkC, 4)} / {hx(info.unkE ?? 0, 4)} / {hx(info.unk10 ?? 0, 8)}
                </span>
              </>
            )}
          </div>
        </Card>
      )}
      {stats.length > 0 && (
        <div class="dk-chips">
          {stats.map(([k, n]) => (
            <span class="dk-chip" key={k}>
              {k.replace(':', ' · ')} <b>{n}</b>
            </span>
          ))}
        </div>
      )}
      {v.insns.length === 0 ? (
        <div class="dk-muted">This task id has an empty file.</div>
      ) : (
        <Card
          title="Disassembly"
          right={
            <span class="dk-chips">
              {fns.map(([off, n]) => (
                <button class="dk-chip dk-link" key={off} onClick={() => goto(off)}>
                  {n}
                </button>
              ))}
            </span>
          }
        >
          <div class="dk-scroll" ref={scroller} onScroll={(e) => setScroll((e.target as HTMLDivElement).scrollTop)}>
            <div class="dk-asm" style={{ height: `${lines.length * ROW}px` }}>
              {lines.slice(first, last).map((l, k) => {
                const y = (first + k) * ROW;
                if (l.t === 'label')
                  return (
                    <div class={'row lab' + (l.fn ? ' fn' : '')} style={{ top: `${y}px` }} key={`l${l.off}${l.text}`}>
                      {l.text}:
                    </div>
                  );
                if (l.t === 'data')
                  return (
                    <div class="row" style={{ top: `${y}px` }} key={`d${l.off}`}>
                      <span class="off">{l.off.toString(16).padStart(4, '0')}</span>
                      <span class="cm">{l.text}</span>
                    </div>
                  );
                const i = l.i;
                const c = i.call;
                const jump = i.op === OP.JMP || i.op === OP.JZ || i.op === OP.JNZ;
                return (
                  <div class={'row' + (hit === i.off ? ' hit' : '')} style={{ top: `${y}px` }} key={i.off}>
                    <span class="off">{i.off.toString(16).padStart(4, '0')}</span>
                    <span class="hex" title={i.hex}>
                      {i.hex}
                    </span>
                    <span class={'mn' + (jump ? ' jump' : i.op === OP.CALL ? ' call' : '')}>{i.mnem}</span>
                    <span class="ops">
                      {i.ops.map((o, n) => (
                        <span key={n}>
                          {n ? ', ' : ''}
                          {o.target !== undefined && (jump || i.op === OP.CALL) ? (
                            <a class="tgt" href="#" onClick={(e) => (e.preventDefault(), goto(o.target!))}>
                              {o.text}
                            </a>
                          ) : (
                            o.text
                          )}
                        </span>
                      ))}
                    </span>
                    {c && (
                      <span class="cm">
                        ;{' '}
                        {c.className !== undefined ? (
                          <>
                            <span class="cls">
                              {c.className}#{hx(c.id!, 3)}
                              {c.opcode !== undefined ? ` ${opcodeText(c)}` : ''}
                            </span>{' '}
                            {c.handler}
                          </>
                        ) : (
                          c.name
                        )}
                        ({c.args.join(', ')})
                        {c.link && (
                          <>
                            {' '}
                            <button class="dk-link" onClick={() => open(c.link!.id)}>
                              → {c.link.rel}
                            </button>
                          </>
                        )}
                      </span>
                    )}
                  </div>
                );
              })}
            </div>
          </div>
        </Card>
      )}
    </div>
  );
}
