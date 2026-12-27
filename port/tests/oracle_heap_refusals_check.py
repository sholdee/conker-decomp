#!/usr/bin/env python3
"""Check that native replay reads a recording with failed heap allocations only with its heap refusal list
(PORT_ORACLE_HEAP_REFUSALS; port/oracle/orc.py, HEAP_REFUSALS). Without the list the
recording is incomplete, as before. With a list whose row count or binding words are not the recording's, the run
stops by name before the game starts. With a list, the end of the run gives the count of unlisted calls that went on
although the port's own rule refuses them; without one it does not. Needs the ROM (exit 77 without it)."""
import os
from pathlib import Path
import resource
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "oracle"))
import oracle  # noqa: E402
import orc  # noqa: E402

RECIPE = "6cfb3a8dcfa7d804870561c3b31d49fc3a8f4a2a88083451adfede22d19347c5"


def run_with(binary, rom, recording, refusals):
    """The port replaying recording, with PORT_ORACLE_HEAP_REFUSALS set to refusals unless it is None (as
    oracle_recording_size_check.py runs it)."""
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("PORT_ORACLE_", "PORT_LIVE_"))
           and key not in ("PORT_DUMP", "PORT_PICTURE", "PORT_AUDIO_MIXER", "PORT_REALTIME")}
    env["PORT_ORACLE_REPLAY"] = str(recording)
    if refusals is not None:
        env["PORT_ORACLE_HEAP_REFUSALS"] = str(refusals)
    return subprocess.run([binary, rom], env=env, capture_output=True, text=True, timeout=30)


def expect(result, text, ok=False):
    if text not in result.stderr or (not ok and result.returncode == 0):
        raise RuntimeError(f"expected {text!r}, exit {result.returncode}:\n{result.stderr}")


def main():
    rom = os.environ.get("CONKER_PORT_ROM") or os.environ.get("CONKER_ROM")
    if not rom or not Path(rom).is_file():
        return 77
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    entries, crc = oracle.read_state(Path(oracle.__file__).with_name("state.us.tsv"))
    types = [orc.TYPES[entry["type"]] for entry in entries]
    n = len(types)

    def state(frame):
        return (orc.STATE, orc.MAIN_THREAD, [frame, frame, 1] + [0] * n + [0] * orc.state_masks(n))

    records = [(orc.PADS, orc.MAIN_THREAD, [0, 0, 0, 0, 0]), state(0), state(1), state(2), (orc.END, 0, [12, 0])]
    header = {"state_crc": crc, "frames_run": 12, "heap_alloc_failures": 1}
    header.update(orc.recipe_fields(RECIPE))
    data = orc.encode(header, types, records)
    h, _, decoded = orc.decode(data, allow_incomplete=True)
    binding = orc.heap_binding(h, decoded)
    row = (1, 0, 0x240, 1, 2, 0, 0x10003C5C, 0x151D5DD0)
    with tempfile.TemporaryDirectory(prefix="oracle-heap-refusals-") as work:
        recording, listing = Path(work) / "recording.orc", Path(work) / "refusals.bin"
        recording.write_bytes(data)
        expect(run_with(sys.argv[1], rom, recording, None), "reference recording is incomplete")
        listing.write_bytes(orc.encode_heap_refusals(binding, [row]))
        result = run_with(sys.argv[1], rom, recording, listing)
        expect(result, "oracle: 1 heap refusals from", ok=True)
        expect(result, "oracle: replaying", ok=True)
        expect(result, "oracle: 0 unlisted heap_alloc calls went on", ok=True)
        listing.write_bytes(orc.encode_heap_refusals(binding, [row, (2, 0, 8, 1, 0, 0, 0, 0)]))
        expect(run_with(sys.argv[1], rom, recording, listing), "the list has 2 rows, and 1 heap allocations failed")
        listing.write_bytes(orc.encode_heap_refusals([binding[0], binding[1] ^ 1] + binding[2:], [row]))
        expect(run_with(sys.argv[1], rom, recording, listing), "belongs to another recording: pads_crc")
        listing.write_bytes(orc.encode_heap_refusals(binding, [(3, 0, 8, 1, 0, 0, 0, 0)]))
        expect(run_with(sys.argv[1], rom, recording, listing), "logic frame 3 of a recording with 3 STATE records")
        expect(run_with(sys.argv[1], rom, recording, Path(work) / "missing.bin"), "heap refusals: cannot read")
        clean = Path(work) / "clean.orc"
        clean.write_bytes(orc.encode(dict(header, heap_alloc_failures=0), types, records))
        listing.write_bytes(orc.encode_heap_refusals(binding, [row]))
        expect(run_with(sys.argv[1], rom, clean, listing), "the list has 1 rows, and 0 heap allocations failed")
        result = run_with(sys.argv[1], rom, clean, None)
        expect(result, "oracle: replaying", ok=True)
        if "heap refusals" in result.stderr or "unlisted heap_alloc" in result.stderr:
            raise RuntimeError(result.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
