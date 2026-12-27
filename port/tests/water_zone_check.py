#!/usr/bin/env python3
"""Runs tests/water_zone.c with the addresses of the program's variables (needs the ROM: skipped with status 77 without).

    water_zone_check.py WATER_ZONE CONKER [RUNNER]

RUNNER (wine) starts a Windows WATER_ZONE; the Windows program has a fixed load address, so the symbols are valid there
too. The ROM comes from CONKER_PORT_ROM."""
import os
from pathlib import Path
import subprocess
import sys

NAMES = {"gNextLevel", "gPlayerSpawnPoints", "gLevelChangeRequest", "gFrontEndState", "level", "gViewCameraZones"}


def addresses(program):
    for tool in ("llvm-nm", "llvm-nm-18", "nm"):
        try:
            out = subprocess.run([tool, program], capture_output=True, text=True, check=True).stdout
        except (OSError, subprocess.CalledProcessError):
            continue
        found = {p[2]: int(p[0], 16) for p in (line.split() for line in out.splitlines()) if len(p) == 3 and p[2] in NAMES}
        if found.keys() == NAMES:
            return found
    sys.exit(f"water_zone_check: no addresses of {sorted(NAMES)} in {program}")


def main():
    rom = os.environ.get("CONKER_PORT_ROM")
    if not rom or not Path(rom).exists():
        print("water_zone_check: no ROM (CONKER_PORT_ROM): skipped")
        return 77
    env = {k: v for k, v in os.environ.items() if not k.startswith("PORT_")}
    env["PORT_REALTIME"] = "0"
    values = [f"{name}={value:#x}" for name, value in addresses(sys.argv[2]).items()]
    return subprocess.run([*sys.argv[3:], sys.argv[1], sys.argv[2], rom, *values], env=env, timeout=1200).returncode


if __name__ == "__main__":
    sys.exit(main())
