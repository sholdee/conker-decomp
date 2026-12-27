#!/usr/bin/env python3
"""wine_window.py FOLDER COMMAND...: run COMMAND in a new Wine folder in which a program can make a window that nobody
sees.

Without a display Wine makes no window at all, so the session's hidden window (launcher/session_signals.h) gets no
messages. Wine's null driver makes one. Wine reads the driver when the first program of a Wine folder starts, and the
folder of the toolchain serves other tests at the same time. So these tests get a folder of their own: FOLDER, which is
removed at the end (about 700 MB)."""
import contextlib
import os
from pathlib import Path
import shutil
import subprocess
import sys


@contextlib.contextmanager
def folder(path):
    before = os.environ.get("WINEPREFIX")
    shutil.rmtree(path, ignore_errors=True)
    path.mkdir(parents=True)
    os.environ["WINEPREFIX"] = str(path)
    try:
        subprocess.run(["wine", "reg", "add", r"HKCU\Software\Wine\Drivers", "/v", "Graphics", "/d", "null", "/f"],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        subprocess.run(["wineserver", "-w"], check=True)  # the next program starts Wine again, with the driver
        yield
    finally:
        subprocess.run(["wineserver", "-k"], check=False)  # this folder's Wine only
        subprocess.run(["wineserver", "-w"], check=False)
        if before is None:
            del os.environ["WINEPREFIX"]
        else:
            os.environ["WINEPREFIX"] = before
        shutil.rmtree(path, ignore_errors=True)


if __name__ == "__main__":
    with folder(Path(sys.argv[1]).resolve()):
        status = subprocess.run(sys.argv[2:]).returncode
    sys.exit(status)
