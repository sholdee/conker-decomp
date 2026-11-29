# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [textures.md](textures.md): texture pool files (formats recovered from the game's tables, code-cited ids, skybox sets and display lists; guessed readings are shown but not counted), particle sprite frames (bank 00), HUD image panel ids (bank 1D), PNG and Export all.
