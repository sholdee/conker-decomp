# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [anim.md](anim.md): animation tables (bank 0F), clips of characters and objects (02, 0A) and the bone evaluator, vertex morphs (13).
