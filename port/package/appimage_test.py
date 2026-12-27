#!/usr/bin/env python3
"""Smoke runs of the Linux AppImage, with no display, no sound, no network and no GPU.

    port/package/appimage_test.py APPIMAGE --rom ROM --work DIR [--appdir APPDIR] [--where SYSTEM ...]

SYSTEM: ubuntu-22.04 and debian-12, the oldest systems of v1 (port/package/release/targets.sh), fedora-44, a new one,
and host, this machine. Without --where: the three container systems. The images are pinned by digest, with GTK 3 from
the distribution (the presenter and libconker-gpu.so need it), so building them once needs the network. The containers
have no FUSE: there the AppImage runs with --appimage-extract-and-run, and one case reads the message without it. On
the host it runs through FUSE, only in N64 mode, and without the cases that end a game.

Each system gets a new folder in DIR. The test deletes it if all cases of the system pass, and deletes nothing else in
DIR. DIR must be on the file system of ROM: the ROM is hard-linked into DIR and never copied into an image. The
AppImage is in a folder whose name holds a space and letters of other scripts, and so are the player's folders (HOME
and XDG).
The runs have no DISPLAY and no WAYLAND_DISPLAY, SDL's offscreen and dummy drivers, their own XDG_RUNTIME_DIR, and a
fake zenity first on PATH: a case fails if something calls it. A recording needs a controller, so SLOPRANO64_TEST
names a script with a controller (launcher/play_script.h), as wine_test.py does. That script also takes the place of
the message windows. No case here opens a real window.

If other test runs use the computer at the same time, set CONKER_GATE_TOOLS to a folder of your own. It holds a program
games.sh that prints the number of running games. A case then starts a game only while that number is not above
CONKER_MOST_GAMES (default 13) and the folder has no file GATE-WAITING or GATE-PRIORITY. Without the variable nothing
waits. The cases that end a game look for it only inside their container.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import resource
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import windows  # noqa: E402
from wine_test import BLANK, CHAPTER, CONTROLLER, READS, SETTINGS_PAD, SETTINGS_READS  # noqa: E402

GATE = os.environ.get("CONKER_GATE_TOOLS")  # optional: the folder of games.sh and the wait files (see above)
PATH = "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"  # of each start, after the stand-in programs
MOST = int(os.environ.get("CONKER_MOST_GAMES", 13))  # the most running games at which one more can start
NOTICE = "usr/share/licenses/sloprano64/NOTICE.txt"
FOLDER, PLAYER = "Spiele Ünï 日本", "Jörg 日本"
SOFTWARE = ("--renderer", "software")
SHORT = (*SOFTWARE, "--frames", "60", "--fast")
NO_ROM = "needs your own ROM of the US version"
POLLS = "Native controller polls=[1-9]"
RT64_STOPS = r"RT64 cannot start \(.*\)\..* Starting in N64 mode"
FEDORA = "registry.fedoraproject.org/fedora@sha256:23a0001475967342b90a8325b28079100214066ce55d9d2b74b026c134d9566a"
APT = ("RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends libgtk-3-0 "
       "&& rm -rf /var/lib/apt/lists/*\n")
DNF = "RUN dnf install -y --setopt=install_weak_deps=False gtk3 && dnf clean all\n"
# Starts the words after the first, waits until the program conker runs, and ends it after that many seconds as a
# crash would: the game's own handler takes the first signal, writes its lines and restores the default action, and the
# second one ends the game. It looks for the program in /proc, so it runs only in a container of its own.
END_GAME = r'''
wait=$1; shift
"$@" & start=$!
found=
for try in $(seq 600); do
    for exe in /proc/[0-9]*/exe; do
        case $(readlink "$exe" 2>/dev/null) in */sloprano64/conker) found=${exe%/exe}; found=${found#/proc/};; esac
    done
    [ -z "$found" ] || break
    sleep 0.1
done
[ -n "$found" ] && sleep "$wait" && kill -SEGV "$found" && sleep 1 && kill -SEGV "$found" && echo "test: ended conker"
wait "$start"
'''
LDD = r'''
bad=0
for f in $(find . -type f); do
    head -c4 "$f" | grep -q ELF || continue
    if text=$(ldd -r "$f" 2>&1) && ! echo "$text" | grep -qE "not found|undefined symbol"; then
        echo "PASS $f"
    else
        echo "$text"; echo "FAIL $f"; bad=1
    fi
done
exit $bad
'''


def systems():
    found = dict(re.findall(r"\[([\w.-]+)\]=(\S+)", (HERE / "release/targets.sh").read_text()))
    return {**{name: f"FROM {digest}\n{APT}" for name, digest in found.items()}, "fedora-44": f"FROM {FEDORA}\n{DNF}"}


def wait_for_game_slot():
    if not GATE:
        return
    gate = Path(GATE)
    if not (gate / "games.sh").is_file():
        raise SystemExit(f"appimage_test: CONKER_GATE_TOOLS names {gate}, which has no program games.sh")
    while any((gate / flag).exists() for flag in ("GATE-WAITING", "GATE-PRIORITY")) or int(subprocess.run(
            [gate / "games.sh"], capture_output=True, text=True, check=True).stdout) > MOST:
        time.sleep(20)


def quiet():
    os.nice(10)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def output_of(command, timeout, **more):
    """(status, output) of a command. After timeout seconds it ends with all programs that it started, status -1."""
    run = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           start_new_session=True, preexec_fn=quiet, **more)
    try:
        text = run.communicate(timeout=timeout)[0].decode(errors="replace")
        return run.returncode, text
    except BaseException as error:
        for number in signal.SIGTERM, signal.SIGKILL:
            try:
                os.killpg(run.pid, number)
                time.sleep(2)
            except ProcessLookupError:
                break
        text = run.communicate()[0].decode(errors="replace")
        if not isinstance(error, subprocess.TimeoutExpired):
            raise
        return -1, text + "\n(timeout)"


def compare(first, second):
    """The differences of two folders: names, the bytes and modes of files, the targets of links."""
    def tree(folder):
        out = {}
        for path in folder.rglob("*"):
            name = path.relative_to(folder).as_posix()
            if path.is_symlink():
                out[name] = ("link", os.readlink(path))
            elif path.is_file():
                out[name] = ("file", path.stat().st_mode & 0o777, hashlib.sha256(path.read_bytes()).hexdigest())
        return out
    a, b = tree(first), tree(second)
    return [f"{name}: {a.get(name)} != {b.get(name)}" for name in sorted(set(a) | set(b)) if a.get(name) != b.get(name)]


class System:
    """One system. The programs see the folder self.work, a new one in the folder work, as self.top."""

    def __init__(self, where, work, appimage, rom, appdir):
        work.mkdir(parents=True, exist_ok=True)
        self.where, self.appdir, self.rom = where, appdir, rom
        self.work = Path(tempfile.mkdtemp(prefix=f"{where}-", dir=work))
        self.top = self.work
        self.game, self.player = self.work / FOLDER, self.work / PLAYER
        self.game.mkdir()
        self.appimage = self.game / appimage.name
        shutil.copyfile(appimage, self.appimage)
        self.appimage.chmod(0o755)
        self.called = self.work / "zenity-called"
        (self.work / "fakebin").mkdir()
        zenity = self.work / "fakebin/zenity"
        zenity.write_text('#!/bin/sh\necho "$@" >> "${0%/*}/../zenity-called"\nexit 1\n')
        zenity.chmod(0o755)
        for folder in ("home", "config", "data", "state", "cache"):
            (self.player / folder).mkdir(parents=True)
        for folder, mode in ("run", 0o700), ("tmp", 0o755):
            (self.work / folder).mkdir()
            (self.work / folder).chmod(mode)
        self.settings = self.player / "config/sloprano64/settings.ini"
        self.save = self.player / "data/sloprano64/sloprano64-us.eep"
        self.sessions = self.player / "data/sloprano64/play-sessions"
        self.logs = self.player / "state/sloprano64/logs"
        self.results = []
        self.starts, self.ended = 0, 0  # the starts of the launcher so far, and the second of the last end

    def seen(self, path):
        """The path as the programs see it."""
        return str(self.top / Path(path).relative_to(self.work))

    def env(self):
        player = self.seen(self.player)
        return {"HOME": f"{player}/home", "XDG_CONFIG_HOME": f"{player}/config", "XDG_DATA_HOME": f"{player}/data",
                "XDG_STATE_HOME": f"{player}/state", "XDG_CACHE_HOME": f"{player}/cache",
                "XDG_RUNTIME_DIR": self.seen(self.work / "run"), "TMPDIR": self.seen(self.work / "tmp"),
                "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "LC_ALL": "C.UTF-8"}

    def script(self, name, text):
        """The variable that names a test script. Its path holds a space and letters of other scripts too."""
        path = self.player / f"{name} script.txt"
        path.write_text(text, encoding="utf-8")
        return {"SLOPRANO64_TEST": self.seen(path)}

    def report(self, name, problems, status=None, text=""):
        line = f"appimage_test: {self.where}: {name}: " + ("PASS" if not problems else "FAIL " + "; ".join(problems))
        self.results.append(line)
        print(line + (f"\n    status {status}: " + " | ".join(text.strip().splitlines()[-3:])[:400]
                      if status is not None else ""), flush=True)
        with open(self.work / "output.txt", "a", encoding="utf-8") as out:
            out.write(f"===== {line}\nstatus {status}\n{text}\n")

    def case(self, name, result, status, *patterns, absent=(), more=list):
        """status: 0, or 1 for each other status. more() gives further problems, after the run."""
        code, text = result
        # 124 and 125 are a timeout and an error of podman, 137 the end by a kill: never the status of a good case.
        problems = [f"status {code}"] if (code != 0) != (status != 0) or code < 0 or code in (124, 125, 137) else []
        problems += [f"no match for {p!r}" for p in patterns if not re.search(p, text, re.M)]
        problems += [f"has {p!r}" for p in absent if re.search(p, text, re.M)]
        problems += more()
        if self.called.exists():
            problems.append("zenity was called: " + self.called.read_text().strip())
            self.called.unlink()
        self.report(name, problems, code, text)

    def app(self, *options):
        return [self.seen(self.appimage), *self.EXTRACT, *options]

    def count(self, starts):
        """Before a run with so many starts of the launcher. The name of a log is the second and the process id. The
        ids begin again in each container, so a start in the second of the last one would take its log."""
        self.starts += starts
        while int(time.time()) == self.ended:
            time.sleep(0.05)

    def output_of(self, *words, **more):
        try:
            return output_of(*words, **more)
        finally:
            self.ended = int(time.time())

    def start(self, *options, **more):
        """A start of the AppImage that can start a game."""
        return self.run(self.app(*options), True, **more)

    def session_names(self):
        return set(self.sessions.iterdir()) if self.sessions.is_dir() else set()

    def new_sessions(self, before):
        return sorted(self.session_names() - before)

    def sessions_are(self, before, one):
        made = len(self.new_sessions(before))
        return [] if made == one else [f"{made} new sessions, not {int(one)}"]

    def rom_cases(self):
        self.case("no ROM", self.run(self.app(), False), 1, NO_ROM)
        rom = self.work / "ROMs é/my ROM.z64"
        rom.parent.mkdir()
        os.link(self.rom, rom)
        kept = f"[rom]\npath = {self.seen(rom)}\n"

        def settings():
            text = self.settings.read_text(encoding="utf-8") if self.settings.exists() else None
            return [] if text == kept else [f"settings.ini holds {text!r}"]
        self.case("a ROM as an option", self.start(self.seen(rom), *SHORT), 0, POLLS, more=settings)
        self.case("the kept ROM starts the game", self.start(*SHORT), 0, POLLS)
        rom.unlink()
        self.case("no ROM after the kept one is gone", self.run(self.app(), False), 1, NO_ROM)
        self.settings.unlink(missing_ok=True)
        (self.game / "wrong.z64").write_bytes(b"not a ROM")
        os.link(self.rom, self.game / "my own ROM é.z64")
        self.case("the ROM beside the AppImage, in the C locale", self.start(*SHORT, LC_ALL="C"), 0, POLLS)

    def play_cases(self):
        self.case("N64 mode in real time with the pacing line", self.start(*SOFTWARE, "--frames", "300", "--trace"), 0,
                  r"Pacing: \d+ fields in ", POLLS)
        chapter = self.script("chapter", CHAPTER)
        before = self.session_names()
        self.case("a recording", self.start(*SOFTWARE, "--fast", "--no-save", "--stop-after-pads", str(READS),
                                            **chapter), 0, f"Recorded {READS} samples",
                  more=lambda: [] if len(self.new_sessions(before)) == 1 else ["not one new session"])
        recorded = self.new_sessions(before)
        matched = "Replay matched all {} samples, endpoint and final EEPROM"
        self.case("its replay with --replay-last", self.start(*SOFTWARE, "--fast", "--replay-last"), 0,
                  matched.format(READS))
        images = [BLANK]
        pad = self.script("settings", SETTINGS_PAD)
        for number in 1, 2:
            old = self.session_names()

            def saved(old=old):
                session = self.new_sessions(old)
                if len(session) != 1:
                    return [f"{len(session)} new sessions"]
                first, last = ((session[0] / end).read_bytes() for end in ("start.eep", "final.eep"))
                wrong = first != images[-1] or last in images or self.save.read_bytes() != last
                images.append(last)
                return ["it did not load the last save, or did not change and keep it"] if wrong else []
            self.case(f"ordinary start {number} with the player's save", self.start(
                *SOFTWARE, "--stop-after-pads", str(SETTINGS_READS), **pad), 0,
                r"Save: .*" + PLAYER + "/data/sloprano64/sloprano64-us.eep", f"Recorded {SETTINGS_READS} samples",
                more=saved)
        if recorded:
            self.case("--replay FOLDER, and the player's save stays", self.start(
                *SOFTWARE, "--fast", "--replay", self.seen(recorded[0])), 0, matched.format(READS),
                more=lambda: [] if self.save.read_bytes() == images[-1] else ["the replay changed the save"])

    def unpacked_cases(self):
        self.case("--appimage-extract", self.run([self.seen(self.appimage), "--appimage-extract"], False, starts=0), 0)
        unpacked = self.game / "squashfs-root"
        if self.appdir:
            differ = compare(self.appdir, unpacked)
            self.report("the unpacked AppImage equals the checked AppDir (names, bytes, modes, links)", differ[:10])
        # AppRun without the runtime: the folder of the unpacked AppImage takes the place of the AppImage's folder.
        os.link(self.rom, unpacked / "own.z64")
        self.case("AppRun of the unpacked AppImage, with the variables of another AppImage",
                  self.run([self.seen(unpacked / "AppRun"), *SHORT], True, APPIMAGE="/opt/Files.AppImage",
                           APPDIR="/tmp/.mount_Files"), 0, POLLS, absent=(NO_ROM,))
        (unpacked / "own.z64").unlink()

    def left_cases(self):
        """What the runs left on the disk."""
        logs = [log.read_text(errors="replace") for log in self.logs.glob("[0-9]*.txt")] if self.logs.is_dir() else []
        whole = sum("Exit status " in log for log in logs)
        self.report(f"each start has a log with its exit status ({self.starts} starts)", [] if len(
            logs) == whole == self.starts else [f"{len(logs)} logs, {whole} with an exit status"])
        home = [p.relative_to(self.player).as_posix() for p in (self.player / "home").rglob("*") if p.is_file()]
        self.report("no file in HOME", [f"{home[:10]}"] if home else [])
        left = [p.name for p in (self.work / "tmp").iterdir()]
        self.report("nothing left in the temporary folder", [f"{left[:10]}"] if left else [])

    def all(self):
        self.rom_cases()
        self.play_cases()
        self.unpacked_cases()
        self.left_cases()


# All starts of one AppImage use the same unpacked folder (runtime-source/extracted-folder.patch). Six starts begin
# while the first of them unpacks, 20 times, with different times between them. Without the lock of the patch, about
# half of the rounds have a start that fails with "Text file busy".
UNPACKING = r'''
for round in $(seq 20); do
    for i in 1 2 3 4 5 6; do
        { "$1" --appimage-extract-and-run --help > "$TMPDIR/out$i" 2>&1 && echo "good" >> "$TMPDIR/out$i"; } &
        sleep 0.0$((round % 5 + 1))
    done
    wait
    good=0
    for i in 1 2 3 4 5 6; do
        grep -q "^usage: " "$TMPDIR/out$i" && [ "$(tail -n 1 "$TMPDIR/out$i")" = good ] && good=$((good + 1)) \
            || cat "$TMPDIR/out$i"
    done
    echo "$good"
    rm "$TMPDIR"/out?
done > "$TMPDIR/all"
echo "test: $(grep -cx 6 "$TMPDIR/all") rounds with six good starts"
grep -vx 6 "$TMPDIR/all"
rm "$TMPDIR/all"
'''
# What a start leaves if it ends in the middle of the unpacking: the folder holds files with the right size and wrong
# bytes, and no mark at the end of the unpacking. First nobody uses this folder. Then another process has a shared lock
# on it, as a start that got its lock when the first one died: a new start must wait, and the folder must stay as it is
# until the lock is free. At the end a link to another folder has the name of the folder.
UNFINISHED = r'''
rest() {
    NO_CLEANUP=1 "$1" --appimage-extract-and-run --help > /dev/null 2>&1
    set -- "$TMPDIR"/appimage_extracted_*
    rm -f "$1/.unpacked"
    for f in AppRun usr/lib/sloprano64/sloprano64; do
        size=$(stat -c %s "$1/$f") && rm "$1/$f" && head -c "$size" /dev/zero > "$1/$f" && chmod 755 "$1/$f"
    done
    folder=$1
}
good() { "$1" --appimage-extract-and-run --help > "$TMPDIR/out" 2>&1 && grep -q "^usage: " "$TMPDIR/out"; }
rest "$1"
good "$1" && echo "test: good start with the rest of a killed start" || cat "$TMPDIR/out"
rest "$1"
# state: the folder itself, and each file in it with its bytes.
state() { stat -c %i "$folder" && find "$folder" -type f -exec cksum {} + | sort; }
until_true() {
    for try in $(seq 200); do "$@" && return; sleep 0.05; done
    echo "test: no end of the wait for: $*"; false
}
# The start tries to get the lock again and again, and sleeps between two tries. It sleeps nowhere else.
waits() { grep -q nanosleep "/proc/$start/wchan" 2>/dev/null; }
flock -s "$folder" sh -c 'touch "$1/held"; while [ ! -e "$1/free" ]; do sleep 0.05; done' sh "$TMPDIR" &
if until_true test -e "$TMPDIR/held"; then
    before=$(state)
    "$1" --appimage-extract-and-run --help > "$TMPDIR/out" 2>&1 & start=$!
    until_true waits && sleep 1 && waits && [ "$(state)" = "$before" ] && kept=yes || kept=
    touch "$TMPDIR/free"
    wait "$start" && grep -q "^usage: " "$TMPDIR/out" && [ "$kept" ] && echo "test: good start after a shared lock" \
        || cat "$TMPDIR/out"
fi
touch "$TMPDIR/free"
wait
rm -rf "$TMPDIR/held" "$TMPDIR/free" "$folder"
mkdir "$TMPDIR/other"
echo x > "$TMPDIR/other/file"
ln -s "$TMPDIR/other" "$folder"
good "$1" || { grep -q "is not a folder of your own" "$TMPDIR/out" && echo "test: stopped at a link"; }
[ "$(ls -A "$TMPDIR/other")" = file ] && echo "test: the folder behind the link is as before"
rm -rf "$TMPDIR/other" "$folder" "$TMPDIR/out"
'''
UNFINISHED_LINES = ("^test: good start with the rest of a killed start$", "^test: good start after a shared lock$",
                    "^test: stopped at a link$", "^test: the folder behind the link is as before$")
# /small is a file system of 6 MB, less than the AppImage needs.
FULL = r'''
TMPDIR=/small "$1" --appimage-extract-and-run --help || echo "test: it stopped"
[ -z "$(ls -A /small)" ] && echo "test: it left nothing"
'''
# The words after the first are a start that plays for 20 seconds. A second start, --help, begins when the folder is
# whole and ends in between.
TWICE = r'''
one() { set -- "$TMPDIR"/appimage_extracted_*; [ $# = 1 ] && [ -x "$1/usr/lib/sloprano64/conker" ]; }
"$@" & start=$!
for try in $(seq 300); do one && break; sleep 0.1; done
sleep 1
"$1" --appimage-extract-and-run --help > /dev/null || echo "test: the second start failed"
kill -0 "$start" || echo "test: the first start ended too early"
one && echo "test: the first start still has its folder"
wait "$start"
'''


class Host(System):
    EXTRACT = ()

    def run(self, command, game, timeout=900, starts=1, **env):
        """starts: how many starts of the launcher the command makes."""
        self.count(starts)
        if game:
            wait_for_game_slot()
        # Nothing comes from the caller: CONKER_NATIVE, for example, names another game than the packaged one.
        environment = dict(self.env(), PATH=f"{self.work}/fakebin:{PATH}")
        environment.update(env)
        return self.output_of(command, timeout, cwd=self.game, env=environment)


class Container(System):
    EXTRACT = ("--appimage-extract-and-run",)

    def __init__(self, where, work, appimage, rom, appdir):
        super().__init__(where, work, appimage, rom, appdir)
        self.top = Path("/w")
        recipe = systems()[where]
        self.image = f"conker-appimage-smoke:{where}-{hashlib.sha256(recipe.encode()).hexdigest()[:12]}"
        if subprocess.run(["podman", "image", "exists", self.image]).returncode:
            subprocess.run(["podman", "build", "-q", "--security-opt", "label=disable", "-t", self.image, "-"],
                           input=recipe.encode(), check=True, stdout=subprocess.DEVNULL, preexec_fn=quiet)

    def run(self, command, game, timeout=900, starts=1, mounts=(), folder=None, **env):
        """The container runs as the user of this machine, not as root, so a read-only folder is read-only for it.
        starts: how many starts of the launcher the command makes."""
        self.count(starts)
        if game:
            wait_for_game_slot()
        environment = dict(self.env(), PATH=f"/w/fakebin:{PATH}")
        environment.update(env)
        # podman itself ends the container after the timeout, also if its client is gone.
        podman = ["podman", "run", "--rm", "--init", "--timeout", str(timeout)]
        podman += ["--ulimit", "core=0:0", "--security-opt", "label=disable",
                  "--userns=keep-id", "--pull=never", "--network", "none", "-v", f"{self.work}:/w", *mounts, "-w",
                  folder or self.seen(self.game)]
        for name, value in environment.items():
            podman += ["-e", f"{name}={value}"]
        # One stream in the container. podman reads stdout and stderr from two pipes, so a line of one can get into the
        # middle of a line of the other: the runtime writes "fwrite error: No space left on device" in several pieces.
        return self.output_of([*podman, self.image, "sh", "-c", 'exec "$@" 2>&1', "sh", *command], timeout + 60)

    def is_test_package(self):
        """The AppImage's NOTICE.txt says it (appimage.py writes it from release.ini). The launcher asks version.txt
        instead, so a text of version.txt that it does not know fails a case."""
        self.run([self.seen(self.appimage), "--appimage-extract"], False, starts=0)
        unpacked = self.game / "squashfs-root"
        notice = (unpacked / NOTICE).read_text(encoding="utf-8")
        shutil.rmtree(unpacked)
        return windows.TEST_LINE in notice.splitlines()

    def crash_cases(self):
        """Starts whose game ends as if it crashed. Ordinary play records by default in a test package and not in a
        release, so these cases know the kind of the package."""
        shown = self.player / "messages.txt"
        pad = self.script("messages", f"{CONTROLLER}messages {self.seen(shown)}\n")
        beside = self.game / "sloprano64-crash.txt"

        def ended(*options, **more):
            return self.run(["sh", "-c", END_GAME, "sh", "8", *options], True, **pad, **more)

        def windows(*wanted):
            texts = shown.read_text(encoding="utf-8").split("\n\f\n")[:-1] if shown.exists() else []
            shown.unlink(missing_ok=True)
            good = len(texts) == len(wanted) and all(re.search(w, t, re.S) for w, t in zip(wanted, texts))
            return [] if good else [f"message windows {texts}"]
        self.save.unlink(missing_ok=True)
        self.save.with_name(self.save.name + ".bak").unlink(missing_ok=True)
        records = self.is_test_package()
        kind = "a test package" if records else "a release"
        line, none = "Recording this session", r"This session is not recorded\."
        self.settings.unlink(missing_ok=True)
        before = self.session_names()
        self.case("the game stops: RT64 falls back, the message windows, the crash report beside the AppImage",
                  ended(*self.app()), 1, "test: ended conker", "conker: segmentation fault", RT64_STOPS,
                  line if records else none,
                  more=lambda: windows(r"RT64 cannot start: .+The game starts in N64 mode", r"The game stopped") +
                  self.sessions_are(before, records) +
                  ([] if beside.is_file() else ["no crash report beside the AppImage"]))
        first = beside.read_bytes() if beside.is_file() else None
        older = beside.with_name("sloprano64-crash-old.txt")
        old = self.session_names()
        self.case("--no-record makes no recording, and the older crash report stays",
                  ended(*self.app(*SOFTWARE, "--no-record")), 1, "test: ended conker",
                  absent=("Recording this session",),
                  more=lambda: windows(r"The game stopped") + (["a new session"] if self.new_sessions(old) else []) +
                  ([] if older.is_file() and older.read_bytes() == first else ["no older crash report"]))
        # Without settings.ini above, and here with one: the default of the package, then the row.
        for what, text, wanted in ((f"{kind} with settings.ini", "[audio]\nvolume = 50\n", records),
                                   (f"{kind} with Record sessions {'off' if records else 'on'}",
                                    f"[menu]\nrecord_sessions = {str(not records).lower()}\n", not records)):
            old = self.session_names()
            self.settings.write_text(text, encoding="utf-8")
            self.case(f"ordinary play, {what}: {'one' if wanted else 'no'} new session", ended(*self.app(*SOFTWARE)), 1,
                      "test: ended conker", line if wanted else none, absent=(none if wanted else line,),
                      more=lambda old=old, wanted=wanted: windows(r"The game stopped") + self.sessions_are(old, wanted))
        self.settings.unlink()
        beside.unlink(missing_ok=True)
        # A read-only folder: a second mount of the AppImage's folder.
        there = f"/games/{FOLDER}"
        more = {"mounts": ["-v", f"{self.game}:{there}:ro"], "folder": there}
        app = [f"{there}/{self.appimage.name}", *self.EXTRACT]
        self.case("a read-only folder: the game plays", self.run([*app, *SHORT], True, **more), 0, POLLS)
        reports = set(self.logs.glob("sloprano64-crash*.txt"))
        self.case("a read-only folder: the crash report goes to the folder of the logs", ended(*app, *SOFTWARE, **more),
                  1, "test: ended conker", more=lambda: windows(r"The game stopped") + (
                      [] if set(self.logs.glob("sloprano64-crash*.txt")) - reports else ["no crash report in the logs"])
                  + (["a crash report beside the AppImage"] if beside.exists() else []))

    def folder_cases(self):
        def gone():
            return ["the unpacked folder is still there"] if any((self.work / "tmp").iterdir()) else []
        self.case("starts while another one unpacks the same folder", self.run(
            ["sh", "-c", UNPACKING, "sh", self.seen(self.appimage)], False, starts=120), 0,
            "^test: 20 rounds with six good starts$", more=gone)
        self.case("the rest of a start that was killed: a new start unpacks again, and nothing uses the rest", self.run(
            ["sh", "-c", UNFINISHED, "sh", self.seen(self.appimage)], False, starts=4), 0,
            *UNFINISHED_LINES, more=gone)
        self.case("a full temporary folder stops the start with a message", self.run(
            ["sh", "-c", FULL, "sh", self.seen(self.appimage)], False, starts=0,
            mounts=["--mount", "type=tmpfs,destination=/small,tmpfs-size=6m"]), 0, "^test: it stopped$",
            "^test: it left nothing$", "Failed to extract AppImage", more=gone)
        self.case("two starts at once share the unpacked folder, and the last one deletes it", self.run(
            ["sh", "-c", TWICE, "sh", *self.app(*SOFTWARE, "--frames", "600")], True, starts=2), 0,
            "test: the first start still has its folder", POLLS, more=gone,
            absent=("test: the second start failed", "test: the first start ended too early"))

    def all(self):
        self.case("without FUSE: the message of the runtime", self.run([self.seen(self.appimage)], False, starts=0), 1,
                  r"FUSE|fusermount")
        self.rom_cases()
        self.case("RT64 cannot start without Vulkan, N64 mode plays", self.start("--frames", "60", "--fast"), 0,
                  RT64_STOPS, POLLS, absent=(r"error while loading shared libraries", r"undefined symbol",
                                             r"cannot open shared object"))
        self.folder_cases()
        self.play_cases()
        self.crash_cases()
        self.unpacked_cases()
        self.case("ldd -r of every ELF file", self.run(["sh", "-c", LDD], False, starts=0, folder=self.seen(
            self.game / "squashfs-root")), 0, r"PASS \./usr/lib/sloprano64/sloprano64$", r"PASS .*/conker-play$",
            r"PASS .*/libconker-gpu\.so$", r"PASS .*/presenter$", r"PASS .*/sloprano64/conker$")
        self.left_cases()


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("appimage", type=Path)
    ap.add_argument("--rom", type=Path, required=True)
    ap.add_argument("--work", type=Path, required=True)
    ap.add_argument("--where", action="append", choices=("host", *systems()))
    ap.add_argument("--appdir", type=Path, help="the AppDir that appimage.py checked, to compare with the AppImage")
    args = ap.parse_args()
    for name in ("DISPLAY", "WAYLAND_DISPLAY"):
        os.environ.pop(name, None)
    results = []
    for where in args.where or systems():
        system = (Host if where == "host" else Container)(
            where, args.work.resolve(), args.appimage.resolve(), args.rom.resolve(),
            args.appdir.resolve() if args.appdir else None)
        system.all()
        results += system.results
        if any(": FAIL" in line for line in system.results):
            print(f"appimage_test: {where}: the files of the failed run stay in {system.work}")
        else:
            shutil.rmtree(system.work)
    failed = [line for line in results if ": FAIL" in line]
    print("\n".join(failed))
    print(f"appimage_test: {len(results) - len(failed)} passed, {len(failed)} failed, "
          f"AppImage {hashlib.sha256(args.appimage.read_bytes()).hexdigest()}")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
