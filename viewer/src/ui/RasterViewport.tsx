// A raster (RGBA8 image) in the shared 2D viewport: the common case of Viewport2D for pixel art
// (glyph sheets, font textures). The texture view draws its own layout (image and mips) instead.

import { useMemo } from 'preact/hooks';
import { Viewport2D, type PointerInfo, type Viewport2DProps } from './Viewport2D.tsx';

export interface RasterLike {
  width: number;
  height: number;
  rgba: Uint8Array | Uint8ClampedArray;
}

/** A raster as a canvas that drawImage can scale. */
export function rasterToCanvas(r: RasterLike): HTMLCanvasElement {
  const c = document.createElement('canvas');
  c.width = Math.max(1, r.width);
  c.height = Math.max(1, r.height);
  if (r.width && r.height) {
    const px = new Uint8ClampedArray(r.width * r.height * 4);
    px.set(r.rgba.subarray(0, px.length));
    c.getContext('2d')!.putImageData(new ImageData(px, r.width, r.height), 0, 0);
  }
  return c;
}

export function RasterViewport(
  p: Omit<Viewport2DProps, 'bounds' | 'draw' | 'pixelArt' | 'onHover'> & {
    raster: RasterLike;
    /** Called with the texel under the pointer (or null). */
    onTexel?: (t: { x: number; y: number; p: PointerInfo } | null) => void;
  },
) {
  const canvas = useMemo(() => rasterToCanvas(p.raster), [p.raster]);
  const { raster, onTexel, ...rest } = p;
  return (
    <Viewport2D
      {...rest}
      pixelArt
      bounds={{ x0: 0, y0: 0, x1: raster.width, y1: raster.height }}
      draw={(g, f) => {
        f.world(g);
        g.drawImage(canvas, 0, 0);
      }}
      onHover={
        onTexel &&
        ((q) => {
          if (!q) return onTexel(null);
          const x = Math.floor(q.wx);
          const y = Math.floor(q.wy);
          onTexel(x >= 0 && y >= 0 && x < raster.width && y < raster.height ? { x, y, p: q } : null);
        })
      }
    />
  );
}
