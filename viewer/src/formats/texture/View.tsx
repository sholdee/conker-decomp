// Views for the texture formats: the pool texture (with format overrides), the particle sprite frames and the
// HUD image-panel id list. Decoding happens in the worker; an override re-decodes the bytes here (small).

import { useEffect, useMemo, useRef, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { FMT, FMT_NAMES, SIZ, SIZ_BITS, paletteBytes, validFormat } from '../../n64/texels.ts';
import type { Image } from './decode.ts';
import { decodeTexture } from './decode.ts';
import type { HudImageIdsValue, ParticleValue, TextureValue } from './index.ts';
import { describeInfo, frameBytes, paddedRow, type TexInfo } from './texinfo.ts';

const ZOOMS = [1, 2, 3, 4, 6, 8];
const ZKEY = 'conker-explorer.texzoom';

/** Checkerboard behind transparent pixels, from theme colours. */
const checker = (cell: number): Record<string, string> => ({
  backgroundColor: 'var(--panel)',
  backgroundImage: 'conic-gradient(var(--panel-2) 25%, transparent 0 50%, var(--panel-2) 0 75%, transparent 0)',
  backgroundSize: `${cell * 2}px ${cell * 2}px`,
});

/** An RGBA8 image on a canvas, scaled with nearest-neighbour sampling. */
export function ImageCanvas(props: { img: Image; zoom: number; title?: string; onClick?: () => void; selected?: boolean }) {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const c = ref.current;
    if (!c) return;
    c.width = props.img.w;
    c.height = props.img.h;
    const ctx = c.getContext('2d');
    if (!ctx || !props.img.w || !props.img.h) return;
    const data = new ImageData(new Uint8ClampedArray(props.img.rgba.buffer, props.img.rgba.byteOffset, props.img.w * props.img.h * 4).slice(), props.img.w, props.img.h);
    ctx.putImageData(data, 0, 0);
  }, [props.img]);
  return (
    <canvas
      ref={ref}
      title={props.title}
      onClick={props.onClick}
      style={{
        width: `${props.img.w * props.zoom}px`,
        height: `${props.img.h * props.zoom}px`,
        imageRendering: 'pixelated',
        display: 'block',
        cursor: props.onClick ? 'pointer' : undefined,
        outline: props.selected ? '2px solid var(--accent)' : '1px solid var(--line)',
        ...checker(Math.max(4, props.zoom * 4)),
      }}
    />
  );
}

function useZoom(): [number, (z: number) => void] {
  const [z, setZ] = useState(() => {
    try {
      return Number(localStorage.getItem(ZKEY)) || 4;
    } catch {
      return 4;
    }
  });
  const set = (v: number) => {
    setZ(v);
    try {
      localStorage.setItem(ZKEY, String(v));
    } catch {
      /* private mode */
    }
  };
  return [z, set];
}

function ZoomControl(props: { zoom: number; setZoom: (z: number) => void }) {
  return (
    <div class="seg" role="group" aria-label="Zoom">
      {ZOOMS.map((z) => (
        <button key={z} aria-pressed={props.zoom === z} onClick={() => props.setZoom(z)}>
          {z}x
        </button>
      ))}
    </div>
  );
}

function PaletteSwatch(props: { palette: Uint8Array }) {
  const n = props.palette.length / 4;
  const cols = n > 16 ? 32 : 16;
  const cells = [];
  for (let i = 0; i < n; i++) {
    const [r, g, b, a] = props.palette.subarray(i * 4, i * 4 + 4);
    cells.push(
      <div
        key={i}
        title={`${i}: rgba(${r}, ${g}, ${b}, ${a})`}
        style={{ width: '14px', height: '14px', ...checker(4), boxShadow: `inset 0 0 0 20px rgba(${r},${g},${b},${a / 255})` }}
      />,
    );
  }
  return <div style={{ display: 'grid', gridTemplateColumns: `repeat(${cols}, 14px)`, gap: '1px', background: 'var(--line)', width: 'fit-content', border: '1px solid var(--line)' }}>{cells}</div>;
}

const section = { padding: '12px 16px', borderBottom: '1px solid var(--line)' };
const row = { display: 'flex', flexWrap: 'wrap', gap: '10px', alignItems: 'center' } as const;

// ---- pool texture ----------------------------------------------------------------------------------

const FORMAT_CHOICES: { label: string; fmt: number; siz: number; layout?: 'colour+i4' }[] = [
  { label: 'RGBA16', fmt: FMT.RGBA, siz: SIZ.b16 },
  { label: 'RGBA32', fmt: FMT.RGBA, siz: SIZ.b32 },
  { label: 'CI4', fmt: FMT.CI, siz: SIZ.b4 },
  { label: 'CI8', fmt: FMT.CI, siz: SIZ.b8 },
  { label: 'IA4', fmt: FMT.IA, siz: SIZ.b4 },
  { label: 'IA8', fmt: FMT.IA, siz: SIZ.b8 },
  { label: 'IA16', fmt: FMT.IA, siz: SIZ.b16 },
  { label: 'I4', fmt: FMT.I, siz: SIZ.b4 },
  { label: 'I8', fmt: FMT.I, siz: SIZ.b8 },
  { label: 'RGBA16+I4', fmt: FMT.RGBA, siz: SIZ.b16, layout: 'colour+i4' },
];

const choiceOf = (i: TexInfo) => FORMAT_CHOICES.findIndex((c) => c.fmt === i.fmt && c.siz === i.siz && (c.layout ?? 'plain') === i.layout);

/** Height that fills the file for a format and width (no mips, one frame). */
function fillHeight(size: number, c: (typeof FORMAT_CHOICES)[number], w: number): number {
  if (c.layout === 'colour+i4') return Math.max(1, Math.floor(size / (w * 2.5)));
  const pal = paletteBytes(c.fmt, c.siz);
  return Math.max(1, Math.floor((size - pal) / paddedRow(c.siz, w)));
}

function TextureView(props: ViewProps<TextureValue>) {
  const v = props.decoded.value;
  const [zoom, setZoom] = useZoom();
  const [frame, setFrame] = useState(0);
  const [override, setOverride] = useState<TexInfo | null>(null);
  const [bytes, setBytes] = useState<Uint8Array | null>(null);
  const [showEvidence, setShowEvidence] = useState(false);

  useEffect(() => {
    setOverride(null);
    setFrame(0);
    setBytes(null);
  }, [props.asset.id]);
  useEffect(() => {
    if (override && !bytes) props.client.bytes(props.asset.id, 'unpacked', 0, v.size).then(setBytes);
  }, [override, bytes]);

  const shown = useMemo(() => {
    if (!override || !bytes) return { frames: v.frames, mips: v.mips, palette: v.palette, info: v.info, used: v.used };
    const d = decodeTexture(bytes, override);
    return { ...d, info: override };
  }, [override, bytes, v]);
  const info = shown.info;
  const img = shown.frames[Math.min(frame, shown.frames.length - 1)];
  const choice = choiceOf(info);
  const apply = (p: Partial<TexInfo>) => {
    const next = { ...info, ...p };
    next.stride = paddedRow(next.siz, next.w);
    if (next.fmt === FMT.CI && !next.tlut) next.tlut = 'rgba16';
    setOverride(next);
  };
  const setChoice = (i: number) => {
    const c = FORMAT_CHOICES[i];
    const base = { fmt: c.fmt, siz: c.siz, layout: c.layout ?? ('plain' as const), mips: 1, frames: 1 };
    apply({ ...base, h: fillHeight(v.size, c, info.w) });
  };
  const fits = frameBytes(info) * info.frames + (info.layout === 'plain' ? paletteBytes(info.fmt, info.siz) : 0);

  return (
    <div>
      <div style={{ ...section, ...row }}>
        <strong>{describeInfo(info)}</strong>
        {override ? (
          <span class="badge warn">override</span>
        ) : v.guess ? (
          <span class="badge warn" title="No use found in the game fits this file; not counted as covered">guessed</span>
        ) : v.conflict ? (
          <span class="badge warn" title={v.conflict}>conflicting evidence</span>
        ) : (
          <span class="badge">from the game</span>
        )}
        <span class="fine">
          {v.size.toLocaleString()} bytes{fits !== v.size ? ` · reading uses ${fits.toLocaleString()}` : ''}
          {info.interleaved ? ' · odd rows TMEM-interleaved' : ''}
        </span>
        <span class="spacer" />
        <ZoomControl zoom={zoom} setZoom={setZoom} />
      </div>
      <div style={{ ...section, display: 'flex', gap: '16px', alignItems: 'flex-start', flexWrap: 'wrap' }}>
        {img && <ImageCanvas img={img} zoom={zoom} title={`${img.w}x${img.h}`} />}
        {shown.mips.length > 0 && (
          <div style={{ display: 'flex', gap: '8px', alignItems: 'flex-end' }} title="Mip levels">
            {shown.mips.map((m, i) => (
              <ImageCanvas key={i} img={m} zoom={zoom} title={`mip ${i + 1}: ${m.w}x${m.h}`} />
            ))}
          </div>
        )}
      </div>
      {shown.frames.length > 1 && (
        <div style={{ ...section }}>
          <div class="fine" style={{ marginBottom: '6px' }}>
            Frames ({shown.frames.length})
          </div>
          <div style={{ display: 'flex', gap: '6px', flexWrap: 'wrap' }}>
            {shown.frames.map((f, i) => (
              <ImageCanvas key={i} img={f} zoom={Math.max(1, Math.min(2, zoom))} selected={i === frame} onClick={() => setFrame(i)} title={`frame ${i}`} />
            ))}
          </div>
        </div>
      )}
      {shown.palette && (
        <div style={section}>
          <div class="fine" style={{ marginBottom: '6px' }}>
            Palette ({shown.palette.length / 4} colours, {info.tlut === 'ia16' ? 'IA16' : 'RGBA16'}, the last {paletteBytes(info.fmt, info.siz)} bytes of the file)
          </div>
          <PaletteSwatch palette={shown.palette} />
        </div>
      )}
      <div style={{ ...section, ...row }}>
        <label class="fine">
          Format{' '}
          <select value={choice} onChange={(e) => setChoice(Number((e.currentTarget as HTMLSelectElement).value))}>
            {choice < 0 && <option value={-1}>{FMT_NAMES[info.fmt]}{SIZ_BITS[info.siz]}</option>}
            {FORMAT_CHOICES.map((c, i) => (
              <option key={c.label} value={i} disabled={!validFormat(c.fmt, c.siz)}>
                {c.label}
              </option>
            ))}
          </select>
        </label>
        <label class="fine">
          Width{' '}
          <input
            type="number"
            min={1}
            max={1024}
            value={info.w}
            style={{ width: '70px' }}
            onChange={(e) => {
              const w = Math.max(1, Number((e.currentTarget as HTMLInputElement).value) || 1);
              apply({ w, h: fillHeight(v.size, FORMAT_CHOICES[Math.max(0, choice)], w), mips: 1 });
            }}
          />
        </label>
        <label class="fine">
          Height{' '}
          <input
            type="number"
            min={1}
            max={2048}
            value={info.h}
            style={{ width: '70px' }}
            onChange={(e) => apply({ h: Math.max(1, Number((e.currentTarget as HTMLInputElement).value) || 1) })}
          />
        </label>
        <label class="fine">
          Mips{' '}
          <input
            type="number"
            min={1}
            max={11}
            value={info.mips}
            style={{ width: '56px' }}
            onChange={(e) => apply({ mips: Math.max(1, Math.min(11, Number((e.currentTarget as HTMLInputElement).value) || 1)) })}
          />
        </label>
        <label class="fine">
          <input type="checkbox" checked={info.interleaved} onChange={(e) => apply({ interleaved: (e.currentTarget as HTMLInputElement).checked })} /> Interleaved rows
        </label>
        {info.fmt === FMT.CI && (
          <div class="seg" role="group" aria-label="Palette format">
            <button aria-pressed={info.tlut !== 'ia16'} onClick={() => apply({ tlut: 'rgba16' })}>
              RGBA16 palette
            </button>
            <button aria-pressed={info.tlut === 'ia16'} onClick={() => apply({ tlut: 'ia16' })}>
              IA16 palette
            </button>
          </div>
        )}
        {override && (
          <button class="btn small" onClick={() => setOverride(null)}>
            Reset
          </button>
        )}
      </div>
      {v.candidates && (
        <div style={section}>
          <div class="fine" style={{ marginBottom: '6px' }}>
            Readings that fit the size (lower noise is likelier)
          </div>
          <div class="btns">
            {v.candidates.map((c, i) => (
              <button
                key={i}
                class="btn small"
                aria-pressed={describeInfo(info) === c.summary}
                title={c.why}
                onClick={() => setOverride(c.info)}
              >
                {c.summary} · {Number.isFinite(c.score) ? c.score.toFixed(2) : 'flat'}
              </button>
            ))}
          </div>
        </div>
      )}
      <div style={section}>
        <button class="btn small" aria-pressed={showEvidence} onClick={() => setShowEvidence(!showEvidence)}>
          Evidence ({v.evidence.length})
        </button>
        {showEvidence && (
          <ul class="fine" style={{ margin: '8px 0 0', paddingLeft: '18px' }}>
            {v.evidence.length === 0 && <li>No use of this texture was found.</li>}
            {v.evidence.map((e) => (
              <li key={e}>
                <code>{e}</code>
              </li>
            ))}
            {v.notes.map((n) => (
              <li key={n}>{n}</li>
            ))}
          </ul>
        )}
      </div>
    </div>
  );
}

// ---- particle sprite --------------------------------------------------------------------------------

function ParticleView(props: ViewProps<ParticleValue>) {
  const v = props.decoded.value;
  const [zoom, setZoom] = useZoom();
  const [frame, setFrame] = useState(0);
  const [playing, setPlaying] = useState(false);
  useEffect(() => setFrame(0), [props.asset.id]);
  useEffect(() => {
    if (!playing || v.frames.length < 2) return;
    const t = setInterval(() => setFrame((f) => (f + 1) % v.frames.length), 120);
    return () => clearInterval(t);
  }, [playing, v.frames.length]);
  const img = v.frames[Math.min(frame, v.frames.length - 1)];
  return (
    <div>
      <div style={{ ...section, ...row }}>
        <strong>{v.summary}</strong>
        <span class="badge">gParticleTexInfos[{v.id}]</span>
        <span class="fine">
          flags 0x{v.info.flags.toString(16)} · scale {v.info.scaleX}, {v.info.scaleY} · frame {v.info.frameSize} bytes
        </span>
        <span class="spacer" />
        {v.frames.length > 1 && (
          <button class="btn small" aria-pressed={playing} onClick={() => setPlaying(!playing)}>
            {playing ? 'Pause' : 'Play'}
          </button>
        )}
        <ZoomControl zoom={zoom} setZoom={setZoom} />
      </div>
      <div style={section}>{img && <ImageCanvas img={img} zoom={zoom} />}</div>
      {v.frames.length > 1 && (
        <div style={section}>
          <div class="fine" style={{ marginBottom: '6px' }}>
            Frames ({v.frames.length})
          </div>
          <div style={{ display: 'flex', gap: '6px', flexWrap: 'wrap' }}>
            {v.frames.map((f, i) => (
              <ImageCanvas key={i} img={f} zoom={2} selected={i === frame} onClick={() => setFrame(i)} title={`frame ${i}`} />
            ))}
          </div>
        </div>
      )}
    </div>
  );
}

// ---- HUD image panel ids ----------------------------------------------------------------------------

function Thumb(props: { id: string; client: ViewProps['client']; open: (id: string) => void }) {
  const [img, setImg] = useState<Image | null>(null);
  useEffect(() => {
    let live = true;
    props.client
      .decode(props.id)
      .then((d) => live && setImg((d.value as TextureValue).frames[0] ?? null))
      .catch(() => {});
    return () => {
      live = false;
    };
  }, [props.id]);
  return (
    <button class="btn small" style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '4px', padding: '6px' }} onClick={() => props.open(props.id)}>
      {img ? <ImageCanvas img={img} zoom={1} /> : <div style={{ width: '64px', height: '22px' }} />}
      <code>{props.id}</code>
    </button>
  );
}

function HudIdsView(props: ViewProps<HudImageIdsValue>) {
  const ids = props.decoded.value.ids;
  return (
    <div>
      <div style={{ ...section, ...row }}>
        <strong>{ids.length} images</strong>
        <span class="fine">hud_drawImagePanel(index) shows texture ids[index]</span>
      </div>
      <div style={{ ...section, display: 'flex', flexWrap: 'wrap', gap: '8px' }}>
        {ids.map((id, i) => (
          <div key={i} title={`index ${i}`}>
            {id === 0 ? (
              <div class="btn small" style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', gap: '4px', padding: '6px', cursor: 'default', color: 'var(--muted)' }}>
                <div style={{ width: '64px', height: '22px', display: 'grid', placeItems: 'center' }}>none</div>
                <code>{i}</code>
              </div>
            ) : (
              <Thumb id={`tex/${id}`} client={props.client} open={props.open} />
            )}
          </div>
        ))}
      </div>
    </div>
  );
}

export default function View(props: ViewProps<any>) {
  if (props.asset.format === 'particle-texture') return <ParticleView {...props} />;
  if (props.asset.format === 'hud-image-ids') return <HudIdsView {...props} />;
  return <TextureView {...props} />;
}
