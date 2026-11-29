// UI side of the text renderer: paints render.ts output on a canvas at an integer zoom, in the current
// theme's text colour (or the game's own colours). Also the shared font loader for the text views.

import { useEffect, useRef, useState } from 'preact/hooks';
import type { Client } from '../../ui/client.ts';
import { effectiveTheme } from '../../ui/theme.ts';
import type { TextCodes } from '../text/codes.ts';
import type { FontValue } from './index.ts';
import { renderPage, type Raster, type Rgb } from './render.ts';

const fonts = new WeakMap<Client, Promise<FontValue>>();

/** The ROM's proportional font (decoded once per client). */
export function useFont(client: Client): { font: FontValue | null; error: string | null } {
  const [font, setFont] = useState<FontValue | null>(null);
  const [error, setError] = useState<string | null>(null);
  useEffect(() => {
    let p = fonts.get(client);
    if (!p) {
      p = client.decode('fixed/font').then((d) => d.value as FontValue);
      fonts.set(client, p);
    }
    let live = true;
    p.then((f) => live && setFont(f)).catch((e) => live && setError((e as Error).message));
    return () => {
      live = false;
    };
  }, [client]);
  return { font, error };
}

/** Re-renders when the theme changes (system preference or the app's own switch). */
export function useThemeName(): 'light' | 'dark' {
  const [t, setT] = useState(effectiveTheme());
  useEffect(() => {
    const f = () => setT(effectiveTheme());
    const mq = matchMedia('(prefers-color-scheme: dark)');
    mq.addEventListener('change', f);
    const mo = new MutationObserver(f);
    mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
    return () => {
      mq.removeEventListener('change', f);
      mo.disconnect();
    };
  }, []);
  return t;
}

/** A '#rrggbb' CSS variable of the current theme as RGB, or `fallback` when it is not in that form. */
function themeVar(name: string, fallback: Rgb): Rgb {
  const s = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
  const m = /^#([0-9a-f]{6})$/i.exec(s);
  if (!m) return fallback;
  const n = parseInt(m[1], 16);
  return [n >> 16, (n >> 8) & 255, n & 255];
}

/** The --text colour of the current theme as RGB. */
export const themeInk = (): Rgb => themeVar('--text', effectiveTheme() === 'dark' ? [0xec, 0xe8, 0xe1] : [0x1d, 0x1b, 0x18]);

/** The --accent colour of the current theme as RGB (guides and grids on the canvases). */
export const themeAccent = (): Rgb => themeVar('--accent', effectiveTheme() === 'dark' ? [0xfb, 0x92, 0x3c] : [0xc2, 0x41, 0x0c]);

/** Paints a raster on a canvas, scaled by `zoom` with no smoothing. */
export function RasterCanvas(props: { raster: Raster; zoom: number; bg?: string; title?: string }) {
  const ref = useRef<HTMLCanvasElement>(null);
  const { raster, zoom } = props;
  useEffect(() => {
    const cv = ref.current;
    if (!cv) return;
    cv.width = raster.width * zoom;
    cv.height = raster.height * zoom;
    const ctx = cv.getContext('2d')!;
    const off = new OffscreenCanvas(raster.width, raster.height);
    off.getContext('2d')!.putImageData(new ImageData(new Uint8ClampedArray(raster.rgba), raster.width, raster.height), 0, 0);
    ctx.imageSmoothingEnabled = false;
    ctx.clearRect(0, 0, cv.width, cv.height);
    if (props.bg) {
      ctx.fillStyle = props.bg;
      ctx.fillRect(0, 0, cv.width, cv.height);
    }
    ctx.drawImage(off, 0, 0, cv.width, cv.height);
  }, [raster, zoom, props.bg]);
  return (
    <canvas
      ref={ref}
      title={props.title}
      // With a title it is a picture; without one it repeats text that is shown next to it as text.
      role={props.title ? 'img' : undefined}
      aria-label={props.title}
      aria-hidden={props.title ? undefined : 'true'}
      style={{ width: `${raster.width * zoom}px`, height: `${raster.height * zoom}px`, imageRendering: 'pixelated', display: 'block', maxWidth: '100%' }}
    />
  );
}

/** One page of game text drawn with the ROM's font. */
export function TextCanvas(props: {
  font: FontValue;
  bytes: number[];
  codes: TextCodes;
  zoom?: number;
  center?: boolean;
  /** Game colours: draw `ink` on `bg` instead of the theme's text colour on nothing. */
  ink?: Rgb;
  bg?: string;
  clock?: number;
}) {
  const theme = useThemeName();
  const ink = props.ink ?? themeInk();
  const [raster, setRaster] = useState<Raster | null>(null);
  useEffect(() => {
    setRaster(renderPage(props.font, props.bytes, { codes: props.codes, ink, center: props.center, clock: props.clock }));
  },[props.font, props.bytes, props.codes, props.center, props.clock, theme, ink.join()]);
  return raster ? <RasterCanvas raster={raster} zoom={props.zoom ?? 2} bg={props.bg} /> : null;
}
