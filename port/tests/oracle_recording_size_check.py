#!/usr/bin/env python3
"""Check that native replay accepts a complete ORC beyond the old 32 MiB limit."""
import os
from pathlib import Path
import resource
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "oracle"))
import oracle
import orc


def run(binary, rom, recording, output=None):
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("PORT_ORACLE_", "PORT_LIVE_"))
           and key not in ("PORT_DUMP", "PORT_PICTURE", "PORT_AUDIO_MIXER", "PORT_REALTIME")}
    env["PORT_ORACLE_REPLAY"] = str(recording)
    if output is not None:
        env["PORT_ORACLE_OUT"] = str(output)
    return subprocess.run([binary, rom], env=env, capture_output=True, text=True, timeout=30)


def main():
    rom = os.environ.get("CONKER_PORT_ROM") or os.environ.get("CONKER_ROM")
    if not rom or not Path(rom).is_file():
        return 77
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    entries, crc = oracle.read_state(Path(oracle.__file__).with_name("state.us.tsv"))
    types = [orc.TYPES[entry["type"]] for entry in entries]
    header = dict.fromkeys(orc.HEADER_FIELDS, 0)
    # Skip opaque records during replay. They place a complete END past the old input boundary.
    chunk_count = 129
    chunk_words = 65536
    header.update(magic=orc.MAGIC, version=orc.VERSION, state_crc=crc,
                  state_count=len(types), header_words=orc.FIXED_WORDS + len(types),
                  body_words=chunk_count * chunk_words + 3, record_count=chunk_count + 1)
    with tempfile.TemporaryDirectory(prefix="oracle-recording-size-") as work:
        recording = Path(work) / "recording.orc"
        with recording.open("wb") as stream:
            words = [header[key] for key in orc.HEADER_FIELDS] + types
            stream.write(struct.pack(f"<{len(words)}I", *words))
            for _ in range(chunk_count):
                data_bytes = (chunk_words - 4) * 4
                stream.write(struct.pack("<4I", (orc.MAIN_THREAD << 24) | ((chunk_words - 1) << 8) | orc.DATA,
                                         0, 0, data_bytes))
                stream.seek(data_bytes, os.SEEK_CUR)
            stream.write(struct.pack("<3I", 2 << 8 | orc.END, 0, 0))
        full_bytes = recording.stat().st_size
        result = run(sys.argv[1], rom, recording)
        # There are no game inputs. The expected comparison stop follows successful load.
        if f"({full_bytes // 4} words)" not in result.stderr or "STATE records" not in result.stderr:
            raise RuntimeError(result.stderr)
        for output in (Path(work), Path(work) / "missing" / "output.orc"):
            result = run(sys.argv[1], rom, recording, output)
            if not result.returncode or "oracle: cannot write" not in result.stderr:
                raise RuntimeError(result.stderr)
        with recording.open("ab") as stream:
            stream.write(b"\0")
        result = run(sys.argv[1], rom, recording)
        if not result.returncode or "does not match its declared recording size" not in result.stderr:
            raise RuntimeError(result.stderr)
        with recording.open("r+b") as stream:
            stream.truncate(full_bytes - 1)
        result = run(sys.argv[1], rom, recording)
        if not result.returncode or "does not match its declared recording size" not in result.stderr:
            raise RuntimeError(result.stderr)
        with recording.open("r+b") as stream:
            stream.seek(full_bytes - 12)
            stream.write(struct.pack("<3I", 2 << 8 | orc.MSG, 0, 0))
        result = run(sys.argv[1], rom, recording)
        if not result.returncode or "missing its final END record" not in result.stderr:
            raise RuntimeError(result.stderr)
        with recording.open("r+b") as stream:
            stream.seek(full_bytes - 12)
            stream.write(struct.pack("<3I", 2 << 8 | orc.END, 1, 0))
        result = run(sys.argv[1], rom, recording)
        if not result.returncode or "invalid END record" not in result.stderr:
            raise RuntimeError(result.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
