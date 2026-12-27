"""The launcher in compare_start.py: compare_start.py copies this file to PROGRAM/play, where start.py starts it.

It writes its arguments and its parent's process id to START_TEST_ARGS, then the output of START_TEST_OUTPUT (a JSON list of
["out" or "err", hex bytes]) in that order, and ends with START_TEST_STATUS (a number, SIGTERM or SIGSEGV on Linux, or CRASH
on Windows).
"""
import json
import os
import signal
import sys
import time


def word(text):
    return text.encode("utf-16-le", "surrogatepass").hex() if os.name == "nt" else os.fsencode(text).hex()


def parent():
    if os.name != "nt":
        return os.getppid()
    # os.getppid() of Python 3.12 on Windows calls PssCaptureSnapshot, which Wine does not have.
    import ctypes

    class Basic(ctypes.Structure):
        _fields_ = [(name, ctypes.c_void_p) for name in ("status", "peb", "affinity", "priority", "pid", "parent")]

    info = Basic()
    ctypes.windll.ntdll.NtQueryInformationProcess(ctypes.c_void_p(-1), 0, ctypes.byref(info), ctypes.sizeof(info),
                                                   None)
    return info.parent


with open(os.environ["START_TEST_ARGS"], "w") as record:
    json.dump({"argv": [word(x) for x in sys.argv[1:]], "ppid": parent()}, record)
if os.environ.get("START_TEST_OUTPUT"):
    with open(os.environ["START_TEST_OUTPUT"]) as chunks:
        for stream, data in json.load(chunks):
            os.write(1 if stream == "out" else 2, bytes.fromhex(data))
if os.environ.get("START_TEST_TAIL"):
    # Close the pipe, wait, then make the file START_TEST_JUMP: a start that reads the end of the output only after the
    # launcher ended sees the clock 1000 s later.
    with open(os.devnull, "wb") as null:
        os.dup2(null.fileno(), 1)
        os.dup2(null.fileno(), 2)
    time.sleep(float(os.environ["START_TEST_TAIL"]))
    open(os.environ["START_TEST_JUMP"], "w").close()
status = os.environ.get("START_TEST_STATUS", "0")
if status == "SIGTERM":
    os.kill(os.getpid(), signal.SIGTERM)
if status == "SIGSEGV":  # Linux: a crash of the launcher, with no core file
    import resource
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    os.kill(os.getpid(), signal.SIGSEGV)
if status == "CRASH":  # Windows: the status of an access violation, 0xC0000005, which sys.exit cannot give
    import ctypes
    ctypes.windll.kernel32.ExitProcess(0xC0000005)
sys.exit(int(status))
