#!/usr/bin/env python3
"""Fail if game code stores a function that returns a narrow integer in a pointer whose type returns a wider one.

    narrowretcheck.py [--census DIR]

The IDO code of the N64 returns a char or a short in the whole of $v0, and a caller that calls through an `int`
pointer reads the whole register. On x86, the System V ABI leaves the upper bits of %eax undefined for a char or a
short return, and Clang sets only %al or %ax. A caller through an `int (*)()` pointer then tests bits that the
function never set. That made the first STATE difference of the Cog recording at 73,567: particle_updateFlickerSprite
returned s8 through gQuadSpriteUpdateFuncs, and "dead" read as alive.

The check reads the Clang census (port/tools/census.py, DIR/clang/summary.json, default port/build/census): each
site of -Wincompatible-function-pointer-types with its message, in the game set. A site fails when the function
returns signed char, unsigned char, short, unsigned short or _Bool, and the pointer's type returns something else
that is not void. A message in a form that the check does not know fails too, so a new Clang wording
cannot pass unread. The fix is a byte-identical cleanup of the decompilation (the function declared with its table's
type) or, where no such form exists, a counted port edit that declares the function s32 for the port
(math_randomU8; port/docs/questions.md, question 67). A cast to the table's type, or a mismatch between two files, gives
no warning: the census cannot see it.
"""
import argparse
import json
import re
import sys
from pathlib import Path

PORT = Path(__file__).resolve().parents[1]
NARROW = {"signed char", "unsigned char", "char", "short", "unsigned short", "_Bool"}
# 'T' or 'T' (aka 'U'): the canonical type is the aka form when Clang gives one
TYPE = re.compile(r"'([^']+)'(?: \(aka '([^']+)'\))?")


def return_type(fn_type):
    """The return type of a function or function-pointer type: the text before its first '('."""
    return fn_type.split("(", 1)[0].strip()


# The forms of the message. Clang names the pointer first in some and the function first in others.
POINTER_FIRST = ("initializing ", "assigning to ")
FUNCTION_FIRST = ("passing ", "returning ", "sending ", "converting ")
PREFIX = "incompatible function pointer types "


def narrow_sites(sites):
    """sites: [where, message] of -Wincompatible-function-pointer-types. Returns (bad, unread): bad has (where,
    pointer return, function return, function type) for each narrow return stored in a wider pointer, and unread
    has (where, message) for each message in a form that the check does not know."""
    bad, unread = [], []
    for where, msg in sites:
        types = [aka or name for name, aka in TYPE.findall(msg)]
        form = msg[len(PREFIX):] if msg.startswith(PREFIX) else ""
        if len(types) < 2 or not form.startswith(POINTER_FIRST + FUNCTION_FIRST):
            unread.append((where, msg))
            continue
        pointer, function = (types[0], types[1]) if form.startswith(POINTER_FIRST) else (types[1], types[0])
        pr, fr = return_type(pointer), return_type(function)
        if fr in NARROW and pr not in NARROW and pr != "void":
            bad.append((where, pr, fr, function))
    return bad, unread


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--census", type=Path, default=PORT / "build" / "census")
    a = ap.parse_args(argv)
    path = a.census / "clang" / "summary.json"
    if not path.exists():
        print("narrowretcheck: FAIL: %s does not exist (run port/tools/census.py --cc clang first)" % path)
        return 1
    game = json.loads(path.read_text()).get("game", {})
    if "function_pointer_type_sites" not in game:
        print("narrowretcheck: FAIL: %s has no function_pointer_type_sites (a census from before this check)" % path)
        return 1
    sites = game["function_pointer_type_sites"]
    bad, unread = narrow_sites(sites)
    for where, pointer, function, ftype in bad:
        print("%s: a function that returns %s in a pointer that returns %s (%s)" % (where, function, pointer, ftype))
    for where, msg in unread:
        print("%s: a message in a form that the check cannot read: %s" % (where, msg))
    fail = bad or unread
    print("narrowretcheck: %d function-pointer type sites, %d narrow returns in a wider pointer, %d unread: %s"
          % (len(sites), len(bad), len(unread), "FAIL" if fail else "PASS"))
    return 1 if fail else 0


if __name__ == "__main__":
    sys.exit(main())
