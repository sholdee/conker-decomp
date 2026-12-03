# Idiom stage

`tools/idiom/idiom.py` tries the IDO idioms of `tools/ido_cookbook.md` as source rewrites, one at a time and in
pairs, and scores each result against the target function. Run it on residue before the permuter: when the
structure of a function matches and only registers, stack slots, statement order or a delay slot differ.
`tools/MATCHING.md`, "Idiom stage", gives the workflow and the rules for a result. This file is the reference.

The rules write natural C only. Permuter output must be cleaned by hand. A form from this stage is already a
form a programmer writes. It is still a candidate, not a match (section "A zero is a candidate").

## Install

The stage needs two things that are not in the repository. Neither goes into the toolchain image.

**ast-grep 0.51.3** (the version the rules were written and measured with), on the host:

```sh
cd "$(mktemp -d)"
curl -sLO https://github.com/ast-grep/ast-grep/releases/download/0.51.3/app-x86_64-unknown-linux-gnu.zip
echo "22803eb0c5bf83164fb7fd76d4721d355ecf0c8466ef47342c1ec7d80897ca47  app-x86_64-unknown-linux-gnu.zip" | sha256sum -c
unzip -q app-x86_64-unknown-linux-gnu.zip ast-grep && install -m 755 ast-grep ~/.local/bin/ast-grep
ast-grep --version    # ast-grep 0.51.3
```

- The runner looks for `$CONKER_ASTGREP`, then `ast-grep` on `PATH`, then `~/.local/bin/ast-grep`. It never
  runs `sg`: on most Linux systems `/usr/bin/sg` is the shadow-utils tool, not ast-grep.
- When the version is another one, `idiom.py run` prints a warning and `tools/test_idiom.py` skips its two
  live tests. If you move the pin, run the tests with the new version. If the node kinds changed, write
  `tools/idiom/testdata/listwalk.nodes.json` again from `rules.query_nodes()`.
- ast-grep runs on the host only. The container compiles and scores (IDO, objdump, and `gcc -fsyntax-only` for
  the types of new locals). So the image needs no change, and CI needs no ast-grep: the unit tests read a
  recorded node query. A change under `tools/toolchain/` also discards CI's cached image.

**decomp-permuter**, for its scorer. AGENTS.md, "Permuter results", already asks for a clone at
`tools/decomp-permuter` (`.gitignore` lists it). `$CONKER_PERMUTER` names another place. The pilot used commit
`8556c81` of the upstream repository (simonlindholm/decomp-permuter on GitHub).

## Use

```sh
# 1. A target: the function's ROM asm, and a C file that holds the form to start from (your workspace's file,
#    with the version's real differences already written).
python3 tools/idiom/idiom.py target game/Mp/Race/race mp_initRacers "$CONKER_WS/clean.x/conker/src/game/Mp/Race/race.c"
# 2. Run. About 20 s for a function of 200 instructions at 8 jobs.
python3 tools/idiom/idiom.py run mp_initRacers
# 3. Read $CONKER_WS/idiom/runs/mp_initRacers/zero-01.diff (or best.diff), write the form into your workspace.
# 4. The whole object, in seconds; then the gate.
python3 tools/idiom/idiom.py object clean.x game/Mp/Race/race --version debug
python3 tools/cw.py check clean.x
# When the function matches alone but not in its object: the file-level rule (section "The file-level rule").
python3 tools/idiom/idiom.py layout mp_initRacers
```

`target` does four things. It preprocesses the file for the version with `cpp -P`: no `#if VERSION` splits a
statement, and the line layout is the source's. It assembles the function's asm alone. It writes a `compile.sh`
with the object's flags from the Makefile. It writes `meta.json` with the object and the file, for `layout`. The
directory is also a decomp-permuter directory. `run` takes a function name or any such directory. Everything is
written under `$CONKER_WS/idiom`, nothing in the repository.

Other commands: `asmdiff FUNC [FORM.c]` (the target rows that differ from a form), `sites FUNC [--show RULE]`
(the variants of a rule, without a build), `rules` (the rule table).

## What a run does

1. Builds the start form and reads the residue class from its diff: `frame`, `stack`, `regalloc`, `reorder`,
   `insdel`, `branch`.
2. Level 1: every enabled rule at every match site, one variant each.
3. Pairs: non-overlapping edits of the 24 best level-1 forms with different code, and every pair of
   declaration-scope moves.
4. Beam: the 3 best forms are scanned again and every rule is applied again, to depth 3. When nothing improved,
   it goes on from the best forms that changed the code. `--budget` (2,500) caps the compiles.

Each variant is the function alone, after the file's declarations, with the other function bodies stripped.

## Reading the results

- `summary.json`: `base` and `best` (scores), `best_chain` (the rules and sites, in order), `zeros`,
  `symptoms`, and per rule how many sites it had, how many changed the code, and how many improved the score.
- `results.jsonl`: one line per variant (rule, site, what it did, score).
- `zero-NN.diff`, `best.diff`: the form as a diff of the function. The first line of a zero names its rules.
- **`score` and `raw`.** `raw` is the permuter's score (`--stack-diffs`). `score` is the same with the symbol
  of every `%hi`/`%lo` relocation masked: the ROM asm names a folded address by itself (`D_debug_800A6495`) where
  the C object has `movement_obj+0x65`. Those are the same bytes after the link, but `raw` counts each as a
  register difference and cannot reach 0 for such a function. The search uses `score`.
- A score is not a distance. On a large function one early difference shifts everything
  (tools/ido_cookbook.md, "Diagnosing a FALSE non-zero score"). Use `asmdiff` to see the first differing row.

## A zero is a candidate

1. **Build the whole object** (`idiom.py object`). A form can change a later function of the same file. In the
   pilot every used local that fixed the frame of `trail_followMatrixTrail` changed the vertex reloads of
   `trail_drawMatrixTrail`, the function after it. Function-alone scoring cannot see that, and the permuter
   cannot either. `idiom.py layout` scores the whole object itself.
2. **Gate it** (`cw.py check`): every version, with the function's line off the list.
3. **Judge it.** The rules write no device, but a person decides whether the form is what Rare wrote:
   CONTRIBUTING.md, "Code that exists only to match", and tools/CASTS.md. A new local must hold a value that the
   code reads and that a programmer gives a name. An `#if` must be a difference that the ROMs show. If only the
   score explains the form, leave the function listed and record the form in
   `$CONKER_WS/permuter-results/<object>/<function>/`.
4. The rules do not check behaviour. A zero has the ROM function's bytes, so it behaves as the ROM does, but read
   it: a form can match for a wrong reason in a file with jump tables or shared data.

## The rules

`python3 tools/idiom/idiom.py rules` prints the table: 84 rules in 30 families, 47 on by default in `run`. The two
`data-place` rules (`lay` in the table) work on the whole file, and only `idiom.py layout` runs them (section "The
file-level rule"). `run --rules data-place.reader` says so and stops.

- **Declarative** (`rules/rewrite.yml`): ast-grep rules with a `fix`. One YAML document per rule, with two comment
  lines that `rules.py` reads: `# symptoms:` and `# source:`. `# default: off` switches a rule off by default.
- **Procedural** (`rules.py`, `@prule`): rules that move or add a declaration, move a statement, or need every
  use of a local. They read the function as a tree of ast-grep node matches (`rules/queries.yml`) and return
  text edits. A new local gets its type from `gcc -fsyntax-only` in the container.

To add a rule, write the idiom as one rule. Use YAML for a rewrite of one expression or statement, and a `@prule`
function for the rest. Name the symptoms and the source: a cookbook line, or the note of the function where a
person found the form. For a procedural rule, add a test to `tools/test_idiom.py`. A rule from precedent is
cheap and pays:
`list-walk.block-next` was written from the note on `sprite_resetActorTrackers` and matched four more functions
in three files.

Some rules change a group of sites at once, because a single change gives nothing:

- `local-reuse.split-group` gives one local to a group of assignments, and the old local keeps the rest. A group
  is the assignments that store the same value (and that set without one of them), or those in sibling loops of
  one shape (the same head and the same kinds of body statements). The local is a new one, or a declared local of
  the same type that nothing uses: that removes an unused local. A plain text test skips a group whose value can
  reach a read of the old local (`collision_findFloorCore`: the two ceiling loops have their own local).
- `local-type.width-sign-group` changes the type of the locals that are masked or compared with the same
  constant, together (`collision_findFloorCore`: `(a & 0x1F) == 8` and `(b & 0x1F) == 8`; each alone changed
  nothing). A compare with 0, 1 or -1 makes no group.
- `case-label.drop-default` and `case-label.add-default` drop or add a `case` label on the body of `default`.
  Every value still reaches the same code (`blood_spawnFatalHit`: two of the three labels).

`mul-shift.to-shift` and `mul-shift.to-mul` (off by default) write a multiply by a power of two from 2 to 256 as a
shift, and a shift by 1 to 8 as a multiply: `x * 4` and `x << 2`. Source: the notes of `hud_drawMultiplayerHud`,
round 3 (FB4). Its tank rectangle has `y << 2`. With `y * 4` the rectangle shares the expression of the block above
it, and the registers and the order of the loop's set-up change. All copies of one expression on a line change
together, because a macro argument is copied into its expansion and the source has it once. A line with more than
one such expression also gets one variant that changes all of them (the four corners of a rectangle). The rule
skips a constant, a factor with a suffix (`x * 4U` is unsigned, `x << 2` is not), a shift by a variable, and a
float operand that the text shows (a float literal, cast, local or parameter). A float field, global or call result
is not seen: that variant does not compile and costs one compile.

A rule must write a form a programmer writes. A rule never adds one of these:

- a pad, an unused local, an empty statement or a `goto` label (a `case` label is natural code: the `case-label`
  rules drop or add one on the default body)
- a cast or `volatile`
- a copy of a local or a parameter, or a statement written twice

`same-line.if-join` gives a form of an accepted residue-device class (same-line). It is off by default and its
results carry `cls: device:same-line`.

## The file-level rule

`data-place.reader` and `data-place.gap` (`tools/idiom/layout.py`) move an initialized data definition at file
scope to another place between functions. Use them when a function matches alone, or with an empty statement in
an earlier function, but not in its file. The symptom so far: an address-taken local (`vtx` after `&vtx` went to a
call) is loaded again after a store through it in one place, and kept in a register in the ROM, or the reverse.

Why the place of a definition matters. IDO's code generator (ugen) gives each function of a file the tree memory
of the functions before it. It does not clear the memory-type bits of an operator node, and a store through a
pointer keeps or drops ugen's cached loads by those bits. Each initialized definition is one tree node of the
function after it. So a move changes no byte of data when the order of the definitions stays, but it shifts the
node indexes of two functions, and with them the bits that a later function finds. The trace tools and the
measurements are in `$CONKER_WS/permuter-results/tools-ugen-trace/README.txt`. A definition without an initializer
(.bss), a prototype, a typedef and an extern declaration make no node.

```sh
python3 tools/idiom/idiom.py layout FUNC                        # a target of `idiom.py target`: its object and file
python3 tools/idiom/idiom.py layout OBJECT path/to/file.c --func FUNC   # or name them
```

- **The file, not the function.** `layout` reads the C file with every `#if` arm. It builds each layout for each
  version in `--versions` (default `us,eu,debug`) with the object's flags, and compares every function of the
  object with the main tree's build of that object: the ROM's bytes for a matched version. So the main tree must
  have a build of each version. A zero is zero rows in every function of every version.
- **ECTS.** `--versions` takes `ects`, but `layout` compiles the C file as it is. The ECTS build compiles a copy
  in which each listed function is the ROM's asm, through asm-processor's placeholder code, so the tree state of
  the later functions is not the C file's. A result for `ects` is not what the ECTS build gives: the gate decides.
- **Which moves.** A definition moves when it stands alone on its lines, outside `#if`, and has no body before
  its `=`. It moves with its comment when the comment is its own. It may not pass a function that reads it, in
  either direction, and it keeps its place among the other initialized definitions of the first `#if` arms. The
  first reader is the first function whose body names it.
- **Barriers.** IDO writes no ELF symbol for a static, at file scope or in a function. So when a definition passes
  a static with the same bytes, the two trade offsets and the data looks the same. A definition therefore never
  passes a function that holds an initialized static, or a top-level `#if` block that has a data definition or
  such a static in any arm (the parse reads only the first arm; each arm is checked alone).
- **The data guard.** A layout counts only if, in every version, the object's data digest is the start form's:
  each data symbol with its section, offset and size, the order of the `.text` functions, the section sizes, and
  the bytes and relocations of `.data`, `.rodata` and `.bss`. The digest does not see statics (above), so a zero
  must pass one more test: in every version, the code of every function with its relocated immediates and
  relocations is the main tree's. The offset of a static is in those immediates. In the runs of 2026-12-03, a
  const table (in `.rodata`) moved past other functions failed the digest, and a table moved above its struct
  type did not compile. A layout that does not compile is refused by the compiler's own status.
- **The layouts.** Only the number of definitions in front of each function matters to ugen, so the rule builds
  one layout per count vector. `data-place.reader` puts definitions just before their first readers, alone and
  in sets. `data-place.gap` puts them at the other places. When there are at most `--exhaustive` (2,000) count
  vectors, the run builds all of them, reader layouts first. The walk that counts them stops at 20 times that
  many layouts or at 300,000 steps; then, as with more than 2,000, the run builds the reader sets, each single
  move, and the last definitions of a run together, then a beam to `--depth` 3. `--target-only` counts only the
  places up to `--func`, which are the only ones that can change it (the state goes forward). It needs a `--func`
  that the parse finds.
- **The run prints** in front of how many functions a definition can stand, and the last such places before
  `--func`. When none is near the function, no layout can change it: read the trace notes before you spend checks.
- **Results** in `$CONKER_WS/idiom/layout/NAME`: `summary.json`, `results.jsonl` (each layout, its rows per
  version and function, or why it was refused), `zero-NN.diff` and `best.diff` (diffs of the whole file).
- **A zero is a candidate.** Write the comments by hand: a moved table keeps its own comment, but a comment that
  named several tables stays where it was. Then gate it with `cw.py check`, with every version. A form that
  places tables away from their readers needs a reason that a reader of the file accepts.
- `idiom.py run` points to `layout` when the function alone scores 0, and when a close precedent was matched by a
  `data-place` rule.

Precedent: `beam_drawBolt` (debug). From the old layout (all six tables at the top), the first zero of `layout`
is the three handler tables just before their readers: zero rows in US, EU and debug, 198 compiles in 3 s. All
four tables at their readers gives debug's bytes and breaks US and EU. Tested and not solved (2026-12-03):
`flamethrower_drawFlame` (no definition can stand in front of the functions that carry the state) and
`trail_drawWaveRibbon` (debug needs a shift that US must not have). The notes are in each function's folder under
`permuter-results`, `idm2-layout`.

## Precedent index

`tools/idiom/index.py` answers one question before the search starts: which recorded case does this residue look
like, and how did that case end? `idiom.py run` asks it by itself. It prints the closest precedents and tries the
rules that matched them first.

```sh
python3 tools/idiom/index.py lookup FUNC          # the closest precedents of a target's start form
python3 tools/idiom/idiom.py run FUNC --precedents-only   # only the rules that matched them (seconds)
python3 tools/idiom/index.py add FUNC --outcome match --rules list-walk.block-next \
    --note "gated; US keeps its loop under #if" --where permuter-results/<object>/FUNC
python3 tools/idiom/index.py eval                 # leave-one-out on the cases that a rule matched
```

- **Signature.** The diff of the start form against the target becomes tokens that name the shape of the
  residue. `index.py show FUNC` prints them. Examples:
  - `stack:shift`, `stack:+4`: the same code with slots 4 higher. `frame:+8`: a larger frame.
  - `reg:v>a`, `reg:before-call`: another register class before a call.
  - `tgt+branch-likely`, `tgt:latch-likely`, `tgt:likely-delay@load`: a loop latch that the target fills as a
    branch-likely.
  - `build+reload`, `moved@const`, `only:stack`, `only:registers`, `only:order`.
  - From the source: `src:next-walk`, `src:switch`, `src:addr-of-local`, `src:label`.
- **Ranking.** BM25 over the token counts, computed in `index.py`. There is no service and no package.
- **Entries.** Two JSON-lines files hold the cases. `tools/idiom/precedents.jsonl` is committed: the 51 cases of
  the pilot and the cases recorded since (61 on 2026-12-02). `$CONKER_WS/idiom/precedents.jsonl` is yours: `add`
  writes it, and a case there replaces the committed case of the same function. An entry holds tokens with counts,
  an outcome, a version, symptom names and rule ids. It also holds one short note and folders under
  `permuter-results/` or `idiom/` in `$CONKER_WS`. It holds no ROM bytes, no asm rows and no text from a notes
  file. The folders hold those, on the machine that has them.
- **The check.** `check_entry` tests every field against a list of permitted values: the token forms that
  `signature()` gives, the rule ids, the symptom names, the three versions, folder paths without a file name. It
  refuses a note that has an instruction, a register, an address or a hex number in it.
  `tools/test_idiom_index.py` has the refused cases.
- **Outcomes.** `match`: natural C passed the gate, and `rules` names the rules that found it. When a person found
  a form that no rule writes, `rules` is empty. `zero-alone`: a rule gave zero for the function alone, but the
  form is not a match. `device`: only a device matched. `open`: not solved. The last three tell you what to
  expect, which is as useful as a rule.
- **Add a case** after its gate result, with `add`. To put it into the committed file, copy its line there.
  `index.py build` writes an index from run folders and a table of outcomes: that is how the committed file was
  made.

How good is it? Leave-one-out on the 16 pilot cases that a rule matched: 9 share a rule with another case, so
only those can hit. The closest precedent names one of the case's rules for 6 of them (the five list walks and
one more). One of the five best rules of the eight closest precedents does for 8. With 51 cases the index knows
families, not single cases, and it gets better with each recorded case. With the 61 cases of 2026-12-03
(`index.py eval --committed`): 24 cases that a rule matched, 15 of which share a rule; the closest precedent names
one of the case's rules for 9, and one of the five best rules of the eight closest does for 13.

## What the pilot measured

51 debug residue and control functions, 55,484 compiles, 1,045 s in all at 8 jobs (2026-12-01):

- 9 of 10 control functions (solved by the waves with natural C) reached zero, in 1 to 20 s each.
- 7 residue functions that the permuter did not solve naturally matched and passed the gate.
- Rules that led to a match: `list-walk.block-next`, `stmt-order.swap`/`move`, `name-value.local`,
  `local-type.width-sign`, `decl-order.move`, `decl-scope.sink`, `inline-local.all`/`region`,
  `loop-form.for-to-while`, `zero-literal.float-to-int`, `decl-init.merge`, `truthy.drop-ne0f`. Since the pilot
  (round 3, function alone): `local-reuse.split-group` with `local-type.width-sign-group`
  (`collision_findFloorCore` from its 13-row form before the fix, 902 to 0), `case-label.drop-default`
  (`blood_spawnFatalHit` from three labels, 216 to 0) and `case-label.add-default` (from one label, 216 to 0).
  `mul-shift.to-shift` gives zero for `hud_drawMultiplayerHud` alone from its landed form with the tank
  rectangle's shifts written as multiplies (4803 to 0; `y` alone, 753 to 0). That form is not natural C only: the
  function landed with one device for another spot.
- **Off by default**, because they changed IDO's output at 71 of 1,122 sites and led to no match: `eq-swap`,
  `rel-mirror`, `truthy.drop-ne0`/`drop-eq0`/`add-ne0`/`add-eq0`, `compound`, `incdec`, `cond-nest`, `cast.drop`,
  `guard.to-nest`, `same-line.if-join`. IDO makes these forms equal before it allocates registers. Two of them
  lowered a score once each (`truthy.drop-eq0`, `compound.expand-add-commuted`). `--all-rules` runs them.
  `--rules eq-swap,cast.drop` runs only the named ones.
- The round 3 rules have 25 sites in 59 targets (the pilot's and the round 3 start forms), and each changed IDO's
  output. They add no variant to the 8 control functions.
- **`mul-shift` is off by default.** In 55 targets (the pilot's 51 and four round 3 start forms) it gives 11
  variants in 8 functions. 3 changed IDO's output, each to a worse score, and none led to a match. Its only zero
  is its own precedent. `--rules mul-shift` runs it (39 compiles for `hud_drawMultiplayerHud`).
- The symptom tags were right for every zero, but coarse: `--targeted-only` saves about a quarter of the
  level-1 compiles.

## Limits

- The start form decides. The stage does not write a version's body. It varies the one you give it.
- `run` scores the function alone. See "A zero is a candidate". `layout` scores the whole object, but it moves
  only data definitions.
- It rewrites the preprocessed text of one version. You write the result into the source, with the `#if` it needs.
- A callee's prototype, a struct layout and a `switch` against an `if` chain are outside it.
