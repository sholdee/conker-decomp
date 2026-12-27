#!/usr/bin/env python3
"""Start the Windows single .exe under Wine, with no GPU and no display.

    port/toolchain/windows/run.sh port/package/wine_test.py EXE [--keep FOLDER]

Run it in the container of port/toolchain/windows, from the repository, with baserom.us.z64 in its root. The .exe is
copied into two folders whose names hold a space, and letters of two other scripts. The player's data folders get such
a name too. SDL's dummy driver stands in for the display, so the software runs show no window. The RT64 start fails
there and must fall back to N64 mode. Wine is an early warning only: it is not Windows.

Each start goes through port/package/starter/test/runner.c, which gives the .exe the test's LOCALAPPDATA and APPDATA
(Wine sets its own when it starts a program from Linux) and its output. The starts use --console, so that the test
reads the text of the game as the player reads it in a text window. One start without --console checks that the text
then goes only to the log.

The package starts the native launcher sloprano64.exe, with no Python. A recording needs a
controller, and the player's save needs presses. The test variable of the launcher, SLOPRANO64_TEST, names a script
with a scripted controller (launcher/play_script.h), so the package itself records, and its options stay those of a
player. The start program checks its payload and unpacks it again when a file of the runtime folder changes size, so
the test changes no runtime file. It builds other .exe files with single_exe.py instead: one without conker-gpu.dll
and one with a stub of it. They go only into the test's folders. --keep copies the recorded session to a folder, for
a replay on Linux.

The start role passes --replay FOLDER and --no-record to the game, and it exits with -1 after a crash of
the launcher: end_game.exe then ends the launcher with the status of an access violation.

Wine here has no display driver, so it opens no window, and SDL shows no message window either. The test of the message
windows gives the launcher a script with a messages line: the launcher then writes each text to that file and opens no
window. That the window opens is tested only on Windows.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROM = Path("baserom.us.z64").resolve()
READS = 1200  # controller reads of the recorded session, past the first menus
BLANK = b"\xff" * 2048
PATH = "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"  # of each start


def presses(button=(), right=()):
    """Script lines (launcher/play_script.h): button 0 (A) at the reads of button, the stick right at those of right,
    each for 5 reads. A tuple of button holds (button, reads)."""
    return "".join([f"button {b} {read} 5\n" for b, reads in button for read in reads] +
                   [f"axis 0 32767 {read} 5\n" for read in right])


CONTROLLER = "controller Xbox 360 Controller\n"
# The recorded session: the presses of the menus at the start, as the virtual controller "chapter" of Python play did.
CHAPTER = CONTROLLER + presses([(0, (169, 232, 940, 996, 1052, 1180))])
# An ordinary start keeps the player's save, and the options of a test run turn that off. So the script gives the
# controller, and the options stay those of a player. It opens the settings page of the menu, moves one setting to the
# right and leaves the page. The game then writes its settings to the save.
SETTINGS_READS = 2000
SETTINGS_PAD = CONTROLLER + presses([(0, (169, 232, 940, 996, 1052, 1180, 1395)), (1, (1615, 1695))],
                                    (1245, 1305, 1515))
HERE = Path(__file__).resolve().parent
LIVE = HERE.parent / "rt64"
sys.path.insert(0, str(HERE))
import single_exe  # noqa: E402
import windows  # noqa: E402

# What the .bat files of the ZIP did, as options of the .exe.
RUNNER = PROGRAM = None  # port/package/starter/test/runner.c and the .exe to test, set by main
MODES = {"rt64": (), "n64": ("--renderer", "software"), "replay": ("--replay-last",)}


def windows_path(path):
    return f"Z:{path}".replace("/", "\\")


def wine_env(**more):
    """The environment of a start. Only the places of Wine come from the container (toolchain/windows/run.sh). No other
    variable of the caller counts: CONKER_NATIVE, for example, names another game than the packaged one."""
    env = {name: os.environ[name] for name in ("HOME", "WINEPREFIX") if name in os.environ}
    env.update(PATH=PATH, WINEARCH="win64", WINEDEBUG="-all", LC_ALL="C.UTF-8", SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml=", **more)
    return env


def script_env(folder, name, text):
    """wine_env with SLOPRANO64_TEST: the script file goes beside the player's folder, whose name holds a space and
    letters of other scripts."""
    script = folder.parent / f"{name} script é.txt"
    script.write_text(text, encoding="utf-8")
    return wine_env(SLOPRANO64_TEST=windows_path(script))


def start(folder, mode, *options, env=None, exe=None, console=True, shortcut=False, status=False):
    """The status and the text of the .exe in one of its modes, as a player starts it from a text window. The options
    of the mode come last, as in the .bat files, or first, as in a shortcut with a file dropped on it. With status,
    runner.exe writes the whole status of the .exe last (Linux gets only its low 8 bits)."""
    data = folder.parent / "Jörg 日本"
    for name in ("Local", "Roaming"):
        (data / name).mkdir(parents=True, exist_ok=True)
    program = folder / (exe or PROGRAM).name  # the .exe files of the test are in the player's folder
    words = [*MODES[mode], *options] if shortcut else [*options, *MODES[mode]]
    line = subprocess.list2cmdline([windows_path(program), *(["--console"] if console else []), *words])
    run = subprocess.run(["wine", RUNNER, f"LOCALAPPDATA={windows_path(data / 'Local')}",
                          f"APPDATA={windows_path(data / 'Roaming')}", *(["RUNNER_STATUS=1"] if status else []), line],
                         cwd="/tmp", env=env or wine_env(), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, timeout=900)
    text = "\n".join(line for line in run.stdout.decode("utf-8", "replace").replace("\r", "").split("\n")
                     if ":fixme:" not in line)
    return run.returncode, text, data / "Local/Sloprano64", mode


def expect(case, result, status, *texts):
    """The status and the texts. N64 mode must start without a try of RT64."""
    code, text, _, mode = result
    texts += () if "no ROM" in case else (r"Log: .*Jörg 日本\\Local",)
    rt64 = mode == "n64" and "RT64 cannot start" in text
    if (code != 0) != (status != 0) or any(not re.search(t, text) for t in texts) or rt64:
        sys.exit(f"wine_test: {case}: status {code}\n{text[-4000:]}")
    print(f"wine_test: {case}: passed", flush=True)
    return result


def build_runner(work):
    runner = work / "runner.exe"
    subprocess.run(["x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-municode", HERE / "starter/test/runner.c", "-o",
                    runner], check=True)
    return runner


def variant(program, work, name, change=None, files=None):
    """Another .exe with the payload of program: change is (file, old text, new text), files replaces files (None
    removes one)."""
    payload = dict(single_exe.read_payload(single_exe.read_resource(program.read_bytes())))
    for inside, content in (files or {}).items():
        if content is None:
            del payload[inside]
        else:
            payload[inside] = content
    if change:
        inside, old, new = change
        text = payload[inside].decode("utf-8")
        if text.count(old) != 1:
            sys.exit(f"wine_test: {inside} does not hold {old!r} once")
        payload[inside] = text.replace(old, new, 1).encode("utf-8")
    version = re.match(r"Sloprano 64 (\d+\.\d+\.\d+) ", payload["version.txt"].decode())[1]
    out = work / f"{name}.exe"
    single_exe.build(sorted(payload.items()), version, out, work / f"build-{name}")
    shutil.rmtree(work / f"build-{name}")
    return out


def is_test_package(program):
    """NOTICE.txt says it (windows.py writes it from release.ini). The launcher asks version.txt instead, so a text of
    version.txt that it does not know fails here."""
    payload = single_exe.read_payload(single_exe.read_resource(program.read_bytes()))
    return windows.TEST_LINE in dict(payload)["licenses/NOTICE.txt"].decode("utf-8").splitlines()


def build_stub(work):
    """The stub of conker-gpu.dll. It writes the options that reach it. interface.cmake makes the same hash."""
    both = "".join(hashlib.sha256((LIVE / name).read_bytes()).hexdigest() for name in ("inproc.h", "side_list.h"))
    stub = work / "stub-gpu.dll"
    subprocess.run(["x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-static", "-shared", "-DPORT_64BIT=1",
                    f"-I{LIVE.parent}/include", LIVE / "conker/test/stub_gpu.c", LIVE / "gpu.def", "-o", stub,
                    f'-DCONKER_GPU_INTERFACE="{hashlib.sha256(both.encode()).hexdigest()}"'], check=True)
    return stub


def build_end_game(work):
    end_game = work / "end_game.exe"
    subprocess.run(["x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-static", HERE / "end_game.c", "-o", end_game],
                   check=True)
    return end_game


def ended_start(end_game, words, folder, mode, *options, **more):
    """start, while end_game.exe WORDS ends the game: the result of the start and the text of end_game.exe."""
    ender = subprocess.Popen(["wine", end_game, *words], cwd="/tmp", env=more.get("env") or wine_env(),
                             stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        result = start(folder, mode, *options, **more)
    finally:
        try:
            ended = ender.communicate(timeout=60)[0].decode(errors="replace")
        except subprocess.TimeoutExpired:
            ender.kill()
            ended = ender.communicate()[0].decode(errors="replace")
    return result, ended


def check_logs(name, base, count, failed=0):
    """Each start has a log of the launcher's start role. The start program writes its own log only for its errors."""
    logs = [log for log in (base / "logs").iterdir() if not log.name.startswith("starter-")]
    passed = sum("Exit status 0" in log.read_text(errors="replace") for log in logs)
    if len(logs) != count or passed != count - failed or len(list((base / "logs").glob("starter-*"))):
        sys.exit(f"wine_test: {name}: wrong logs {sorted((base / 'logs').iterdir())}")


def check_quiet(name, folder, base):
    """Without --console the text of the game goes only to the log."""
    before = set((base / "logs").iterdir())
    code, text, _, _ = start(folder, "n64", "--frames", "60", "--fast", console=False)
    log, = set((base / "logs").iterdir()) - before
    logged = log.read_text(encoding="utf-8", errors="replace")
    if code != 0 or "Native controller polls" in text or not re.search("Native controller polls=[1-9]", logged):
        sys.exit(f"wine_test: {name}: a start without --console: status {code}, output {text[-2000:]!r}")
    print(f"wine_test: {name}: without --console the text goes only to the log: passed", flush=True)


def check_messages(name, folder, base, end_game):
    """An ordinary start with a damaged save. RT64 cannot start, and the game stops later. The player reads each reason.

    end_game.exe ends the game with status 3, as a crash would. The test then removes the files of the save.
    """
    shown = folder.parent / "messages.txt"
    save = base.parents[1] / "Roaming/sloprano64/sloprano64-us.eep"
    save.parent.mkdir(parents=True, exist_ok=True)
    save.write_bytes(b"damaged")
    save.with_name(save.name + ".bak").write_bytes(BLANK)
    # The file of the texts is in the player's folder too: its path holds a space and letters of other scripts.
    env = script_env(folder, "messages", f"messages {windows_path(shown)}  # the rest of the line, blanks too\n")
    result, ended = ended_start(end_game, ["conker.exe", "300"], folder, "rt64", env=env)
    case = f"{name}: a damaged save, RT64 cannot start, the game stops"
    expect(case, result, 1, r"RT64 cannot start \(.*\)\..* Starting in N64 mode")
    texts = shown.read_text(encoding="utf-8").split("\n\f\n")[:-1] if shown.exists() else []
    damaged = [path.name for path in save.parent.glob(save.name + ".damaged-*")]
    wanted = (r"Your save was damaged\. The game starts with the older copy\. .*The damaged file is now "
              r"sloprano64-us\.eep\.damaged-\d{8}-\d{6} in .*\\Jörg 日本\\Roaming\\sloprano64\.",
              r"RT64 cannot start: .+\.\n\nThe game starts in N64 mode after you close this message\.",
              r"The game stopped unexpectedly \(status 3\)\..*")
    if ("ended with status 3" not in ended or len(damaged) != 1 or len(texts) != 3 or
            any(not re.fullmatch(pattern, text, re.DOTALL) for pattern, text in zip(wanted, texts)) or
            any("\\runtime\\" in text for text in texts)):
        sys.exit(f"wine_test: {case}: wrong message windows {texts} {damaged}\n{ended}")
    for path in save.parent.glob(save.name + "*"):
        path.unlink()
    shown.unlink()
    print(f"wine_test: {case}: the three message windows have the reasons", flush=True)


def check_save(name, folder, base):
    """Two ordinary starts. The second one must load the save of the first one and change it again."""
    file = base.parents[1] / "Roaming/sloprano64/sloprano64-us.eep"
    env = script_env(folder, "settings", SETTINGS_PAD)
    images = [BLANK]
    for number in 1, 2:
        before = set((base / "play-sessions").iterdir())
        expect(f"{name}: ordinary start {number} with the player's save", start(
            folder, "n64", "--stop-after-pads", str(SETTINGS_READS), env=env), 0,
            r"Save: .*Jörg 日本.Roaming.sloprano64.sloprano64-us\.eep", f"Recorded {SETTINGS_READS} samples")
        session, = set((base / "play-sessions").iterdir()) - before
        first, last = ((session / end).read_bytes() for end in ("start.eep", "final.eep"))
        if first != images[-1] or last in images or file.read_bytes() != last:
            sys.exit(f"wine_test: {name}: start {number} did not load the last save, or did not change and keep it")
        images.append(last)
    if file.with_name(file.name + ".bak").read_bytes() != images[1]:
        sys.exit(f"wine_test: {name}: the older copy is not the save that start 2 found")
    expect(f"{name}: the replay of start 2", start(
        folder, "replay", "--fast", "--renderer", "software", env=env), 0,
        f"Replay matched all {SETTINGS_READS} samples, endpoint and final EEPROM")
    if file.read_bytes() != images[2]:
        sys.exit(f"wine_test: {name}: the replay changed the player's save")
    print(f"wine_test: {name}: start 2 loaded the save of start 1, and the replay left it alone", flush=True)


def check_passthrough(name, folder, base, session, end_game):
    """The start role passes --replay FOLDER and --no-record to the game. The replay is of the recording of
    the chapter, not of the last session (check_save made later ones), so --replay-last cannot pass it. The same
    ordinary play with a controller records by default in a test package and not in a release, with and
    without a settings file. The row Record sessions and --no-record change that. Play without a recording has no end
    of its own (--stop-after-pads needs a recording), so end_game.exe ends each of these starts."""
    chapter = script_env(folder, "chapter", CHAPTER)
    expect(f"{name}: --replay FOLDER", start(
        folder, "rt64", "--fast", "--renderer", "software", "--replay", windows_path(session), env=chapter), 0,
        f"Replay matched all {READS} samples, endpoint and final EEPROM")
    shown = folder.parent / "no-record messages.txt"
    pad = script_env(folder, "no-record", f"{CONTROLLER}messages {windows_path(shown)}\n")
    sessions = base / "play-sessions"
    settings = base.parents[1] / "Roaming/sloprano64/settings.ini"
    default = is_test_package(PROGRAM)
    kind = "a test package" if default else "a release"
    row = f"[menu]\nrecord_sessions = {str(not default).lower()}\n"
    for what, text, options, records in ((f"{kind} without settings.ini", None, (), default),
                                         (f"{kind} with settings.ini", "[audio]\nvolume = 50\n", (), default),
                                         (f"{kind} with Record sessions {'off' if default else 'on'}", row, (),
                                          not default),
                                         ("with --no-record", None, ("--no-record",), False)):
        case = f"{name}: ordinary play, {what}"
        settings.unlink(missing_ok=True)
        if text is not None:
            settings.write_text(text, encoding="utf-8")
        before = set(sessions.iterdir())
        result, ended = ended_start(end_game, ["conker.exe", "300"], folder, "n64", "--fast", *options, env=pad)
        _, text, _, _ = expect(case, result, 1, "Controller 1: Xbox 360 Controller")
        made = set(sessions.iterdir()) - before
        if ("ended with status 3" not in ended or len(made) != records or
                ("Recording this session" in text) != records):
            sys.exit(f"wine_test: {case}: new sessions {sorted(path.name for path in made)}\n{text[-2000:]}\n{ended}")
        print(f"wine_test: {case}: {'one new session' if made else 'no new session'}", flush=True)
        settings.unlink(missing_ok=True)
    shown.unlink(missing_ok=True)


def check_crash(name, folder, base, end_game):
    """After a crash of the launcher (the play role), the start role exits with -1, as start.py did under
    Python 3.12, whose sys.exit cannot give a status that does not fit 32 bits. Its log keeps the real status.
    end_game.exe ends the parent of conker.exe, the play role, with 0xC0000005, the status of an access violation, and
    then the game. The start has --frames, so it makes no session and does not touch the player's save."""
    before = set((base / "logs").iterdir())
    (code, text, _, _), ended = ended_start(end_game, ["conker.exe", "300", "--parent", "3221225477"], folder, "n64",
                                            "--frames", "3600", status=True)
    case = f"{name}: a crash of the launcher"
    logs = set((base / "logs").iterdir()) - before
    logged = [log.read_text(encoding="utf-8", errors="replace") for log in logs]
    if ("the parent of conker.exe ended with status 3221225477" not in ended or code != 255 or
            not re.search(r"^runner: exit status 4294967295$", text, re.MULTILINE) or len(logged) != 1 or
            "Exit status 3221225477" not in logged[0]):
        sys.exit(f"wine_test: {case}: status {code}, logs {len(logged)}\n{text[-4000:]}\n{ended}\n"
                 f"{logged[0][-2000:] if logged else ''}")
    print(f"wine_test: {case}: the start role exits with -1, and its log keeps 3221225477", flush=True)


def check_runtime(name, base, program):
    """One runtime folder of the .exe that played last, with its complete.txt, and no temporary folder."""
    digest = hashlib.sha256(single_exe.read_resource(program.read_bytes())).hexdigest()
    folders = sorted(path.name for path in (base / "runtime").iterdir())
    if len(folders) != 1 or not folders[0].endswith(f"-{digest[:12]}") or \
            (base / "runtime" / folders[0] / "complete.txt").read_bytes() != f"{digest}\r\n".encode():
        sys.exit(f"wine_test: {name}: the runtime folders are {folders}")
    print(f"wine_test: {name}: one runtime folder, {folders[0]}", flush=True)


def main(program, keep):
    global RUNNER, PROGRAM
    PROGRAM = program
    with tempfile.TemporaryDirectory() as work:
        work = Path(work)
        stub, end_game, RUNNER = build_stub(work), build_end_game(work), build_runner(work)
        # The other .exe files of the test. Their payload differs, so each has its own runtime folder.
        no_dll = variant(program, work, "no-dll", files={"conker-gpu.dll": None})
        stubbed = variant(program, work, "stub", files={"conker-gpu.dll": stub.read_bytes()})
        for name in "My Games", "Spiele Ünï 日本":
            top = work / name
            folder = top / "Sloprano64"
            folder.mkdir(parents=True)
            # The other .exe files stand beside the tested one, so that SLOPRANO64_FOLDER is the same folder.
            for exe in program, no_dll, stubbed:
                shutil.copy(exe, folder / exe.name)
            expect(f"{name}: no ROM", start(folder, "rt64"), 1, "needs your own ROM of the US version")
            # As Windows starts a program with a file dropped on it. The folder holds no ROM yet.
            dropped = top / "dropped ROM é/my ROM.z64"
            dropped.parent.mkdir()
            os.symlink(ROM, dropped)
            expect(f"{name}: a ROM dropped on the .exe", start(
                folder, "n64", windows_path(dropped), "--frames", "60", "--fast"), 0,
                "Native controller polls=[1-9]")
            # The presenter keeps the path of a dropped ROM in settings.ini, letters of other scripts included. The
            # file of a new player gets nothing else, so a later release can change a default.
            settings = top / "Jörg 日本/Roaming/sloprano64/settings.ini"
            kept = settings.read_text(encoding="utf-8") if settings.exists() else ""
            if kept != f"[rom]\npath = {windows_path(dropped)}\n":
                sys.exit(f"wine_test: {name}: the dropped ROM is not kept in settings.ini:\n{kept}")
            expect(f"{name}: the kept ROM starts the game", start(
                folder, "n64", "--frames", "60", "--fast"), 0, "Native controller polls=[1-9]")
            # A shortcut to the .exe with --renderer software: Windows puts the dropped file after its options.
            other = dropped.with_name("shortcut ROM.Z64")
            os.symlink(ROM, other)
            expect(f"{name}: a ROM dropped on a shortcut with options", start(
                folder, "n64", "--frames", "60", "--fast", windows_path(other), shortcut=True), 0,
                "Native controller polls=[1-9]")
            kept = settings.read_text(encoding="utf-8")
            if kept != f"[rom]\npath = {windows_path(other)}\n":
                sys.exit(f"wine_test: {name}: the ROM dropped on the shortcut is not kept in settings.ini:\n{kept}")
            # A kept ROM that is gone: the dialog asks (Wine has no display, so it ends as a cancel).
            other.rename(dropped.with_name("moved.z64"))
            expect(f"{name}: no ROM after the kept one is gone", start(folder, "rt64"), 1,
                   "needs your own ROM of the US version")
            (folder / "wrong.z64").write_bytes(b"not a ROM")
            os.symlink(ROM, folder / "my own ROM é.z64")
            expect(f"{name}: RT64 cannot start, N64 mode plays",
                   start(folder, "rt64", "--frames", "120", "--fast"), 0,
                   r"RT64 cannot start \(.*\)\..* Starting in N64 mode", "Native controller polls=[1-9]")
            base = top / "Jörg 日本/Local/Sloprano64"
            check_runtime(name, base, program)
            check_quiet(name, folder, base)
            expect(f"{name}: the DLL is missing", start(folder, "rt64", "--frames", "120", "--fast", exe=no_dll), 0,
                   "cannot load conker-gpu.dll", r"RT64 cannot start \(.*\)\..* Starting in N64 mode",
                   "Native controller polls=[1-9]")
            # A new player has no settings file: interpolation is on by default at 60 frames per second, widescreen
            # off (ADR 0023, step 7). The stub prints the rate last. The file of the kept ROM goes, and
            # the ROM next to the .exe starts the game.
            settings.unlink()
            expect(f"{name}: the defaults reach the game",
                   start(folder, "rt64", "--frames", "60", "--fast", exe=stubbed), 0, r"stub: start 0 1 0 0:0 60\b")
            if settings.exists():
                sys.exit(f"wine_test: {name}: a ROM next to the .exe was kept in settings.ini")
            for saved, options in ("false", "0 0 0:0 0"), ("true", "1 1 0:0 60"):
                settings.write_text(f"[video]\nrenderer = rt64\nframe_interpolation = {saved}\nwidescreen = {saved}\n")
                expect(f"{name}: the saved value {saved} reaches the game",
                       start(folder, "rt64", "--frames", "60", "--fast", exe=stubbed), 0, rf"stub: start 0 {options}\b")
            settings.unlink()
            expect(f"{name}: N64 mode with the pacing line", start(folder, "n64", "--frames", "300", "--trace"), 0,
                   r"Pacing: \d+ fields in ", "Native controller polls=[1-9]")
            check_messages(name, folder, base, end_game)
            logs = 13  # each start has a log, also one without a ROM
            session = base / "play-sessions/recorded"
            session.parent.mkdir(parents=True, exist_ok=True)
            chapter = script_env(folder, "chapter", CHAPTER)
            expect(f"{name}: a recording", start(
                folder, "n64", "--fast", "--stop-after-pads", str(READS), "--record", windows_path(session),
                env=chapter), 0, f"Recorded {READS} samples")
            expect(f"{name}: its replay", start(folder, "replay", "--fast", "--renderer", "software", env=chapter),
                   0, f"Replay matched all {READS} samples, endpoint and final EEPROM")
            if keep:
                shutil.copytree(session, keep, dirs_exist_ok=True)
            check_save(name, folder, base)
            check_passthrough(name, folder, base, session, end_game)
            check_crash(name, folder, base, end_game)
            # Failed: the two starts with no ROM, the damaged save, the four ended by end_game in check_passthrough
            # and the crash.
            check_logs(name, base, logs + 11, failed=8)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("program", type=Path)
    ap.add_argument("--keep", type=Path)
    args = ap.parse_args()
    main(args.program.resolve(), args.keep)
