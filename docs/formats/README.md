# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout of each version, rzip, the game code block, the texture pool, `.data` table search, the asset table tree, the bank map of the prototypes and the asset id scheme.
