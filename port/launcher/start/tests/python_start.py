"""Run start.py of a test program folder as the Python side of compare_start.py.

    python -X utf8 -B python_start.py [ARGUMENT OF start.py]...

start.py runs unchanged, as `python -X utf8 start.py` (the start program of the package starts it so). Only what the
test must fix is replaced, in the same way that start_probe.cpp replaces it for the native side (the variables are
named there): the SHA-1 of the US ROM (route.US_SHA1), time.monotonic, datetime.now, os.getpid, the Windows build, the
message window (oschannel.show_message writes the text to a file) and the variables that Wine would otherwise set.
"""
import datetime
import os
from pathlib import Path
import runpy
import subprocess  # noqa: F401 (imported before time.monotonic is replaced: subprocess keeps the real one)
import sys
import time

for pair in filter(None, os.environ.get("START_TEST_SET", "").split("\x1f")):
    name, _, value = pair.partition("=")
    os.environ[name] = value

program = Path(os.environ["START_TEST_PROGRAM"])
sys.path.insert(0, str(program))
import oschannel  # noqa: E402
import route  # noqa: E402

if os.environ.get("START_TEST_SHA1"):
    route.US_SHA1 = os.environ["START_TEST_SHA1"]


def show_message(text):
    if os.environ.get("START_TEST_MESSAGES"):
        with open(os.environ["START_TEST_MESSAGES"], "ab") as file:
            file.write(text.encode(errors="replace") + b"\x1e")
    return True


oschannel.show_message = show_message

if os.environ.get("START_TEST_CLOCK"):
    values = [float(x) for x in Path(os.environ["START_TEST_CLOCK"]).read_text().split()]
    calls = [0]

    jump = os.environ.get("START_TEST_JUMP")

    def monotonic():
        at = calls[0]
        calls[0] += 1
        extra = 1000.0 if jump and os.path.exists(jump) else 0.0
        if at < len(values):
            return values[at] + extra
        return (values[-1] if values else 0.0) + 0.25 * (at - len(values) + 1) + extra

    time.monotonic = monotonic

if os.environ.get("START_TEST_STAMP"):
    fixed = datetime.datetime.strptime(os.environ["START_TEST_STAMP"], "%Y%m%d-%H%M%S")

    class Fixed(datetime.datetime):
        @classmethod
        def now(cls, tz=None):
            return fixed

    datetime.datetime = Fixed

if os.environ.get("START_TEST_PID"):
    os.getpid = lambda: int(os.environ["START_TEST_PID"])

if os.environ.get("START_TEST_WINBUILD"):
    real = sys.getwindowsversion

    class Version:
        def __init__(self):
            self._real = real()
            self.build = int(os.environ["START_TEST_WINBUILD"])

        def __str__(self):
            return str(self._real)

    sys.getwindowsversion = Version

sys.argv = [str(program / "start.py"), *sys.argv[1:]]
runpy.run_path(str(program / "start.py"), run_name="__main__")
