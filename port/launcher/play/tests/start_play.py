#!/usr/bin/env python3
"""The native launcher's two roles together, as a package starts them.

    start_play.py --launcher PROGRAM --game FAKEGAME --presenter FAKEPRESENTER --work DIR [--rom ROM] [--wine]

The package's start program (port/package/starter) starts the launcher with the player's words. The launcher then runs
its start role (launcher/start.h), which finds the ROM, writes the start log and starts the same program in its play
role (--play-role) with --rom ROM --message-window and the player's options. compare_start.py and compare_play.py test
each role against Python on its own. This test runs the whole chain once for each case, with the fake game and the
fake presenter of compare_play.py, and checks the status, the text, the start log and the message windows.

The ROM lies in the package's root (SLOPRANO64_FOLDER), so that the start role finds it without a dialog and keeps no
path of it. With --wine the programs are Windows programs. Wine sets LOCALAPPDATA and APPDATA itself, so each start
goes through port/package/starter/test/runner.c, which sets the test's folders first. The test builds it with
x86_64-w64-mingw32-clang, as the starter's tests do. No window opens and no
sound plays: DISPLAY and WAYLAND_DISPLAY are removed, the script of SLOPRANO64_TEST takes the message windows, and a
fake zenity comes first on PATH. Without the ROM the test ends with 77 (skipped).

The crash cases: a stop of the game (a fault, a stop by name, an error of its window) or a crash
of the launcher in a run with a player writes sloprano64-crash.txt beside the package (SLOPRANO64_FOLDER), or in the
log folder when the package's folder cannot be written, keeps the previous one as sloprano64-crash-old.txt, and adds
the file and its folder to the one message window. A run without a player (--frames) writes none. The fake game makes
each stop for real (fake_game.cpp crash=, stop=, error=, killlauncher=), with no core file.

With --wine also the end of the Windows session (launcher/session_signals.h): windows_end_cases().
"""
import argparse
import os
from pathlib import Path
import re
import resource
import shlex
import shutil
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "package"))
import appimage  # noqa: E402
import wine_window  # noqa: E402
import windows  # noqa: E402

NO_SOUND = "[audio]\nenabled = false\n"
STEADY = "controller Steady Pad\nbutton 0 0 100000\n"  # a held button: every read is input, so the session records
CRASH, OLD = "sloprano64-crash.txt", "sloprano64-crash-old.txt"
START_LOG = re.compile(r"[0-9]{8}-[0-9]{6}-[0-9]+\.txt")


def copy(source, target):
    """shutil.copy2 without CopyFile2, as in compare_play.py."""
    shutil.copyfile(source, target)
    shutil.copymode(source, target)


class Run:
    def __init__(self, args):
        self.args, self.wine = args, args.wine
        self.exe = ".exe" if self.wine else ""
        self.asan = any(b"__asan_init" in program.read_bytes() for program in (args.launcher, args.game))

    def p(self, path):
        """A path as the launcher sees it."""
        return "Z:" + str(path).replace("/", "\\") if self.wine else str(path)

    def case(self, name, words, *, game="", rom=True, settings=NO_SOUND, script="", again=False, locked=False,
             limit=None, full_at=None, env_more=None, version="start_play\n"):
        """One start of the package. again: a second start in the same folders (the first one's files stay).
        limit: Linux, the largest file in bytes that the start may write (RLIMIT_FSIZE): its start log fails.
        env_more: variables that replace those of the test.
        version: the text of the package's version.txt, or None for no file.
        full_at: Linux, the text of the line whose write to the start log fails, as on a full disk (--shim)."""
        work = self.args.work / name
        if not again:
            if work.exists():
                (work / "package").chmod(0o755)
            shutil.rmtree(work, ignore_errors=True)
        root, program, tools = work / "package", work / "package/program", work / "bin"
        for folder in (program, tools, *(work / n for n in ("home", "config", "data", "state", "cache", "runtime",
                                                           "local", "roaming", "sessions"))):
            folder.mkdir(parents=True, exist_ok=True)
        (work / "runtime").chmod(0o700)
        (root).chmod(0o755)
        for target in (work / "messages.txt", work / "children.log"):
            target.unlink(missing_ok=True)
        copy(self.args.launcher, program / ("sloprano64" + self.exe))
        copy(self.args.presenter, program / ("presenter" + self.exe))
        (program / "version.txt").unlink(missing_ok=True)
        if version is not None:
            (program / "version.txt").write_text(version, encoding="utf-8")
        for role in ("play", "n64"):
            copy(self.args.game, tools / f"fakegame-{role}{self.exe}")
        if rom and not (root / "player's ROM.z64").exists():
            os.symlink(self.args.rom, root / "player's ROM.z64")
        zenity = tools / "zenity"
        zenity.write_text("#!/bin/sh\nexit 1\n", encoding="utf-8")
        zenity.chmod(0o755)
        config = work / ("roaming" if self.wine else "config")
        if settings is not None:
            (config / "sloprano64").mkdir(exist_ok=True)
            (config / "sloprano64/settings.ini").write_text(settings, encoding="utf-8")
        (work / "script.txt").write_text(script + f"messages {self.p(work / 'messages.txt')}\n", encoding="utf-8")
        if locked:
            root.chmod(0o555)  # the package's folder cannot be written (an AppImage's folder, Program Files)
        env = {name: value for name, value in os.environ.items() if name not in ("DISPLAY", "WAYLAND_DISPLAY")}
        env.update({
            "PATH": f"{tools}:{env.get('PATH', '/usr/bin:/bin')}", "LC_ALL": "C.UTF-8",
            "SLOPRANO64_FOLDER": self.p(root), "SLOPRANO64_TEST": self.p(work / "script.txt"),
            "CONKER_SESSIONS": self.p(work / "sessions"), "CONKER_PLAY": self.p(tools / f"fakegame-play{self.exe}"),
            "CONKER_NATIVE": self.p(tools / f"fakegame-n64{self.exe}"), "FAKEGAME": game,
            "FAKEGAME_LOG": self.p(work / "children.log"), "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy",
        })
        env.pop("CONKER_ROM", None)
        if self.asan and re.search(r"(?:^|,)(?:crash|killlauncher|lastwords)=", game):
            # These cases end the game or the launcher with SIGSEGV on purpose. They test the programs' own handlers
            # and the signal that ends them, and the sanitizer's handler would take the signal first and end the
            # program with status 1. In every other case the sanitizer reports a crash.
            env["ASAN_OPTIONS"] = ":".join(filter(None, [env.get("ASAN_OPTIONS"), "handle_segv=0"]))
        env.update(env_more or {})
        if full_at:
            env.update(LD_PRELOAD=str(self.args.shim), LOG_FULL_AT=full_at,
                       LOG_FULL_FOLDER=os.path.realpath(work / "state/sloprano64/logs"))
        command = [str(program / ("sloprano64" + self.exe)), *words]
        if self.wine:
            env.update(WINEDEBUG="-all", WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml=")
            line = subprocess.list2cmdline([self.p(command[0]), *words])
            command = ["wine", str(self.args.runner), f"LOCALAPPDATA={self.p(work / 'local')}",
                       f"APPDATA={self.p(work / 'roaming')}", f"USERPROFILE={self.p(work / 'home')}", line]
        else:
            env.update({"HOME": str(work / "home"), "XDG_CONFIG_HOME": str(work / "config"),
                        "XDG_DATA_HOME": str(work / "data"), "XDG_STATE_HOME": str(work / "state"),
                        "XDG_CACHE_HOME": str(work / "cache"), "XDG_RUNTIME_DIR": str(work / "runtime")})
        # No core file of a crash on purpose.
        def limits():
            resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
            if limit:
                resource.setrlimit(resource.RLIMIT_FSIZE, (limit, resource.getrlimit(resource.RLIMIT_FSIZE)[1]))
        run = subprocess.run(command, cwd=work, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE, timeout=600, preexec_fn=limits)
        root.chmod(0o755)
        out = run.stdout.decode("utf-8", "replace").replace("\r\n", "\n")
        err = "\n".join(line for line in run.stderr.decode("utf-8", "replace").replace("\r\n", "\n").split("\n")
                        if ":fixme:" not in line)
        logs = work / ("local/Sloprano64/logs" if self.wine else "state/sloprano64/logs")
        found = sorted(logs.iterdir(), key=lambda path: path.stat().st_mtime_ns) if logs.is_dir() else []
        texts = [path.read_text(encoding="utf-8", errors="replace") for path in found if START_LOG.fullmatch(path.name)]
        # Every other file of the log folder and of the package's folder, with its text ("<folder>" for a folder).
        def text_of(path):
            return "<folder>\n" if path.is_dir() else path.read_text(encoding="utf-8", errors="replace")
        others = {f"logs/{path.name}": text_of(path) for path in found if not START_LOG.fullmatch(path.name)}
        others.update({f"package/{path.name}": text_of(path)
                       for path in sorted(root.iterdir()) if path.name not in ("program", "player's ROM.z64")})
        messages = (work / "messages.txt").read_text(encoding="utf-8").split("\n\f\n")[:-1] \
            if (work / "messages.txt").exists() else []
        children = (work / "children.log").read_text(encoding="utf-8").splitlines() \
            if (work / "children.log").exists() else []
        settings_after = (config / "sloprano64/settings.ini").read_text(encoding="utf-8") \
            if (config / "sloprano64/settings.ini").exists() else None
        return dict(status=run.returncode, out=out, err=err, logs=texts, messages=messages, children=children,
                    settings=settings_after, settings_before=settings, files=others,
                    folders={"package": self.p(root), "logs": self.p(logs)}, sessions=work / "sessions")


def check(name, result, status, *, out=(), err=(), log=(), messages=(), roles=None, starts=1, files=None):
    """files: the crash reports that the case must leave, {"package/NAME" or "logs/NAME": (patterns...)}, and no
    other file. The default is none: a run without a stop leaves no report. A pattern can be a function of the text
    that gives a problem, or None."""
    problems = []
    if result["status"] != status:
        problems.append(f"status {result['status']}, not {status}")
    for pattern in out:
        if not re.search(pattern, result["out"]):
            problems.append(f"stdout has no {pattern!r}")
    for pattern in err:
        if not re.search(pattern, result["err"]):
            problems.append(f"stderr has no {pattern!r}")
    if len(result["logs"]) != starts:
        problems.append(f"{len(result['logs'])} start logs, not {starts}")
    else:
        for pattern in log:
            if not re.search(pattern, result["logs"][-1]):
                problems.append(f"the start log has no {pattern!r}")
    files = files or {}
    if sorted(result["files"]) != sorted(files):
        problems.append(f"files {sorted(result['files'])}, not {sorted(files)}")
    for file, patterns in files.items():
        for pattern in patterns:
            if file not in result["files"]:
                continue
            if callable(pattern):
                problem = pattern(result["files"][file])
                if problem:
                    problems.append(f"{file}: {problem}:\n{result['files'][file]}")
            elif not re.search(pattern, result["files"][file]):
                problems.append(f"{file} has no {pattern!r}:\n{result['files'][file]}")
    # {package} and {logs} in a pattern stand for the folders as the launcher names them.
    messages = [pattern.replace("{package}", re.escape(result["folders"]["package"]))
                .replace("{logs}", re.escape(result["folders"]["logs"])) for pattern in messages]
    if len(result["messages"]) != len(messages) or \
            any(not re.fullmatch(pattern, text, re.S) for pattern, text in zip(messages, result["messages"])):
        problems.append(f"message windows {result['messages']}")
    if roles is not None and [line.split(" ")[0] for line in result["children"]] != roles:
        problems.append(f"children {result['children']}")
    if result["settings"] != result["settings_before"]:
        problems.append(f"settings.ini changed: {result['settings']!r}")
    if problems:
        print(f"FAIL {name}:\n  " + "\n  ".join(problems) + f"\n  stdout: {result['out'][-1500:]!r}"
              f"\n  stderr: {result['err'][-1500:]!r}\n  logs: {[text[-1500:] for text in result['logs']]!r}")
    else:
        print(f"ok   {name}: status {result['status']}")
    return not problems


def whole_backtrace(text):
    """The report's Backtrace section holds every frame that the game wrote after its fault line, as it wrote them.
    The frames are real (backtrace_symbols_fd of the fake game, which is not PIE)."""
    lines = text.split("\n")
    if "The last lines of the output:" not in lines:
        return "no output section"
    section = lines[lines.index("The last lines of the output:"):]
    output = [re.sub(r"^ *[0-9]+\.[0-9]{3} ", "", line) for line in section]
    starts = [i for i, line in enumerate(output) if line.startswith("conker: segmentation fault")]
    if not starts:
        return "no fault line in the output"
    written = []
    for line in output[starts[-1] + 1:]:
        if "[0x" not in line:
            break
        written.append(line)
    if len(written) < 3:
        return f"only {len(written)} frames in the output"
    if "Backtrace:" not in lines:
        return f"no Backtrace section; the game wrote {written}"
    at = lines.index("Backtrace:") + 1
    kept = []
    while at < len(lines) and lines[at].startswith("    "):
        kept.append(lines[at][4:])
        at += 1
    return None if kept == written else f"the Backtrace section {kept}, not the frames {written}"


def backtrace_lines(text):
    """The frames of the report's Backtrace section."""
    lines = text.split("\n")
    if "Backtrace:" not in lines:
        return []
    at, kept = lines.index("Backtrace:") + 1, []
    while at < len(lines) and lines[at].startswith("    "):
        kept.append(lines[at][4:])
        at += 1
    return kept


def no_recovery(text):
    """The report itself offers no --recover. Its copy of the output can hold play's own line about the journal."""
    own = text.split("\nThe last lines of the output:\n")[0]
    return "the report offers --recover" if "--recover" in own else None


def crash_cases(run, wine):
    """The crash report of a stop in a run with a player."""
    recover = r"\n\nYour recording is not complete\. To get it back, start the game again with these options:\n" \
              r"--recover \S.* --out NEW_FOLDER"
    saved = r"\n\nA crash report is saved as sloprano64-crash\.txt in this folder:\n"
    head = (r"\ASloprano 64 crash report\n", r"(?m)^Version: start_play$", r"(?m)^System: \S",
            r"(?m)^Start log: \S.*[0-9]{8}-[0-9]{6}-[0-9]+\.txt$", r"(?m)^The last lines of the output:$")
    recording = (r"(?m)^Recording: \S.*sessions.[0-9]{8}-[0-9]{6}\S*$",
                 r"(?m)^    --recover \S.* --out NEW_FOLDER$")
    named = r"(?m)^Crash report: \S.*sloprano64-crash\.txt$"
    if wine:
        signal_11, exit_11 = r"status \d+", r"exception 0xC0000005 \(access violation\)"
        abort, exit_abort = r"status 3", r"status 3"
        trace = ()
        fault = r"(?m)^Last game message: conker: segmentation fault \(write\) at 0xDEAD0010 "
        launcher, launcher_status = r"exception 0xC0000005", 255  # the start role ends with -1
    else:
        signal_11, exit_11 = r"signal 11", r"signal 11 \(SIGSEGV\)"
        abort, exit_abort = r"signal 6", r"signal 6 \(SIGABRT\)"
        trace = (whole_backtrace,)
        fault = r"(?m)^Last game message: conker: segmentation fault at 0xDEAD0010 "
        launcher, launcher_status = r"signal 11", 256 - 11
    crashed = (*head, *recording, rf"(?m)^Stop: The game stopped unexpectedly \({signal_11}\)\.$",
               rf"(?m)^Exit: {exit_11}$", fault, r"(?m)^Fault address: 0xDEAD0010$", *trace,
               r"(?m)^ *[0-9.]+ conker: segmentation fault")
    stopped = (*head, *recording, rf"(?m)^Stop: The game stopped unexpectedly \({abort}\)\.$",
               rf"(?m)^Exit: {exit_abort}$", r"(?m)^Last game message: conker: fake stop: the fake game stops by name$")
    cases = [
        # A fault of the game in ordinary play: the report beside the package, and the one message window names it.
        check("crash", run.case("crash", ["--no-save"], game="frames=1000,crash=9", script=STEADY), 1,
              out=(named,), log=(named, r"(?m)^Exit status 1$"), files={f"package/{CRASH}": crashed},
              messages=(rf"The game stopped unexpectedly \({signal_11}\)\.{recover}{saved}{{package}}",)),
        # A stop by name (port_fatal): its text is the game's last message.
        check("named-stop", run.case("named-stop", ["--no-save"], game="frames=1000,stop=9", script=STEADY), 1,
              out=(named,), log=(named,), files={f"package/{CRASH}": stopped},
              messages=(rf"The game stopped unexpectedly \({abort}\)\.{recover}{saved}{{package}}",)),
        # The error of the game's window (RT64): the reason that the window sent, and the launcher stopped the game.
        check("window-error", run.case("window-error", ["--no-save"], game="frames=1000,error=7", script=STEADY), 1,
              out=(named,), files={f"package/{CRASH}": (
                  *head, *recording, r"(?m)^Stop: The game stopped: fake: the graphics card stopped\.$",
                  r"(?m)^Exit: The game did not end\. The launcher stopped it\.$")},
              messages=(rf"The game stopped: fake: the graphics card stopped\.{recover}{saved}{{package}}",)),
        # N64 mode without a desktop: the presenter ends with the status of this reason (port/front/presenter_status.h).
        check("no-desktop", run.case("no-desktop", ["--no-save", "--no-record", "--renderer", "software"],
                                     game="frames=100000", env_more={"FAKEPRESENTER_EXIT": "4", "FAKEPRESENTER_AFTER": "30"}), 1,
              out=(named,), files={f"package/{CRASH}": (
                  *head, r"(?m)^Stop: The game stopped: N64 mode cannot show its window\. There is no desktop, or SDL "
                         r"cannot use it\.$",)},
              messages=(r"The game stopped: N64 mode cannot show its window\. There is no desktop, or SDL cannot use it\."
                        rf".*{saved}{{package}}",)),
        # The presenter ends with an error during play.
        check("presenter-fails", run.case("presenter-fails", ["--no-save", "--no-record", "--renderer", "software"],
                                          game="frames=100000",
                                          env_more={"FAKEPRESENTER_EXIT": "1", "FAKEPRESENTER_AFTER": "30"}), 1,
              out=(named,), files={f"package/{CRASH}": (
                  *head, r"(?m)^Stop: The game stopped unexpectedly \(status 1\)\.$",)},
              messages=(rf"The game stopped unexpectedly \(status 1\)\..*{saved}{{package}}",)),
        # The player closes its window: status 0, no report and no window.
        check("presenter-closes", run.case("presenter-closes", ["--no-save", "--no-record", "--renderer", "software"],
                                           game="frames=100000", env_more={"FAKEPRESENTER_AFTER": "30"}), 0),
        # A run without a player (--frames): no report and no window.
        check("crash-automatic", run.case("crash-automatic", ["--frames", "20", "--fast"], game="crash=5"), 1),
        # A crash of the launcher itself (its play role): the start role writes the report and shows the window.
        check("launcher-crash", run.case("launcher-crash", ["--no-save"], game="frames=1000,killlauncher=9",
                                         script=STEADY), launcher_status,
              out=(named,), log=(named,), files={f"package/{CRASH}": (
                  *head, *recording, rf"(?m)^Stop: Sloprano 64 stopped unexpectedly \({launcher}\)\.$")},
              messages=(rf"Sloprano 64 stopped unexpectedly \({launcher}\)\.{recover}{saved}{{package}}",)),
        # A crash of the launcher before the recording holds a confirmed pad: --recover cannot work, so neither the
        # report nor the window offers it.
        check("launcher-crash-early", run.case("launcher-crash-early", ["--no-save"],
                                               game="frames=1000,killlauncher=0", script=STEADY), launcher_status,
              out=(named,), log=(named,), files={f"package/{CRASH}": (
                  *head, r"(?m)^Recording: \S.*sessions.[0-9]{8}-[0-9]{6}\S*$", no_recovery,
                  r"(?m)^    It holds no game input yet, so it cannot be recovered\.$",
                  rf"(?m)^Stop: Sloprano 64 stopped unexpectedly \({launcher}\)\.$")},
              messages=(rf"Sloprano 64 stopped unexpectedly \({launcher}\)\.\n\nYour recording holds no game input "
                        rf"yet, so it cannot be recovered\.{saved}{{package}}",)),
    ]
    # The --recover options of the launcher crash's report work: they make the movie of the confirmed pads.
    report = (run.args.work / "launcher-crash/package" / CRASH).read_text(encoding="utf-8")
    found = re.search(r"(?m)^    --recover (.+) --out NEW_FOLDER$", report)
    if found:
        # play's quoted(): Python's shlex.quote on Linux, double quotes where needed on Windows.
        if wine:
            source = found[1][1:-1] if found[1].startswith('"') else found[1]
        else:
            source = shlex.split(found[1])[0]
        out_folder = run.args.work / "launcher-crash/recovered"
        result = run.case("launcher-crash", ["--no-save", "--recover", source, "--out", run.p(out_folder)],
                          game="frames=1000", script=STEADY, again=True)
        cases.append(check("launcher-crash-recover", result, 0, starts=2,
                           files={f"package/{CRASH}": (rf"(?m)^Stop: Sloprano 64 stopped unexpectedly",)}))
        if not (out_folder / "native-movie.json").is_file():
            print("FAIL launcher-crash-recover: no native-movie.json in the recovered folder")
            cases.append(False)
    else:
        print("FAIL launcher-crash-recover: the launcher crash's report has no --recover line")
        cases.append(False)
    # Two stops in a row: the newer report, and exactly one older copy.
    run.case("again", ["--no-save"], game="frames=1000,crash=9", script=STEADY)
    cases.append(check("again", run.case("again", ["--no-save"], game="frames=1000,stop=9", script=STEADY, again=True),
                       1, starts=2, files={f"package/{CRASH}": stopped, f"package/{OLD}": crashed},
                       messages=(rf"The game stopped unexpectedly \({abort}\)\.{recover}{saved}{{package}}",)))
    # The start log reaches a file size limit while the game still plays: the stop still gets its report and its
    # window, and no facts file stays behind. The long line fails the log; the report holds the lines before it.
    # The game keeps the default action of SIGPIPE, as the real game does: the start role must go on reading the
    # output after the log failed, so that the game ends by its fault and the report has the fault's lines.
    if not wine:
        limited = r"(?m)^\[Errno 27\] File too large$"
        cases.append(check("log-limit-launcher-crash", run.case(
            "log-limit-launcher-crash", ["--no-save"], game="frames=1000,pipe=default,long=4:30000,killlauncher=9",
            script=STEADY, limit=12000), 1, err=(limited,), files={f"package/{CRASH}": (
                *head, *recording, rf"(?m)^Stop: Sloprano 64 stopped unexpectedly \({launcher}\)\.$")},
            messages=(rf"Sloprano 64 stopped unexpectedly \({launcher}\)\.{recover}{saved}{{package}}",)))
        cases.append(check("log-limit-crash", run.case(
            "log-limit-crash", ["--no-save"], game="frames=1000,pipe=default,long=4:30000,crash=9", script=STEADY,
            limit=12000), 1, err=(limited,), files={f"package/{CRASH}": (
                *head, *recording, rf"(?m)^Stop: The game stopped unexpectedly \({signal_11}\)\.$",
                rf"(?m)^Exit: {exit_11}$", fault, *trace,
                # The line that failed the log, cut to 2,000 bytes in the report's last lines.
                r"(?m)^ *[0-9.]+ fake game: x{1989} \.\.\. \(28011 more bytes\)$")},
            messages=(rf"The game stopped unexpectedly \({signal_11}\)\.{recover}{saved}{{package}}",)))
    # The disk is full for the start log at one line of the stop (log_full_shim): the fault line, a frame of the
    # backtrace, or a last line with no "\n" at the end of the output. That line is not on stdout, as with start.py,
    # but the report still has it, and the lines after it.
    if not wine and run.args.shim:
        full = r"(?m)^\[Errno 28\] No space left on device$"
        def not_shown(text):
            return rf"\A(?![\s\S]*{re.escape(text)})"
        # The fake game's backtrace has as many frames as in the case "crash", which has no full disk.
        count = len(backtrace_lines((run.args.work / "crash/package" / CRASH).read_text(encoding="utf-8")))
        def all_frames(text):
            got = len(backtrace_lines(text))
            return None if count >= 3 and got == count else f"{got} frames, not the {count} of the case crash"
        for name, at in (("log-full-fault-line", "conker: segmentation fault"), ("log-full-frame", "fakegame-play[")):
            cases.append(check(name, run.case(
                name, ["--no-save"], game="frames=1000,pipe=default,crash=9", script=STEADY, full_at=at), 1,
                out=(not_shown(at),), err=(full,), files={f"package/{CRASH}": (
                    *head, *recording, rf"(?m)^Stop: The game stopped unexpectedly \({signal_11}\)\.$",
                    rf"(?m)^Exit: {exit_11}$", fault, r"(?m)^Fault address: 0xDEAD0010$", *trace, all_frames)},
                messages=(rf"The game stopped unexpectedly \({signal_11}\)\.{recover}{saved}{{package}}",)))
        last = "conker: fake last words"
        cases.append(check("log-full-last-line", run.case(
            "log-full-last-line", ["--no-save"], game="frames=1000,lastwords=9", script=STEADY, full_at=last), 1,
            out=(not_shown(last),), err=(full,), files={f"package/{CRASH}": (
                *head, *recording, rf"(?m)^Stop: Sloprano 64 stopped unexpectedly \({launcher}\)\.$",
                rf"(?m)^Last game message: {re.escape(last)}$", rf"(?m)^ *[0-9.]+ {re.escape(last)}$")},
            messages=(rf"Sloprano 64 stopped unexpectedly \({launcher}\)\.{recover}{saved}{{package}}",)))
    if not wine:
        # The journal cannot be read when the start role writes (here a folder took its name): the game's stop still
        # gets its report, and neither the report nor the window offers --recover, which would fail.
        unreadable = "Your recording cannot be read, so it cannot be recovered. The crash report names the reason."
        cases.append(check("unreadable-journal", run.case(
            "unreadable-journal", ["--no-save"], game="frames=1000,hidejournal=5,crash=9", script=STEADY), 1,
            out=(named,), files={f"package/{CRASH}": (
                *head, r"(?m)^Recording: \S.*sessions.[0-9]{8}-[0-9]{6}\S*$", no_recovery,
                r"(?m)^    Its journal cannot be read \(.+\), so it cannot be recovered\.$",
                rf"(?m)^Stop: The game stopped unexpectedly \({signal_11}\)\.$")},
            messages=(rf"The game stopped unexpectedly \({signal_11}\)\.\n\n{re.escape(unreadable)}"
                      rf"{saved}{{package}}",)))
        # The same journal, and the launcher itself ends.
        cases.append(check("launcher-crash-unreadable", run.case(
            "launcher-crash-unreadable", ["--no-save"], game="frames=1000,hidejournal=5,killlauncher=9", script=STEADY),
            launcher_status, out=(named,), files={f"package/{CRASH}": (
                *head, no_recovery, r"(?m)^    Its journal cannot be read \(.+\), so it cannot be recovered\.$",
                rf"(?m)^Stop: Sloprano 64 stopped unexpectedly \({launcher}\)\.$")},
            messages=(rf"Sloprano 64 stopped unexpectedly \({launcher}\)\.\n\n{re.escape(unreadable)}"
                      rf"{saved}{{package}}",)))
    # A folder has the report's name in the package's folder: it stays as it is, and the report goes to the log
    # folder.
    taken = run.p(run.args.work / "report-name-taken/package" / CRASH)
    cases.append(check("report-name-taken", run.case(
        "report-name-taken", ["--no-save"], game=f"frames=1000,mkdir=1:{taken},crash=9", script=STEADY), 1,
        out=(named,), files={f"logs/{CRASH}": crashed, f"package/{CRASH}": (r"\A<folder>\n\Z",)},
        messages=(rf"The game stopped unexpectedly \({signal_11}\)\.{recover}{saved}{{logs}}",)))
    # The package's folder cannot be written (the folder of an AppImage or of Program Files): the log folder.
    if not wine and os.geteuid() != 0:
        cases.append(check("locked", run.case("locked", ["--no-save"], game="frames=1000,crash=9", script=STEADY,
                                              locked=True), 1, files={f"logs/{CRASH}": crashed},
                           messages=(rf"The game stopped unexpectedly \({signal_11}\)\.{recover}{saved}{{logs}}",)))
    return cases


def record_cases(run, wine):
    """A release does not record ordinary play by default, every other package does. The row Record sessions
    ([menu] record_sessions) decides from the next start on, and an option is stronger than the row. The packagers'
    own functions write version.txt, so a change of its text that the launcher does not know fails here."""
    def text(packager, release):
        return packager.version_text({"version": "1.0.0", "release": release}, "0123456789ab")
    release = text(windows if wine else appimage, True)
    on, off = (NO_SOUND + f"[menu]\nrecord_sessions = {value}\n" for value in ("true", "false"))
    says = "This session is not recorded. To record the next ones, turn on Record sessions on the Game page of the menu."
    results = []

    def one(name, words, sessions, shown, *, status=0, game="frames=20,saveevery=2", messages=(), files=None, starts=1,
            keep_settings=None, **more):
        """sessions: the new session folders. shown: the row in the menu of the game's window, or None without a menu."""
        name = f"record-{name}"
        before = set((run.args.work / name / "sessions").glob("*")) if more.get("again") else set()
        result = run.case(name, words, game=game, script=STEADY, **more)
        work = run.args.work / name
        made = len(set(result["sessions"].iterdir()) - before)
        problems = [] if made == sessions else [f"{made} new sessions, not {sessions}"]
        if ("Recording this session to" in result["out"]) != bool(sessions) and "--record" not in words:
            problems.append("the line about the recording is wrong")
        if (says in result["out"]) != (not sessions and "--no-record" not in words and status != 2):
            problems.append("the line about no recording is wrong")
        menu = work / "children.log.menu"
        rows = re.findall(r"(?m)^set menu\.record_sessions=(\w+)$", menu.read_text() if menu.exists() else "")
        if rows[-1:] != ([shown] if shown else []):
            problems.append(f"the menu shows {rows}, not {shown}")
        if status == 0 and "--record" not in words and "--no-save" not in words:
            save = work / ("roaming" if wine else "data") / "sloprano64/sloprano64-us.eep"
            blocks = len({save.read_bytes()[at:at + 8] for at in range(0, 2048, 8)}) - 1 if save.is_file() else 0
            if blocks != 10:
                problems.append(f"the save has {blocks} blocks of the game, not 10")
        if keep_settings is not None:
            if result["settings"] != keep_settings:
                problems.append(f"settings.ini is {result['settings']!r}, not {keep_settings!r}")
            result["settings_before"] = result["settings"]
        if problems:
            print(f"FAIL {name}: " + "; ".join(problems) + f"\n  stdout: {result['out'][-1500:]!r}")
        results.append(check(name, result, status, messages=messages, files=files, starts=starts) and not problems)

    # The default of each kind of package. A player without settings.ini has the default too. A menu that gets
    # "default" shows the row on (port/front/options.cpp).
    for system, packager in ("windows", windows), ("linux", appimage):
        one(f"release-{system}", [], 0, "false", version=text(packager, True))
        one(f"test-{system}", [], 1, "default", version=text(packager, False))
    one("release-no-settings", [], 0, "false", version=release, settings=None)
    one("development", [], 1, "default", version=None if not wine else "a development build\n")
    # The saved row, in both kinds.
    one("release-on", [], 1, "true", version=release, settings=on)
    one("test-off", [], 0, "false", settings=off)
    # The options are stronger than the row. --stop-after-pads ends a recording, so its run has one.
    one("release-record", ["--record", run.p(run.args.work / "record-release-record/sessions/mine")], 1, None,
        version=release, settings=off)
    one("release-on-no-record", ["--no-record"], 0, "true", version=release, settings=on)
    pads, long = ["--stop-after-pads", "20"], "frames=1000,saveevery=2"
    one("release-stop-after-pads", pads, 1, "false", version=release, game=long)
    one("off-stop-after-pads", pads, 1, "false", settings=off, game=long)
    # The player changes the row in the menu: this session goes on as it was, and the next one follows the row.
    change = "frames=20,saveevery=2,menu=4:open+set menu.record_sessions={}+close"
    one("release-turned-on", [], 0, "false", version=release, game=change.format("true"), keep_settings=on)
    one("release-turned-on", [], 1, "true", version=release, game=change.format("false"), again=True, settings=on,
        starts=2, keep_settings=off)
    one("release-turned-on", [], 0, "false", version=release, again=True, settings=off, starts=3)
    # A release that starts in N64 mode, because the player chose it. A recording would use RT64.
    n64 = run.case("record-release-n64", [], game="frames=20", script=STEADY, version=release,
                   settings=NO_SOUND + "[video]\nrenderer = software\n")
    shown = [line for line in n64["children"] if line.startswith("presenter")]
    good = len(shown) == 1 and "menu.record_sessions=false" in shown[0] and "PLAY_MODE=Recording" not in shown[0]
    if not good:
        print(f"FAIL record-release-n64: {n64['children']}")
    results.append(check("record-release-n64", n64, 0) and good and not any(n64["sessions"].iterdir()))
    # A crash without a recording: the report and the window, with no folder and no option to get a recording back.
    sentence = (r"This session has no recording\. To record the next ones, turn on Record sessions on the Game page of "
                r"the menu\.\n\nA crash report is saved as sloprano64-crash\.txt in this folder:\n{package}")
    report = (no_recovery, r"(?m)^Recording: none\. This session has no recording\.$",
              r"(?m)^Version: Sloprano 64 1\.0\.0 ")
    one("release-crash", [], 0, "false", version=release, status=1, game="frames=1000,crash=9",
        files={f"package/{CRASH}": report}, messages=(r"The game stopped unexpectedly \(\w+ \d+\)\.\n\n" + sentence,))
    one("release-launcher-crash", [], 0, "false", version=release, status=255 if wine else 256 - 11,
        game="frames=1000,killlauncher=9", files={f"package/{CRASH}": report},
        messages=(r"Sloprano 64 stopped unexpectedly \([^)]+\)\.\n\n" + sentence,))
    return results


def windows_end_cases(run):
    """Windows ends the session: the console closes for both roles and the game, or the play role gets the messages of
    a logoff. The journal has every pad that the game got, the save has the game's last block, and there is no crash
    report and no message window. At a logoff the start role stays and writes its log; the console's close ends it at
    once, so the play role can end after it."""
    def case(name, words=(), game=""):
        kind = name.split("-")[1]
        result = run.case(name, words, game=f"frames=1000,saveevery=2,{kind}=9{game}", script=STEADY)
        work = run.args.work / name
        save = work / "roaming/sloprano64/sloprano64-us.eep"
        limit = time.monotonic() + 30
        def rows():
            files = sorted(result["sessions"].glob("*/native-partial.jsonl"))
            return [path.read_text(encoding="utf-8").count("\n") for path in files]
        # The header, the state before the first pad, and one row for each confirmed pad. The game dies with the console
        # before it answers the ninth pad. At a logoff the launcher waits for that answer, with its block of the save.
        pads, saves = (8, 4) if kind == "close" else (9, 5)
        wanted = [] if words else [2 + pads]
        def problem():
            if rows() != wanted:
                return f"journals with {rows()} lines, not {wanted}"
            if not save.is_file() or save.stat().st_size != 2048:
                return f"no whole save {save}"
            blocks = len(set(save.read_bytes()[at:at + 8] for at in range(0, 2048, 8))) - 1
            return None if blocks == saves else f"the save has {blocks} blocks of the game, not {saves}"
        while problem() and time.monotonic() < limit:
            time.sleep(.1)
        if problem():
            print(f"FAIL {name}: status {result['status']}, {problem()}\n  stdout: {result['out'][-1500:]!r}")
            return False
        if kind == "logoff":
            return check(name, result, 255, log=(r"(?m)^Exit status ",))  # -1
        # The start role ended first, so its facts file for a crash report stays. The next starts remove it (crash.h).
        result["files"] = {file: text for file, text in result["files"].items() if not file.endswith(".stop")}
        # The start role has no handler, so Wine's default handler ends it, with status 0 (Windows': 0xC000013A).
        # session_signals.py has the status of the play role at a close.
        return check(name, result, 0)

    def slow_disk(name):
        """Windows ends the launcher about 5 s after it asks. Here 32 rows wait for a disk that takes 0.5 s for each:
        the journal gives up its wait in time for the save (signals::END_WAIT_SECONDS)."""
        result = run.case(name, (), game="frames=1000,saveevery=2,logoff=45", script=STEADY + "journal-delay 500\n")
        # From the logoff (the game's last pad) to the end of the play role: then the start role writes the last line of
        # its log.
        logs = list((run.args.work / name / "local/Sloprano64/logs").glob("*.txt"))
        seconds = max((path.stat().st_mtime for path in logs), default=0) - \
            (run.args.work / name / "children.log.pad").stat().st_mtime
        save = run.args.work / name / "roaming/sloprano64/sloprano64-us.eep"
        blocks = len({save.read_bytes()[at:at + 8] for at in range(0, 2048, 8)}) - 1 if save.is_file() else 0
        rows = [path.read_text(encoding="utf-8").count("\n")
                for path in result["sessions"].glob("*/native-partial.jsonl")]
        print(f"     {name}: {seconds:.1f} s, journals with {rows} lines, {blocks} blocks in the save")
        good = check(name, result, 255)
        # Without the limit of 3 s the journal gets 10 s, about 33 lines. Windows' own limit is 5 s.
        # The block of pad 45 can come too.
        if not 0 < seconds < 5 or len(rows) != 1 or not 10 < rows[0] < 26 or blocks not in (22, 23):
            print(f"FAIL {name}: too slow, or not 11 to 25 lines, or not 22 or 23 blocks")
            return False
        return good

    with wine_window.folder(run.args.work / "wine"):
        return [slow_disk("end-slow-disk")] + [case(name + end, words) for name in ("end-close", "end-logoff")
                for end, words in (("", ()), ("-norecord", ("--no-record",)))] + \
            [case("end-logoff-stray", game=",stray=5")]  # a WM_CLOSE from another program came before the logoff


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--launcher", type=Path, required=True)
    p.add_argument("--game", type=Path, required=True)
    p.add_argument("--presenter", type=Path, required=True)
    p.add_argument("--work", type=Path, required=True)
    p.add_argument("--rom", type=Path, default=os.environ.get("CONKER_TEST_ROM"))
    p.add_argument("--wine", action="store_true")
    p.add_argument("--shim", type=Path, help="Linux: log_full_shim, a full disk for the start log at a chosen line")
    args = p.parse_args()
    here = Path(__file__).resolve()
    args.rom = (args.rom or here.parents[4] / "baserom.us.z64").resolve()
    if not args.rom.is_file():
        print(f"start_play: no ROM at {args.rom}; skipped")
        return 77
    for name in ("launcher", "game", "presenter", "work"):
        setattr(args, name, getattr(args, name).resolve())
    args.runner = None
    if args.wine:
        args.work.mkdir(parents=True, exist_ok=True)
        args.runner = args.work / "runner.exe"
        subprocess.run(["x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-municode",
                        here.parents[3] / "package/starter/test/runner.c", "-o", args.runner], check=True)
    run = Run(args)
    polls = r"Native controller polls=20 nonneutral=0"
    results = [
        # Free play through both roles: the ROM of the package's root, RT64 (the fake game), the start log.
        check("play", run.case("play", ["--frames", "20", "--fast"]), 0,
              out=(polls, r"(?m)^Log: .*logs.[0-9-]+\.txt$"), log=(polls, r"(?m)^Exit status 0$"), roles=["rt64"]),
        # Ordinary play: --message-window reaches the play role, so RT64's failure is a message window, and N64 mode
        # plays (the fake presenter and the fake game). --no-save keeps the test's own save out of it.
        check("message-window", run.case("message-window", ["--no-save"], game="ready=E,frames=20"), 0,
              log=(r"RT64 cannot start \(fake: no Vulkan device\)", r"(?m)^Exit status 0$"),
              messages=(r"RT64 cannot start: fake: no Vulkan device\.\n\nThe game starts in N64 mode after you close "
                        r"this message\.",)),
        # No ROM, and an automatic run: the start role stops before the play role, with no dialog.
        check("no-rom", run.case("no-rom", ["--frames", "5"], rom=False), 1,
              err=(r"needs your own ROM of the US version",), out=(r"(?m)^Log: ",),
              log=(r"(?m)^Exit status 1$",), roles=[]),
        # N64 mode uses no texture pack, and says so for the option.
        check("original-texture-pack", run.case("original-texture-pack",
                                                ["--frames", "20", "--fast", "--original", "--texture-pack", "Colors"]), 0,
              log=(r"Ignored graphics settings: texture pack\. This mode draws", r"(?m)^Exit status 0$")),
        # A usage error of the play role reaches the player through the start role, with play's status.
        check("usage", run.case("usage", ["--frames", "0"]), 2,
              out=(r"--frames must be positive",), log=(r"(?m)^Exit status 2$",), roles=[]),
    ]
    results += record_cases(run, args.wine)
    results += crash_cases(run, args.wine)
    if args.wine:
        results += windows_end_cases(run)
    print(f"start_play: {sum(results)} of {len(results)} cases passed")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
