# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [code.md](code.md): the code regions (init, init_data, game code and .data, debugger, IPL3) and the RSP microcodes: layouts, symbols, overlay tables.
