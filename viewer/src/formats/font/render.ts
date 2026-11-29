// Lays out and rasterizes game text with the ROM's own font and icons, the way text_drawBoxText and
// text_drawString do. Pure (no DOM): returns an RGBA buffer that the UI paints on a canvas, and tests can
// check. Coordinates are in screen texels at scale 1.0 (scaleX = scaleY = 4096, gScreenScale 1).

import { CONTROL_COLORS, findGlyph, type TextCodes } from '../text/codes.ts';
import { iconLayout } from './glyphs.ts';
import type { FontValue } from './index.ts';

export type Rgb = [number, number, number];

export interface Metrics {
  width: number;
  height: number;
  depth: number;
}

/** src: src/game/Text/FontDraw/fontdraw.c:text_measureString (one string; '\n' ends a line). */
export function measure(font: FontValue, b: number[], codes: TextCodes): Metrics {
  let width = 0;
  let height = 0;
  let depth = 0;
  let maxWidth = 0;
  let lineHeight = 0;
  if (b.length === 0) height += 12;
  for (let i = 0; i < b.length; i++) {
    if (b[i] === codes.escape) {
      i++; // the escape and its argument byte
      continue;
    }
    const c = findGlyph(b[i], font.charset);
    if (c === 0x60) {
      width += font.spaceAdvance;
      lineHeight = Math.max(lineHeight, 12);
    } else if (c > 0xa0 && c < 0xa8) {
      // control code: no size
    } else if (c >= 0xa8 && c < 0x100) {
      const l = iconLayout(c);
      width += Math.trunc(l.w * l.scale);
      const iconHeight = Math.trunc(Math.trunc(l.h * l.scale) - l.yOffset) + 1;
      lineHeight = Math.max(lineHeight, iconHeight);
      depth = Math.max(depth, Math.trunc(l.yOffset));
    } else if (b[i] === 0x0a) {
      maxWidth = Math.max(maxWidth, width);
      width = 0;
      lineHeight = Math.max(lineHeight, 12);
      height += lineHeight;
      lineHeight = 0;
    } else {
      const g = font.glyphs[c];
      if (g) {
        width += g.w + g.x - 1;
        lineHeight = Math.max(lineHeight, g.h + g.y);
      }
    }
  }
  return { width: Math.max(width, maxWidth), height: height + lineHeight, depth };
}

export interface RenderOptions {
  codes: TextCodes;
  /** Text colour (the primitive colour the caller passes to text_drawString). */
  ink: Rgb;
  /** Centre each line (TEXTBOX_CENTERED). */
  center?: boolean;
  /** gTextAnimClock (icon frames) and gTextWavePhase. */
  clock?: number;
  wavePhase?: number;
  /** Padding around the text, in texels. */
  pad?: number;
}

export interface Raster {
  width: number;
  height: number;
  rgba: Uint8Array;
}

interface Painter {
  /** Blends one texel (straight alpha) at integer (x, y). */
  put(x: number, y: number, r: number, g: number, b: number, a: number): void;
}

function painter(w: number, h: number, rgba: Uint8Array): Painter {
  return {
    put(x, y, r, g, b, a) {
      if (a <= 0 || x < 0 || y < 0 || x >= w || y >= h) return;
      const o = (y * w + x) * 4;
      const da = rgba[o + 3] / 255;
      const sa = a / 255;
      const oa = sa + da * (1 - sa);
      const mix = (s: number, d: number) => (oa ? (s * sa + d * da * (1 - sa)) / oa : 0);
      rgba[o] = mix(r, rgba[o]);
      rgba[o + 1] = mix(g, rgba[o + 1]);
      rgba[o + 2] = mix(b, rgba[o + 2]);
      rgba[o + 3] = oa * 255;
    },
  };
}

/** Lines of a page as text_drawBoxText splits them (leading '\n's skipped). */
export function linesOf(b: number[]): number[][] {
  let i = 0;
  while (b[i] === 0x0a) i++;
  const out: number[][] = [[]];
  for (; i < b.length; i++) {
    if (b[i] === 0x0a) out.push([]);
    else out[out.length - 1].push(b[i]);
  }
  return out;
}

/**
 * Draws one line at (x, y) like text_drawString (src: src/game/Text/FontDraw/fontdraw.c), into `p` when
 * given, and returns the pen position after it.
 */
function drawLine(font: FontValue, b: number[], x: number, y: number, o: RenderOptions, p?: Painter): number {
  let [r, g, bl] = o.ink;
  let waveOn = false;
  let phase = 0;
  let wave = 0;
  let c = 0;
  for (let i = 0; i < b.length; i++) {
    if (waveOn) {
      const ang = ((o.wavePhase ?? 0) + phase) & 0xff;
      wave = (Math.cos(ang * 0.02454369329) + 1) * 1.5;
      phase = (phase + 0x4e) & 0xff;
    }
    if (b[i] === o.codes.escape) {
      // Follows text_measureString (skip the escape and its argument). text_drawString instead repeats
      // the previous byte's effect and then draws the argument (see text/codes.ts); no ROM uses 0xBC.
      i++;
      continue;
    }
    c = findGlyph(b[i], font.charset);
    if (c === 0x60) {
      x += font.spaceAdvance;
    } else if (c >= 0xa1 && c < 0xa8) {
      if (c in CONTROL_COLORS) {
        const col = CONTROL_COLORS[c];
        [r, g, bl] = col ?? o.ink;
        if (!col) waveOn = false;
      } else if (c === 0xa7) waveOn = true;
      // 0xA6 (flashing) changes only the alpha over time; a still frame shows it at full alpha.
    } else if (c >= 0xa8 && c < 0x100) {
      const l = iconLayout(c);
      const dx = (l.w >> 1) * l.scale;
      const dy = (l.h >> 1) * l.scale;
      x += dx;
      const cy = y + dy - (l.yOffset + (waveOn ? wave : 0));
      const icon = font.icons.find((ic) => ic.code === c);
      if (p) {
        const frames = icon?.frames ?? [];
        const f = frames.length ? frames[icon!.anim ? Math.floor(((o.clock ?? 0) >> icon!.anim.shift) % icon!.anim.mod) % frames.length : 0] : undefined;
        const tw = icon ? icon.w : l.w;
        const th = icon ? icon.h : l.h;
        const sw = Math.max(1, Math.round(tw * l.scale));
        const sh = Math.max(1, Math.round(th * l.scale));
        const x0 = Math.round(x - sw / 2);
        const y0 = Math.round(cy - sh / 2);
        for (let yy = 0; yy < sh; yy++)
          for (let xx = 0; xx < sw; xx++) {
            if (f) {
              const si = (Math.min(th - 1, Math.floor(yy / l.scale)) * tw + Math.min(tw - 1, Math.floor(xx / l.scale))) * 4;
              // Without noCombine the icon takes the text colour and only the texture's alpha.
              if (l.noCombine) p.put(x0 + xx, y0 + yy, f[si], f[si + 1], f[si + 2], f[si + 3]);
              else p.put(x0 + xx, y0 + yy, r, g, bl, f[si + 3]);
            } else if (xx === 0 || yy === 0 || xx === sw - 1 || yy === sh - 1) {
              p.put(x0 + xx, y0 + yy, r, g, bl, 160); // no texture: an outline of the layout box
            }
          }
      }
      x += dx * 0.5;
    } else {
      const gl = font.glyphs[c];
      if (!gl) continue;
      x += gl.x;
      const gy = Math.trunc(y + gl.y - (waveOn ? wave : 0));
      if (p) {
        const gx = Math.trunc(x);
        for (let yy = 0; yy < gl.h; yy++)
          for (let xx = 0; xx < gl.w; xx++) {
            const a = gl.bitmap[yy * gl.w + xx];
            if (a) p.put(gx + xx, gy + yy, r, g, bl, a);
          }
      }
      x += gl.w - 1;
    }
  }
  return x;
}

/** Renders one page (lines separated by '\n') as text_drawBoxText lays it out. */
export function renderPage(font: FontValue, b: number[], o: RenderOptions): Raster {
  const pad = o.pad ?? 2;
  const lines = linesOf(b).map((l) => ({ bytes: l, m: measure(font, l, o.codes) }));
  const maxW = Math.max(1, ...lines.map((l) => l.m.width));
  // y of each line: src: src/game/Text/TextBox/textbox.c:text_drawBoxText (y += height before every line
  // but the first, then y += depth after each).
  let y = 0;
  const ys: number[] = [];
  lines.forEach((l, i) => {
    if (i) y += l.m.height;
    ys.push(y);
    y += l.m.depth;
  });
  // Icons reach up to their yOffset above the line top; leave room for them.
  const top = Math.ceil(Math.max(0, ...lines.map((l) => l.m.depth))) + 2;
  const last = lines[lines.length - 1];
  const width = Math.ceil(maxW) + pad * 2 + 2;
  const height = Math.ceil(ys[ys.length - 1] + Math.max(last.m.height, 12)) + top + pad * 2;
  const rgba = new Uint8Array(width * height * 4);
  const p = painter(width, height, rgba);
  lines.forEach((l, i) => {
    const offset = o.center ? Math.max(0, (maxW >> 1) - (l.m.width >> 1) - 1) : 0;
    drawLine(font, l.bytes, pad + offset + 1, pad + top + ys[i], o, p);
  });
  return { width, height, rgba };
}
