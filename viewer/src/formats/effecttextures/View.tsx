// The effect texture table: every gEffectTextures entry as a cell of a sheet (its first frame, scaled to fit), and a
// table of the entries with their size, format and the pool texture of each frame.

import { useMemo, useState } from 'preact/hooks';
import '../leveldata/view.css';
import { Viewport2D } from '../../ui/Viewport2D.tsx';
import { rasterToCanvas } from '../../ui/RasterViewport.tsx';
import type { ViewProps } from '../../ui/views.ts';
import { FMT_NAMES, SIZ_BITS } from '../../n64/gbi.ts';
import type { EffectTextureEntry, EffectTexturesValue } from './index.ts';

const COLS = 16;
const CELL = 72;
const BOX = 64;

const fmtName = (e: EffectTextureEntry) => (e.fmt === 5 ? 'RGBA16 + I4' : `${FMT_NAMES[e.fmt] ?? e.fmt}${SIZ_BITS[e.siz] ?? '?'}`);

export default function EffectTexturesView(props: ViewProps<EffectTexturesValue>) {
  const { entries } = props.decoded.value;
  const canvases = useMemo(() => entries.map((e) => (e.images[0] ? rasterToCanvas({ width: e.images[0].w, height: e.images[0].h, rgba: e.images[0].rgba }) : null)), [entries]);
  const [hover, setHover] = useState<number | null>(null);
  const rows = Math.ceil(entries.length / COLS);
  const at = (wx: number, wy: number) => {
    const c = Math.floor(wx / CELL);
    const r = Math.floor(wy / CELL);
    const i = r * COLS + c;
    return c >= 0 && c < COLS && r >= 0 && i < entries.length ? i : null;
  };
  const h = hover === null ? null : entries[hover];
  return (
    <div>
      <Viewport2D
        label="Effect textures, frame 0 of each entry"
        bounds={{ x0: 0, y0: 0, x1: COLS * CELL, y1: rows * CELL }}
        background="checker"
        hashKey="v"
        shotName="effect_textures"
        onHover={(p) => setHover(p ? at(p.wx, p.wy) : null)}
        draw={(g, f) => {
          f.world(g);
          g.imageSmoothingEnabled = false;
          entries.forEach((_e, i) => {
            const x0 = (i % COLS) * CELL;
            const y0 = Math.floor(i / COLS) * CELL;
            g.strokeStyle = f.css('--line');
            g.lineWidth = 1 / Math.max(1e-6, f.v.s);
            g.strokeRect(x0 + 0.5, y0 + 0.5, CELL - 1, CELL - 1);
            const cv = canvases[i];
            if (!cv) return;
            const k = Math.min(BOX / cv.width, BOX / cv.height, 4);
            const w = cv.width * k;
            const hh = cv.height * k;
            g.drawImage(cv, x0 + (CELL - w) / 2, y0 + (CELL - hh) / 2, w, hh);
          });
        }}
      >
        {h && (
          <div class="fine" style={{ position: 'absolute', left: '8px', bottom: '8px', background: 'var(--panel)', padding: '2px 6px' }}>
            {`entry ${h.index}: ${h.width}x${h.height} ${fmtName(h)}, ${h.frameCount} frame${h.frameCount === 1 ? '' : 's'}`}
          </div>
        )}
      </Viewport2D>
      <table class="ld-grid">
        <thead>
          <tr>
            <th>index</th>
            <th>size</th>
            <th>format</th>
            <th>frames</th>
            <th>pool textures</th>
          </tr>
        </thead>
        <tbody>
          {entries.map((e) => (
            <tr key={e.index}>
              <td>{e.index}</td>
              <td>{`${e.width}x${e.height}`}</td>
              <td>{fmtName(e)}</td>
              <td>{e.frameCount}</td>
              <td>
                {e.addr === 0
                  ? 'none (addr 0)'
                  : e.frames.map((id, k) =>
                      id === undefined ? (
                        <span key={k}>? </span>
                      ) : (
                        <button key={k} class="btn small" onClick={() => props.open(`tex/${id}`)}>
                          {`tex/${id}`}
                        </button>
                      ),
                    )}
              </td>
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}
