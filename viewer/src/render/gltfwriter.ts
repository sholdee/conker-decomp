// A small glTF 2.0 writer: JSON plus one binary buffer, packed as a .glb. Pure (no DOM, no three.js),
// so the model exporters run in the worker and in Node for tests.
//
// Written from the glTF 2.0 specification (Khronos): the GLB container (12-byte header, a JSON chunk
// padded with spaces and a BIN chunk padded with zeros, each 4-byte aligned), accessors with min/max
// for POSITION and for animation inputs, and buffer views aligned to 4 bytes.

export type AccessorType = 'SCALAR' | 'VEC2' | 'VEC3' | 'VEC4' | 'MAT4';
type Typed = Float32Array | Uint32Array | Uint16Array | Uint8Array | Int16Array | Int8Array;

const COMPONENTS: Record<AccessorType, number> = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16 };
const COMPONENT_TYPE = (a: Typed): number =>
  a instanceof Float32Array ? 5126 : a instanceof Uint32Array ? 5125 : a instanceof Uint16Array ? 5123 : a instanceof Uint8Array ? 5121 : a instanceof Int16Array ? 5122 : 5120;

export const ARRAY_BUFFER = 34962;
export const ELEMENT_ARRAY_BUFFER = 34963;

/* eslint-disable @typescript-eslint/no-explicit-any */
export interface GltfJson {
  asset: { version: '2.0'; generator: string };
  scene: number;
  scenes: { name?: string; nodes: number[] }[];
  nodes: any[];
  meshes: any[];
  materials: any[];
  textures: any[];
  samplers: any[];
  images: any[];
  skins: any[];
  animations: any[];
  accessors: any[];
  bufferViews: any[];
  buffers: { byteLength: number }[];
  extras?: any;
}

export class GltfWriter {
  readonly json: GltfJson;
  private chunks: Uint8Array[] = [];
  private size = 0;

  constructor(generator: string) {
    this.json = {
      asset: { version: '2.0', generator },
      scene: 0,
      scenes: [{ nodes: [] }],
      nodes: [],
      meshes: [],
      materials: [],
      textures: [],
      samplers: [],
      images: [],
      skins: [],
      animations: [],
      accessors: [],
      bufferViews: [],
      buffers: [{ byteLength: 0 }],
    };
  }

  /** Appends `bytes` to the binary buffer (4-byte aligned) and returns the buffer view index. */
  view(bytes: ArrayBufferView, target?: number, byteStride?: number): number {
    const pad = (4 - (this.size % 4)) % 4;
    if (pad) {
      this.chunks.push(new Uint8Array(pad));
      this.size += pad;
    }
    const u8 = new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    this.chunks.push(u8.slice());
    const v: any = { buffer: 0, byteOffset: this.size, byteLength: u8.byteLength };
    if (target) v.target = target;
    if (byteStride) v.byteStride = byteStride;
    this.size += u8.byteLength;
    return this.json.bufferViews.push(v) - 1;
  }

  /** An accessor over a new buffer view holding `data`. `minMax` adds the per-component bounds. */
  accessor(data: Typed, type: AccessorType, opts: { target?: number; minMax?: boolean; normalized?: boolean } = {}): number {
    const acc = this.describe(data, type, opts);
    acc.bufferView = this.view(data, opts.target);
    return this.json.accessors.push(acc) - 1;
  }

  /**
   * Several accessors in one buffer view (no target, 4-byte aligned parts): for animation data, where one view per
   * accessor would make the JSON larger than the samples.
   */
  pack(items: { data: Typed; type: AccessorType; minMax?: boolean }[]): number[] {
    if (!items.length) return [];
    let size = 0;
    const offsets = items.map((it) => {
      const o = size;
      size = (size + it.data.byteLength + 3) & ~3;
      return o;
    });
    const all = new Uint8Array(size);
    items.forEach((it, i) => all.set(new Uint8Array(it.data.buffer, it.data.byteOffset, it.data.byteLength), offsets[i]));
    const view = this.view(all);
    return items.map((it, i) => {
      const acc = this.describe(it.data, it.type, it);
      acc.bufferView = view;
      if (offsets[i]) acc.byteOffset = offsets[i];
      return this.json.accessors.push(acc) - 1;
    });
  }

  private describe(data: Typed, type: AccessorType, opts: { minMax?: boolean; normalized?: boolean }): any {
    const n = COMPONENTS[type];
    if (data.length % n) throw new Error(`accessor of ${data.length} values is not a whole number of ${type}`);
    const acc: any = { bufferView: 0, componentType: COMPONENT_TYPE(data), count: data.length / n, type };
    if (opts.normalized) acc.normalized = true;
    if (opts.minMax) {
      const min = new Array(n).fill(Infinity);
      const max = new Array(n).fill(-Infinity);
      for (let i = 0; i < data.length; i++) {
        const k = i % n;
        const x = data[i];
        if (x < min[k]) min[k] = x;
        if (x > max[k]) max[k] = x;
      }
      // An empty accessor has no bounds; glTF needs numbers.
      acc.min = min.map((x) => (Number.isFinite(x) ? Math.fround(x) : 0));
      acc.max = max.map((x) => (Number.isFinite(x) ? Math.fround(x) : 0));
    }
    return acc;
  }

  /** A PNG image in the binary buffer. */
  image(png: Uint8Array, name?: string): number {
    const img: any = { bufferView: this.view(png), mimeType: 'image/png' };
    if (name) img.name = name;
    return this.json.images.push(img) - 1;
  }

  node(n: any): number {
    return this.json.nodes.push(n) - 1;
  }

  /** The .glb: header, JSON chunk (space padded), BIN chunk (zero padded). Empty top-level arrays are left out. */
  glb(): Uint8Array {
    const pad4 = (n: number) => (n + 3) & ~3;
    this.json.buffers[0].byteLength = this.size;
    const out: any = {};
    for (const [k, v] of Object.entries(this.json)) if (!(Array.isArray(v) && v.length === 0)) out[k] = v;
    if (!this.size) delete out.buffers;
    const jsonBytes = new TextEncoder().encode(JSON.stringify(out));
    const jsonLen = pad4(jsonBytes.length);
    const binLen = pad4(this.size);
    const total = 12 + 8 + jsonLen + (this.size ? 8 + binLen : 0);
    const glb = new Uint8Array(total);
    const dv = new DataView(glb.buffer);
    dv.setUint32(0, 0x46546c67, true); // 'glTF'
    dv.setUint32(4, 2, true);
    dv.setUint32(8, total, true);
    dv.setUint32(12, jsonLen, true);
    dv.setUint32(16, 0x4e4f534a, true); // 'JSON'
    glb.set(jsonBytes, 20);
    glb.fill(0x20, 20 + jsonBytes.length, 20 + jsonLen);
    if (this.size) {
      let p = 20 + jsonLen;
      dv.setUint32(p, binLen, true);
      dv.setUint32(p + 4, 0x004e4942, true); // 'BIN\0'
      p += 8;
      for (const c of this.chunks) {
        glb.set(c, p);
        p += c.length;
      }
    }
    return glb;
  }
}

/** Reads the JSON chunk of a .glb (for tests and checks). */
export function readGlbJson(glb: Uint8Array): GltfJson {
  const dv = new DataView(glb.buffer, glb.byteOffset, glb.byteLength);
  if (dv.getUint32(0, true) !== 0x46546c67) throw new Error('not a glb');
  const len = dv.getUint32(12, true);
  return JSON.parse(new TextDecoder().decode(glb.subarray(20, 20 + len)));
}
