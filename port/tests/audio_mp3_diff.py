"""Compare native MP3 synthesis with the US ROM. Run from the repository root.

python3 port/tests/audio_mp3_diff.py baserom.us.z64
Pass CPU-native 0x488-byte granules in decode order with --blocks file1 file2 ...
The isolated reference program is built from port/tests/audio_rsp_reference.c.
"""
import argparse
import ctypes
import gzip
import hashlib
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
RAM_SIZE = 0x800000
TEXT, DATA, COMMANDS = RAM_SIZE, RAM_SIZE + 0x2000, RAM_SIZE + 0x3000
STATE, BLOCK = 0x1000, 0x2000
Byte = ctypes.c_ubyte


def original(exe, rom, state, block, rotation):
    ram = bytearray(RAM_SIZE + 0x10000)
    ram[TEXT:TEXT+0x1930] = rom[0x291a0:0x2aad0]
    ram[DATA:DATA+0xb50] = rom[0x2c960:0x2d4b0]
    ram[STATE:STATE+0x440] = state
    data = struct.pack(">580h", *struct.unpack("=580h", block))
    ram[BLOCK:BLOCK+0x488] = data
    struct.pack_into(">4I", ram, COMMANDS, 0x08000000, STATE, 0x07000000 | rotation, BLOCK)
    task = struct.pack(">16I", 2, 0, 0, 0xd0, TEXT, 0, DATA, 0x800,
                       0, 0, 0, 0, COMMANDS, 16, 0, 0)
    out = subprocess.run([exe], input=rom[0x290d0:0x291a0] + task + ram,
                         stdout=subprocess.PIPE, check=True, timeout=20).stdout
    assert len(out) == RAM_SIZE + 4096
    return out[:4096], out[4096+STATE:4096+STATE+0x440], out[4096+BLOCK:4096+BLOCK+0x480]


def assert_bytes(name, actual, expected):
    if actual != expected:
        i = next(i for i, (a, b) in enumerate(zip(actual, expected)) if a != b)
        raise AssertionError(f"{name} byte {i:#x}: native {actual[i]:02x}, original {expected[i]:02x}")


def check(exe, native, rom, state, block, rotation):
    dmem, history, pcm = original(exe, rom, state, block, rotation)
    mem = bytearray(rom[0x2c960:0x2d160]) + bytearray(0x800)
    buf = bytearray(block)
    hist = bytearray(state)
    native((Byte*4096).from_buffer(mem), rom[0x2c960:0x2d4b0], (Byte*0x440).from_buffer(hist),
           (Byte*0x488).from_buffer(buf), rotation)
    assert_bytes("history", hist, history)
    assert_bytes("PCM", buf[:0x480], pcm)
    assert_bytes("input tail", buf[0x480:], block[0x480:])
    assert_bytes("sample DMEM", mem[0x400:0xff4], dmem[0x400:0xff4])
    return hist, pcm


def check_snapshots(native, rom, folder, blocks):
    ordinal = 0
    for listing in sorted(folder.glob("a*-start.list.gz")):
        commands = list(struct.iter_unpack(">II", gzip.decompress(listing.read_bytes())))
        if not any(w0 >> 24 == 7 for w0, _ in commands):
            continue
        prefix = listing.name.split("-", 1)[0]
        start = gzip.decompress((folder / f"{prefix}-start.ram.gz").read_bytes())
        end = gzip.decompress((folder / f"{prefix}-end.ram.gz").read_bytes())
        states = {}
        mem = bytearray(4096)
        for w0, addr in commands:
            if w0 >> 24 == 8:
                state_at = addr & 0xffffff
            if w0 >> 24 != 7:
                continue
            addr &= 0xffffff
            buf = bytearray(struct.pack("=580h", *struct.unpack_from(">580h", start, addr)))
            if blocks:
                assert_bytes(f"{prefix} CPU subbands", buf, blocks[ordinal].read_bytes())
            state = states.setdefault(state_at, bytearray(start[state_at:state_at+0x440]))
            native((Byte*4096).from_buffer(mem), rom[0x2c960:0x2d4b0], (Byte*0x440).from_buffer(state),
                   (Byte*0x488).from_buffer(buf), w0 & 30)
            assert_bytes(f"{prefix} final PCM", buf[:0x480], end[addr:addr+0x480])
            ordinal += 1
        for addr, state in states.items():
            assert_bytes(f"{prefix} final history", state, end[addr:addr+0x440])
    assert ordinal, "snapshot directory contains no MP3 commands"
    print(f"{ordinal} original game granules matched actual end-of-task PCM and history")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("rom", type=Path)
    ap.add_argument("--blocks", type=Path, nargs="+")
    ap.add_argument("--reference", type=Path)
    ap.add_argument("--snapshots", type=Path, help="directory containing original game task snapshots")
    args = ap.parse_args()
    rom = args.rom.read_bytes()
    rng = random.Random(137)
    with tempfile.TemporaryDirectory() as tmp:
        exe = args.reference or Path(tmp)/"original"
        lib = Path(tmp)/"mp3.so"
        cc = os.environ.get("CC", "cc")
        if not args.reference:
            subprocess.run([cc, "-std=c11", "-O2", ROOT/"port/tests/audio_rsp_reference.c",
                            ROOT/"viewer/wasm/rsp/rsp.c", "-o", exe], check=True)
        subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-shared", "-fPIC",
                        ROOT/"port/src/audio/audiomp3.c", "-o", lib], check=True)
        native = ctypes.CDLL(str(lib)).port_audioMp3Block
        native.argtypes = [ctypes.POINTER(Byte), ctypes.c_char_p, ctypes.POINTER(Byte),
                           ctypes.POINTER(Byte), ctypes.c_uint]
        native.restype = None
        state = bytes(0x440)
        clips = 0
        for i in range(16):
            if i == 8:
                state = rng.randbytes(0x440)
            gain = [0x100000, 0x35423, 0x7fffffff, 0x10000][i % 4]
            limit = [2048, 32767, 32767, 32][i % 4]
            samples = [rng.randint(-limit, limit) for _ in range(576)]
            samples[:4] = [-32768, 32767, -1, 0]
            b = struct.pack("=4H576h", gain >> 16, gain & 65535, (-gain >> 16) & 65535,
                            -gain & 65535, *samples)
            state, pcm = check(exe, native, rom, state, b, (i * 2) & 30)
            clips += sum(x in (-32768, 32767) for x in struct.unpack(">576h", pcm))
        assert clips
        print(f"16 rotations matched, {clips} clipped samples")
        state = bytes(0x440)
        for i, p in enumerate(args.blocks or []):
            state, pcm = check(exe, native, rom, state, p.read_bytes(), (-i*0x24) & 30)
            print(f"{p.name}: {sum(x != 0 for x in struct.unpack('>576h', pcm))} nonzero PCM, "
                  f"sha256 {hashlib.sha256(pcm).hexdigest()}")

        if args.snapshots:
            check_snapshots(native, rom, args.snapshots, args.blocks)


if __name__ == "__main__":
    main()
