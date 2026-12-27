#!/usr/bin/env python3
"""Checks that the ROM data objects survive the boot (port/src/data/romdata.c).

    romdata_boot_check.py CONKER BUILD

BUILD is the CMake compiler and build type (GNU-Debug, Clang-Release). The test boots the port without a
recording and requires a clean exit after 2,403 main-thread logic frames. It skips with status 77 when there
is no ROM at CONKER_PORT_ROM or CONKER_ROM. At the limit, the port checks that each read-only object still holds what
was loaded, and prints one sample. The test passes if no object changed (the cold-reset clear of boot_entry
once erased them). Where the US extract exists (conker/asm/data, from `make extract`), the sample's bytes must also be
the extract's bytes in host order: the value that the N64 unpacks, converted by the declared width. Without
the extract the test says that it leaves out this one comparison: the sample is in the packed game_data
segment, and only the extract holds those bytes unpacked.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

from romdata_extract import us_extract_files

REPO = Path(__file__).resolve().parents[2]

FRAMES = 2403


def stop_reason(out):
    """The stop, from the program's output: the trap stub, the named check, the sanitizer report, the fault or the fatal error."""
    m = re.search(r"^conker: trap stub: (\w+)", out, re.M)
    if m:
        return "trap stub " + m.group(1)
    m = re.search(r"^conker: check: (\w+)", out, re.M)
    if m:
        return "check " + m.group(1)
    m = re.search(r"(\w+Sanitizer):\s*([\w-]+)", out)
    if m:
        g = re.search(r"located \d+ bytes after global variable '(\w+)'", out)
        f = re.search(r"runtime error: (.*)", out)
        where = " after " + g.group(1) if g else (": " + f.group(1).strip() if f else "")
        return "%s %s%s" % (m.group(1), m.group(2), where)
    m = re.search(r"runtime error: (.*)", out)
    if m:
        return "runtime error: " + m.group(1)
    m = re.search(r"^conker: (segmentation fault|bus error)( at 0x[0-9a-f]+)?", out, re.M | re.I)
    if m:
        return "fault: " + m.group(1) + (m.group(2) or "")
    m = re.search(r"^conker: (completed [0-9]+ logic frames without a recording)$", out, re.M)
    if m:
        return m.group(1)
    m = re.search(r"^conker: (?!ROM|oracle)(.*)", out, re.M)
    return "other: " + m.group(1) if m else "no stop"


def check_stop(returncode, out):
    got = stop_reason(out)
    want = f"completed {FRAMES} logic frames without a recording"
    if returncode != 0:
        return f"exit status {returncode}: {got}"
    if got != want:
        return f"{got}. Expected: {want}"
    # Free play goes on without a bank record (port/src/audio/bankrecord.c). This boot always has one, so a missing one means
    # that the build lost the bank lists.
    if "audio_fetchBank: no free bank record" in out:
        return "audio_fetchBank found no free bank record"
    return None


def main():
    rom = os.environ.get("CONKER_PORT_ROM") or os.environ.get("CONKER_ROM")
    if not rom or not Path(rom).exists():
        print("romdata_boot_check: no ROM (CONKER_PORT_ROM): skipped")
        return 77
    env = {name: value for name, value in os.environ.items()
           if not name.startswith(("PORT_LIVE_", "PORT_ORACLE_"))
           and name not in ("PORT_REALTIME", "PORT_PICTURE", "PORT_AUDIO_MIXER")}
    env["PORT_ORACLE_FRAMES"] = str(FRAMES)
    run = subprocess.run([sys.argv[1], rom], capture_output=True, text=True, timeout=300, env=env)
    out = run.stderr
    build = sys.argv[2] if len(sys.argv) > 2 else "unknown"
    error = check_stop(run.returncode, out)
    if error:
        print(f"romdata_boot_check: {build}: {error}")
        print("\n".join(out.splitlines()[-10:]))
        return 1
    print(f"romdata_boot_check: {build} completed {FRAMES} logic frames without a recording")
    m = re.search(r"ROM data check: (\d+) of (\d+) read-only objects changed", out)
    s = re.search(r"ROM data sample: (\w+) width (\d+) bytes ([0-9a-f]{8})", out)
    if not m:
        print("romdata_boot_check: the program printed no ROM data check. The end of its output:")
        print("\n".join(out.splitlines()[-10:]))
        return 1
    ok = m.group(1) == "0" and int(m.group(2)) > 0
    print("romdata_boot_check: %s of %s read-only objects changed" % (m.group(1), m.group(2)))
    if not s:
        print("romdata_boot_check: the program printed no ROM data sample")
        return 1
    name, width, got = s.group(1), int(s.group(2)), s.group(3)
    files = us_extract_files(REPO / "conker")
    if not files:
        print("romdata_boot_check: %s holds %s. Not compared: no US extract in conker/asm/data." % (name, got))
        return 0 if ok else 1
    raw = ""
    for f in files:
        text = f.read_text(errors="replace")
        i = text.find("glabel %s\n" % name)
        if i >= 0:
            raw = "".join(re.findall(r"/\*\s*[0-9A-F]+\s+[0-9A-F]+\s+([0-9A-F]+)\s*\*/", text[i:i + 400]))[:8].lower()
            break
    w = max(width, 1)
    want = "".join(raw[k:k + 2 * w][::-1][j:j + 2][::-1] for k in range(0, 8, 2 * w) for j in range(0, 2 * w, 2))
    print("romdata_boot_check: %s holds %s, the extract gives %s in host order" % (name, got, want))
    return 0 if ok and got == want else 1


if __name__ == "__main__":
    sys.exit(main())
