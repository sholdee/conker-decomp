# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [cutscene.md](cutscene.md): cutscene data (bank 06): tracks, paths, channel keys, events, subtitles, and how the game evaluates them.
