"""The Windows single .exe: the start program (port/package/starter/starter.c) with the program folder as its payload.

windows.py calls build() with the files of the package. The payload format is in the comment at the top of
starter.c. Each file is stored as it is (no compression). The method byte of each entry keeps
room for another method later. The build compiles the payload's SHA-256 and the version into the program, so the
start program refuses a payload that changed. port/package/starter/test_starter.py and wine_test.py build small
programs with it too.
"""
import hashlib
from pathlib import Path
import re
import struct
import subprocess

HERE = Path(__file__).resolve().parent
STARTER = HERE / "starter"
MAGIC = b"S64PACK1"
STORED = 0


def payload(files):
    """The payload of [(name, bytes)]: the names are relative, with "/" between folders."""
    listing, data = bytearray(), []
    for name, content in files:
        raw = name.encode("utf-8")
        parts = name.split("/")
        if not name or name.startswith("/") or any(p in ("", ".", "..") for p in parts) or \
                re.search(r'[\x00-\x1f\\:*?"<>|]', name) or len(raw) > 0xFFFF:
            raise ValueError(f"not a plain relative name: {name!r}")
        listing += struct.pack("<HBBQ32s", len(raw), STORED, 0, len(content), hashlib.sha256(content).digest()) + raw
        data.append(content)
    if len({name.casefold() for name, _ in files}) != len(files):
        raise ValueError("two names differ only in case, which Windows does not tell apart")
    return MAGIC + struct.pack("<II", len(files), len(listing)) + bytes(listing) + b"".join(data)


def package_files(folder, names):
    """[(name in the runtime folder, bytes)] of a package folder: program/ becomes the top of the runtime folder."""
    out = []
    for name in sorted(names):
        inside = name[len("program/"):] if name.startswith("program/") else name
        out.append((inside, (folder / name).read_bytes()))
    return out


# The program icon: the project's own artwork, copied unchanged (port/package/icon/README.md). Resource ICON 1 of the
# start program, and of each program that a player sees (the CMake files of the launcher, the presenter and the game).
ICON = HERE / "icon/Sloprano64.ico"


def icon():
    """The bytes of the project's .ico."""
    return ICON.read_bytes()


def program_icon(program):
    """The .ico that icon group 1 of a PE program and its images give, in the form of an .ico file: the images follow
    the list in its order. A program built with resource ICON 1 from the project's icon file gives that file again."""
    # Windows and SDL can take the first group of a program, so group 1 must be the only one, and
    # the program holds no icon that the group does not name, as port/package/iconcheck.py checks with llvm-readobj.
    groups = resource_ids(program, 14)  # RT_GROUP_ICON
    if groups != [1]:
        raise ValueError(f"the program has the icon groups {groups}, not group 1 alone")
    group = read_resource(program, 14, 1)
    reserved, kind, count = struct.unpack_from("<HHH", group)
    if (reserved, kind) != (0, 1) or len(group) != 6 + 14 * count:
        raise ValueError("icon group 1 is not a group of icons")
    entries = [struct.unpack_from("<BBBBHHIH", group, 6 + 14 * i) for i in range(count)]
    icons = resource_ids(program, 3)  # RT_ICON
    if icons != sorted(entry[7] for entry in entries):
        raise ValueError(f"the program has the icons {icons}, and group 1 names {[entry[7] for entry in entries]}")
    images = [read_resource(program, 3, entry[7]) for entry in entries]  # RT_ICON
    out, at = struct.pack("<HHH", 0, 1, count), 6 + 16 * count
    for entry, image in zip(entries, images):
        if entry[6] != len(image):
            raise ValueError(f"icon {entry[7]}: the group gives {entry[6]} bytes, the image has {len(image)}")
        out += struct.pack("<BBBBHHII", *entry[:7], at)
        at += len(image)
    return out + b"".join(images)


def build(files, version, out, work, run=(), test_pause=False):
    """Write the start program with the payload of files to out. run: a command prefix that runs the compiler (the
    container of port/toolchain/windows from the host). test_pause builds the wait of the tests (S64_TEST_PAUSE in
    starter.c); a package never has it. Returns the payload's SHA-256."""
    return build_payload(payload(files), version, out, work, run, test_pause)


def build_payload(data, version, out, work, run=(), test_pause=False):
    """build() with the bytes of a payload. The tests give it damaged payloads."""
    if not re.fullmatch(r"(?:0|[1-9]\d{0,8})(?:\.(?:0|[1-9]\d{0,8})){2}", version):  # as starter.c reads it
        raise ValueError(f"version {version!r}")
    work.mkdir(parents=True, exist_ok=True)
    digest = hashlib.sha256(data).hexdigest()
    (work / "payload.bin").write_bytes(data)
    (work / "payload.rc").write_text('1 RCDATA "payload.bin"\n1 24 "starter.manifest"\n1 ICON "starter.ico"\n')
    (work / "starter.ico").write_bytes(icon())
    (work / "starter.manifest").write_bytes((STARTER / "starter.manifest").read_bytes())
    subprocess.run([*run, "x86_64-w64-mingw32-windres", "-O", "coff", "-I", work, work / "payload.rc",
                    "-o", work / "payload.o"], check=True)
    subprocess.run([*run, "x86_64-w64-mingw32-clang", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-municode",
                    "-mwindows", "-s", "-Wl,--no-insert-timestamp",  # no link time: the same files give the same .exe
                    f'-DS64_VERSION="{version}"', f'-DS64_PAYLOAD_SHA256="{digest}"',
                    *(["-DS64_TEST_PAUSE"] if test_pause else []), STARTER / "starter.c", work / "payload.o",
                    "-lbcrypt", "-o", out], check=True)
    return digest


def without_payload(program, data):
    """The program's own bytes, with the bytes of its payload set to zero, for the search of ROM-equal runs."""
    at = program.find(data)
    if at < 0 or program.find(data, at + 1) >= 0:
        raise ValueError("the program does not hold its payload exactly once")
    return program[:at] + bytes(len(data)) + program[at + len(data):]


def read_payload(data):
    """[(name, bytes)] of a payload, as the start program reads it."""
    if data[:8] != MAGIC:
        raise ValueError("not a payload")
    count, size = struct.unpack_from("<II", data, 8)
    at, start, out = 16, 16 + size, []
    for _ in range(count):
        length, method, _, content, digest = struct.unpack_from("<HBBQ32s", data, at)
        name = data[at + 44:at + 44 + length].decode("utf-8")
        at += 44 + length
        if method != STORED or hashlib.sha256(data[start:start + content]).digest() != digest:
            raise ValueError(f"{name}: wrong method or SHA-256")
        out.append((name, data[start:start + content]))
        start += content
    if at != 16 + size or start != len(data):
        raise ValueError("the list or the data does not fit")
    return out


def resource_directory(program):
    """(entries, data) of the resource table of a PE program. entries(table) lists the (ID, target) pairs of a
    directory (0 is the top: the types), data(target) gives the bytes of a leaf."""
    pe = struct.unpack_from("<I", program, 0x3C)[0]
    if program[pe:pe + 4] != b"PE\0\0":
        raise ValueError("not a PE program")
    count, optional = struct.unpack_from("<H12xH", program, pe + 6)
    magic = struct.unpack_from("<H", program, pe + 24)[0]
    directories = pe + 24 + (112 if magic == 0x20B else 96)
    root, _ = struct.unpack_from("<II", program, directories + 2 * 8)  # the resource table
    sections = [struct.unpack_from("<8sIIII", program, pe + 24 + optional + 40 * i) for i in range(count)]

    def offset(rva):
        for _, size, address, raw_size, raw in sections:
            if address <= rva < address + max(size, raw_size):
                return rva - address + raw
        raise ValueError(f"no section holds {rva:#x}")

    def entries(table):
        named, numbered = struct.unpack_from("<HH", program, offset(root + table) + 12)
        return [struct.unpack_from("<II", program, offset(root + table) + 16 + 8 * i)
                for i in range(named, named + numbered)]

    def data(target):
        rva, size = struct.unpack_from("<II", program, offset(root + target))
        return program[offset(rva):offset(rva) + size]
    return entries, data


def resource_ids(program, kind):
    """The IDs of the resources of a type in a PE program, in order. A program without that type gives []."""
    entries, _ = resource_directory(program)
    for name, target in entries(0):
        if name == kind:
            return sorted(ident for ident, _ in entries(target & 0x7FFFFFFF))
    return []


def read_resource(program, kind=10, ident=1):
    """The bytes of a resource of a PE program: by default RCDATA 1, the payload."""
    entries, data = resource_directory(program)

    def child(table, wanted):
        for name, target in entries(table):
            if wanted is None or name == wanted:
                return target
        raise ValueError(f"the program has no resource {kind}/{ident}")

    return data(child(child(child(0, kind) & 0x7FFFFFFF, ident) & 0x7FFFFFFF, None))

def package_name(name):
    """The name in the package folder of a name of the runtime folder (package_files the other way)."""
    return name if name.startswith("licenses/") or name == "README.txt" else f"program/{name}"
