// The effect kinds (0..12) of the liquid and dust particles: the texture each kind's particles take.
// docs/formats/runtime.md, "Particles".
//
// src: src/game/Particle/Steam/steam.c (gKindParticleTexturePickers, particle_pickKind<n>Texture)

/** The random draws a picker makes: math_random as an unsigned 32-bit value. */
export type RandomU32 = () => number;

/**
 * gKindParticleTexturePickers[kind](): the gEffectTextures index of a particle of effect kind `kind` (kind 8 uses kind
 * 7's picker). Out of range kinds read past the table in the game; here they give undefined.
 */
export function pickKindTexture(kind: number, random: RandomU32): number | undefined {
  switch (kind) {
    case 0:
      return [88, 64, 62][random() % 3];
    case 1:
    case 11:
      return 117;
    case 2:
      return 29;
    case 3:
      return random() & 1 ? 17 : 147;
    case 4:
      return random() & 1 ? 90 : 91;
    case 5:
      return [46, 48, 45, 51, 52][random() % 5];
    case 6:
      return random() & 1 ? 102 : 103;
    case 7:
    case 8:
      return 149;
    case 9:
      return 159;
    case 10:
      return 179;
    case 12:
      return [96, 97, 98, 99][random() & 3];
    default:
      return undefined;
  }
}
