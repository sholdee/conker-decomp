# Three Clang array warnings in the US port

Port edits name the N64 neighbour at the frame timer and at the debris draw (2026-12-15). The line calculation needs no
change. None of the three sites copies unused bytes, so none needs a slot as in
[question 64](../questions.md#question-64).

| Clang site | Kind | Access on the N64 | Result |
| --- | --- | --- | --- |
| [mainloop.c:661:25](../../../conker/src/game/Game/MainLoop/mainloop.c#L661) | C | Index 10 reads four bytes immediately after the ten floats in `gFrameDeltaHistory`. | The word is `gTickRemainder`. It affects frame timing. |
| [mathutil.c:1553:14](../../../conker/src/game/Math/MathUtil/mathutil.c#L1553) | A | Index −3 points 12 bytes before the one-element array `tBuf`. | The only caller always supplies storage. No access occurs. |
| [spindebris.c:215:17](../../../conker/src/game/Particle/SpinDebris/spindebris.c#L215) | C | Index −8 writes two bytes 16 bytes before the start of `gVtxMorphCache`. | On the N64 the write sets `gDebrisPrimAlpha`. It controls commands for the next particle. |

The Release build suppresses game warnings with `-w` (`port/CMakeLists.txt`). `port/ci.sh` runs `census.py` and
`warnlimit.py` separately. Clang 18.1.3 reproduced these three `-Warray-bounds` warnings with the census command
(`-m32 -O0 -Wall`). The fourth warning, in `materialscroll.c`, is [question 36](../questions.md#question-36).

The addresses come from `conker/symbol_addrs.us.txt` (`gFrameDeltaHistory`, `gTickRemainder`, `gDebrisPrimAlpha`,
`gVtxMorphCache`). The US linker map of a US build lists the same addresses. Both host builds select `VERSION_US`.

## Frame timing

`game_processMessage` calls `game_beginFrame`, which calls `game_updateFrameTiming` (`mainloop.c:163,340`). When
`gFrameRateDivider` is 0, time runs normally. A divider of 1 freezes time. Only values 2 through 255 reach index 10.
Level start sets 0 and the fade code sets 1 or 0 (`levelstart.c:163`, `fade.c:74,110`).

One other writer accepts a byte from a cutscene. `cutscene_dispatchEvent` calls `cutscene_handleEvent1` for type 5,
command `0x74` ([seqevents.c:606](../../../conker/src/game/Cutscene/SeqEvents/seqevents.c#L606) and
[1159–1160](../../../conker/src/game/Cutscene/SeqEvents/seqevents.c#L1159)). It assigns signed `unk5` to the unsigned
divider. Inputs 2 through 127 and −128 through −1 select the read. The event data decides whether that value survives
until the next timing call.

The ten floats occupy 40 bytes from `0x800BE5E8`. The cast to `u32 *` keeps the four-byte step.
The load starts at `0x800BE610`, exactly at the array end.
The routine adds the saved remainder to the ticks and compares the sum with the divider.
That test controls `gFrameTicks` and the next remainder. The ticks feed `gFrameSteps` and `gTotalTicks`.
The oracle compares the steps, total ticks and remainder (`port/oracle/state.us.tsv:9–18`).

## Closest point on a line

Only [math_closestPointOnSegment](../../../conker/src/game/Math/MathUtil/mathutil.c#L1525) calls
`math_closestPointOnLine`. `particle_buildRayBeamQuad` and `sight_buildBeamQuad` pass 0 to the segment routine. It
replaces 0 with the address of its own local float before the call. `beam_drawLightning`, `effect_buildBoneBeamQuad` and
`flamethrower_buildFlameLineQuad` already pass local addresses.

Clang sees the constant `&tBuf[-3]` inside the line routine. It warns without using the callers to rule out a null
pointer. The matching comment identifies a stack slot at `sp+0x10`, outside the global map. No recording can take this
branch through these callers.

## Spin debris

[effect_drawObjectGroup](../../../conker/src/game/Effects/ObjectList/objectlist.c#L599) calls
`particle_beginSpinDebrisDraw` and then `particle_drawSpinDebris` for types 8, 9, 12 and 89. Level update hook 8 calls
`prop_levelUpdateMusicAndDebris`, which can spawn type 8 (`linkedspinners.c:105–113`). Zone subtype 9 calls
`swarm_spawnEffect` through `zone_updateMiniShape`. For speed at least 12, `particle_spawnGroundChunks` can spawn type
9.

Types 8 and 9 can return early if the particle lies outside the view. Types 12 and 89 skip that test. The begin hook
sets the cached alpha to −1. The first visible particle always differs because its alpha is an unsigned byte. Each
change emits a pipe sync and a primitive color command before the store.

The cast to `s16 *` makes each step two bytes. Subtracting 16 from `0x800DD460` gives `0x800DD450`, the start of
`gDebrisPrimAlpha`. The next draw reads that variable at line 208. Equal alpha skips both commands. This changes the
display list. It does not establish a pixel difference.

The port does not keep this layout. Before the port edit, the index −8 store in Clang Release landed on the low two
bytes of the float `gAimOverrideYaw` (`aimupdate.c:7`). `gDebrisPrimAlpha` stayed −1, so the port emitted the sync and
the color command for every particle. The only reader of the yaw, `aimupdate.c:2036–2038`, moves the eye texture, so a
corrupt read could change the picture but not STATE. The port edit ([question 40](../questions.md#question-40)) changed
the store to write `gDebrisPrimAlpha` by name.

## Evidence from replays

A probe build of the Clang Release port (2026-12-15) counted both sites over the 14 recordings of the strict replay,
with the float trap on. All 14 replays matched every STATE record.

- Frame timing: `game_updateFrameTiming` never ran with `gFrameRateDivider` at 2 or more. The divider is 0 in every
  STATE record of the references.
- Spin debris: the store ran 66,740 times in cog, 41,363 in barnref and 10,395 in seg11, and in no other segment.
  After every store the yaw differed from the last value the game wrote. In cog (240 stores) and barnref (301) the
  store came while a written yaw waited for its reader. None of the 96,302 reads of the yaw saw a corrupt value.

The Debug replays report no sanitizer stop at these lines. That does not show that the store
never ran: in a current Clang Debug build the store lands in padding that the address sanitizer does not check.
