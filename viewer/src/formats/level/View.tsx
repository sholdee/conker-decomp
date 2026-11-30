// The level view (format levelscene, assets lvl/<level>): the assembled level in 3D with layer and overlay toggles,
// hover labels, a selection panel that opens the assets behind what is picked, and lists of everything placed.
// The heavy work is in the worker: the scene decode, and each model's own decode (fetched one by one here).

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import { prettyEnum } from '../../core/banks.ts';
import type { FilterMode } from '../../render/scene.ts';
import { currentParams, decodeFlag, encodeFlag, writeParams } from '../../ui/hashstate.ts';
import { usePlayPause } from '../../ui/keys.ts';
import { useThemeTick } from '../../ui/theme.ts';
import { restoreCamera, Viewport3DControls } from '../../ui/Viewport3D.tsx';
import type { ViewProps } from '../../ui/views.ts';
import type { CameraRig } from '../../render/camera.ts';
import type { DecodedModel } from '../model/common.ts';
import { pickDetail, pickLabel } from './describe.ts';
import { OVERLAYS, type OverlayId } from './overlays.ts';
import { LevelViewer, levelModelJobs, loadLevelModels, type LayerId, type Pick } from './scene3d.ts';
import type { CharacterPoseMode, LevelScene } from './types.ts';
import './level.css';

const LAYERS: { id: LayerId; label: string; title: string; dflt: boolean }[] = [
  { id: 'geometry', label: 'Level', title: 'Level display lists 0-2 (bank 0x04)', dflt: true },
  { id: 'objects', label: 'Objects', title: 'Objects placed by the object spawns (banks 0x0B, 0x0C/2)', dflt: true },
  { id: 'hiddenObjects', label: 'Hidden objects', title: 'Objects the game does not draw at load (inactive, or object_status bit 0 clear)', dflt: false },
  { id: 'characters', label: 'Characters', title: 'Characters the spawn table creates at load (bank 0x0E), and player 1', dflt: true },
  { id: 'scripted', label: 'Scripted characters', title: 'Spawn records with removed = 1: a task spawns them later', dflt: false },
  { id: 'sky', label: 'Sky', title: 'The level\'s sky (LevelHeader.skyMode, bank 0x0D)', dflt: true },
  { id: 'parts', label: 'Parts', title: 'The part sets of the characters (SpawnRecord.partSet): held props, hats, guns as attach_add and collision_createChildObject place them', dflt: true },
];
const DEFAULT_OVERLAYS: OverlayId[] = [];
const FILTERS: FilterMode[] = ['n64', 'bilinear', 'nearest'];
const BUDGETS = [500, 1500, 4000, 100000];
/** The characters' pose (pose.ts:characterPose); link key `lp`: '' game, 's' spawn, 'b' bind. */
const POSES: { id: CharacterPoseMode; key: string; label: string; title: string }[] = [
  { id: 'game', key: '', label: 'After spawn', title: 'The pose each character settles in: its spawn anim (anim 0) played to its end, then the anim its state handler starts; player 1 in the default idle (anim 0xF)' },
  { id: 'spawn', key: 's', label: 'Spawn frame', title: 'Anim 0 at frame 0, as collision_allocAnimState starts it: the instant the actor spawns (a rise-from-ground clip starts underground)' },
  { id: 'bind', key: 'b', label: 'Bind pose', title: 'The model as stored, without an animation' },
];

const letters = (ids: string[], all: { id: string }[]) => ids.map((id) => all.findIndex((a) => a.id === id).toString(36)).join('');
const fromLetters = <T extends string>(s: string | undefined, all: { id: T }[]): Set<T> | null =>
  s === undefined ? null : new Set([...s].map((c) => all[parseInt(c, 36)]?.id).filter((x): x is T => !!x));

function linkState() {
  const p = currentParams();
  const layers = fromLetters(p.ll === '-' ? '' : p.ll, LAYERS) ?? new Set(LAYERS.filter((l) => l.dflt).map((l) => l.id));
  const overlays = fromLetters(p.lo === '-' ? '' : p.lo, OVERLAYS) ?? new Set(DEFAULT_OVERLAYS);
  const sel = /^([a-zA-Z]+):(\d+)$/.exec(p.ls ?? '');
  return {
    layers,
    overlays,
    filter: FILTERS.includes(p.f as FilterMode) ? (p.f as FilterMode) : 'n64',
    lighting: decodeFlag(p.l, true),
    drawDistance: decodeFlag(p.ld, false),
    zoneCulling: decodeFlag(p.lz, false),
    pose: POSES.find((x) => x.key === (p.lp ?? ''))?.id ?? 'game',
    budget: BUDGETS.includes(Number(p.lb)) ? Number(p.lb) : 1500,
    selection: sel ? { kind: sel[1], index: Number(sel[2]) } : null,
  };
}

const sameSet = <T,>(a: Set<T>, b: Set<T>) => a.size === b.size && [...a].every((x) => b.has(x));
const rgbCss = (c: readonly number[]) => `rgb(${c[0]}, ${c[1]}, ${c[2]})`;
const hexColour = (n: number) => `#${n.toString(16).padStart(6, '0')}`;

export default function LevelView(props: ViewProps<LevelScene>) {
  const v = props.decoded.value;
  const host = useRef<HTMLDivElement>(null);
  const viewer = useRef<LevelViewer | null>(null);
  const tip = useRef<HTMLDivElement>(null);
  const init = useMemo(linkState, [v]);
  const [rig, setRig] = useState<CameraRig | null>(null);
  const [layers, setLayers] = useState<Set<LayerId>>(init.layers);
  const [overlays, setOverlays] = useState<Set<OverlayId>>(init.overlays);
  const [filter, setFilter] = useState<FilterMode>(init.filter);
  const [lighting, setLighting] = useState(init.lighting);
  const [drawDistance, setDrawDistance] = useState(init.drawDistance);
  const [zoneCulling, setZoneCulling] = useState(init.zoneCulling);
  // light_setDaylight at level start: day for a new game (the default), night later in the story
  const [daylight, setDaylight] = useState(true);
  const [pose, setPose] = useState<CharacterPoseMode>(init.pose);
  const [budget, setBudget] = useState(init.budget);
  const [selection, setSelection] = useState<Pick | null>(init.selection);
  const [tab, setTab] = useState<'scene' | 'objects' | 'characters' | 'markers'>('scene');
  const [loading, setLoading] = useState({ done: 0, total: 0, errors: [] as string[] });
  const [stats, setStats] = useState<{ drawn: number; culled: number; budgetCut: number; distanceCut: number; zoneCut?: number }>({ drawn: 0, culled: 0, budgetCut: 0, distanceCut: 0 });
  const [playing, setPlaying] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const themeTick = useThemeTick();
  const background = () => getComputedStyle(document.documentElement).getPropertyValue('--bg').trim() || '#141311';
  const options = () => ({ layers, overlays, filter, lighting, drawDistance, zoneCulling, pose, budget, background: background() });

  // The viewer, and the models it needs (geometry first, then the object and character models).
  useEffect(() => {
    if (!host.current) return;
    let alive = true;
    let vw: LevelViewer;
    try {
      vw = new LevelViewer(host.current, v, options());
    } catch (e) {
      setError((e as Error).message);
      return;
    }
    viewer.current = vw;
    restoreCamera(vw.rig);
    setRig(vw.rig);
    const offStats = vw.onStats(setStats);
    // The characters' part sets (formats/partsets): the rigs load their own models once the table is in.
    void vw.content.loadParts(props.client).then((err) => {
      if (err && alive) setLoading((l) => ({ ...l, errors: [...l.errors, err] }));
    });
    if (init.selection) vw.select(init.selection);
    // Each model goes through the viewer, which asks for a frame (and outlines the selection again).
    const jobs = levelModelJobs(v, vw.content).map((j) => ({ id: j.id, add: (m: DecodedModel) => (j.add(m), vw.contentChanged()) }));
    setLoading({ done: 0, total: jobs.length, errors: [] });
    loadLevelModels(props.client, jobs, () => alive, (done, errors) => setLoading({ done, total: jobs.length, errors: [...errors] }));
    return () => {
      alive = false;
      offStats();
      setRig(null);
      vw.dispose();
      viewer.current = null;
    };
  }, [v]);

  useEffect(() => {
    viewer.current?.setOptions(options());
    writeParams(props.asset.id, {
      ll: sameSet(layers, new Set(LAYERS.filter((l) => l.dflt).map((l) => l.id))) ? '' : letters([...layers], LAYERS) || '-',
      lo: sameSet(overlays, new Set(DEFAULT_OVERLAYS)) ? '' : letters([...overlays], OVERLAYS) || '-',
      f: filter === 'n64' ? '' : filter,
      l: encodeFlag(lighting, true),
      ld: encodeFlag(drawDistance, false),
      lz: encodeFlag(zoneCulling, false),
      lp: POSES.find((x) => x.id === pose)?.key ?? '',
      lb: budget === 1500 ? '' : String(budget),
    });
  }, [layers, overlays, filter, lighting, drawDistance, zoneCulling, pose, budget, themeTick]);

  useEffect(() => {
    viewer.current?.setDaylight(daylight);
  }, [daylight, v]);

  useEffect(() => {
    viewer.current?.select(selection);
    writeParams(props.asset.id, { ls: selection ? `${selection.kind}:${selection.index}` : '' });
  }, [selection]);

  // The level clock: texture scrolls and the level's texture binds, one game frame per 1/30 s.
  useEffect(() => {
    if (!playing) return;
    const id = setInterval(() => viewer.current?.step(), 1000 / 30);
    return () => clearInterval(id);
  }, [playing]);
  usePlayPause(viewer.current?.animated ? () => setPlaying((p) => !p) : undefined);

  // Hover labels and click to select. A click is a press and release without a drag.
  useEffect(() => {
    const vw = viewer.current;
    if (!vw || !rig) return;
    const c = vw.canvas;
    let raf = 0;
    let down: { x: number; y: number } | null = null;
    const label = (e: PointerEvent) => {
      cancelAnimationFrame(raf);
      raf = requestAnimationFrame(() => {
        const t = tip.current;
        if (!t) return;
        if (rig.flying) {
          t.hidden = true;
          return;
        }
        const p = vw.pick(e.clientX, e.clientY);
        if (!p) {
          t.hidden = true;
          return;
        }
        const r = c.getBoundingClientRect();
        t.textContent = pickLabel(v, p.kind, p.index);
        t.style.left = `${Math.min(r.width - 40, e.clientX - r.left + 14)}px`;
        t.style.top = `${e.clientY - r.top + 16}px`;
        t.hidden = false;
      });
    };
    const leave = () => {
      cancelAnimationFrame(raf);
      if (tip.current) tip.current.hidden = true;
    };
    const press = (e: PointerEvent) => (down = { x: e.clientX, y: e.clientY });
    const release = (e: PointerEvent) => {
      if (!down || e.button !== 0 || rig.flying) return;
      const moved = Math.hypot(e.clientX - down.x, e.clientY - down.y) > 4;
      down = null;
      if (moved) return;
      const p = vw.pick(e.clientX, e.clientY);
      setSelection(
        p && p.kind === 'map2' && v.collision.map2
          ? { kind: 'object', index: v.collision.map2.objects[p.index] }
          : p && p.kind !== 'mesh' && p.kind !== 'map1'
            ? { kind: p.kind, index: p.index }
            : null,
      );
      if (p) setTab((t) => t);
    };
    c.addEventListener('pointermove', label);
    c.addEventListener('pointerleave', leave);
    c.addEventListener('pointerdown', press);
    c.addEventListener('pointerup', release);
    return () => {
      cancelAnimationFrame(raf);
      c.removeEventListener('pointermove', label);
      c.removeEventListener('pointerleave', leave);
      c.removeEventListener('pointerdown', press);
      c.removeEventListener('pointerup', release);
    };
  }, [rig, v]);

  const toggle = <T,>(set: Set<T>, x: T, f: (s: Set<T>) => void) => {
    const n = new Set(set);
    if (n.has(x)) n.delete(x);
    else n.add(x);
    f(n);
  };
  const choose = (p: Pick) => {
    setSelection({ kind: p.kind, index: p.index });
    viewer.current?.focus(p);
  };
  const detail = selection ? pickDetail(v, selection.kind, selection.index) : null;
  const S = v.summary;
  const counts: Partial<Record<LayerId | OverlayId, number>> = {
    objects: S.objects.drawn,
    hiddenObjects: S.objects.hidden,
    characters: v.characters.filter((c) => c.atLoad && !c.skipped).length,
    scripted: S.characters.scripted,
    parts: S.parts?.shown ?? 0,
    zones: v.zones.length,
    aim: v.aimPoints.length,
    links: v.linkGroups.length,
    spawns: v.spawnPoints.length,
    cameras: v.camPoses.length,
    cylinders: v.cylinders.length,
    paths: v.pathGraph?.nodes.length ?? 0,
    spawnPaths: v.spawnPaths.length,
    collision: (v.collision.map0?.triangles.length ?? 0) / 9,
    map1: (v.collision.map1?.triangles.length ?? 0) / 9,
    map2: v.collision.map2?.objects.length ?? 0,
    cells: v.collision.cells.length,
  };
  const name = prettyEnum(v.levelName);

  return (
    <div class="lv-wrap">
    <div class="mv lv">
      <div class="mv-stage">
        <div class="mv-bar lv-bar">
          <div class="lv-chips" role="group" aria-label="Layers">
            {LAYERS.map((l) => (
              <button key={l.id} class="btn small" aria-pressed={layers.has(l.id)} title={l.title} onClick={() => toggle(layers, l.id, setLayers)}>
                {l.label}
                {counts[l.id] !== undefined && <span class="lv-count">{counts[l.id]}</span>}
              </button>
            ))}
          </div>
          <span class="spacer" />
          {v.startCamera && (
            <button class="btn small" onClick={() => viewer.current?.startCamera()} title="The camera of spawn point 0, where the game puts it when the level starts">
              Start view
            </button>
          )}
          {viewer.current?.animated && (
            <button class="btn small" aria-pressed={playing} onClick={() => setPlaying(!playing)} title="Run the level's clock: texture scrolls and level texture binds (Space)">
              {playing ? 'Pause' : 'Play'}
            </button>
          )}
          <span class="fine lv-stat" title="Meshes drawn this frame; the rest are outside the view, past a draw distance or over the budget">
            {loading.total > loading.done ? `loading models ${loading.done}/${loading.total} · ` : ''}
            {stats.drawn.toLocaleString()} drawn{stats.budgetCut ? ` · ${stats.budgetCut} over budget` : ''}
            {stats.distanceCut ? ` · ${stats.distanceCut} past draw distance` : ''}
            {stats.zoneCut ? ` · ${stats.zoneCut} zone-culled` : ''}
          </span>
        </div>
        <div class="mv-bar lv-bar lv-overlays">
          <div class="lv-chips" role="group" aria-label="Overlays">
            {OVERLAYS.filter((o) => (counts[o.id] ?? 0) > 0).map((o) => (
              <button key={o.id} class="btn small" aria-pressed={overlays.has(o.id)} title={o.title} onClick={() => toggle(overlays, o.id, setOverlays)}>
                <span class="lv-swatch" style={{ background: hexColour(o.colour) }} />
                {o.label}
                <span class="lv-count">{counts[o.id]}</span>
              </button>
            ))}
          </div>
        </div>
        <div class="mv-canvas" ref={host}>
          {error && <div class="empty error">WebGL: {error}</div>}
          <div class="lv-tip" ref={tip} hidden role="status" />
          <Viewport3DControls rig={rig} assetId={props.asset.id} shot={(k) => viewer.current!.screenshot(k)} shotName={`level_${v.level}_${v.levelName}`} />
        </div>
      </div>
      <aside class="mv-panel">
        <div class="seg mv-tabs">
          {(['scene', 'objects', 'characters', 'markers'] as const).map((t) => (
            <button key={t} aria-pressed={tab === t} onClick={() => setTab(t)}>
              {t[0].toUpperCase() + t.slice(1)}
            </button>
          ))}
        </div>
        <div class="mv-scroll">
          {detail && (
            <section class="lv-sel" aria-label="Selection">
              <div class="lv-sel-head">
                <h4>{detail.title}</h4>
                <button class="btn small" onClick={() => selection && viewer.current?.focus(selection)} title="Move the camera to it">
                  Go to
                </button>
                <button class="btn small" aria-label="Clear the selection" onClick={() => setSelection(null)}>
                  ✕
                </button>
              </div>
              <dl class="kv lv-kv">
                {detail.rows.map(([k, x]) => (
                  <>
                    <dt>{k}</dt>
                    <dd>{x}</dd>
                  </>
                ))}
              </dl>
              {selection?.kind === 'object' && v.objects[selection.index] && !v.objects[selection.index].drawn && !layers.has('hiddenObjects') && (
                <p class="fine">
                  The game does not draw it at load.{' '}
                  <button class="btn small" onClick={() => toggle(layers, 'hiddenObjects', setLayers)}>
                    Show hidden objects
                  </button>
                </p>
              )}
              {selection?.kind === 'character' && v.characters[selection.index] && !v.characters[selection.index].atLoad && !layers.has('scripted') && (
                <p class="fine">
                  A task spawns it later.{' '}
                  <button class="btn small" onClick={() => toggle(layers, 'scripted', setLayers)}>
                    Show scripted characters
                  </button>
                </p>
              )}
              {detail.open.length > 0 && (
                <div class="btns lv-open">
                  {detail.open.map(([l, id]) => (
                    <button key={id + l} class="btn small" onClick={() => props.open(id)}>
                      {l}
                    </button>
                  ))}
                </div>
              )}
            </section>
          )}
          {tab === 'scene' && <ScenePanel v={v} name={name} open={props.open} loadErrors={loading.errors} />}
          {tab === 'scene' && (
            <>
              <h4>Display</h4>
              <div class="lv-opts">
                <div class="seg" role="group" aria-label="Texture filter">
                  {FILTERS.map((f) => (
                    <button key={f} aria-pressed={filter === f} onClick={() => setFilter(f)}>
                      {f === 'n64' ? 'N64 3-point' : f === 'bilinear' ? 'Bilinear' : 'Nearest'}
                    </button>
                  ))}
                </div>
                <button class="btn small" aria-pressed={lighting} onClick={() => setLighting(!lighting)} title="Light the vertex colours with the level's lights">
                  Lighting
                </button>
                <button
                  class="btn small"
                  aria-pressed={drawDistance}
                  onClick={() => setDrawDistance(!drawDistance)}
                  title={`The game's far plane (${v.fog?.far ?? v.header?.farPlane}), each object's draw distance and frustum test (gfx_buildDrawLists, view_testCylinderInView) and each character's cull distance (actor_updateCulling)`}
                >
                  Game draw distance
                </button>
                {v.lights.daylight && (
                  <button
                    class="btn small"
                    aria-pressed={daylight}
                    onClick={() => setDaylight(!daylight)}
                    title={`light_setDaylight at level start follows a task bit of the story: day for a new game (the default), night later. On: day; off: night.${v.lights.daylight.group !== undefined ? ` Light group ${v.lights.daylight.group} is off by day.` : ''} Not shown: ${v.lights.daylight.notPorted.join('; ')}.`}
                  >
                    Daylight
                  </button>
                )}
                {v.zoneTree && (
                  <button
                    class="btn small"
                    aria-pressed={zoneCulling}
                    onClick={() => setZoneCulling(!zoneCulling)}
                    title={`Hide what the zone tree hides from this camera (zone_isPointHiddenFromView): ${v.objects.filter((o) => o.zoneCulled && o.drawn).length} objects with effectFlags 0x100, ${v.characters.filter((c) => c.cull?.zoneCulled).length} characters with objFlags 0x800000${v.zoneTree.pvs ? '; the quadtree node bitmap of the camera\'s leaf and the frustum' : '; the frustum (this level has no node bitmap)'}`}
                  >
                    Zone culling
                  </button>
                )}
                <div class="seg" role="group" aria-label="Character pose">
                  {POSES.map((x) => (
                    <button key={x.id} aria-pressed={pose === x.id} title={x.title} onClick={() => setPose(x.id)}>
                      {x.label}
                    </button>
                  ))}
                </div>
                <label class="fine lv-budget">
                  Draw budget{' '}
                  <select value={budget} onChange={(e) => setBudget(Number((e.target as HTMLSelectElement).value))}>
                    {BUDGETS.map((b) => (
                      <option key={b} value={b}>
                        {b >= 100000 ? 'no limit' : `${b} meshes`}
                      </option>
                    ))}
                  </select>
                </label>
              </div>
            </>
          )}
          {tab === 'objects' && (
            <table class="mv-table lv-list">
              <thead>
                <tr>
                  <th>#</th>
                  <th>Model</th>
                  <th>Behaviour</th>
                  <th>Load</th>
                </tr>
              </thead>
              <tbody>
                {v.objects.map((o) => (
                  <tr key={o.index} aria-selected={selection?.kind === 'object' && selection.index === o.index} onClick={() => choose({ kind: 'object', index: o.index })}>
                    <td>{o.index}</td>
                    <td>{o.model.kind === 'object' ? `obj ${o.model.id}` : `level ${o.model.part}`}</td>
                    <td class="lv-ellip" title={o.behaviorName}>
                      {o.behaviorName || '–'}
                    </td>
                    <td class={o.drawn ? '' : 'lv-dim'} title={o.hidden ?? o.skipped}>
                      {o.skipped ? 'skipped' : o.drawn ? 'drawn' : 'hidden'}
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          )}
          {tab === 'characters' && (
            <table class="mv-table lv-list">
              <thead>
                <tr>
                  <th>#</th>
                  <th>Type</th>
                  <th>Spawn</th>
                </tr>
              </thead>
              <tbody>
                {v.characters.map((c, i) => (
                  <tr key={i} aria-selected={selection?.kind === 'character' && selection.index === i} onClick={() => choose({ kind: 'character', index: i })}>
                    <td>{c.player ? `P${c.player}` : c.base !== undefined ? `base ${c.base}` : c.record}</td>
                    <td class="lv-ellip" title={c.typeName}>
                      {prettyEnum(c.typeName)}
                    </td>
                    <td class={c.atLoad ? '' : 'lv-dim'} title={c.why}>
                      {c.skipped ? 'no model' : c.atLoad ? 'at load' : 'scripted'}
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          )}
          {tab === 'markers' && <MarkerLists v={v} choose={choose} selection={selection} />}
        </div>
      </aside>
    </div>
    </div>
  );
}

function ScenePanel(props: { v: LevelScene; name: string; open: (id: string) => void; loadErrors: string[] }) {
  const { v } = props;
  const S = v.summary;
  const h = v.header;
  return (
    <>
      <h4>{props.name}</h4>
      <dl class="kv lv-kv">
        <dt>Geometry</dt>
        <dd>
          {v.geometry ? (
            <a href="#" onClick={(e) => (e.preventDefault(), props.open(v.geometry!))}>
              {v.geometry}
            </a>
          ) : (
            'none (bank 0x04 is empty)'
          )}
          {v.geometry && (
            <span class="fine">
              {' '}
              ·{' '}
              {v.meshes.some((m) => m.drawn)
                ? `lists ${v.meshes.filter((m) => m.drawn).map((m) => m.index).join(', ')} drawn`
                : 'no list drawn'}
              {v.meshes.some((m) => m.present && !m.drawn && m.index < 2) ? ' (the intro cutscene skips lists 0 and 1)' : ''}
              {v.meshes[3].present ? ', 3 is collision only' : ''}
            </span>
          )}
        </dd>
        <dt>Objects</dt>
        <dd>
          {S.objects.drawn} drawn, {S.objects.hidden} hidden at load{S.objects.skipped ? `, ${S.objects.skipped} skipped` : ''}
        </dd>
        <dt>Characters</dt>
        <dd>
          {S.characters.atLoad} at load, {S.characters.scripted} scripted{S.characters.skipped ? `, ${S.characters.skipped} without a model` : ''}
          {v.characters.some((c) => c.player === 1) ? ' · player 1 at spawn point 0' : ''}
          {S.characters.base ? ` · ${S.characters.base} base record${S.characters.base > 1 ? 's' : ''}` : ''}
        </dd>
        {h && (
          <>
            <dt>Planes</dt>
            <dd>
              near {v.fog?.near ?? h.nearPlane}, far {v.fog?.far ?? h.farPlane}
            </dd>
            <dt>Background</dt>
            <dd>
              <span class="lv-swatch" style={{ background: rgbCss(h.background) }} /> {h.background.join(', ')}
            </dd>
          </>
        )}
        {v.sky && (
          <>
            <dt>Sky</dt>
            <dd>
              mode {v.sky.mode} <code>{v.sky.modeName}</code>
              {v.sky.mode === 4 && ` · set ${v.sky.set}`}
              <div class="fine">{v.sky.note}</div>
            </dd>
          </>
        )}
        {v.fog && (
          <>
            <dt>Fog</dt>
            <dd>
              <span class="lv-swatch" style={{ background: rgbCss(v.fog.colour) }} /> preset {v.fog.preset}, start {v.fog.start}, end {v.fog.end}
              <div class="fine">{v.fog.note}</div>
            </dd>
          </>
        )}
        <dt>Lights</dt>
        <dd>
          <span class="lv-swatch" style={{ background: rgbCss(v.lights.ambient) }} /> ambient {v.lights.ambient.join(', ')}
          <div class="fine">
            actors: ambient {v.lights.actorAmbient.join(', ')}, directional {v.lights.actorDirectional.join(', ')}
            {v.lights.from.length ? ` · ${v.lights.from.join('; ')}` : ' · light_reset defaults (no light zones)'}
          </div>
        </dd>
      </dl>
      {(Object.keys(S.objects.reasons).length > 0 || Object.keys(S.characters.reasons).length > 0) && (
        <>
          <h4>Not drawn at load</h4>
          <ul class="fine lv-reasons">
            {Object.entries(S.objects.reasons).map(([r, n]) => (
              <li key={'o' + r}>
                {n} object{n > 1 ? 's' : ''}: {r}
              </li>
            ))}
            {Object.entries(S.characters.reasons)
              .filter(([r]) => !r.startsWith('spawned at load'))
              .map(([r, n]) => (
                <li key={'c' + r}>
                  {n} character{n > 1 ? 's' : ''}: {r}
                </li>
              ))}
          </ul>
        </>
      )}
      {(v.warnings.length > 0 || props.loadErrors.length > 0) && (
        <>
          <h4>Warnings</h4>
          <ul class="fine lv-reasons">
            {[...v.warnings, ...props.loadErrors].slice(0, 30).map((w) => (
              <li key={w}>{w}</li>
            ))}
          </ul>
        </>
      )}
    </>
  );
}

function MarkerLists(props: { v: LevelScene; choose: (p: Pick) => void; selection: Pick | null }) {
  const { v } = props;
  const row = (kind: string, index: number, label: string, meta: string) => (
    <div
      class="mv-row lv-row"
      role="button"
      tabIndex={0}
      aria-selected={props.selection?.kind === kind && props.selection.index === index}
      key={kind + index}
      onClick={() => props.choose({ kind, index })}
      onKeyDown={(e) => e.key === 'Enter' && props.choose({ kind, index })}
    >
      <span class="lbl">{label}</span>
      <span class="meta">{meta}</span>
    </div>
  );
  const byType = new Map<string, number>();
  for (const z of v.zones) byType.set(z.typeName, (byType.get(z.typeName) ?? 0) + 1);
  return (
    <>
      {v.zones.length > 0 && <h4>Zones ({v.zones.length})</h4>}
      {v.zones.length > 0 && (
        <p class="fine">
          {[...byType]
            .sort((a, b) => b[1] - a[1])
            .map(([t, n]) => `${prettyEnum(t.replace(/^ZONE_TYPE_/, ''))} ${n}`)
            .join(' · ')}
        </p>
      )}
      {v.zones.map((z) => row('zone', z.index, `${z.index} · ${prettyEnum(z.typeName.replace(/^ZONE_TYPE_/, ''))}`, prettyEnum(z.areaName.replace(/^ZONE_AREA_/, ''))))}
      {v.spawnPoints.length > 0 && <h4>Spawn points ({v.spawnPoints.length})</h4>}
      {v.spawnPoints.map((s) => row('spawn', s.index, `Spawn point ${s.index}`, s.pos.join(', ')))}
      {v.camPoses.length > 0 && <h4>Camera poses ({v.camPoses.length})</h4>}
      {v.camPoses.map((c) => row('camera', c.index, `Camera pose ${c.index}`, c.pos.join(', ')))}
      {v.aimPoints.length > 0 && <h4>Aim points ({v.aimPoints.length})</h4>}
      {v.aimPoints.map((a) => row('aim', a.index, `Aim point ${a.index}`, `r ${a.radius}`))}
      {v.linkGroups.length > 0 && <h4>Link groups ({v.linkGroups.length})</h4>}
      {v.linkGroups.map((g) => row('link', g.index, `Link group ${g.index}`, `${g.members.length} members`))}
      {v.cylinders.length > 0 && <h4>Cylinders ({v.cylinders.length})</h4>}
      {v.cylinders.map((c, i) => row('cylinder', i, `Set ${c.set} cylinder ${c.index}`, c.keepOut ? 'keep-out' : `r ${c.radius}`))}
    </>
  );
}
