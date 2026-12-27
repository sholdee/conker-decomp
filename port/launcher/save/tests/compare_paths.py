#!/usr/bin/env python3
"""The native folders against port/tools/oschannel.py (sessions, logs, player_save and their help texts), on the same
environments.

    compare_paths.py --tool SAVE_TOOL --tools PORT_TOOLS [--wine]

Python computes each answer with oschannel patched to the system of the case, as test_player_save.Places does. With
--wine the tool is a Windows program and only the Windows cases run.
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent

POSIX_ENVS = [
    {"HOME": "/home/me"},
    {"HOME": "/home/me", "XDG_DATA_HOME": "/data", "XDG_STATE_HOME": "/state"},
    {"HOME": "/home/me", "XDG_DATA_HOME": "data", "XDG_STATE_HOME": "state"},
    {"HOME": "/home/me", "XDG_DATA_HOME": "", "XDG_STATE_HOME": ""},
    {"HOME": "/home/me/"},
    {"HOME": "//net/home/me"},
    {"HOME": "///net//home/./me/"},
    {"HOME": "/", "XDG_DATA_HOME": "//x//y/./z/"},
    {"HOME": ""},
    {"HOME": "relative/me"},
    {},  # the password database
    {"HOME": "/home/me", "CONKER_SESSIONS": "/s"},
    {"HOME": "/home/me", "CONKER_SESSIONS": "rel//s/./t/"},
    {"HOME": "/home/me", "CONKER_SESSIONS": ""},
    {"HOME": "/home/Jörg 日本", "XDG_DATA_HOME": "/dätä"},
]
WINDOWS_ENVS = [
    {"APPDATA": r"C:\Users\Me\AppData\Roaming", "LOCALAPPDATA": r"C:\Users\Me\AppData\Local"},
    {"APPDATA": r"D:\My Name\Roaming", "LOCALAPPDATA": r"D:\My Name\Local\\"},
    {"APPDATA": "C:/Users/Me/./Roaming//", "LOCALAPPDATA": "c:/local"},
    {"APPDATA": r"\\server\share\Roaming", "LOCALAPPDATA": "//server/share/Local"},
    {"APPDATA": r"\\server\share", "LOCALAPPDATA": r"\\server\share\\"},
    {"APPDATA": r"C:Roaming", "LOCALAPPDATA": r"\Local"},
    {"APPDATA": "Roaming", "LOCALAPPDATA": ""},
    {},
    {"APPDATA": r"C:\Users\Jörg 日本\Roaming", "LOCALAPPDATA": r"C:\Users\Jörg 日本\Local",
     "CONKER_SESSIONS": r"E:\s\.\t"},
    {"CONKER_SESSIONS": "relative/s"},
    {"LOCALAPPDATA": r"C:\L", "CONKER_SESSIONS": ""},
]


def run(command):
    result = subprocess.run(command, capture_output=True, timeout=300,
                            env=dict(os.environ, WINEDEBUG="-all", LC_ALL="C.UTF-8",
                                     WINEDLLOVERRIDES="winedbg.exe=d;mscoree=;mshtml="))
    lines = [line for line in result.stdout.decode("utf-8", "surrogateescape").splitlines() if ":fixme:" not in line]
    return result.returncode, lines


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--tool", type=Path, required=True)
    p.add_argument("--tools", type=Path, required=True)
    p.add_argument("--wine", action="store_true")
    args = p.parse_args()
    failures = ran = 0
    with tempfile.TemporaryDirectory(prefix="np2-paths-") as work:
        work = Path(work)
        package = work / "package"
        package.mkdir()
        (package / "version.txt").write_text("1.0.0\n")
        checkout = work / "port/tools"
        checkout.mkdir(parents=True)
        cases = [("windows", r"C:\Program\x", env) for env in WINDOWS_ENVS]
        if not args.wine:
            cases += [(system, str(launcher), env) for system in ("linux", "mac") for launcher in (package, checkout)
                      for env in POSIX_ENVS]
            cases += [("linux", "tools", {"HOME": "/home/me"}), ("linux", ".", {"HOME": "/home/me"})]
        for system, launcher, env in cases:
            words = ["paths", "--system", system, "--launcher", launcher] + [f"{k}={v}" for k, v in env.items()]
            native = (["wine"] if args.wine else []) + [str(args.tool), *words]
            python = [sys.executable, "-B", str(HERE / "python_save.py"), str(args.tools), *words]
            got, want = run(native), run(python)
            ran += 1
            if got != want:
                failures += 1
                print(f"FAIL {system} {launcher} {env}\n  Python: {want}\n  native: {got}")
    print(f"compare_paths: {ran} cases, {failures} failed")
    return 1 if failures or not ran else 0


if __name__ == "__main__":
    sys.exit(main())
