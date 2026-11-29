# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [audio-engine.md](audio-engine.md): the game-accurate audio engine (the game's audio C as WebAssembly, Rare's audio
  microcode on an RSP interpreter), its endianness strategy and the microcode's tables.
