# Naming wave: names for functions, globals, fields and files

Agents **propose** names, and a reviewer checks them. The coordinator applies the accepted names with
`tools/rename.py` and moves files with `tools/mvfile.py`. Both tools rebuild the ROM. If its sha1
still matches, they commit. If not, they restore everything. Never rename exported symbols or move files yourself.

## Conventions (decided by the project owner)
- **Functions:** `prefix_camelCase`. The prefix is the subsystem of the file that defines the function,
  from `tools/subsystems.tsv`. Examples: `light_spawnPulse`, `camera_updateHeight`, `mp3_getBits`,
  `heap_alloc`, `math_distance3D`. Start the verb in lowercase: `get`, `set`, `update`, `draw`,
  `spawn`, `free`, `init`, `find`, and `is` or `has` for predicates.
- **Globals and statics:** `g` and camelCase. Examples: `gActors`, `gFrameDelta`, `gCameras`. Arrays
  are plural. Use a subsystem prefix only to prevent ambiguity, for example `gLightPool`.
- **Only clear meanings.** The code must make the purpose clear: its body, its callers, its data use
  or its strings. If the purpose is not clear, keep the address name. A wrong name is worse than
  `func_XXXXXXXX`. Do not rename libultra or SDK functions that already have their SDK names.
- **Unique names.** A name must be unique in the whole tree. It must not clash with a type, a field, a
  macro or a libultra name.
- **Other versions (EU, debug, later ECTS).** A function or global that a version shares with US
  keeps its US name in every version, even an address name: `conker/symbol_addrs.eu.txt` maps
  `func_15033F0C` to its EU address. Code or data that only one version has follows the same
  conventions. Until it has a name, splat names it by that version's address with a version tag,
  `func_eu_15041140`, `D_eu_8002C05E` or `func_debug_15041140`, so that it can never clash with a US
  address name. `tools/rename.py` renames a tagged name too and adds the new name to that version's
  `symbol_addrs.<v>.txt`; a listed function of `conker/unmatched.debug.txt` (`OBJECT:FUNCTION`) keeps its
  line under the new name. For debug code, a literal name in a debug string inside the code that it names
  (a `printf` format, a label of the debugger) is original-name evidence.

## Evidence order
Use the first kind of evidence that exists:
1. **Original names.** The field names of Rare's debug struct viewer (recorded in
   [docs/original-names](../docs/original-names/README.md); see also `tools/SHARED.md`, section
   "Wave 3a"), the source paths in ROM strings, and the debugger's labels.
2. **SDK names.** A function that is Rare's copy of a libultra function gets the SDK name.
3. **Descriptive names.** Use these where the code makes the meaning clear.
4. **The address name.** Keep it in all other cases.

The cleaned code, its comments and the git log are also sources of facts. Earlier waves left many
naming hints there, for example "func_150AD960 is a 2D distance".

## Runtime evidence (the owner's decision of 2026-11-30)
The owner approved this rule on 2026-11-30. Runtime evidence counts for function names, global names
and field names. A name can rest on what the code does at runtime. One of these must show it:
- (a) A `tools/dyntrace` run: its exact command, and the probe output or the frame that shows the
  behaviour.
- (b) A Conker Explorer port of the code (`viewer/src`). A test or the fidelity check
  (`tools/fidelity`) checks the port against the game's own frames, or against RAM that a
  `tools/dyntrace` run captured (for example the bone matrices that `viewer/test/anim.test.ts`
  compares with).

The rules:
- The code must agree with the name. Runtime evidence picks between readings that the code allows. It
  never overrides the code.
- A reviewer reruns the trace or the check before accepting the name.
- Without runtime evidence, the static rules above apply unchanged.
- Put the evidence in the commit message: the `tools/dyntrace` command and the output that it showed,
  or the test or fidelity command and its result. Never commit screenshots, RAM dumps or game text.
- Commit the probe, funcs and `--append` files of a `tools/dyntrace` command under `tools/dyntrace/`
  (for example `tools/dyntrace/names-rt/`), with the command in a `# run:` line, or quote them in the
  commit message. They hold probes and function names only, never game data.

## Character and model names
Model ids (`Actor.character_type`) get their names in `enum CharacterType` in `include/structs.h`.
The census of 2026-11-28 took screenshots of the models with `tools/dyntrace --focus`. The maintainer
reviewed every model id with these screenshots (2026-11-29) and gave the names from his knowledge of the
game: his identification is the knowledge part of the rule below, and the census screenshot and its rerun
command stay the evidence that a reviewer can run again. The enum comment has notes on the names that the
pictures do not fully show.
- Original names win: Rare's debugger and `docs/original-names/`.
- If there is no original name and a model is clearly one character, the model can get the commonly
  known name of that character. A committed tool must show which character the value is, in a form
  that a reviewer can run again. The code must agree. Two tools are accepted:
  - `tools/dyntrace`: a screenshot or a model check from the running game.
  - Conker Explorer (`viewer/`, the owner's decision of 2026-11-29): a view link to the model, for
    example `#/a/t/1/42` plus its camera state. The explorer renders the model file of bank 01 for that
    id from the reviewer's own ROM. A view link is evidence of what the model looks like. If a name
    depends on behavior in the running game (which character uses the model, or when), use
    `tools/dyntrace` for that part.
- Put the evidence that a reviewer can run again in the commit message or the pull request: the
  `tools/dyntrace` command and the frame, or the explorer view link (the reviewer opens it with
  `cd viewer && npm run dev` and their ROM). Never commit screenshots.
- The explorer also shows the game's own text. The rule below about the ROM's text applies there too:
  a name never comes from text that the explorer shows.
- A model that is not a clearly identifiable character (a prop, a variant) gets a descriptive name.
  A variant of a known character can have the character name and a descriptive suffix, for example
  `MODEL_TEDIZ_AMMUNITION_BELT`.
- A function or global name that uses a character name needs the same evidence.
- Never copy a name from the ROM's own text or name tables. Do not commit lists of names from the game.
- Keep the existing style: `MODEL_` and upper-case words, for example `MODEL_TEDIZ`. A value without a
  name stays a number.

## Asset ids (the owner's decisions of 2026-11-30)
Texture asset ids (the index of a file of the texture pool, the argument of `texture_getAddress`) are
written with the names of `conker/include/assetids.h`. `tools/assetids.py` generates that header from
`config/compressed.<v>.yaml` and `config/assetids.txt`; never edit it by hand.
- **Neutral names first.** `ASSET_<n>`, where `<n>` is the US file number in 4 upper-case hex digits:
  `ASSET_0909` is US file 0x909. The number is NOT the value in other versions: in EU, every id from
  `ASSET_08B2` on is 2 higher. A value follows from the order of the enum alone.
- **A file that US does not have** is named after the newest version that has it, with that version's
  own file number: `ASSET_EU_08B2` and `ASSET_EU_08B3` are EU files 0x8B2 and 0x8B3. The version marker
  keeps such a name apart from every US number.
- **The symbol form.** An id that the code loads as a symbol address (a `lui`/`addiu` pair with
  relocations) is `AssetSym_<n>`, with the same number: `(s32)AssetSym_0A48` is `ASSET_0A48`.
- **Descriptive names extend the neutral name** and keep the US number, as in the Banjo-Kazooie
  decompilation: `ASSET_0A48_<TYPE>_<NAME>` and `AssetSym_0A48_<TYPE>_<NAME>`. Each needs evidence from
  Conker Explorer (`viewer/`): a view link to the texture that a reviewer can open with their own ROM, as
  for model names (section "Character and model names"). The same limits apply: no name from the ROM's
  own text or name tables. Add a `name` line to `config/assetids.txt`, run `tools/assetids.py`, and rename
  the uses in the same change.

## Message ids
Object message ids (the `eventType` of `effect_sendEventToTimedEffects`, `effect_broadcastEvent` and the other
senders, which the message handlers compare) are written with the names of `enum MessageId` in
`conker/include/effects.h`. The enum lists the ids in order, and an id that only some versions have, or that
a version keeps at another place, is under `#if` there, so a name gives each version's value by itself.
- **Neutral names first.** `MSG_<n>`, where `<n>` is the US id in 2 upper-case hex digits: `MSG_2D` is US
  message 0x2D (0x2C in debug). As for asset ids, the number is not the value in other versions.
- **Descriptive names** replace the neutral name and need the same evidence as any other name (section
  "Evidence order"). The names that the code had before the enum (`STREAM_EVENT_START`, `MSG_SET_TINT` and
  the others) stay.

## File names and layout (the owner's decision)
- Files follow Rare's layout, as the proven paths show: `src/game/<Area>/<Name>/<name>.c`. The
  file name is lowercase. `<Area>` and `<Name>` are CamelCase words, for example
  `game/Effects/PipeExplode/pipeexplode`.
- Nine files have a proven path, from path strings in the US ROM and in the prerelease builds. Each is
  at Rare's path under `src/game/`:
  - US ROM: `Effects/PipeExplode/pipeexplode.c`, `Effects/Blood/blood.c`,
    `Effects/ColourFrameBuffer/colourframebuffer.c`, `Effects/Light/light.c`,
    `Effects/CharacterFlameThrower/characterflamethrower.c`.
  - ECTS build (August 2000): `Effects/HoltenRope/holtenrope.c`,
    `Effects/Sfx/effects_sfx_w1_bee_cavern.c`, `Effects/Sight/effects_sight.c`.
  - Debug build (October 2000): `Camera/camera_camera.c`.

  Some of Rare's file names start with the directory names (`camera_camera.c`, `effects_sight.c`),
  and `camera_camera.c` is directly in its area directory. A file with a proven path keeps exactly
  that path. Rare had `Sight/` and `Trail/` under `Effects/` (`Effects/Sight/effects_sight.c`,
  `Effects/Trail/trail.c`), so the sight and trail files are in `game/Effects/Sight/` and
  `game/Effects/Trail/`. Use the `<Area>/<Name>/<name>.c` pattern for the
  other files. Choose `<Area>` from the subsystem (for example `Effects`, `Camera`, `Collision`,
  `Audio`). Choose `<Name>` from what the file does.
- The root is the file's ROM segment: `game/` for the game code, `init/` for the init segment
  (`init/<Area>/<Name>/<name>.c`), and `debugger/` for the debugger segment.
- Each file name must be unique in `src/`. Leave the libultra files where they are.
- **The audio library.** A file that is Rare's version of an SDK audio file has the SDK's file name and
  is in `src/libultra/audio/` (for example `n_seqplayer.c`, `n_event.c`, `bnkf.c`). Rare's own audio
  files are in `init/Audio/<Name>/<name>.c` (or `game/Audio/`) with descriptive names. Rare's own
  functions in the audio library have the `audio_` prefix (`mp3_` for the streaming player), never
  `n_al*`: that form is only for the SDK's names. Do not use the placeholder names of other
  decompilations for files or functions.
- Rare's copies of SDK functions keep a separate step: their SDK names need matching prototypes in the
  SDK headers. Put such proposals in `symbols.tsv` as usual. The coordinator applies them after the
  prototypes are fixed.

## Second pass (the owner's decisions)
The first pass named about two thirds of the functions. The second pass covers the rest:
- **Symbols:** the remaining `func_` functions, the `D_` data symbols and the `unk` fields. Many neighbours
  now have names, so use them as context. The rules do not change: if the meaning is not clear, keep the
  address name.
- **Hand-written asm files** (`*.s` at the top of `src/`) join Rare's layout beside the C of their
  subsystem, for example `game/Collision/Probe/probe.s`. The file name is lowercase, and the `.s` stays.
  Their functions get names by the same rules.
- **`src/game/done/`** is an old workflow folder, and it is removed in this pass. Give each of its files a
  path in Rare's layout. If no name is clear, propose the address name at the top of `src/`, for example
  `game/done/game_33010` to `game_33010`.
- **The address-named C files** at the top of `src/`: propose a path where their purpose is now clear.
  Otherwise they keep the address name.
- **Corrections.** Sometimes the code clearly contradicts a first-pass name. Then propose a correction
  in `symbols.tsv`, with the evidence. The reviewer checks it like a new name.

## Output (proposals)
- **Symbols:** one TSV line for each rename:
  `old<TAB>new<TAB>confidence(high|medium)<TAB>one-line evidence`.
- **Files:** one TSV line for each move: `old<TAB>new<TAB>one-line evidence`. The paths are under
  `conker/src`, without the extension, for example `game_C4DC0<TAB>game/Script/Interp/interp`.
- **Fields:** rename `unkXX` fields in a cw tree workspace, and land them yourself, as in Wave 3a.
  Fields are not exported symbols.

## The viewer's audio engine names game symbols
Conker Explorer compiles the game's audio C to WebAssembly (`viewer/scripts/build-wasm.sh`,
`docs/formats/audio-engine.md`). Its shims and wrapper units in `viewer/wasm/` name game symbols and
struct fields, for example `gSoundBank`, `n_syn`, `gAudioHeap`, `gSeqPlayers`, `gSeqFile`, `gAudioHeapMemory`,
`gAudioUcodeData`, `gStreamVoice` and `WaveTable.unk14`. The sha1 of the ROM does not cover these files.
- **Symbols.** `tools/rename.py` also rewrites `viewer/wasm/**`, `viewer/scripts/build-wasm.sh` and
  `viewer/scripts/acmd-console.ts`, so a rename of an exported symbol or a static keeps the shims
  correct.
- **Generated tables.** `viewer/src/gen` copies names and source paths from the C and from
  `symbol_addrs.*.txt` (function tables, enums, symbol lists). `rename.py`, `mvfile.py`, `cw.py land` and
  `mw.py land` run `viewer/scripts/gen.ts` after the build gate and commit `viewer/src/gen` with the change
  (they need node, see `viewer/AGENTS.md`; without it they warn). `rename.py` also renames the symbols that
  `gen.ts` names. A hand edit outside these tools needs `npm run gen` in `viewer/`:
  `.github/workflows/viewer.yml` fails when `viewer/src/gen` is out of date.
- **Fields and types.** A field rename in a cw workspace does not touch `viewer/wasm`. Search
  `viewer/wasm` for the old name and change it in the same pull request. If you miss one, the
  WebAssembly build fails, and `.github/workflows/viewer.yml` runs for each change to the audio C or
  to `conker/include`.
- **The bank state of `audiomgr.c`.** `viewer/wasm/audio/audiomgr_unit.c` defines the names
  `gBankListsReady`, `gLoadedBanks`, `gFreeBanks`, `gDmaBanks` and `gReleaseBanks` again, before it
  includes `audiomgr.c`, so that `BANK_STATE` is one struct. If one of these names changes only in
  `audiomgr.c` (a hand edit, not `rename.py`), the C still compiles for the console. `build-wasm.sh` then
  stops with a message, and the wrapper does not compile. Change the names in the wrapper and in the
  list in `build-wasm.sh` too.
- **A moved file.** `tools/mvfile.py` does not change `viewer/scripts/build-wasm.sh` (`GAME_SRCS`) or the
  `#include` lines of the two wrapper units. When an audio file moves, change these by hand. (The path lists of
  `.github/workflows/viewer.yml` hold all of `conker/src`, so they need no change.)

## Review
An independent reviewer reads the code for each proposal. The reviewer rejects a name that the code
does not support, and a `medium` name that is only a guess. The coordinator applies only the names that
the reviewer accepts.
