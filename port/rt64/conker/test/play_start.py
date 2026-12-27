#!/usr/bin/env python3
"""Start conker-play.exe under Wine without a GPU and without a ROM (port/rt64/build-windows.sh).

    play_start.py conker-play.exe conker-gpu.dll STUB.dll STUB-WITHOUT-END.dll
                  STUB-OF-ANOTHER-BUILD.dll windows_gpu.exe

The ROM argument is a text file, so no start reaches the game.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

FAILED = 2  # main's status for a start without a renderer, and the DLL's status
ABORTED = 3  # port_fatal


def start(program, dll, *arguments, pad=(), cwd="/tmp", **variables):
    """The exit status and the messages with this DLL, or with none, beside the program."""
    # The program must find its DLL and its files in a folder with letters outside the code page of Windows.
    with tempfile.TemporaryDirectory(prefix="日本 ") as work:
        work = Path(work)
        shutil.copy(program, work / "conker-play.exe")
        if dll:
            shutil.copy(dll, work / "conker-gpu.dll")
        (work / "rom.txt").write_text("not a ROM")
        # Another current folder: the DLL must come from the program's folder.
        run = subprocess.run(["wine", *pad, f"Z:{work}/conker-play.exe", f"Z:{work}/rom.txt", *arguments], cwd=cwd,
                             env=dict(os.environ, PORT_MEMMAP="1", **variables), stdin=subprocess.DEVNULL,
                             stderr=subprocess.PIPE, text=True, errors="replace", timeout=120)
    return run.returncode, run.stderr


def expect(case, result, status, *texts, absent=("memmap with the renderer",)):
    code, log = result
    plain = "\n".join(line for line in log.splitlines() if " memmap region " not in line)
    if (status is not None and code != status) or any(text not in log for text in texts) or \
            any(text in log for text in absent):
        sys.exit(f"play_start: {case}: status {code}\n{plain}")
    print(f"play_start: {case}: passed")


def main(program, dll, stub, old, other, launcher):
    # Only a game with a pad pipe takes graphics options.
    pad = Path(launcher).resolve(), "pad"
    with tempfile.TemporaryDirectory() as folder:
        shutil.copy(stub, Path(folder) / "conker-gpu.dll")  # the search must not find this one
        expect("no DLL", start(program, None, cwd=folder), FAILED,
               "cannot load conker-gpu.dll from the program's folder: Windows error 126", absent=("stub: ",))
    apart = "the files of this package do not belong together: conker-gpu.dll "
    expect("a DLL without a function", start(program, old), FAILED, apart + "has no conker_gpu_end",
           absent=("stub: start",))
    expect("a DLL of another build", start(program, other), FAILED, apart + "is from another build",
           absent=("stub: start",))
    expect("RT64 without Vulkan", start(program, dll), FAILED, "conker: memmap at start", "RT64 preview: ", "Vulkan")
    # The refusal must end the program, not only log. Nothing after it can run.
    for name in "PORT_LIVE_RDP_FD", "PORT_RT64_COMPARE_FD", "PORT_RT64_REPLAY_FD":
        expect(name, start(program, stub, pad=pad, **{name: "4"}), ABORTED,
               f"{name}: the RT64 pipe is not available on Windows", absent=("stub: start", "N64 ROM"))
    with tempfile.TemporaryDirectory() as folder:
        shutil.copy(stub, Path(folder) / "plain.dll")
        result = start(program, stub, "--interpolation", "--widescreen=21:9", "--frame-rate=60", "--resolution=5",
                       pad=pad, cwd=folder)
    # The program stops at the file that is not a ROM. An unload of the DLL could hang a graphics driver there.
    expect("a start with options", result, ABORTED, "stub: ranges 111111", "stub: start 0 1 1 21:9 60 0 0 5",
           "stub: a DLL of the current folder is refused", "memmap with the renderer",
           "is not a big-endian (.z64) N64 ROM", absent=("stub: unloaded",))
    log = result[1]
    order = [log.index(text) for text in ("memmap at start", "stub: ranges", "stub: start", "memmap with the renderer")]
    if order != sorted(order) or not re.search(r"memmap region base=0x80000000 size=0x800000 ", log[order[-1]:]):
        sys.exit("play_start: the order of the start is wrong")


if __name__ == "__main__":
    if len(sys.argv) != 7:
        sys.exit(__doc__)
    main(*sys.argv[1:])
