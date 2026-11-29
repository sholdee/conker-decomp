// Glyph sheet of the proportional font: every glyph with its metrics, the inline icons, and a box to try
// strings in (markup such as {red} or {icon A8} is accepted).

import { useMemo, useState } from 'preact/hooks';
import type { ViewProps } from '../../ui/views.ts';
import { parseMarkup, textCodes } from '../text/codes.ts';
import type { FontValue } from './index.ts';
import type { Raster } from './render.ts';
import { RasterCanvas, TextCanvas, themeInk, useThemeName } from './TextCanvas.tsx';
import '../text/text.css';

const hex2 = (n: number) => n.toString(16).toUpperCase().padStart(2, '0');

/** One glyph with guides: the pen position (x = 0) and the advance, drawn one texel wider on each side. */
function glyphRaster(g: FontValue['glyphs'][number], ink: [number, number, number], guide: [number, number, number]): Raster {
  const W = Math.max(g.x + g.w, g.advance) + 2;
  const H = 14;
  const rgba = new Uint8Array(W * H * 4);
  const put = (x: number, y: number, c: [number, number, number], a: number) => {
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    const o = (y * W + x) * 4;
    rgba.set([c[0], c[1], c[2], a], o);
  };
  for (let y = 0; y < H; y++) {
    put(1, y, guide, 90); // pen
    put(1 + g.advance, y, guide, 90); // next pen
  }
  for (let y = 0; y < g.h; y++)
    for (let x = 0; x < g.w; x++) {
      const a = g.bitmap[y * g.w + x];
      if (a) put(1 + g.x + x, 1 + g.y + y, ink, a);
    }
  return { width: W, height: H, rgba };
}

/** An icon frame; without noCombine the game draws it in the text colour with the texture's alpha. */
function iconRaster(f: Uint8Array, w: number, h: number, tint?: number[]): Raster {
  if (!tint) return { width: w, height: h, rgba: f };
  const rgba = new Uint8Array(f);
  for (let i = 0; i < w * h; i++) rgba.set(tint, i * 4);
  return { width: w, height: h, rgba };
}

export default function FontView(props: ViewProps<FontValue>) {
  const v = props.decoded.value;
  const theme = useThemeName();
  const codes = useMemo(() => textCodes(v.version), [v.version]);
  const [sample, setSample] = useState('The quick brown fox jumps over the lazy dog.\n0123456789 {red}red{reset} {green}green{reset} {wave}wave{reset}\nPress {icon A8} or {icon A9} {icon B1} 1{icon B6} 2{icon B7}');
  const ink = useMemo(() => themeInk(), [theme]);
  const guide = useMemo(() => (theme === 'dark' ? [0xfb, 0x92, 0x3c] : [0xc2, 0x41, 0x0c]) as [number, number, number], [theme]);
  const bytes = useMemo(() => parseMarkup(sample, codes), [sample, codes]);
  const reachable = v.glyphs.filter((g) => g.reachable).length;
  return (
    <div class="tx-page">
      <div class="gl-stats">
        <span class="badge">{v.glyphs.length} glyphs</span>
        <span class="badge">{reachable} reachable</span>
        <span class="badge">line height ≥ {v.lineHeight}</span>
        <span class="badge">space advance {v.spaceAdvance}</span>
        <span class="badge">{v.icons.length} icons</span>
      </div>
      <div class="gl-sample">
        <h3 class="tx-h">Try it</h3>
        <textarea rows={4} value={sample} onInput={(e) => setSample((e.target as HTMLTextAreaElement).value)} spellcheck={false} />
        <div class="tx-canvas">
          <TextCanvas font={v} bytes={bytes} codes={codes} zoom={3} />
        </div>
        <p class="tx-note">Lower-case letters fold to the capitals (text_findGlyph). Codes: {'{red} {green} {blue} {yellow} {reset} {wave} {flash} {icon XX} {XX}'}.</p>
      </div>
      <h3 class="tx-h">Glyphs</h3>
      <div class="gl-grid">
        {v.glyphs.map((g) => (
          <div class={`gl-cell${g.reachable ? '' : ' dup'}`} key={g.index} title={g.reachable ? '' : 'an earlier charset entry has the same byte, so text_findGlyph never returns this glyph'}>
            <span class="ch">{g.byte >= 0 ? String.fromCharCode(g.byte) : '?'}</span>
            <RasterCanvas raster={glyphRaster(g, ink, guide)} zoom={4} />
            <span class="mt">
              #{g.index} · 0x{hex2(g.byte)}
              <br />
              {g.w}×{g.h} x{g.x} y{g.y} adv {g.advance}
            </span>
          </div>
        ))}
      </div>
      {v.icons.length > 0 && (
        <>
          <h3 class="tx-h">Icons (text_drawString codes)</h3>
          <div class="gl-grid">
            {v.icons.map((ic) => (
              <div class="gl-cell" key={ic.code}>
                <span class="ch">{'{icon ' + hex2(ic.code) + '}'}</span>
                <div style={{ display: 'flex', gap: '4px', flexWrap: 'wrap', justifyContent: 'center' }}>
                  {ic.frames.map((f, i) => (
                    <RasterCanvas key={i} raster={iconRaster(f, ic.w, ic.h, ic.layout.noCombine ? undefined : ink)} zoom={2} />
                  ))}
                </div>
                <span class="mt">
                  {ic.w}×{ic.h} {ic.siz === 3 ? 'RGBA32' : 'RGBA16'}
                  <br />
                  {[...new Set(ic.tex)].map((t) => (
                    <a key={t} href={`#/a/tex/${t}`} onClick={(e) => (e.preventDefault(), props.open(`tex/${t}`))}>
                      tex {t}{' '}
                    </a>
                  ))}
                </span>
              </div>
            ))}
          </div>
        </>
      )}
    </div>
  );
}
