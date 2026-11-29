# Asset formats

One file per asset format, written alongside its decoder in `viewer/src/formats/`. Every layout here
comes from the decompiled C (the files cite their sources) and is checked against all four ROMs.

- [containers.md](containers.md): the ROM layout, rzip, the game code block, the asset table tree and the texture pool.
- [displaylist.md](displaylist.md): the display lists of Conker's F3DEX2-derived microcode: every difference from stock F3DEX2 with its evidence, the segments, the runtime slots and how RDP state becomes a shader.
- [models.md](models.md): character models (bank 01), model definitions (bank 11), model assets and level geometry (banks 03, 04) and the attachment, particle, swarm and anchor files of bank 09.
- [textures.md](textures.md): texture pool files (formats recovered from the game's tables, code-cited ids and HUD/2D sprite tables, skybox sets, display lists and the textures game code binds to display-list segments; what stays guessed and why; guessed readings are shown but not counted), particle sprite frames (bank 00), HUD image panel ids (bank 1D), PNG and Export all.
- [audio.md](audio.md): the sound bank (ALBankFile, Rare's ROM-reference instruments and sound effects), the VADPCM wave ROM and the compact MIDI sequences (bank 0x17).
- [voice.md](voice.md): the streamed MP3 voice files (bank 0x16), their lip-sync cues, and the MP3 decoder's Huffman tables (bank 0x17 entries 4–6).
- [font.md](font.md): the proportional font (`fixed/font`, formats `font`), its inline icons and the fixed-width font in `.data` (`game/data/fixedfont`, format `fixedfont`).
- [text.md](text.md): the byte codes of game text, context text (bank 0x1A, format `contexttext`) and the front-end strings (bank 0x1C, format `menutext`).
- [script.md](script.md): task scripts (bank 0x14, the bytecode VM of `scriptinterp.s`), task tables (bank 0x08) and gTaskManifest.
- [savedata.md](savedata.md): the save data layout (bank 0x07, gSaveEntryBits) and the EEPROM save file.
- [spawn.md](spawn.md): spawn records (bank 0x0E), spawn paths (bank 0x10) and model sound tables (bank 0x12).
- [pathgraph.md](pathgraph.md): path graphs (bank 0x19).
- [hudwater.md](hudwater.md): the HUD water-stage shape (bank 0x18).
- [camshake.md](camshake.md): camera shake tables (bank 0x1B).
- [containers.md](containers.md): the ROM layout of each version, rzip, the game code block, the texture pool, `.data` table search, the asset table tree, the bank map of the prototypes and the asset id scheme.
- [code.md](code.md): the code regions (init, init_data, game code and .data, debugger, IPL3) and the RSP microcodes: layouts, symbols, overlay tables.
- [leveldata.md](leveldata.md): level settings (`LevelHeader`), object spawns, trigger zones, spawn and camera points, cylinders, particle slots, sky tiles and the quadtree node bitmap (banks 05, 0B, 0C, 0D, 15).
- [levels.md](levels.md): level scenes (`lvl/<level>`): each level as the game assembles it (level meshes, objects, characters in their spawn pose, sky, fog and planes, collision and the placement overlays), the placed/skipped table per level and the .glb export.
- [cutscene.md](cutscene.md): cutscene data (bank 06): tracks, paths, channel keys, events, subtitles, and how the game evaluates them.
- [cutscene.md](cutscene.md): cutscene data (bank 06): tracks, paths, channel keys, events, subtitles, and how the game evaluates them; the playback stage (clock, camera, actors, clips, faces, lip sync, audio, .glb).
- [audio-engine.md](audio-engine.md): the game-accurate audio engine (the game's audio C as WebAssembly, Rare's audio
  microcode on an RSP interpreter), its endianness strategy and the microcode's tables.
- [anim.md](anim.md): animation tables (bank 0F), clips of characters and objects (02, 0A) and the bone evaluator, vertex morphs (13).
- [proto.md](proto.md): what only the prototypes have: the banks `before00` (ECTS view settings, from ROM evidence) and `after17` (attract-demo input: the US C's `struct DemoInput`, replayed by `os_playDemoInput`), and the record layouts that differ in the debug and ECTS ROMs.
- [animation.md](animation.md): a character's animations as the game finds them, the animated glTF export (one shared skin, 30 Hz clips, root motion, morph targets) and the model view's player.
- [open-questions.md](open-questions.md): everything still not known about the formats and the run-time state, ranked by its effect on the explorer, with the evidence so far and the next step (an experiment, research, or why it stays closed). The format docs link there.
