# zone_updateActor (debug), closeout round 2, F6 (2026-12-02)

Finding 1. The debug form (10597) keeps unk127, cam and z in callee-saved registers. The ROM keeps them in memory.
Explicit empty `case ZONE_TYPE_x:` labels in the outer switch (the 14 zone types with no work, one `break;`)
flip this: 10597 to 185. Five separate `case x: break;` lines also flip it. Four do not. The jump table is the
same, because those types already go to the end of the switch. This replaces A8's `if (1) {}` blocks.
File: zonestate.c.grouped-cases-185.

Finding 2. The residue at 185 is one register swap: y/prev in s5 and base in s4 (ROM: s4 and s5).
The permuter (fakes allowed, 15k iterations) found one empty `if (!prev) {}` after
`gActorLastZoneBox[idx] = i + 1;` in the first loop: score 0. File: zonestate.c.zero-with-fake,
permuter output: output-40-1-zero-with-empty-if (permuter score 40 is the idiom tool's 0).

Tried without gain at 185: a separate y local, base = 0 in other places, `base >= gZoneCount` tests,
`i = base += 64`, k declared in the loop, no braces on the WARP case, `prevBits = *++prev`.

Finding 3. The empty `if (!prev) {}` also gives 0 after the `mask[k] &= ...` loop and in the else block after
`*word ^= ...`. Before the store or after `bestUnk18 = ...` it gives 632 / 481. A natural-only permuter run
(fake passes off, 12k iterations) found nothing below 220.
Landed form: branch closeout2-f6-zone (982c44a20): cases for all versions, the fake under `#if VERSION == VERSION_DEBUG`.
US, EU, debug, ECTS ROMs OK in an incremental build. zonestate:.data also leaves the list (debug OK).
symbol_addrs.debug.txt gets `D_800DF0E0 = 0x800BFA48;`.
