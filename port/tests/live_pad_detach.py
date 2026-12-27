"""Run from the repository root with all physical controllers disconnected."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom", type=Path, required=True)
    args = parser.parse_args()
    port = Path(__file__).resolve().parents[1]
    build = port / "build"
    build.mkdir(exist_ok=True)
    with tempfile.NamedTemporaryFile(mode="w+", dir=build, prefix="live-detach-", suffix=".log", delete=False) as log:
        print(f"Live detach log: {log.name}", flush=True)
        env = dict(os.environ)
        env["SDL_VIDEODRIVER"] = "offscreen"  # no window
        env.setdefault("CONKER_NATIVE", str(build / "cmake-clang-release/conker"))
        subprocess.run([port / "tools/play", "--rom", args.rom, "--renderer", "software", "--window", "--silent",
                        "--no-record", "--virtual", "detach", "--trace", "--frames", "240"],
                       env=env, stdout=log, stderr=subprocess.STDOUT, timeout=180, check=True)
        log.seek(0)
        masks = {}
        for line in log:
            match = re.search(r"\bpad=(\d+) .*\bconnected=([0-9a-fA-F]+)", line)
            if match:
                masks[int(match[1])] = int(match[2], 16)

    # Detach at read 30 and attach at read 120. The game consumes each answer after the trace line.
    for reads, expected in ((range(10, 30, 10), 1), (range(40, 120, 10), 0), (range(130, 151, 10), 1)):
        for poll in reads:
            if poll not in masks or masks[poll] & 1 != expected:
                raise SystemExit(f"Read {poll}: expected controller bit {expected}, got mask {masks.get(poll)}")
    print("PASS: controller bit 0 was set before detach, clear during the gap, and set after reattachment.")


if __name__ == "__main__":
    main()
