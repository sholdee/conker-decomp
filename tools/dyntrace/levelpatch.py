#!/usr/bin/env python3
"""levelpatch.py: the two edits that let a test build start in a level. Use it on a COPY of the tree only.

  levelpatch.py TREE

  - the warp: entry 3 of gFrontEndStateHandlers (the menu pages) becomes dyn_menuPagesHook (warp.c,
    appended to the last C file of the game segment). When the emulator front end wrote a level into the
    warp mailbox (m64run.py --poke), the front end starts a one-player game there on its first menu frame,
    the way its menu starts a saved game. Without a level in the mailbox the game boots as usual;
  - the seven anti-tamper checks are switched off. They add up a range of code (or read the ROM) and
    damage the game when the sum is wrong. Moved code changes the sums (jal targets), so every level of a
    build with moved code crashes. The checks are found by their expected sums (TAMPER_SUMS).

instrument.py (tools/dyntrace) applies these two edits with its trace code. tools/shifttest/shift_test.sh
applies only these two (no entry hooks, probes or trace runtime). The edits move code, so build the copy
with NON_MATCHING=1.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
# the expected sums of the anti-tamper checks (save_checkCodeTamper and six more in effect and particle code)
TAMPER_SUMS = ["0xBFC924E3", "0xB4E42D60", "0xA3C35D52", "0x79844C6B", "0x3843095E", "0x80D2D760", "0x0330C820"]
TAMPER = re.compile(r"(\bif \()([\w.]+ != (?:%s))(?=\))" % "|".join(TAMPER_SUMS))
HANDLERS = re.compile(r"\bgFrontEndStateHandlers\s*\[[^\]]*\]\s*\)\s*\([^)]*\)\s*=\s*\{")


def die(msg):
    sys.exit("levelpatch: " + msg)


def last_files(tree):
    """The last C file and the last asm file of the game segment (paths under conker/src)."""
    yaml = (tree / "conker/conker.us.yaml").read_text()
    seg = yaml[yaml.index("  - name:  game\n"):yaml.index("  - name:  game_data")]
    c = re.findall(r"- \[0x[0-9A-Fa-f]+, c, ([\w/]+)\]", seg)
    s = re.findall(r"- \[0x[0-9A-Fa-f]+, hasm, ([\w/]+)\]", seg)
    return c[-1] + ".c", s[-1] + ".s"


def apply_warp(srcdir):
    """Point entry 3 of gFrontEndStateHandlers at dyn_menuPagesHook. Only a data word changes, so no code
    moves for it. Returns (the file, the function that entry 3 held)."""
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
    return fe, name


def warp_source(menu_pages):
    """The C code of the hook (warp.c), to append to a C file of the game segment."""
    return "\n#define DYN_MENU_PAGES %s\n%s" % (menu_pages, (HERE / "warp.c").read_text())


def disable_tamper(srcdir):
    """Switch off the anti-tamper checks: `if (sum != X)` becomes `if (0 && sum != X)`."""
    n = 0
    for path in sorted(srcdir.rglob("*.c")):
        text = path.read_text(errors="replace")
        new, k = TAMPER.subn(r"\1(0 && \2)", text)
        if k:
            path.write_text(new)
            n += k
    if n != len(TAMPER_SUMS):
        die("the anti-tamper checks: %d of %d found" % (n, len(TAMPER_SUMS)))
    return n


def check_copy(tree):
    if (tree / ".git").exists() or not (tree / "conker/src").is_dir():
        die("%s is not a copy of the tree (a clone has .git): the edits go into copies only" % tree)


def main():
    if len(sys.argv) != 2 or sys.argv[1].startswith("-"):
        sys.exit(__doc__.strip().split("\n\n")[0])
    tree = Path(sys.argv[1])
    check_copy(tree)
    srcdir = tree / "conker/src"
    fe, menu_pages = apply_warp(srcdir)
    disable_tamper(srcdir)
    cfile, _ = last_files(tree)
    with open(srcdir / cfile, "a") as f:
        f.write(warp_source(menu_pages))
    print("levelpatch: anti-tamper off, warp in gFrontEndStateHandlers[3] (%s), dyn_menuPagesHook in %s"
          % (fe.relative_to(srcdir), cfile))


if __name__ == "__main__":
    main()
