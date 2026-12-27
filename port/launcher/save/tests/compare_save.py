#!/usr/bin/env python3
"""The native save code against port/tools/player_save.py and oschannel.py, on the same inputs.

    compare_save.py --tool SAVE_TOOL --tools PORT_TOOLS [--wine] [--work DIR] [CASE ...]

Each case makes the same files in two twin folders, runs one game's use of the save through python_save.py in the
first and through save_tool in the second, and compares the output lines, the exit status and every file that is left:
its name, its bytes, its access rights and the target of a link. The saves are made at test time; no save is in the
repository. Each run has its own HOME and XDG folders under the work folder, so nothing reads the player's own folders.

With --wine the tool is a Windows program that runs under Wine. Then the cases with links, access rights, signals and
the lock of the other launcher do not run (Wine has no such things in a form that Python on Linux can share), and the
texts of system errors are not compared (Windows has its own); the files and all other texts still are.
"""
import argparse
import errno
import hashlib
import os
from pathlib import Path
import re
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import threading
import time

HERE = Path(__file__).resolve().parent
PYTHON_DRIVER = HERE / "python_save.py"
STAMP = "20261220-120000"
BLANK = b"\xff" * 2048


def image(blocks, start=BLANK):
    out = bytearray(start)
    for block, value in blocks:
        out[block * 8:block * 8 + 8] = bytes([value]) * 8
    return bytes(out)


def story(slot, value):
    """The blocks of one story save, as save_writeSlot writes them: the last one is invalid first."""
    first = 4 + 16 * slot
    return [(first + 15, 0xFE)] + [(first + n, value) for n in range(16)]


def words(blocks):
    return " ".join(f"{b}:{v}" for b, v in blocks)


OLD = image(story(0, 3))
OLDER = image(story(1, 4))
NEW = story(2, 5)


class Case:
    """A case: a name, the files to make (relative path: bytes, or ("link", target), or ("dir",)), the save to use
    (relative), the options, and what it needs."""
    def __init__(self, name, files, save="data/sloprano64/sloprano64-us.eep", repair=True, blocks=(), raw="",
                 options=(), posix_only=False, error_text=False, modes=None, recording=None, hold=0, again=False):
        self.name, self.files, self.save, self.repair = name, files, save, repair
        self.blocks, self.raw, self.options = blocks, raw, list(options)
        self.posix_only, self.error_text, self.modes, self.recording = posix_only, error_text, modes or {}, recording
        self.hold = hold  # seconds that the game runs after its blocks
        self.again = again  # start the same game a second time on the files that the first one left


DEFAULT = "data/sloprano64/sloprano64-us.eep"
BAK = DEFAULT + ".bak"
DEFAULT_TMP = DEFAULT + ".tmp"


def cases():
    out = [
        Case("first-start", {}, blocks=NEW),
        Case("first-start-no-change", {}),
        Case("continue-keeps-older-copy", {DEFAULT: OLD}, blocks=NEW),
        Case("continue-replaces-older-copy", {DEFAULT: OLD, BAK: OLDER}, blocks=NEW),
        Case("no-change-writes-nothing", {DEFAULT: OLD, BAK: OLDER}),
        Case("torn-message-at-end", {DEFAULT: OLD}, blocks=NEW, raw="0711"),
        Case("settings-unfinished", {DEFAULT: OLD}, blocks=[(0, 9), (1, 9)]),
        Case("settings-finished", {DEFAULT: OLD}, blocks=[(0, 9), (1, 9), (2, 9), (3, 9)]),
        Case("mp-settings-unfinished", {DEFAULT: OLD}, blocks=[(0x44, 7), (0x45, 7), (0x50, 7)]),
        Case("mp-settings-last-block", {DEFAULT: OLD}, blocks=[(0x44, 7), (0x51, 7)]),
        Case("settings-then-story", {DEFAULT: OLD}, blocks=[(0, 9)] + NEW),
        Case("missing-with-older-copy", {BAK: OLDER}, blocks=NEW),
        Case("missing-with-damaged-beside", {DEFAULT + ".damaged-20261219-000000": b"x"}),
        Case("damaged-older-copy-moves-aside", {DEFAULT: OLD, BAK: b"\0" * 2048}, blocks=NEW),
        Case("two-damaged-in-one-second", {DEFAULT: b"x", DEFAULT + ".damaged-" + STAMP: b"y"}),
        Case("chosen-file-first-start", {}, save="mine/game.eep", repair=False, blocks=NEW),
        Case("chosen-file-continues", {"mine/game.eep": OLD, "mine/game.eep.bak": b"mine"}, save="mine/game.eep",
             repair=False, blocks=NEW),
        Case("chosen-file-damaged-is-refused", {"mine/game.eep": b"short"}, save="mine/game.eep", repair=False),
        Case("chosen-file-zeros-is-refused", {"mine/game.eep": bytes(2048)}, save="mine/game.eep", repair=False),
        Case("chosen-relative-path", {"mine/game.eep": OLD}, save="mine/./x/../game.eep", repair=False, blocks=NEW),
        Case("own-older-copy-is-refused", {BAK: OLD}, save=BAK, repair=False),
        Case("own-temporary-file-is-refused", {}, save=DEFAULT + ".tmp", repair=False),
        Case("marked-name-is-refused", {}, save="mine/x.SLOPRANO64.BAK", repair=False),
        Case("folder-in-place-of-save", {DEFAULT: ("dir",)}, error_text=True),
        Case("full-disk-after-start", {DEFAULT: OLD}, blocks=NEW, options=["--full-disk"]),
        Case("full-disk-recording-has-the-save", {DEFAULT: OLD, "rec/final.eep": image(NEW, OLD)}, blocks=NEW,
             options=["--full-disk"], recording="rec/final.eep"),
        Case("full-disk-recording-without-the-save", {DEFAULT: OLD, "rec/final.eep": OLD}, blocks=NEW,
             options=["--full-disk"], recording="rec/final.eep"),
        Case("full-disk-first-start", {}, blocks=NEW, options=["--full-disk"]),
        Case("no-connect", {DEFAULT: OLD}, options=["--no-connect"]),
        # Two failed syncs (the older copy, then the save), then the retry writes both and says so.
        Case("retry-after-full-disk", {DEFAULT: OLD}, blocks=NEW, options=["--retry", "0.2", "--fail-syncs", "2"],
             hold=2),
        # Access rights (Linux and the Mac).
        Case("keeps-access-rights", {DEFAULT: OLD}, blocks=NEW, modes={DEFAULT: 0o640}, posix_only=True),
        Case("read-only-older-copy-comes-back-writable", {DEFAULT: OLD, BAK: OLDER}, blocks=NEW,
             modes={BAK: 0o444}, posix_only=True),
        Case("read-only-save-is-refused", {DEFAULT: OLD}, modes={DEFAULT: 0o444}, posix_only=True),
        # A new file that an earlier game left read-only: the start fails, removes it, and the next start works.
        Case("read-only-left-new-file", {DEFAULT: OLD, DEFAULT + ".tmp": b"left"}, blocks=NEW,
             modes={DEFAULT + ".tmp": 0o444}, posix_only=True, again=True),
        Case("read-only-left-new-file-chosen", {"mine/game.eep": OLD, "mine/game.eep.sloprano64.tmp": b"left"},
             save="mine/game.eep", repair=False, blocks=NEW, modes={"mine/game.eep.sloprano64.tmp": 0o444},
             posix_only=True, again=True),
        Case("read-only-folder-is-refused", {"mine/game.eep": OLD}, save="mine/game.eep", repair=False,
             modes={"mine": 0o500}, posix_only=True, error_text=True),
        # Links (Linux and the Mac).
        Case("link-to-save", {"real/game.eep": OLD, DEFAULT: ("link", "../../real/game.eep")}, blocks=NEW,
             posix_only=True),
        Case("link-to-missing-file-names-copy", {"real/game.eep.sloprano64.bak": OLDER,
                                                 DEFAULT: ("link", "../../real/game.eep")}, posix_only=True),
        Case("link-to-missing-file-old-copy", {"real/x": b"", DEFAULT: ("link", "../../real/game.eep"),
                                               BAK: OLDER}, posix_only=True),
        Case("link-to-missing-file-no-copy", {"real/x": b"", DEFAULT: ("link", "../../real/game.eep")},
             posix_only=True),
        Case("link-to-missing-folder", {DEFAULT: ("link", "../../gone/game.eep")}, posix_only=True),
        Case("folder-link-to-nothing", {"data/sloprano64": ("link", "../drive/sloprano64")}, posix_only=True),
        Case("linked-file-of-another-size", {"real/game.eep": b"abc", DEFAULT: ("link", "../../real/game.eep")},
             posix_only=True),
        Case("link-to-own-copy-is-refused", {BAK: OLD, "mine/link.eep": ("link", "../" + BAK)}, save="mine/link.eep",
             repair=False, posix_only=True),
    ]
    for main_name, main in (("absent", None), ("good", OLD), ("empty", b""), ("short", OLD[:2047]),
                            ("long", OLD + b"\0"), ("double", OLD + OLD), ("zeros", bytes(2048))):
        for bak_name, bak in (("absent", None), ("good", OLDER), ("damaged", b"\0" * 10)):
            for leftover in (False, True):
                files = {}
                if main is not None:
                    files[DEFAULT] = main
                if bak is not None:
                    files[BAK] = bak
                if leftover:
                    files[DEFAULT + ".damaged-20261201-010101"] = b"old"
                out.append(Case(f"matrix-{main_name}-{bak_name}{'-leftover' if leftover else ''}", files,
                                blocks=NEW))
    return out


def make(root, case):
    for name, content in case.files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(content, tuple) and content[0] == "link":
            path.symlink_to(content[1])
        elif isinstance(content, tuple) and content[0] == "dir":
            path.mkdir()
        else:
            path.write_bytes(content)
    for name, mode in sorted(case.modes.items(), key=lambda item: -len(item[0])):
        (root / name).chmod(mode)


def unlock(root):
    """Give the test back the rights to remove its folders."""
    for folder, dirs, files in os.walk(root):
        for name in dirs:
            path = Path(folder) / name
            if not path.is_symlink():
                path.chmod(0o700)


def tree(root):
    """Each file under root: (name, kind, content digest or link target, access rights)."""
    out = []
    for folder, dirs, files in os.walk(root):
        for name in sorted(dirs + files):
            path = Path(folder) / name
            relative = str(path.relative_to(root))
            if relative.startswith("home"):
                continue
            info = path.lstat()
            if stat.S_ISLNK(info.st_mode):
                out.append((relative, "link", os.readlink(path), None))
            elif stat.S_ISDIR(info.st_mode):
                out.append((relative, "dir", "", stat.S_IMODE(info.st_mode)))
            else:
                out.append((relative, "file", hashlib.sha256(path.read_bytes()).hexdigest()[:16],
                            stat.S_IMODE(info.st_mode)))
    return sorted(out)


def windows_path(path):
    return "Z:" + str(path).replace("/", "\\")


class Runner:
    def __init__(self, tool, tools, wine):
        self.tool, self.tools, self.wine = tool, tools, wine

    def env(self, root, native=True):
        env = {key: value for key, value in os.environ.items() if not key.startswith(("XDG_", "CONKER_"))}
        env.update(HOME=str(root / "home"), XDG_DATA_HOME=str(root / "data"), XDG_CONFIG_HOME=str(root / "config"),
                   XDG_STATE_HOME=str(root / "state"), PYTHONDONTWRITEBYTECODE="1", LC_ALL="C.UTF-8")
        if self.wine and native:
            # Wine writes menus and file types into the XDG folders; keep them out of the compared tree. Wine also
            # sets APPDATA itself, so the tool gets the default place of the save with --appdata.
            home = root / "home"
            env.update(XDG_DATA_HOME=str(home / "data"), XDG_CONFIG_HOME=str(home / "config"),
                       XDG_STATE_HOME=str(home / "state"),
                       WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml=;winemenubuilder.exe=d", WINEDEBUG="-all")
        return env

    def command(self, native, root, args):
        if not native:
            return [sys.executable, "-B", str(PYTHON_DRIVER), str(self.tools), *args]
        if self.wine:
            return ["wine", str(self.tool), *args]
        return [str(self.tool), *args]

    def arguments(self, native, root, case):
        save = case.save
        if native and self.wine:
            save = save.replace("/", "\\")
        args = ["save", save, "--stamp", STAMP, "--quiet", "0.05"] + (["--hold"] if case.hold else [])
        if native and self.wine:
            args += ["--appdata", windows_path(root / "data")]
        if case.repair:
            args.append("--repair")
        if case.blocks:
            args += ["--blocks", words(case.blocks)]
        if case.raw:
            args += ["--raw", case.raw]
        if case.recording:
            args += ["--recording", case.recording.replace("/", "\\") if native and self.wine else case.recording]
        return args + case.options

    def run(self, native, root, case):
        (root / "home").mkdir(parents=True, exist_ok=True)
        command = self.command(native, root, self.arguments(native, root, case))
        if not case.hold:
            result = subprocess.run(command, cwd=root, env=self.env(root, native), stdin=subprocess.DEVNULL,
                                    capture_output=True, timeout=300)
            return result.returncode, self.normal(result.stdout.decode("utf-8", "surrogateescape"), root, native)
        # The game runs on for case.hold seconds after its blocks, then ends.
        process = subprocess.Popen(command, cwd=root, env=self.env(root, native), stdin=subprocess.PIPE,
                                   stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        lines = Lines(process)
        try:
            lines.wait_for(lambda line: line == "ready", 120)
            time.sleep(case.hold)
            process.stdin.write(b"\n")
            process.stdin.close()
            process.wait(timeout=120)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
        lines.thread.join(10)
        return process.returncode, self.normal("\n".join(line for line in lines.lines if line != "ready"), root,
                                               native)

    def normal(self, text, root, native):
        lines = []
        for line in text.splitlines():
            if self.wine and native:
                if ":fixme:" in line or line.startswith("wine:"):
                    continue
                for form in (repr(windows_path(root))[1:-1], windows_path(root)):
                    line = line.replace(form, "<ROOT>")
                # Windows writes a folder with \ and Python's repr doubles it.
                line = line.replace("\\\\", "/").replace("\\", "/")
            line = line.replace(str(root), "<ROOT>")
            lines.append(line)
        return lines


def error_line(line):
    return "[Errno" in line or "[WinError" in line


def compare(runner, work, case):
    roots = [work / case.name / "python", work / case.name / "native"]
    results = []
    trees = []
    for native, root in zip((False, True), roots):
        root.mkdir(parents=True)
        make(root, case)
        status, lines = runner.run(native, root, case)
        if case.again:
            again_status, again_lines = runner.run(native, root, case)
            status, lines = (status, again_status), lines + ["again:"] + again_lines
        results.append((status, lines))
        # The access rights as the run left them, before unlock() changes those of the folders, then the files of
        # folders that the test could not read before.
        trees.append(tree(root))
        unlock(root)
        trees.append(tree(root))
    problems = []
    (py_status, py_lines), (native_status, native_lines) = results
    if py_status != native_status:
        problems.append(f"status: Python {py_status}, native {native_status}")
    if runner.wine and case.error_text:
        py_lines = ["<system error>" if error_line(line) else line for line in py_lines]
        native_lines = ["<system error>" if error_line(line) else line for line in native_lines]
    if py_lines != native_lines:
        problems.append("output differs:\n  Python: " + "\n          ".join(py_lines) + "\n  native: " +
                        "\n          ".join(native_lines))
    for when, py_tree, native_tree in (("", trees[0], trees[2]), (" (after unlock)", trees[1], trees[3])):
        if runner.wine:  # Wine does not keep Linux access rights
            py_tree = [entry[:3] for entry in py_tree]
            native_tree = [entry[:3] for entry in native_tree]
        if py_tree != native_tree:
            problems.append(f"files differ{when}:\n  Python: {py_tree}\n  native: {native_tree}")
    return problems, py_lines


class Lines:
    """The output lines of a process, read by a thread so that a wait for one line can time out."""
    def __init__(self, process):
        self.lines, self.changed = [], threading.Condition()
        self.thread = threading.Thread(target=self.read, args=(process.stdout,), daemon=True)
        self.thread.start()

    def read(self, stream):
        for raw in stream:
            with self.changed:
                self.lines.append(raw.decode("utf-8", "surrogateescape").rstrip("\r\n"))
                self.changed.notify_all()

    def wait_for(self, test, seconds):
        """True when a line passes the test within the time."""
        with self.changed:
            return self.changed.wait_for(lambda: any(test(line) for line in self.lines), seconds)


def held(runner, root, native, extra=(), quiet="0.05"):
    """Start one game that holds the default save, and wait until it is ready."""
    (root / "home").mkdir(parents=True, exist_ok=True)
    args = ["save", DEFAULT, "--repair", "--quiet", quiet, "--hold", "--blocks", words(NEW), *extra]
    process = subprocess.Popen(runner.command(native, root, args), cwd=root, env=runner.env(root, native),
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    output = Lines(process)
    if output.wait_for(lambda line: line == "ready", 120):
        return process, output
    process.kill()
    process.wait()
    raise AssertionError(f"the held game did not get ready: {output.lines}")


def end(process, answer=None, close=True):
    """Give a held game its line (if any) and wait for its end; stop it after a minute. A game that a signal ends
    keeps its input open, so that it cannot also end by itself."""
    try:
        if answer:
            process.stdin.write(answer)
            process.stdin.flush()
        if close:
            process.stdin.close()
    except OSError:
        pass  # it ended already
    try:
        process.wait(timeout=60)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()


def lock_case(runner, work, holder_native, other_native):
    """One launcher holds the save. The other one must refuse it, with Python's text."""
    name = f"lock-{'native' if holder_native else 'python'}-{'native' if other_native else 'python'}"
    root = work / name
    root.mkdir(parents=True)
    make(root, Case(name, {DEFAULT: OLD}))
    process, _ = held(runner, root, holder_native)
    try:
        status, lines = runner.run(other_native, root, Case(name, {}))
    finally:
        end(process, b"\n")
    want = (f"error: Cannot use the save {DEFAULT}: another game uses it. Close the other game, choose another file "
            "with --save FILE, or use --no-save --no-record to start with a blank save and keep nothing.")
    if status != 1 or lines != [want]:
        return [f"{name}: status {status}, output {lines}"]
    return []


def signal_case(runner, work, native):
    """SIGTERM while the game runs: the save is written first, then the launcher ends by the same signal."""
    name = f"sigterm-{'native' if native else 'python'}"
    root = work / name
    root.mkdir(parents=True)
    make(root, Case(name, {DEFAULT: OLD}))
    # A long quiet time: the thread has not written the blocks yet when the signal comes. Without the handler the
    # launcher would end before the write.
    process, _ = held(runner, root, native, quiet="3")
    time.sleep(.3)  # let the thread read the blocks
    if (root / DEFAULT).read_bytes() != OLD:
        problems = [f"{name}: the save was written before the signal; the case tests nothing"]
    else:
        problems = []
    process.send_signal(signal.SIGTERM)
    end(process, close=False)
    if process.returncode != -signal.SIGTERM:
        problems.append(f"{name}: status {process.returncode}, not -SIGTERM")
    if (root / DEFAULT).read_bytes() != image(NEW, OLD):
        problems.append(f"{name}: the save was not written before the end")
    if not (root / BAK).exists() or (root / BAK).read_bytes() != OLD:
        problems.append(f"{name}: the older copy is not the save that the session found")
    return problems


def press_until_given_up(process, output):
    """Ctrl+C after the offer. Python sets its "offered" flag just after the text, so a Ctrl+C at once can be lost
    there. A second one ends a launcher that already took the first, so it comes only after a time that no busy
    machine needs for the text of the loss."""
    for _ in range(3):
        time.sleep(.3)
        process.send_signal(signal.SIGINT)
        if output.wait_for(lambda line: line.startswith("close error: "), 30):
            return


def give_up_case(runner, work, native):
    """A disk that does not answer: after the last wait the launcher offers Ctrl+C, and Ctrl+C ends it without the
    save, with the text of a lost save."""
    name = f"give-up-{'native' if native else 'python'}"
    root = work / name
    root.mkdir(parents=True)
    make(root, Case(name, {DEFAULT: OLD}))
    process, output = held(runner, root, native, ["--hang-disk", "--last-wait", "0.5"])
    process.stdin.write(b"\n")
    process.stdin.flush()
    offer = "report: The disk does not answer. The last save is not written to "
    try:
        if output.wait_for(lambda line: line.startswith(offer), 60):
            press_until_given_up(process, output)
        process.wait(timeout=60)
    except subprocess.TimeoutExpired:
        pass
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
            output.lines.append("<did not end>")
    output.thread.join(10)
    lines = [line.replace(str(root), "<ROOT>") for line in output.lines]
    return process.returncode, lines


def give_up_cases(runner, work):
    (py_status, py_lines), (native_status, native_lines) = (give_up_case(runner, work, False),
                                                            give_up_case(runner, work, True))
    lost = ("close error: The last save is lost. Cannot write <ROOT>/data/sloprano64/sloprano64-us.eep: the disk does "
            "not answer, and Ctrl+C ended the wait")
    if (py_status, py_lines) != (native_status, native_lines) or lost not in native_lines:
        return [f"give-up: Python {py_status} {py_lines}, native {native_status} {native_lines}"]
    return []


LEFT_WRITERS = {
    # The disk stops on the older copy. The game also ends in the middle of a block, whose report must not come after
    # close() returned.
    "older": ({DEFAULT: OLD}, ["--raw", "0711"]),
    # No save yet, so the disk stops on the save itself.
    "main": ({}, []),
    # The same, and the disk then answers with an error, which must not change the loss that close() told.
    "main-full": ({}, ["--full-disk"]),
}


def left_writer_case(runner, work, variant):
    """A left thread that still writes: the disk stops, Ctrl+C ends the wait, and the launcher runs on. While it waits,
    a second game must not get the save. When the disk answers again, the left thread must rename nothing, write
    nothing more, report nothing and keep the loss as told, and then release the lock. A third game then saves, and the
    first launcher must not replace that save. Native only: player_save.py releases the lock at once, and its thread
    later replaces the next game's save."""
    name = f"left-writer-{variant}"
    files, extra = LEFT_WRITERS[variant]
    found = files.get(DEFAULT)
    root = work / name
    root.mkdir(parents=True)
    make(root, Case(name, files))
    marker = root / "disk-answers"
    problems = []
    process, output = held(runner, root, True,
                           ["--hang-until", str(marker), "--last-wait", "0.5", "--linger", *extra])
    try:
        # The game runs on until the thread waits for the disk in a write before the game's end. After the disk
        # answers, the thread then still reaches the end of the game and its last write.
        deadline = time.monotonic() + 30
        while not (root / DEFAULT_TMP).exists() and time.monotonic() < deadline:
            time.sleep(.05)
        process.stdin.write(b"\n")
        process.stdin.flush()
        offer = "report: The disk does not answer. The last save is not written to "
        if output.wait_for(lambda line: line.startswith(offer), 60):
            press_until_given_up(process, output)
        if not output.wait_for(lambda line: line == "lingering", 30):
            problems.append(f"{name}: the first game did not give up: {output.lines}")
            return problems
        if not (root / DEFAULT_TMP).exists() or any(line.startswith("report: The game ended") for line in output.lines):
            problems.append(f"{name}: the thread did not wait for the disk before the game's end; the case tests "
                            f"nothing: {output.lines}")
        second = Case(name, {}, blocks=story(3, 6))
        status, lines = runner.run(True, root, second)
        want = (f"error: Cannot use the save {DEFAULT}: another game uses it. Close the other game, choose another "
                "file with --save FILE, or use --no-save --no-record to start with a blank save and keep nothing.")
        if status != 1 or lines != [want]:
            problems.append(f"{name}: a second game used the save while the left thread waits: {status} {lines}")
        marker.touch()
        # The left thread ends after the disk answers. Then a probe that only opens the save gets it.
        probe = Case(name, {}, options=["--no-connect"])
        deadline = time.monotonic() + 30
        while True:
            status, lines = runner.run(True, root, probe)
            if status == 0 or time.monotonic() > deadline:
                break
            time.sleep(.2)
        if status != 0:
            problems.append(f"{name}: the lock stays after the left thread ended: {status} {lines}")
        files = {entry[0]: entry for entry in tree(root)}
        if (root / DEFAULT).exists() and (root / DEFAULT).read_bytes() != found or \
                found is None and (root / DEFAULT).exists():
            problems.append(f"{name}: the left thread replaced the save after Ctrl+C")
        if BAK in files or DEFAULT_TMP in files:
            problems.append(f"{name}: the left thread left files: {sorted(files)}")
        third = Case(name, {}, blocks=story(3, 6))
        status, lines = runner.run(True, root, third)
        if status != 0 or (root / DEFAULT).read_bytes() != image(story(3, 6), found or BLANK):
            problems.append(f"{name}: the third game could not save: {status} {lines}")
    finally:
        end(process, b"\n")
        if process.returncode != 0:
            problems.append(f"{name}: the first game ended with {process.returncode}: {output.lines}")
        output.thread.join(10)
    lines = output.lines
    closing = next((n for n, line in enumerate(lines) if line.startswith("close error: ")), len(lines))
    late = [line for line in lines[closing:] if line.startswith("report: ")]
    if late:
        problems.append(f"{name}: reports after close() returned: {late}")
    if "late syncs: 0" not in lines:
        problems.append(f"{name}: the left thread wrote again after Ctrl+C: {lines}")
    loss = [line for line in lines if line.startswith("late loss: ")]
    if len(loss) != 1 or not loss[0].endswith(": the disk does not answer, and Ctrl+C ended the wait"):
        problems.append(f"{name}: the loss changed after close(): {loss}")
    if (root / DEFAULT).read_bytes() != image(story(3, 6), found or BLANK):
        problems.append(f"{name}: the save of the third game did not stay")
    return problems


def late_rename_case(runner, work):
    """The disk stops in the rename of the save, after its check for a give-up, and Ctrl+C ends the wait.
    That rename still ends when the disk answers. The loss that close() told must stay: lost() after the left thread
    ended keeps its text, and the thread reports nothing after close() returned. Native only (left_writer_case)."""
    name = "late-rename"
    root = work / name
    root.mkdir(parents=True)
    make(root, Case(name, {}))
    marker = root / "disk-answers"
    problems = []
    process, output = held(runner, root, True, ["--hang-rename-until", str(marker), "--last-wait", "0.5", "--linger"])
    try:
        # The thread waits in the rename of a write before the game's end: the new file is whole, the save not there.
        deadline = time.monotonic() + 30
        while not (root / DEFAULT_TMP).exists() and time.monotonic() < deadline:
            time.sleep(.05)
        process.stdin.write(b"\n")
        process.stdin.flush()
        offer = "report: The disk does not answer. The last save is not written to "
        if output.wait_for(lambda line: line.startswith(offer), 60):
            press_until_given_up(process, output)
        if not output.wait_for(lambda line: line == "lingering", 30):
            problems.append(f"{name}: the game did not give up: {output.lines}")
            return problems
        if (root / DEFAULT).exists() or not (root / DEFAULT_TMP).exists():
            problems.append(f"{name}: the thread did not wait in the rename; the case tests nothing: {output.lines}")
        marker.touch()
        # The rename ends, then the thread ends and releases the lock: a probe that only opens the save gets it.
        probe = Case(name, {}, options=["--no-connect"])
        deadline = time.monotonic() + 30
        while True:
            status, lines = runner.run(True, root, probe)
            if status == 0 or time.monotonic() > deadline:
                break
            time.sleep(.2)
        if status != 0:
            problems.append(f"{name}: the lock stays after the left thread ended: {status} {lines}")
        if not (root / DEFAULT).exists() or (root / DEFAULT_TMP).exists():
            problems.append(f"{name}: the rename that passed its check did not end")
    finally:
        end(process, b"\n")
        if process.returncode != 0:
            problems.append(f"{name}: the game ended with {process.returncode}: {output.lines}")
        output.thread.join(10)
    lines = output.lines
    closing = next((n for n, line in enumerate(lines) if line.startswith("close error: ")), len(lines))
    late = [line for line in lines[closing:] if line.startswith("report: ")]
    if late:
        problems.append(f"{name}: reports after close() returned: {late}")
    loss = [line for line in lines if line.startswith("late loss: ")]
    if len(loss) != 1 or not loss[0].endswith(": the disk does not answer, and Ctrl+C ended the wait"):
        problems.append(f"{name}: the loss changed after close(): {loss}")
    return problems


def broken_stderr_case(runner, work):
    """The launcher's own report to a standard error whose reader is gone (a closed terminal): the save is still
    written and the launcher ends normally."""
    results = []
    for native in (False, True):
        root = work / "broken-stderr" / ("native" if native else "python")
        root.mkdir(parents=True)
        make(root, Case("broken-stderr", {BAK: OLDER}))
        (root / "home").mkdir()
        args = ["save", DEFAULT, "--repair", "--quiet", "0.05", "--stamp", STAMP, "--stderr-report", "--blocks",
                words(NEW)]
        if native and runner.wine:
            args = [arg.replace("/", "\\") if arg == DEFAULT else arg for arg in args]
            args += ["--appdata", windows_path(root / "data")]
        reader, writer = os.pipe()
        os.close(reader)
        try:
            result = subprocess.run(runner.command(native, root, args), cwd=root, env=runner.env(root, native),
                                    stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=writer, timeout=300)
        finally:
            os.close(writer)
        lines = runner.normal(result.stdout.decode("utf-8", "surrogateescape"), root, native)
        results.append((result.returncode, lines, [entry[:3] for entry in tree(root)]))
    # Python's interpreter ends with status 120 when it cannot flush standard error at its exit, after the save is
    # closed. That is not the save code's doing; the launcher (native) ends with 0.
    if results[0][0] in (0, 120):
        results[0] = (0,) + results[0][1:]
    if results[0] != results[1] or results[1][0] != 0:
        return [f"broken-stderr: Python {results[0]}, native {results[1]}"]
    return []


def windows_errors_case(runner, work):
    """The errno and the text of Windows errors, as CPython's winerror_to_errno and PyErr_SetExcFromWindowsErr give
    them: every error that Python takes for a missing folder is one here, and an error with no text gives its number
    in hex."""
    missing = (2, 3, 15, 18, 53, 67, 161, 206)
    wanted = {**{number: 2 for number in missing}, 5: 13, 32: 13, 183: 17, 112: 28, 123: 22, 305419896: 22}
    result = subprocess.run(["wine", str(runner.tool), "winerrors", *map(str, wanted)], capture_output=True, text=True,
                            env=runner.env(work), timeout=120)
    lines = [line.split(" ", 2) for line in result.stdout.splitlines()]
    problems = [f"Windows error {number}: errno {errno}, not {wanted[int(number)]}"
                for number, errno, _ in lines if int(errno) != wanted[int(number)]]
    if [int(line[0]) for line in lines] != list(wanted):
        problems.append(f"the tool printed {result.stdout!r} {result.stderr!r}")
    elif lines[-1][2] != "Windows Error 0x12345678":
        problems.append(f"an error with no text gives {lines[-1][2]!r}")
    return problems


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--tool", type=Path, required=True)
    p.add_argument("--tools", type=Path, required=True)
    p.add_argument("--wine", action="store_true")
    p.add_argument("--work", type=Path)
    p.add_argument("names", nargs="*")
    args = p.parse_args()
    if os.geteuid() == 0:
        print("compare_save: runs as root, which ignores access rights; the cases of rights would not test them")
    runner = Runner(args.tool.resolve(), args.tools.resolve(), args.wine)
    work = Path(tempfile.mkdtemp(prefix="np2-save-", dir=args.work)) if args.work else \
        Path(tempfile.mkdtemp(prefix="np2-save-"))
    failures = []
    ran = 0
    try:
        for case in cases():
            if args.names and case.name not in args.names:
                continue
            if args.wine and case.posix_only:
                continue
            problems, lines = compare(runner, work, case)
            ran += 1
            status = "FAIL" if problems else "ok"
            print(f"{status:4} {case.name}")
            if problems:
                failures.append(case.name)
                for problem in problems:
                    print("     " + problem.replace("\n", "\n     "))
        if not args.names:
            # Under Wine only the native programs share a lock, and Linux signals do not reach them.
            special = [("lock-native-native", lambda: lock_case(runner, work, True, True)),
                       ("broken-stderr", lambda: broken_stderr_case(runner, work))]
            if args.wine:
                special.append(("windows-errors", lambda: windows_errors_case(runner, work)))
            else:
                special += [("lock-native-python", lambda: lock_case(runner, work, True, False)),
                            ("lock-python-native", lambda: lock_case(runner, work, False, True)),
                            ("sigterm-python", lambda: signal_case(runner, work, False)),
                            ("sigterm-native", lambda: signal_case(runner, work, True)),
                            ("give-up", lambda: give_up_cases(runner, work)),
                            ("late-rename", lambda: late_rename_case(runner, work)),
                            *((f"left-writer-{variant}",
                               lambda variant=variant: left_writer_case(runner, work, variant))
                              for variant in LEFT_WRITERS)]
            for name, run in special:
                problems = run()
                print(f"{'FAIL' if problems else 'ok':4} {name}")
                ran += 1
                for problem in problems:
                    print("FAIL " + problem)
                    failures.append(problem)
    finally:
        unlock(work)
        shutil.rmtree(work, ignore_errors=True)
    print(f"compare_save: {ran} cases, {len(failures)} failed")
    return 1 if failures or not ran else 0


if __name__ == "__main__":
    sys.exit(main())
