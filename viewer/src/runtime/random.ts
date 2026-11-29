// The game's random number generator, for the parts of the run-time state that the game drives with
// it (blink timing, bounce record speeds, flag light toggles). docs/formats/runtime.md.
//
// src: src/game/Math/Rand64/rand64.s:math_random (a 64-bit shift-register generator in gRandomState)

const M64 = (1n << 64n) - 1n;

/** math_random as a stateful object. Pure in the sense that the state is the object's own. */
export class GameRandom {
  state: bigint;

  /** `seed` is the 64-bit gRandomState; the game's .data holds its initial value (tables.ts). */
  constructor(seed: bigint = 1n) {
    this.state = seed & M64 || 1n;
  }

  /** One math_random call: returns the new low 32 bits, unsigned (the `% n U` divisions use them so). */
  next(): number {
    const a0 = this.state;
    // dsll32 a2, a0, 31; dsrl a2, a2, 31: bit 0 of the state moved to bit 32
    let a2 = ((a0 << 63n) & M64) >> 31n;
    // dsll a1, a0, 31; dsrl32 a1, a1, 0: bits 1-32 of the state
    const a1 = ((a0 << 31n) & M64) >> 32n;
    a2 |= a1;
    // dsll32 a0, a0, 12; dsrl32 a0, a0, 0: bits 0-19 of the state moved up by 12
    a2 ^= ((a0 << 44n) & M64) >> 32n;
    // dsrl a0, a2, 20; andi 0xFFF; xor
    const s = ((a2 >> 20n) & 0xfffn) ^ a2;
    this.state = s & M64;
    return Number(this.state & 0xffffffffn);
  }

  clone(): GameRandom {
    return new GameRandom(this.state);
  }
}
