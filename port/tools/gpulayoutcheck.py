#!/usr/bin/env python3
"""Compare the structs that conker-play.exe passes to conker-gpu.dll, as each side compiles them.

    gpulayoutcheck.py GAME_BUILD DLL_BUILD

Both arguments are Ninja build folders. The game and the DLL use different flags (the game's -mno-ms-bitfields and
-malign-double), and a different layout would give wrong pictures without an error. Clang prints the size of every
struct and the offset of every field. The game's side uses the real source files with their real flags. The DLL's side
uses the flags of inproc.cpp and its first include only, because Clang 18 crashes when it prints all of RT64's
structs. Each struct of rt64/inproc.h and rt64/side_list.h must be equal on both sides. Run it in the container of port/toolchain/windows.
"""
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys

RT64 = Path(__file__).resolve().parents[1] / "rt64"
HEADERS = [RT64 / "inproc.h", RT64 / "side_list.h"]
GAME_SOURCES = ("live_rdp.c", "play_side.c", "main.c")
RECORD = re.compile(r"\(unnamed at (?:.*/)?(inproc\.h|side_list\.h):(\d+):\d+\)$")


def shared_structs():
    """Each struct of the two headers: its file and line, which Clang prints for an unnamed struct, and its name."""
    found = {}
    for header in HEADERS:
        text = header.read_text()
        others = set(re.findall(r'^\s*#\s*include\s*"([^"]*)"', text, re.M)) - {"side_list.h"}
        if others:
            sys.exit(f"gpulayoutcheck: {header.name} includes {', '.join(sorted(others))}. Add it to HEADERS and to "
                     "rt64/interface.cmake first")
        for m in re.finditer(r"^(?:typedef )?(?:struct|union)\b.*?^\}\s*(\w*)", text, re.M | re.S):
            if not m[0].startswith("typedef struct {"):
                sys.exit(f"gpulayoutcheck: {header.name}: write each shared struct as 'typedef struct {{ ... }} Name;'")
            found[header.name, text.count("\n", 0, m.start()) + 1] = m[1]
        if re.search(r"^[ \t]+.*\b(struct|union)\b.*\{|^[ \t]+(?!//).*\w[ \t]*:[ \t]*\d+[ \t]*;", text, re.M):
            sys.exit(f"gpulayoutcheck: {header.name}: a nested struct or a bit-field. This check cannot read it")
    return found


def layouts(dump):
    """{(header, line): (size, [(offset, field)])} of the shared structs in Clang's -fdump-record-layouts output."""
    found = {}
    for block in dump.split("*** Dumping AST Record Layout\n")[1:]:
        lines = block.splitlines()
        record = RECORD.search(lines[0])
        size = re.search(r"\[sizeof=(\d+)", block)
        if not record or not size:
            continue
        fields = [(int(m[1]), re.sub(r"\(unnamed at .*?\)", "", m[2])) for line in lines[1:]
                  if (m := re.match(r"\s*(\d+) \|\s+(.*\S)\s*$", line))]
        found[record[1], int(record[2])] = int(size[1]), fields
    return found


def commands(build, wanted, output):
    """The compile command of each wanted source, without its output files."""
    out = subprocess.run(["ninja", "-C", build, "-t", "compdb"], capture_output=True, text=True, check=True).stdout
    for entry in json.loads(out):
        source = Path(entry["file"])
        if source.name not in wanted or not re.search(output, entry["output"]):
            continue
        words, command = shlex.split(entry["command"]), []
        while words:
            word = words.pop(0)
            if word in ("-o", "-MT", "-MF"):
                words.pop(0)
            elif word not in ("-c", "-MD"):
                command.append(word)
        yield source.name, entry["directory"], command


def dumped(build, wanted, output, probe=None):
    found = {}
    for name, directory, command in commands(build, wanted, output):
        if probe:
            if Path(command[-1]).name != name:
                sys.exit(f"gpulayoutcheck: {name} is not the last word of its compile command")
            command[-1:] = ["-x", "c++", "-"]
        command += ["-fsyntax-only", "-Xclang", "-fdump-record-layouts-complete"]
        out = subprocess.run(command, cwd=directory, input=probe or "", stdout=subprocess.PIPE, text=True,
                             check=True).stdout
        found[name] = layouts(out)
    missing = set(wanted) - set(found)
    if missing:
        sys.exit(f"gpulayoutcheck: {build}: no compile command for {', '.join(sorted(missing))}")
    return found


def compare(names, game, dll):
    """The differences, as text. A game source can see only some of the structs."""
    problems = []
    for key, name in names.items():
        if key not in dll:
            problems.append(f"{name}: no layout in conker-gpu.dll")
            continue
        size, fields = dll[key]
        sources = {source: found[key] for source, found in game.items() if key in found}
        if not sources:
            problems.append(f"{name}: no layout in the game")
        for source, (bytes_, others) in sources.items():
            if (bytes_, others) != (size, fields):
                first = next((f"{a} / {b}" for a, b in zip(others, fields) if a != b), "another number of fields")
                problems.append(f"{name}: {bytes_} bytes in {source}, {size} in the DLL, first difference {first}")
    return problems


def main(game_build, dll_build):
    names = shared_structs()
    game = dumped(game_build, GAME_SOURCES, r"conker-play")
    first = re.search(r"^\s*#.*", (RT64 / "inproc.cpp").read_text(), re.M)[0]
    if first != '#include "inproc.h"':
        sys.exit("gpulayoutcheck: inproc.cpp must include inproc.h first, because this check reads only that")
    probe = f'#include "{RT64 / "inproc.h"}"\n'
    dll = dumped(dll_build, ("inproc.cpp",), r"conker-gpu", probe)["inproc.cpp"]
    problems = compare(names, game, dll)
    if problems:
        sys.exit("gpulayoutcheck: " + "\ngpulayoutcheck: ".join(problems))
    fields = sum(len(dll[key][1]) for key in names)
    print(f"gpulayoutcheck: {len(names)} structs ({fields} fields) are equal in conker-play.exe and conker-gpu.dll")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(*sys.argv[1:])
