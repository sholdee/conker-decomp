// The 3D view shared by every model format: a viewport, and a panel that lists the display lists,
// materials, textures, bones and runtime slots, with a switch per display list.

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import { RENDER_MODE_TABLES } from '../../gen/rendermodes.ts';
import { combineText, decodeCombine, decodeOtherModeH, decodeOtherModeL, FMT_NAMES, SIZ_BITS } from '../../n64/gbi.ts';
import type { DlImage, DlMaterial, TextureRef } from '../../n64/dl.ts';
import type { DecodedImage } from '../../n64/texprovider.ts';
import { ModelViewer, type ViewerOptions } from '../../render/viewer.ts';
import type { CameraRig } from '../../render/camera.ts';
import type { FilterMode } from '../../render/scene.ts';
import { currentParams, decodeFlag, decodeList, encodeFlag, encodeList, writeParams } from '../../ui/hashstate.ts';
import { effectiveTheme } from '../../ui/theme.ts';
import { restoreCamera, Viewport3DControls } from '../../ui/Viewport3D.tsx';
import type { ViewProps } from '../../ui/views.ts';
import type { DecodedModel } from './common.ts';
import { initialRuntimeState, runtimeFrame, stepRuntime, variantFor, type ModelRuntime, type RuntimeFrame, type RuntimeState } from '../../runtime/model.ts';
import { withRenderModeTable } from '../../runtime/rendermode.ts';
import { DEFAULT_LIGHTS } from '../../render/scene.ts';
import { RuntimePanel, type LightMode } from './RuntimePanel.tsx';
import { AnimList, AnimTransport, linkedAnim } from './AnimPlayer.tsx';
import { PartsPanel } from './PartsPanel.tsx';

/** The game's directional light follows the camera (light_easePlayerLight); shown from the viewer, a little above. */
const GAME_LIGHT_DIR: [number, number, number] = [0, 0.35, 1];

/** Pushes a run-time frame into the viewport: slot textures, tile offsets, colours and lights. */
function applyFrame(viewer: ModelViewer, v: DecodedModel, f: RuntimeFrame, lightMode: LightMode) {
  const rt = v.runtime!;
  for (const [i, variant] of variantFor(rt, v.mesh, f)) viewer.built.setImage(i, variant ? variant.decoded : null);
  viewer.built.setTileOffsets(f.tileOffsets);
  viewer.built.setColours(f.colours);
  viewer.setLights(
    lightMode === 'game'
      ? { ambient: f.lights.ambient, color: f.lights.directional, direction: GAME_LIGHT_DIR, points: f.lights.points }
      : rt.draw === 'level'
        ? // The level meshes' microcode has no directional term (n64/vertexlight.ts), so the preview light
          // would only dim them. A white ambient shows their vertex colours, as before they were lit.
          { ambient: [1, 1, 1], color: [0, 0, 0], direction: DEFAULT_LIGHTS.direction }
        : { ambient: DEFAULT_LIGHTS.ambient, color: DEFAULT_LIGHTS.color, direction: DEFAULT_LIGHTS.direction },
  );
  viewer.requestRender();
}

// The view options in the link (ui/hashstate.ts): f filter, l lighting, w wireframe, sk skeleton,
// hp hidden parts, sm solo material. Only values that differ from the defaults are written.
const FILTERS: FilterMode[] = ['n64', 'bilinear', 'nearest'];
const defaultHidden = (v: DecodedModel) => v.parts.filter((p) => p.hidden).map((p) => p.index);
const linkHidden = (v: DecodedModel) => new Set(decodeList(currentParams().hp) ?? defaultHidden(v));
const linkSolo = (v: DecodedModel) => {
  const n = Number(currentParams().sm);
  return Number.isInteger(n) && n >= 0 && n < v.mesh.materials.length ? n : -1;
};

const hex = (n: number, w = 0) => (n >>> 0).toString(16).toUpperCase().padStart(w, '0');

function refText(r: TextureRef): string {
  if (r.kind === 'pool') return `texture ${r.id}${r.palette ? ` (palette of ${r.palette})` : ''}`;
  if (r.kind === 'slot') return `${r.slot}${r.offset ? ` + 0x${hex(r.offset)}` : ''}`;
  return `file + 0x${hex(r.offset)}`;
}

/** Draws a decoded image on a small canvas. */
function Thumb(props: { image: DecodedImage | null; size?: number }) {
  const ref = useRef<HTMLCanvasElement>(null);
  const img = props.image;
  useEffect(() => {
    const c = ref.current;
    if (!c || !img) return;
    c.width = img.width;
    c.height = img.height;
    const data = new ImageData(new Uint8ClampedArray(img.rgba), img.width, img.height);
    c.getContext('2d')!.putImageData(data, 0, 0);
  }, [img]);
  const s = props.size ?? 40;
  if (!img) return <span class="mv-thumb mv-missing" style={{ width: `${s}px`, height: `${s}px` }} title="not available" />;
  const k = s / Math.max(img.width, img.height);
  return <canvas ref={ref} class="mv-thumb" style={{ width: `${Math.max(4, img.width * k)}px`, height: `${Math.max(4, img.height * k)}px` }} />;
}

const BLEND_P = ['pixel', 'memory', 'blend colour', 'fog colour'];
const BLEND_A = ['pixel alpha', 'fog alpha', 'shade alpha', '0'];
const BLEND_B = ['1 - A', 'memory coverage', '1', '0'];
const ZMODE = ['opaque', 'interpenetrating', 'translucent', 'decal'];

function MaterialDetail(props: { m: DlMaterial; images: DlImage[] }) {
  const { m } = props;
  const h = decodeOtherModeH(m.otherModeH);
  const l = decodeOtherModeL(m.otherModeL);
  const [c0, c1] = decodeCombine(m.combine.w0, m.combine.w1);
  const two = h.cycleType === 1;
  const cycles = two ? [c0, c1] : [c1];
  const col = (c: { r: number; g: number; b: number; a: number }) => `${c.r}, ${c.g}, ${c.b}, ${c.a}`;
  return (
    <dl class="kv mv-detail">
      <dt>Combine</dt>
      <dd>
        {cycles.map((c, i) => {
          const t = combineText(c);
          return (
            <div key={i}>
              <code>{t.rgb}</code>
              <br />
              <code>{t.alpha}</code>
            </div>
          );
        })}
        <span class="fine">
          FC{hex(m.combine.w0, 6)} {hex(m.combine.w1, 8)} · {two ? 'two cycles' : h.cycleType === 0 ? 'one cycle' : `cycle type ${h.cycleType}`}
        </span>
      </dd>
      <dt>Blender</dt>
      <dd>
        {(two ? [0, 1] : [0]).map((i) => {
          const b = l.blend[i];
          return (
            <div key={i}>
              <code>
                {BLEND_P[b.p]} × {BLEND_A[b.a]} + {BLEND_P[b.m]} × {BLEND_B[b.b]}
              </code>
            </div>
          );
        })}
        <span class="fine">
          {ZMODE[l.zMode]}
          {l.zCmp ? ', z compare' : ''}
          {l.zUpd ? ', z update' : ''}
          {l.forceBl ? ', force blend' : ''}
          {l.cvgXAlpha ? ', coverage × alpha' : ''}
          {l.alphaCvgSel ? ', alpha = coverage' : ''}
          {l.alphaCompare ? `, alpha compare ${l.alphaCompare}` : ''}
        </span>
      </dd>
      <dt>Other mode</dt>
      <dd>
        <code>
          {hex(m.otherModeH, 6)} {hex(m.otherModeL, 8)}
        </code>
        {m.renderMode >= 0 && <span class="fine"> · render mode table entry {m.renderMode}</span>}
        <br />
        <span class="fine">
          filter {['point', '1', 'bilinear (three-point)', 'average'][h.textFilt]}, palette {['none', '1', 'RGBA16', 'IA16'][h.textLut]}
          {h.textLod ? ', mip-mapped' : ''}
        </span>
      </dd>
      <dt>Geometry</dt>
      <dd>
        <code>{hex(m.geometryMode, 6)}</code>{' '}
        <span class="fine">
          {[
            m.geometryMode & 0x20000 ? 'lighting' : 'vertex colours',
            m.geometryMode & 0x40000 ? 'texture gen' : '',
            m.geometryMode & 0x10000 ? 'fog' : '',
            m.geometryMode & 0x400 ? 'cull back' : '',
            m.geometryMode & 0x200 ? 'cull front' : '',
            m.geometryMode & 0x400000 ? 'bit 0x400000' : '',
          ]
            .filter(Boolean)
            .join(', ')}
        </span>
      </dd>
      <dt>Colours</dt>
      <dd class="fine">
        prim {col(m.prim)} · env {col(m.env)} · fog {col(m.fog)} · blend {col(m.blend)}
      </dd>
      {m.texture.on &&
        m.tiles.map((t, i) => {
          const img = t.image >= 0 ? props.images[t.image] : undefined;
          const cm = (c: number) => ['wrap', 'mirror', 'clamp', 'mirror + clamp'][c];
          return (
            <>
              <dt>Tile {m.texture.tile + i}</dt>
              <dd class="fine">
                {img ? (
                  <>
                    {refText(img.ref)} · {img.tlut ? 'CI' : FMT_NAMES[t.fmt]}
                    {SIZ_BITS[t.siz]} · {img.width}×{img.height}
                    {img.tlut ? ` · palette: ${refText(img.tlut.ref)}` : ''}
                  </>
                ) : (
                  'nothing loaded'
                )}
                <br />
                s: {cm(t.cmS)}, mask {t.maskS}, shift {t.shiftS} · t: {cm(t.cmT)}, mask {t.maskT}, shift {t.shiftT} · size {t.uls / 4},{t.ult / 4} – {t.lrs / 4},{t.lrt / 4}
              </dd>
            </>
          );
        })}
    </dl>
  );
}

export default function ModelView(props: ViewProps<DecodedModel>) {
  const v = props.decoded.value;
  const host = useRef<HTMLDivElement>(null);
  const viewer = useRef<ModelViewer | null>(null);
  const [rig, setRig] = useState<CameraRig | null>(null);
  const [filter, setFilter] = useState<FilterMode>(() => (FILTERS.includes(currentParams().f as FilterMode) ? (currentParams().f as FilterMode) : 'n64'));
  const [lighting, setLighting] = useState(() => decodeFlag(currentParams().l, true));
  const [wireframe, setWireframe] = useState(() => decodeFlag(currentParams().w, false));
  const [skeleton, setSkeleton] = useState(() => decodeFlag(currentParams().sk, false));
  const [hidden, setHidden] = useState<Set<number>>(() => linkHidden(v));
  const [solo, setSolo] = useState(() => linkSolo(v));
  const [theme, setTheme] = useState(effectiveTheme());
  const [error, setError] = useState<string | null>(null);
  const [clipKey, setClipKey] = useState<string | null>(() => linkedAnim(v));
  const [tab, setTab] = useState<'parts' | 'anims' | 'materials' | 'textures' | 'bones' | 'file'>(() => (linkedAnim(v) ? 'anims' : 'parts'));
  const hasAnims = !!v.anims?.anims.length;
  const anim = useMemo(() => v.anims?.anims.find((a) => a.key === clipKey) ?? null, [v, clipKey]);
  const rt = v.runtime;
  // The run-time state, tagged with the ModelRuntime it belongs to: on the first render after the asset
  // changed, the old state must not be applied to the new model.
  const [rsBox, setRsBox] = useState<{ rt?: ModelRuntime; s?: RuntimeState }>(() => ({ rt, s: rt ? initialRuntimeState(rt) : undefined }));
  const rs = rsBox.rt === rt ? rsBox.s : undefined;
  const setRs = (s: RuntimeState | undefined) => setRsBox({ rt, s });
  const [playing, setPlaying] = useState(false);
  const [lightMode, setLightMode] = useState<LightMode>('game');
  const builtTable = useRef('');
  const frame = useMemo(() => (rt && rs ? runtimeFrame(rt, rs) : undefined), [rt, rs]);
  const animated = !!rt && (rt.scrolls.some((t) => t.kind !== 'look') || !!rt.level || !!rt.face);

  // face_showEyeParts: the lady cogs show their eye state as parts 1-6.
  const shownHidden = (): Set<number> => {
    if (frame?.eyeParts === undefined) return hidden;
    const h = new Set(hidden);
    for (let i = 1; i <= 6; i++) {
      if (frame.eyeParts & (1 << i)) h.add(i);
      else h.delete(i);
    }
    return h;
  };
  const options = (): ViewerOptions => ({
    filter,
    lighting,
    wireframe,
    skeleton,
    hiddenParts: shownHidden(),
    soloMaterial: solo,
    theme,
    // The viewport takes the page background of the theme that is showing.
    background: getComputedStyle(document.documentElement).getPropertyValue('--bg').trim() || (theme === 'dark' ? '#141311' : '#f6f5f2'),
  });

  useEffect(() => {
    const f = () => setTheme(effectiveTheme());
    const mo = new MutationObserver(f);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    const mq = matchMedia('(prefers-color-scheme: dark)');
    mq.addEventListener('change', f);
    return () => {
      mo.disconnect();
      mq.removeEventListener('change', f);
    };
  }, []);

  useEffect(() => {
    if (!host.current) return;
    const h = linkHidden(v);
    const sm = linkSolo(v);
    setHidden(h);
    setSolo(sm);
    const s0 = v.runtime ? initialRuntimeState(v.runtime) : undefined;
    setRs(s0);
    setPlaying(false);
    setClipKey(linkedAnim(v));
    builtTable.current = v.runtime?.renderModes.initial ?? '';
    try {
      viewer.current = new ModelViewer(host.current, v.mesh, v.images, v.bones, { ...options(), hiddenParts: h, soloMaterial: sm });
      restoreCamera(viewer.current.rig);
      setRig(viewer.current.rig);
      if (v.runtime && s0) applyFrame(viewer.current, v, runtimeFrame(v.runtime, s0), lightMode);
      setError(null);
    } catch (e) {
      setError((e as Error).message);
    }
    return () => {
      setRig(null);
      viewer.current?.dispose();
      viewer.current = null;
    };
  }, [v]);

  useEffect(() => {
    viewer.current?.setOptions(options());
    const dh = defaultHidden(v);
    const same = dh.length === hidden.size && dh.every((i) => hidden.has(i));
    writeParams(props.asset.id, {
      f: filter === 'n64' ? '' : filter,
      l: encodeFlag(lighting, true),
      w: encodeFlag(wireframe, false),
      sk: encodeFlag(skeleton, false),
      hp: same ? '' : encodeList(hidden) || '-',
      sm: solo < 0 ? '' : String(solo),
    });
  }, [filter, lighting, wireframe, skeleton, hidden, solo, theme, v, frame?.eyeParts]);

  // The run-time state: another render mode table rebuilds the materials; the rest is uniforms.
  useEffect(() => {
    const vw = viewer.current;
    if (!vw || !frame || !rt) return;
    if (frame.renderModeTable && frame.renderModeTable !== builtTable.current) {
      builtTable.current = frame.renderModeTable;
      vw.setMesh({ ...v.mesh, materials: withRenderModeTable(v.mesh.materials, frame.renderModeTable) }, v.images);
    }
    applyFrame(vw, v, frame, lightMode);
  }, [frame, lightMode]);

  // The clock: one game frame per 1/30 s (gFrameTicks 2).
  useEffect(() => {
    if (!playing || !rt) return;
    const id = setInterval(() => setRsBox((b) => (b.rt === rt && b.s ? { rt, s: stepRuntime(rt, b.s) } : b)), 1000 / 30);
    return () => clearInterval(id);
  }, [playing, rt]);

  const toggle = (i: number) => {
    const n = new Set(hidden);
    if (n.has(i)) n.delete(i);
    else n.add(i);
    setHidden(n);
  };

  const materialUse = useMemo(() => {
    const m = new Map<number, number>();
    for (const g of v.mesh.groups) m.set(g.material, (m.get(g.material) ?? 0) + g.indices.length / 3);
    return m;
  }, [v]);
  const poolIds = useMemo(() => {
    const ids = new Map<number, number>();
    v.mesh.images.forEach((im, i) => {
      if (im.ref.kind === 'pool' && !ids.has(im.ref.id)) ids.set(im.ref.id, i);
    });
    return ids;
  }, [v]);
  const st = v.mesh.stats;

  return (
    <div class="mv">
      <div class="mv-stage">
        <div class="mv-bar">
          <div class="seg" role="group" aria-label="Texture filter" title="Texture filter">
            {(['n64', 'bilinear', 'nearest'] as FilterMode[]).map((f) => (
              <button key={f} aria-pressed={filter === f} onClick={() => setFilter(f)}>
                {f === 'n64' ? 'N64 3-point' : f === 'bilinear' ? 'Bilinear' : 'Nearest'}
              </button>
            ))}
          </div>
          <button class="btn small" aria-pressed={lighting} onClick={() => setLighting(!lighting)} title="Light the vertices as the game's microcode does, with the lights chosen under Lights; off: the vertex colours alone">
            Lighting
          </button>
          <button class="btn small" aria-pressed={wireframe} onClick={() => setWireframe(!wireframe)}>
            Wireframe
          </button>
          {v.bones.length > 0 && (
            <button class="btn small" aria-pressed={skeleton} onClick={() => setSkeleton(!skeleton)}>
              Skeleton
            </button>
          )}
          {animated && (
            <button class="btn small" aria-pressed={playing} onClick={() => setPlaying(!playing)} title="Run the game's per-frame logic: blinking, level texture binds and scrolls">
              {playing ? 'Pause' : 'Play'}
            </button>
          )}
          <span class="spacer" />
          <span class="fine">
            {st.triangles.toLocaleString()} triangles · {v.mesh.vertexCount.toLocaleString()} vertices · {v.mesh.materials.length} materials
          </span>
        </div>
        <div class="mv-canvas" ref={host}>
          {error && <div class="empty error">WebGL: {error}</div>}
          <Viewport3DControls rig={rig} assetId={props.asset.id} shot={(k) => viewer.current!.screenshot(k)} shotName={props.asset.id.replace(/[^A-Za-z0-9._-]+/g, '_')} />
        </div>
        {(hasAnims || v.morph) && <AnimTransport v={v} anim={anim} client={props.client} assetId={props.asset.id} viewer={() => viewer.current} />}
      </div>
      <aside class="mv-panel">
        <div class="seg mv-tabs">
          {(['parts', 'anims', 'materials', 'textures', 'bones', 'file'] as const)
            .filter((t) => (t !== 'bones' || v.bones.length > 0) && (t !== 'anims' || hasAnims))
            .map((t) => (
              <button key={t} aria-pressed={tab === t} onClick={() => setTab(t)}>
                {t[0].toUpperCase() + t.slice(1)}
              </button>
            ))}
        </div>
        <div class="mv-scroll">
          {/* Always mounted: its rig draws the parts whatever tab is open. */}
          {v.kind === 'character' && props.asset.path && (
            <PartsPanel v={v} type={props.asset.path[1]} client={props.client} assetId={props.asset.id} viewer={() => viewer.current} ready={rig} open={props.open} visible={tab === 'parts'} />
          )}
          {tab === 'parts' && (
            <>
              {v.parts.map((p) => (
                <label class="mv-row" key={p.index} title={p.note}>
                  <input type="checkbox" checked={!hidden.has(p.index)} onChange={() => toggle(p.index)} />
                  <span class="lbl">{p.label}</span>
                  <span class="meta">
                    {p.triangles} tris · 0x{hex(p.offset)}
                  </span>
                </label>
              ))}
              {rt && rs && frame && <RuntimePanel rt={rt} state={rs} frame={frame} set={setRs} lightMode={lightMode} setLightMode={setLightMode} />}
              {v.mesh.slots.length > 0 && <h4>Runtime slots</h4>}
              {v.mesh.slots.map((s) => (
                <div class="mv-row mv-slot" key={s.segment + s.use} title={s.note}>
                  <span class="lbl">
                    segment {s.segment}: {s.name}
                  </span>
                  <span class={`meta${s.resolved ? '' : ' warn'}`}>
                    {s.use} · {s.uses}× · {s.resolved ? 'default shown' : 'not bound'}
                  </span>
                </div>
              ))}
              {v.renderModeTables.length > 0 && (
                <p class="fine">
                  Render modes: <code>{v.renderModeTables[0]}</code> ({RENDER_MODE_TABLES[v.renderModeTables[0]]?.length} entries) is bound to segment 8.
                  {v.renderModeTables.length > 1 && ` The game binds ${v.renderModeTables.slice(1).join(', ')} for a faded model.`}
                </p>
              )}
              {!rt && (
                <p class="fine">
                  Prim, env, fog and blend colours and the lights come from game state. Shown: neutral tint, no fog, a default light.
                </p>
              )}
            </>
          )}
          {tab === 'anims' && hasAnims && <AnimList v={v} selected={clipKey} select={setClipKey} open={props.open} />}
          {tab === 'materials' &&
            v.mesh.materials.map((m, i) => (
              <details class="mv-mat" key={i} open={solo === i}>
                <summary>
                  <Thumb image={m.texture.on && m.tiles[0].image >= 0 ? v.images[m.tiles[0].image] : null} size={28} />
                  <span class="lbl">Material {i}</span>
                  <span class="meta">{materialUse.get(i) ?? 0} tris</span>
                  <button
                    class="btn small"
                    aria-pressed={solo === i}
                    onClick={(e) => {
                      e.preventDefault();
                      setSolo(solo === i ? -1 : i);
                    }}
                  >
                    Solo
                  </button>
                </summary>
                <MaterialDetail m={m} images={v.mesh.images} />
              </details>
            ))}
          {tab === 'textures' && (
            <>
              {[...poolIds].map(([id, i]) => (
                <div class="mv-row" key={id}>
                  <Thumb image={v.images[i]} />
                  <a
                    class="lbl"
                    href="#"
                    onClick={(e) => {
                      e.preventDefault();
                      props.open(`tex/${id}`);
                    }}
                  >
                    Texture {id}
                  </a>
                  <span class="meta">
                    {v.mesh.images[i].tlut ? 'CI' : FMT_NAMES[v.mesh.images[i].fmt]}
                    {SIZ_BITS[v.mesh.images[i].siz]} {v.mesh.images[i].width}×{v.mesh.images[i].height}
                  </span>
                </div>
              ))}
              {v.textures.length > 0 && <h4>Texture table ({v.textures.length})</h4>}
              {v.textures.map((t, i) => (
                <div class="mv-row" key={i}>
                  <span class="meta">{i}</span>
                  <a
                    class="lbl"
                    href="#"
                    onClick={(e) => {
                      e.preventDefault();
                      props.open(`tex/${t.id}`);
                    }}
                  >
                    Texture {t.id}
                  </a>
                  <span class="meta">
                    {t.width}×{t.height}
                  </span>
                </div>
              ))}
            </>
          )}
          {tab === 'bones' && (
            <table class="mv-table">
              <thead>
                <tr>
                  <th>#</th>
                  <th>Parent</th>
                  <th>Matrix</th>
                  <th>Channel</th>
                  <th>Offset</th>
                </tr>
              </thead>
              <tbody>
                {v.bones.map((b) => (
                  <tr key={b.index}>
                    <td>{b.index}</td>
                    <td>{b.parent === 0xff ? '–' : b.parent}</td>
                    <td>{b.matrix}</td>
                    <td>
                      {b.channel}
                      {b.flags ? ` (flags ${b.flags})` : ''}
                    </td>
                    <td>{b.offset.map((x) => x.toFixed(2)).join(', ')}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          )}
          {tab === 'file' && (
            <>
              <dl class="kv">
                {v.fields.map((f) => (
                  <>
                    <dt title={f.note}>{f.name}</dt>
                    <dd>{f.value}</dd>
                  </>
                ))}
                <dt>Commands</dt>
                <dd>{st.commands.toLocaleString()}</dd>
                <dt>Skipped triangles</dt>
                <dd>
                  {st.degenerate} degenerate, {st.dropped} dropped
                </dd>
              </dl>
              <h4>Sections</h4>
              <table class="mv-table">
                <tbody>
                  {v.sections
                    .filter((s) => s.size)
                    .map((s) => (
                      <tr key={s.name + s.offset} title={s.note}>
                        <td>{s.name}</td>
                        <td>0x{hex(s.offset)}</td>
                        <td>{s.size.toLocaleString()} B</td>
                      </tr>
                    ))}
                </tbody>
              </table>
              <h4>Commands</h4>
              <p class="fine mono">
                {Object.entries(st.ops)
                  .sort((a, b) => b[1] - a[1])
                  .map(([k, n]) => `${k} ${n}`)
                  .join(' · ')}
              </p>
              {v.def && (
                <button class="btn small" onClick={() => props.open(v.def!)}>
                  Model definition
                </button>
              )}
            </>
          )}
        </div>
      </aside>
    </div>
  );
}
