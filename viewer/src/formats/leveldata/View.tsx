// The level data view: every level data piece of one level on a top-down plot (layer toggles, hover details) and in
// tables. Any level data asset opens it, on the tab of that asset's piece. Sky sets get a tile grid instead.

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { bankMapFromAsset, levelAssetIds, levelName, skyAssetId, type BankMap, type LevelData, type LevelPart } from './level.ts';
import { distanceTo, itemArea, itemBounds, LAYERS, plotItems, type LayerId, type PlotItem } from './plot.ts';
import type { PvsBitmap, PvsCodes } from './pvs.ts';
import type { QuadTree } from './quadtree.ts';
import { SKY_FACE_GEOMETRY, type SkyData } from './sky.ts';
import type { LevelHeader, ObjectSpawn } from './structs.ts';
import './view.css';
import { rowNav } from '../../ui/rows.ts';

type Part = LevelPart<string, unknown>;

/** Which tab shows each piece (by format id). */
const TAB_OF: Record<string, string> = {
  levelheader: 'header',
  leveltasks: 'header',
  objectspawns: 'objects',
  aimpoints: 'aim',
  placement7: 'aim',
  placement0: 'aim',
  linkgroups: 'links',
  zones: 'zones',
  spawnpoints: 'spawns',
  camposes: 'cameras',
  cylindersets: 'cylinders',
  particleslots: 'particles',
  quadpvs: 'pvs',
  quadpvscodes: 'pvs',
};

const TABS: { id: string; label: string }[] = [
  { id: 'header', label: 'Header' },
  { id: 'objects', label: 'Objects' },
  { id: 'zones', label: 'Zones' },
  { id: 'spawns', label: 'Spawn points' },
  { id: 'aim', label: 'Aim points' },
  { id: 'cameras', label: 'Camera poses' },
  { id: 'cylinders', label: 'Cylinders' },
  { id: 'links', label: 'Link groups' },
  { id: 'particles', label: 'Particles' },
  { id: 'pvs', label: 'Node bitmap' },
];

export default function LevelDataView(props: ViewProps<Part>) {
  const v = props.decoded.value;
  if (v.part === 'skydata') return <SkyView {...props} sky={v.items as SkyData} />;
  if (v.level === null) return <div class="empty">No level</div>;
  return <LevelView {...props} level={v.level} />;
}

const emptyLevel = (level: number): LevelData => ({
  level,
  levelName: levelName(level),
  header: null,
  taskIds: [],
  objects: [],
  groupedObjects: [],
  aimPoints: [],
  linkGroups: [],
  zones: [],
  spawnPoints: [],
  unread7: [],
  ectsIndex0: [],
  camPoses: [],
  cylinderSets: [],
  particleSlots: [],
  sky: null,
  pvs: null,
  pvsCodes: null,
  warnings: [],
});

/** Builds LevelData from the per-asset decodes (UI side; level.ts:loadLevelData is the worker-side twin). */
function useLevelData(props: ViewProps<Part>, level: number): { data: LevelData; tree: QuadTree | null; loading: boolean } {
  const [state, setState] = useState<{ data: LevelData; tree: QuadTree | null; loading: boolean }>({ data: emptyLevel(level), tree: null, loading: true });
  useEffect(() => {
    let live = true;
    const bank = bankMapFromAsset(props.asset);
    const ids = levelAssetIds(level, bank);
    const get = async <T,>(id: string): Promise<T | null> => {
      try {
        const d = id === props.asset.id ? props.decoded : await props.client.decode(id);
        return (d.value as LevelPart<string, T>).items;
      } catch {
        return null;
      }
    };
    (async () => {
      const header = await get<LevelHeader>(ids.header);
      const pvs = await get<PvsBitmap & { tree: QuadTree | null; treeError?: string }>(ids.pvs);
      const data: LevelData = {
        ...emptyLevel(level),
        header,
        taskIds: (await get<number[]>(ids.tasks)) ?? [],
        objects: (await get<ObjectSpawn[]>(ids.objects)) ?? [],
        groupedObjects: (await get<ObjectSpawn[]>(ids.groupedObjects)) ?? [],
        aimPoints: (await get<LevelData['aimPoints']>(ids.aimPoints)) ?? [],
        unread7: (await get<LevelData['unread7']>(ids.unread7)) ?? [],
        ectsIndex0: (await get<LevelData['ectsIndex0']>(ids.ectsIndex0)) ?? [],
        linkGroups: (await get<LevelData['linkGroups']>(ids.linkGroups)) ?? [],
        zones: (await get<LevelData['zones']>(ids.zones)) ?? [],
        spawnPoints: (await get<LevelData['spawnPoints']>(ids.spawnPoints)) ?? [],
        camPoses: (await get<LevelData['camPoses']>(ids.camPoses)) ?? [],
        cylinderSets: (await get<LevelData['cylinderSets']>(ids.cylinderSets)) ?? [],
        particleSlots: (await get<LevelData['particleSlots']>(ids.particleSlots)) ?? [],
        sky: header && header.skyMode === 4 ? await get<SkyData>(skyAssetId(header.skyTextureSet, bank)) : null,
        pvs,
        pvsCodes: await get<PvsCodes>(ids.pvsCodes),
      };
      if (live) setState({ data, tree: pvs?.tree ?? null, loading: false });
    })();
    return () => {
      live = false;
    };
  }, [level]);
  return state;
}

function LevelView(props: ViewProps<Part> & { level: number }) {
  const { data, tree, loading } = useLevelData(props, props.level);
  const [tab, setTab] = useState(TAB_OF[props.decoded.value.part] ?? 'header');
  const [layers, setLayers] = useState<Record<LayerId, boolean>>({
    cells: true, zones: true, cylinders: true, objects: true, grouped: true, aim: true, spawns: true, cameras: true,
  });
  const [sel, setSel] = useState<{ layer: LayerId; index: number } | null>(null);
  useEffect(() => setTab(TAB_OF[props.decoded.value.part] ?? 'header'), [props.asset.id]);
  const items = useMemo(() => plotItems(data, tree?.cells ?? null), [data, tree]);
  // With a cell selected: the leaves its bitmap row hides, by their own bit or an ancestor's (gfx_copyLevelDlCulled
  // skips a hidden node's whole subtree).
  const hidden = useMemo(() => {
    const m = data.pvs;
    if (!m || !tree || sel?.layer !== 'cells' || sel.index >= m.leafCount) return null;
    const out = new Set<number>();
    const byDepth: boolean[] = [];
    for (const n of tree.nodes) {
      const own = ((m.rows[sel.index * m.stride + (n.node >> 3)] >> (n.node & 7)) & 1) === 1;
      byDepth[n.depth] = own || (n.depth > 0 && byDepth[n.depth - 1]);
      if (n.leaf >= 0 && byDepth[n.depth]) out.add(n.leaf);
    }
    return out;
  }, [data, tree, sel]);
  const counts = useMemo(() => {
    const c: Partial<Record<LayerId, number>> = {};
    for (const it of items) c[it.layer] = (c[it.layer] ?? 0) + 1;
    return c;
  }, [items]);
  if (loading) return <div class="empty">Loading level data…</div>;
  const open = props.open;
  return (
    <div class="ld">
      <div class="ld-bar">
        <strong>{levelName(props.level)}</strong>
        <span class="fine">level {props.level}</span>
        <span class="spacer" />
        {LAYERS.map((l) => (
          <label class={`ld-layer${counts[l.id] ? '' : ' off'}`} key={l.id} title={l.id === 'cells' && !tree ? 'needs the level geometry' : undefined}>
            <input type="checkbox" checked={layers[l.id]} disabled={!counts[l.id]} onChange={(e) => setLayers({ ...layers, [l.id]: (e.target as HTMLInputElement).checked })} />
            <i style={{ background: `var(${l.color})` }} />
            {l.label} <span class="fine">{counts[l.id] ?? 0}</span>
          </label>
        ))}
      </div>
      <Plot items={items} layers={layers} sel={sel} visible={hidden} onSelect={(s) => { setSel(s); if (s) setTab(tabOfLayer(s.layer)); }} />
      {sel?.layer === 'cells' && hidden && (
        <p class="fine ld-note">
          Camera in leaf {sel.index}: its bitmap row hides the highlighted cells ({hidden.size} of {tree?.cells.length} leaves, by their own bit or an ancestor's).
        </p>
      )}
      <div class="ld-tabs seg">
        {TABS.map((t) => (
          <button key={t.id} aria-pressed={tab === t.id} onClick={() => setTab(t.id)}>
            {t.label}
          </button>
        ))}
      </div>
      <div class="ld-table">
        {tab === 'header' && <HeaderTable data={data} bank={bankMapFromAsset(props.asset)} open={open} />}
        {tab === 'objects' && (
          <>
            <h4>Object spawns (bank 0B) · {data.objects.length}</h4>
            <ObjectTable list={data.objects} layer="objects" level={props.level} bank={bankMapFromAsset(props.asset)} sel={sel} onSel={setSel} open={open} />
            <h4>Grouped object spawns (0C/2) · {data.groupedObjects.length}</h4>
            <ObjectTable list={data.groupedObjects} layer="grouped" level={props.level} bank={bankMapFromAsset(props.asset)} sel={sel} onSel={setSel} open={open} />
          </>
        )}
        {tab === 'zones' && (
          <Table
            rows={data.zones}
            layer="zones"
            sel={sel}
            onSel={setSel}
            cols={[
              ['#', (z) => z.index],
              ['type', (z) => z.typeName.replace('ZONE_TYPE_', '')],
              ['area', (z) => z.areaTypeName.replace('ZONE_AREA_', '')],
              ['x y z', (z) => `${z.x} ${z.y} ${z.z}`],
              ['size', (z) => `${z.xSize} ${z.ySize} ${z.zSize}`],
              ['pitch yaw', (z) => `${z.pitch} ${z.yaw}`],
              ['inactive', (z) => z.inactive],
              ['flags', (z) => hex(z.flags)],
              ['sub', (z) => hex(z.subTypeData)],
              ['data1', (z) => hex(z.data1)],
              ['data2', (z) => hex(z.data2)],
              ['data3', (z) => hex(z.data3)],
            ]}
          />
        )}
        {tab === 'spawns' && (
          <Table
            rows={data.spawnPoints}
            layer="spawns"
            sel={sel}
            onSel={setSel}
            cols={[
              ['#', (s) => s.index],
              ['pos', (s) => s.pos.join(' ')],
              ['facing', (s) => `${s.facing} (${s.facingDeg.toFixed(1)}°)`],
              ['tilt', (s) => s.tilt],
              ['camera eye', (s) => `${s.cameraEye.x} ${s.cameraEye.y} ${s.cameraEye.z}`],
              ['unk14', (s) => s.unk14],
              ['doorWalkTime', (s) => s.doorWalkTime],
              ['link', (s) => s.link],
            ]}
          />
        )}
        {tab === 'aim' && (
          <>
            <Table
              rows={data.aimPoints}
              layer="aim"
              sel={sel}
              onSel={setSel}
              cols={[
                ['#', (a) => a.index],
                ['x y z', (a) => `${a.x} ${a.y} ${a.z}`],
                ['radius', (a) => a.radius],
                ['unk10', (a) => a.unk10],
                ['unk14', (a) => a.unk14],
              ]}
            />
            {data.unread7.length > 0 && (
              <>
                <h4>Index 7 (no code reads it; AimPointDef shape)</h4>
                <Table rows={data.unread7} cols={[['#', (a) => a.index], ['x y z', (a) => `${a.x} ${a.y} ${a.z}`], ['radius', (a) => a.radius], ['unk10', (a) => a.unk10], ['unk14', (a) => a.unk14]]} />
              </>
            )}
            {data.ectsIndex0.length > 0 && (
              <>
                <h4>Index 0 (ECTS prototype only; no C reads it; each point is one of the aim points above)</h4>
                <Table rows={data.ectsIndex0} cols={[['#', (a) => a.index], ['s16 × 3', (a) => a.pos.join(' ')], ['unk6', (a) => a.unk6]]} />
              </>
            )}
          </>
        )}
        {tab === 'cameras' && (
          <Table
            rows={data.camPoses}
            layer="cameras"
            sel={sel}
            onSel={setSel}
            cols={[
              ['#', (c) => c.index],
              ['x y z', (c) => `${c.x} ${c.y} ${c.z}`],
              ['pitch', (c) => c.pitch],
              ['yaw', (c) => c.yaw],
              ['roll', (c) => c.roll],
              ['pad6 (unread)', (c) => c.unread?.pad6 ?? ''],
            ]}
          />
        )}
        {tab === 'cylinders' && (
          <Table
            rows={data.cylinderSets.flatMap((s) => s.cylinders.map((c, j) => ({ ...c, index: s.index, set: s, j })))}
            layer="cylinders"
            sel={sel}
            onSel={setSel}
            cols={[
              ['set', (c) => c.index],
              ['id', (c) => c.set.id],
              ['#', (c) => c.j],
              ['x z', (c) => `${c.x} ${c.z}`],
              ['y h', (c) => `${c.y} ${c.h}`],
              ['radius', (c) => c.radius],
              ['keep-out', (c) => (c.keepOut ? 'yes' : '')],
            ]}
          />
        )}
        {tab === 'links' && (
          <Table
            rows={data.linkGroups}
            cols={[
              ['#', (g) => g.index],
              ['unk0', (g) => g.unk0],
              ['unk4', (g) => g.unk4],
              ['members', (g) => g.members.map((m) => `${m.kindName ?? 'kind ' + m.kind}:${m.index}`).join(', ')],
            ]}
          />
        )}
        {tab === 'particles' && (
          <Table
            rows={data.particleSlots.map((s) => ({ ...s, index: s.slot }))}
            cols={[
              ['slot', (s) => s.slot],
              ['resource', (s) => (s.id === 0xff ? 'none' : <a href={`#/a/t/0/${s.id}`}>t/0/{s.id}</a>)],
              ['flags', (s) => hex(s.flags)],
              ['kind rows', (s) => s.kindRows],
              ['parity phase', (s) => (s.parityPhase ? 'yes' : '')],
            ]}
          />
        )}
        {tab === 'pvs' && <PvsPanel pvs={data.pvs} codes={data.pvsCodes} tree={tree} />}
      </div>
    </div>
  );
}

const tabOfLayer = (l: LayerId) =>
  ({ cells: 'pvs', zones: 'zones', cylinders: 'cylinders', objects: 'objects', grouped: 'objects', aim: 'aim', spawns: 'spawns', cameras: 'cameras' })[l];

const hex = (n: number) => '0x' + (n >>> 0).toString(16).toUpperCase();

type Col<T> = [string, (row: T) => unknown];

function Table<T extends { index: number }>(p: { rows: T[]; cols: Col<T>[]; layer?: LayerId; sel?: { layer: LayerId; index: number } | null; onSel?: (s: { layer: LayerId; index: number }) => void }) {
  if (!p.rows.length) return <p class="fine">None in this level.</p>;
  const selPos = p.layer && p.sel?.layer === p.layer ? p.rows.findIndex((r) => r.index === p.sel!.index) : -1;
  return (
    <table class="ld-grid">
      <thead>
        <tr>{p.cols.map(([h]) => <th key={h}>{h}</th>)}</tr>
      </thead>
      <tbody>
        {p.rows.map((r, i) => {
          const on = p.layer && p.sel?.layer === p.layer && p.sel.index === r.index;
          return (
            <tr
              key={i}
              class={on ? 'on' : ''}
              onClick={() => p.layer && p.onSel?.({ layer: p.layer, index: r.index })}
              {...(p.layer && p.onSel ? rowNav(selPos >= 0 ? i === selPos : i === 0, () => p.onSel!({ layer: p.layer!, index: r.index })) : {})}
            >
              {p.cols.map(([h, f]) => <td key={h}>{f(r) as never}</td>)}
            </tr>
          );
        })}
      </tbody>
    </table>
  );
}

/** A value that can be unknown (null: the ROM lacks the table it comes from). */
const opt = (v: number | null, f: (n: number) => string | number = (n) => n): string | number => (v === null ? '?' : f(v));

function ObjectTable(p: { list: ObjectSpawn[]; layer: LayerId; level: number; bank: BankMap; sel: { layer: LayerId; index: number } | null; onSel: (s: { layer: LayerId; index: number }) => void; open: (id: string) => void }) {
  return (
    <Table
      rows={p.list}
      layer={p.layer}
      sel={p.sel}
      onSel={p.onSel}
      cols={[
        ['#', (o) => o.index],
        ['x y z', (o) => `${o.x} ${o.y} ${o.z}`],
        ['rot', (o) => `${o.rotX} ${o.rotY} ${o.rotZ}`],
        ['model', (o) => {
          const id = o.modelSource === 'object' ? `t/${p.bank(0x03)}/${o.modelId}` : `t/${p.bank(0x04)}/${p.level}`;
          return <a href={`#/a/${id}`} onClick={(e) => { e.preventDefault(); e.stopPropagation(); p.open(id); }}>{o.modelSource === 'object' ? id : `level model ${o.modelId}${o.modelSource === 'levelHidden' ? ' (hidden)' : ''}`}</a>;
        }],
        ['behavior', (o) => (o.behaviorIndex !== null ? o.behaviorIndex : hex(o.behaviorFunc ?? 0))],
        ['scale', (o) => `${o.scaleX} ${o.scaleY} ${o.scaleZ}`],
        ['id', (o) => o.id],
        ['flags', (o) => opt(o.flags, hex)],
        ['state', (o) => opt(o.state, hex)],
        ['inactive', (o) => o.inactive],
        ['material', (o) => o.material],
        ['cull xz/y', (o) => `${opt(o.cullRadiusXZ)}/${opt(o.cullRadiusY)}`],
        ['draw', (o) => opt(o.drawDistance)],
        ['shadow', (o) => (o.hasShadow ? `${o.hasShadow} size ${opt(o.shadowSize)}` : opt(o.hasShadow))],
        ['effect', (o) => opt(o.effectFlags, hex)],
        ['settings', (o) => (o.settingsFrom === 'record' ? 'record' : `defaults[${o.modelId}]`)],
      ]}
    />
  );
}

function HeaderTable(p: { data: LevelData; bank: BankMap; open: (id: string) => void }) {
  const h = p.data.header;
  if (!h) return <p class="fine">No level header.</p>;
  const rows: [string, unknown][] = [
    ['farPlane / nearPlane', `${h.farPlane} / ${h.nearPlane}`],
    ['background', <span><i class="ld-swatch" style={{ background: `rgb(${h.backgroundRed},${h.backgroundGreen},${h.backgroundBlue})` }} /> {h.backgroundRed} {h.backgroundGreen} {h.backgroundBlue}</span>],
    ['skyMode', `${h.skyMode} (${h.skyModeName})`],
    ['skyTextureSet', h.skyMode === 4 ? <a href={`#/a/${skyAssetId(h.skyTextureSet, p.bank)}`}>{h.skyTextureSet} → {skyAssetId(h.skyTextureSet, p.bank)}</a> : h.skyTextureSet],
    ['callbacks setup/update/draw1/draw2/camera/hook', `${h.setupCallback} ${h.updateCallback} ${h.drawCallback1} ${h.drawCallback2} ${h.cameraSetupCallback} ${h.hookCallback}`],
    ['callbacks preUpdate/postUpdate', `${h.preUpdateCallback} ${h.postUpdateCallback}`],
    ['sunPosition', h.sunPosition],
    ['unk11 / unk13', `${h.unk11 ?? '—'} / ${h.unk13}`],
    ['taskCount', h.taskCount],
    ['tasks', <span class="ld-ids">{p.data.taskIds.map((t, i) => <a key={i} href={`#/a/t/20/${t}`}>{t}</a>)}</span>],
    ['camera limit', `${h.hasCameraLimit} y=${h.cameraLimitY}`],
    ['maxParticles / bonePoolSize / gfxCount', `${h.maxParticles} / ${h.bonePoolSize} / ${h.gfxCount}`],
    ['unk1E / vtxColorFlags / tintPreset / flags / ucode', `${h.unk1E} / ${hex(h.vtxColorFlags)} / ${h.tintPreset} / ${hex(h.flags)} / ${h.ucode}`],
    ['music', `song ${h.music.song} vol ${h.music.volume} muted ${hex(h.music.mutedChannels)}; song2 ${h.music.song2} vol ${h.music.volume2} muted ${hex(h.music.mutedChannels2)}; mode ${h.music.mode} unkD ${h.music.unkD}`],
    ['fog start / end', `${h.fogStart} / ${h.fogEnd} (unk3C ${h.unk3C}, unk40 ${h.unk40})`],
    ['fogColour', <span><i class="ld-swatch" style={{ background: `rgb(${h.fogColour[0]},${h.fogColour[1]},${h.fogColour[2]})` }} /> {h.fogColour.join(' ')}</span>],
    ['fogPreset', h.fogPreset],
    ['assetList', h.assetList],
    ['unread pad bytes', h.unread ? Object.entries(h.unread).map(([k, v]) => `${k}=${v}`).join(' ') : 'all zero'],
  ];
  return (
    <dl class="kv ld-kv">
      {rows.map(([k, v]) => (
        <>
          <dt>{k}</dt>
          <dd>{v as never}</dd>
        </>
      ))}
    </dl>
  );
}

function PvsPanel(p: { pvs: (PvsBitmap & { treeError?: string }) | null; codes: PvsCodes | null; tree: QuadTree | null }) {
  const ref = useRef<HTMLCanvasElement>(null);
  const m = p.pvs;
  const themeTick = useThemeTick();
  useEffect(() => {
    const c = ref.current;
    if (!c || !m) return;
    c.width = m.nodeCount;
    c.height = m.leafCount;
    const ctx = c.getContext('2d')!;
    const img = ctx.createImageData(m.nodeCount, m.leafCount);
    // Set bits in the text colour on the panel colour, so the bitmap follows the theme.
    const onRgb = cssRgb(ctx, cssVar('--text'));
    const offRgb = cssRgb(ctx, cssVar('--panel'));
    for (let r = 0; r < m.leafCount; r++)
      for (let j = 0; j < m.nodeCount; j++) {
        const on = (m.rows[r * m.stride + (j >> 3)] >> (j & 7)) & 1;
        const o = (r * m.nodeCount + j) * 4;
        const c = on ? onRgb : offRgb;
        img.data[o] = c[0];
        img.data[o + 1] = c[1];
        img.data[o + 2] = c[2];
        img.data[o + 3] = 255;
      }
    ctx.putImageData(img, 0, 0);
  }, [m, themeTick]);
  if (!m) return <p class="fine">This level has no quadtree node bitmap.</p>;
  return (
    <div>
      <p class="fine">
        {m.leafCount} leaves × {m.nodeCount} nodes (row stride {m.stride} bytes; the counts follow from the stream, see docs/formats/leveldata.md).
        Row = the leaf the camera is in; column = quadtree node in tree order; a set bit (drawn in the text colour) hides that node and its
        subtree from the camera (collision_applyCameraZoneVisibility copies the row into the nodes, gfx_copyLevelDlCulled skips them). Select
        a cell on the plot to see what its row hides. {p.codes ? `${p.codes.used} byte values coded, tree of ${p.codes.treeNodes} nodes.` : ''}
        {m.rowPadSet ? ` ${m.rowPadSet} stale bits in the unread row padding.` : ''}
        {p.tree ? ` Rebuilt quadtree: ${p.tree.nodes.length} nodes, ${p.tree.cells.length} leaves.` : m.treeError ? ` No rebuilt quadtree: ${m.treeError}.` : ' The quadtree itself is rebuilt from the level geometry (cells layer) when the geometry decoder is available.'}
      </p>
      <canvas ref={ref} class="ld-pvs" style={{ width: `${Math.min(900, m.nodeCount * 2)}px` }} />
    </div>
  );
}

// ---- plot ---------------------------------------------------------------------------------------

const cssVar = (name: string) => getComputedStyle(document.documentElement).getPropertyValue(name).trim() || '#888';

/** A counter that changes when the theme does (the data-theme attribute or the system colour scheme). */
function useThemeTick(): number {
  const [tick, setTick] = useState(0);
  useEffect(() => {
    const mq = matchMedia('(prefers-color-scheme: dark)');
    const bump = () => setTick((t) => t + 1);
    mq.addEventListener('change', bump);
    const mo = new MutationObserver(bump);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    return () => {
      mq.removeEventListener('change', bump);
      mo.disconnect();
    };
  }, []);
  return tick;
}

/** A CSS colour as [r, g, b] (the canvas normalises any colour syntax to #rrggbb or rgba()). */
function cssRgb(ctx: CanvasRenderingContext2D, color: string): [number, number, number] {
  ctx.fillStyle = '#000';
  ctx.fillStyle = color;
  const v = String(ctx.fillStyle);
  if (v.startsWith('#')) return [1, 3, 5].map((i) => parseInt(v.slice(i, i + 2), 16)) as [number, number, number];
  const m = v.match(/[\d.]+/g) ?? ['0', '0', '0'];
  return [+m[0], +m[1], +m[2]];
}

function Plot(p: { items: PlotItem[]; layers: Record<LayerId, boolean>; sel: { layer: LayerId; index: number } | null; visible: Set<number> | null; onSelect: (s: { layer: LayerId; index: number } | null) => void }) {
  const wrap = useRef<HTMLDivElement>(null);
  const canvas = useRef<HTMLCanvasElement>(null);
  const [size, setSize] = useState({ w: 800, h: 420 });
  const [view, setView] = useState<{ cx: number; cz: number; scale: number } | null>(null);
  const [hover, setHover] = useState<{ x: number; y: number; items: PlotItem[] } | null>(null);
  const themeTick = useThemeTick();
  const drag = useRef<{ x: number; y: number; cx: number; cz: number } | null>(null);

  useEffect(() => {
    const el = wrap.current!;
    const ro = new ResizeObserver(() => setSize({ w: el.clientWidth, h: el.clientHeight }));
    ro.observe(el);
    return () => ro.disconnect();
  }, []);

  const fit = useMemo(() => {
    const [x0, z0, x1, z1] = itemBounds(p.items);
    const scale = Math.min((size.w - 40) / (x1 - x0), (size.h - 40) / (z1 - z0));
    return { cx: (x0 + x1) / 2, cz: (z0 + z1) / 2, scale };
  }, [p.items, size]);
  const v = view ?? fit;
  const toScreen = (x: number, z: number): [number, number] => [size.w / 2 + (x - v.cx) * v.scale, size.h / 2 + (z - v.cz) * v.scale];
  const toWorld = (sx: number, sy: number): [number, number] => [v.cx + (sx - size.w / 2) / v.scale, v.cz + (sy - size.h / 2) / v.scale];

  useEffect(() => {
    const c = canvas.current!;
    const dpr = devicePixelRatio || 1;
    c.width = Math.round(size.w * dpr);
    c.height = Math.round(size.h * dpr);
    const ctx = c.getContext('2d')!;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.fillStyle = cssVar('--panel');
    ctx.fillRect(0, 0, size.w, size.h);
    // grid every 1000 units (origin axes stronger)
    ctx.strokeStyle = cssVar('--line');
    ctx.lineWidth = 1;
    const [wx0, wz0] = toWorld(0, 0);
    const [wx1, wz1] = toWorld(size.w, size.h);
    const step = v.scale * 1000 < 40 ? 5000 : 1000;
    ctx.beginPath();
    for (let x = Math.ceil(wx0 / step) * step; x <= wx1; x += step) {
      const [sx] = toScreen(x, 0);
      ctx.moveTo(sx + 0.5, 0);
      ctx.lineTo(sx + 0.5, size.h);
    }
    for (let z = Math.ceil(wz0 / step) * step; z <= wz1; z += step) {
      const [, sy] = toScreen(0, z);
      ctx.moveTo(0, sy + 0.5);
      ctx.lineTo(size.w, sy + 0.5);
    }
    ctx.stroke();
    ctx.strokeStyle = cssVar('--muted');
    ctx.beginPath();
    const [ox, oy] = toScreen(0, 0);
    ctx.moveTo(ox + 0.5, 0); ctx.lineTo(ox + 0.5, size.h); ctx.moveTo(0, oy + 0.5); ctx.lineTo(size.w, oy + 0.5);
    ctx.stroke();
    const colors = Object.fromEntries(LAYERS.map((l) => [l.id, cssVar(l.color)])) as Record<LayerId, string>;
    const hovered = new Set(hover?.items ?? []);
    for (const l of LAYERS) {
      if (!p.layers[l.id]) continue;
      for (const it of p.items) {
        if (it.layer !== l.id) continue;
        const on = (p.sel && p.sel.layer === it.layer && p.sel.index === it.index) || hovered.has(it);
        const lit = it.layer === 'cells' && !!p.visible?.has(it.index);
        drawItem(ctx, it, lit ? colors.cylinders : colors[l.id], on || lit, toScreen, v.scale);
      }
    }
    // scale bar
    ctx.fillStyle = cssVar('--muted');
    ctx.font = '11px system-ui, sans-serif';
    ctx.fillText(`grid ${step} units · x → , z ↓`, 8, size.h - 8);
  }, [p.items, p.layers, p.sel, p.visible, hover, size, v, themeTick]);

  const pick = (sx: number, sy: number): PlotItem[] => {
    const [wx, wz] = toWorld(sx, sy);
    const tol = 6 / v.scale;
    const hits = p.items.filter((it) => p.layers[it.layer] && distanceTo(it, wx, wz) <= tol);
    // points first, then the smallest areas
    return hits.sort((a, b) => itemArea(a) - itemArea(b)).slice(0, 6);
  };

  return (
    <div
      class="ld-plot"
      ref={wrap}
      onMouseMove={(e) => {
        const r = (e.currentTarget as HTMLElement).getBoundingClientRect();
        const sx = e.clientX - r.left, sy = e.clientY - r.top;
        if (drag.current) {
          const d = drag.current;
          setView({ cx: d.cx - (sx - d.x) / v.scale, cz: d.cz - (sy - d.y) / v.scale, scale: v.scale });
          return;
        }
        const items = pick(sx, sy);
        setHover(items.length ? { x: sx, y: sy, items } : null);
      }}
      onMouseLeave={() => { setHover(null); drag.current = null; }}
      onMouseDown={(e) => {
        const r = (e.currentTarget as HTMLElement).getBoundingClientRect();
        drag.current = { x: e.clientX - r.left, y: e.clientY - r.top, cx: v.cx, cz: v.cz };
      }}
      onMouseUp={(e) => {
        const d = drag.current;
        drag.current = null;
        const r = (e.currentTarget as HTMLElement).getBoundingClientRect();
        const sx = e.clientX - r.left, sy = e.clientY - r.top;
        if (d && Math.hypot(sx - d.x, sy - d.y) < 3) {
          const items = pick(sx, sy);
          p.onSelect(items[0] ? { layer: items[0].layer, index: items[0].index } : null);
        }
      }}
      onWheel={(e) => {
        e.preventDefault();
        const r = (e.currentTarget as HTMLElement).getBoundingClientRect();
        const sx = e.clientX - r.left, sy = e.clientY - r.top;
        const [wx, wz] = toWorld(sx, sy);
        const scale = v.scale * (e.deltaY < 0 ? 1.2 : 1 / 1.2);
        setView({ cx: wx - (sx - size.w / 2) / scale, cz: wz - (sy - size.h / 2) / scale, scale });
      }}
      onDblClick={() => setView(null)}
    >
      <canvas ref={canvas} style={{ width: `${size.w}px`, height: `${size.h}px` }} />
      {hover && (
        <div class="ld-tip" style={{ left: `${Math.min(hover.x + 14, size.w - 260)}px`, top: `${Math.min(hover.y + 14, size.h - 40)}px` }}>
          {hover.items.map((it, i) => (
            <div key={i}>{it.label}</div>
          ))}
        </div>
      )}
      <span class="ld-hint fine">drag to pan · wheel to zoom · double-click to fit · click to select</span>
    </div>
  );
}

function drawItem(ctx: CanvasRenderingContext2D, it: PlotItem, color: string, on: boolean, toScreen: (x: number, z: number) => [number, number], scale: number) {
  const s = it.shape;
  ctx.strokeStyle = color;
  ctx.fillStyle = color;
  ctx.lineWidth = on ? 2.5 : 1;
  ctx.setLineDash(it.dashed ? [4, 3] : []);
  const fillAlpha = it.layer === 'cells' ? (on ? 0.25 : 0.04) : on ? 0.3 : 0.1;
  if (s.kind === 'circle') {
    const [x, y] = toScreen(s.x, s.z);
    ctx.beginPath();
    ctx.arc(x, y, Math.max(2, s.r * scale), 0, Math.PI * 2);
    ctx.globalAlpha = fillAlpha;
    ctx.fill();
    ctx.globalAlpha = 1;
    ctx.stroke();
  } else if (s.kind === 'poly') {
    ctx.beginPath();
    s.pts.forEach(([x, z], i) => {
      const [sx, sy] = toScreen(x, z);
      if (i) ctx.lineTo(sx, sy);
      else ctx.moveTo(sx, sy);
    });
    ctx.closePath();
    ctx.globalAlpha = fillAlpha;
    ctx.fill();
    ctx.globalAlpha = it.layer === 'cells' && !on ? 0.5 : 1;
    ctx.stroke();
    ctx.globalAlpha = 1;
  } else if (s.kind === 'line') {
    const [a, b] = s.pts.map(([x, z]) => toScreen(x, z));
    ctx.beginPath();
    ctx.moveTo(a[0], a[1]);
    ctx.lineTo(b[0], b[1]);
    ctx.lineWidth = on ? 3.5 : 2;
    ctx.stroke();
    if (s.normal) {
      const mx = (a[0] + b[0]) / 2, my = (a[1] + b[1]) / 2;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(mx, my);
      ctx.lineTo(mx + s.normal[0] * scale, my + s.normal[1] * scale);
      ctx.stroke();
    }
  } else {
    const [x, y] = toScreen(s.x, s.z);
    ctx.setLineDash([]);
    if (s.to) {
      const [tx, ty] = toScreen(s.to[0], s.to[1]);
      ctx.globalAlpha = 0.5;
      ctx.beginPath();
      ctx.moveTo(x, y);
      ctx.lineTo(tx, ty);
      ctx.stroke();
      ctx.globalAlpha = 1;
    }
    const r = on ? 5 : 3;
    ctx.beginPath();
    if (it.layer === 'grouped') {
      ctx.moveTo(x, y - r - 1); ctx.lineTo(x + r + 1, y); ctx.lineTo(x, y + r + 1); ctx.lineTo(x - r - 1, y); ctx.closePath();
    } else if (it.layer === 'spawns') {
      ctx.moveTo(x, y - r - 2); ctx.lineTo(x + r + 1, y + r); ctx.lineTo(x - r - 1, y + r); ctx.closePath();
    } else if (it.layer === 'cameras') {
      ctx.rect(x - r, y - r, r * 2, r * 2);
      ctx.lineWidth = 1.5;
      ctx.stroke();
      return;
    } else ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.fill();
  }
  ctx.setLineDash([]);
}

// ---- sky ----------------------------------------------------------------------------------------

const FACE_NAMES = SKY_FACE_GEOMETRY.slice(0, 5).map((f, i) => `face ${i}: ${f.plane}${i === 0 ? ' (also the bottom face 5)' : ''}`);

function SkyView(props: ViewProps<Part> & { sky: SkyData }) {
  const s = props.sky;
  return (
    <div class="ld">
      <div class="ld-bar">
        <strong>Sky texture set {s.set}</strong>
        <span class="fine">
          6 × 12 tiles of 60 × 30 per face; gSkyTextureSets[{s.set}] = {s.firstTextures ? s.firstTextures.join(', ') : 'unknown for this ROM'}
        </span>
      </div>
      <div class="ld-sky">
        {s.faces.map((cols, f) => (
          <div key={f} class="ld-face">
            <h4>{FACE_NAMES[f]}</h4>
            <div class="ld-tiles" style={{ gridTemplateColumns: `repeat(${cols.length}, 1fr)` }}>
              {Array.from({ length: cols[0].length }, (_, row) =>
                cols.map((col) => {
                  const t = col[row];
                  return (
                    <button
                      key={`${t.col}-${row}`}
                      class={`ld-tile f${t.format}`}
                      title={`col ${t.col} row ${t.row}: ${t.formatName}${t.texture !== null ? ` · tex/${t.texture}` : ''}`}
                      disabled={t.texture === null}
                      onClick={() => t.texture !== null && props.open(`tex/${t.texture}`)}
                    >
                      {t.formatName}
                    </button>
                  );
                }),
              )}
            </div>
          </div>
        ))}
      </div>
      <p class="fine" style={{ padding: '0 14px' }}>Click a tile to open its texture. CI8 tiles keep a 256-colour palette at +0x800, CI4 tiles a 16-colour palette at +0x400.</p>
    </div>
  );
}
