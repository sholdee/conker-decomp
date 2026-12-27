"""Enable the signed DIV fallback in the pinned legacy x86-64 core."""

import argparse
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--signed-div", choices=("0", "1"), required=True)
    args = parser.parse_args()
    if args.signed_div == "0":
        return

    header = args.source / "src/device/r4300/x86_64/interpret.h"
    lines = header.read_text().splitlines(keepends=True)
    anchor = "//#define INTERPRET_DIV\n"
    if lines.count(anchor) != 1 or "#define INTERPRET_DIV\n" in lines:
        raise ValueError(f"{header}: expected one disabled INTERPRET_DIV switch")
    # The legacy recompiler can leave LO and HI unwritten on a zero divisor.
    # Its existing cached handler assigns both registers on every signed DIV.
    lines[lines.index(anchor)] = "#define INTERPRET_DIV\n"
    header.write_text("".join(lines))


if __name__ == "__main__":
    main()
