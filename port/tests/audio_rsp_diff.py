"""Compare native audio commands with the US microcode in the external viewer RSP.
Run from the repository root, e.g. python3 port/tests/audio_rsp_diff.py baserom.us.z64.
Optional native capture: --ram first.ram --commands first.task --prefix 19.
Capture files hold the 8 MiB KSEG0 map and the native Acmd list at SP submission.
"""
import argparse
import ctypes
import gzip
import os
import sys
from pathlib import Path
import random
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
RAM = 0x800000
TEXT, DATA, LIST = RAM, RAM + 0x2000, RAM + 0x3000
Byte = ctypes.c_ubyte


def compare(native, reference, rom, ram, commands, count, native_tables=()):
    # The original task image, boot code, DMEM data and command list use N64 byte order.
    # Keep the test images outside the game's 8 MiB so no operand is overwritten.
    original = ram + bytearray(0x10000)
    original[TEXT:TEXT+0x1930] = rom[0x291a0:0x2aad0]
    original[DATA:DATA+0x800] = rom[0x2c960:0x2d160]
    if not 0 < count <= len(commands) or LIST + 8*count > len(original):
        raise ValueError("invalid command count")
    for i, pair in enumerate(commands[:count]):
        struct.pack_into(">II", original, LIST + i*8, *pair)
    for addr in native_tables:
        for offset in range(addr, addr + 32, 2):
            original[offset:offset+2] = original[offset:offset+2][::-1]
    task = struct.pack(">16I", 2, 0, 0, 0xd0, TEXT, 0, DATA, 0x800,
                       0, 0, 0, 0, LIST, 8*count, 0, 0)
    output = subprocess.run([reference], input=rom[0x290d0:0x291a0] + task + original,
                            stdout=subprocess.PIPE, check=True, timeout=20).stdout
    assert len(output) == 4096 + RAM
    dmem = bytearray(0x1000 + 16)
    dmem[:0x800] = original[DATA:DATA+0x800]
    dst = (Byte * len(dmem)).from_buffer(dmem)
    src = (Byte * len(ram)).from_buffer(ram)
    for i, (w0, w1) in enumerate(commands[:count]):
        following = commands[i+1][0] >> 24 if i+1 < len(commands) else 255
        status = native(dst, src, RAM, w0, w1, following)
        if status:
            raise ValueError(f"native rejected command {i} ({w0:08x} {w1:08x}), status {status}")
    # Interpreter command cache and OSTask live outside this interval.
    check_bytes("DMEM", dmem, output[:4096], 0x400, 0xfa0)
    result = bytearray(output[4096:])
    for addr in native_tables:
        for offset in range(addr, addr+32, 2):
            result[offset:offset+2] = result[offset:offset+2][::-1]
    check_bytes("RDRAM", ram, result, 0, RAM)


def check_bytes(name, actual, expected, start, end):
    if actual[start:end] != expected[start:end]:
        i = next(j for j in range(start, end) if actual[j] != expected[j])
        raise AssertionError(f"{name} at 0x{i:x}: native {actual[i]:02x}, original {expected[i]:02x}")


def fixture(native, reference, rom):
    ram = bytearray(RAM)
    rng = random.Random(1729)
    ram[0x200:0x600] = rng.randbytes(0x400)
    # Signed extremes and half-way cases, followed by distinct random stereo samples.
    struct.pack_into(">8h", ram, 0x200, 32767, -32768, 1, -1, 3, -3, -32768, 32767)
    struct.pack_into(">8h", ram, 0x380, 32767, -32768, 0, 0, -1, 1, 32767, -32768)
    commands = [
        (0x041704e5, 0x203), (0x04170657, 0x387), (0x0c004000, 0x04e00650),
        (0x0d000000, 0xbeef0bad), (0x062e0000, 0x1005),
        (0x0a000005, 0x00120025), (0x02000003, 0), (0x02000017, 17),
        (0x06022107, 0x1403), (0x04000001, 0x00800000), (0x06000000, 0x00800000),
        (0x0a000112, 0x01170000), (0x04012004, 0x5a3), (0x0601a004, 0x1505),
        (0x0b000020, 0x500),  # raw ROM ADPCM book
    ]
    for i in range(1,len(commands)+1):
        compare(native, reference, rom, bytearray(ram), commands, i)
    compare(native, reference, rom, ram, commands, len(commands))
    # Alter one channel and verify that swapping channels is detected by the byte comparator.
    swapped = bytearray(ram[0x1000:0x12e0])
    for i in range(0, len(swapped), 4):
        swapped[i:i+2], swapped[i+2:i+4] = swapped[i+2:i+4], swapped[i:i+2]
    try:
        check_bytes("negative control", swapped, ram[0x1000:0x12e0], 0, 736)
    except AssertionError:
        pass
    else:
        raise AssertionError("stereo swap went undetected")
    # A CPU-built filter uses native halfwords; compare just the coefficient load,
    # retaining the following command for the native boundary's type information.
    compare(native, reference, rom, ram, [(0x0b000020, 0x500), (0x0e000000, 0)], 1, [0x500])
    # Reverb constructs this pole table with a zero first row. Include nonzero
    # input, previous state and two calls to expose the feedback at the next block.
    struct.pack_into("<16h", ram, 0x500, *([0]*8 + [0x3111, -0x1380, 0x800, -0x440, 0x49, -0x31, 0x12, -4]))
    struct.pack_into(">4h", ram, 0x580, -7, 32, 4095, -16383)
    pole = [(0x04170170, 0x200), (0x0b000020, 0x500), (0x0e002d80, 0x01000580),
            (0x0b000020, 0x500), (0x0e002d80, 0x01000580), (0x06170170, 0x1600)]
    compare(native, reference, rom, ram, pole, len(pole), [0x500])
    # The CPU emits two feedforward and two feedback coefficients for the
    # stream/voice low-pass. Nonzero inputs and history exercise both taps.
    struct.pack_into("<16h", ram, 0x500, 0x1345, 0x25ae, *([0]*6), -312, -2707, *([0]*6))
    voice_pole = [(0x04170170, 0x200), (0x0b000020, 0x500), (0x0e000170, 0x580),
                  (0x0e010170, 0x580), (0x06170170, 0x1800)]
    compare(native, reference, rom, ram, voice_pole, len(voice_pole), [0x500])
    # Non-integral rate and both first/continuation state transfers.
    ram[0x2000:0x2400] = rng.randbytes(0x400)
    resample = [(0x044002e0, 0x2000), (0x05000580, 0x40000000 | (0x71bf << 14) | (0x2e4 << 2)),
                (0x05000580, (0x91a2 << 14) | (0x2e0 << 2) | 1), (0x06170170, 0x2800)]
    compare(native, reference, rom, ram, resample, len(resample))
    # Two predictor frames with a nonzero tail. Repeat with saved history
    # and a different loop-state address. The last call requests zero frames.
    ram[0x3000:0x3040] = b"".join(struct.pack(">h", rng.randint(-900, 900)) for _ in range(32))
    ram[0x3101:0x3113] = bytes.fromhex("61 81472f63aa095be3 c0 80ff0f01081ee1a4")
    ram[0x3500:0x3520] = rng.randbytes(32)
    decode = [(0x0b000040, 0x3000), (0x04018000, 0x3100),
              (0x01003400, 0x10301200), (0x01003400, 0x00301200), (0x0f000000, 0x3500),
              (0x01003400, 0x20301200), (0x01003400, 0x00000200)]
    compare(native, reference, rom, ram, decode, len(decode))
    # Predictor indexes 8 to 15 take their book from DMEM 0x500 to 0x5ff, the sample buffers (Barn to Cog Land
    # audio task 123,101 decodes a frame with index 15 after a one-predictor book). As in that task, A_RESAMPLE
    # first writes 0x500 to 0x66f from the voice at 0x670 (the prefix of two commands checks those bytes), then a
    # one-predictor book, then A_LOADBUFF puts eight frames at 0x500 (indexes 8 and 9 read the frames themselves),
    # and A_ADPCM decodes them to 0x670, with indexes 8 to 15 and scales 0 to 12.
    ram[0x5000:0x5180] = b"".join(struct.pack(">h", rng.randint(-12000, 12000)) for _ in range(0xc0))
    ram[0x5200:0x5210] = rng.randbytes(16)
    ram[0x5300:0x5320] = b"".join(struct.pack(">h", rng.randint(-3000, 3000)) for _ in range(16))
    ram[0x5400:0x5448] = b"".join(bytes([rng.randint(0, 12) << 4 | index]) + rng.randbytes(8) for index in range(8, 16))
    ram[0x5500:0x5520] = rng.randbytes(32)
    high = [(0x04180170, 0x5000), (0x05005200, 0x20000600), (0x0b000020, 0x5300), (0x04048000, 0x5400),
            (0x01005500, 0x01000170)]
    compare(native, reference, rom, bytearray(ram), high, 2)
    compare(native, reference, rom, ram, high, len(high))
    ram[0x5600:0x5648] = b"".join(bytes([rng.randint(0, 12) << 4 | 12]) + rng.randbytes(8) for _ in range(8))
    # A book of frame f in each window of the command's own history and output. A_LOADBUFF first puts the bytes
    # from before the command at 0x500 to 0x5ff, then the frames at 0x500; the history comes from 0x5a00, and
    # index 0 (0x400) is a book outside the windows. The microcode reads the bytes from before the command for a
    # book in the output of frame f - 1, frame f or a later frame, and the stored samples for one in the history
    # or in the output of frame f - 2 or earlier. With output 0x530 a book straddles two windows. These cases
    # draw from their own generator, so the later cases keep their inputs.
    books = random.Random(1123)
    ram[0x5800:0x5900] = b"".join(struct.pack(">h", books.randint(-3000, 3000)) for _ in range(0x80))
    ram[0x5a00:0x5a20] = b"".join(struct.pack(">h", books.randint(-3000, 3000)) for _ in range(16))
    windows = [
        ("history, frame 0 (one frame, output 0x560, index 11)", 0x560, [11]),
        ("history, frame 2", 0x540, [0, 0, 10, 0]),
        ("frame f", 0x540, [0, 12, 0, 0]),
        ("frame f - 1", 0x540, [0, 0, 12, 0]),
        ("frame f - 2", 0x540, [0, 0, 0, 12]),
        ("frame f + 1", 0x540, [12, 0, 0, 0]),
        ("frame f + 2", 0x540, [0, 14, 0, 0]),
        ("before the history and the history", 0x530, [9, 0, 0, 0]),
        ("the history and frame f", 0x530, [10, 0, 0, 0]),
        ("the history and frame f - 1", 0x530, [0, 10, 0, 0]),
        ("the history and frame f - 2", 0x530, [0, 0, 10, 0]),
        ("frame f and frame f + 1", 0x530, [11, 0, 0, 0]),
        ("frame f - 1 and frame f", 0x530, [0, 11, 0, 0]),
        ("frame f - 2 and frame f - 1", 0x530, [0, 0, 11, 0]),
    ]
    for name, output, indexes in windows:
        frames = len(indexes)
        load = (9 * frames + 7) & ~7
        ram[0x5900:0x5900 + 9 * frames] = b"".join(bytes([books.randint(0, 12) << 4 | index]) + books.randbytes(8)
                                                   for index in indexes)
        commands = [(0x04100000, 0x5800), (0x04000000 | load << 12, 0x5900), (0x0b000020, 0x5300),
                    (0x01005a00, frames * 32 << 16 | (output - 0x500))]
        try:
            compare(native, reference, rom, bytearray(ram), commands, len(commands))
        except AssertionError as error:
            raise AssertionError(f"book in {name}: {error}") from None
    # Every frame with index 12 (0x580) in the command's own output (output 0x550). From frame 3 the book holds
    # stored samples of frames 0 and 1, and the sum of products passes 2^31 and wraps.
    compare(native, reference, rom, bytearray(ram), high[:3] + [(0x04048000, 0x5600), (0x01005500, 0x01000050)], 5)
    # Rising and falling fixed-point envelopes, surround sign reversal, the
    # first-vector pan ramp, and continuation from saved envelope state.
    envelope = [(0x04170000, 0x200), (0x09060200, 0x7ffb2344),
                (0x09040a00, 0xffe58001), (0x09000700, 0x0011beef),
                (0x03011700, 0x4000), (0x03000000, 0x4000), (0x0d000000, 0), (0x062e0000, 0x4300)]
    compare(native, reference, rom, ram, envelope, len(envelope))
    # Rare's voice-count scale saturates the signed integer product before
    # multiplying by its unsigned fractional gain.
    compare(native, reference, rom, ram, [(0x041704e0, 0x200), (0x000004e0, 0x9a83000d)], 2)
    # A_MIXER's loop preloads the following aligned vectors before the previous store.
    compare(native, reference, rom, ram, [(0x041704e0, 0x200), (0x0c00c000, 0x04e004f0)], 2)


def compare_console(directory, native, mp3, rom):
    """Use captured cxd4 task input and compare every RDRAM range it writes."""
    for path in sorted(directory.glob("a*-start.list.gz")):
        name = path.name.split("-")[0]

        def read(part):
            return bytearray(gzip.decompress((directory / f"{name}-{part}.gz").read_bytes()))

        commands = list(struct.iter_unpack(">II", read("start.list")))
        ram = read("start.ram")
        expected = read("end.ram")
        dmem = read("start.dmem") + bytearray(16)
        dmem[:0x800] = rom[0x2c960:0x2d160]
        sp = (Byte * len(dmem)).from_buffer(dmem)
        dram = (Byte * len(ram)).from_buffer(ram)
        writes = set()
        state = None
        for i, (w0, w1) in enumerate(commands):
            opcode = w0 >> 24
            addr = w1 & 0xffffff
            following = commands[i+1][0] >> 24 if i+1 < len(commands) else 255
            if opcode == 8:
                state = addr
            elif opcode == 7:
                if state is None:
                    raise ValueError(f"{name} MP3 block without state")
                # The CPU's native input becomes RSP-owned big-endian PCM in place.
                swap_halves(ram, addr, 0x488)
                mp3(sp, rom[0x2c960:0x2d4b0], ctypes.byref(dram, state), ctypes.byref(dram, addr), w0 & 31)
                swap_halves(ram, addr + 0x480, 8)
                writes.update([(addr, 0x488), (state, 0x440)])
            else:
                typed_table = opcode == 11 and following == 14
                if typed_table:
                    swap_halves(ram, addr, 32)
                status = native(sp, dram, len(ram), w0, w1, following)
                if status:
                    raise ValueError(f"{name} native rejected command {i}: {w0:08x} {w1:08x} ({status})")
                if typed_table:
                    swap_halves(ram, addr, 32)
                if opcode == 6:
                    writes.add((addr & ~7, (((w0 >> 12) & 4095) + 7) & ~7))
                elif opcode in (1, 5):
                    writes.add((w0 & 0xfffff8, 32 if opcode == 1 else 16))
                elif opcode in (14, 3):
                    writes.add((addr & ~7, 8 if opcode == 14 else 80))
        for addr, size in sorted(writes):
            check_bytes(name, ram, expected, addr, addr + size)
        print(f"{name}: {len(commands)} commands, {len(writes)} written RDRAM ranges match cxd4")


def swap_halves(data, start, count):
    for pos in range(start, start + count, 2):
        data[pos], data[pos+1] = data[pos+1], data[pos]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, nargs="?", default=os.environ.get("CONKER_PORT_ROM") or os.environ.get("CONKER_ROM"))
    parser.add_argument("--console-dir", type=Path, help="original cxd4 task snapshots")
    parser.add_argument("--ram", type=Path)
    parser.add_argument("--commands", type=Path)
    parser.add_argument("--prefix", type=int)
    args = parser.parse_args()
    if not args.rom or not args.rom.is_file():
        print("US ROM unavailable")
        sys.exit(77)
    rom = args.rom.read_bytes()
    with tempfile.TemporaryDirectory() as directory:
        lib = Path(directory) / "mixer.so"
        reference = Path(directory) / "original"
        cc = os.environ.get("CC", "cc")
        subprocess.run([cc, "-std=c11", "-O2", "-shared", "-fPIC", "-I", ROOT / "port/include",
                        ROOT / "port/src/audio/audiomixer.c", ROOT / "port/src/audio/audiomp3.c", "-o", lib], check=True)
        subprocess.run([cc, "-std=c11", "-O2", ROOT / "port/tests/audio_rsp_reference.c",
                        ROOT / "viewer/wasm/rsp/rsp.c", "-o", reference], check=True)
        library = ctypes.CDLL(str(lib))
        native = library.port_audioCommand
        native.argtypes = [ctypes.POINTER(Byte)]*2 + [ctypes.c_uint]*4
        fixture(native, reference, rom)
        print("Original microcode agrees on stereo, DMA, mixing, table order, envelopes, reverb, low-pass, resampling and VADPCM")
        if args.console_dir:
            mp3 = library.port_audioMp3Block
            mp3.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint]
            mp3.restype = None
            if not any(args.console_dir.glob("a*-start.list.gz")):
                raise ValueError("no console audio task input")
            compare_console(args.console_dir, native, mp3, rom)
        if args.ram:
            ram = bytearray(args.ram.read_bytes())
            commands = list(struct.iter_unpack("<II", args.commands.read_bytes()))
            count = args.prefix or len(commands)
            if len(ram) != RAM:
                raise ValueError("expected 8 MiB captured RDRAM")
            tables = {w1 & 0xffffff for i, (w0, w1) in enumerate(commands[:count])
                      if w0 == 0x0b000020 and i+1 < len(commands) and commands[i+1][0] >> 24 == 14}
            compare(native, reference, rom, ram, commands, count, tables)
            print(f"actual task: {count}/{len(commands)} commands match in sample DMEM and all RDRAM")


if __name__ == "__main__":
    main()
