#!/usr/bin/env python3
"""Keep menu code and settings out of the game, and the settings file out of the game process (ADR 0022).

The RT64 library runs in the game process. Its window can draw the menu, but only the launcher changes the file.

This guard catches mistakes in front-end changes and assumes nobody tries to bypass it.
The settings-isolation test also runs the game to catch changes that the guard misses.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from functools import partial
import json
from pathlib import Path
import re
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SOURCES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl", ".inc", ".s"}
SETTINGS_FILE = r"settings\.ini|\.config/sloprano64|\b(?:XDG_\w+|HOME|APPDATA)\b"
SETTING = re.compile(SETTINGS_FILE + r"|\bCONKER_FRONT_FD\b")
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include\s*["<]([^">]+)[">]', re.M)
FRONT = re.compile(r"\b(?:front\b|rt64/live[_.])")
FRONT_PATH = re.compile(r"\b(?:front/|rt64/live[_.])")
GAME_TARGET = re.compile(r"\b(?:conker|game|port_host|port_platform)\b")

# The game takes these inputs from the launcher, oracle and debugging tools.
# Keep this list explicit so a new settings channel needs review (ADR 0022).
GAME_ENV = {
    # Only the comparison build reads this flag, with its comparison pipe open.
    "PORT_RT64_COMPARE_PLAY",
    # The off switch of the later controller read in free play (port/src/platform/cont.c). Read once.
    "CONKER_LATE_PAD",
    # The off switch of the software picture without color, for comparisons (port/src/picture/need_only.h). Read once.
    # A comparison with the software picture (CONKER_LIVE_COMPARE) needs the full picture too. No menu row sets either.
    "CONKER_FULL_PICTURE", "CONKER_LIVE_COMPARE",
    "CONKER_ROM", "PORT_AUDIO_MIXER", "PORT_CHECK_RULES", "PORT_DUMP", "PORT_HEAPCHECK",
    "PORT_LIVE_AUDIO_FD", "PORT_LIVE_CAMERA_TURNS", "PORT_LIVE_EEPROM", "PORT_LIVE_MOVIE", "PORT_LIVE_MOVIE_VERSION",
    "PORT_LIVE_LOOK", "PORT_LIVE_PAD_FD", "PORT_LIVE_PADS", "PORT_LIVE_PAKS", "PORT_LIVE_QUIT_FD", "PORT_LIVE_RDP_FD", "PORT_LIVE_SAVE_FD",
    "PORT_LIVE_STATE",
    "PORT_LIVE_VIDEO_FD",
    "PORT_ORACLE_AUDIO_CALLS", "PORT_ORACLE_AUDIO_TIMING", "PORT_ORACLE_AV_OUT",
    "PORT_ORACLE_AV_PLAYED", "PORT_ORACLE_DEVELOPMENT", "PORT_ORACLE_EEPROM",
    "PORT_ORACLE_EEPROM_OUT",
    "PORT_ORACLE_FINAL_GFX", "PORT_ORACLE_FINAL_VI", "PORT_ORACLE_FRAMES",
    "PORT_ORACLE_HEAP_REFUSALS", "PORT_ORACLE_OUT", "PORT_ORACLE_REPLAY",
    "PORT_PICTURE", "PORT_REALTIME", "PORT_RT64_COMPARE_FD", "PORT_RT64_REPLAY_FD",
    # The picture check writes framebuffer hashes to this file. It only reads game memory.
    "PORT_PICTURE_HASH",
    # The threads of the software picture (port/src/picture/raster_threads.h). The pictures are the same for every value.
    "PORT_RASTER_THREADS",
    # The launcher's stalls.log of a recorded session (log only).
    "PORT_STALL_FD",
    # The Music, Effects and Speech volumes of the shadow mix (ADR 0022). The launcher opens the
    # volume channel in ordinary play only, and host_getenv hides it in every replay. The PORT_ORACLE_MIX options are
    # the shadow's own check, which only evidence runs set by name. Both change only the sound that is heard.
    "PORT_LIVE_MIX_FD", "PORT_ORACLE_MIX", "PORT_ORACLE_MIX_OUT", "PORT_ORACLE_MIX_REAL",
    "PORT_STRICT_FILES", "PORT_TRACE_FILES",
}
STRING = r'"(?:\\[^\n]|[^"\\\n])*"'
TOKEN = re.compile(r'(?:u8|[LuU])?' + STRING + r"|'(?:\\[^\n]|[^'\\\n])*'|//[^\n]*|/\*.*?\*/", re.S)
ESCAPE = re.compile(r"\\(?:x([0-9a-fA-F]+)|([0-7]{1,3})|.)")
# Consume lone strings too, so the matcher never starts at an escaped quote.
LITERALS = re.compile(STRING + r"(?:\s*" + STRING + ")*")
ENV = re.compile(STRING + r'|\b(?P<array>(?:__)?environ)\b'
                 r'|\b(?P<lookup>\w*getenv)\b(?:\s*\(\s*"(?P<name>\w+)"\s*\))?'
                 r'|\b(?P<win>GetEnvironmentVariable[AW]?)\b(?:\s*\(\s*"(?P<win_name>\w+)"\s*,)?')
MARKER = re.compile(r'^# \d+ "([^"\n]+)".*\n', re.M)
HOST_SIGNATURE = "const char *host_getenv(const char *name)"


def sources(directory):
    return [p for p in directory.rglob("*") if p.suffix.lower() in SOURCES and p.is_file()]


def normalize(text):
    """Hide character literals and comments before joining adjacent strings."""
    def escape(match):
        # Decode numeric escapes inside each token, before concatenation.
        # Keep escaped quotes and backslashes from becoming delimiters.
        if not (match[1] or match[2]):
            return match[0]
        value = int(match[1], 16) if match[1] else int(match[2], 8)
        return chr(value) if 32 <= value < 127 and value not in (34, 92) else match[0]

    def mask(match):
        if match[0].startswith("'"):
            return "0"  # A quote in a character constant cannot start a string.
        if match[0].startswith("/"):
            return " " + "\n" * match[0].count("\n")
        literal = match[0][match[0].index('"'):]
        return ESCAPE.sub(escape, literal) if "\\" in literal else literal

    def join(match):
        return '"' + "".join(s[1:-1] for s in re.findall(STRING, match[0])) + '"' + "\n" * match[0].count("\n")

    return LITERALS.sub(join, TOKEN.sub(mask, text))


def environment_problem(path, text):
    # Only host_getenv itself forwards a variable. Check its callers like getenv.
    if path == "port/include/port/host.h":
        text = text.replace(HOST_SIGNATURE + ";", "", 1)
    win_body = range(0)
    if path in ("port/src/platform/host.c", "port/src/platform/host_win32.c"):
        start, definition, rest = text.partition(HOST_SIGNATURE + " {")
        if definition:
            body, end, rest = rest.partition("\n}")
            body = body.replace("return getenv(name);", "", 1)
            if path == "port/src/platform/host_win32.c":
                win_body = range(len(start), len(start) + len(body))
            text = start + body + end + rest
    for match in ENV.finditer(text):
        if match["array"] or (match["lookup"] and match["name"] not in GAME_ENV):
            return match
        if match["win"] and (match.start() not in win_body or match["win_name"] not in GAME_ENV):
            return match


def cmake_targets(cmake):
    variables = {}
    aliases = {}
    targets = []

    def expand(value):
        return re.sub(r"\$\{(\w+)\}", lambda m: variables.get(m[1], m[0]), value).replace('"', '')

    for command, target, args in re.findall(
            r"\b(set|add_executable|add_library|target_\w+)\s*\(\s*([^\s)]+)\s+([^)]*)\)", cmake, re.I):
        if command.lower() == "set":
            variables[target] = expand(args.strip())
        else:
            target = expand(target)
            words = expand(args).replace(";", " ").split()
            if command.lower() in ("add_library", "add_executable") and len(words) == 2 and words[0] == "ALIAS":
                aliases[target] = words[1]
            else:
                targets.append((target, words))
    for target, words in targets:
        yield target, " ".join(aliases.get(word, word) for word in words)


def ninja(build, tool, *args):
    return subprocess.run(["ninja", "-C", build, "-t", tool, *args],
                          text=True, stdout=subprocess.PIPE, check=True).stdout.splitlines()


def build_sources(build, commands):
    """Use only the compilation commands in conker's dependency graph."""
    objects = []
    inputs = set()
    for line in commands:
        if " -c " not in line:
            continue
        args = shlex.split(line)
        if "-c" not in args:
            continue
        source = build / args[args.index("-c") + 1]
        if source.suffix.lower() not in SOURCES:  # e.g. sh -c in the type table generator
            continue
        inputs.add(source.resolve())
        if "-o" not in args:
            raise ValueError(f"{build}: no output object for {source}")
        objects.append(args[args.index("-o") + 1])
    if not inputs:
        raise ValueError(f"{build}: no game compile commands")
    return inputs, objects


def preprocess(root, entry):
    """Run the build's compiler without writing its object or using a shell."""
    args = shlex.split(entry["command"])
    output = args.index("-o")
    del args[output:output + 2]
    args[args.index("-c")] = "-E"
    text = subprocess.run(args, cwd=entry["directory"], text=True,
                          stdout=subprocess.PIPE, check=True).stdout

    # Keep project headers, including those passed with -isystem. Drop system
    # declarations (notably stdlib.h's getenv) and the compiler's file names.
    parts = MARKER.split(text)
    chunks = [parts[0]]
    for name, body in zip(parts[1::2], parts[2::2]):
        if name.startswith("<") or (name.startswith("/") and not name.startswith(str(root) + "/")):
            continue
        if name.endswith("/port/include/port/host.h"):
            body = body.replace(HOST_SIGNATURE + ";", "", 1)
        chunks.append(body)
    return "".join(chunks)


def scan_object(root, build, entry):
    path = (Path(entry["directory"]) / entry["file"]).resolve().relative_to(root).as_posix()
    text = preprocess(root, entry)
    if '"' not in text and "getenv" not in text and "environ" not in text and "GetEnvironmentVariable" not in text:
        return
    if match := forbidden(path, normalize(text)):
        return f"{path} ({build.name}, preprocessed): front-end reference {match[0].strip()}"


def expanded_problems(root, build, objects):
    # A source can have different flags in the tests. Match by object, not file.
    database = json.loads((build / "compile_commands.json").read_text())
    by_object = {entry["output"]: entry for entry in database}

    entries = [by_object[obj] for obj in objects]
    # Keep each compiler's output local to the worker that scans it.
    with ProcessPoolExecutor(max_workers=min(8, len(entries))) as pool:
        yield from filter(None, pool.map(partial(scan_object, root, build), entries, chunksize=8))


def build_problems(root, builds, headers):
    def check(where, command):
        flags = command.replace(str(root) + "/", "").replace("-D", "")
        if match := SETTING.search(flags) or FRONT.search(flags):
            yield f"{where}: game build uses {match[0]}"
        for name in re.findall(r"""-include\s*["']?([\w./-]+)""", flags):
            if name in headers:
                yield f"{where}: game build includes {name}"

    port = root / "port"
    for number, line in enumerate((port / "gamebuild.tsv").read_text().splitlines(), 1):
        if line and not line.startswith("#"):
            yield from check(f"port/gamebuild.tsv:{number}", line.split("\t")[1])
    # Check literal target declarations even without a build. In CI, Ninja
    # also expands variables, object libraries and transitive dependencies.
    cmake = re.sub(r"#.*", "", (port / "CMakeLists.txt").read_text())
    targets = list(cmake_targets(cmake))
    presenters = {target for target, args in targets if FRONT.search(args) or target in ("front", "conker-live")}
    presenters = {name for name in presenters if not GAME_TARGET.fullmatch(name)}
    for target, args in targets:
        if GAME_TARGET.fullmatch(target):
            yield from check(f"port/CMakeLists.txt ({target})", args)
            for name in presenters.intersection(args.split()):
                yield f"port/CMakeLists.txt: {target} uses presenter {name}"
        elif target in presenters and GAME_TARGET.search(args):
            yield f"port/CMakeLists.txt: {target} uses game objects"
    for build, commands in builds.items():
        for line in commands:
            yield from check(build.name, line)


def include_tree(root, paths, search):
    """Follow local includes on either side of the boundary, even before a build."""
    pending = set(paths)
    seen = set()
    while pending:
        path = pending.pop()
        if path in seen:
            continue
        seen.add(path)
        # C splices physical lines before it recognizes comments and literals.
        text = path.read_text()
        if "\\\n" in text:
            # Preserve the line numbers of subsequent statements.
            text = re.sub(r"^(?:.*\\\n)+.*", lambda m: m[0].replace("\\\n", "") + "\n" * m[0].count("\n"),
                          text, flags=re.M)
        text = normalize(text)
        yield path.relative_to(root).as_posix(), text
        for name in INCLUDE.findall(text):
            for directory in (path.parent, *search):
                header = directory / name
                if header.is_file():
                    header = header.resolve()
                    if header.is_relative_to(root):
                        pending.add(header)
                    break


def forbidden(path, text):
    return SETTING.search(text) or FRONT_PATH.search(text) or environment_problem(path, text)


def window_files(root):
    """The port's sources in the game process for RT64: all of port/rt64 except the presenter program (live*), and the
    front/ files that the patches add to the build."""
    port = root / "port"
    patches = sorted((port / "rt64").rglob("*.patch"))
    compiled = {name for patch in patches for name in re.findall(r"^\+.*?\bfront/(\w+\.cpp)", patch.read_text(), re.M)}
    own = [path for path in [*(port / "rt64").glob("*"), *(port / "rt64/conker").glob("*")]
           if path.suffix in SOURCES and not path.name.startswith("live")]
    return own + [path for path in (port / "front" / name for name in sorted(compiled)) if path.is_file()]


def window_problems(root):
    """The RT64 library runs in the game process and draws the menu there. It can use the menu channel, the options
    table and the panel, but never the settings file. Only the launcher changes that file, through the presenter."""
    port = root / "port"
    for patch in (port / "rt64").rglob("*.patch"):
        for number, line in enumerate(patch.read_text().splitlines(), 1):
            if line.startswith("+") and re.search(SETTINGS_FILE, normalize(line[1:])):
                yield f"{patch.relative_to(root).as_posix()}:{number}: settings file in the game's RT64 window"
    for path, text in include_tree(root, window_files(root), [port / "rt64", port / "front", port]):
        match = re.search(SETTINGS_FILE, text)
        if match or re.match(r"port/front/settings\.", path):
            line = text.count("\n", 0, match.start()) + 1 if match else 1
            yield f"{path}:{line}: settings file in the game's RT64 window"


def problems(root, builds):
    port = root / "port"
    yield from window_problems(root)
    game = root / "conker"
    front = sources(port / "front") + [p for p in (port / "rt64").glob("live*") if p.suffix in SOURCES]
    # Also catch short includes before the first front/ headers land.
    headers = {"settings.h", "menu.h", "control.h", "window.h", "firstrun.h", "platform.h"}
    headers.update(p.name for p in front if p.suffix.startswith(".h"))
    game_headers = {"ultra64.h"}
    for directory in (game / "include", game / "include/2.0L/PR", port / "include/port"):
        game_headers.update(p.name for p in directory.glob("*.h"))

    for path, text in include_tree(root, front, [port / "front", port]):
        for match in INCLUDE.finditer(text):
            name = match[1]
            if (name in game_headers or name.startswith(("port/", "conker/", "PR/", "PRinternal/"))
                    or "conker/include/" in name or "include/port/" in name):
                line = text.count("\n", 0, match.start(1)) + 1
                yield f"{path}:{line}: game or SDK header {name}"

    commands = {build.resolve(): ninja(build, "commands", "conker") for build in builds}
    if commands:
        paths = set()
        for build, lines in commands.items():
            inputs, objects = build_sources(build, lines)
            paths.update(inputs)
            # The compiler resolves macro includes and forced headers, even without a known suffix.
            for line in set(ninja(build, "deps", *objects)):
                if not line.startswith("    "):
                    continue
                header = (build / line.strip()).resolve()
                name = header.relative_to(root).as_posix() if header.is_relative_to(root) else header.as_posix()
                if FRONT_PATH.search(name) or (header.name in headers and name != "conker/include/conker/menu.h"):
                    yield f"{build.name}: game build includes {name}"
                if header.is_relative_to(root) and header.suffix.lower() in SOURCES:
                    paths.add(header)
            yield from expanded_problems(root, build, objects)
    else:
        bases = (port / "src", port / "include", game / "src", game / "include", game / "lib")
        paths = [p for base in bases for p in sources(base)]
    for path, text in include_tree(root, paths, [port / "include", game, game / "include", port]):
        match = forbidden(path, text) or next((m for m in INCLUDE.finditer(text) if m[1] in headers), None)
        if match:
            line = text.count("\n", 0, match.start()) + 1
            yield f"{path}:{line}: front-end reference {match[0].strip()}"

    yield from build_problems(root, commands, headers)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("builds", nargs="*", type=Path, help="Ninja build directories with compile_commands.json")
    parser.add_argument("--partial", action="store_true", help="developer scan of sources only, without macro expansion")
    args = parser.parse_args()
    if args.partial and args.builds:
        parser.error("--partial takes no build directories")
    if not args.partial and not args.builds:
        parser.error("supply a build directory with compile_commands.json or use --partial for a source scan")
    for build in args.builds:
        if not (build / "compile_commands.json").is_file():
            parser.error(f"missing compile_commands.json in {build}. Build the port first.")
    if args.partial:
        print("frontcheck: partial source scan only. This skips macro expansion and build commands.")
    errors = sorted(set(problems(ROOT, args.builds)))
    for error in errors:
        print(error, file=sys.stderr)
    if errors:
        return 1
    if not args.partial:
        print(f"frontcheck: sources and {len(args.builds)} game builds passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
