# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [audio.md](audio.md): the sound bank (ALBankFile, Rare's ROM-reference instruments and sound effects), the VADPCM wave ROM and the compact MIDI sequences (bank 0x17).
