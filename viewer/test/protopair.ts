// Pairs the functions of a prototype (debug, ECTS) with the US functions of the linker map, for the tests that read
// the prototype's own code (test/texture-evidence-census-proto-icons.test.ts). A prototype has no map: its function
// ranges come from its code (test/iconargs.ts functionStarts), and core/codesig.ts lines a function up with the US
// code. A prototype function is `identical` to a US function when the two have the same number of instructions and
// every instruction is equal apart from what the linker fills in (jal targets, %hi/%lo halves, link-time constants,
// stack offsets): the same C, compiled the same way. Only such a function carries a reading of the US C, and only
// with the addresses that the pairing gives (addrMap). Numbers only.

import { GAME_CODE_VRAM } from '../src/core/gamecode.ts';
import { maskCode, matchFunction, type MaskedCode } from '../src/core/codesig.ts';
import type { Explorer } from '../src/core/explorer.ts';
import { usSymbols, type UsSym } from './codepair.ts';
import { protoView, type CodeView } from './iconargs.ts';

export interface ProtoFn {
  /** The prototype function's range. */
  start: number;
  end: number;
  /** The US function it lines up with best, when one does. */
  us?: UsSym;
  /** Instructions of the US function with an equal one here, of its length. */
  equal: number;
  length: number;
  /** The same instructions, one to one (the header comment). */
  identical: boolean;
}

export interface ProtoPairing {
  view: CodeView;
  us: MaskedCode;
  code: MaskedCode;
  syms: UsSym[];
  /** The prototype function that holds an address, with its US counterpart. */
  fnAt(a: number): ProtoFn | undefined;
  /** The prototype's copy of a US function, when the function lines up. */
  byName(name: string): ProtoFn | undefined;
  /** A short label for messages: the US name (with `=` when identical, `~equal/length` when not) or the address. */
  label(a: number): string;
  /**
   * The prototype address that a US %hi/%lo address becomes, from the identical functions among `names`: undefined
   * unless every paired low half that builds the US address builds one and the same prototype address.
   */
  address(usAddr: number, names: string[]): number | undefined;
}

const trimmedWords = (c: MaskedCode, start: number, end: number): number => {
  let n = (end - start) >> 2;
  const k = (start - c.vram) >> 2;
  while (n > 0 && c.words[k + n - 1] === 0) n--;
  return n;
};

export function pairProto(us: Explorer, proto: Explorer): ProtoPairing {
  const usc = maskCode(us.game.code, GAME_CODE_VRAM);
  const code = maskCode(proto.game.code, GAME_CODE_VRAM);
  const view = protoView(proto);
  const syms = usSymbols();
  const usFns = syms.filter((s) => s.text && s.size > 0 && s.vram >= GAME_CODE_VRAM && s.vram < GAME_CODE_VRAM + us.game.code.length);
  const usByName = new Map(usFns.map((s) => [s.name, s]));
  const usAt = (a: number) => usFns.find((s) => a >= s.vram && a < s.vram + s.size);
  const cache = new Map<number, ProtoFn>();
  const pairsOf = new Map<number, Map<number, number>>();
  const describe = (start: number, end: number, hint?: UsSym): ProtoFn => {
    const hit = cache.get(start);
    if (hit) return hit;
    let f = hint;
    if (!f) {
      // from the prototype to US: the US function that most of this function's instructions line up with
      const back = matchFunction(code, start, end - start, usc);
      if (back) {
        const votes = new Map<UsSym, number>();
        for (const j of back.pairs.values()) {
          const u = usAt(usc.vram + j * 4);
          if (u) votes.set(u, (votes.get(u) ?? 0) + 1);
        }
        f = [...votes].sort((a, b) => b[1] - a[1])[0]?.[0];
      }
    }
    let out: ProtoFn = { start, end, equal: 0, length: 0, identical: false };
    // the direct comparison first: the same number of instructions, each equal to the US one at the same place
    const direct = (g: UsSym): Map<number, number> | undefined => {
      const n = trimmedWords(usc, g.vram, g.vram + g.size);
      if (trimmedWords(code, start, end) !== n) return undefined;
      const i0 = (g.vram - usc.vram) >> 2, j0 = (start - code.vram) >> 2;
      const pairs = new Map<number, number>();
      for (let k = 0; k < n; k++) {
        if (usc.masked[i0 + k] !== code.masked[j0 + k]) return undefined;
        pairs.set(i0 + k, j0 + k);
      }
      return pairs;
    };
    const same = f && direct(f);
    if (f && same) {
      out = { start, end, us: f, equal: same.size, length: same.size, identical: true };
      pairsOf.set(start, same);
    } else if (f) {
      const m = matchFunction(usc, f.vram, f.size, code);
      if (m) {
        const inside = [...m.pairs.values()].filter((j) => code.vram + j * 4 >= start && code.vram + j * 4 < end).length;
        const n = trimmedWords(usc, f.vram, f.vram + f.size);
        // identical: every US instruction has its equal here, in order and inside this function, and the function
        // has no instruction more (trailing alignment nops apart)
        const identical = m.equal === m.length && inside === m.length && m.vram === start && trimmedWords(code, start, end) === n;
        out = { start, end, us: f, equal: inside, length: m.length, identical };
        if (identical) pairsOf.set(start, m.pairs);
      }
    }
    cache.set(start, out);
    return out;
  };
  const fnAt = (a: number): ProtoFn | undefined => {
    const f = view.fnAt(a);
    return f && describe(f.start, f.end);
  };
  const byName = (name: string): ProtoFn | undefined => {
    const f = usByName.get(name);
    if (!f) return undefined;
    const m = matchFunction(usc, f.vram, f.size, code);
    const g = m && view.fnAt(m.vram);
    if (!g) return undefined;
    const d = describe(g.start, g.end);
    return d.us === f ? d : undefined;
  };
  return {
    view,
    us: usc,
    code,
    syms,
    fnAt,
    byName,
    label: (a) => {
      const f = fnAt(a);
      if (!f) return `0x${a.toString(16).toUpperCase()}`;
      // (a function that lines up with less than a quarter of a US function has no counterpart worth naming)
      if (!f.us || f.equal * 4 < f.length) return `fn_${f.start.toString(16).toUpperCase()}`;
      return f.identical ? `${f.us.name}=` : `${f.us.name}~${f.equal}/${f.length}`;
    },
    address: (usAddr, names) => {
      const out = new Set<number>();
      for (const n of names) {
        const f = byName(n);
        if (!f?.identical) continue;
        for (const [i, j] of pairsOf.get(f.start)!) if (usc.resolved[i] === usAddr && code.resolved[j] >= 0) out.add(code.resolved[j]);
      }
      return out.size === 1 ? [...out][0] : undefined;
    },
  };
}
