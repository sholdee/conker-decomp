#!/usr/bin/env python3
"""Check the count of the game's float-to-unsigned conversions that port/tools/idorewrite.py rewrote.

    idoconvcheck.py [--builds DIR...] [--limits FILE] [--write]

For each build tree DIR (default: port/build/cmake-clang-debug and port/build/cmake-clang-release, the ones that
exist), every object of the game target (CMakeFiles/game.dir/**/*.o) must have its count file OBJECT.ido, which
idorewrite.py writes. So an object that the rewrite did not see fails. The sum over the objects must equal the
number of FILE (default port/idoconv.txt), in each tree. A change of the number is a change of FILE, reviewed on
its own. --write writes the number of the first tree into FILE and does not check. At least one tree must exist.

A tree of the 64-bit build (PORT_64BIT=ON in its CMakeCache.txt) is checked on its own count
files only. OBJECT.zext holds the integer-to-pointer conversions that idorewrite.py --zext-pointers zero-extended, and
their sum must equal the key pointer_zexts of FILE. OBJECT.argzext holds the i32 arguments that idorewrite.py
--zext-pointers --defs zero-extended at direct calls (rule R2 with H = 0), and their sum must equal
the key call_arg_zexts of FILE. Every game object must have both. Its OBJECT.ido counts are not
checked: the 64-bit build is not complete, so they are not the 32-bit gate's number. --write writes
ido_conversions only from a 32-bit tree and pointer_zexts and call_arg_zexts only from a 64-bit tree, so a 64-bit tree
never changes ido_conversions. The default trees are the 32-bit ones; give a 64-bit tree with --builds. The 64-bit
tree's ctest pointer_zexts runs this check on it.

A tree of the macOS layout (PORT_WINDOW_H=ON) is checked on its count files OBJECT.high only: the counts of rules R1
to R5 and R8 of idorewrite.py --high-pointers, one line `KEY N` each. Every game object must have one, and the sum of each
key of idorewrite.WINDOW_KEYS must equal the key window_KEY of FILE. R9 must be zero in this Linux tree.
applecheck.py checks its Apple count. The lines info_* are for reports only.
--write writes the window_* keys only from such a tree.
"""
import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from idorewrite import HIGH_KEYS, WINDOW_KEYS  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BUILDS = ("port/build/cmake-clang-debug", "port/build/cmake-clang-release")
KEY = "ido_conversions"
ZEXT_KEY = "pointer_zexts"
CALL_KEY = "call_arg_zexts"


def read_limit(path, key=KEY):
    for line in Path(path).read_text().splitlines():
        m = re.fullmatch(r"%s (\d+)" % key, line.strip())
        if m:
            return int(m.group(1))
    raise SystemExit("idoconvcheck.py: %s has no line `%s N`" % (path, key))


def cache_option(tree, name):
    cache = Path(tree) / "CMakeCache.txt"
    return cache.is_file() and re.search(r"(?m)^%s:BOOL=(ON|1|TRUE|YES)$" % name, cache.read_text()) is not None


def is_64bit(tree):
    return cache_option(tree, "PORT_64BIT")


def is_window(tree):
    return cache_option(tree, "PORT_WINDOW_H")


def game_objects(tree):
    game = Path(tree) / "CMakeFiles" / "game.dir"
    return sorted(list(game.rglob("*.o")) + list(game.rglob("*.obj")))  # .obj: a Windows build (phase 7)


def count_high(tree):
    """(sums by key, objects, missing) of the count files OBJECT.high of a tree of the macOS layout."""
    objects = game_objects(tree)
    sums = {}
    missing = []
    for obj in objects:
        side = obj.with_name(obj.name + ".high")
        if not side.exists():
            missing.append(obj)
            continue
        for line in side.read_text().splitlines():
            m = re.fullmatch(r"(\w+) (\d+)", line.strip())
            if not m:
                raise SystemExit("idoconvcheck.py: %s has a line that is not `KEY N`: %r" % (side, line))
            sums[m.group(1)] = sums.get(m.group(1), 0) + int(m.group(2))
    return sums, len(objects), missing


def check_window(trees, limits, write):
    """The check of the trees of the macOS layout. Returns the exit status."""
    failed = 0
    found = []
    for tree in trees:
        sums, objects, missing = count_high(tree)
        if objects == 0 or missing:
            print("%s: %s" % (tree, "no game object" if objects == 0 else
                              "%d of %d game objects have no count file .high (the rewrite did not run), first: %s"
                              % (len(missing), objects, missing[0])))
            return 1
        if sums.get("r9_narrow_arguments", 0):
            print(f"{tree}: FAIL: R9 changed arguments outside Apple arm64")
            return 1
        found.append((tree, sums, objects))
    if write:
        text = Path(limits).read_text()
        for key in WINDOW_KEYS:
            line = "window_%s %d" % (key, found[0][1].get(key, 0))
            text, n = re.subn(r"(?m)^window_%s \d+$" % key, line, text)
            if n != 1:
                raise SystemExit("idoconvcheck.py: %s has no line `window_%s N`" % (limits, key))
            print("wrote %s to %s" % (line, limits))
        Path(limits).write_text(text)
        return 0
    for tree, sums, objects in found:
        for key in WINDOW_KEYS:
            want = read_limit(limits, "window_" + key)
            status = "OK" if sums.get(key, 0) == want else "FAIL"
            failed |= status == "FAIL"
            print("%s: %s %d in %d game objects, window_%s %d: %s" % (tree, key, sums.get(key, 0), objects, key, want,
                                                                     status))
        print("%s: not checked: %s" % (tree, ", ".join("%s %d" % (k, v) for k, v in sorted(sums.items())
                                                       if k not in HIGH_KEYS)))
    if failed:
        print("idoconvcheck.py: FAIL (a changed count needs a change of %s on its own)" % limits)
    else:
        print("idoconvcheck.py: the high mode's counts in each of %d trees of the macOS layout, as %s"
              % (len(found), limits))
    return int(failed)


def count_tree(tree, suffix=".ido"):
    """(total, objects, missing): the sum of the count files, the number of game objects, those without one."""
    objects = game_objects(tree)
    total = 0
    missing = []
    for obj in objects:
        side = obj.with_name(obj.name + suffix)
        if not side.exists():
            missing.append(obj)
            continue
        text = side.read_text().strip()
        if not text.isdigit():
            raise SystemExit("idoconvcheck.py: %s is not a count: %r" % (side, text))
        total += int(text)
    return total, len(objects), missing


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--builds", nargs="+")
    ap.add_argument("--limits", default=str(ROOT / "port" / "idoconv.txt"))
    ap.add_argument("--write", action="store_true")
    args = ap.parse_args(argv)
    trees = args.builds or [str(ROOT / b) for b in DEFAULT_BUILDS if (ROOT / b).is_dir()]
    if not trees:
        print("idoconvcheck.py: no Clang build tree")
        return 1
    window = [t for t in trees if is_window(t)]
    if window:
        if len(window) != len(trees):
            print("idoconvcheck.py: give the trees of the macOS layout (PORT_WINDOW_H) apart from the others")
            return 1
        return check_window(window, args.limits, args.write)
    failed = 0
    results = []
    zexts = []
    calls = []
    for tree in trees:
        for suffix, found in ((".zext", zexts), (".argzext", calls)) if is_64bit(tree) else ((".ido", results),):
            total, objects, missing = count_tree(tree, suffix)
            if objects == 0:
                print("%s: no game object" % tree)
                failed = 1
                break
            if missing:
                print("%s: %d of %d game objects have no count file %s (the rewrite did not run), first: %s"
                      % (tree, len(missing), objects, suffix, missing[0]))
                failed = 1
                break
            found.append((tree, total, objects))
    if args.write:
        if failed or not (results or zexts):
            return 1
        text = Path(args.limits).read_text()
        if results:
            text = re.sub(r"(?m)^%s \d+$" % KEY, "%s %d" % (KEY, results[0][1]), text)
            print("wrote %s %d to %s" % (KEY, results[0][1], args.limits))
        if zexts:
            text = re.sub(r"(?m)^%s \d+$" % ZEXT_KEY, "%s %d" % (ZEXT_KEY, zexts[0][1]), text)
            print("wrote %s %d to %s" % (ZEXT_KEY, zexts[0][1], args.limits))
        if calls:
            text, n = re.subn(r"(?m)^%s \d+$" % CALL_KEY, "%s %d" % (CALL_KEY, calls[0][1]), text)
            if n != 1:
                raise SystemExit("idoconvcheck.py: %s has no line `%s N`" % (args.limits, CALL_KEY))
            print("wrote %s %d to %s" % (CALL_KEY, calls[0][1], args.limits))
        Path(args.limits).write_text(text)
        return 0
    limit = read_limit(args.limits) if results else None
    for tree, total, objects in results:
        status = "OK" if total == limit else "FAIL"
        if total != limit:
            failed = 1
        print("%s: %d conversions rewritten in %d game objects, %s %d: %s" % (tree, total, objects, KEY, limit, status))
    if zexts:
        zlimit = read_limit(args.limits, ZEXT_KEY)
        for tree, total, objects in zexts:
            status = "OK" if total == zlimit else "FAIL"
            if total != zlimit:
                failed = 1
            print("%s: %d integer-to-pointer conversions zero-extended in %d game objects, %s %d: %s"
                  % (tree, total, objects, ZEXT_KEY, zlimit, status))
    if calls:
        climit = read_limit(args.limits, CALL_KEY)
        for tree, total, objects in calls:
            status = "OK" if total == climit else "FAIL"
            if total != climit:
                failed = 1
            print("%s: %d i32 arguments zero-extended at direct calls in %d game objects, %s %d: %s"
                  % (tree, total, objects, CALL_KEY, climit, status))
    if failed:
        print("idoconvcheck.py: FAIL (a changed count needs a change of %s on its own)" % args.limits)
    elif results:
        print("idoconvcheck.py: %d conversions in each of %d Clang trees, as %s" % (limit, len(results), args.limits))
    else:
        print("idoconvcheck.py: %d zero-extended conversions and %d zero-extended call arguments in each of %d 64-bit "
              "Clang trees, as %s" % (read_limit(args.limits, ZEXT_KEY), read_limit(args.limits, CALL_KEY), len(zexts),
                                      args.limits))
    return failed


if __name__ == "__main__":
    sys.exit(main())
