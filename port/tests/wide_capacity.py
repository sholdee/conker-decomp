"""Feed US controller samples to free play, without oracle timing or state."""
from pathlib import Path
import os
import shutil
import socket
import struct
import subprocess
import sys
import threading

PORT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(PORT / "oracle"), str(PORT / "tools")]
import orc
import rt64gate as gate

# Trip on a lost task or pass even if it disappears before the first
# command reaches the walker. These counts include the idle polls below.
EXPECTED = {"w3": (1986, 1986), "b1": (6136, 6111), "brt": (6444, 6299)}


def run(name, ref, frames, args, game=PORT / "build/rt64/game/conker-wide-capacity"):
    out = args.out / name
    out.mkdir()
    save = out / "play.eep"
    shutil.copyfile(ref / "seed.eep", save)
    refusals = ref / "heap-refusals.bin"
    _, _, records = orc.read(ref / "reference-prefix.orc", heap_refusals=refusals if refusals.exists() else None)
    samples = [p[0] for kind, thread, p in records if kind == orc.PADS and thread == orc.MAIN_THREAD]
    # At free-play timing the front end reaches level 29 near poll 1265.
    # These three US controls reach it near 1010 in the original recordings.
    samples[1000:1000] = [0] * 260
    frames += 260
    pads = iter(samples)
    with (out / "play.log").open("wb") as log:
        reader, writer = socket.socketpair()
        env = {k: v for k, v in os.environ.items() if not k.startswith(("PORT_", "CONKER_"))}
        env.update(PORT_LIVE_EEPROM=str(save), PORT_LIVE_PAD_FD=str(reader.fileno()),
                   PORT_ORACLE_FRAMES=str(frames), PORT_LIVE_STATE="1", PORT_AUDIO_MIXER="1")
        with reader, gate.game_slot(args.compare, args.wait_timeout, threading.Event()):
            process = subprocess.Popen([game, gate.ROM, "--widescreen", "--interpolation"],
                                       pass_fds=(reader.fileno(),), env=env, stdout=log, stderr=log)
        with process, writer:
            while writer.recv(1):
                if os.write(writer.fileno(), struct.pack("<I", next(pads, 0))) != 4:
                    raise SystemExit("short controller write")
            if process.wait():
                raise SystemExit(f"{name} failed, see {log.name}")
    lines = Path(log.name).read_text().splitlines()
    result = [line for line in lines if "wide capacity:" in line]
    if not any("level=12 frontend=0 " in line for line in lines):
        raise SystemExit(f"{name} missed gameplay, see {log.name}")
    if len(result) != 1 or not any(f"completed {frames} logic frames" in line for line in lines):
        raise SystemExit(f"{name} incomplete, see {log.name}")
    tasks, passes = EXPECTED[name]
    if f"wide capacity: {tasks} tasks, {passes} sky passes," not in result[0]:
        raise SystemExit(f"{name} task or pass count changed, see {log.name}")
    print(name, result[0], flush=True)


if __name__ == "__main__":
    args, jobs = gate.arguments(sys.argv[1:])
    if not args.inproc or args.parallel != 1 or set(args.segments) - EXPECTED.keys():
        raise SystemExit("use w3, b1, brt or short in process, one at a time")
    args.out.mkdir(parents=True)
    for name in args.segments:
        run(name, *jobs[name], args)
