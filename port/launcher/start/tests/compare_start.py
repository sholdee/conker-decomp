#!/usr/bin/env python3
"""The start role against port/package/start.py on the same folders and ROM cases.

    compare_start.py --probe START_PROBE --presenter START_PRESENTER --work DIR [--wine --python PYTHON_EXE]
                     [--rom ROM] [--only NAME]

Each case builds a world (a program folder with the real start.py and oschannel.py, a package root, ROM files and
session folders) and two private sides with their own settings, logs and data folders. start.py runs in the world
through python_start.py, start_probe runs the native code in the same world, and both start the same stub launcher
(stub_play.py). The test compares the exit status, stdout, stderr, the log (name and bytes), settings.ini after the
run, the text of each message window, the number of dialog calls and the arguments that reach the launcher. The
private folders' paths and the process id in the log's name are the only texts that are replaced before the
compare. A case also names the status that it must end with, so that a case cannot pass by failing the same way.

The ROMs are files of 64 MiB with a few marker bytes (no game data). The test's US SHA-1 is that of one of them.
With --rom (a hard link of the player's ROM in the build folder, never committed) the cases marked "real" also run,
with the real SHA-1. Every run has a private XDG_RUNTIME_DIR, no DISPLAY or WAYLAND_DISPLAY, SDL_VIDEODRIVER=offscreen
and a zenity that only fails first on PATH; the dialog of a case is a script, except one Linux case that calls
front_rom's real dialog with no display. With --wine the native side is a Windows program and the Python side is
the embeddable Windows Python, both under Wine.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import unicodedata

HERE = Path(__file__).resolve().parent
PORT = HERE.parents[2]
ROM_SIZE = 64 << 20
STAMP = "20261220-123456"
PID = 4242  # the process id of a case that must know the log's name before the start
# A display that no X server has: the start role then may show windows, and the tests' hooks take them. Nothing
# opens it, because each case with it scripts the dialog.
DISPLAY = {"DISPLAY": ":startmsg-no-such-display"}
LINUX, WINDOWS = "linux", "windows"


def table_facts():
    out = bytearray()
    for c in range(0x110000):
        ch = chr(c)
        out.append(int(ch.isprintable() or unicodedata.category(ch) == "Cn") | int(ch.isspace()) << 1)
        low = ch.lower()
        low = "" if low == ch else low
        out.append(len(low))
        for x in low:
            out += ord(x).to_bytes(4, "little")
    return hashlib.sha256(out).hexdigest()


if __name__ == "__main__" and len(sys.argv) == 2 and sys.argv[1] == "--facts":
    print(table_facts())
    sys.exit(0)


class Case:
    def __init__(self, name, args, want, systems=(LINUX, WINDOWS), **extra):
        self.name, self.args, self.want, self.systems = name, args, want, systems
        self.files = extra.pop("files", {})          # world path -> ("rom", kind) | ("text", str) | ("dir",)
        self.settings = extra.pop("settings", None)  # settings.ini of both sides before the run
        self.env = extra.pop("env", {})              # extra variables (None removes one)
        self.dialog = extra.pop("dialog", [])        # script lines; None: front_rom's real dialog
        self.clock = extra.pop("clock", [])
        self.output = extra.pop("output", [["out", "Starting\n".encode().hex()]])
        self.status = extra.pop("status", "0")
        self.sha = extra.pop("sha", "test")
        self.sessions = extra.pop("sessions", [])    # (folder, mtime_ns, file name)
        self.version = extra.pop("version", True)   # False: none; bytes: its text
        self.limit = extra.pop("limit", None)        # Linux: RLIMIT_FSIZE of the start, in bytes
        self.tail = extra.pop("tail", None)          # seconds that the launcher waits after it closes its output
        self.winbuild = extra.pop("winbuild", None)
        self.setup = extra.pop("setup", None)        # function(world, side folder) for one side
        # The launcher crashed in a run with a player: the native side also writes the crash
        # report, which start.py does not have. The text of its status in the report and the window.
        self.report = extra.pop("report", None)
        # The text of the one message window that only the native side shows: start.py has it on the console alone.
        # A dict gives it for each system. {W} is the world, {S} the side.
        self.window = extra.pop("window", None)
        self.pid = extra.pop("pid", None)            # the process id that both sides get
        assert "DISPLAY" not in self.env or self.dialog is not None, "a real dialog with a display"
        assert not extra, extra


class Compare:
    def __init__(self, args):
        self.args = args
        self.wine = args.wine
        self.system = WINDOWS if self.wine else LINUX
        self.work = Path(args.work).resolve()
        self.python = args.python if self.wine else sys.executable
        self.failures = 0
        self.ran = 0

    # The path as the programs of the case see it: Wine's Z: drive holds the Linux root.
    def p(self, path):
        return "Z:" + str(path).replace("/", "\\") if self.wine else str(path)

    def sep(self):
        return "\\" if self.wine else "/"

    def make_roms(self):
        roms = self.work / "roms"
        if roms.exists():
            shutil.rmtree(roms)
        roms.mkdir(parents=True)
        for kind in ("us", "other"):
            with open(roms / f"{kind}.z64", "wb") as file:
                file.seek(0x40)
                file.write(f"START test file {kind}".encode())
                file.truncate(ROM_SIZE)
        (roms / "small.z64").write_bytes(b"START small file" * 64)
        with open(roms / "us.z64", "rb") as file:
            self.test_sha = hashlib.file_digest(file, "sha1").hexdigest()
        self.real = None
        if self.args.rom:
            try:
                os.link(self.args.rom, roms / "real.z64")
                self.real = roms / "real.z64"
            except OSError as error:
                print(f"SKIP the cases with the real ROM: cannot hard-link {self.args.rom} ({error})")
        else:
            print("SKIP the cases with the real ROM: no --rom")
        self.roms = roms

    def build_world(self, case, world):
        program = world / "program"
        program.mkdir(parents=True)
        shutil.copy(PORT / "package/start.py", program / "start.py")
        shutil.copy(PORT / "tools/oschannel.py", program / "oschannel.py")
        real_sha = re.search(r'^US_SHA1 = "([0-9a-f]{40})"', (PORT / "oracle/route.py").read_text(), re.M)[1]
        (program / "route.py").write_text(f'US_SHA1 = "{real_sha}"\n')
        shutil.copy(HERE / "stub_play.py", program / "play")
        presenter = program / ("presenter.exe" if self.wine else "presenter")
        if not self.wine and not case.version:
            presenter = world / "build/front/presenter"
            presenter.parent.mkdir(parents=True)
        shutil.copy(self.args.presenter, presenter)
        if case.version:
            (program / "version.txt").write_bytes(case.version if isinstance(case.version, bytes) else b"9.9.9-test\n")
        (world / "package").mkdir()
        for name, source in case.files.items():
            path = world / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if source[0] == "rom":
                os.link(self.roms / f"{source[1]}.z64", path)
            elif source[0] == "text":
                path.write_bytes(source[1].encode() if isinstance(source[1], str) else source[1])
            elif source[0] == "dir":
                path.mkdir(exist_ok=True)
            elif source[0] == "link":
                os.symlink(source[1], path)
        for folder, mtime, file in case.sessions:
            path = world / "sessions" / folder
            path.mkdir(parents=True, exist_ok=True)
            if file:
                (path / file).write_text("{}\n")
                os.utime(path / file, ns=(mtime, mtime))
        return program

    def fill(self, text, world, side):
        sep = self.sep()
        return (text.replace("{W}", self.p(world)).replace("{S}", self.p(side)).replace("/", sep)
                if isinstance(text, str) else text)

    def settings_file(self, side):
        return side / ("roaming/sloprano64/settings.ini" if self.wine else "config/sloprano64/settings.ini")

    def log_folder(self, side):
        return side / ("local/Sloprano64/logs" if self.wine else "state/sloprano64/logs")

    def environment(self, case, world, side, program):
        for name in ("home", "config", "state", "data", "runtime", "roaming", "local", "bin"):
            (side / name).mkdir(parents=True, exist_ok=True)
        (side / "runtime").chmod(0o700)
        zenity = side / "bin/zenity"
        zenity.write_text("#!/bin/sh\necho \"zenity $*\" >> \"$(dirname \"$0\")/zenity.log\"\nexit 1\n")
        zenity.chmod(0o755)
        if case.settings is not None:
            self.settings_file(side).parent.mkdir(parents=True, exist_ok=True)
            self.settings_file(side).write_bytes(self.fill(case.settings, world, side).encode("utf-8", "surrogateescape"))
        clock = side / "clock.txt"
        clock.write_text("\n".join(repr(x) for x in case.clock))
        dialog = None
        if case.dialog is not None:
            dialog = side / "dialog.txt"
            dialog.write_bytes(b"".join(self.fill(line, world, side).encode("utf-8", "surrogateescape") + b"\n"
                                        for line in case.dialog))
        (side / "output.json").write_text(json.dumps(case.output))
        env = {name: value for name, value in os.environ.items()
               if name not in ("DISPLAY", "WAYLAND_DISPLAY") and not name.startswith(("START_TEST_", "XDG_", "CONKER_"))}
        env.update(XDG_RUNTIME_DIR=str(side / "runtime"), SDL_VIDEODRIVER="offscreen", LC_ALL="C.UTF-8",
                   PYTHONDONTWRITEBYTECODE="1", PATH=f"{side / 'bin'}:{os.environ.get('PATH', '/usr/bin:/bin')}")
        extra = {"START_TEST_PROGRAM": self.p(program), "START_TEST_CLOCK": self.p(clock), "START_TEST_STAMP": STAMP,
                 "START_TEST_MESSAGES": self.p(side / "messages.bin"), "START_TEST_ARGS": self.p(side / "args.json"),
                 "START_TEST_OUTPUT": self.p(side / "output.json"), "START_TEST_STATUS": case.status}
        if case.sha == "test":
            extra["START_TEST_SHA1"] = self.test_sha
        if dialog:
            extra["START_TEST_DIALOG"] = self.p(dialog)
        if case.tail:
            extra["START_TEST_TAIL"] = str(case.tail)
        extra["START_TEST_JUMP"] = self.p(side / "jump")
        if case.pid:
            extra["START_TEST_PID"] = str(case.pid)
        if case.winbuild:
            extra["START_TEST_WINBUILD"] = str(case.winbuild)
        chosen = {"SLOPRANO64_FOLDER": self.p(world / "package")}
        if self.wine:
            chosen.update(APPDATA=self.p(side / "roaming"), LOCALAPPDATA=self.p(side / "local"))
            env.update(WINEDEBUG="-all", WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml=")
        else:
            env.update(HOME=str(side / "home"), XDG_CONFIG_HOME=str(side / "config"),
                       XDG_STATE_HOME=str(side / "state"), XDG_DATA_HOME=str(side / "data"))
        for name, value in case.env.items():
            chosen[name] = None if value is None else self.fill(value, world, side)
        if self.wine:
            # Wine sets APPDATA and the others itself: each side sets them in its own process first.
            extra["START_TEST_SET"] = "\x1f".join(f"{k}={'' if v is None else v}" for k, v in chosen.items())
        else:
            for name, value in chosen.items():
                if value is None:
                    env.pop(name, None)
                else:
                    env[name] = value
        env.update(extra)
        return env

    def run_side(self, kind, case, world, side, program):
        env = self.environment(case, world, side, program)
        words = [self.fill(a, world, side) if isinstance(a, str) else a for a in case.args]
        if kind == "python":
            command = [self.python, "-X", "utf8", "-B", self.p(HERE / "python_start.py"), *words]
        else:
            env["START_TEST_PLAY"] = "\x1f".join([self.p(self.python), "-X", "utf8", self.p(program / "play")])
            command = [self.args.probe, *words]
        if self.wine:
            command = ["wine", *command]
        limit = None
        if case.limit:
            def limit():
                import resource
                resource.setrlimit(resource.RLIMIT_FSIZE, (case.limit, resource.getrlimit(resource.RLIMIT_FSIZE)[1]))
        result = subprocess.run(command, cwd=world, env=env, capture_output=True, timeout=600, preexec_fn=limit)
        return self.collect(result, side)

    def word(self, data):
        """A launcher argument of stub_play.py as bytes: UTF-8 (a lone surrogate kept) on Windows."""
        raw = bytes.fromhex(data)
        return raw.decode("utf-16-le", "surrogatepass").encode("utf-8", "surrogatepass") if self.wine else raw

    def collect(self, result, side):
        def clean(data):
            if self.wine:
                data = b"\n".join(line for line in data.split(b"\n") if b":fixme:" not in line)
            for form in (self.p(side), self.p(side).replace("\\", "\\\\")):
                data = data.replace(form.encode(), b"<SIDE>")
            return data

        record = None
        if (side / "args.json").exists():
            text = (side / "args.json").read_text()
            try:
                record = json.loads(text)
            except ValueError:
                record = {"argv": [text.encode().hex()], "ppid": None}
        logs = sorted(self.log_folder(side).glob("*")) if self.log_folder(side).is_dir() else []
        names = [path.name for path in logs]
        pid = None
        if len(logs) == 1:
            match = re.fullmatch(rf"{STAMP}-(\d+)\.txt", names[0])
            pid = match[1] if match else None
            names = [re.sub(r"-\d+\.txt$", "-<PID>.txt", names[0])]
        out, err = clean(result.stdout), clean(result.stderr)
        if pid:
            out = out.replace(f"-{pid}.txt".encode(), b"-<PID>.txt")
            err = err.replace(f"-{pid}.txt".encode(), b"-<PID>.txt")
        settings = self.settings_file(side)
        counter = side / "dialog.txt.n"
        return {
            "status": result.returncode,
            "stdout": out,
            "stderr": err,
            "log names": names,
            "log": clean(logs[0].read_bytes()) if len(logs) == 1 and logs[0].is_file() else None,
            "pid of the log is the launcher's parent": None if not (record and pid) else str(record["ppid"]) == pid,
            "settings.ini": clean(settings.read_bytes()) if settings.is_file() else None,
            "messages": clean((side / "messages.bin").read_bytes()) if (side / "messages.bin").exists() else None,
            "dialog calls": counter.read_text() if counter.exists() else None,
            "launcher arguments": record and [clean(self.word(x)) for x in record["argv"]],
            "zenity": (side / "bin/zenity.log").exists(),
        }

    def run(self, case):
        if self.system not in case.systems or (case.sha == "real" and not self.real):
            return
        if self.args.only and self.args.only != case.name:
            return
        self.ran += 1
        folder = self.work / "cases" / case.name
        if folder.exists():
            shutil.rmtree(folder)
        world = folder / "world"
        world.mkdir(parents=True)
        program = self.build_world(case, world)
        results = {}
        for kind in ("python", "native"):
            side = folder / kind
            side.mkdir()
            if case.setup:
                case.setup(self, world, side)
            results[kind] = self.run_side(kind, case, world, side, program)
        want, got = results["python"], results["native"]
        extra = self.take_report(case, world, got) if case.report else []
        window = case.window.get(self.system) if isinstance(case.window, dict) else case.window
        if window:
            window = (self.fill(window.replace("{S}", "<SIDE>"), world, side) + "\x1e").encode()
            if got["messages"] != window:
                extra.append(f"the native window is {got['messages']!r}, not {window!r}")
            got["messages"] = None
        problems = [key for key in want if want[key] != got[key]] + extra
        expected = case.want[self.system] if isinstance(case.want, dict) else case.want
        if want["status"] != expected:
            problems.append(f"status {want['status']} of Python, the case wants {expected}")
        if want["zenity"] or got["zenity"]:
            problems.append("zenity ran")
        if want["pid of the log is the launcher's parent"] is False or got["pid of the log is the launcher's parent"] is False:
            problems.append("the log's name has another process id")
        if problems:
            self.failures += 1
            print(f"FAIL {case.name}")
            for key in problems:
                if key in want:
                    print(f"  {key}:\n    Python: {want[key]!r}\n    native: {got[key]!r}")
                else:
                    print(f"  {key}")
        else:
            print(f"ok   {case.name} (status {want['status']}, launcher {'ran' if want['launcher arguments'] else 'not run'})")


    def take_report(self, case, world, got):
        """The native side's crash report: check it and take it out, so that the rest compares with start.py.
        It is the report of the start role alone (the stub launcher writes no facts): the file beside the package,
        the line "Crash report: PATH" in the log (before "Exit status") and on stdout, and one message window."""
        problems = []
        report = world / "package/sloprano64-crash.txt"
        text = report.read_text(encoding="utf-8", errors="replace") if report.is_file() else ""
        stop = f"Sloprano 64 stopped unexpectedly ({case.report})."
        for line in ("Sloprano 64 crash report", f"Stop: {stop}", "Recording: none. This session has no recording."):
            if line not in text.splitlines():
                problems.append(f"the crash report has no line {line!r}: {text!r}")
        report.unlink(missing_ok=True)
        line = rb"Crash report: " + re.escape(self.p(report).encode()) + rb"\r?\n"
        for key in ("stdout", "log"):
            got[key], count = re.subn(line, b"", got[key] or b"", count=1)
            if count != 1:
                problems.append(f"no line 'Crash report: PATH' in the native {key}")
        window = (f"{stop}\n\nThis session has no recording.\n\nA crash report is saved as sloprano64-crash.txt in "
                  f"this folder:\n{self.p(world / 'package')}\x1e").encode()
        if got["messages"] != window:
            problems.append(f"the native window is {got['messages']!r}, not {window!r}")
        got["messages"] = None
        return problems


def block_settings(compare, world, side):
    """A file where the settings folder must be: front_settings can neither read nor write settings.ini."""
    folder = side / ("roaming/sloprano64" if compare.wine else "config/sloprano64")
    folder.parent.mkdir(parents=True, exist_ok=True)
    folder.write_text("not a folder\n")


def block_logs(compare, world, side):
    folder = side / ("local/Sloprano64" if compare.wine else "state/sloprano64")
    folder.parent.mkdir(parents=True, exist_ok=True)
    folder.write_text("not a folder\n")


def full_disk(compare, world, side):
    """The start log is /dev/full: it opens, and each write to it fails as on a full disk."""
    folder = compare.log_folder(side)
    folder.mkdir(parents=True)
    os.symlink("/dev/full", folder / f"{STAMP}-{PID}.txt")


def mirrored_sessions(compare, world, side):
    """The same sessions in each side's own data folder (the packaged default of oschannel.sessions)."""
    base = side / "data/sloprano64/play-sessions"
    for folder, mtime in (("20261201-100000", 2_000_000_000_000_000_000), ("20261202-100000", 1_000_000_000_000_000_000)):
        (base / folder).mkdir(parents=True)
        (base / folder / "native-movie.json").write_text("{}\n")
        os.utime(base / folder / "native-movie.json", ns=(mtime, mtime))


TRACE = [
    ["out", b"Launcher line one\r\n".hex()],
    ["err", b"field=100 a\nfield=101 b\n".hex()],
    ["out", b"Software VI field=102 640x480\nfield=10x not a field\n".hex()],
    ["err", b"field=104 late\nbytes \xff\xfe and \xe2\x82 end\n".hex()],
    ["out", b"field=105 last\npartial line without end".hex()],
]
TRACE_CLOCK = [10.0, 10.1, 10.2, 10.2167, 10.25, 10.3, 10.5, 10.52, 11.0]
LIMITS_CLOCK = [100.0]
for _late in (0.1, 1 / 60 + 0.0085, 1 / 60 + 0.0335, 1 / 60 + 0.0075, 1 / 60 + 0.0325):
    LIMITS_CLOCK.append(LIMITS_CLOCK[-1] + _late)


AGAIN = " Then start Sloprano 64 again."
OPTIONS_HELP = ("\n\nCorrect the options. The README has a list of them. If you use a shortcut, the options are in the "
                "properties of the shortcut." + AGAIN)
LOGS = {LINUX: "{S}/state/sloprano64/logs", WINDOWS: "{S}/local/Sloprano64/logs"}


def usage(text, name="sloprano64"):
    """The output of a play role that refuses its options."""
    return [["err", f"usage: {name} [options]\n{name}: error: {text}\n".encode().hex()]]


def failed_starts():
    """The starts that fail before the game. start.py has the reason on the console only. The native side also shows it
    in one message window. For each case:
      NAME            Windows: the window. Linux: no display, so no window.
      NAME-display    Linux with a display: the window.
      NAME-automatic  with a display and --fast: no window."""
    us, other = ("rom", "us"), ("rom", "other")
    saved = "[rom]\npath = {W}/roms/us.z64\n"

    def full(system):
        return ("Sloprano 64 cannot start, because the disk is full. It cannot write its log in this folder:\n  "
                + LOGS[system] + "\n\nFree some space on this disk." + AGAIN)

    def blocked(system, reason):
        return ("Sloprano 64 cannot start, because it cannot make the folder for its logs:\n  " + LOGS[system] +
                f"\nThe reason: {reason}.\n\nMake sure that each part of this path is a folder, not a file, and that "
                "you can write there." + AGAIN)

    many = ("Sloprano 64 can use only one ROM, but it got more than one:\n  {W}/roms/us.z64\n  {W}/roms/other.z64\n\n"
            "Start Sloprano 64 again with only one of them.")
    out = []

    def add(name, args, want, window, systems=(LINUX, WINDOWS), automatic=True, **extra):
        if isinstance(window, str):
            window = {LINUX: window, WINDOWS: window}
        env = extra.pop("env", {})
        out.append(Case(name, args, want, systems=systems, env=env, window={WINDOWS: window.get(WINDOWS)}, **extra))
        if LINUX in systems:
            out.append(Case(f"{name}-display", args, want, systems=(LINUX,), env={**env, **DISPLAY}, window=window,
                            **extra))
        if automatic:
            out.append(Case(f"{name}-automatic", [*args, "--fast"], want, systems=systems, env={**env, **DISPLAY},
                            **extra))

    add("disk-full", ["--window"], 1, {LINUX: full(LINUX), WINDOWS: full(WINDOWS)}, files={"package/us.z64": us},
        setup=full_disk, pid=PID)
    add("logs-blocked", ["{W}/roms/us.z64"], 1,
        {LINUX: blocked(LINUX, "Not a directory"), WINDOWS: blocked(WINDOWS, "File already exists")},
        files={"roms/us.z64": us}, setup=block_logs)
    add("given-two-roms", ["{W}/roms/us.z64", "--rom", "{W}/roms/other.z64"], 1, many,
        files={"roms/us.z64": us, "roms/other.z64": other})
    # Two files that the player drops on the program: start.py takes the first, and play refuses the second.
    add("dropped-two-roms", ["{W}/roms/us.z64", "{W}/roms/other.z64"], 2, many, status="2",
        files={"roms/us.z64": us, "roms/other.z64": other}, output=usage("unrecognized arguments: other.z64"))
    # The same with options, as from a shortcut: start.py takes the last word.
    add("dropped-two-roms-shortcut", ["--window", "{W}/roms/us.z64", "{W}/roms/other.z64"], 2, many, status="2",
        automatic=False, files={"roms/us.z64": us, "roms/other.z64": other},
        output=usage("unrecognized arguments: us.z64"), systems=(LINUX,))
    # --replay-last is an automatic option, but a player gives it too: only its own error has a window.
    add("replay-last-none", ["--replay-last"], 1,
        "Sloprano 64 cannot play your last session again. There is no finished session in this folder:\n  "
        "{W}/sessions\n\nTo record a session, turn on Record sessions on the Game page of the menu. Then connect a "
        "controller and start Sloprano 64 without --replay-last. Keep the controller connected while you play, and end the "
        "game with Quit. The game does not record a session that you play with the keyboard alone.",
        files={"roms/us.z64": us}, env={"CONKER_SESSIONS": "{W}/sessions"}, settings=saved,
        sessions=[("a", 1_800_000_000_000_000_000, None)])
    out.append(Case("replay-last-broken-link-display", ["--replay-last"], 1, systems=(LINUX,), settings=saved,
                    env={"CONKER_SESSIONS": "{W}/sessions", **DISPLAY},
                    files={"roms/us.z64": us, "sessions/a/native-movie.json": ("link", "/nonexistent/startmsg")},
                    window="Sloprano 64 cannot play your last session again. The reason:\n  [Errno 2] No such file or "
                    "directory: '{W}/sessions/a/native-movie.json'\n\nYou can play as usual if you start Sloprano 64 "
                    "without --replay-last."))
    # Play refuses a damaged session. It counts the replay as an automatic run, so it shows no window itself.
    add("replay-last-damaged", ["--replay-last"], 1,
        "Sloprano 64 cannot play your last session again. The reason:\n  The recording is damaged (invalid native movie "
        "fields).\n\nThe session is in this folder:\n  {W}/sessions/a\n\nYou can play as usual if you start Sloprano 64 "
        "without --replay-last.", files={"roms/us.z64": us}, env={"CONKER_SESSIONS": "{W}/sessions"}, settings=saved,
        sessions=[("a", 1_800_000_000_000_000_000, "native-movie.json")], status="1",
        output=[["out", b"invalid native movie fields\n".hex()]])
    out.append(Case("replay-last-no-rom-display", ["--replay-last"], 1, env=DISPLAY))
    out.append(Case("replay-last-disk-full-display", ["--replay-last"], 1, files={"package/us.z64": us}, env=DISPLAY,
                    setup=full_disk, pid=PID))
    # A spelling error: play refuses the option, and its usage text is in the start log only.
    add("option-misspelled", ["{W}/roms/us.z64", "--widescren"], 2,
        "Sloprano 64 does not know this option:\n  --widescren" + OPTIONS_HELP, files={"roms/us.z64": us}, status="2",
        output=usage("unrecognized arguments: --widescren"))
    add("options-unknown", ["{W}/roms/us.z64", "--no-saev", "x"], 2,
        "Sloprano 64 does not know these options:\n  --no-saev x" + OPTIONS_HELP, files={"roms/us.z64": us},
        status="2", output=[["out", b"A first line\n".hex()], *usage("unrecognized arguments: --no-saev x", "sloprano64-nosdl")])
    add("option-line-break", ["{W}/roms/us.z64", "--a\nb"], 2,
        "Sloprano 64 does not know this option:\n  --a\nb" + OPTIONS_HELP, files={"roms/us.z64": us}, status="2",
        output=usage("unrecognized arguments: --a\nb"))
    add("option-wrong-value", ["{W}/roms/us.z64", "--frame-rate", "7"], 2,
        "Sloprano 64 cannot start with these options:\n  --frame-rate: use a rate from 31 to 1000 or display" +
        OPTIONS_HELP, files={"roms/us.z64": us}, status="2",
        output=usage("argument --frame-rate: use a rate from 31 to 1000 or display"))
    # The same texts and another status, or the status and other texts: play has its own windows for those ends.
    out.append(Case("status-1-usage-display", ["{W}/roms/us.z64"], 1, files={"roms/us.z64": us}, env=DISPLAY,
                    status="1", output=usage("unrecognized arguments: x")))
    out.append(Case("status-2-display", ["{W}/roms/us.z64"], 2, files={"roms/us.z64": us}, env=DISPLAY, status="2",
                    output=[["out", b"usage: a [options]\nanother line\n".hex()]]))
    add("windows-old-build", ["{W}/roms/us.z64"], 1,
        "Sloprano 64 needs Windows 10 version 1903 or newer. This is an older version (build 17763). Install the "
        "updates of Windows, then start again.", files={"roms/us.z64": us}, winbuild=17763, systems=(WINDOWS,))
    # The player cancels the dialog, or a window has the reason already: start.py's own windows and no other.
    out.append(Case("dialog-cancel-display", [], 1, dialog=["1"], env=DISPLAY))
    out.append(Case("dialog-wrong-then-cancel-display", [], 1, files={"roms/other.z64": other},
                    dialog=["0 {W}/roms/other.z64", "1"], env=DISPLAY))
    out.append(Case("dialog-none-display", [], 1, dialog=["3 No GTK"], env=DISPLAY))
    # The log fails during play (Linux: a file size limit): a session ran, so this is no failed start.
    out.append(Case("log-limit-in-play-display", ["{W}/roms/us.z64"], 1, files={"roms/us.z64": us}, limit=6000,
                    output=[["out", "".join(f"line {n:04} {'y' * 90}\n" for n in range(150)).encode().hex()]],
                    env=DISPLAY, systems=(LINUX,)))
    return out


def cases():
    us, other = ("rom", "us"), ("rom", "other")
    ok = 0
    automatic_error = 1
    return failed_starts() + [
        Case("given-first-word", ["{W}/roms/us.z64", "--window"], ok, files={"roms/us.z64": us}),
        Case("given-rom-option-already-saved", ["--rom", "{W}/roms/us.z64", "--no-save"], ok, files={"roms/us.z64": us},
             settings="# kept comment\n[rom]\npath = {W}/roms/us.z64\n[video]\nunknown_key = 7\n"),
        # A given file that is not the US ROM goes to play in an automatic run, and on Linux without a display. In a
        # run with a player the native side asks for another file (start_test.cpp), which start.py does not.
        Case("given-rom-equals-not-us", ["--rom={W}/roms/other.z64", "--renderer", "software"], 3,
             files={"roms/other.z64": other}, status="3", systems=(LINUX,)),
        Case("given-rom-equals-not-us-automatic", ["--rom={W}/roms/other.z64", "--fast"], 3,
             files={"roms/other.z64": other}, status="3", env=DISPLAY),
        Case("given-last-word", ["--window", "{W}/roms/US.Z64"], ok, files={"roms/US.Z64": us}),
        Case("last-word-after-record", ["--record", "{W}/rec.z64"], ok, files={"package/us.z64": us}),
        Case("last-word-after-rom", ["--fast", "--rom", "{W}/roms/us.v64"], ok, files={"roms/us.v64": us}),
        Case("given-relative", ["roms//./us.z64", "--trace"], ok, files={"roms/us.z64": us}),
        Case("given-parent-dots", ["roms/../roms/us.z64"], ok, files={"roms/us.z64": us}),
        Case("given-empty-word", ["", "--fast"], ok),
        Case("given-small-file", ["{W}/roms/small.z64"], ok, files={"roms/small.z64": ("rom", "small")},
             systems=(LINUX,)),
        Case("given-small-file-automatic", ["{W}/roms/small.z64", "--frames", "5"], ok,
             files={"roms/small.z64": ("rom", "small")}, env=DISPLAY),
        Case("saved-rom", ["--window"], ok, files={"roms/us.z64": us}, settings="[rom]\npath = {W}/roms/us.z64\n"),
        Case("saved-rom-nbsp", [], ok, files={"roms/us.z64": us},
             settings="[rom]\npath = {W}/roms/us.z64\u00a0\n"),
        Case("saved-not-us-then-package-sorted", [], ok, settings="[rom]\npath = {W}/roms/other.z64\n",
             # Many US files, made in an order that is not the sorted one (a folder may list them in the order that
             # they were made): only the sort (by code point, on Windows in lower case) picks B.z64 or a.z64.
             files={"roms/other.z64": other, "package/~.z64": us, "package/\u00e9.z64": us, "package/m.z64": us,
                    "package/Zed.z64": us, "package/C.N64": us, "package/.z64": us, "package/A.txt": us,
                    "package/9.n64": other, "package/notes.txt": ("text", "x"), "package/d.Z64.": us,
                    "package/a.z64": us, "package/B.z64": us}),
        Case("package-empty-automatic", ["--frames", "5"], automatic_error, dialog=["0 {W}/roms/us.z64"]),
        Case("package-empty-automatic-equals", ["--replay-last=x"], automatic_error),
        Case("no-package-root-variable", ["--stop-after-pads", "1"], automatic_error,
             env={"SLOPRANO64_FOLDER": None}),
        Case("dialog-wrong-then-us", ["--window"], ok, files={"roms/us.z64": us, "roms/other.z64": other},
             dialog=["0 {W}/roms/other.z64", "0 {W}/roms/us.z64"]),
        Case("dialog-relative", [], ok, files={"roms/us.z64": us}, dialog=["0 roms/us.z64"]),
        Case("dialog-cancel", [], 1, dialog=["1"]),
        Case("dialog-none", [], 1, dialog=["3 No display for a file dialog"]),
        Case("dialog-empty-path", [], 1, dialog=["0 "]),
        Case("dialog-real-no-display", [], 1, dialog=None, systems=(LINUX,)),
        Case("dialog-settings-blocked", [], ok, files={"roms/us.z64": us}, dialog=["0 {W}/roms/us.z64"],
             setup=block_settings),
        Case("replay-last", ["--replay-last", "--window"], ok, files={"roms/us.z64": us},
             env={"CONKER_SESSIONS": "{W}/sessions"}, settings="[rom]\npath = {W}/roms/us.z64\n",
             sessions=[("a", 1_700_000_000_000_000_000, "native-movie.json"),
                       ("b", 1_800_000_000_123_456_789, "native-movie.json"),
                       ("c", 1_750_000_000_000_000_000, "native-movie.json"),
                       ("d", 1_900_000_000_000_000_000, None),
                       ("e", 1_950_000_000_000_000_000, "native-movie.jsonx"),
                       ("f", 1_990_000_000_000_000_000, "NATIVE-MOVIE.JSON")]),
        Case("replay-last-ties", ["--replay-last", "--replay-last"], ok, files={"roms/us.z64": us},
             env={"CONKER_SESSIONS": "{W}/sessions"}, settings="[rom]\npath = {W}/roms/us.z64\n",
             sessions=[(name, 1_800_000_000_000_000_000, "native-movie.json") for name in "qwertyuiop"]),
        # Windows matches the name without case, as Python's re.IGNORECASE: i is also U+0130 and U+0131, s U+017F.
        Case("replay-last-letters", ["--replay-last"], ok, files={"roms/us.z64": us},
             env={"CONKER_SESSIONS": "{W}/sessions"}, settings="[rom]\npath = {W}/roms/us.z64\n",
             sessions=[("a", 1_700_000_000_000_000_000, "native-movie.json"),
                       ("b", 1_800_000_000_000_000_000, "nat\u0130ve-movie.json"),
                       ("c", 1_810_000_000_000_000_000, "native-mov\u0131e.json"),
                       ("d", 1_820_000_000_000_000_000, "native-movie.j\u017fon"),
                       ("e", 1_830_000_000_000_000_000, "NATIVE-MOVIE.J\u017fON"),
                       ("f", 1_840_000_000_000_000_000, "native-movie.js\u00f6n")]),
        Case("replay-last-broken-link", ["--replay-last"], 1, systems=(LINUX,), env={"CONKER_SESSIONS": "{W}/sessions"},
             files={"roms/us.z64": us, "sessions/a/native-movie.json": ("link", "/nonexistent/start")},
             settings="[rom]\npath = {W}/roms/us.z64\n"),
        Case("replay-last-data-folder", ["--replay-last"], ok, files={"roms/us.z64": us},
             settings="[rom]\npath = {W}/roms/us.z64\n", setup=mirrored_sessions, systems=(LINUX,)),
        Case("launcher-status-3", ["{W}/roms/us.z64"], 3, files={"roms/us.z64": us}, status="3"),
        Case("windows-launcher-crash", ["{W}/roms/us.z64"], 255, files={"roms/us.z64": us}, status="CRASH",
             systems=(WINDOWS,), report="exception 0xC0000005"),
        Case("linux-launcher-crash", ["{W}/roms/us.z64"], 245, files={"roms/us.z64": us}, status="SIGSEGV",
             systems=(LINUX,), report="signal 11"),
        Case("launcher-sigterm", ["{W}/roms/us.z64"], 241, files={"roms/us.z64": us}, status="SIGTERM",
             systems=(LINUX,)),
        Case("trace-pacing", ["{W}/roms/us.z64", "--trace"], ok, files={"roms/us.z64": us}, output=TRACE,
             clock=TRACE_CLOCK),
        # Lateness of 8.5, 33.5, 7.5 and 32.5 ms: each one just above or below a limit of the summary.
        Case("trace-limits", ["{W}/roms/us.z64", "--trace"], ok, files={"roms/us.z64": us},
             output=[["out", "".join(f"field={n} x\n" for n in range(1, 6)).encode().hex()]],
             clock=LIMITS_CLOCK),
        Case("trace-one-field", ["{W}/roms/us.z64"], ok, files={"roms/us.z64": us},
             output=[["out", b"field=1 only\n\n\r\n".hex()]], clock=[1.0, 2.0, 3.0, 4.0]),
        Case("launcher-silent", ["{W}/roms/us.z64"], ok, files={"roms/us.z64": us}, output=[]),
        # Win32 drops a space at the end of a name, so this file is Linux only.
        Case("remember-trailing-space", ["{W}/roms/us.z64 "], ok, files={"roms/us.z64 ": us}, systems=(LINUX,)),
        Case("remember-not-utf8", [b"roms/us-\xff.z64", "--window"], ok, files={b"roms/us-\xff.z64".decode(
             "utf-8", "surrogateescape"): us}, systems=(LINUX,)),
        # The same name from the file dialog: every start asks again, so a window says why.
        Case("dialog-not-utf8", [], ok, files={"roms/us-\udcff.z64": us}, dialog=["0 {W}/roms/us-\udcff.z64"],
             systems=(LINUX,), window="Sloprano 64 cannot remember this ROM, because its path is not UTF-8 text:\n"
             "{W}/roms/us-\ufffd.z64\n\nThis game starts, but the next start asks for the ROM again. To stop that, "
             "rename the file or its folder."),
        Case("remember-settings-blocked", ["{W}/roms/us.z64"], ok, files={"roms/us.z64": us}, setup=block_settings),
        Case("settings-with-junk", ["{W}/roms/us.z64"], ok, files={"roms/us.z64": us},
             settings="no section line\n[video]\nframe_rate = banana\nwidescreen = yes\nmystery = 1\n[extra]\n"
                      "k = v\n[rom]\npath = relative/path\n"),
        # Some words test the quotes of a Windows command line: a space and a backslash at the end, a quote after
        # backslashes, and an empty word.
        Case("args-repr", ["--rom={W}/roms/us.z64", "it's", 'a "quoted" word', "tab\there", "back\\slash",
                           "J\u00f6rg \u65e5\u672c", "nb\u00a0sp", "zw\u200bsp", "emoji \U0001f600", "--",
                           "sp ace\\", "two\\\\", 'quote\\"back', 'q"\\ "x', "", "\\\\server\\share x\\"],
             ok, files={"roms/us.z64": us}),
        Case("args-raw-bytes", ["--rom={W}/roms/us.z64", b"raw-\xff\xfe-\xe2\x82"], ok, files={"roms/us.z64": us},
             systems=(LINUX,)),
        # A log that cannot be written (a file size limit): Python's OSError ends the start before the launcher runs,
        # replaces the error of the ROM choice, or ends play (the launcher's output overflows the buffer of the log).
        # (The ROM is saved already: under the limit, start.py's presenter could not write settings.ini.)
        Case("log-limit-at-flush", ["roms/us.z64"], 1, files={"roms/us.z64": us}, limit=128,
             settings="[rom]\npath = {W}/roms/us.z64\n", version=b"9.9.9-test " + b"x" * 289 + b"\n",
             systems=(LINUX,)),
        Case("log-limit-in-failure", ["--frames", "1"], 1, limit=128, version=b"9.9.9-test " + b"x" * 289 + b"\n",
             systems=(LINUX,)),
        Case("log-limit-in-play", ["{W}/roms/us.z64"], 1, files={"roms/us.z64": us}, limit=6000,
             output=[["out", "".join(f"line {n:04} {'y' * 90}\n" for n in range(150)).encode().hex()]],
             systems=(LINUX,)),
        Case("log-limit-in-summary", ["roms/us.z64", "--trace"], 1, files={"roms/us.z64": us}, limit=180,
             settings="[rom]\npath = {W}/roms/us.z64\n", output=[["out", b"field=1 x\nfield=2 x\n".hex()]],
             systems=(LINUX,)),
        # The last line without "\n" counts when the pipe ends, not when the launcher ends (1 s later).
        Case("trace-tail-before-exit", ["{W}/roms/us.z64", "--trace"], ok, files={"roms/us.z64": us},
             output=[["out", b"field=1 x\n".hex()], ["out", b"field=4 x".hex()]], clock=[5.0, 5.1, 5.15],
             tail=1.5),
        Case("no-version-txt", ["--frames", "1"], automatic_error, version=False),
        Case("version-txt-folder", ["{W}/roms/us.z64"], ok, files={"roms/us.z64": us, "program/version.txt": ("dir",)},
             version=False),
        Case("windows-no-localappdata", ["{W}/roms/us.z64"], 1, files={"roms/us.z64": us},
             env={"LOCALAPPDATA": ""}, systems=(WINDOWS,),
             window="Sloprano 64 cannot start, because it does not know the folder for its logs. Set LOCALAPPDATA to an "
             "absolute path to keep a log." + AGAIN),
        Case("windows-saved-other-case", ["{W}/roms/us.z64"], ok, files={"roms/us.z64": us},
             settings="[rom]\npath = {W}/ROMS/US.Z64\n# comment\n", systems=(WINDOWS,)),
        Case("real-given", ["{W}/roms/real.z64"], ok, files={"roms/real.z64": ("rom", "real")}, sha="real"),
        Case("real-package", ["--window"], ok, files={"package/baserom.us.z64": ("rom", "real")}, sha="real"),
        Case("real-not-test-sha", ["--fast"], automatic_error, files={"package/us.z64": us}, sha="real"),
    ]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--probe", required=True)
    p.add_argument("--presenter", required=True)
    p.add_argument("--work", required=True)
    p.add_argument("--wine", action="store_true")
    p.add_argument("--python", default=os.environ.get("PORT_WIN_PYTHON"),
                   help="the Windows python.exe for --wine (default: PORT_WIN_PYTHON)")
    p.add_argument("--rom", default=os.environ.get("START_TEST_ROM"),
                   help="a hard link of the player's ROM in the build folder (default: START_TEST_ROM)")
    p.add_argument("--only")
    args = p.parse_args()
    if args.wine and not args.python:
        print("SKIP: PORT_WIN_PYTHON names no embeddable Windows python.exe, so start.py cannot run under Wine")
        return 77
    args.probe, args.presenter = str(Path(args.probe).resolve()), str(Path(args.presenter).resolve())
    compare = Compare(args)
    compare.work.mkdir(parents=True, exist_ok=True)

    # The Unicode facts of the native tables against the Python of this comparison.
    env = dict(os.environ, START_TEST_TABLES="1", WINEDEBUG="-all")
    native = subprocess.run((["wine"] if args.wine else []) + [args.probe], env=env, capture_output=True,
                            timeout=600).stdout.split()
    python = subprocess.run((["wine"] if args.wine else []) + [compare.python, "-B", compare.p(Path(__file__)),
                            "--facts"], env=env, capture_output=True, timeout=1200).stdout.split()
    if not native or not python or native[-1] != python[-1]:
        print(f"FAIL the Unicode tables: native {native[-1:]}, Python {python[-1:]}")
        compare.failures += 1
    else:
        print("ok   the Unicode tables")

    compare.make_roms()
    for case in cases():
        compare.run(case)
    print(f"compare_start: {compare.ran} cases on {compare.system}, {compare.failures} failed")
    return 1 if compare.failures or not compare.ran else 0


if __name__ == "__main__":
    sys.exit(main())
