# Matching a function (mw workflow)

Goal: replace one `#pragma GLOBAL_ASM(...)` stub with C that compiles (IDO 5.3, `-O2 -g3`,
mips2) to the EXACT original bytes. The verdict is the whole code bin's sha1 — nothing else.
Commands run from the repository root. `$CONKER_WS` is the workspace directory (default
`~/conker-ws`; see "Paths" in AGENTS.md).

**First, claim the function:** `mkdir -p "$CONKER_WS/.claims" && mkdir "$CONKER_WS/.claims/FUNC"`. If that fails because the
directory exists, another agent owns FUNC: do nothing else and stop at once with status
BLOCKED and note "claimed". (A coordinator running two fleets over one list relies on this.)
Exception — stale claims: if nothing in `$CONKER_WS/FUNC/` (checks.jsonl, the workspace C file, my/)
has changed in the last 30 minutes (`find "$CONKER_WS/FUNC" -newermt "-30 min" | head`), the owner
died (e.g. a usage-limit pause); `touch` the claim dir and continue as the new owner.

## Loop
```
python3 tools/mw.py new FUNC        # private workspace $CONKER_WS/FUNC (main tree is never touched)
#   edit  $CONKER_WS/FUNC/conker/src/<file>.c   — replace the stub line for FUNC with C
#   read  $CONKER_WS/FUNC/target.s (target asm), $CONKER_WS/FUNC/m2c.c (machine draft — types are guesses)
#         $CONKER_WS/FUNC/prev.c if present: an earlier attempt's best C (often close — start from it)
python3 tools/mw.py check FUNC      # ~2s: build + link + sha1; prints RESULT: MATCH | DIFF | BUILD-FAIL | STUB
                                    #   -q = summary only; a link failure still shows the object diff
python3 tools/mw.py land FUNC       # only after RESULT: MATCH — merges into main, re-gates, commits
python3 tools/mw.py batch FUNC a.c b.c …   # try whole-file variants in parallel, one summary line each
python3 tools/mw.py objdump FUNC    # your build's disassembly (with relocations)
python3 tools/mw.py reset FUNC [--all]     # restore the file(s) from the pristine base
python3 tools/mw.py similar FUNC    # matched TWINS (same code modulo symbols/regs/imms) — check FIRST
python3 tools/mw.py note FUNC "…"   # ledger ($CONKER_WS/FUNC/notes.md): record each hypothesis and its result
```
**If `land` prints LAND-FAIL after your check said MATCH**, look at the cfe errors it prints. They are
almost always a declaration that another function landed into the same file after your workspace
was made (a `redeclaration of X`, `Incompatible type`, a typedef that now exists twice). Your MATCH is
real, so do not stop: copy main's current file (`conker/<file>` in the main tree) over your workspace file,
put your function back in place of its GLOBAL_ASM stub, make the declarations agree (prefer the
type the definition uses; keep main's existing declarations if they are compatible), re-run
`check` until MATCH, then `land` again. Never leave a matched function unlanded.

Before writing anything, run `similar`: a matched twin's C is the fastest start (copy it,
adapt names/constants, declare this function's own data). Read `mw.py note FUNC` (the ledger)
when resuming, and append one line per hypothesis family you try (what, result) so the next
agent does not repeat dead ends.
Judge progress by the `ROWS:` line (structural / register-only / immediate counts), not the
asm-differ `CURRENT` score, which is not monotonic. Get structural to 0 first. When only
register-only rows remain and ~15 focused tries make no progress, stop and report it with the
ledger up to date: register allocation residue needs a different approach, not more variants.
`check` output: a `DIFF:` summary line (words equal, size, first mismatch offset) and an
asm-differ table: left = TARGET, right = CURRENT (your build), with `r` = register-only diff,
`i` = immediate diff, `|` = different instruction, `<`/`>` = missing/extra instruction.
The `CURRENT (N)` number is the diff score (lower is closer; 0 with RESULT: DIFF means the
function is right but something ELSE in the bin changed — e.g. a new literal in .rodata).

## Rules
- Edit ONLY files under `$CONKER_WS/FUNC/conker/src/` and (sparingly) `include/`. Prefer
  local `extern`/prototype/struct declarations at the top of your own `.c` file. A shared
  prototype in a header that is provably wrong (the callee's asm shows the real
  param widths) may be corrected there — `land` re-gates the whole ROM, so a change that alters
  any other function is rejected. Never edit asm/, Makefile, yaml, tools.
- Never add a `#pragma GLOBAL_ASM`. Other stubs in the same file stay as they are.
- Keep ALL scratch files (variants, scripts, notes) inside your own workspace, e.g.
  `$CONKER_WS/FUNC/my/`. Never use /tmp or the session scratchpad: other agents share them and
  overwrite each other's files.
- Scripted variant sweeps (`mw.py batch`, generators) are fine, but keep each sweep to a few
  hundred variants; the machine is shared by many agents. Stop and report REGALLOC instead of
  brute-forcing register-only residue.
- C89: all declarations at the top of a block. No `//`-only tricks needed (`-Xcpluscomm` is on).
- Literals are fine: write float/double/string literals naturally (`10000.0f`, `"name"`). The
  build retargets every .rodata reference in your object to the ROM's original address
  (tools/rodata_extern.py), using the original instruction at the same offset. Do NOT replace a
  literal with `extern f32 D_...` — IDO allocates registers differently for a global load.
  Use `extern` only for genuine globals/tables the function indexes or that are not literals.
  Write floats at FULL precision (`0.1290000081f`, not `0.129f`) — recover the decimal from the
  ROM word. `check` prints `LITERALS:` when a literal differs from the original rodata word.
- Statics are fine: a function-local or file-level `static` (e.g. `static u8 D_800900D4;`) links —
  the build retargets references into the object's own .data/.bss to the ROM's original address
  (tools/rodata_extern.py). Name each static `D_<ADDR>` with its original address (read it off the
  target's %hi/%lo); an unnamed one is placed from the original instruction pair only once the
  function matches. Use a static only where the target shows one (e.g. a lui on every access).
- Switches are fine: write a normal `switch`. The build retargets the compiler's jump table to
  the ROM's original table (tools/rodata_extern.py), so case order/density must make IDO
  emit the same table (same first case and length — read them off the target's `sltiu`/`addiu`).
- Do not stop at "close". A function is done only at RESULT: MATCH (then land it).

## Method (works for big functions)
1. Read target.s fully. Note the frame size (`addiu sp,sp,-N`), saved regs, calls, loops
   (backward branches), and the `D_` globals touched.
2. Start from m2c.c, clean it into plausible source (real types, struct field names via
   casts or a local struct typedef, loops instead of gotos). Get it to BUILD first.
3. Fix STRUCTURE before registers: control flow, call order, loads/stores, instruction
   count. Work top-down from the first mismatch; re-check after each edit (it is cheap).
4. Then registers/scheduling: variable declaration order, temporaries, expression
   ordering, `s32` vs `u32`/`s16`, combining/splitting statements. Frame-size diffs: unused
   or extra locals. `check` prints `FRAME:` when the stack size differs. Under `-g3` every named
   scalar local gets its own 4-byte stack slot in declaration order even when it lives in a
   register (`register` does not avoid it); arrays/structs are sized as declared; a float passed
   in a GPR (`mfc1` to a0-a3) or a comparison result passed as a stack argument can reserve
   extra unused words. Use `-U 1000` to see every sp offset unfolded.
5. Diagnostic probes that are deliberately WRONG C (a changed constant, a `? 3 : 5` to see what
   moves) must use `mw.py check FUNC --probe` / `mw.py batch FUNC --probe …` so they are never
   recorded as your best attempt. If a wrong version got recorded anyway, restore your correct
   file and run `mw.py best FUNC --reset`.
6. Your best version is kept automatically: every check that beats your best so far is
   snapshotted to `best/file.c` in the workspace and to the local `.nearmiss/` store (nothing is ever
   lost, and a later attempt starts from it). Still, don't wander away from your best — restore
   from `best/file.c` when a line of attack fails.
7. After one failed sweep of a hypothesis family (e.g. statement orders), switch families
   instead of repeating it; record the sweep in the ledger.

## Idiom stage (residue: before the permuter)

When the structure of the function matches and only registers, stack slots, statement order or a delay slot
differ, run the idiom stage before decomp-permuter. `tools/idiom/idiom.py` applies the cookbook's idioms as
source rewrites, one at a time and in pairs. It scores each form with the permuter's scorer (stack diffs on).
The rules write natural C only: no pad, no empty statement, no `goto` label, no cast, no copy of a local. A run takes
about 20 seconds. `tools/idiom/README.md` has the install steps (ast-grep, pinned) and the reference.

```
python3 tools/idiom/idiom.py target OBJECT FUNC path/to/your/file.c   # the form to start from; default --version debug
python3 tools/idiom/idiom.py run FUNC                                 # $CONKER_WS/idiom/runs/FUNC/
python3 tools/idiom/idiom.py asmdiff FUNC                             # the target rows that still differ
python3 tools/idiom/idiom.py object WORKSPACE OBJECT                  # whole object against the main tree's build
python3 tools/idiom/idiom.py layout FUNC                              # the file-level rule: places of data definitions
```

How to read a run:
- The run first prints the closest precedents of the residue (`tools/idiom/index.py`): recorded cases whose asm
  diff has the same shape, and how each ended. "matched with natural C" names the rules that found the form, and
  the run tries those first. "only a device matched" and "NOT a match" tell you what others already found. Read
  the folder that the line names before you spend checks. After your own gate result, record the case with
  `index.py add`.
- The last line gives the start score, the best score and the rule chain. `zero-NN.diff` and `best.diff` show the
  form as a diff of the function. `summary.json` has the numbers for each rule.
- The score is the permuter's score with relocation symbols masked. The ROM asm names a folded address by itself
  where C has symbol + offset, and the permuter's own score (`raw`) counts that as a register difference.
- A form that is better but not zero is a starting point for more work by hand, or for the permuter.

A zero is a candidate, not a match. Do these steps for each one:
1. Write the form into your workspace and run `idiom.py object`. The stage scores the function alone, and a
   form can change a later function of the same file (a used local in one function changed the vertex reloads
   of the next one).
2. Run `cw.py check`, with the function's line off the list.
3. Judge the form. It must be code that Rare plausibly wrote: CONTRIBUTING.md, "Code that exists only to
   match", and tools/CASTS.md. A new local must hold a value that the code reads. An `#if` must be a difference
   that the ROMs show. If only the score explains the form, do not land it. Leave the function listed and save
   the form in `$CONKER_WS/permuter-results/<object>/<function>/`.

**Matches alone, differs in its object.** IDO's code generator carries tree memory from one function of a file to
the next, and each initialized data definition at file scope is one tree node of the function after it. So the
place of a definition between functions can decide a later function's code, with no change of data. `idiom.py
layout` moves the definitions (just before their first readers, and the other places that keep the `.data`
order and pass no static), keeps only layouts whose data is the start form's, and scores every function of the
object in each version; a zero must also have the main tree's code with every relocated immediate. It found
`beam_drawBolt`'s match from the old layout. tools/idiom/README.md, "The file-level rule", has the rules of a move
and how to read a run.

When the stage finds nothing, run the permuter from the stage's `best.c` (AGENTS.md, "Permuter results"). When
a person finds a form that the stage missed, add it as a rule (tools/idiom/README.md, "The rules").

## Register allocation trace (register-only residue)

When every instruction and its order already match and only registers differ, use this method. IDO's global
optimizer (uopt) can print a listing of how it gave out the registers: the live ranges, their priorities and
the order of the colouring. The listing tells you why a value has its register. It also shows which change of
the C moves the value. Then you change the C on purpose, not with blind sweeps. Use it before the permuter,
and again after a permuter run that stops on register residue.

**Setup (one time).** The image's uopt cannot write the listing: the recompiled C library stops (assert) in
`ecvt` and `fcvt`, which uopt uses to print numbers. `tools/uopt-trace/build-uopt.sh` builds uopt again from
the same recompiler release (ido-static-recomp v1.2, as `tools/toolchain/Containerfile`) with
`tools/uopt-trace/cvt.c` in place of the two stubs. Only uopt changes. For boltchain.c its ucode output is
byte-identical to the image's uopt. Use it for listings only, never for the build, and do not commit the binary.
```
git clone -b v1.2 https://github.com/decompals/ido-static-recomp "$CONKER_WS/uopt-trace/recomp"
podman exec conker-tc bash "$PWD/tools/uopt-trace/build-uopt.sh" "$CONKER_WS/uopt-trace/recomp" "$CONKER_WS/uopt-trace"
```

**Listings.** `ut.sh` runs cfe and the new uopt on a preprocessed file, with the flags that cc gives a game
file. Make the input with the idiom stage's `target` command (it writes `base.c`). Mode 5 lists the live ranges
with their priorities. Mode 6 lists the colouring order. Both need the new uopt. The image's uopt stops at once
in mode 5. In mode 6 it stops at the end of the file, and the listing loses its last part.
```
python3 tools/idiom/idiom.py target OBJECT FUNC path/to/file.c         # $CONKER_WS/idiom/targets/FUNC/base.c
B="$CONKER_WS/idiom/targets/FUNC/base.c"; U="$CONKER_WS/uopt-trace/uopt"
podman exec conker-tc bash "$PWD/tools/uopt-trace/ut.sh" "$B" "$CONKER_WS/uopt-trace/FUNC-5" 5 "$U"
podman exec conker-tc bash "$PWD/tools/uopt-trace/ut.sh" "$B" "$CONKER_WS/uopt-trace/FUNC-6" 6 "$U"
python3 -I tools/uopt-trace/lr5.py "$CONKER_WS/uopt-trace/FUNC-5/uoptlist" FUNC [NAME=VARIABLE ...]
python3 -I tools/uopt-trace/col.py "$CONKER_WS/uopt-trace/FUNC-6/uoptlist" FUNC [NAME=VARIABLE ...]
```
`lr5.py` prints one line per live range, highest priority first. `col.py` prints the colouring log in uopt's
order, as `bit/range -> register`. Each line writes out the range's expression. A variable is `M<offset>` (a
local: the scalar locals get -4, -8, ... in declaration order), `P<offset>` (a parameter's home: P0, P4, ...) or
`R<n>` (a register, for example R2 for the return value). `{n|m}` is an operand with no line in the table, for
example a constant. `NAME=VARIABLE` (`len=M-8`) puts your names in the output. The scripts name the listing's
register numbers: 1-22 are v0, v1, a0-a3, t0-t5, ra, s0-s7, fp, and 24-35 are f0, f2, f12-f30. We checked 1-14
and 24-35 against compiled code.

**How to read them.** We checked these rules in our listings of boltchain.c and screensprite.c.
- A live range is one variable or one common expression over the basic blocks where it is live. A variable that
  two switch cases use is one range, so its register must be free in both cases.
- Priority (`adjsave`). The listing's value fits this formula. Each block where the range is live gives
  loads + stores. For a block that needs a load (`L`), subtract 1. For a block that needs a save (`S`),
  subtract 1. Multiply by 10 for each loop level around the block. Add the blocks and divide the sum by d.
  Let n be the live blocks + the reached blocks (lr5's `n=`). For n <= 2, d is n. For a larger n, d is
  `((n - 2) >> 2) + 2`, so d steps up at n = 6, 10, 14, 18, ... One more use raises the priority. One block
  more lowers it only where n crosses a step. The formula gave the listing's value for 548 of the 580 ranges
  in the two files. The others are of three kinds. A split range shows its last piece with an older
  priority. The record of a return register (R2, R32) and a range with no table entry can show values
  that the formula does not give.
- Order. uopt colours the integer ranges marked `constrained` first, from the highest priority down. A tie
  goes to the lower bit number. Then it colours the float ranges in the same way. The `unconstrained` ranges
  do not follow that order. A range with a negative priority is `not colored (-ve save)`: it
  stays in memory. This order held in 85 of 86 cases (one function and one register class each). The
  exception was a split range.
- Register. `forbidden` lists the registers that a range cannot take. Of the other registers that no
  interfering, already coloured range holds, a constrained range takes:
  1. the register that one of its blocks asks for. This is the register in lr5's block column, for example a
     parameter's incoming a0.
  2. when no block asks, the first free register in the order v0, v1, a0-a3, t0-t5 (f0, f2, f12, ... for
     floats).
  3. some ranges take the first free s register (f20 and up for floats) instead. In our listings these are
     values that are live over a call. We have not checked that rule.

  This gave the listing's register for 121 of the 123 constrained integer ranges of boltchain.c and for all 49
  of screensprite.c.
- uopt deletes dead stores before it colours, but it keeps the compare of an empty `if (x) {}`. A dead
  assignment changes nothing. An empty test adds a use of `x`, and its operands hold registers in that block.
- Each case label is a basic block of its own. Removing a label that equals `default` changes n (and maybe the
  divisor) of every range that reaches it. The jump table stays the same.
- A block can end in straight code, with no branch (screensprite, after the `texWidthF` statement). We have
  not checked the rule that puts the end there.

**Worked examples (debug closeout, round 3).** Notes and listings: `$CONKER_WS/permuter-results/<object>/<function>/`.
- debug_dumpDlRange: one variable holds G_DL's segment number and G_MOVEWORD's data word. In G_MOVEWORD, `w0`,
  `w0 >> 16` and `w0 & 0xFFFF` are live with it (v0, v1, a0), so it takes a1 in both cases. The G_DL case
  reads `w0` in an empty test (`if (inRange && w0) {}`). Then `w0`'s range interferes with `w1` there, and
  `w1` takes v1 as in the ROM.
- sprite_drawScreenSprite: the texture's width and height both had priority 0.75 (3 uses over 11 and 12
  blocks). The tie went to the lower bit, so the width took a0, the ROM's register for the height. An empty
  `if (gEffectTextures[sprite->info.texture].height) {}` gives the height 4 uses, so 4/4 = 1.0. Then the height
  takes a0, the width a1 and the rest of `vp` a0. One form for debug, US and EU.
- blood_spawnFatalHit: owner, list and `&position` had the same priority (1.5714 = 11/7), and owner and list won
  on the lower bit. `&position` has an n that is 1 lower than theirs, with the same d. Remove one case label in
  a group that all three reach (`case 1: case 12: default:`). Then `&position`'s n is just below a step of d
  and theirs is on it. Its d is now smaller, so it wins. The jump table and the US bytes do not change.

**Measure in the real file.** A listing only guides you. `ut.sh` reads a preprocessed copy without line markers.
The code also depends on things that the listing of one function does not show. At -g3 the line placement
matters. The .bss order depends on the number of declarations in the headers. Some residue depends on the
earlier functions of the same file, and this trace does not show it ("Code generator trace"). A form is a
result only after `idiom.py object`, `mw.py check` or `cw.py check` in the real file and the real build.

## Expression table order (hoisted code, spill slots, ties)

Use this when the instructions are right but a block holds them in another order, a value has another stack
slot, or a tie of the colouring goes the other way. The cause can be the order of uopt's expression table, not
the statement itself.

**The table.** For each function, uopt keeps a table of the variables, expressions and stores of its code. The
number of an entry is its bit, the `bit` column of the listings ("Register allocation trace"). uopt gives an
entry its bit at its first place in the code, from the top. A later use of the same expression, in any block,
uses the same entry. Copy propagation (uopt reads the source of a copy in place of the copy) builds new entries
for the expressions that it rewrites, and these get the highest bits of the function.

**What follows the bit order.**
- Hoisted code. Code motion moves expressions and stores to the end of an earlier block, for example the
  pre-header of a loop. uopt writes them there in ascending bit order.
- Spill slots. Each register candidate gets a stack temporary. uopt gives them out in ascending bit order: a
  candidate takes the lowest temporary that no candidate with a lower bit holds in the same blocks. The first
  temporary has the highest address.
- Colouring ties. Of two ranges with the same priority, the lower bit takes its register first ("How to read
  them", "Order").

How sure we are: the tie rule is part of the colouring order, which held in 85 of 86 cases (above). The hoisting
rule and the copy propagation rule agree with the listing of hud_drawMultiplayerHud (the example below). We have
not checked them in another function. The spill slot rule is unconfirmed: it comes from a simulation over a mode-5
listing that only approximates the blocks of each candidate (`tsim.py` in the example's folder), not from a listing
that shows the slots.

**Read the order.** Make a mode-5 or mode-6 listing as in "Register allocation trace". `table.py` prints the
table in bit order. A store is an entry too: `str(k,{0|1})` is `k = 0`, and `{n|m}` is an operand with no
entry, such as a constant. A store has no live range, so `lr5.py` and `col.py` do not show it.
```
python3 -I tools/uopt-trace/table.py "$CONKER_WS/uopt-trace/FUNC-6/uoptlist" FUNC [NAME=VARIABLE ...] [--grep TEXT]
```
Find the entries of the instructions that differ. In the ROM they come in the bit order of the original. Then
change the C so that an entry gets a lower or a higher bit, and check each form in the real build:
- Lower: the expression comes first in an earlier statement that the code has anyway. For example, pass a
  variable where the code wrote the expression. Copy propagation puts the expression back, but its entry now
  exists at that place.
- Higher: write the expression in a form that has no entry yet (`y << 2` where `y * 4` has one), or move the
  statement that first makes it. A copy of a local that only one statement reads makes the expressions of that
  statement again, at the end of the table. Such a copy is a device (CONTRIBUTING.md, "Code that exists only to
  match"): use it only when no natural form works.
- A store: its place decides its bit. An assignment after an `if` can be hoisted into the block before the
  `if`, where it comes out in bit order with the other hoisted code. Before the `if`, it is a statement of
  that block and comes first.

**Worked example: hud_drawMultiplayerHud (debug, closeout round 3, 1389 diff rows to 0).** Notes and tools:
`$CONKER_WS/permuter-results/game/Hud/PlayerOverlay/playeroverlay/hud_drawMultiplayerHud/closeout3-fb4/`. The
bits are from our listing of the landed debug form, with the names `j=M-8 y=M-16 icon=M-28 texT=M-32 texS=M-48
digitY=M-64 k=M-80 step=M-96`.
- Tank block, pre-header of its loop. The ROM sets up the packed s/t word, then `&gHudIconRowHeights[icon]`, then
  `(y << 2) & 0xfff`. These are bits 454, 620 and 644. The packed s/t entry is old because the 0x14 icon block,
  earlier in the function, passes the variable `texS` to its rectangle. The tank rectangle writes `y << 2` (bits
  642 to 644). The 0x10 bar block before it writes `y * 4`, so `(y * 4) & 0xfff` already has bit 504, lower
  than the row heights' 620.
- 0x14 icon block, a delay slot. The zero store of the icon's y offset and the packed step word are both
  hoisted into one block, so they come out in bit order, and the ROM has the store after the word. The word's
  first entry is bit 275 (`step & 0xffff`). With `j` as the offset, the store is `str(j,{0|1})`, bit 37, from
  the `scaled[]` loops at the top, and it came first. The offset is `k` (`str(k,{0|1})`, bit 386), and `k = 0;`
  is after the load-sheet `if`, where uopt hoists it.
- 0xC02 block, a spill slot. The packed step word (bit 278) had its stack temporary at 0x50(sp), and the ROM has
  it at 0x58(sp). By the simulation, five candidates of the digit rectangle had lower bits than the word, and in
  the ROM only three did. The fix is a device: `digitY = y;`, and the rectangle reads `digitY`. Copy propagation
  reads `y` again in the rectangle and builds those entries at the end of the table: two of the rectangle's y
  expressions have live ranges at bits 1240 and 1338. No natural form was found (`clear-fake.md` lists the tries).

Also from this function, not checked in a listing: the order of the hoisted code decides which t register the
code generator gives to `& 0xffff` (it takes t6 to t9 again in the order it freed them), and as1 drops that
`and` when its register is not the register of its source. So a hoisting order can also show as a register
difference.

## Code generator trace (carried state)

**Symptom.** After a store through a local pointer whose address is taken (often a vertex pointer `vtx` that
went to a call as `&vtx`), the ROM loads the local from the stack again in one place and keeps it in a register
in another place, from the same C. The function matches alone, or with an empty statement in an earlier
function, but not in its file. uopt's output is the same in every form, and the `cc -S` output already differs,
so the code generator (ugen) decides. To compare uopt's output (ucode) between forms, build the disassembler
`udis` from github.com/Synray/ido-ucode-utils.

**Cause.** ugen keeps a list of up to 10 loads and stores of a basic block, so that a later read of the same
place uses the register. A store through a pointer clears the list unless the memory type of its address
operand is M (the frame) or P (the parameters). An operand that is a load or the address of a variable
must also be in ugen's table of register values (`check_vreg()`). After `vtx++`, the address of the next
store is the operator
node of `vtx + 1`. ugen writes only the data type into an operator node and never clears its memory type (the
top three bits of the node's byte at +33). ugen frees the tree memory after each function, and the next
function gets the same memory in the same order. So node i of a function starts with what node i of the last
earlier function with more than i nodes left there. If those bits are M or P, the list stays, and the later
reads of the local in the block use the register. Otherwise the list is cleared, and each read loads the local
again. Memory that no function used yet reads 0, and the list is cleared.

The result depends on two counts: the nodes of the function before that operand, and what the earlier functions
of the file left at that index.

**What makes a node.** One node for each ucode record that ugen reads into its tree: each operator, load, store
and constant, each `loc` (one per statement, not per line), each `lab`, `bgnb` and `endb` (a block with a
declaration), each `comm` (one per function, and one per initialized data definition, counted in the function
after it) and the entry records. Measured in beam_newBolt (debug):
- +1: an empty statement `;`, or braces around a statement.
- +2: an unused label. `if (0) {}` adds 2 and more, because it also splits the block.
- +3: a block that holds only a declaration.
- No change: blank lines, a statement over several lines, two statements on one line, a typedef, a prototype,
  an `extern` declaration, a definition without an initializer (.bss).
- An initialized data definition moved to another place between functions changes no byte itself (the .data
  order stays). Every node of the function after the old place moves by -1, and of the function after the new
  place by +1.

**Setup (one time).** As for uopt: `tools/ugen-trace/build-ugen.sh` builds ugen again from ido-static-recomp
v1.2, with the trace prints of `patch_ugen.py`. Without `UGEN_TRACE` in its environment it writes the same
output as the image's ugen (for boltchain.c its binasm output and its listing are byte-identical). Use it for traces
only, never for the build, and do not commit the binary. The clone of "Register allocation trace" serves too.
```
git clone -b v1.2 https://github.com/decompals/ido-static-recomp "$CONKER_WS/ugen-trace/recomp"
podman exec conker-tc bash "$PWD/tools/ugen-trace/build-ugen.sh" "$CONKER_WS/ugen-trace/recomp" "$CONKER_WS/ugen-trace"
```

**Trace.** `trace.sh` compiles a file of the tree as the Makefile compiles a game file (`-O2 -g3 -Olimit 3000`),
with the new ugen, and writes `ugen.trace`. The init/ objects use other flags, so do not trace them with it.
It reads the real file, so the line numbers are those of the build. `ugt.py` reads the trace.
Without a function, it prints each function of the file with its node count. With a function, it prints each
store through a computed address, once per address node: the node index, the opcode, the memory type that the
node's memory held, the earlier function that left it, and keep or kill. `FROM TO` adds the nodes in that
range with their old bytes.
```
podman exec conker-tc bash "$PWD/tools/ugen-trace/trace.sh" "$PWD/conker" "$PWD/conker/src/<object>.c" DEBUG \
    "$CONKER_WS/ugen-trace/<object>" "$CONKER_WS/ugen-trace/ugen"
python3 -I tools/ugen-trace/ugt.py "$CONKER_WS/ugen-trace/<object>/ugen.trace" [FUNC [FROM TO]]
```
A file with GLOBAL_ASM stubs: trace the build's copy (`conker/build/<version>/src/<object>.c`), which is what
the build compiles. Its stubs are dummy functions, and they make other nodes than the original functions did.
So the state that a stub leaves is not the original's (`ugt.py` names it `_asmpp_funcN`), and the result of a
later function can change when the stub becomes C. We have not measured such a case.

**Method.**
1. Trace the C that should match. Compare keep and kill with the ROM: in the ROM, a kept group of stores has no
   `lw` of the local between its stores.
2. For each operand that differs, the node index and the earlier function show what can change: the nodes of
   this function before the index, or the nodes of that earlier function. Print the old bytes around the index
   to see which shift gives the ROM's pattern. Do it for each version that shares the code. One layout must
   give the patterns of all of them.
3. Look for a natural layout that gives that shift. Try the places of the file's data definitions first.
   Measure in the real build at the end.

**Worked example: beam_drawBolt (debug, closeout round 3).** Notes:
`$CONKER_WS/permuter-results/game/Beam/BoltChain/boltchain/beam_drawBolt/fb3-round3/notes.md`. With all six data
definitions of boltchain.c at the top of the file, debug reloaded `vtx` in the third vertex of the head strip,
where the debug ROM keeps it in a register (46 diff rows). beam_drawBolt has 869 nodes. The operands of the
first stores of vertices 2 and 3 are nodes 385 and 420. Only beam_newBolt, the first function, has that many,
so it left the bytes there. The trace (memory type, then the result):
- debug, six definitions at the top: node 385 none, kill; node 420 R, kill. The ROM wants kill, keep.
- debug, three at the top: node 385 none, kill; node 420 M, keep. This is the ROM.
- US, both layouts: kill, kill, as the US ROM (six at the top: R and R; three at the top: R and none).
With three definitions at the top, beam_newBolt has 430 nodes, not 433. So drawBolt's nodes 385 and 420 get the
bytes of newBolt's nodes 388 and 423 of the old layout. The other three tables now come right before the
functions that read them. The .data order and the US and EU bytes stay the same. No search found it before,
because a moved data definition changes no instruction. The comment at the top of boltchain.c records it.

Same symptom, not yet traced (US entries, both still on the ECTS list): flamethrower_drawFlame landed with an
empty statement in flamethrower_emitFlame (its comment names uopt, but an empty statement is one ugen node),
and trail_drawWaveRibbon with a statement written as two in the function itself. The `matching:` comments in
quadparticle.c and regionemitter.c name the same ugen state. They are not traced either.

## Diagnosis checklist (check these before reshaping statements)
- **Callee contracts first.** Extra argument homes, odd int<->float moves, or a value kept
  live across a call often mean a callee's PROTOTYPE is wrong (pointer vs int, float vs int,
  width, return type). Read the callee's asm; fix the declaration before tuning expressions.
- **Frame accounting** (when FRAME differs or every sp offset is shifted). The local area is:
  named homes (every named local, in declaration order from the frame top, unused /
  register-only / `register` ones included, natural alignment; block-scoped locals count and
  sibling blocks do not share) + call-arg temps (each argument expression that itself
  contains a call reserves a word: `f(g(x))` one, a 3-deep chain three; the area holds the
  largest statement's count) + spill words + 0/1 alignment word + other uopt temps (a
  variable array index `a[i]` can reserve one where `*(a + i)` does not). Count the target's
  words, then add/remove real locals or split nested calls until the counts agree, THEN try
  declaration orders.
- **Float registers.** IDO's FP temporaries rotate through $f4 $f6 $f8 $f10 $f16 $f18, never
  $f12/$f14 — those mean a register-allocated value. A literal and an `extern f32` load get
  different allocation priority: try the literal (full precision).
- **Real state vs recomputable addresses.** Keep genuine loop state / value snapshots in
  named variables; do not name values IDO recomputes (addresses, `&arr[i]`). Test one storage
  change at a time.
- **Lifetimes explain scheduling.** Neither shorter nor longer scopes are universally better;
  reason from where each value is last used.

## IDO source idioms (m2c shows what IDO emitted, not what was written)
- **Strength-reduced loops:** a counter plus a cursor stepped by the element size
  (`p += 0xC`) is a plain indexed loop over `table[i]` — write that; IDO re-reduces it. A dead
  `or vN,zero,zero` before a pointer-compared loop is the eliminated counter. Index
  fixed-stride arrays with a row view, e.g. `((u8 (*)[0x32C])&D_800CC2D0)[i]`.
- **Pointer-range loops:** a `bne` against an end symbol can be `for (i = 0; i < N; i++)`
  over the blocks before it.
- **Guarded do/while:** `if (c) { do {...} while (c); }` == `while (c) {...}` — prefer `while`.
  Keep a goto loop if the structured form gets unrolled (search loops with an early `return`
  unroll 4x).
- **Compiler unrolling:** a short scalar prologue then a 4-store loop is ONE simple loop,
  remainder peeled first — write the single loop before tuning its schedule.
- **Named pointer in v0:** `lw v0,X(a0)` used as a base then `li v0,1` for the return comes
  from a named pointer local (`data = state->field;`), not a chained expression.
- **Display lists:** `or v1,a0,zero … addiu a0,a0,8 … or v0,a0,zero` is a GBI block on
  `arg0++` returning `arg0` (use the gSP/gDP macros from `include/2.0L/PR/gbi.h`).
- **Block scopes are scheduling barriers (-g3).** Wrapping a run of statements in a new `{ }`
  block — often with its locals declared inside, sometimes with an unused `s32 pad;` — makes -g3
  emit a debug block marker that the assembler won't schedule across. This fixed many "one
  instruction moved up/down" residues (an early `lui`/`lwc1`/reload, a delay-slot fill, float
  zero stores out of order). Try it before reshaping expressions.
- **A list walk whose loop end is `move`, label, `bnel`.** The ROM ends the loop with `move a0,s0`, a
  label, then `bnel s0,zero` with the loop's first load in the delay slot, and the skips are
  `beql ...; move a0,s0`. The C has `bnez s0` with the `move` in its delay slot and plain `beq; nop`. The
  loop is `while (p != NULL) { T *next = p->next; ...; p = next; }`: `next` is declared in the loop body, the
  skips are if/else (not `continue`), and `p = next;` is the last statement. The body's block marker
  (`.endb` in the `cc -S` text) lies between `p = next` and the loop branch, and as1 does not move an
  instruction over it. A `for (; p != NULL; p = next)` with `next` declared outside the loop cannot match.
  It landed colourfb_drawScreenEffects (debug), and particle_startActorEmitter's debug loop has the same form.
- **Look at the compiler's own view.** `cc -K` keeps IDO's intermediate files (e.g. the binasm
  before the assembler's scheduling pass) — compare pre- and post-scheduling order to tell a
  code-generation difference from a scheduling one. Offline compiles don't count as checks.
- **Address-taken functions schedule differently.** IDO's assembler (as1) only hoists a switch's
  jump-table index arithmetic into earlier delay slots, and keeps some dead copies, when the
  function's entry is address-taken. If the target's jtbl code looks "impossible", grep asm/data for
  the function's address (a handler table). Then add a static table in the C file, for example
  `static s32 (*const D_800841D4_entry[])(...) = { func_X };`. Game `.rodata` from C objects is
  discarded at link, so this adds no bytes. It landed func_15072B44 and func_15031FC8, which had been
  written off as hand-written asm.
- **Offline variant sweeps land near-misses in 2-3 checks.** Agents who closed register,
  stack-slot and scheduling residues fastest wrote a small script in `my/`. It runs the
  image's `/opt/ido/5.3/cc` through `mw.run(cmd, cwd)`, using the same flags
  the Makefile gives this file (game files add `-Olimit 3000`). The script compiles dozens of
  generated variants, disassembles each with `mips-linux-gnu-objdump -dr`, and scores it
  against `target.s`. Only the winner goes through `mw.py check`. If `-K` crashes ugen,
  run `as1` by hand on the `.G` file instead. Levers found this way:
  - the order in which values are first defined (IDO hands out FP registers and spill
    slots in that order, so a dead `d = 0.0f;` up front can do it);
  - copying a param into a local;
  - same-line `if (++k == n) k = 0;` (the -g3 line numbers steer as1).
- **Local widths:** widening an m2c `u8` temporary to `s32` can fix allocation; when only byte
  stack offsets differ, reorder named locals or change their widths. Declaring a loop
  pointer inside the loop body opens a -g3 scope that keeps stores before the increments.
- **Every later `t` register is one higher (or lower) than the ROM's.** The code generator takes a temporary
  register for a value even when it emits no instruction for it. Two cases from the debug closeout:
  `if (!p)` takes one more temporary than `if (p == NULL)` (event_fireTankGun), and `x = f() & 0xFF;` into a
  `u8` local takes a temporary for the mask although the byte store needs no `andi`
  (event_resolveSoundCommand). When a residue is only a shift of the `t` numbers from one point on, look at
  the statement at that point for one of these forms.
- **A reload that the ROM keeps first in a block.** After a call, the ROM reloads a variable from the stack as
  the first instruction of an `if` body, and the C puts another instruction before it. Declare the body's own
  locals in that body (`if (useBullet) { IgnoreList ignore; ... }`). The block start is a barrier for as1,
  and the block's locals also get lower stack slots than the function's locals, in the order of the blocks.
  A bare block around the last part of a function does the same (event_fireTankGun, blood_spawnZombieGore).
- **`s` registers in another order in a loop over a mask table.** The form of the skip test decides the
  order. `if (masks[i] & mask) { ... }` and `if (!(masks[i] & mask)) { continue; }` give the same
  instructions with the owner, the list and the mask pointer in other `s` registers. Debug's gore functions
  use the if-block in the first loop and `continue` in the second (blood_spawnDefaultGore,
  blood_spawnZombieGore). Try both forms for each loop before the permuter.

IDO idioms: `tools/ido_cookbook.md` (read it), `tools/ido_reference.md`
(large, grep it for a specific symptom). Matched C in other `src/*.c` files is a good style
reference for this codebase.
