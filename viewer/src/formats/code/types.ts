// The decoded value of a code asset: a listing that the view renders lazily, row by row.
// Everything here is structured-clone-able (it crosses the worker boundary).

/** How the bytes of a region are shown. */
export type RegionKind =
  | 'mips' // VR4300 instructions
  | 'rsp' // RSP instructions (scalar + vector)
  | 'data' // words, strings and symbols (CPU .data/.rodata)
  | 'hex'; // 16-byte rows (RSP data, unknown blobs)

export interface Region {
  kind: RegionKind;
  /** Byte range in the listing's bytes. */
  start: number;
  end: number;
  /** Address of `start`: CPU VRAM, or the IMEM/DMEM address for RSP parts. -1 when not known. */
  vram: number;
  /** CPU VRAM of `start` when the bytes also sit in the CPU's address space but `vram` is an RSP
   *  address (the audio microcode inside init_data). Symbols are looked up by this address. */
  cpu?: number;
  label: string;
  note?: string;
  /** `path:function` reference to the C that defines or loads this region. */
  src?: string;
  /** Interpreted (true) or only shown (false: hex of a blob whose meaning is not known). */
  known: boolean;
  /** A known table inside RSP data: shown entry by entry. */
  table?: 'overlay';
}

/** A symbol that starts inside this asset. */
export interface LocalSym {
  name: string;
  vram: number;
  size: number;
  offset: number;
  kind: 'func' | 'data';
  /** Index into `objs`, when the linker map gives the object file. */
  obj?: number;
  /** Assets this symbol is (or indexes), e.g. gTextureRomSizes -> the texture pool. */
  links?: { id: string; rel: string }[];
  /** True for names the extractor made up (func_XXXXXXXX / D_XXXXXXXX: no linker map). */
  synthetic?: boolean;
}

export interface ObjInfo {
  /** Build path without .o: 'src/game/x/x.c' (decomp source) or 'asm/...' (generated). */
  path: string;
  section: string;
  vram: number;
  size: number;
}

/** One entry of the address space: which asset holds a VRAM range. */
export interface Segment {
  id: string;
  label: string;
  vram: number;
  size: number;
  /** For a second view of another segment (KSEG0 / TLB): the distance to the primary address. */
  alias?: number;
}

/** Row kinds. Rows are [kind, offset, extra] triplets in `rows`; offsets never decrease. */
export const R = {
  REGION: 0, // extra = region index
  OBJ: 1, // extra = object index (an input section starts here)
  SYM: 2, // extra = local symbol index
  LABEL: 3, // local branch / jump-table label at offset
  INSN: 4, // MIPS instruction (4 bytes)
  RSP: 5, // RSP instruction (4 bytes); extra = region index
  WORD: 6, // .word (4 bytes)
  BYTES: 7, // .byte run; extra = length (1..15)
  FILL: 8, // zero fill; extra = length
  HEX: 9, // hex row; extra = length (1..16); region index found by offset
  BLANK: 10,
  STR: 11, // .asciz; extra = length including the NUL and padding to 4
  OVL: 12, // overlay table entry (8 bytes): {u32 textOffset; u16 sizeMinus1; u16 imem}
} as const;

export interface CodeListing {
  version: string;
  /** The asset's bytes (decompressed for the game code block). */
  bytes: Uint8Array;
  /** ROM offset of bytes[0] when the asset is stored uncompressed, for the address column. */
  romBase?: number;
  regions: Region[];
  rows: Uint32Array;
  local: LocalSym[];
  objs: ObjInfo[];
  /** Every symbol of this version's address space (sorted by vram): for naming targets anywhere. */
  sym: { addrs: Uint32Array; sizes: Uint32Array; names: string[]; funcs: Uint8Array };
  segs: Segment[];
  /** Resolved %hi/%lo halves in this asset: byte offset -> full address (sorted by offset). */
  pairs: { at: Uint32Array; addr: Uint32Array };
  /** Local labels (branch targets, jump-table entries) in this asset, as sorted VRAMs. */
  labels: Uint32Array;
  /** References into this asset from any code asset: sorted by `to`. kind: 0 call, 1 jump, 2 %hi/%lo, 3 data word. */
  xref: { to: Uint32Array; from: Uint32Array; kind: Uint8Array };
  stats: { rows: number; insns: number; rsp: number; words: number; symbols: number; viewable: number };
  /** True when names come from the decomp's linker map (US). */
  mapped: boolean;
}

/** First index with arr[i] > v. */
export function upper(arr: ArrayLike<number>, v: number): number {
  let lo = 0;
  let hi = arr.length;
  while (lo < hi) {
    const m = (lo + hi) >> 1;
    if (arr[m] <= v) lo = m + 1;
    else hi = m;
  }
  return lo;
}
