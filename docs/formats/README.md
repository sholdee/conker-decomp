# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [leveldata.md](leveldata.md): level settings (`LevelHeader`), object spawns, trigger zones, spawn and camera points, cylinders, particle slots, sky tiles and the quadtree node bitmap (banks 05, 0B, 0C, 0D, 15).
