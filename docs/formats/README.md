# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [voice.md](voice.md): the streamed MP3 voice files (bank 0x16), their lip-sync cues, and the MP3 decoder's Huffman tables (bank 0x17 entries 4–6).
