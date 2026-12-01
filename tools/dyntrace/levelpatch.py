#!/usr/bin/env python3
"""levelpatch.py: the two edits that let a test build start in a level. Use it on a COPY of the tree only.

  levelpatch.py TREE [--version us|eu|debug]

  - the warp: entry 3 of gFrontEndStateHandlers (the menu pages) becomes dyn_menuPagesHook (warp.c,
    appended to the last C file of the game segment). When the emulator front end wrote a level into the
    warp mailbox (m64run.py --poke), the front end starts a one-player game there on its first menu frame,
    the way its menu starts a saved game. Without a level in the mailbox the game boots as usual;
    For a multiplayer match (the mailbox word 'MP'), dyn_mpWarpSetup (MP_SETUP, appended to the file that defines
    save_setupMatch) sets what the mode, player and team pages of the menu set, within the menu's player limits,
    and the hook fades to save_setupMatch. It skips save_playModeIntro, the mode intro that the menu plays first
    for rows 0, 1, 2, 8, 9 and 10 (introCue >= 0): that intro also sets D_8008FD80, which the results screen reads;
  - the seven anti-tamper checks are switched off. They add up a range of code (or read the ROM) and
    damage the game when the sum is wrong. Moved code changes the sums (jal targets), so every level of a
    build with moved code crashes. The checks are found by their expected sums (TAMPER_SUMS). Six of the
    sums differ in EU (the code there calls and reads other addresses): the C has both under `#if VERSION`,
    and --version picks the version whose comparisons are switched off. The debug ROM has none of the checks
    (TAMPER_SUMS).

In debug, the front end's data is its ROM's (conker/unmatched.debug.txt lists game/Save/FrontEnd/frontend:.data),
so the warp changes entry 3 of the table in the ROM's data file that splat wrote (asm/debug/data/), and the
multiplayer warp is not there: dyn_mpWarpSetup is an empty stub, since its code reads the front end's static
tables, which are the ROM's data in debug.

instrument.py (tools/dyntrace) applies these two edits with its trace code. tools/shifttest/shift_test.sh
applies only these two (no entry hooks, probes or trace runtime). The edits move code, so build the copy
with NON_MATCHING=1.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
# the expected sums of the anti-tamper checks (save_checkCodeTamper and six more in effect and particle code)
# (save_checkCodeTamper, attachedburst, contacteffects, impactring, movehitburst, soundpulse, sprayobjects),
# per version; the last one reads the ROM, which is the same in both
TAMPER_SUMS = {
    "us": ["0xBFC924E3", "0xB4E42D60", "0xA3C35D52", "0x79844C6B", "0x3843095E", "0x80D2D760", "0x0330C820"],
    "eu": ["0xBB9FE01C", "0x1B61AF60", "0xA3C3636E", "0x79844967", "0x38424614", "0x648AD760", "0x0330C820"],
    # The October 2000 debug ROM has none of the seven: save_checkCodeTamper does not exist in it (no address in
    # conker/symbol_addrs.debug.txt), and the six effect functions that hold the others in US are shorter there
    # by the check (instructions in asm/debug/matchings/: effect_spawnAttachedBursts 55, US 76;
    # effect_spawnHitSplash 354, US 388; effect_spawnImpactRing 479, US 504; particle_spawnMoveHitBurst 273, US 291;
    # particle_spawnSoundPulse 146, US 167; particle_spawnLavaBallBurst 181, US 240) and have no sum loop and no ROM
    # read. No debug code reads a word of code at all: no load in its asm (asm/debug/, src/*_debug.s) has a
    # %lo() of a code symbol, and tools/linkcheck.py --version debug finds no address of code built from numbers.
    # The three boot-code reads (collision_allocQuadTree, collision_loadMapSettings, zone_updateActor) are in
    # debug too, and pass in any build, as in US.
    "debug": [],
}


def tamper_re(sums):
    return re.compile(r"(\bif \()([\w.]+ != (%s))(?=\))" % "|".join(sums))
# appended to the file that defines save_setupMatch: the static mode and team tables are visible there
MP_SETUP = """
/* ---- tools/dyntrace multiplayer warp (levelpatch.py; test builds only) ----
 * What the menu pages set before save_setupMatch, with the menu's limits: the mode row (save_updateModeSelectPage),
 * its saved settings (save_applyModeSettings), player 1 on controller 1, and the computer players (gRoster -2).
 * A free-for-all row (teamSetup < 0) gets `bots` of them, at most gPlayerCountLimits - 1, as on
 * save_updateCpuPlayersPage; the join page sets D_800E0B8C there (player 1's own character). A team row fills the
 * teams as save_updateTeamPage does: a team size from `bots` + 1 players, bounded by the setup's minSlots and maxSlots,
 * team 1 limited to team1Max, player 1 on team 0. Returns the number of computer players. */
s32 dyn_mpWarpSetup(s32 row, s32 bots) {
    const ModeEntry *entry;
    const TeamSetup *setup;
    s32 limit;
    s32 size;
    s32 n;
    s32 i;
    s32 j;
    s32 k;

    if (row < 0 || row >= 13) {
        row = 3;
    }
    gMenuState->selection = row;
    entry = &gModeEntries[row];
    save_applyModeSettings();
    gRosterSize = 1;
    gRoster[0] = 0;
    gRosterTeams[0] = 0;
    for (i = 1; i < 16; i++) {
        gRoster[i] = -1;
        gRosterTeams[i] = 0;
    }
    n = 1;
    if (entry->teamSetup >= 0) {
        setup = &gTeamSetups[entry->teamSetup];
        gTeamCount = setup->teamCount;
        for (i = 0; i < 4; i++) {
            gTeamColorIds[i] = setup->teamColor[i];
        }
        gPlayerCharacters[0] = 0;
        size = (bots + setup->teamCount) / setup->teamCount;
        while (size * setup->teamCount < setup->minSlots) {
            size++;
        }
        while (size > 1 && size * setup->teamCount > setup->maxSlots) {
            size--;
        }
        for (i = 0; i < setup->teamCount; i++) {
            k = size;
            if (i == 1 && setup->team1Max != 0) {
                k = (size == 1) ? 1 : setup->team1Max;
            }
            for (j = (i == 0); j < k && n < 16; j++) {
                gRoster[n] = -2;
                gRosterTeams[n] = i;
                n++;
            }
        }
        gTeamSize = size;
        D_800E0B8C = 0;
    } else {
        limit = gPlayerCountLimits[D_8008FEE4[-1 - entry->teamSetup]][0];
        if (limit < 2) {
            limit = 2;
        }
        if (bots > limit - 1) {
            bots = limit - 1;
        }
        if (bots < 1) {
            bots = 1;
        }
        for (; n <= bots; n++) {
            gRoster[n] = -2;
        }
        gPlayerCharacters[0] = D_8008FEC4[(-entry->teamSetup - 1) << 2];
        D_800E0B8C = entry->defaultCharacter != 8;
    }
    gExtraPlayerSlots = n - 1;
    D_8008FD9C = 0;
    return n - 1;
}
"""
HANDLERS = re.compile(r"\bgFrontEndStateHandlers\s*\[[^\]]*\]\s*\)\s*\([^)]*\)\s*=\s*\{")


def die(msg):
    sys.exit("levelpatch: " + msg)


def unmatched_lines(tree, version):
    """The lines of conker/unmatched.VERSION.txt (none for US): OBJECT, OBJECT:FUNCTION or OBJECT:.data."""
    path = tree / ("conker/unmatched.%s.txt" % version)
    if version == "us" or not path.exists():
        return set()
    return {l.split("#", 1)[0].strip() for l in path.read_text().splitlines()} - {""}


def unmatched(tree, version):
    """The objects that VERSION builds in part or whole from its ROM's asm or data (any line of the list)."""
    return {l.split(":", 1)[0] for l in unmatched_lines(tree, version)}


def rom_data(tree, version, obj):
    """True if VERSION takes the .data of OBJ from its ROM (a whole-object or an OBJECT:.data line)."""
    lines = unmatched_lines(tree, version)
    return obj in lines or obj + ":.data" in lines


def last_files(tree, version="us"):
    """The last C file and the last asm file of the game segment that VERSION builds from conker/src, all of it
    (paths under conker/src)."""
    yaml = (tree / ("conker/conker.%s.yaml" % version)).read_text()
    seg = yaml[yaml.index("  - name:  game\n"):yaml.index("  - name:  game_data")]
    skip = unmatched(tree, version)
    c = [n for n in re.findall(r"- \[0x[0-9A-Fa-f]+, c, ([\w/]+)\]", seg) if n not in skip]
    s = [n for n in re.findall(r"- \[0x[0-9A-Fa-f]+, hasm, ([\w/]+)\]", seg) if n not in skip]
    return c[-1] + ".c", s[-1] + ".s"


def apply_warp(srcdir, mp=True):
    """Point entry 3 of gFrontEndStateHandlers at dyn_menuPagesHook (a data word) and append dyn_mpWarpSetup to the
    file that defines save_setupMatch (this moves the code after it; not with mp=False). Returns (the file, the
    function that entry 3 held)."""
    for fe in sorted(srcdir.rglob("*.c")):
        text = fe.read_text(errors="replace")
        m = HANDLERS.search(text)
        if m:
            break
    else:
        die("the warp: no definition of gFrontEndStateHandlers in " + str(srcdir))
    end = text.index("};", m.end())
    entries = text[m.end():end].split(",")
    name = entries[3].strip() if len(entries) > 3 else ""
    if not re.fullmatch(r"[A-Za-z_]\w*", name):
        die("the warp: entry 3 of gFrontEndStateHandlers is not a function name in " + str(fe))
    entries[3] = entries[3].replace(name, "dyn_menuPagesHook")
    text = text[:m.end()] + ",".join(entries) + text[end:]
    fe.write_text("void dyn_menuPagesHook(void);\n" + text)
    if not mp:
        return fe, name
    for mp in sorted(srcdir.rglob("*.c")):
        if "\nvoid save_setupMatch(void) {" in mp.read_text(errors="replace"):
            with open(mp, "a") as f:
                f.write(MP_SETUP)
            break
    else:
        die("the multiplayer warp: no definition of save_setupMatch in " + str(srcdir))
    return fe, name


def apply_rom_data_warp(tree, version, fe, menu_pages):
    """VERSION takes the front end's data from its ROM: point entry 3 of gFrontEndStateHandlers in the ROM's data
    file (splat's, so conker/symbol_addrs.VERSION.txt must name the table) at dyn_menuPagesHook too."""
    obj = str(fe.relative_to(tree / "conker/src").with_suffix(""))
    if not rom_data(tree, version, obj):
        return False
    data = tree / ("conker/asm/%s/data/%s.data.s" % (version, obj))
    text = data.read_text() if data.exists() else ""
    m = re.search(r"^glabel gFrontEndStateHandlers\n((?:.*\.word \w+\n){4})", text, re.M)
    if not m:
        die("the warp: no gFrontEndStateHandlers table of 4 or more words in " + str(data))
    rows = m.group(1).splitlines(True)
    if not rows[3].rstrip().endswith(".word " + menu_pages):
        die("the warp: entry 3 of gFrontEndStateHandlers in %s is not %s" % (data, menu_pages))
    rows[3] = rows[3].replace(".word " + menu_pages, ".word dyn_menuPagesHook")
    data.write_text(text[:m.start(1)] + "".join(rows) + text[m.end(1):])
    return True


def warp_source(menu_pages, mp_stub=False):
    """The C code of the hook (warp.c), to append to a C file of the game segment. mp_stub: also an empty
    dyn_mpWarpSetup (a version without the multiplayer warp)."""
    stub = "\ns32 dyn_mpWarpSetup(s32 row, s32 bots) {\n    return 0;\n}\n" if mp_stub else ""
    return "\n#define DYN_MENU_PAGES %s\n%s%s" % (menu_pages, (HERE / "warp.c").read_text(), stub)


def disable_tamper(srcdir, version="us"):
    """Switch off VERSION's anti-tamper checks: `if (sum != X)` becomes `if (0 && sum != X)`. Each sum must be
    found once."""
    sums = TAMPER_SUMS[version]
    if not sums:
        return 0
    found = {s: 0 for s in sums}

    def off(m):
        found[m.group(3)] += 1
        return m.group(1) + "(0 && " + m.group(2) + ")"
    for path in sorted(srcdir.rglob("*.c")):
        text = path.read_text(errors="replace")
        new, k = tamper_re(sums).subn(off, text)
        if k:
            path.write_text(new)
    bad = ["%s found %d times" % (s, k) for s, k in found.items() if k != 1]
    if bad:
        die("the %s anti-tamper checks: %s" % (version.upper(), ", ".join(bad)))
    return len(sums)


def check_copy(tree):
    if (tree / ".git").exists() or not (tree / "conker/src").is_dir():
        die("%s is not a copy of the tree (a clone has .git): the edits go into copies only" % tree)


def main():
    args = sys.argv[1:]
    version = "us"
    if len(args) == 3 and args[1] == "--version" and args[2] in TAMPER_SUMS:
        version = args[2]
        args = args[:1]
    if len(args) != 1 or args[0].startswith("-"):
        sys.exit(__doc__.strip().split("\n\n")[0])
    tree = Path(args[0])
    check_copy(tree)
    srcdir = tree / "conker/src"
    # the multiplayer warp reads the front end's static tables: only where they are the shared C's data
    mp = not rom_data(tree, version, "game/Save/FrontEnd/frontend")
    fe, menu_pages = apply_warp(srcdir, mp)
    in_asm = apply_rom_data_warp(tree, version, fe, menu_pages)
    n = disable_tamper(srcdir, version)
    cfile, _ = last_files(tree, version)
    with open(srcdir / cfile, "a") as f:
        f.write(warp_source(menu_pages, mp_stub=not mp))
    print("levelpatch: %s anti-tamper off (%d checks), warp in gFrontEndStateHandlers[3] (%s%s), dyn_menuPagesHook in %s%s"
          % (version.upper(), n, fe.relative_to(srcdir), ", and the ROM's data file" if in_asm else "", cfile,
             "" if mp else "; no multiplayer warp"))


if __name__ == "__main__":
    main()
