# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [font.md](font.md): the proportional font (`fixed/font`, formats `font`), its inline icons and the fixed-width font in `.data` (`game/data/fixedfont`, format `fixedfont`).
- [text.md](text.md): the byte codes of game text, context text (bank 0x1A, format `contexttext`) and the front-end strings (bank 0x1C, format `menutext`).
