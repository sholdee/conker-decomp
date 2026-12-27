#!/usr/bin/env python3
"""Search the Linux release programs for bytes of the game: the search of the package checks (port/package/romequal.py).

    port/package/release/runcheck.py --rom ROM --extracted DIR PROGRAM...

build.sh runs it on every program that it ships. It accepts no run, also not one of known-tables.tsv: no Linux program
has a row there. Status 1: a program holds a run of 63 bytes or more, or it is missing. The message names its place.
"""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import romequal  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--rom", type=Path, required=True)
    ap.add_argument("--extracted", type=Path, required=True)
    ap.add_argument("programs", type=Path, nargs="+")
    args = ap.parse_args(argv)
    try:
        index = romequal.release_index(args.rom, args.extracted)
        for program in args.programs:
            romequal.check_program(str(program), program.read_bytes(), index, set(), release=True)
    except (romequal.Stop, OSError) as error:
        print(f"runcheck: STOP: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
