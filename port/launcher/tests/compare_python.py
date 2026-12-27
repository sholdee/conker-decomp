#!/usr/bin/env python3
"""Compare the native launcher core (core_probe) with Python play and native_movie.py, byte for byte.

    compare_python.py TEST WORK PROBE [EMULATOR...]

TEST is one of: hashes, floats, json, movie, recovery, session. WORK is an empty folder for this run's files (the
test removes and remakes it). PROBE is the core_probe program; EMULATOR (for example wine) starts it. All inputs are
generated here from fixed seeds; no game file is read or written. The Python side is the real code: play is loaded
with runpy, as port/oracle/test_native_movie.py does, and its movie_state, MOVIE_STATE, unpack_reads and
new_session run with native_movie's RecordJournal, save_session, load_session and load_prefix.
"""
from decimal import Decimal, getcontext
from datetime import datetime
import json
import math
import os
from pathlib import Path
import random
import re
import runpy
import shutil
import struct
import subprocess
import sys

PORT = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
PLAY = runpy.run_path(str(PORT / "tools/play"))
native_movie = PLAY["native_movie"]
canonical_json = PLAY["canonical_json"]
MOVIE_STATE, movie_state, unpack_reads = (PLAY[k] for k in ("MOVIE_STATE", "movie_state", "unpack_reads"))


class Probe:
    def __init__(self, command):
        self.command = command

    def run(self, *args, data=b""):
        result = subprocess.run([*self.command, *map(str, args)], input=data, stdout=subprocess.PIPE,
                                timeout=1800)
        if result.returncode not in (0, 1):
            raise SystemExit(f"core_probe {args[0]} failed with status {result.returncode}")
        return result.stdout, result.returncode


def bits(d):
    return struct.unpack("<Q", struct.pack("<d", d))[0]


def from_bits(u):
    return struct.unpack("<d", struct.pack("<Q", u))[0]


def f32(u):
    return struct.unpack("<f", struct.pack("<I", u))[0]


def f32_bits(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


def next_up(d, steps=1):
    return math.nextafter(d, math.inf) if steps == 1 else next_up(math.nextafter(d, math.inf), steps - 1)


def finite_double(rng):
    while True:
        d = from_bits(rng.getrandbits(64))
        if math.isfinite(d):
            return d


def finite_f32(rng):
    while True:
        x = f32(rng.getrandbits(32))
        if math.isfinite(x):
            return x


def check(condition, text):
    if not condition:
        raise SystemExit("FAIL " + text)


# The Python side of an outcome: "OK ..." or "ERROR message". Errors of json decoding have other texts in Python, so
# only the fact of an error counts for them.
def outcome(function):
    try:
        return "OK " + function()
    except json.JSONDecodeError:
        return "ERROR json"
    except UnicodeDecodeError:
        return "ERROR json"
    except (ValueError, OSError) as error:
        if str(error).startswith("Out of range float values"):
            return "ERROR json"
        return f"ERROR {error}"


EXE = []  # set if the probe is a Windows program


def same_outcome(python, native):
    if EXE:
        native = native.replace("\\\\", "/").replace("\\", "/")
    if python == "ERROR json" or (EXE and python.startswith("ERROR [Errno")):
        return native.startswith("ERROR ")
    return python == native


def test_hashes(work, probe):
    import hashlib
    rng = random.Random(91001)
    messages = [b"", b"abc", bytes(range(256)) * 9] + [rng.randbytes(n) for n in range(0, 300)]
    messages += [rng.randbytes(rng.randrange(300, 70000)) for _ in range(40)]
    out, _ = probe.run("hashes", data=b"".join(m.hex().encode() + b"\n" for m in messages))
    lines = out.decode().splitlines()
    check(len(lines) == len(messages), "hash line count")
    for m, line in zip(messages, lines):
        check(line == f"{hashlib.sha1(m).hexdigest()} {hashlib.sha256(m).hexdigest()}", f"hash of {len(m)} bytes")
    print(f"hashes: {len(messages)} messages match hashlib")


def hard_doubles():
    """Values where the float text is easy to get wrong: the switch to exponent form at 1e-4 and 1e16, the ".0" of
    whole numbers, negative zero, subnormals, powers of two, f32 values widened to double."""
    values = [0.0, -0.0, 5e-324, -5e-324, 2.2250738585072014e-308, 2.225073858507201e-308, 1.7976931348623157e308,
              1e-4, 1e-5, 1e15, 1e16, 1e17, 9999999999999998.0, 0.1, 0.5, 1.0, 100.0, 123456789.0, 2.0 ** 53,
              2.0 ** 53 + 2, 2.0 ** 63, 2.0 ** 64, 1e22, 1e23, 5e-310, 4.9406564584124654e-324, 0.30000000000000004]
    for center in (1e-4, 1e-5, 1e-3, 1e15, 1e16, 1e17, 1.0, 10.0, 0.1):
        d = center
        for _ in range(60):
            d = math.nextafter(d, 0.0)
        for _ in range(120):
            values.append(d)
            d = math.nextafter(d, math.inf)
    values += [2.0 ** e for e in range(-1074, 1024)]
    values += [next_up(2.0 ** e) for e in range(-1074, 1023)]
    values += [math.nextafter(2.0 ** e, 0.0) for e in range(-1073, 1024)]
    values += [from_bits(u) for u in range(1, 2000)]
    values += [from_bits(u) for u in range(0x000FFFFFFFFFFFFF - 1000, 0x0010000000000010)]
    values += [float(i) for i in range(0, 20001)] + [float(2 ** 53 + k) for k in range(-100, 100)]
    # f32 values widened: every power of two, subnormals, the largest, values next to 1e-4, 1e-5 and 1e16.
    values += [f32(u) for u in range(1, 3000)] + [f32(0x7F7FFFFF), f32(0x00800000), f32(0x007FFFFF)]
    values += [2.0 ** e for e in range(-149, 128)]
    for center in (1e-4, 1e-5, 1e16, 1e15, 0.1, 123.456):
        u = f32_bits(center)
        values += [f32(v) for v in range(u - 200, u + 200)]
    values += [float(i) for i in range(16777000, 16777300)]
    return values + [-v for v in values]


def test_floats(work, probe):
    rng = random.Random(91002)
    values = hard_doubles()
    hard = len(values)
    values += [finite_f32(rng) for _ in range(500000)]
    values += [finite_double(rng) for _ in range(500000)]
    # Short decimal values, the common case of a person's file and of game coordinates near whole numbers.
    values += [rng.randrange(-10 ** 9, 10 ** 9) / 10 ** rng.randrange(0, 12) for _ in range(100000)]
    lines = [f"R {bits(v):016x} {repr(v)}" for v in values]
    property_count = len(values) - hard - 100000

    # Read only: texts that repr never writes, each with float()'s answer.
    getcontext().prec = 2000
    reads = []

    def read(text):
        reads.append(f"P {text} {bits(float(text)):016x}")

    for _ in range(40000):
        d = abs(finite_double(rng)) if rng.random() < 0.7 else from_bits(rng.getrandbits(52))  # subnormals too
        up = math.nextafter(d, math.inf)
        if not math.isfinite(up):
            continue
        middle = (Decimal(d) + Decimal(up)) / 2  # exact: the halfway point, which rounds to the even neighbor
        read(f"{middle:e}")
        tiny = Decimal(10) ** (middle.adjusted() - 900)
        read(f"{middle + tiny:e}")  # past 800 digits, just above halfway
        read(f"{middle - tiny:e}")
        read(f"{Decimal(d):e}")  # the exact value of the double, up to 767 digits
    for _ in range(60000):
        digits = "".join(rng.choice("0123456789") for _ in range(rng.randrange(1, 40)))
        digits = digits.lstrip("0") or "0"
        exponent = rng.randrange(-360, 330)
        form = rng.randrange(3)
        if form == 0:
            read(f"{digits}e{exponent}")
        elif form == 1:
            read(f"{digits[0]}.{digits[1:] or '0'}E{exponent:+d}")
        else:
            cut = rng.randrange(1, len(digits) + 1)
            read(f"-{digits[:cut]}.{digits[cut:] or '0'}")
    for text in ("0", "-0", "0.0", "-0.0", "0e0", "0e999999999999", "1e400", "-1e400", "1e-400", "1e308", "1.8e308",
                 "1.7976931348623157e308", "1.7976931348623158e308", "1.7976931348623159e308",
                 "2.4703282292062327e-324", "2.4703282292062328e-324", "2.4703282292062327208828439643e-324",
                 "4.9406564584124654e-324", "2.2250738585072011e-308", "2.2250738585072012e-308",
                 "9007199254740993", "9007199254740993.0000000000000000001", "9007199254740995",
                 "1" + "0" * 400 + "e-400", "0." + "0" * 400 + "1e400", "1" * 1000, "1e-99999999999999999999",
                 "123456789012345678901234567890e-30", "0.1e1", "100e-2"):
        read(text)
    work.joinpath("floats.txt").write_text("\n".join(lines + reads) + "\n")
    out, status = probe.run("floats", data=work.joinpath("floats.txt").read_bytes())
    text = out.decode()
    print(text, end="")
    check(status == 0 and f"checked {len(lines) + len(reads)} mismatches 0" in text, "float texts differ")
    print(f"floats: repr and read back of {property_count} random f32 and double values, {hard} chosen values and "
          f"100000 short decimals, and {len(reads)} read-only texts, match Python")


def random_value(rng, depth=0):
    kind = rng.randrange(9 if depth < 4 else 6)
    if kind == 0:
        return rng.choice([None, True, False])
    if kind == 1:
        return rng.randrange(-2 ** 63, 2 ** 63)
    if kind == 2:
        return rng.choice([finite_double(rng), finite_f32(rng), rng.randrange(-999, 999) / 8, -0.0])
    if kind in (3, 4, 5):
        return random_string(rng)
    if kind in (6, 7):
        return [random_value(rng, depth + 1) for _ in range(rng.randrange(0, 5))]
    return {random_string(rng) if rng.random() < 0.7 else rng.choice(["a", "B", "\U0001F600", "\ue000", "é"]):
            random_value(rng, depth + 1) for _ in range(rng.randrange(0, 5))}


def random_string(rng):
    alphabet = ["a", "Z", " ", "\"", "\\", "/", "\n", "\x00", "\x1f", "\x7f", "\x80", "é", "\u2028", "\ud7ff",
                "\ue000", "\uffff", "\U0001F600", "\U0010FFFF", "\ud800", "\udfff", "\t", "\b", "\f", "\r"]
    return "".join(rng.choice(alphabet) for _ in range(rng.randrange(0, 8)))


def python_json(data, strict):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            if key in result:
                raise ValueError("duplicate key")
            result[key] = value
        return result
    def run():
        value = json.loads(data.decode("utf-8"), object_pairs_hook=unique if strict else None)
        return json.dumps(value, sort_keys=True, separators=(",", ":"), allow_nan=False)
    try:
        return outcome(run)
    except RecursionError:
        return "ERROR json"


def test_json(work, probe):
    rng = random.Random(91003)
    cases = [  # (text, a known difference: Python accepts an integer that does not fit in 64 bits)
        b'{}', b'[]', b' \t\r\n{"b":1,"a":[1,2.5,"x"]} \n', b'{"a":1,"a":2}', b'"\\u00e9\\ud83d\\ude00"', b'"\\ud800"',
        b'"\\udc00\\ud800"', b'"\\ud800\\u0041"', b'"\\ud800\\udbff"', b'"\\uD83D\\uDE00"', b'"\\ud83d"', b'"\\ud83d\\u"',
        b'"\\x"', b'"a\x01"', b'"\x7f"', '"é\u2028"'.encode(), b'"\xc3\x28"', b'"\xed\xa0\x80"', b'"\xf4\x90\x80\x80"',
        b'"\xc0\xaf"', b'\xef\xbb\xbf{}', b'NaN', b'Infinity', b'-Infinity', b'[NaN]', b'nan', b'-0', b'-0.0', b'0e5',
        b'1E5', b'1e-0', b'1.5e+3', b'01', b'1.', b'.5', b'-', b'1e', b'1e+', b'[1,]', b'{"a":1,}', b'{,}', b'[', b'{"a"}',
        b'{"a" : 1 , "b" : [ ] }', b'{1:2}', b'"\\/"', b'tru', b'true false', b'null', b'', b' ', b'9223372036854775807',
        b'-9223372036854775808', b'1' * 400 + b'.5', b'0.' + b'0' * 400 + b'1', b'[' * 400 + b']' * 400,
        b'{"k\\u0000":"\\u001f"}', b'{"\\ud83d\\ude00":1,"\\uffff":2,"\\ue000":3,"z":4,"\\u00e9":5}', b'"\t"',
        b'[1e400]', b'[-1e400]', b'[1.7976931348623157e308]', b'[5e-324, 2.5e-324, 2.4e-324]', b'[1.0, 1, true]',
    ]
    bigint = [b'9223372036854775808', b'-9223372036854775809', b'[' + b'9' * 30 + b']', b'{"a":-' + b'1' * 25 + b'}']
    for _ in range(3000):
        value = random_value(rng)
        text = json.dumps(value, ensure_ascii=rng.random() < 0.5, indent=rng.choice([None, 0, 2]),
                          sort_keys=rng.random() < 0.3)
        cases.append(text.encode("utf-8", "surrogatepass"))  # a lone surrogate in raw form is refused by both
    files = []
    for i, data in enumerate(cases + bigint):
        path = work / f"j{i}.json"
        path.write_bytes(data)
        files.append(path.relative_to(work).as_posix())
    (work / "list.txt").write_text("\n".join(files) + "\n")
    compared = 0
    for strict in (0, 1):
        out, _ = probe.run("json", strict, "list.txt")
        native = out.decode("ascii").splitlines()
        check(len(native) == len(files), "json line count")
        for i, data in enumerate(cases):
            python = python_json(data, strict)
            if python.startswith("ERROR"):
                check(native[i].startswith("ERROR"), f"json case {data[:60]!r}: Python refuses, native {native[i][:80]}")
            else:
                check(native[i] == python, f"json case {data[:60]!r}: Python {python[:80]}, native {native[i][:80]}")
            compared += 1
        for i, data in enumerate(bigint, len(cases)):
            check(python_json(data, strict).startswith("OK") and native[i].startswith("ERROR"),
                  f"json integer outside 64 bits {data[:40]!r}")
    print(f"json: {compared} parse and canonical writes match Python; {len(bigint)} integers past 64 bits refused")


# Game states with hard floats: f32 bits widened to double, as play's struct.unpack("<4i3f") gives them.
HARD_F32 = [0x00000000, 0x80000000, 0x00000001, 0x007FFFFF, 0x00800000, 0x7F7FFFFF, 0xFF7FFFFF, 0x3F800000,
            0x4B800000, 0x4B800001, 0x42F6E979, 0xC2F6E979]
for _center in (1e-4, 1e-5, 1e16, 1e15, 0.1):
    HARD_F32 += [f32_bits(_center) + k for k in range(-3, 4)]


def game_state(rng, level=None, f=None):
    level = rng.randrange(0, 69) if level is None else level
    player = f or [rng.choice(HARD_F32) if rng.random() < 0.6 else rng.getrandbits(32) & 0xFF7FFFFF for _ in range(3)]
    return struct.pack("<4i3I", level, rng.randrange(0, 256), rng.randrange(0, 12), rng.randrange(0, 3), *player)


def random_pad(rng):
    return [rng.choice([0, 0x8000, 0x4000, 0xff3f, 0x0020, rng.getrandbits(16) & 0xff3f]),
            rng.randrange(-80, 81), rng.randrange(-80, 81)]


def device_changes(rng, count):
    """Version 6: the device changes reported with each of `count` states, increasing ordinals."""
    ordinal, rows = rng.randrange(0, 50), []
    for i in range(count):
        row = []
        if i and rng.random() < 0.3:
            for _ in range(rng.randrange(1, 4)):
                ordinal += rng.randrange(1, 9)
                row.append(ordinal)
        rows.append(row)
    if rng.random() < 0.2 and count > 1:
        rows[-1].append((1 << 32) - 1)  # the last ordinal of the 32-bit count
    return rows
def random_sample(rng, version, boot_ports):
    """A sample of a movie of that version: one pad, or four ports with None for a port that does not answer."""
    if version < native_movie.PORTS_VERSION:
        return random_pad(rng)
    pads = [None if rng.random() < (0.15 if boot_ports >> port & 1 else 0.7) else random_pad(rng)
            for port in range(4)]
    return pads if version < native_movie.LOOK_VERSION else [*pads, random_look(rng, pads)]


def random_look(rng, pads):
    """Version 8: the look input of a sample."""
    if rng.random() < 0.4:
        return None
    entry = []
    for pad in pads:
        entry += [0, 0, 0] if pad is None else [rng.randrange(-80, 81), rng.randrange(-80, 81), rng.randrange(16) & pad[0]]
    entry += [rng.choice([0, 1, -1, 32767, -32767, rng.randrange(-900, 901)]) for _ in range(2)]
    if rng.random() < 0.2:
        entry += random_percent(rng)
    return entry if any(entry) else None


def random_percent(rng):
    return [rng.choice([-1, 1]) * rng.randrange(10, 401) for _ in range(5)]


def look_fields(rng, version, states):
    """The fields of a specification of version 8."""
    if version < native_movie.LOOK_VERSION:
        return {}
    return dict(look=dict(revision=native_movie.LOOK_REVISION, features=rng.randrange(1, 4), percent=random_percent(rng)),
                views=[list(struct.unpack("<6f", struct.pack("<6I", *(rng.getrandbits(32) & 0xFF7FFFFF for _ in range(6)))))
                       for _ in range(states)])


def movie_specs(rng):
    """Sessions with the views, versions and parents that play writes, and some that the checks refuse."""
    blank = b"\xff" * 2048
    specs = []
    for i in range(64):
        seed = blank if i % 3 == 0 else rng.randbytes(2048)
        parent = None if seed == blank else rng.choice([native_movie.PLAYER_SAVE, rng.randbytes(32).hex()])
        view = rng.choice([None, None, (292, 216), (146, 81), (16, 9), (3, 2), (1920, 1200), (73, 45)])
        version = (rng.choice([8, 8, 7, 7, 7, 6, 6, 3, 1, 2]) if view is None or rng.random() < 0.8
                   else rng.choice([3, 6, 7, 8]))
        if version < 3:
            version = 2 if view and view != (292, 216) else 1
        boot_ports = rng.choice([1, 1, 3, 5, 9, 15, 11]) if version >= native_movie.PORTS_VERSION else None
        paks = boot_ports & rng.choice([0, 0, 1, 2, 0xF, 0xA]) if version >= native_movie.PAKS_VERSION else None
        n = rng.randrange(1, 40)
        states = [game_state(rng) for _ in range(n + 1)]
        pads = [random_sample(rng, version, boot_ports or 1) for _ in range(n)]
        spec = dict(seed=seed.hex(), final=rng.randbytes(2048).hex(), parent=parent, view=view,
                    version=version, boot_ports=boot_ports, paks=paks, states=[s.hex() for s in states], pads=pads,
                    **look_fields(rng, version, n + 1))
        if version >= native_movie.AUDIO_VERSION:
            # The game reports a change only on its audio path.
            changes = device_changes(rng, n + 1)
            audio = rng.random() < 0.7
            spec.update(audio=audio, device=changes if audio else [[] for _ in changes])
        specs.append(spec)
    refused = []
    base = next(spec for spec in specs if spec["version"] == 3)
    four = next(spec for spec in specs if spec["version"] == native_movie.PORTS_VERSION and len(spec["pads"]) > 5)
    for change in ("ports_count", "ports_pad", "ports_stick", "ports_bare", "boot_none", "boot_port2", "boot_big",
                   "paks_outside", "paks_big", "paks_negative", "version_4", "version_5"):
        spec = json.loads(json.dumps(four))
        if change == "ports_count":
            spec["pads"][1] = spec["pads"][1][:3]
        elif change == "ports_pad":
            spec["pads"][2][3] = [0x00C0, 0, 0]
        elif change == "ports_stick":
            spec["pads"][3][1] = [0, 0, -81]
        elif change == "ports_bare":
            spec["pads"][0] = [0, 0, 0]
        elif change == "boot_none":
            spec["boot_ports"] = 0
        elif change == "boot_port2":
            spec["boot_ports"] = 2
        elif change == "boot_big":
            spec["boot_ports"] = 31
        elif change == "version_4":  # the four ports of a branch before version 7, never written by a player build
            spec["version"] = 4
        elif change == "version_5":  # the paks of that branch
            spec["version"] = 5
        elif change == "paks_outside":
            spec["boot_ports"], spec["paks"] = 1, 3
        elif change == "paks_big":
            spec["paks"] = 17
        elif change == "paks_negative":
            spec["paks"] = -1
        refused.append(spec)
    # Version 8: the look input.
    looks = next(spec for spec in specs if spec["version"] == native_movie.LOOK_VERSION and len(spec["pads"]) > 5)
    zero = [0] * 14
    for change in ("missing", "bare", "zero", "short", "stick", "button", "absent", "mouse", "percent", "percent_4", "bool", "revision_0",
                   "revision_1", "revision_old", "revision_new", "revision_15", "features", "start_percent",
                   "start_percent_4", "view_short", "view_nan"):
        spec = json.loads(json.dumps(looks))
        spec["pads"][2] = [[0x8000, 0, 0], None, [2, 0, 0], None, None]
        entry = {"missing": None, "zero": zero, "short": [1] * 13, "stick": [81] + zero[1:], "button": [0, 0, 1] + zero[3:],
                 "absent": [0, 0, 0, 5] + zero[4:], "mouse": zero[:12] + [32768, 0], "percent": zero + [100, 9, 100, 100, 100],
                 "percent_4": zero + [100] * 4, "bool": [True] + zero[1:]}.get(change)
        spec["pads"][2][4] = entry
        if change == "missing":
            spec["pads"][2].pop()
        elif change == "bare":
            spec["pads"][2] = [0, 0, 0]
        elif change.startswith("revision"):
            spec["look"]["revision"] = {"revision_old": native_movie.LOOK_REVISION - 1,
                                        "revision_new": native_movie.LOOK_REVISION + 1}.get(change) or int(change.split("_")[1])
            if change == "revision_15":
                spec["look"]["percent"].pop()  # it had four speeds
        elif change == "features":
            spec["look"]["features"] = 0
        elif change == "start_percent":
            spec["look"]["percent"][1] = 401
        elif change == "start_percent_4":
            spec["look"]["percent"].pop()
        elif change == "view_short":
            spec["views"][1].pop()
        elif change == "view_nan":
            spec["views"][1][3] = 1e39
        refused.append(spec)
    for change in ("level", "pad", "stick", "last_pad", "parent", "blank_parent", "view", "view_widest", "nan", "inf", "final", "empty"):
        spec = json.loads(json.dumps(base))
        if change == "level":
            spec["states"][3] = game_state(rng, level=69).hex()
        elif change == "pad":
            spec["pads"][2] = [0x00C0, 0, 0]
        elif change == "stick":
            spec["pads"][4] = [0, 81, 0]
        elif change == "last_pad":
            spec["pads"][-1] = [0x0001, 0, 0]
            spec["pads"][-1] = [0x00C0, 0, 0]
        elif change == "parent":
            spec["parent"] = "A" * 64
        elif change == "blank_parent":
            spec["parent"] = None
        elif change == "view":
            spec["view"] = [21, 9]
        elif change == "view_widest":
            spec["view"] = [292, 162]  # the widest shape is stored as [146, 81] only
        elif change == "nan":
            spec["states"][2] = game_state(rng, f=[0x7FC00000, 0, 0]).hex()
        elif change == "inf":
            spec["states"][-1] = game_state(rng, f=[0, 0x7F800000, 0]).hex()
        elif change == "final":
            spec["final"] = spec["final"][:-2]
        elif change == "empty":
            spec["states"], spec["pads"] = spec["states"][:1], []
        refused.append(spec)
    # Version 6: device changes that the journal refuses, and a change in an older version. (The game sends 32-bit
    # ordinals, so a larger one or another type reaches only the movie and journal readers, tested below.)
    base = next(spec for spec in specs if spec["version"] == native_movie.AUDIO_VERSION and len(spec["pads"]) > 4 and
                spec["audio"])
    for change in ("device_order", "device_repeat", "device_old", "device_first", "device_silent"):
        spec = json.loads(json.dumps(base))
        rows = spec["device"]
        if change == "device_order":
            rows[2] = [20, 10]
        elif change == "device_repeat":
            rows[1], rows[3] = [100], [100]
        elif change == "device_first":  # a change before the first read
            rows[0], rows[1:] = [5], [[] for _ in rows[1:]]
        elif change == "device_silent":  # a change without the audio path
            spec["audio"] = False
            rows[1], rows[2:] = [5], [[] for _ in rows[2:]]
        else:
            spec["version"] = 3
            del spec["audio"]
            rows[1], rows[2:] = [5], [[] for _ in rows[2:]]
        refused.append(spec)
    return specs, refused


def python_record(spec, directory):
    def run():
        seed, final = bytes.fromhex(spec["seed"]), bytes.fromhex(spec["final"])
        view = native_movie.wide_view(spec["view"]) if spec["view"] else None
        (directory / "start.eep").write_bytes(seed)
        with native_movie.RecordJournal(directory, spec["parent"], seed) as journal:
            journal.view, journal.version = view, spec["version"]
            journal.audio = spec.get("audio", False)
            journal.boot_ports = 1 if spec.get("boot_ports") is None else spec["boot_ports"]
            journal.paks = spec.get("paks") or 0
            looks = spec["version"] >= native_movie.LOOK_VERSION
            if looks:
                native_movie.check_look(spec["look"])
                journal.look = spec["look"]
            kept = []
            confirmed, pad, n, device = bytearray(), None, 0, []
            for i, raw in enumerate(bytes.fromhex(s) for s in spec["states"]):
                state = movie_state(*MOVIE_STATE.unpack(raw))
                if looks:
                    state["view"] = spec["views"][i]
                changes = spec["device"][i] if "device" in spec else []
                journal.boundary(state, pad, *[changes] if changes else [])
                device.extend([i, k] for k in changes)
                if i == len(spec["pads"]):
                    break
                # play's movie_play: the sample's live words follow the state (read_struct).
                pad = spec["pads"][i]
                native_movie.check_pads(pad, spec["version"])
                words = native_movie.pad_words(pad, spec["version"])
                kept.append((state, pad))
                confirmed += raw
                confirmed += struct.pack(f"<{len(words)}I", *words)
                n += 1
            # Python play writes no version 8, so its reads have no look input.
            samples, states = ([pad for _, pad in kept], [state for state, _ in kept]) if looks else \
                unpack_reads(confirmed, spec["version"])
            endpoint = dict(pad_count=n, state=state)
        native_movie.save_session(directory, spec["parent"], samples, states, endpoint, final, seed, view,
                                  spec["version"], spec.get("audio", False), device,
                                  1 if spec.get("boot_ports") is None else spec["boot_ports"], spec.get("paks") or 0, spec.get("look"))
        return ""
    return outcome(run).rstrip()


def tree(directory):
    return {p.name: p.read_bytes() for p in sorted(directory.iterdir())} if directory.is_dir() else {}


def record_both(work, probe, specs, tag):
    lines, results = [], []
    for i, spec in enumerate(specs):
        for side in ("py", "c"):
            (work / f"{tag}{i}-{side}").mkdir()
        (work / f"{tag}{i}.spec").write_text(json.dumps(spec))
        lines.append(f"{tag}{i}.spec\t{tag}{i}-c")
        results.append(python_record(spec, work / f"{tag}{i}-py"))
    (work / f"{tag}-list.txt").write_text("\n".join(lines) + "\n")
    out, _ = probe.run("record", f"{tag}-list.txt")
    native = out.decode().splitlines()
    check(len(native) == len(specs), "record line count")
    for i, (python, c) in enumerate(zip(results, native)):
        check(same_outcome(python, c), f"record {tag}{i}: Python {python!r}, native {c!r}")
        a, b = tree(work / f"{tag}{i}-py"), tree(work / f"{tag}{i}-c")
        check(a.keys() == b.keys(), f"record {tag}{i}: files {sorted(a)} and {sorted(b)}")
        for name in a:
            check(a[name] == b[name], f"record {tag}{i}: {name} differs")
    return results


def test_movie(work, probe):
    rng = random.Random(91004)
    specs, refused = movie_specs(rng)
    results = record_both(work, probe, specs, "m")
    check(all(r == "OK" for r in results), f"a valid session was refused: {results}")
    results = record_both(work, probe, refused, "r")
    check(all(r.startswith("ERROR") for r in results), f"a refused session was accepted: {results}")
    # The journal of each session holds hard floats; their text must be what Python wrote.
    floats = sum((work / f"m{i}-py" / native_movie.JOURNAL_NAME).read_text().count(".") for i in range(len(specs)))

    # load_session on the sessions and on changed copies. A changed copy with a new digest tests the checks behind
    # the digest.
    folders = []
    for i in range(len(specs)):
        folders.append(work / f"m{i}-py")
    movie = json.loads((work / "m0-py/native-movie.json").read_text())

    def variant(name, change, redigest=True, base="m0-py"):
        folder = work / f"v-{name}"
        shutil.copytree(work / base, folder)
        value = json.loads((work / base / "native-movie.json").read_text())
        change(value)
        if redigest and "movie_sha256" in value:
            del value["movie_sha256"]
            value["movie_sha256"] = native_movie.sha256(canonical_json(value))
        data = value if isinstance(value, bytes) else canonical_json(value)
        (folder / "native-movie.json").write_bytes(data)
        folders.append(folder)

    variant("digest", lambda m: m.update(level=1), redigest=False)
    variant("extra", lambda m: m.update(extra=1))
    variant("version", lambda m: m.update(version=6))
    variant("paks_out", lambda m: m.update(paks=16))
    variant("ports_old", lambda m: m.update(boot_ports=1))
    variant("bool", lambda m: m.update(version=True))
    variant("rom", lambda m: m.update(rom_sha1="0" * 40))
    variant("final", lambda m: m.update(final_sha256="F" * 64))
    variant("samples", lambda m: m.update(samples={}))
    variant("count", lambda m: m["endpoint"].update(pad_count=999))
    variant("sample", lambda m: m["samples"].__setitem__(0, [0, 0, 81]))
    variant("sample_type", lambda m: m["samples"].__setitem__(0, "pad"))
    variant("state", lambda m: m["states"][0].update(level=True))
    variant("player_int", lambda m: [s.update(player=[1, -2, 3]) for s in m["states"]])
    variant("player_big", lambda m: m["states"][0].update(player=[3.5e38, 0.0, 0.0]))
    variant("view", lambda m: m.update(view_aspect=[16, 9]))
    variant("view_widest", lambda m: m.update(view_aspect=[146, 81]))
    variant("view_window", lambda m: m.update(view_aspect=[1168, 657]))
    variant("view_large", lambda m: m.update(view_aspect=[65481, 36347]))
    variant("view_old", lambda m: m.update(view_aspect=[16, 9], version=1))
    variant("parent", lambda m: m.update(parent_movie_sha256=7))
    # Version 6: the audio fields, in a movie with device changes.
    audio = next(f"m{i}-py" for i, spec in enumerate(specs)
                 if spec["version"] == native_movie.AUDIO_VERSION and any(spec["device"][1:]))
    for name, change in (("ok", lambda m: None), ("audio_missing", lambda m: m.pop("audio")),
                         ("audio_off", lambda m: m.update(audio=False)),
                         ("audio_int", lambda m: m.update(audio=1)), ("device_missing", lambda m: m.pop("device")),
                         ("device_object", lambda m: m.update(device={})),
                         ("device_pair", lambda m: m["device"].__setitem__(0, [1])),
                         ("device_read", lambda m: m["device"].__setitem__(0, [10 ** 6, 1])),
                         ("device_back", lambda m: m["device"].append([m["device"][0][0], 0])),
                         ("device_ordinal", lambda m: m["device"].__setitem__(-1, [m["device"][-1][0], 1 << 32])),
                         ("device_first", lambda m: m["device"].__setitem__(0, [0, m["device"][0][1]])),
                         ("version_5", lambda m: m.update(version=5)),
                         ("version_3", lambda m: m.update(version=3)),
                         ("version_3_device", lambda m: (m.update(version=3), m.pop("audio")))):
        variant(f"audio-{name}", change, base=audio)
    # Version 8: the look input in the readers.
    looks = next(f"m{i}-py" for i, spec in enumerate(specs) if spec["version"] == native_movie.LOOK_VERSION)
    for name, change in (("ok", lambda m: None), ("missing", lambda m: m.pop("look")),
                         ("extra", lambda m: m["look"].update(x=1)), ("old", lambda m: m.update(version=7)),
                         ("next", lambda m: m.update(version=9)), ("percent", lambda m: m["look"].update(percent=[1.5] * 5)),
                         ("entry", lambda m: m["samples"][0].__setitem__(4, {})),
                         ("state", lambda m: m["states"][0].pop("view")),
                         ("view", lambda m: m["states"][0].update(view=[1, 2, 3, 4, 5, None]))):
        variant(f"look-{name}", change, base=looks)
    shutil.copytree(work / "m0-py", work / "v-noeep")
    (work / "v-noeep/final.eep").unlink()
    folders.append(work / "v-noeep")
    shutil.copytree(work / "m0-py", work / "v-dup")
    text = (work / "v-dup/native-movie.json").read_bytes()
    (work / "v-dup/native-movie.json").write_bytes(b'{"version":3,' + text[1:])
    folders.append(work / "v-dup")
    # Repeated keys at two levels: Python's read_json names the inner one, because its hook runs on inner objects first.
    shutil.copytree(work / "m0-py", work / "v-dup-nested")
    text = (work / "v-dup-nested/native-movie.json").read_bytes()
    text = b'{"version":3,' + text[1:].replace(b'"endpoint":{', b'"endpoint":{"pad_count":0,', 1)
    (work / "v-dup-nested/native-movie.json").write_bytes(text)
    folders.append(work / "v-dup-nested")
    shutil.copytree(work / "m0-py", work / "v-spaced")
    (work / "v-spaced/native-movie.json").write_text(json.dumps(movie, indent=1))  # not canonical, still valid
    folders.append(work / "v-spaced")
    # The known difference (launcher/json.h): an integer coordinate past 64 bits. Python loads it, native refuses.
    known = len(folders)
    variant("player_huge", lambda m: m["states"][0].update(player=[10 ** 20, 0, 0]))
    (work / "load.txt").write_text("\n".join(f.relative_to(work).as_posix() for f in folders) + "\n")
    out, _ = probe.run("load", "load.txt")
    native = out.decode().splitlines()
    check(len(native) == len(folders), "load line count")
    accepted = 0
    for k, (folder, c) in enumerate(zip(folders, native)):
        python = outcome(lambda: json.dumps(native_movie.load_session(folder.relative_to(work)), sort_keys=True,
                                            separators=(",", ":"), allow_nan=False))
        if k >= known:
            check(python.startswith("OK") and c.startswith("ERROR"), f"known difference {folder.name}: {python[:60]}")
            continue
        check(same_outcome(python, c), f"load {folder.name}: Python {python[:120]!r}, native {c[:120]!r}")
        accepted += python.startswith("OK")
    print(f"movie: {len(specs)} recorded sessions byte-identical (start.eep, journal, final.eep, native-movie.json; "
          f"{floats} float texts), {len(refused)} refused alike, load_session agrees on {known} folders "
          f"({accepted} accepted); the integer coordinate past 64 bits is refused (known difference)")


def test_recovery(work, probe):
    rng = random.Random(91005)
    sources = []
    for i, (view, version, parent_kind) in enumerate([(None, 3, None), ((16, 9), 3, "save"), (None, 1, "hex"),
                                                       ((3, 2), 2, None), (None, 6, None), ((16, 9), 6, "save"),
                                                       (None, 7, None), ((16, 9), 7, "hex"), (None, 8, None)]):
        seed = b"\xff" * 2048 if parent_kind is None else rng.randbytes(2048)
        parent = {None: None, "save": native_movie.PLAYER_SAVE, "hex": rng.randbytes(32).hex()}[parent_kind]
        n = 6
        boot_ports = 0xB if version >= native_movie.PORTS_VERSION else None
        spec = dict(seed=seed.hex(), final=rng.randbytes(2048).hex(), parent=parent, view=view, version=version,
                    boot_ports=boot_ports, paks=0x3 if version >= native_movie.PAKS_VERSION else None,
                    states=[game_state(rng).hex() for _ in range(n + 1)],
                    pads=[random_sample(rng, version, boot_ports or 1) for _ in range(n)],
                    **look_fields(rng, version, n + 1))
        if version >= native_movie.AUDIO_VERSION:
            spec.update(audio=i % 4 != 1, device=[[], [3, 7], [], [9], [], [], [12, 15, 16]] if i % 4 != 1 else
                        [[] for _ in range(n + 1)])
        folder = work / f"src{i}"
        folder.mkdir()
        check(python_record(spec, folder) == "OK", "recording for the recovery test")
        sources.append(folder)
    # Every truncation of each journal, as a crash leaves it, and some damaged middles.
    folders = []
    for i, source in enumerate(sources):
        journal = (source / native_movie.JOURNAL_NAME).read_bytes()
        cuts = [(f"cut{n}", journal[:n]) for n in range(len(journal) + 1)]
        lines = journal.splitlines(keepends=True)
        cuts += [("swap", b"".join([lines[0], lines[2], lines[1], *lines[3:]])),
                 ("blankline", b"".join([lines[0], lines[1], b"\n", *lines[2:]])),
                 ("crlf", journal.replace(b"\n", b"\r\n")),
                 ("spaced", lines[0] + lines[1].replace(b",", b", ") + b"".join(lines[2:])),
                 ("header", lines[0].replace(b"incomplete", b"complete") + b"".join(lines[1:])),
                 ("dup", lines[0] + lines[1][:-2] + b',"pad_count":0}\n' + b"".join(lines[2:])),
                 ("nullpad", b"".join(lines[:3]) + re.sub(rb'"previous_pad":\[[^]]*\]', b'"previous_pad":null',
                                                          lines[3]) + b"".join(lines[4:])),
                 ("bom-header", b"\xef\xbb\xbf" + journal),
                 ("device-in-old", lines[0] + lines[1] + lines[2][:-2] + b',"device":[1]}\n' + b"".join(lines[3:])),
                 ("device-back", journal.replace(b'"device":[9]', b'"device":[2]')),
                 ("device-empty", journal.replace(b'"device":[9]', b'"device":[]')),
                 ("device-first", lines[0] + lines[1].replace(b"{", b'{"device":[1],', 1) + b"".join(lines[2:])),
                 ("bom-row", lines[0] + b"\xef\xbb\xbf" + b"".join(lines[1:])),
                 ("surrogate-row", lines[0] + lines[1] + lines[2][:-2] + b',"x":"\xed\xa0\x80"}\n' +
                  b"".join(lines[3:])),
                 ("noeep", journal),
                 ("huge", lines[0] + lines[1] + re.sub(rb'"player":\[[^]]*\]', b'"player":[100000000000000000000,0,0]',
                                                       lines[2]) + b"".join(lines[3:]))]
        for name, data in cuts:
            folder = work / f"t{i}-{name}"
            folder.mkdir()
            if name != "noeep":
                shutil.copy(source / "start.eep", folder / "start.eep")
            (folder / native_movie.JOURNAL_NAME).write_bytes(data)
            folders.append(folder)
    (work / "prefix.txt").write_text("\n".join(f.relative_to(work).as_posix() for f in folders) + "\n")
    out, _ = probe.run("prefix", "prefix.txt")
    native = out.decode().splitlines()
    check(len(native) == len(folders), "prefix line count")
    accepted = 0
    for folder, c in zip(folders, native):
        python = outcome(lambda: json.dumps(native_movie.load_prefix(folder.relative_to(work)), sort_keys=True,
                                            separators=(",", ":"), allow_nan=False))
        if folder.name.endswith("-huge"):  # the known difference of launcher/json.h
            check(python.startswith("OK") and c.startswith("ERROR"), f"known difference {folder.name}: {python[:60]}")
            continue
        check(same_outcome(python, c), f"prefix {folder.name}: Python {python[:160]!r}, native {c[:160]!r}")
        accepted += python.startswith("OK")
    check(accepted > 6 * 6, "too few truncations recovered")

    # A recovery as play saves it after the replay of the prefix matched: recovery.json, start.eep, final.eep and
    # native-movie.json, with the journal's parent and version.
    recoveries = []
    chosen = [f for f in folders if "cut" in f.name][::37]
    for k, folder in enumerate(chosen):
        python_dir, native_dir = work / f"rec-{folder.name}-py", work / f"rec-{folder.name}-c"
        python_dir.mkdir()
        native_dir.mkdir()

        def run(folder=folder.relative_to(work), python_dir=python_dir, polls=1000 + k):
            replay = native_movie.load_prefix(folder)
            seed = native_movie.verified_image(folder / "start.eep", replay["seed_sha256"])
            (python_dir / "start.eep").write_bytes(seed)
            # The two lines of play's launch() that write the receipt.
            receipt = {key: replay[key] for key in ("confirmed_prefix_sha256", "discarded_tail_bytes")}
            receipt.update(version=1, recovered_pad_count=polls)
            (python_dir / "recovery.json").write_bytes(canonical_json(receipt))
            view = native_movie.wide_view(replay["view_aspect"]) if "view_aspect" in replay else None
            native_movie.save_session(python_dir, replay["parent_movie_sha256"], replay["samples"], replay["states"],
                                      replay["endpoint"], b"\x5a" * 2048, seed, view, replay["version"],
                                      replay.get("audio", False), replay.get("device"), replay.get("boot_ports", 1),
                                      native_movie.movie_paks(replay), replay.get("look"))
            return ""
        recoveries.append((outcome(run).rstrip(), python_dir, native_dir))
    (work / "recover.txt").write_text("".join(f"{f.relative_to(work).as_posix()}\t{r[2].relative_to(work).as_posix()}"
                                              f"\t{1000 + k}\n" for k, (f, r) in enumerate(zip(chosen, recoveries))))
    out, _ = probe.run("recover", "recover.txt")
    native = out.decode().splitlines()
    saved = 0
    check(len(native) == len(recoveries), "recover line count")
    for (python, python_dir, native_dir), c in zip(recoveries, native):
        check(same_outcome(python, c), f"recover {python_dir.name}: Python {python!r}, native {c!r}")
        check(tree(python_dir) == tree(native_dir), f"recover {python_dir.name}: files differ")
        saved += python == "OK"
    print(f"recovery: load_prefix agrees on {len(folders)} journals ({accepted} recovered, every truncation of 9 "
          f"journals and 15 damaged forms each, the coordinate past 64 bits refused as known); {saved} recoveries saved byte-identical files")


def test_session(work, probe):
    when = int(datetime(2026, 12, 20, 13, 5, 9).timestamp())
    names = []
    for _ in range(3):
        names.append(PLAY["new_session"](work / "py", datetime.fromtimestamp(when)).name)
    out, _ = probe.run("session", "c", when, 3)
    check(out.decode().splitlines() == names, f"session names {out!r} and {names}")
    check(sorted(p.name for p in (work / "c").iterdir()) == sorted(names), "session folders")
    if probe.command[-1].endswith(".exe"):
        # Python 3.12.4 and later make the folder of os.mkdir(path, 0o700) owner-only on Windows.
        want = "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;FA;;;OW)"
        acls = {probe.run("acl", f"c/{n}")[0].decode().strip() for n in names}
        probe.run("plainmkdir", "plain")
        plain = probe.run("acl", "plain")[0].decode().strip()
        world = ";WD)"  # an entry for Everyone
        if acls == {want}:
            print(f"session: each folder has the DACL {want}")
        elif world in plain:
            # Wine keeps no DACL. It maps one to the Unix mode and builds a DACL from the mode when asked. A folder
            # made with no descriptor shows Everyone; the owner-only one must not.
            check(all(world not in acl for acl in acls), f"session folder DACL {acls} lets Everyone in ({plain})")
            print(f"session: Wine keeps the mode only; the folders have no entry for Everyone ({acls}), a plain "
                  f"folder has one ({plain})")
        else:
            print(f"session: the owner-only check is skipped: a plain folder has the DACL {plain}")
    if os.name == "posix" and len(probe.command) == 1:
        modes = {oct((work / "c" / n).stat().st_mode & 0o777) for n in names}
        check(modes == {oct(0o700 & ~current_umask())}, f"session folder modes {modes}")
    print(f"session: names {names} match play's new_session")
    test_os_errors(work, probe, when)


def results_name(when):
    return datetime.fromtimestamp(when).strftime("%Y%m%d-%H%M%S")


def test_os_errors(work, probe, when):
    """The OSError texts of new_session and the file calls, native against Python, for the cases play meets."""
    import errno
    names = ["a", "it's", "q\"'", "back\\slash", "tab\tcr\r", "\x7f\x01", "\u00fc\u200b\U0001f600", "\udcff"]
    if EXE:
        names = names[:2]  # the arguments of a Windows program are not UTF-8, and Windows names have no controls
    texts = 0
    for n in range(1, 134):
        for name in names:
            for second in (None, names[(n + 1) % len(names)]):
                python = f"ERROR {OSError(n, os.strerror(n), name, None, second)}"
                out, _ = probe.run("oserror", n, name, *(second,) * (second is not None))
                native = out.decode("utf-8", "surrogateescape").rstrip("\n")
                if EXE:
                    # The C runtime of Windows has its own texts; the number and the names must be Python's.
                    head, tail = f"ERROR [Errno {n}] ", f": {name!r}" + (f" -> {second!r}" if second else "")
                    check(native.startswith(head) and native.endswith(tail), f"errno {n}: {native!r}, want {head}...{tail}")
                else:
                    check(native == python, f"errno {n}: native {native!r}, Python {python!r}")
                texts += 1
    # The calls, each in a folder of its own for Python and the native code.
    for side in ("py", "c"):
        root = work / f"os-{side}"
        root.mkdir()
        (root / "file").write_bytes(b"x")
        (root / "it's \u00fc").write_bytes(b"x")
        (root / "folder").mkdir()
        (root / "folder" / "inside").write_bytes(b"x")
        for locked in ("locked", "lockedbase"):
            (root / locked).mkdir()
    cases = [("trysession", "file"), ("trysession", "file/x"), ("trysession", "it's \u00fc/x"),
             ("trysession", "m/a/b/c"), ("trysession", "folder"), ("trysession", "locked/x"),
             ("trysession", "lockedbase"), ("readfile", "nofile"), ("readfile", "folder"), ("readfile", "nodir/x"),
             ("readfile", "file/x"), ("writefile", "nodir/x"), ("writefile", "folder"), ("writefile", "locked/x"),
             ("rename", "nofile", "x"), ("rename", "file", "folder"), ("rename", "file", "nodir/x")]
    if EXE:
        cases = [c for c in cases if "\u00fc" not in c[1]]
    elif Path("/dev/full").exists():
        cases.append(("writefile", "/dev/full"))  # a full disk: the write fails, and its text names no file
    # On Windows Python's texts come from the system, so under Wine the test pins the kind, the number and the names
    # that Python gives on Windows: errno for open and read (the C runtime), WinError for mkdir and rename.
    windows = {
        ("trysession", "file"): "[WinError 183] |: 'file'",
        ("trysession", "file/x"): "[WinError 183] |: 'file'",
        ("trysession", "locked/x"): "[WinError 5] |: 'locked\\\\x'",
        ("trysession", "lockedbase"): f"[WinError 5] |: 'lockedbase\\\\{results_name(when)}'",
        ("readfile", "nofile"): "[Errno 2] No such file or directory: 'nofile'",
        ("readfile", "folder"): "[Errno 13] Permission denied: 'folder'",
        ("readfile", "nodir/x"): "[Errno 2] No such file or directory: 'nodir\\\\x'",
        ("readfile", "file/x"): "[Errno 2] No such file or directory: 'file\\\\x'",
        ("writefile", "nodir/x"): "[Errno 2] No such file or directory: 'nodir\\\\x'",
        ("writefile", "folder"): "[Errno 13] Permission denied: 'folder'",
        ("writefile", "locked/x"): "[Errno 13] Permission denied: 'locked\\\\x'",
        ("rename", "nofile", "x"): "[WinError 2] |: 'nofile' -> 'x'",
        ("rename", "file", "folder"): "[WinError 183] |: 'file' -> 'folder'",
        ("rename", "file", "nodir/x"): "[WinError 3] |: 'file' -> 'nodir\\\\x'",
    }
    python_calls = dict(
        trysession=lambda base: PLAY["new_session"](Path(base), datetime.fromtimestamp(when)).name,
        readfile=lambda path: str(len(Path(path).read_bytes())),
        writefile=lambda path: (Path(path).write_bytes(b"data"), "")[1],
        rename=lambda a, b: (Path(a).rename(b), "")[1])
    results = {}
    for side in ("py", "c"):
        root = work / f"os-{side}"
        if os.name == "posix":
            for locked in ("locked", "lockedbase"):
                (root / locked).chmod(0o500)
        os.chdir(root)
        try:
            for case in cases:
                if side == "py":
                    got = outcome(lambda: python_calls[case[0]](*case[1:]))
                else:
                    got = probe.run(*case, *[when][:case[0] == "trysession"])[0].decode("utf-8", "surrogateescape").rstrip("\n")
                results.setdefault(case, []).append(got)
        finally:
            os.chdir(work)
            if os.name == "posix":
                for locked in ("locked", "lockedbase"):
                    (root / locked).chmod(0o700)
    for case, (python, native) in results.items():
        if EXE and case in windows:
            head, tail = ("ERROR " + windows[case]).split("|") if "|" in windows[case] else ("ERROR " + windows[case],
                                                                                              "")
            check(python.startswith("ERROR") and native.startswith(head) and native.endswith(tail),
                  f"{case}: native {native!r}, want {head}...{tail} as Python on Windows")
        else:
            check(same_outcome(python, native), f"{case}: Python {python!r}, native {native!r}")
    def listing(root):
        return sorted((str(p.relative_to(root)), p.is_dir() or p.read_bytes()) for p in root.rglob("*"))
    check(listing(work / "os-py") == listing(work / "os-c"), "the calls left different files")
    print(f"session: {texts} OSError texts and {len(cases)} failing or working calls agree with Python "
          f"({f'{len(windows)} pinned to the number and the names under Wine' if EXE else 'byte for byte'}), for example {results[('trysession', 'file/x')]}")


def current_umask():
    mask = os.umask(0)
    os.umask(mask)
    return mask


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    test, work = sys.argv[1], Path(sys.argv[2]).resolve()
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    os.chdir(work)  # the probe gets paths relative to here, the same under Wine
    probe = Probe([*sys.argv[4:], str(Path(sys.argv[3]).resolve())])
    if probe.command[-1].endswith(".exe"):
        EXE.append(True)
    tests = dict(hashes=test_hashes, floats=test_floats, json=test_json, movie=test_movie, recovery=test_recovery,
                 session=test_session)
    tests[test](work, probe)
    shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()
