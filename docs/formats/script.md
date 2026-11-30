# Task scripts and task tables (banks 0x14 and 0x08)

Decoder: `viewer/src/formats/script/` (`vm.ts` instruction set, `disasm.ts` task file, `manifest.ts`
gTaskManifest, `tasktable.ts` bank 0x08). Formats `taskscript` and `tasktable`.

The game runs level logic as *tasks*. A task is a small bytecode program with its own BSS. The game
loads the tasks of a level (`script_loadLevelTasks`), runs their entry points from `script_runTasks`
and frees them between sections (`script_purgeTasks`). Nothing here executes: the viewer only
disassembles.

## Bank 0x14: one task per id

`script_loadTask(id)` loads `rom_loadPath(&size, 2, 20, id)`
(`src/game/Script/TaskSet/taskset.c`). The task id is the index in bank 0x14. It is also the index in
`gTaskManifest` and the bit number in `gTaskDoneBits`. The file is an `IdRecord` header, the code, then
the data:

| offset | field (`include/structs.h:IdRecord`) | in the files |
|---|---|---|
| 0x00 | `u16 TaskID` | flags only (bits 10-15); `script_loadTask` ORs the id into bits 0-9 |
| 0x02 | `u16 LoadSection` | 0; set to the current level on load |
| 0x04 | `u16 TaskSize` | the file size; `script_allocTaskBss` grows it by the BSS |
| 0x06 | `u16 BSSSize` | bytes of BSS appended at load, 8-byte aligned and zeroed |
| 0x08 | `u16 DataOffset` | start of the data (0 when the task has none) |
| 0x0A | `u16 BssOffset` | 0; set by `script_allocTaskBss` |
| 0x0C | `u16 unkC` | 0 in every file |
| 0x0E | `u16 InitOffset` | entry `TASK_ENTRY_INIT` |
| 0x10 | `u16 RunOffset` | entry `TASK_ENTRY_RUN` (every frame) |
| 0x12 | `u16 PurgeOffset` | entry `TASK_ENTRY_PURGE` (before the task is freed) |
| 0x14 | `u16 DoneOffset` | entry `TASK_ENTRY_DONE` (once its done bit is set) |
| 0x16 | `u16 unk16` | 0 in every file |
| 0x18 | `IdRecord *NextTaskPtr`, `PrevTaskPtr` | 0; the working-set links |
| 0x20 | code | entry `TASK_ENTRY_START` (run when the task is created) |

The flags are `RUN_INIT_ONCE_ONLY` 0x400, `DO_NOT_CLEAR_BSS` 0x800, `PURGE_BETWEEN_SECTIONS` 0x1000,
`SUSPEND_BETWEEN_SECTIONS` 0x2000 (the two runtime flags `TASK_INIT_PENDING` and `TASK_FINISHED` are
never set in the files). The code runs from 0x20 to `DataOffset` (or the end of the file) as one
unbroken run of instructions: a linear sweep lands exactly on the end and on all five entry points in
every task of every ROM. The data is the rest of the file.

## The virtual machine

Source: `src/game/Script/ScriptInterp/scriptinterp.s:script_runTask` (hand-written assembly) and its
tables.

Registers: `s0` the task, `s1` pc, `s2` BSS (`task + BssOffset`), `s3` data (`task + DataOffset`),
`s4` frame pointer, `s5` stack pointer. The stack is `gScriptStack`, 0x1800 bytes, used from
`+0x17FC` downwards. `gScriptResult` is the *result* register, `gScriptPushCount` counts the words pushed for a
call.

**Instruction word** (`u16` at pc):

| bits | meaning |
|---|---|
| 0-5 | opcode; `gScriptOperandSlots[op]` (`src/game/Math/RotateAroundY/rotatearoundy.c`) = 1 + operand count |
| 6 | the first *immediate* operand is 32-bit (read with `lwl/lwr`); all others are 16-bit |
| 13-15, 10-12, 7-9 | addressing mode of operands 1, 2, 3 |

Each operand is one halfword after the word, or a word for the long immediate.

**Addressing modes** (`jtbl_800885D4`, `jtbl_800885F0`, `jtbl_8008860C`):

| mode | operand | value read |
|---|---|---|
| 0 | `s16` offset from the frame pointer | the word at `fp + off`. Locals are below `fp`; `fp+0` holds the caller's `fp`, `fp+4` the return pc, `fp+8..` the arguments (shown as `local_N` / `arg_N`) |
| 1 | `s16` offset into the BSS | the word at `bss + off` (`bss[N]`) |
| 2 | `s16` offset into the data | the offset itself; `push` pushes the address `data + off` (`data[N]`). As operand 3 the interpreter does not read the halfword (it uses a stale register); no file uses that |
| 3, 4, 6 | immediate | the value. The interpreter treats the three alike. The compiler used 3 for code offsets (jump and call targets, relative to the task start), 4 for numbers and 6 for builtin numbers |
| 5 | an ignored halfword (always 0) | the result register. As operand 1 it is a destination only: the handler (`.L150ADC58`) sets the address and skips the halfword but does not load the value, so as a source there (`push`, `retv`, `jmp`, `jz`/`jnz`) it would read a stale register. Operands 2 and 3 (`.L150ADD04`, `.L150ADDB4`) load it. No file uses result as a source in operand 1 |
| 7 | — | past the end of the jump tables; never used |

**Opcodes** (`gScriptOpHandlers`; the mnemonics are the viewer's names for what each handler does; `d`, `a`,
`b` are operands 1-3):

| op | name | effect | op | name | effect |
|---|---|---|---|---|---|
| 0 | `.null` | no handler (0 in the table); never used | 16 | `jz` | if `d == 0` jump to `a` |
| 1 | `add` | `d = a + b` | 17 | `jnz` | if `d != 0` jump to `a` |
| 2 | `sub` | `d = a - b` | 18 | `slt` | `d = a < b` |
| 3 | `mul` | `d = a * b` | 19 | `sgt` | `d = a > b` |
| 4 | `div` | `d = a / b` | 20 | `sle` | `d = a <= b` |
| 5 | `mod` | `d = a % b` | 21 | `sge` | `d = a >= b` |
| 6 | `neg` | `d = -a` | 22 | `seq` | `d = a == b` |
| 7 | `lnot` | `d = a == 0` | 23 | `sne` | `d = a != b` |
| 8 | `not` | `d = ~a` | 24 | `push` | push `d` (the address for a data operand) |
| 9 | `and` | `d = a & b` | 25 | `call` | builtin or script function, see below |
| 10 | `or` | `d = a \| b` | 26 | `retv` | result = `d`, then `ret` |
| 11 | `xor` | `d = a ^ b` | 27 | `enter` | push `fp`; `fp = sp`; `sp -= d` |
| 12 | `shl` | `d = a << b` | 28 | `ret` | `sp = fp`; pop `fp`, pop pc; leave the interpreter when the stack is empty |
| 13 | `sar` | `d = a >> b` (arithmetic) | 29 | `ldx` | `d = (&a)[b]` (word index) |
| 14 | `mov` | `d = a` | 30 | `stx` | `(&a)[b] = d` (word index) |
| 15 | `jmp` | jump to `d` | | | |

Jumps and calls set `pc = task + target`. `call` with a mode-6 operand calls builtin `gScriptBuiltins[n]`
with `a0` = the stack pointer, stores its return value in the result register and resets the push
count. With any other mode it pushes the return pc and jumps (a script function; it starts with
`enter`). Every entry point is a function: `enter N ... ret`.

**Builtins** (`gScriptBuiltins`). `args[0]` is the *last* word pushed:

| n | name | what it does (source) |
|---|---|---|
| 0, 1, 2, 13 | `alwaysTrue0/1/2/13` | return 1 (`src/game/Script/SwarmCmd/swarmcmd.c`). Scripts pass them debug output: builtin 2 gets a string from the data, builtin 1 a value, builtin 13 a string and a value |
| 3 | `start` | `gScriptStartHandlers[class](id, args)` |
| 4 | `end` | `gScriptEndHandlers[class](id, args)` |
| 5 | `query` | `gScriptQueryHandlers[class](id, args[1], args)` |
| 6 | `command` | `gScriptCommandHandlers[class](id, args[1], args)` |
| 7 | `random` | `math_random() % args[0]` (`script_builtinRandom`) |
| 8 | `frameSteps` | `gFrameSteps` (`script_builtinFrameSteps`) |
| 9 | `countUp` | `t = args[0] + gFrameSteps`; 0 when `t` crosses from below 0, 1 when `args[0]` is 0, else `t` (`script_builtinCountUp`) |
| 10 | `countDown` | `t = args[0] - gFrameSteps`; 1 when it falls below 2, 0 when `args[0]` is 1, else `t` (`script_builtinCountDown`) |
| 11 | `fixMul` | `(args[0] * args[1]) >> 16` (`script_builtinFixMul`) |
| 12 | `fixDiv` | `(args[0] << 16) / args[1]` (`script_builtinFixDiv`) |
| 14 | `.null` | 0 in the table; never used |

**Commands.** For builtins 3-6, `args[0]` is a command word: bits 12-15 select the class (table entry
class − 1; class 0 returns 0), bits 0-11 are the id passed to the handler. The handler tables are in
`src/game/Script/CmdTables/cmdtables.c`. The viewer names the class after the handler's file:

| class | name | start / end | query / command |
|---|---|---|---|
| 1 | cutscene | — | `script_cutsceneQuery` / `script_cutsceneCommand` |
| 2 | actor | `script_spawnActor` / `script_removeActor` | `script_actorQuery` / `script_actorCommand` |
| 3 | object | — | `script_worldObjectQuery` / `script_worldObjectCommand` |
| 4 | zone | — | `script_zoneQuery` / `script_zoneCommand` |
| 5 | task | — | `script_taskQuery` / `script_taskCommand` |
| 6 | stream | — | `script_streamQuery` / `script_streamCommand` |
| 7 | sound | `script_playSound` / `script_stopSound` | `script_soundQuery` / `script_actorSoundCommand` |
| 8 | swarm | `script_spawnSwarm` / `script_destroySwarm` | `script_swarmQuery` / `script_swarmCommand` |
| 9 | camera | — | `script_cameraQuery` / `script_cameraCommand` |
| 10 | music | — | `script_musicQuery` / `script_musicCommand` |
| 11 | timer | `script_startTimer` / — | `script_timerQuery` / `script_timerCommand` |
| 12 | trap | — | `script_emptyQuery12` / `script_trapCommand12` |
| 14 | effect | `script_startEffect` / `script_endEffect` | `script_effectQuery` / `script_effectCommand` |
| 15 | misc | `script_initSpringValue` / `script_emptyMiscEnd` | `script_miscQuery` / `script_miscCommand` |

The disassembler collects the `push` operands since the last `call` and shows them as the call's
arguments. When `args[0]` and `args[1]` are constants it names the class, id, opcode and handler (see
"Opcode names" below), and it links these commands to assets:

- task `command` and `query` (class 5): the id is a task id → bank 0x14 (`taskcmd.c:script_taskCommand`,
  `script_taskQuery`: `script_findTask(id)`, `ID_FLAG_BYTE(id)`).
- stream `command` `STREAM_CMD_START` (0): `mp3_startTrack(id)` → bank 0x16 (`musiccmd.c`, `mp3stream.c`).
- cutscene `command` → bank 0x06 (`cutscenecmd.c:script_cutsceneCommand`). The level is the current level
  (the task's manifest level) unless the opcode says otherwise. "Words" is `gScriptCmdWordCount`, the
  number of pushed arguments:
  - `CUTSCENE_CMD_START` (1) starts cutscene `id`. With three words, `a[0]` is the level when it is not an
    object (`(a[0] & 0xF000) != 0x2000`).
  - `CUTSCENE_CMD_CHAIN` (2) chains cutscene `id` (`gNextCutscene = id + 1`, `gNextCutsceneMap` = the level;
    `sequence.c` later starts `gNextCutscene - 1`). The same `a[0]` rule as opcode 1.
  - `CUTSCENE_CMD_START_WITH_CALLBACK` (3) starts cutscene `id` with a callback (`a[0]`, `a[1]`). With five
    words, `a[2]` is the level.
  - `CUTSCENE_CMD_START_GENERIC` (4) starts cutscene `id` of `LEVEL_GENERIC_CUTSCENES`, and
    `CUTSCENE_CMD_CHAIN_GENERIC` (5) chains it.
  - `CUTSCENE_CMD_SET_NO_SKIP` (6, `gCutsceneNoSkip`) names no cutscene.
  When the level argument is not a constant, there is no link. On ECTS a cutscene is a table of files
  one level deeper; the link goes to its first file.

Linked, of the constant calls: US and EU 275 of 278 cutscene commands, all 633 task commands and
queries; debug 268/270 and 558/558; ECTS 221/224 and 455/455. The unlinked cutscene ids are past the
level's cutscene table or name an empty entry.

Many command words come from variables (an object id returned by `start`, kept in the BSS); the viewer
does not track values, so those calls show only the builtin.

### Opcode names

The second argument of a `query` or `command` call (`args[1]`) is the handler's opcode. Each query and command
handler switches on it, and each opcode has its own meaning. The names come from the C:

- `conker/include/conker/script.h` has one enum per handler, next to the handler's prototype: `CutsceneCmd`,
  `CutsceneQuery`, `ActorCmd`, `ActorQuery`, `ObjectCmd`, `ObjectQuery`, `ZoneCmd`, `ZoneQuery`,
  `TaskCmd`, `TaskQuery`, `StreamCmd`, `StreamQuery`, `ActorSoundCmd`, `SwarmCmd`, `SwarmQuery`,
  `CameraCmd`, `CameraQuery`, `MusicCmd`, `MusicQuery`, `TimerCmd`, `TimerQuery`, `MiscCmd` and
  `MiscQuery`. Each member has an explicit value and a comment that says what its case does. The handlers'
  `case` labels and the C callers of `script_query` / `script_command` use the names.
- A name says what the case body does: the fields it writes or reads, or the function it calls. A reviewer
  read each case before a name was accepted. When the code does not show what a value means (an unnamed field
  or callee, or two cases with the same body), the value stays a number. The enum comment lists these values.
- `viewer/scripts/gen.ts` reads the enums into `viewer/src/gen/scriptops.ts`. The class of each enum is the
  index + 1 of its handler in `gScriptQueryHandlers` or `gScriptCommandHandlers` (`cmdtables.c`).
  `opcodeName(cls, kind, opcode, version)` (`vm.ts`) looks a name up for the loaded ROM's version, and
  `SCRIPT_OP` gives code the values by name (only the names that have one value in every version).
- An enum can differ between versions under `#if VERSION` (CONTRIBUTING.md, "Versions"). The generator resolves
  the conditionals for each version (`viewer/scripts/versioncond.ts`) and writes the US names in `names` and the
  names of each version that differs in `byVersion`. It stops on a conditional that it cannot evaluate. One case
  differs now: `MiscQuery` in EU, where query 20 is `MISC_QUERY_CHARACTER_COUNT` (the number of actors of
  character type a[0]) and the spring-value query `MISC_QUERY_SPRING_VALUE` is 22 (20 in the other versions).
- The listing shows the name and keeps the number: `zone#0x026 ZONE_CMD_ENABLE (op 0) -> script_zoneCommand`.
  An opcode without a name shows as before: `object#0x026 op 22 -> script_worldObjectQuery`.
- `viewer/test/script.test.ts` reads each handler's C for each version and checks that every name of that
  version is a `case` of its `switch (opcode)` (or an `opcode ==` test), and that no numbered case has a name.

| class | enums | named |
|---|---|---|
| 1 cutscene | `CutsceneCmd`, `CutsceneQuery` | 6, 5 |
| 2 actor | `ActorCmd`, `ActorQuery` | 135, 94 |
| 3 object | `ObjectCmd`, `ObjectQuery` | 19, 16 |
| 4 zone | `ZoneCmd`, `ZoneQuery` | 6, 13 |
| 5 task | `TaskCmd`, `TaskQuery` | 22, 19 |
| 6 stream | `StreamCmd`, `StreamQuery` | 3, 1 |
| 7 sound | `ActorSoundCmd` | 3 (the query always returns 0) |
| 8 swarm | `SwarmCmd`, `SwarmQuery` | 2, 1 |
| 9 camera | `CameraCmd`, `CameraQuery` | 25, 5 |
| 10 music | `MusicCmd`, `MusicQuery` | 7, 2 |
| 11 timer | `TimerCmd`, `TimerQuery` | 3, 1 |
| 12 trap | none | no opcodes: the query returns 0, the command traps |
| 14 effect | none | no opcodes: the second argument is a phase that each effect id reads in its own way |
| 15 misc | `MiscCmd`, `MiscQuery` | 26, 19 (EU 20) |

That is 433 names. Of the US scripts' 4772 query and command calls with a constant class and opcode, 4709 get a
name. The values that stay numbers are listed in [open-questions.md](open-questions.md#s1-script-opcode-meanings).

The camera opcodes (class 9) are not the `CamCmd` types of `Camera.cmd`, which the zone cameras run
(`camera_runCommand`).

**Data.** The data holds what mode-2 operands point at. In the retail ROMs it is only debug strings
(NUL-terminated, some with ANSI colour escapes), padded with zeros to the file end. The decoder splits
the data at every referenced offset; a NUL-terminated run of text becomes a string, other runs words or
bytes. Zero bytes after a string count as padding.

## gTaskManifest (game `.data`)

`ResourceDescriptor gTaskManifest[RESOURCE_COUNT]` (`include/conker/script.h`,
`src/game/Script/CmdTables/cmdtables.c`), 0x14 bytes each: `name` (or NULL), `packedId`, `levelId`,
`packedSpawnPoint`, `dependencies`, `relatedDependencies` (lists of task ids ending in 0xFFFF).
`script_areTaskDepsDone` loads a task only when its dependencies are done; `script_markRelatedTasksDone`
marks the related tasks done. The handler tables follow the manifest, so on US the manifest is the 204
records before `gScriptStartHandlers` (generated symbol). On other versions the decoder finds the four
handler tables by their pattern of null entries, or the longest run of valid records. Found: US and EU
204 records, debug 202 (from `game_data` VRAM `0x8005B0F0`, `conker.debug.yaml`; some debug lists are
NULL), ECTS 180.

**ECTS** (ROM evidence only). Its record layout differs, and `conker.ects.yaml`'s `game_data` VRAM
(`0x8018C0E0`) does not fit. The records are 0x1C bytes:

| offset | field |
|---|---|
| 0x00 | `char *name` |
| 0x04 | `s32 packedId` |
| 0x08 | `u16 levelId` |
| 0x0A | `u16 packedSpawnPoint` |
| 0x0C | `u16 unkC` (often equal to `levelId`) |
| 0x0E | `u16 unkE` (0 or a packed spawn point) |
| 0x10 | `u32 unk10` (0, 0x01000000 or 0x02000000) |
| 0x14 | `u16 *dependencies` |
| 0x18 | `u16 *relatedDependencies` (one record has NULL) |

What reads the packed fields (US C): `script_findTaskIndex` matches `(packedId & 0x1FFFFFFF) + 1` and
`script_getTaskSpawnPoint` returns `packedSpawnPoint & 0xFFF`. The only caller of `script_getTaskPackedId` is the debug
task menu (`game/Debug/TaskMenu/taskmenu.c`), which draws a "." line above a task whose bit 31 is set: a group mark.
No code reads bits 29 and 30 or bits 12-15 of the spawn point (every read of `gTaskManifest` is in `tasktable.c`,
`viewer/scripts/triage/xref.ts ../conker/build gTaskManifest script_getTaskPackedId`).

ECTS stores its game `.data` flat in the ROM at VRAM = ROM + 0x7FE59470. The evidence: six `lui`/`addiu`
pairs in its game code load 0x8006D40C, which is ROM 0x213F9C + 0x7FE59470. A run of 180 such records
starts there; ECTS's bank 0x15 has 180 tasks. With that mapping, every list pointer lands on a list that
ends in 0xFFFF, and every name pointer lands on a string. For 101 of the 107 names that ECTS shares with
US, `levelId` and `packedSpawnPoint` are equal to the US record's.

The names are game text. The viewer shows them, but they are never written to the repository.

## Bank 0x08: task tables

Bank 0x08 holds one table (`t/8/0`) with one file per front-end category (`gMenuListCategory`, 9).
`script_loadResourceTable(category)` loads `rom_loadPathTable(0, 0, &count, 3, 8, 0, category)`: the file
is itself a `RomTableEntry` table (offsets relative to the file, bit 31 of `info` on the last entry).

- Slot 0 is not read (its `info` is overwritten with the slot count). In the files it is a
  NUL-terminated string, the category's title.
- Slots 1.. are resource blocks. Each block starts with a `RelocPair {s32 offset; u32 flags;}` list
  (bit 31 of `flags` ends it). Every offset becomes a pointer into the block and `flags` is masked to 28
  bits. The block is then read as `LoadedResource {s16 *unk0; u32 unk4; s16 *dependencies; u32
  dependencyCount}`. The stored `dependencyCount` is a byte size, halved on load. Every block of US, EU
  and debug has two fixups of one halfword each. ECTS blocks have three: a NUL-terminated scene name
  first, then the same two lists (the decoder reads the name and shifts the lists).
- `script_areResourceDepsLoaded` makes a row selectable when every dependency's done bit is set, and
  returns `dependencies[0]` and `unk0[0]`. `save_startListSelection` (`frontend.c`) starts
  `dependencies[0]` at its manifest level and spawn point and sets `unk0[0]` as player stat 9 and
  `gSavedScore` (the score).
- The slot count of each category matches `gMenuListCategorySizes` (`frontend.c`, rows per category) on US, EU and
  debug (not checked on ECTS).
- The gaps between blocks are zero fill (8-byte alignment).

## Versions

| version | bank 0x14 | bank 0x08 | manifest |
|---|---|---|---|
| US | 203 tasks, all decoded, no warnings | 9 | 204 records |
| EU | 203 | 9 | 204 |
| debug | 201 | 9 | 202 |
| ECTS | 180 (its bank 0x15) | 9 (its bank 0x09) | 180 records (0x1C bytes each) |

The same instruction set decodes every task of every ROM. The bank numbers of debug and ECTS differ
(`viewer/src/formats/datakit/bank.ts`).

## Open questions

See [open-questions.md](open-questions.md#scripts-and-tasks).
