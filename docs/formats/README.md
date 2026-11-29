# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [script.md](script.md): task scripts (bank 0x14, the bytecode VM of `scriptinterp.s`), task tables (bank 0x08) and gTaskManifest.
- [savedata.md](savedata.md): the save data layout (bank 0x07, gSaveEntryBits) and the EEPROM save file.
- [spawn.md](spawn.md): spawn records (bank 0x0E), spawn paths (bank 0x10) and model sound tables (bank 0x12).
- [pathgraph.md](pathgraph.md): path graphs (bank 0x19).
- [hudwater.md](hudwater.md): the HUD water-stage shape (bank 0x18).
- [camshake.md](camshake.md): camera shake tables (bank 0x1B).
