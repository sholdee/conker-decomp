// The fixed-width font: the whole 64x128 I4 texture with its 8x12 cell grid, each glyph with its
// character, and a box to try strings in (text_drawFixedString: one 8-px cell per character).

import { useMemo, useState } from 'preact/hooks';
import { RasterViewport } from '../../ui/RasterViewport.tsx';
import type { ViewProps } from '../../ui/views.ts';
import type { Raster } from '../font/render.ts';
import { RasterCanvas, themeAccent, themeInk, useThemeName } from '../font/TextCanvas.tsx';
import { FIXED, type FixedFontValue } from './index.ts';
import '../text/text.css';

function sheet(v: FixedFontValue, ink: number[], grid: number[]): Raster {
  const { width: W, height: H } = FIXED;
  const rgba = new Uint8Array(W * H * 4);
  for (let i = 0; i < W * H; i++) {
    const x = i % W;
    const y = (i / W) | 0;
    const a = v.pixels[i];
    const onGrid = x % FIXED.cellW === 0 || y % FIXED.cellH === 0;
    const c = a ? ink : grid;
    rgba.set([c[0], c[1], c[2], a ? a : onGrid ? 60 : 0], i * 4);
  }
  return { width: W, height: H, rgba };
}

/** src: src/game/Text/FixedFont/fixedfont.c:text_drawFixedString / text_findFixedGlyph (missing = glyph 80). */
function drawFixed(v: FixedFontValue, s: string, ink: number[]): Raster {
  const lines = s.split('\n');
  const W = Math.max(1, ...lines.map((l) => l.length)) * FIXED.cellW;
  const H = lines.length * FIXED.cellH;
  const rgba = new Uint8Array(W * H * 4);
  lines.forEach((line, ly) => {
    [...line].forEach((ch, i) => {
      const g = v.charset.indexOf(ch);
      if (g < 0 || g >= FIXED.count) return; // glyph 80 lies below the last cell row: blank
      const col = g % FIXED.perRow;
      const sx = col * FIXED.cellW;
      const sy = ((g - col) / FIXED.perRow) * FIXED.cellH;
      for (let y = 0; y < FIXED.cellH; y++)
        for (let x = 0; x < FIXED.cellW; x++) {
          const a = v.pixels[(sy + y) * FIXED.width + sx + x];
          if (a) rgba.set([ink[0], ink[1], ink[2], a], ((ly * FIXED.cellH + y) * W + i * FIXED.cellW + x) * 4);
        }
    });
  });
  return { width: W, height: H, rgba };
}

export default function FixedFontView(props: ViewProps<FixedFontValue>) {
  const v = props.decoded.value;
  const theme = useThemeName();
  const ink = useMemo(() => themeInk(), [theme]);
  const grid = useMemo(() => themeAccent(), [theme]);
  const [sample, setSample] = useState('the quick brown fox 0123456789\nHELLO WORLD: 42% (OK?)');
  const [cell, setCell] = useState('');
  const sheetRaster = useMemo(() => sheet(v, ink, grid), [v, ink, grid]);
  const glyphRaster = (g: FixedFontValue['glyphs'][number]): Raster => {
    const rgba = new Uint8Array(FIXED.cellW * FIXED.cellH * 4);
    for (let y = 0; y < FIXED.cellH; y++)
      for (let x = 0; x < FIXED.cellW; x++) {
        const a = v.pixels[(g.y + y) * FIXED.width + g.x + x];
        rgba.set([ink[0], ink[1], ink[2], a], (y * FIXED.cellW + x) * 4);
      }
    return { width: FIXED.cellW, height: FIXED.cellH, rgba };
  };
  return (
    <div class="tx-page">
      <div class="gl-stats">
        <span class="badge">64×128 I4</span>
        <span class="badge">{FIXED.count} cells of 8×12</span>
        <span class="badge">8 per row</span>
      </div>
      <div class="gl-sample">
        <h3 class="tx-h">Try it</h3>
        <textarea value={sample} onInput={(e) => setSample((e.target as HTMLTextAreaElement).value)} spellcheck={false} />
        <div class="tx-canvas">
          <RasterCanvas raster={drawFixed(v, sample, ink)} zoom={3} />
        </div>
        <p class="tx-note">The charset has lower-case letters and digits, a few capitals and symbols; characters it lacks draw nothing.</p>
      </div>
      <div style={{ display: 'flex', gap: '20px', flexWrap: 'wrap', alignItems: 'flex-start' }}>
        <div style={{ width: '380px', maxWidth: '100%' }}>
          <h3 class="tx-h">Texture</h3>
          <RasterViewport
            raster={sheetRaster}
            label="Fixed-width font texture, 64 by 128 texels"
            height="560px"
            hashKey="v"
            resetKey={props.asset.id}
            shotName="fixedfont"
            onTexel={(t) => {
              if (!t) return setCell('');
              const i = Math.floor(t.y / FIXED.cellH) * FIXED.perRow + Math.floor(t.x / FIXED.cellW);
              const g = v.glyphs[i];
              setCell(`texel ${t.x}, ${t.y} · cell ${i}${g ? ` · '${g.char}'` : ''}`);
            }}
          />
          <div class="fine" style={{ minHeight: '18px', marginTop: '4px' }}>
            {cell || 'Hover a cell to see its character.'}
          </div>
        </div>
        <div style={{ flex: 1, minWidth: '280px' }}>
          <h3 class="tx-h">Glyphs</h3>
          <div class="gl-grid" style={{ gridTemplateColumns: 'repeat(auto-fill, minmax(64px, 1fr))' }}>
            {v.glyphs.map((g) => (
              <div class={`gl-cell${g.reachable ? '' : ' dup'}`} key={g.index}>
                <span class="ch">{g.char === ' ' ? '␠' : g.char}</span>
                <RasterCanvas raster={glyphRaster(g)} zoom={4} />
                <span class="mt">#{g.index}</span>
              </div>
            ))}
          </div>
        </div>
      </div>
    </div>
  );
}
