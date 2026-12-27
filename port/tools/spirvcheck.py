#!/usr/bin/env python3
"""Compare what the shaders in a built library need from the graphics card with a fixed list.

    spirvcheck.py LIBRARY...
    spirvcheck.py --sums FILE...

A driver can refuse a shader module that declares a capability or an extension which the card does not have. NVIDIA drivers, for
example, do not have VK_EXT_shader_stencil_export. So each module in the library may declare only what is on the list below.
A new row needs a check that the common cards of NVIDIA, AMD and Intel have it, and that Plume enables it.

With --sums, it prints the sum of each .spv file of the build (port/build/rt64/PIN-KEY/obj/src/shaders). The message of a
refused shader names this sum (plume-stencil.patch).
"""
from collections import Counter
from pathlib import Path
import struct
import sys

CAPABILITIES = {
    1: "Shader", 43: "Sampled1D", 46: "SampledBuffer", 47: "ImageBuffer", 50: "ImageQuery",  # every Vulkan driver has these
    5301: "ShaderNonUniform", 5307: "SampledImageArrayNonUniformIndexing",  # descriptor indexing, for the list of textures
}
EXTENSIONS = {"SPV_EXT_descriptor_indexing"}
MAGIC = struct.pack("<I", 0x07230203)
OP_EXTENSION, OP_MEMORY_MODEL, OP_CAPABILITY = 10, 14, 17


def modules(data):
    """The capabilities and the extensions of each SPIR-V module in data."""
    at = -1
    while (at := data.find(MAGIC, at + 1)) >= 0:
        header = data[at:at + 20]
        if len(header) < 20:
            return
        _, version, _, bound, schema = struct.unpack("<5I", header)
        if version & 0xFF0000FF or version >> 16 != 1 or not bound or schema:
            continue  # other bytes with this value, for example the constant in the code that reads SPIR-V
        capabilities, extensions, place = [], [], at + 20
        while True:
            word = data[place:place + 4]
            code, length = struct.unpack("<HH", word) if len(word) == 4 else (0, 0)
            if not length:
                raise ValueError(f"the module at byte {at} ends before its memory model")
            if code == OP_MEMORY_MODEL:
                break
            body = data[place + 4:place + 4 * length]
            if code == OP_CAPABILITY:
                capabilities.append(struct.unpack("<I", body)[0])
            elif code == OP_EXTENSION:
                extensions.append(body.split(b"\0")[0].decode("ascii"))
            place += 4 * length
        yield capabilities, extensions


def check(data):
    """(the number of modules, the use of each name, the problems) of a library."""
    found, uses, problems = 0, Counter(), Counter()
    for capabilities, extensions in modules(data):
        found += 1
        for number in capabilities:
            uses[CAPABILITIES.get(number, f"capability {number}")] += 1
            if number not in CAPABILITIES:
                problems[f"capability {number}"] += 1
        for name in extensions:
            uses[name] += 1
            if name not in EXTENSIONS:
                problems[name] += 1
    return found, uses, problems


def sum_of(data):
    """FNV-1a, 32 bits."""
    value = 0x811C9DC5
    for byte in data:
        value = (value ^ byte) * 0x01000193 & 0xFFFFFFFF
    return value


def main(paths):
    if paths[:1] == ["--sums"]:
        for path in paths[1:]:
            data = Path(path).read_bytes()
            print(f"{sum_of(data):08x} of {len(data)} bytes  {Path(path).name}")
        return
    if not paths:
        sys.exit("spirvcheck.py needs a library")
    for path in paths:
        found, uses, problems = check(Path(path).read_bytes())
        if not found:
            sys.exit(f"{path}: no shader module was found")
        if problems:
            sys.exit(f"{path}: shaders need more than spirvcheck.py allows: "
                     + ", ".join(f"{name} ({count} modules)" for name, count in sorted(problems.items())))
        print(f"{Path(path).name}: {found} shader modules need only " + ", ".join(f"{name} ({uses[name]})" for name in sorted(uses)))


if __name__ == "__main__":
    main(sys.argv[1:])
