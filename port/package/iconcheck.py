#!/usr/bin/env python3
"""Check that Windows programs hold the program icon, the project's .ico (port/package/icon/README.md).

    port/package/iconcheck.py PROGRAM.exe...

Run it where llvm-readobj is: in the container of port/toolchain/windows. For each program:
- llvm-readobj --coff-resources lists icon group 1 (GROUP_ICON) and as many icons (ICON) as the .ico has images,
- the group and its images make the .ico again byte for byte (single_exe.program_icon). SDL then gives each window
  of the program that icon: with no SDL_HINT_WINDOWS_INTRESOURCE_ICON, SDL 2.32.10 takes the first icon group of the
  program for its window class, and Windows chooses the size of each place (port/front/window_icon.h).
port/front/build.sh --windows, port/launcher/sdl/build.sh --windows and port/rt64/build-windows.sh run it on
presenter.exe, sloprano64.exe and conker-play.exe, windows.py on the programs of the package and on the single .exe,
and the starter tests on a start program.
"""
from pathlib import Path
import re
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import single_exe  # noqa: E402


def readobj_types(program):
    """{resource type: [names]} of the top two levels, as llvm-readobj --coff-resources lists them."""
    text = subprocess.run(["llvm-readobj", "--coff-resources", str(program)], check=True, capture_output=True,
                          text=True).stdout
    types, current = {}, None
    for line in text.splitlines():
        if m := re.fullmatch(r"  Type: (\S+) \(ID (\d+)\) \[", line):
            current = types.setdefault(m.group(1), [])
        elif current is not None and (m := re.fullmatch(r"    Name: \(ID (\d+)\) \[", line)):
            current.append(int(m.group(1)))
    return types


def check(program):
    """None if the program holds the icon, else the reason."""
    ico = single_exe.icon()
    images = struct.unpack_from("<H", ico, 4)[0]
    types = readobj_types(program)
    if types.get("GROUP_ICON") != [1] or len(types.get("ICON", [])) != images:
        return (f"llvm-readobj lists the icon groups {types.get('GROUP_ICON')} and {len(types.get('ICON', []))} "
                f"icons, not group 1 and {images} icons")
    try:
        if single_exe.program_icon(Path(program).read_bytes()) != ico:
            return f"icon group 1 is not {single_exe.ICON.name}"
    except (ValueError, struct.error) as error:
        return f"icon group 1: {error}"
    return None


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__.split("\n\n")[1].strip())
    failed = False
    for program in sys.argv[1:]:
        reason = check(program)
        print(f"{program}: " + (f"FAIL: {reason}" if reason else
                                f"icon group 1 is {single_exe.ICON.name} ({len(single_exe.icon())} bytes)"))
        failed = failed or reason is not None
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
