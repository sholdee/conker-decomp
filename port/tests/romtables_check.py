#!/usr/bin/env python3
"""The ctest romtables_check of a build with PORT_ROM_TABLES (ADR 0025). Needs the US ROM (CONKER_PORT_ROM or
CONKER_ROM) and the extract (CONKER_PORT_EXTRACTED, the assets/ of `make extract`); without them it skips (77).

    romtables_check.py CONKER

From CONKER it makes, next to it, the check program and the release program of port/package/romtables.py (with the
variable pass, whose game variables come from CONKER and conker.map beside it), and runs each with
PORT_ROM_TABLES_EXIT=1, so that the program ends after the loader and no game starts:
- the check program makes every run from the ROM and finds 0 runs that differ;
- the same program with one changed byte in a run finds that run (status 1);
- the release program loads every run, and the search finds no run of 31 bytes or more outside the allow list, no
  string that the string pass takes and, in the program made again from its map, no variable that the variable pass
  takes;
- the release program stops with a message and status 2 through the loader's own failure path (no port_fatal) when
  it gets a file that is not the ROM, a ROM with one changed byte in a run, or when its map is not at its link
  address.
The tool needs about 2 GB of memory for its index.
"""
import os
from pathlib import Path
import re
import resource
import subprocess
import sys
import tempfile

PORT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(PORT / "package"), str(PORT / "tools")]
import romtables  # noqa: E402
import romequal  # noqa: E402
import romvars  # noqa: E402


def run(program, rom, scratch):
    """(status, output) of program with the loader's exit, with no display (the game never starts)."""
    env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
    env.update(PORT_ROM_TABLES_EXIT="1", SDL_VIDEODRIVER="offscreen", XDG_RUNTIME_DIR=scratch,
               XDG_DATA_HOME=scratch, XDG_CONFIG_HOME=scratch)
    p = subprocess.run([str(program), str(rom)], env=env, capture_output=True, text=True, timeout=120,
                       preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_CORE, (0, 0)))
    return p.returncode, p.stdout + p.stderr


def expect(ok, what, output=""):
    print(f"romtables_check: {'pass' if ok else 'FAIL'}: {what}")
    if not ok:
        print(output)
        sys.exit(1)


def main():
    built = Path(sys.argv[1])
    rom = os.environ.get("CONKER_PORT_ROM") or os.environ.get("CONKER_ROM")
    extracted = os.environ.get("CONKER_PORT_EXTRACTED")
    if not rom or not extracted:
        print("romtables_check: needs CONKER_PORT_ROM and CONKER_PORT_EXTRACTED: skipped")
        return 77
    rom, extracted = Path(rom).resolve(), Path(extracted).resolve()
    original = built.read_bytes()
    if original[:4] != b"\x7fELF":
        print("romtables_check: runs the Linux program only: skipped")
        return 77
    index = romequal.game_index(rom, extracted, romtables.WINDOW, overlaps=True)
    sources = romtables.Sources(romequal.gamedatacheck.rom_bytes(rom), romtables.layout_base(), index)
    names = romvars.Names(built, built.parent / "conker.map")
    with tempfile.TemporaryDirectory(dir=built.parent) as scratch:
        made = {}
        for name, check in (("check", True), ("release", False)):
            data = bytearray(original)
            program = romtables.Program(data)
            variables = romvars.program_variables(program, data, names)
            entries, *_ = romtables.take(data, program, index, sources, check, variables=variables)
            made[name] = Path(scratch) / f"conker-{name}"
            made[name].write_bytes(bytes(data))
            made[name].chmod(0o755)
        expect(variables.offsets, f"the variable pass takes {len(variables.offsets)} entries")
        status, out = run(made["check"], rom, scratch)
        m = re.search(r"ROM tables: checked (\d+) runs, (\d+) bytes .*; (\d+) runs differ", out)
        expect(status == 0 and m and int(m[1]) == len(entries) and m[3] == "0",
               f"the check program makes {len(entries)} runs and none differs", out)

        lo, size = entries[len(entries) // 2][:2]
        data = bytearray(made["check"].read_bytes())
        data[lo + size // 2] ^= 0x5A
        mutated = Path(scratch) / "conker-mutated"
        mutated.write_bytes(bytes(data))
        mutated.chmod(0o755)
        status, out = run(mutated, rom, scratch)
        expect(status == 1 and "1 bytes differ" in out and re.search(r"; 1 runs differ", out),
               "the check program finds one changed byte", out)

        status, out = run(made["release"], rom, scratch)
        expect(status == 0 and re.search(rf"ROM tables: loaded {len(entries)} runs, .*; 0 runs differ", out),
               f"the release program loads {len(entries)} runs", out)
        data = bytearray(made["release"].read_bytes())
        good, bad = romtables.search(data, romtables.Program(data), index)
        expect(not bad, f"the release program holds no run of {2 * romtables.WINDOW - 1} bytes or more outside the "
               f"allow list ({len(good)} runs, {sum(n for _, n, _ in good)} bytes in the inflate tables)",
               "\n".join(f"{at:#x}+{n} {src}" for at, n, src in bad))
        program = romtables.Program(data)
        scan = romtables.reference_scan(program, data)
        strings, left = romtables.search_strings(data, program, sources, scan)
        expect(not strings, f"the release program holds no string that the string pass takes ({len(left)} pieces "
               "left under L1)", "\n".join(f"{at:#x}+{n}" for at, n in strings))
        pieces, rows = romtables.search_variables(data, program, sources, scan, names)
        expect(not pieces, "the release program, made again from its map, holds no variable that the variable pass "
               "takes", "\n".join(v.name for v, verdict, *_ in rows.rows if verdict == "taken"))

        def stops(status, out, message):
            lines = out.strip().splitlines()
            return status == 2 and len(lines) == 1 and lines[0].startswith("conker: ") and message in lines[0]

        status, out = run(made["release"], made["check"], scratch)
        expect(stops(status, out, "is not a big-endian (.z64) N64 ROM"),
               "the release program refuses a file that is not the ROM", out)

        changed = bytearray(rom.read_bytes())
        first = next(e for e in entries if e[3] is None and e[1] >= 8)  # a run of the ROM file
        changed[first[4]] ^= 0x5A
        other = Path(scratch) / "changed.z64"
        other.write_bytes(bytes(changed))
        status, out = run(made["release"], other, scratch)
        expect(stops(status, out, "Is this the US ROM?"), "the release program refuses a ROM with a changed run", out)
        other.unlink()

        data = bytearray(made["release"].read_bytes())
        at = romtables.find_map(data)
        fields = list(romtables.HEADER.unpack_from(data, at))
        fields[6] += 0x1000
        romtables.HEADER.pack_into(data, at, *fields)
        moved = Path(scratch) / "conker-moved"
        moved.write_bytes(bytes(data))
        moved.chmod(0o755)
        status, out = run(moved, rom, scratch)
        expect(stops(status, out, "the program is not at its link address"),
               "the release program stops before any write when its map is not at its link address", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
