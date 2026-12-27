#!/usr/bin/env python3
"""The tests of the start program of the single .exe (starter.c) under Wine. ctest runs one case each:

    test_starter.py CASE WORK

Run them in the container of port/toolchain/windows (port/docs/packaging.md, "The single .exe"). Each case builds small start
programs with single_exe.py. Their payload holds a stand-in for the launcher sloprano64.exe (test/fake_launcher.c) that
writes its arguments to a file and ends with a given status. test/runner.c starts each program with its own LOCALAPPDATA, because
Wine sets that variable itself when it starts a program from Linux. Wine has no display here, so a message window of
the start program opens nowhere; the test reads the start program's log instead. Wine is not Windows: there a folder
in which a program has a file open cannot be renamed, under Wine it can. The tests of a runtime in use rely on the
handle that the start program keeps open on its folder.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import single_exe  # noqa: E402

STATUS = 7
VERSION = "1.0.0"
ARGS = ["a", "b c", 'é "quoted"', "--renderer", "software", "ends\\", ""]


def windows_path(path):
    return "Z:" + str(path).replace("/", "\\")


def quote(argument):
    return subprocess.list2cmdline([argument]) if argument else '""'


class Case:
    def __init__(self, work):
        self.work = work
        shutil.rmtree(work, ignore_errors=True)
        work.mkdir(parents=True)
        self.local = work / "Local Jörg 日本"
        self.local.mkdir()
        for name in "fake_launcher", "runner":
            subprocess.run(["x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-municode", HERE / f"test/{name}.c",
                            "-o", work / f"{name}.exe"], check=True)
        self.files = [("sloprano64.exe", (work / "fake_launcher.exe").read_bytes()), ("version.txt", b"test\r\n"),
                      ("licenses/NOTICE.txt", b"notice\r\n"), ("Jörg/日本/data.bin", bytes(range(256)) * 300),
                      ("empty.txt", b"")]
        self.exe = work / "Program Ünï" / "Sloprano64-1.0.0-test.exe"
        self.exe.parent.mkdir()
        self.hash = single_exe.build(self.files, VERSION, self.exe, work / "build")
        self.key = f"{VERSION}-{self.hash[:12]}"

    @property
    def runtime(self):
        return self.local / "Sloprano64/runtime"

    def start(self, *args, exe=None, status=STATUS, sleep=0, wait=True, report="report.txt", pause=0):
        env = dict(os.environ, LC_ALL="C.UTF-8", WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml=",
                   TEST_STATUS=str(status), TEST_REPORT=windows_path(self.work / report), TEST_SLEEP_MS=str(sleep),
                   S64_TEST_PAUSE_MS=str(pause))
        line = " ".join([quote(windows_path(exe or self.exe)), *map(quote, args)])
        local = f"LOCALAPPDATA={windows_path(self.local)}"
        process = subprocess.Popen(["wine", self.work / "runner.exe", local, line], env=env, cwd="/tmp",
                                   stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if not wait:
            return process
        out = process.communicate(timeout=300)[0].decode("utf-8", "replace")
        return process.returncode, "\n".join(l for l in out.splitlines() if ":fixme:" not in l)

    def report(self, name="report.txt"):
        """(SLOPRANO64_FOLDER, [arguments after sloprano64.exe])"""
        lines = (self.work / name).read_text(encoding="utf-8").split("\n")[:-1]
        (self.work / name).unlink()
        return lines[0], lines[2:]

    def folders(self):
        return sorted(p.name for p in self.runtime.iterdir()) if self.runtime.is_dir() else []

    def logs(self):
        logs = self.local / "Sloprano64/logs"
        return [p.read_text(encoding="utf-8") for p in sorted(logs.glob("starter-*.txt"))] if logs.is_dir() else []

    def check_runtime(self):
        folder = self.runtime / self.key
        for name, data in self.files:
            if (folder / name).read_bytes() != data:
                fail(f"{name} differs in the runtime folder")
        if (folder / "complete.txt").read_bytes() != f"{self.hash}\r\n".encode():
            fail("complete.txt does not hold the hash")
        names = {p.relative_to(folder).as_posix() for p in folder.rglob("*") if p.is_file()}
        if names != {n for n, _ in self.files} | {"complete.txt"}:
            fail(f"the runtime folder holds {sorted(names)}")


def fail(text):
    sys.exit(f"test_starter: FAIL: {text}")


def expect(result, status, *texts, absent=()):
    code, out = result
    if code != status or any(t not in out for t in texts) or any(t in out for t in absent):
        fail(f"status {code} (wanted {status}), output:\n{out}")


def case_unpack(c):
    """The first start unpacks, starts sloprano64.exe with the player's arguments and returns its status."""
    expect(c.start(*ARGS), STATUS)
    folder, args = c.report()
    if folder != windows_path(c.exe.parent):
        fail(f"SLOPRANO64_FOLDER is {folder}")
    if args != ARGS:
        fail(f"the arguments are {args}")
    if c.folders() != [c.key]:
        fail(f"runtime holds {c.folders()}")
    c.check_runtime()
    if c.logs():
        fail(f"the start program wrote a log of errors: {c.logs()}")
    expect(c.start(status=0), 0)
    if c.report()[1] != []:
        fail("a start without arguments passed some")


def case_damaged(c):
    """A changed byte of the payload: a message, status 1, and nothing unpacked."""
    data = bytearray(c.exe.read_bytes())
    payload = single_exe.payload(c.files)
    at = bytes(data).find(payload)
    for where, what in (at + 20, "list"), (at + len(payload) - 1000, "data"):
        damaged = c.work / f"damaged-{what}.exe"
        copy = bytearray(data)
        copy[where] ^= 0x40
        damaged.write_bytes(copy)
        expect(c.start(exe=damaged), 1)
        if c.folders() != [] or (c.work / "report.txt").exists():
            fail(f"a damaged program ({what}) unpacked {c.folders()} or started sloprano64.exe")
        logs = c.logs()
        if len(logs) != 1 or "The program file is damaged. Download it again." not in logs[0] or \
                "SHA-256 of its payload" not in logs[0]:
            fail(f"the log of a damaged program ({what}): {logs}")
        shutil.rmtree(c.local / "Sloprano64/logs")


def case_file_digest(c):
    """A payload with the right hash of the whole, and a wrong SHA-256 of one file in its list: a message that names
    the file, status 1, and no runtime folder."""
    data = bytearray(single_exe.payload(c.files))
    data[16 + 12] ^= 0x40  # the first byte of the SHA-256 of the first file, sloprano64.exe
    exe = c.work / "digest.exe"
    single_exe.build_payload(bytes(data), VERSION, exe, c.work / "build-digest")
    expect(c.start(exe=exe), 1)
    if [f for f in c.folders()] != [] or (c.work / "report.txt").exists():
        fail(f"a wrong file digest unpacked {c.folders()} or started sloprano64.exe")
    logs = c.logs()
    if len(logs) != 1 or "The file sloprano64.exe does not have its SHA-256" not in logs[0]:
        fail(f"the log of a wrong file digest: {logs}")


def case_list(c):
    """A payload with the right hash and a list that does not fit, or a name outside the folder."""
    good = single_exe.payload(c.files)
    bad = {"name": good.replace(b"empty.txt", b"../ty.txt", 1), "count": good[:8] + b"\x09" + good[9:],
           "short": good[:-1]}
    for what, payload in bad.items():
        exe = c.work / f"{what}.exe"
        single_exe.build_payload(payload, VERSION, exe, c.work / f"build-{what}")
        expect(c.start(exe=exe), 1)
        if c.folders() != [] or "does not fit" not in "".join(c.logs()):
            fail(f"a payload with a bad {what} gave {c.folders()} {c.logs()}")
        shutil.rmtree(c.local / "Sloprano64", ignore_errors=True)


def case_existing(c):
    """A complete runtime is used as it is. One with a wrong size or without complete.txt is unpacked again."""
    expect(c.start(), STATUS)
    start = c.runtime / c.key / "version.txt"
    start.write_bytes(b"#" * len(c.files[1][1]))  # same size: the start program does not read the bytes
    expect(c.start(), STATUS)
    if start.read_bytes() != b"#" * len(c.files[1][1]):
        fail("a complete runtime was unpacked again")
    for damage in (lambda: start.write_bytes(b"longer " * 10), lambda: (c.runtime / c.key / "complete.txt").unlink(),
                   lambda: (c.runtime / c.key / "complete.txt").write_text("0" * 64 + "\r\n"),
                   lambda: (c.runtime / c.key / "Jörg/日本/data.bin").unlink()):
        damage()
        expect(c.start(), STATUS)
        c.check_runtime()
        if c.folders() != [c.key]:
            fail(f"after a repair the runtime holds {c.folders()}")


def case_race(c):
    """Six starts at once on a new machine: all play, one runtime folder stays and no temporary one."""
    processes = [c.start(wait=False, report=f"report-{i}.txt") for i in range(6)]
    for process in processes:
        out = process.communicate(timeout=300)[0].decode("utf-8", "replace")
        if process.returncode != STATUS:
            fail(f"a start of the race ended with {process.returncode}:\n{out}")
    if c.folders() != [c.key]:
        fail(f"after the race the runtime holds {c.folders()}")
    c.check_runtime()
    if c.logs():
        fail(f"the race wrote errors: {c.logs()}")


def case_console(c):
    """--console passes the text of the game to the console or the output of the start, and is not an argument of
    launcher. Without it the text goes only to the log of the launcher's start role."""
    expect(c.start("--console", "x"), STATUS, "fake launcher output line")
    if c.report()[1] != ["x"]:
        fail("--console reached the launcher")
    expect(c.start("x"), STATUS, absent=("fake launcher output line",))
    expect(c.start("x", "--console", status=0), 0, "fake launcher output line")


def case_old(c):
    """After its own unpack the start program removes older complete runtimes, the temporary folders of starts that
    ended and the folders that a removal left. It keeps a runtime in use and folders without complete.txt."""
    # Only the names that the start program makes go: <version>-<12 hex digits>[.tmp-<pid>][.remove-<pid>].
    ours = ["0.9.0-aaaaaaaaaaaa", "0.9.0-bbbbbbbbbbbb.tmp-999999", "0.9.0-cccccccccccc.remove-12",
            "0.9.0-dddddddddddd.tmp-999998.remove-12"]
    others = ["not-ours", "notes.remove-later", "notes.tmp-999999", "1.0.0-aaaaaaaaaaaz.remove-1",
              "0.9.0-aaaaaaaaaaaa.tmp-x", "0.9-aaaaaaaaaaaa", "0.9.0-aaaaaaaaaaaa.remove-1.tmp-2",
              "0.9.0-AAAAAAAAAAAA", "0.9.0-aaaaaaaaaaaa.old", "0.9.0-ffffffffffff.tmp-4294967297",
              "0.9.0-111111111111.tmp-0000999997", "00.09.00-222222222222"]
    for name in ours + others:
        folder = c.runtime / name
        (folder / "sub").mkdir(parents=True)
        (folder / "sub/file.txt").write_text("x")
        (folder / "complete.txt").write_text("1" * 64 + "\r\n")
    expect(c.start(), STATUS)
    if c.folders() != sorted([c.key, *others]):
        fail(f"after the removal the runtime holds {c.folders()}")
    for name in others[1:]:
        shutil.rmtree(c.runtime / name)
    # A runtime in use stays: another version plays while this one unpacks again.
    other = c.work / "other.exe"
    other_hash = single_exe.build(c.files + [("other.txt", b"other")], "1.0.1", other, c.work / "build-other")
    other_key = f"1.0.1-{other_hash[:12]}"
    playing = c.start(exe=other, sleep=15000, wait=False, report="other.txt")
    deadline = time.time() + 120
    while not (c.work / "other.txt").exists() and time.time() < deadline:
        time.sleep(0.5)
    if c.folders() != sorted([other_key, "not-ours"]):
        fail(f"the unpack of the other version did not remove this one, which was not in use: {c.folders()}")
    expect(c.start(), STATUS)
    if other_key not in c.folders():
        fail(f"a runtime in use was removed: {c.folders()}")
    playing.communicate(timeout=300)
    if playing.returncode != STATUS:
        fail(f"the start of the other version ended with {playing.returncode}")
    # Not in use any more: the next unpack of this version removes it.
    shutil.rmtree(c.runtime / c.key)
    expect(c.start(), STATUS)
    if c.folders() != sorted([c.key, "not-ours"]):
        fail(f"an old runtime that is not in use stayed: {c.folders()}")


def case_versions(c):
    """Two versions at once. Start A renames its runtime into place and waits there (S64_TEST_PAUSE, a build of the
    tests only) before it opens the folder. Start B of another version unpacks meanwhile. Its removal of old runtimes
    must wait for the lock of A, and A plays."""
    a = c.work / "a.exe"
    single_exe.build(c.files, VERSION, a, c.work / "build-a", test_pause=True)
    b = c.work / "b.exe"
    b_hash = single_exe.build(c.files + [("other.txt", b"other")], "1.0.1", b, c.work / "build-b")
    first = c.start(exe=a, wait=False, report="a.txt", pause=8000)
    deadline = time.time() + 120
    while not (c.runtime / c.key).exists() and time.time() < deadline:
        time.sleep(0.1)
    if not (c.runtime / c.key).exists():
        fail("start A did not rename its runtime")
    expect(c.start(exe=b, report="b.txt"), STATUS)
    out = first.communicate(timeout=300)[0].decode("utf-8", "replace")
    if first.returncode != STATUS:
        fail(f"start A ended with {first.returncode}, its runtime was removed during its start:\n{out}\n{c.logs()}")
    if c.logs() or not (c.work / "a.txt").exists() or not (c.work / "b.txt").exists():
        fail(f"the two versions: {c.logs()}")
    if f"1.0.1-{b_hash[:12]}" not in c.folders():
        fail(f"the runtime of B is missing: {c.folders()}")


def case_error(c):
    """A refused write: a message with the reason and the file, status 1, and no temporary folder left."""
    c.runtime.parent.mkdir(parents=True)
    c.runtime.write_text("a file where the runtime folder must be")
    expect(c.start(), 1)
    logs = c.logs()
    if len(logs) != 1 or "Sloprano 64 cannot write the file" not in logs[0] or "sloprano64.exe" not in logs[0]:
        fail(f"the log of a refused write: {logs}")
    if (c.work / "report.txt").exists():
        fail("sloprano64.exe started after a refused write")


def case_icon(c):
    """The start program has the program icon: its icon group 1 is the project's .ico (port/package/icon/README.md), and
    llvm-readobj lists that group and its images (port/package/iconcheck.py)."""
    run = subprocess.run([sys.executable, "-B", HERE.parent / "iconcheck.py", c.exe], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, text=True)
    if run.returncode:
        fail(f"the icon of the start program:\n{run.stdout}")
    print(run.stdout.rstrip())


CASES = {name[5:]: function for name, function in globals().items() if name.startswith("case_")}

if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] not in CASES:
        sys.exit(f"usage: test_starter.py {{{','.join(CASES)}}} WORK")
    CASES[sys.argv[1]](Case(Path(sys.argv[2]).resolve() / sys.argv[1]))
    print(f"test_starter: {sys.argv[1]}: passed")
