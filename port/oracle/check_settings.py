#!/usr/bin/env python3
"""Compare headless attract replays with empty, valid and hostile settings (ADR 0022)."""
import filecmp
import os
from pathlib import Path
import sys
import tempfile
import zlib

import check_attract
import orc

ROOT = check_attract.ROOT
BUILD = ROOT / "port/build"

# The C++ parser test requires every setting here to differ from its default.
VALID = ROOT / "port/front/tests/nondefaults.ini"

HOSTILE = """[video]
renderer = software
fullscreen = false
scaling = integer
filter = linear
rt64_scale = -3
frame_interpolation = true
frame_rate = 99999999999999999999
frame_rate_match_display = display
msaa = 64x
supersampling = -2x
resolution = 0x
best_model = perhaps
[audio]
enabled = false
volume = 999
device = missing
[input]
controller = 00000000000000000000000000000000
map.A = invalid
invert_camera_x = sideways
fast_camera_response = slow
deadzone = 101
rumble = maybe
[player1]
a = escape
dead_zone = 99
key_a = f11
[player5]
a = x
[menu]
pause_on_focus_loss = true
show_fps = maybe
sharp_text = 8x
record_sessions = sometimes
unknown = yes
malformed key without a value
"""


def environment(root, case):
    env = check_attract.replay_environment(os.environ)
    for name in ("HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME"):
        path = root / name
        path.mkdir()
        env[name] = str(path)
    if case != "empty":
        config = root / "XDG_CONFIG_HOME/sloprano64"
        config.mkdir()
        settings = config / "settings.ini"
        settings.write_text(VALID.read_text() if case == "valid" else HOSTILE)
    if case == "hostile":
        settings.chmod(0o400)
        data = root / "XDG_DATA_HOME/sloprano64"
        data.mkdir()
        archive = data / "sloprano64-us.o2r"
        archive.write_text("invalid archive")
        archive.chmod(0)
        # Strict replay starts blank or from its own seed, never from the player's save (tools/player_save.py).
        (data / "sloprano64-us.eep").write_bytes(bytes(range(256)) * 8)
        (root / "HOME/.config").symlink_to(".config")
    return env


def check(binary, rom, fixture, out):
    recording = fixture / "reference.orc"
    timing = fixture / "audio-timing.bin"
    frames, reads = check_attract.reference_counts(recording)
    crc = zlib.crc32(recording.read_bytes())
    for name in ("empty", "valid", "hostile"):
        with tempfile.TemporaryDirectory(dir=out, prefix=name + "-") as tree:
            env = environment(Path(tree), name)
            job = (out, recording, timing, rom, crc, frames, reads, env, [], None)
            # Already inside the container. A nested run.sh would replace HOME and discard XDG.
            passed, messages = check_attract.check_build(name, binary, job, runner=())
            for message in messages:
                print(message)
            if not passed:
                raise ValueError(f"{name} replay failed")
            if name == "hostile" and sorted(
                    (p.name, p.stat().st_size) for p in (Path(tree) / "XDG_DATA_HOME/sloprano64").iterdir()) != [
                    ("sloprano64-us.eep", 2048), ("sloprano64-us.o2r", 15)]:
                raise ValueError("the replay changed the player's data directory")
        # orccompare compares game state. Also compare every byte with the empty case.
        if name != "empty" and not filecmp.cmp(out / "empty.orc", out / f"{name}.orc", shallow=False):
            raise ValueError(f"the empty and {name} settings trees gave different replay bytes")
    print(f"settings isolation: {frames} frames, {reads} reads, identical bytes")


if __name__ == "__main__":
    rom = os.environ.get("CONKER_PORT_ROM")
    if not rom:
        sys.exit("settings isolation needs CONKER_PORT_ROM")
    fixture = os.environ.get("CONKER_PORT_ATTRACT", ROOT / "build/oracle-fixtures/attract-v5")
    try:
        out = Path(tempfile.mkdtemp(dir=BUILD, prefix="settings-"))
        print(f"Settings replay logs and outputs in {out}", flush=True)
        check(BUILD / "cmake-clang-release/conker", rom, Path(fixture), out)
    except (OSError, ValueError, orc.FormatError) as error:
        sys.exit(f"settings isolation failed: {error}")
