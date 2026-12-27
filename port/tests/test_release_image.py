"""The Linux release image (port/package/release): symcheck.py on small ELF files made here, abi.tsv, and the pins
and steps that build.sh shares with the gated build scripts. No image, build or container."""
import contextlib
import hashlib
import io
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

PORT = Path(__file__).resolve().parents[1]
RELEASE = PORT / "package/release"
sys.path.insert(0, str(RELEASE))
sys.path.insert(0, str(PORT / "package"))
import romequal  # noqa: E402
import runcheck  # noqa: E402
import symcheck  # noqa: E402


def make_elf(needed=(), needs=None, defines=(), name="libtest.so.1", extended=False, segment=True,
             dynamic_section=True, verneednum=None, pnxnum=False):
    """A little-endian x86-64 ELF library laid out as a linker lays it out: one PT_LOAD segment over the file's data
    (addresses equal file offsets), a PT_DYNAMIC segment, and section headers at the same addresses. Its dynamic
    array names the string table (DT_STRTAB, DT_STRSZ), the version needs (DT_VERNEED, DT_VERNEEDNUM) and the
    version definitions (DT_VERDEF, DT_VERDEFNUM).
    extended: extended section numbering (e_shnum 0, the count in section 0's sh_size, e_shstrndx SHN_XINDEX).
    segment False: no PT_DYNAMIC. dynamic_section False leaves the dynamic section's header out.
    verneednum: the DT_VERNEEDNUM value (default the number of version needs entries).
    pnxnum: e_phnum PN_XNUM with no count in section 0."""
    needs = needs or {}
    strings = bytearray(b"\0")
    offsets = {}

    def string(text):
        if text not in offsets:
            offsets[text] = len(strings)
            strings.extend(text.encode() + b"\0")
        return offsets[text]

    names = [string(lib) for lib in needed]
    verneed = bytearray()
    for i, (library, versions) in enumerate(needs.items()):
        last = i == len(needs) - 1
        verneed += struct.pack("<HHIII", 1, len(versions), string(library), 16,
                               0 if last else 16 + 16 * len(versions))
        for j, version in enumerate(versions):
            verneed += struct.pack("<IHHII", symcheck.elf_hash(version.encode()), 0, 2 + j, string(version),
                                   0 if j == len(versions) - 1 else 16)
    verdef = bytearray()
    entries = [(1, name)] + [(0, version) for version in defines]
    for i, (flags, version) in enumerate(entries):
        last = i == len(entries) - 1
        verdef += struct.pack("<HHHHIII", 1, flags, i + 1, 1, 0, 20, 0 if last else 28)
        verdef += struct.pack("<II", string(version), 0)

    def align(n):
        return (n + 7) & ~7
    # The ELF header, two program headers, then the string table, the version tables and the dynamic array.
    at = {"strings": 64 + 2 * 56}
    at["verneed"] = align(at["strings"] + len(strings))
    at["verdef"] = align(at["verneed"] + len(verneed))
    at["dynamic"] = align(at["verdef"] + len(verdef))
    tags = [(symcheck.DT_NEEDED, n) for n in names] + [(symcheck.DT_STRTAB, at["strings"]),
                                                          (symcheck.DT_STRSZ, len(strings))]
    if needs:
        tags += [(symcheck.DT_VERNEED, at["verneed"]),
                 (symcheck.DT_VERNEEDNUM, len(needs) if verneednum is None else verneednum)]
    tags += [(symcheck.DT_VERDEF, at["verdef"]), (symcheck.DT_VERDEFNUM, len(entries))]
    dynamic = b"".join(struct.pack("<qQ", tag, value) for tag, value in tags + [(0, 0)])
    data = bytearray(at["dynamic"] + len(dynamic))
    for key, blob in (("strings", strings), ("verneed", verneed), ("verdef", verdef), ("dynamic", dynamic)):
        data[at[key]:at[key] + len(blob)] = blob
    end = len(data)
    struct.pack_into("<IIQQQQQQ", data, 64, symcheck.PT_LOAD, 5, 0, 0, 0, end, end, 0x1000)
    struct.pack_into("<IIQQQQQQ", data, 64 + 56, symcheck.PT_DYNAMIC if segment else 0, 6, at["dynamic"],
                     at["dynamic"], at["dynamic"], len(dynamic), len(dynamic), 8)

    def section(kind, key, size, link=0, info=0):
        return struct.pack("<IIQQQQIIQQ", 0, kind, 2, at[key], at[key], size, link, info, 8, 0)
    headers = [None, section(symcheck.SHT_STRTAB, "strings", len(strings))]
    if needs:
        headers.append(section(symcheck.SHT_GNU_VERNEED, "verneed", len(verneed), 1, len(needs)))
    headers.append(section(symcheck.SHT_GNU_VERDEF, "verdef", len(verdef), 1, len(entries)))
    if dynamic_section:
        headers.append(section(symcheck.SHT_DYNAMIC, "dynamic", len(dynamic), 1))
    count = len(headers)
    headers[0] = struct.pack("<IIQQQQIIQQ", 0, 0, 0, 0, 0, count if extended else 0, 1 if extended else 0, 0, 0, 0)
    shoff = len(data)
    data += b"".join(headers)
    data[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
    struct.pack_into("<HHI", data, 0x10, 3, symcheck.EM_X86_64, 1)
    struct.pack_into("<QQ", data, 0x20, 64, shoff)
    struct.pack_into("<HHHHHH", data, 0x34, 64, 56, 0xFFFF if pnxnum else 2, 64, 0 if extended else count,
                     0xFFFF if extended else 1)
    return bytes(data)


def sections_of(data):
    """[(header offset, type, address, offset, size)] of a file that make_elf made (no extended numbering)."""
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shnum, = struct.unpack_from("<H", data, 0x3C)
    return [(shoff + i * 64, *struct.unpack_from("<4xI8xQQQ", data, shoff + i * 64)) for i in range(shnum)]


def decoy(data, kind, change):
    """Append a changed copy of the section of type KIND and point the section header at the copy. The dynamic
    array and the segments still name the original, which the loader reads."""
    data = bytearray(data)
    for header, found, _, offset, size in sections_of(data):
        if found == kind:
            copy = change(bytes(data[offset:offset + size]))
            where = (len(data) + 7) & ~7
            data += bytes(where - len(data)) + copy
            struct.pack_into("<QQQ", data, header + 0x10, where, where, len(copy))
            return bytes(data)
    raise AssertionError(f"no section of type {kind:#x}")


class Symcheck(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write(self, name, data):
        path = self.folder / name
        path.write_bytes(data)
        return path

    def run_check(self, paths, table):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            failures = symcheck.check([str(p) for p in paths], table)
        return failures, output.getvalue()

    def test_reads_needed_libraries_and_versions(self):
        elf = symcheck.Elf(self.write("game", make_elf(
            ["libm.so.6", "libc.so.6"], {"libc.so.6": ["GLIBC_2.2.5", "GLIBC_2.34"], "libm.so.6": ["GLIBC_2.29"]})))
        self.assertEqual(elf.needed(), ["libm.so.6", "libc.so.6"])
        self.assertEqual(elf.version_needs(), {"libc.so.6": {"GLIBC_2.2.5", "GLIBC_2.34"},
                                               "libm.so.6": {"GLIBC_2.29"}})

    def test_reads_extended_section_numbering(self):
        """A file with 0xFF00 sections or more keeps its count in section 0 (the needs of
        such a file were not read, and it passed with GLIBC_2.38)."""
        game = self.write("game", make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.38"]}, extended=True))
        data = game.read_bytes()
        self.assertEqual(struct.unpack_from("<HH", data, 0x3C), (0, 0xFFFF))
        self.assertEqual(symcheck.Elf(game).version_needs(), {"libc.so.6": {"GLIBC_2.38"}})
        failures, output = self.run_check([game], (set(), {"libc.so.6"}, {"a": {"libc.so.6": {"GLIBC_2.35"}}}))
        self.assertEqual(failures, 1)
        self.assertIn("a: libc.so.6 does not define GLIBC_2.38", output)

    def test_refuses_needs_that_the_sections_do_not_show(self):
        table = (set(), {"libc.so.6"}, {"a": {"libc.so.6": {"GLIBC_2.38"}}})
        # Each file would pass if the check read only the sections: the first seems to need no library, the second
        # seems to need only what the target defines.
        cases = {
            "a dynamic segment without a dynamic section": make_elf(["libSDL2-2.0.so.0"], dynamic_section=False),
            "a DT_VERNEEDNUM that differs from the section": make_elf(
                ["libc.so.6"], {"libc.so.6": ["GLIBC_2.38"]}, verneednum=2),
        }
        for reason, data in cases.items():
            with self.subTest(reason):
                game = self.write("game", data)
                failures, output = self.run_check([game], table)
                self.assertEqual(failures, 1, output)
                self.assertNotIn(": PASS", output)
        # Without a segment, the same file without a dynamic section needs nothing (a static program, say).
        plain = self.write("plain", make_elf(segment=False, dynamic_section=False))
        self.assertEqual(symcheck.Elf(plain).needed(), [])

    def test_reads_the_needs_that_the_loader_reads(self):
        """Crafted files: sections that show other needs than
        the dynamic array. The loader (ldd -r on Ubuntu 22.04) refuses each one, and the check must fail each one.
        A check that reads only the section headers passes all six."""
        table = (set(), {"libc.so.6"}, {"a": {"libc.so.6": {"GLIBC_2.2.5", "GLIBC_2.34"}}})
        # base needs GLIBC_2.38, which the target lacks. sdl needs libSDL2, which is not on the host list.
        base = make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.34", "GLIBC_2.38"]})
        sdl = make_elf(["libc.so.6", "libSDL2-2.0.so.0"], {"libc.so.6": ["GLIBC_2.34"]})
        safe = make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.34"]})
        self.assertEqual(self.run_check([self.write("safe", safe)], table)[0], 0)

        def string(data, text):
            strings = data[64 + 2 * 56:]
            return strings.index(text.encode() + b"\0")

        def hide_238(blob):  # the version needs entry of GLIBC_2.38 names GLIBC_2.34 instead
            return blob.replace(struct.pack("<I", string(base, "GLIBC_2.38")),
                                struct.pack("<I", string(base, "GLIBC_2.34")))

        def moved_verneed(data):
            data = bytearray(data)
            pos = data.index(struct.pack("<q", symcheck.DT_VERNEED))
            struct.pack_into("<Q", data, pos + 8, struct.unpack_from("<Q", data, pos + 8)[0] + 0x10)
            return bytes(data)

        def without_sdl(blob):
            entries = [blob[i:i + 16] for i in range(0, len(blob), 16)]
            return b"".join(e for e in entries
                            if e != struct.pack("<qQ", symcheck.DT_NEEDED, string(sdl, "libSDL2-2.0.so.0")))

        cases = {
            ".gnu.version_r pointed at a copy without GLIBC_2.38": decoy(base, symcheck.SHT_GNU_VERNEED, hide_238),
            "a decoy .dynstr": decoy(base, symcheck.SHT_STRTAB,
                                     lambda blob: blob.replace(b"GLIBC_2.38", b"GLIBC_2.34")),
            # The loader refuses this one too ("unsupported version ... of Verneed record").
            "DT_VERNEED moved": moved_verneed(safe),
            "a decoy .dynamic without libSDL2": decoy(sdl, symcheck.SHT_DYNAMIC, without_sdl),
            "PN_XNUM with no count and no dynamic section": make_elf(["libSDL2-2.0.so.0"], pnxnum=True,
                                                                     dynamic_section=False),
            # Sections that disagree are refused even when the loader's view alone would pass.
            "a decoy .dynamic of a safe file": decoy(safe, symcheck.SHT_DYNAMIC, lambda blob: blob),
        }
        for reason, data in cases.items():
            with self.subTest(reason):
                game = self.write("game", data)
                with self.assertRaises(symcheck.ElfError):
                    symcheck.Elf(game)
                failures, output = self.run_check([game], table)
                self.assertEqual(failures, 1, output)
                self.assertNotIn(": PASS", output)

    def test_walks_version_chains_as_the_loader_does(self):
        """The loader follows vn_next and vna_next up to 0 and does not stop at DT_VERNEEDNUM or vn_cnt. A count
        lower than its chain hid GLIBC_2.38 from a check by count, while ldd -r on Ubuntu 22.04 refuses the file. Each
        case also lowers the section's count, so the cross-check agrees."""
        table = (set(), {"libc.so.6", "libm.so.6"},
                 {"a": {"libc.so.6": {"GLIBC_2.2.5", "GLIBC_2.34"}, "libm.so.6": {"GLIBC_2.2.5"}}})
        base = make_elf(["libm.so.6", "libc.so.6"], {"libm.so.6": ["GLIBC_2.2.5"], "libc.so.6": ["GLIBC_2.34", "GLIBC_2.38"]})
        tag = base.index(struct.pack("<q", symcheck.DT_VERNEED))
        verneed, = struct.unpack_from("<Q", base, tag + 8)  # addresses are file offsets in make_elf's files
        self.assertEqual(struct.unpack_from("<HH", base, verneed), (1, 1))

        def lower_vn_cnt(data):  # the libc entry, the second one, counts 1 of its 2 records
            data = bytearray(data)
            second = verneed + struct.unpack_from("<I", data, verneed + 12)[0]
            struct.pack_into("<H", data, second + 2, 1)
            return bytes(data)

        def lower_verneednum(data):  # DT_VERNEEDNUM and the section's sh_info count 1 of the 2 entries
            data = bytearray(data)
            pos = data.index(struct.pack("<q", symcheck.DT_VERNEEDNUM))
            struct.pack_into("<Q", data, pos + 8, 1)
            for header, kind, _, _, _ in sections_of(data):
                if kind == symcheck.SHT_GNU_VERNEED:
                    struct.pack_into("<I", data, header + 0x2C, 1)
            return bytes(data)

        def overlapping_load(data):  # the PT_NULL program header becomes a second PT_LOAD at the same address
            data = bytearray(data)
            struct.pack_into("<I", data, 64 + 56, symcheck.PT_LOAD)
            return bytes(data)

        cases = {
            "vn_cnt lower than the vna_next chain": lower_vn_cnt(base),
            "DT_VERNEEDNUM lower than the vn_next chain": lower_verneednum(base),
            "two PT_LOAD segments at one address": overlapping_load(
                make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.38"]}, segment=False, dynamic_section=False)),
        }
        for reason, data in cases.items():
            with self.subTest(reason):
                game = self.write("game", data)
                with self.assertRaises(symcheck.ElfError):
                    symcheck.Elf(game)
                failures, output = self.run_check([game], table)
                self.assertEqual(failures, 1, output)

    def test_refuses_what_the_loader_maps_or_matches_otherwise(self):
        """A PT_LOAD segment that starts in the last page of the one
        before, with another file mapping, replaces that page in memory: the loader then reads other version needs
        than the file's bytes at those offsets. And the loader matches a version need by its hash and its name, so a
        name changed without its hash is another need. ldd -r on Ubuntu 22.04 refuses both crafted files."""
        table = (set(), {"libc.so.6"}, {"a": {"libc.so.6": {"GLIBC_2.2.5", "GLIBC_2.34"}}})
        safe = make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.34"]})
        self.assertEqual(self.run_check([self.write("safe", safe)], table)[0], 0)

        def page_share(data):  # the PT_NULL program header becomes a PT_LOAD in the first segment's last page
            data = bytearray(data)
            _, _, _, _, _, filesz, memsz, _ = struct.unpack_from("<IIQQQQQQ", data, 64)
            struct.pack_into("<IIQQQQQQ", data, 64 + 56, symcheck.PT_LOAD, 4, 0, memsz, memsz, 0, 8, 0x1000)
            return bytes(data)

        def other_hash(data):  # the hash of GLIBC_2.34 becomes the hash of GLIBC_2.38, the name stays
            return data.replace(struct.pack("<I", symcheck.elf_hash(b"GLIBC_2.34")),
                                struct.pack("<I", symcheck.elf_hash(b"GLIBC_2.38")))

        cases = {
            "a PT_LOAD in the last page of the one before, with another file mapping": page_share(
                make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.34"]}, segment=False, dynamic_section=False)),
            "a version need whose hash is not its name's": other_hash(safe),
        }
        for reason, data in cases.items():
            with self.subTest(reason):
                self.assertNotEqual(data, safe)
                game = self.write("game", data)
                with self.assertRaises(symcheck.ElfError):
                    symcheck.Elf(game)
                failures, output = self.run_check([game], table)
                self.assertEqual(failures, 1, output)
        # The same second segment with the first one's file mapping shares the page and is accepted.
        data = bytearray(make_elf(segment=False, dynamic_section=False))
        _, _, _, _, _, _, memsz, _ = struct.unpack_from("<IIQQQQQQ", data, 64)
        struct.pack_into("<IIQQQQQQ", data, 64 + 56, symcheck.PT_LOAD, 4, memsz, memsz, memsz, 0, 8, 0x1000)
        symcheck.Elf(self.write("same-mapping", bytes(data)))

    def test_refuses_another_interpreter(self):
        """A program whose PT_INTERP is not /lib64/ld-linux-x86-64.so.2 does not start on the targets, though ldd
        lists it."""
        def with_interp(name):
            data = bytearray(make_elf([name], segment=False, dynamic_section=False))
            offset = data.index(name.encode() + b"\0")
            struct.pack_into("<IIQQQQQQ", data, 64 + 56, symcheck.PT_INTERP, 4, offset, offset, offset,
                             len(name) + 1, len(name) + 1, 1)
            return bytes(data)
        symcheck.Elf(self.write("good", with_interp("/lib64/ld-linux-x86-64.so.2")))
        for name in ("/lib64/ld-linux-x86-64.so.3", "/run/host/usr/lib64/ld-linux-x86-64.so.2"):
            with self.subTest(name), self.assertRaises(symcheck.ElfError):
                symcheck.Elf(self.write("game", with_interp(name)))

    def test_without_section_headers_the_loader_view_counts(self):
        data = bytearray(make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.38"]}))
        struct.pack_into("<Q", data, 0x28, 0)
        elf = symcheck.Elf(self.write("game", bytes(data)))
        self.assertEqual(elf.version_needs(), {"libc.so.6": {"GLIBC_2.38"}})

    def test_definitions_leave_out_the_base_name(self):
        elf = symcheck.Elf(self.write("libc.so.6", make_elf(defines=["GLIBC_2.2.5", "GLIBC_2.35"], name="libc.so.6")))
        self.assertEqual(elf.version_definitions(), ["GLIBC_2.2.5", "GLIBC_2.35"])
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            symcheck.record("ubuntu-22.04", [str(self.folder / "libc.so.6")])
        self.assertEqual(output.getvalue(), "versions\tubuntu-22.04\tlibc.so.6\tGLIBC_2.2.5,GLIBC_2.35\n")

    def test_passes_when_every_target_defines_every_version(self):
        game = self.write("game", make_elf(["libc.so.6", "libconker-gpu.so"], {"libc.so.6": ["GLIBC_2.34"]}))
        table = ({"libconker-gpu.so"}, {"libc.so.6"},
                 {"a": {"libc.so.6": {"GLIBC_2.34", "GLIBC_2.35"}}, "b": {"libc.so.6": {"GLIBC_2.34"}}})
        failures, output = self.run_check([game], table)
        self.assertEqual(failures, 0, output)
        self.assertIn("highest libc.so.6 GLIBC_2.34", output)
        self.assertIn("1 of 1 files PASS on a, b", output)

    def test_fails_on_a_version_that_one_target_lacks(self):
        game = self.write("game", make_elf(["libc.so.6"], {"libc.so.6": ["GLIBC_2.2.5", "GLIBC_2.38"]}))
        table = (set(), {"libc.so.6"}, {"a": {"libc.so.6": {"GLIBC_2.2.5", "GLIBC_2.38"}},
                                        "b": {"libc.so.6": {"GLIBC_2.2.5", "GLIBC_2.35"}}})
        failures, output = self.run_check([game], table)
        self.assertEqual(failures, 1)
        self.assertIn("b: libc.so.6 does not define GLIBC_2.38", output)
        self.assertNotIn("a: libc.so.6", output)

    def test_fails_on_an_unlisted_library_and_on_versions_of_an_unversioned_library(self):
        game = self.write("game", make_elf(["libSDL2-2.0.so.0", "libgtk-3.so.0"], {"libgtk-3.so.0": ["GTK_3"]}))
        failures, output = self.run_check([game], (set(), {"libgtk-3.so.0"}, {"a": {}}))
        self.assertEqual(failures, 1)
        self.assertIn("needs libSDL2-2.0.so.0, which is neither bundled nor on the host list", output)
        self.assertIn("a: libgtk-3.so.0 has no version rows GTK_3", output)

    def test_fails_on_a_file_that_is_not_elf(self):
        failures, output = self.run_check([self.write("script", b"#!/bin/sh\n")], (set(), set(), {"a": {}}))
        self.assertEqual(failures, 1)
        self.assertIn("not an ELF file", output)

    def test_versions_sort_by_number(self):
        names = ["GLIBC_2.35", "GLIBC_2.4", "GLIBC_2.2.5", "GLIBC_PRIVATE"]
        self.assertEqual(sorted(names[:3], key=symcheck.version_key), ["GLIBC_2.2.5", "GLIBC_2.4", "GLIBC_2.35"])
        # A name without a number has a prefix of its own.
        self.assertEqual(symcheck.version_key("GLIBC_PRIVATE"), ("GLIBC_PRIVATE", ()))


class Table(unittest.TestCase):
    def test_targets_are_ubuntu_2204_and_debian_12(self):
        bundled, host, targets = symcheck.read_table()
        self.assertEqual(set(targets), {"ubuntu-22.04", "debian-12"})
        self.assertEqual(bundled, {"libconker-gpu.so"})
        self.assertTrue({"libc.so.6", "libm.so.6", "libstdc++.so.6", "libgcc_s.so.1"} <= host)
        ubuntu, debian = targets["ubuntu-22.04"], targets["debian-12"]
        self.assertIn("GLIBC_2.35", ubuntu["libc.so.6"])
        self.assertNotIn("GLIBC_2.36", ubuntu["libc.so.6"])
        self.assertIn("GLIBC_2.36", debian["libc.so.6"])
        self.assertNotIn("GLIBC_2.38", debian["libc.so.6"])
        for libraries in (ubuntu, debian):
            self.assertIn("GLIBCXX_3.4.30", libraries["libstdc++.so.6"])
            self.assertNotIn("GLIBCXX_3.4.31", libraries["libstdc++.so.6"])

    def test_ubuntu_target_is_the_image_base(self):
        targets = (RELEASE / "targets.sh").read_text()
        base = re.search(r"^FROM docker\.io/library/ubuntu:22\.04@(sha256:[0-9a-f]{64})$",
                         (RELEASE / "Containerfile").read_text(), re.M)
        self.assertIsNotNone(base)
        self.assertIn(f"[ubuntu-22.04]=docker.io/library/ubuntu@{base.group(1)}", targets)
        # The loader image of loader.sh: the same base and the same Ubuntu snapshot.
        loader = (RELEASE / "Loader.Containerfile").read_text()
        self.assertIn(f"FROM docker.io/library/ubuntu:22.04@{base.group(1)}\n", loader)
        snapshot = re.compile(r"^ARG SNAPSHOT=(\S+)$", re.M)
        self.assertEqual(snapshot.findall(loader), snapshot.findall((RELEASE / "Containerfile").read_text()))

    def test_the_loader_check_is_a_required_step(self):
        """The real loader is the final word. build.sh runs loader.sh with no arguments,
        so it checks the four programs of port/build/release, and deletes them if it fails. loader.sh runs the pinned
        image with no network, runs ldd -r on all four, and allows only four forms of report line, because ldd exits
        with status 0 when a version is not found."""
        build = (RELEASE / "build.sh").read_text()
        self.assertIn('\nprograms=("$out/strict/conker" "$out/rt64/game/conker-play" "$out/rt64/libconker-gpu.so" '
                      '"$out/front/presenter")\n', build)
        self.assertIn('\nif ! "$here/loader.sh"; then\n    rm -f -- "${programs[@]}"\n', build)
        self.assertEqual(build.count("loader.sh"), 3)  # the header, a comment and the call
        self.assertLess(build.index('"$here/loader.sh"'), build.index('> "$out/MANIFEST.txt.part"'))
        loader = (RELEASE / "loader.sh").read_text()
        self.assertIn("\nnames=(strict/conker rt64/game/conker-play rt64/libconker-gpu.so front/presenter)\n", loader)
        self.assertIn('out=$(cd -- "$here/../.." && pwd)/build/release\n', loader)
        self.assertIn('\' bash "${names[@]/#//r/}"\n', loader)
        self.assertIn('[[ -x $file ]] ||', loader)
        # Without arguments, each name is its own program of port/build/release, mounted at its package path.
        self.assertIn('for name in "${names[@]}"; do\n    files[$name]=$out/$name\ndone\n', loader)
        self.assertIn('    mounts+=(-v "$(realpath -- "$file"):/r/$name:ro")\n', loader)
        self.assertEqual(loader.count("files[$name]="), 2)  # the default and a NAME=FILE argument
        run = loader[loader.index("podman run"):loader.index('"$image" bash')]
        self.assertEqual(run.split(), ["podman", "run", "--rm", "--pull=never", "--network", "none", "--init",
                                       "--security-opt", "label=disable", "\\", "-v",
                                       '"$here/loader-packages.txt:/expected-packages.txt:ro"', '"${mounts[@]}"'])
        self.assertEqual(loader.count("$(ldd "), 2)  # ldd --version and ldd -r
        self.assertIn('report=$(ldd -r "$program" 2>&1)', loader)
        self.assertIn('[[ $status -ne 0 || -n $problems ]]', loader)
        for form in (r"linux-vdso\.so\.1\ \(0x[0-9a-f]+\)$", r"/lib64/ld-linux-x86-64\.so\.2\ \(0x[0-9a-f]+\)$",
                     '"/lib/x86_64-linux-gnu/${BASH_REMATCH[1]}"', "/r/rt64/game/../libconker-gpu.so ]]"):
            self.assertIn(form, loader)
        for count in ("vdso", "interp", "libc"):
            self.assertIn(f"[[ ${count} == 1 ]] ||", loader)

    def test_the_game_programs_are_release_programs(self):
        """After the build, romrelease.py writes the release program of each game program at
        its package path, from the program that the build wrote (NAME-built), before the checks of step 5 and the
        manifest. It runs the tool and the release search and stops the build on a refusal. The ROM and the extract are
        checked before the build starts. The tool gets the strict conker of the same build and its map."""
        build = (RELEASE / "build.sh").read_text()
        step = build[build.index("# 3b. "):build.index("# 4. ")]
        self.assertIn("programs=(strict/conker rt64/game/conker-play)\n", step)
        self.assertIn('    mv -f -- "$out/$program" "$out/$program-built"\n', step)
        self.assertIn('    if ! python3 -B "$port/package/romrelease.py" --rom "$rom" --extracted "$extracted" --logs '
                      '"$out/romtables" \\\n            "${game[@]}" "$out/$program-built" "$out/$program"; then\n',
                      step)
        # The variable pass reads the strict conker of this build and its GNU ld map, for both programs.
        self.assertIn('game=(--game-elf "$out/strict/conker-built" --game-map "$out/strict/conker.map")\n', step)
        self.assertLess(step.index('mv -f -- "$out/$program" "$out/$program-built"'), step.index("game=("))
        self.assertIn("        exit 1\n", step)
        self.assertLess(build.index("# 3. "), build.index("# 3b. "))
        self.assertLess(build.index("# 3b. "), build.index("symcheck.py\" check"))
        sources = 'python3 -B "$port/package/romrelease.py" --rom "$rom" --extracted "$extracted" --sources || exit 1\n'
        self.assertIn(sources, build)
        self.assertLess(build.index(sources), build.index("podman build"))
        # An earlier manifest goes before the check can stop the build.
        self.assertLess(build.index('rm -f -- "$out/MANIFEST.txt" "$out/MANIFEST.txt.part"\n'), build.index(sources))
        self.assertNotIn("--check", step)

    def test_loader_packages_are_pinned(self):
        """The loader image's packages, as Loader.Containerfile records them, must equal loader-packages.txt."""
        packages = dict(line.split("\t") for line in (RELEASE / "loader-packages.txt").read_text().splitlines())
        self.assertEqual(packages["libc6:amd64"], "2.35-0ubuntu3.19")
        self.assertTrue(packages["libstdc++6:amd64"].startswith("12."))
        gtk = re.search(r"libgtk-3-0=(\S+)", (RELEASE / "Loader.Containerfile").read_text()).group(1)
        self.assertEqual(packages["libgtk-3-0:amd64"], gtk)
        self.assertIn("if ! diff /expected-packages.txt /loader-packages.txt; then", (RELEASE / "loader.sh").read_text())

class Pins(unittest.TestCase):
    """build.sh reads the RT64, DXC and ImGui pins from the gated scripts with these patterns."""

    def lines(self, path, pattern):
        return re.findall(pattern, (PORT / path).read_text(), re.M)

    def test_rt64_pins_are_found_once(self):
        self.assertEqual(len(self.lines("rt64/build.sh", r"^pin=[0-9a-f]{40}$")), 1)
        self.assertEqual(len(self.lines("rt64/build.sh", r"^dxc_url=https:.*$")), 1)
        self.assertEqual(len(self.lines("rt64/build.sh", r"^dxc_sha256=[0-9a-f]{64}$")), 1)

    def test_imgui_pin_is_the_first_of_front_build(self):
        text = (PORT / "front/build.sh").read_text()
        pin = re.search(r"^pin=([0-9a-f]{40})$", text, re.M)
        sha = re.search(r"^sha256=([0-9a-f]{64})$", text, re.M)
        self.assertIsNotNone(pin)
        self.assertIsNotNone(sha)
        # The first sha256= line belongs to the ImGui archive, not to SDL.
        self.assertIn(f'archive="$out/imgui-$pin.tar.gz"', text[sha.end():].split("\n\n")[0])

    def test_build_steps_match_the_gated_scripts(self):
        """The fetch steps and CMake options are copied text in build.sh, so compare them with the gated scripts."""
        ours = (RELEASE / "build.sh").read_text()
        rt64 = (PORT / "rt64/build.sh").read_text()
        keys = ("sparse-checkout set", "mupen64plus-win32-deps", "submodule update", "src/contrib/{", "contrib/{volk",
                'tar -xzf "$work/dxc.tar.gz"', "install -D", "-DRT64_STATIC", "-DCMAKE_POSITION_INDEPENDENT_CODE",
                "-DPORT_64BIT=ON -DPORT_RT64_INPROC=ON")
        lines = [line.strip() for line in rt64.splitlines() if any(key in line for key in keys)]
        front = (PORT / "front/build.sh").read_text()
        lines += [line.strip() for line in front.splitlines() if "-DIMGUI=/imgui" in line]
        self.assertGreaterEqual(len(lines), 14)
        for line in lines:
            self.assertIn(line, ours)

        def play(text, tree):
            targets = re.search(re.escape(tree) + r' --target (.*?)--parallel', text, re.S).group(1)
            tests = re.search(r'ctest --test-dir ' + re.escape(tree) + r' -R "([^"]+)"', text).group(1)
            return set(targets.replace("\\", " ").split()), tests
        self.assertEqual(play(ours, '"$out/rt64/game"'), play(rt64, '"$1/build/rt64/game"'))

    @staticmethod
    def command(text, start, end=None):
        """The words of the command that starts with START: up to END, else to the first line without a final
        backslash. Quotes are removed."""
        i = text.index(start)
        if end:
            body = text[i:text.index(end, i)]
        else:
            lines = []
            for line in text[i:].splitlines():
                lines.append(line)
                if not line.rstrip().endswith("\\"):
                    break
            body = "\n".join(lines)
        return body.replace("\\", " ").replace('"', "").split()

    def options(self, *args, **kwargs):
        return [word for word in self.command(*args, **kwargs) if word.startswith("-D")]

    def test_cmake_options_match_the_gated_builds(self):
        """Every CMake option of a copied configure step (a new gated option and HIDAPI
        turned on were not seen)."""
        ours = (RELEASE / "build.sh").read_text()
        rt64 = (PORT / "rt64/build.sh").read_text()
        front = (PORT / "front/build.sh").read_text()
        rt64_configure = "cmake -S /upstream -B /obj"
        self.assertEqual(self.options(ours, rt64_configure), self.options(rt64, rt64_configure))
        # The game trees of the release add exactly the option of the release programs (ADR 0025).
        self.assertEqual(self.options(ours, 'cmake -S "$port" -B "$out/rt64/game"'),
                         self.options(rt64, 'cmake -S "$1" -B "$1/build/rt64/game"') + ["-DPORT_ROM_TABLES=ON"])
        front_configure = "cmake -S /port/front -B /obj"
        self.assertEqual(self.options(ours, front_configure), self.options(front, front_configure))
        # RT64's targets: the release build leaves out only conker-live, the pipe control, which does not ship.
        def targets(text):
            words = self.command(text, "cmake --build /obj --target")
            return set(words[words.index("--target") + 1:words.index("--parallel")])
        self.assertEqual(targets(ours), targets(rt64) - {"conker-live"})
        # The strict tree: the option names of the 64-bit tree of port/ci.sh. EQUIV_DEEP is empty in a 64-bit tree.
        ci = {word.split("=")[0] for word in self.options((PORT / "ci.sh").read_text(), "cmake -S port -B")}
        strict = {word.split("=")[0] for word in self.options(ours, 'cmake -S "$port" -B "$out/strict"')}
        self.assertEqual(strict, ci - {"-DEQUIV_DEEP"} | {"-DPORT_ROM_TABLES"})

    def test_rt64_source_and_container_match_the_gated_build(self):
        """The git steps that prepare RT64's source, with the patches in order, and the podman options and
        variables of the RT64 build (an extra patch, a renamed patch and an extra -e
        variable were not seen)."""
        ours = (RELEASE / "build.sh").read_text()
        rt64 = (PORT / "rt64/build.sh").read_text()

        def git_steps(text, end):
            return [line.strip().replace('"$here/', '"$port/rt64/') for line in text[:text.index(end)].splitlines()
                    if line.strip().startswith(("git -C", '"$here/patches.sh"', '"$port/rt64/patches.sh"'))]
        gated = git_steps(rt64, "image=$(podman build")
        self.assertEqual([line for line in gated if " apply " in line],
                         ['"$port/rt64/patches.sh" apply "$src"',
                          'git -C "$src/src/contrib/plume" apply "$port/rt64/plume-stencil.patch"'])
        self.assertEqual(git_steps(ours, "# 2. RT64"), gated)

        def container(words):
            return ({word.rstrip(")") for word in words if word.startswith("--")},
                    {words[i + 1] for i, word in enumerate(words) if word == "-e"})
        gated_flags, gated_env = container(self.command(rt64, "podman run", "bash -eu -c"))
        run_flags, _ = container(self.command(ours, "run=(podman run"))
        _, ours_env = container(self.command(ours, '"${run[@]}" -v "$port/rt64:/live:ro"', "bash -eu -c"))
        self.assertIn("CC=clang", gated_env)
        self.assertEqual(ours_env, gated_env)
        self.assertEqual(run_flags, gated_flags)

    def test_rt64_source_preparation_is_the_gated_one(self):
        """Every line of the RT64 source preparation, both ways and in order (an extra sed
        and an extra submodule path were not seen). Comments may differ."""
        def steps(text):
            block = text[text.index('if [[ ! -f "$work/prepared" ]]; then'):]
            block = block[:block.index("\nfi\n")]
            return [line.strip().replace('"$here/', '"$port/rt64/') for line in block.splitlines()
                    if line.strip() and not line.strip().startswith("#")]
        gated = steps((PORT / "rt64/build.sh").read_text())
        self.assertGreater(len(gated), 25)
        self.assertEqual(steps((RELEASE / "build.sh").read_text()), gated)

    # Every -v and -e of build.sh's containers (and the two -e patterns of its path check). A new mount or variable
    # fails until it is reviewed and added here.
    ALLOWED = {
        "-v": {
            # RT64, as port/rt64/build.sh mounts it (compared below).
            '"$port/rt64:/live:ro"', '"$port/src:/src:ro"', '"$port/front:/front:ro"', '"$src:/upstream:ro"',
            '"$work/obj:/obj"', '"$port/package/icon:/package/icon:ro"',
            # The game programs.
            '"$repo:$repo"', '"$out/rt64:$port/build/rt64:ro"', '"$common:$common:ro"',
            # The presenter, as port/front/build.sh mounts it.
            '"$port/front:/port/front:ro"', '"$port/rt64/live_title.h:/port/rt64/live_title.h:ro"',
            '"$port/package/icon:/port/package/icon:ro"', '"$out/imgui-$imgui:/imgui:ro"', '"$out/front:/obj"',
        },
        "-e": {"CC=clang", "CXX=clang++", "HOME=/tmp", "PYTHONDONTWRITEBYTECODE=1",
               '"$repo/"', '"${HOME%/}/"'},  # the last two are grep patterns of the path check
    }

    def test_container_mounts_and_variables_are_allowed(self):
        """Both ways: every mount and variable of build.sh is on the list, and every one on the list is used."""
        ours = (RELEASE / "build.sh").read_text()
        found = {"-v": set(), "-e": set()}
        for flag, value in re.findall(r'(?:^|\s|\()(-[ve])\s+("[^"]*"|[^\s)]+)', ours, re.M):
            found[flag].add(value)
        self.assertEqual(found, self.ALLOWED)
        # The RT64 container mounts what the gated one mounts.
        rt64 = (PORT / "rt64/build.sh").read_text()
        gated = self.command(rt64, "podman run", "bash -eu -c")
        mine = self.command(ours, '"${run[@]}" -v "$port/rt64:/live:ro"', "bash -eu -c")

        def mounts(words, rename):
            values = [words[i + 1] for i, word in enumerate(words) if word == "-v"]
            for old, new in rename:
                values = [value.replace(old, new) for value in values]
            return values
        self.assertEqual(mounts(gated, [("$here/../", "$port/"), ("$here:", "$port/rt64:")]), mounts(mine, []))
        front = (PORT / "front/build.sh").read_text()
        self.assertEqual(mounts(self.command(front, "podman run", "bash -eu -c"),
                                [("$here:", "$port/front:"), ("$here/../", "$port/"), ("$rt64/", "$port/rt64/"),
                                 ("imgui-$pin", "imgui-$imgui"), ("$out/obj:", "$out/front:")]),
                         mounts(self.command(ours, '"${run[@]}" -v "$port/front:/port/front:ro"', "bash -eu -c"), []))

    def test_no_long_form_container_options(self):
        """--volume, --mount, --env and the like are not on the allow list's pattern, so they must not appear. The run
        array is pinned."""
        ours = (RELEASE / "build.sh").read_text()
        self.assertNotRegex(ours, r"--(volume|mount|env|env-file|tmpfs|device|env-host|volumes-from)\b|-[ve]=")
        self.assertIn("\nrun=(podman run --rm --pull=never --network none --security-opt label=disable)\n", ours)
        self.assertEqual(ours.count("podman run"), 1)
        self.assertEqual(ours.count('"${run[@]}"'), 3)

    @staticmethod
    def script(text, start):
        """The code lines of the container script after START, up to its closing quote."""
        body = text[text.index(start):]
        body = body[body.index("bash -eu -c '") + len("bash -eu -c '"):]
        body = body[:body.index("\n'")]
        return [line.strip() for line in body.splitlines() if line.strip() and not line.strip().startswith("#")]

    GAME = [
        "port=$1 out=$2 jobs=$3",
        "clang --version | head -1",
        'rm -rf "$out/strict" "$out/rt64/game"',
        'cmake -S "$port" -B "$out/strict" -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Release -DPORT_64BIT=ON '
        '\\',
        "-DPORT_ROM_TABLES=ON",
        'cmake --build "$out/strict" --target conker test_zext_pointers --parallel "$jobs"',
        'ctest --test-dir "$out/strict" -R "^(pointer_zexts|zext_pointers)$" --no-tests=error --output-on-failure',
        'cmake -S "$port" -B "$out/rt64/game" -G Ninja -DCMAKE_BUILD_TYPE=Release \\',
        "-DCMAKE_C_COMPILER=clang -DPORT_64BIT=ON -DPORT_RT64_INPROC=ON -DPORT_ROM_TABLES=ON",
        'cmake --build "$out/rt64/game" --target conker-play conker-play-check conker-play-probe conker-reads \\',
        "test_play_graphics test_play_side test_play_surfaces test_play_cpuwrite test_draw_census test_side_replay \\",
        "test_widescreen_views test_wide_capacity \\",
        '--parallel "$jobs"',
        'ctest --test-dir "$out/rt64/game" -R "^(play_graphics|play_side|play_surfaces|play_cpuwrite|draw_census|widescreen_views)$" \\',
        "--no-tests=error \\",
        "--output-on-failure",
    ]

    def test_container_scripts_are_pinned(self):
        """The game and presenter container scripts, line by line (an extra sed in the game
        script was not seen). The presenter script is port/front/build.sh's, with the jobs of this build."""
        ours = (RELEASE / "build.sh").read_text()
        self.assertEqual(self.script(ours, '"${run[@]}" --userns=keep-id'), self.GAME)
        front = self.script((PORT / "front/build.sh").read_text(), 'podman run --rm --pull=never --network none')
        self.assertEqual(len(front), 3)
        front = [line.replace("-j8", '--parallel "$1"') for line in front]
        self.assertEqual(self.script(ours, '"${run[@]}" -v "$port/front:/port/front:ro"'), front)
        rt64 = self.script((PORT / "rt64/build.sh").read_text(), "podman run --rm --pull=never --network none")
        self.assertEqual(len(rt64), len(self.script(ours, '"${run[@]}" -v "$port/rt64:/live:ro"')))

    def test_no_compiler_flags_or_variable_prefixes(self):
        """A CFLAGS or CXXFLAGS prefix on a command, or an env command, changes the build without a CMake option."""
        ours = (RELEASE / "build.sh").read_text()
        self.assertNotRegex(ours, r"\b(C|CXX|CPP|LD)FLAGS\b|CMAKE_\w*_FLAGS")
        self.assertNotRegex(ours, r"(?m)(^|[;&|]\s*|\s)env\s+\w+=")
        prefix = re.compile(r"(?m)^[ \t]*(?:\w+=\S*[ \t]+)+(cmake|ctest|ninja|make|clang|clang\+\+|cc|c\+\+|python3|bash|"
                            r"podman|git|curl|tar|\"\$here/loader\.sh\"|\"\$\{run\[@\]\}\")\b")
        self.assertIsNone(prefix.search(ours))
        self.assertIsNotNone(prefix.search('    CFLAGS=-O0 cmake -S "$port" -B "$out/strict"'))

    def test_strict_tree_matches_the_ci_tree(self):
        """The strict game is the 64-bit Clang Release tree of port/ci.sh, and its ctest keeps pointer_zexts, the
        test that stops a tree that is not 64-bit (Debug and a dropped pointer_zexts were
        not seen)."""
        ours = (RELEASE / "build.sh").read_text()
        ci = (PORT / "ci.sh").read_text()
        self.assertRegex(ci, r"(?m)^\s*step build-clang-release-64 build clang Release 64$")
        self.assertIn("ctest --test-dir \"$dir\" -R '^pointer_zexts$'", ci)
        strict = self.options(ours, 'cmake -S "$port" -B "$out/strict"')
        self.assertEqual(sorted(strict), ["-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_C_COMPILER=clang", "-DPORT_64BIT=ON",
                                          "-DPORT_ROM_TABLES=ON"])
        tests = re.search(r'ctest --test-dir "\$out/strict" -R "\^\(([^)]*)\)\$"', ours)
        self.assertIsNotNone(tests)
        self.assertIn("pointer_zexts", tests.group(1).split("|"))

    def test_image_matches_the_rt64_image(self):
        """SDL's CMake options and the packages of port/rt64/Containerfile. The release image replaces clang, cmake
        and g++ with Clang 18 from apt.llvm.org, Kitware's CMake and g++-12."""
        ours = (RELEASE / "Containerfile").read_text()
        rt64 = (PORT / "rt64/Containerfile").read_text()
        sdl = "cmake -S /tmp/sdl2 -B /tmp/sdl2/build"
        self.assertEqual(self.options(ours, sdl, "&&"), self.options(rt64, sdl, "&&"))
        self.assertIn("-DSDL_HIDAPI=OFF", self.options(ours, sdl, "&&"))
        gated = self.command(rt64, "apt-get install -y --no-install-recommends", "&&")[4:]
        ours_packages = {word.split("=")[0] for word in re.search(r'PKGS="([^"]+)"', ours).group(1).split()}
        ours_packages.add("ca-certificates")
        self.assertGreater(len(gated), 10)
        self.assertEqual(set(gated) - ours_packages, {"clang", "cmake", "g++"})
        self.assertTrue({"clang-18", "g++-12"} <= ours_packages)

    def test_sdl_matches_the_rt64_image(self):
        def args(path):
            return dict(re.findall(r"^ARG (SDL2_VERSION|SDL2_SHA256)=(\S+)$", (PORT / path).read_text(), re.M))
        self.assertEqual(len(args("rt64/Containerfile")), 2)
        self.assertEqual(args("package/release/Containerfile"), args("rt64/Containerfile"))

    def test_the_build_searches_its_programs_for_game_bytes(self):
        """A library that brings bytes of the ROM back must fail the build itself, not only a package check."""
        build = (RELEASE / "build.sh").read_text()
        programs = build.index('"$out/rt64/libconker-gpu.so" "$out/front/presenter")')
        call = build.index('if ! python3 -B "$here/runcheck.py" --rom "$rom" --extracted "$extracted" '
                           '"${programs[@]}"; then\n    rm -f -- "${programs[@]}"\n')
        self.assertTrue(programs < call < build.index('> "$out/MANIFEST.txt.part"'))
        self.assertIn("exit 1", build[call:call + 260])

    def manifest(self, folder, missing=None, broken=None):
        """Run the manifest part of build.sh on made-up files, with stand-ins of podman and git. missing: a file of the
        output folder that is not there. broken: a stand-in that fails, or
        "rev-parse": only this command of git fails."""
        build = (RELEASE / "build.sh").read_text()
        self.assertIn("\nset -euo pipefail\n", build)
        part = build[build.index('loader="conker-release-loader:'):build.index('echo "Built the release programs in')]
        out = Path(folder, "out")
        files = ["strict/conker", "rt64/game/conker-play", "rt64/libconker-gpu.so", "front/presenter",
                 "rt64/conker-gbi-probe", "strict/conker-built", "strict/conker.map", "rt64/game/conker-play-built"]
        for name in files:
            (out / name).parent.mkdir(parents=True, exist_ok=True)
            (out / name).write_text(name)
        if missing:
            (out / missing).unlink()
        tools = Path(folder, "bin")
        tools.mkdir()
        commit = "exit 3" if broken == "rev-parse" else "echo the-commit"
        for name, text in ("podman", "echo the-id"), ("git", f'case "$*" in *rev-parse*) {commit};; esac'):
            (tools / name).write_text(f"#!/bin/bash\n{'exit 3' if name == broken else text}\n")
            (tools / name).chmod(0o755)
        script = ("set -euo pipefail\n" 'programs=("$out/strict/conker" "$out/rt64/game/conker-play" '
                  '"$out/rt64/libconker-gpu.so" "$out/front/presenter")\n' + part)
        done = subprocess.run(["bash", "-c", script], capture_output=True, text=True, env={
            **os.environ, "PATH": f"{tools}:{os.environ['PATH']}", "out": str(out), "here": str(RELEASE),
            "repo": folder, "image": "the-image"})
        return done, out / "MANIFEST.txt", files

    def test_the_manifest_names_the_map_of_the_game(self):
        """The variable search of a package reads this map, and a wrong map makes it skip a table. appimage.py
        compares the map with this row."""
        with tempfile.TemporaryDirectory() as folder:
            done, manifest, files = self.manifest(folder)
            self.assertEqual(done.returncode, 0, done.stderr)
            lines = manifest.read_text().splitlines()
            self.assertEqual(lines[0], "image the-image the-id")
            self.assertRegex(lines[1], "^loader conker-release-loader:[0-9a-f]{16} the-id$")
            self.assertEqual(lines[2], "commit the-commit")
            notes = [""] * 4 + [" (test only, not shipped)"] + [" (the build, not shipped)"] * 3
            self.assertEqual(lines[3:], [f"{hashlib.sha256(name.encode()).hexdigest()} {len(name)} {name}{note}"
                                         for name, note in zip(files, notes)])

    def test_a_missing_field_of_the_manifest_stops_the_build(self):
        """Without conker.map, the build wrote a row without a hash and ended with status 0."""
        for case in ({"missing": "strict/conker.map"}, {"missing": "rt64/conker-gbi-probe"},
                     {"missing": "front/presenter"}, {"broken": "podman"}, {"broken": "git"},
                     {"broken": "rev-parse"}):
            with self.subTest(case), tempfile.TemporaryDirectory() as folder:
                done, manifest, _ = self.manifest(folder, **case)
                self.assertNotEqual(done.returncode, 0)
                self.assertFalse(manifest.exists())

    def test_runcheck_stops_on_a_run_in_any_program(self):
        table = bytes(i * 7 % 251 for i in range(200))

        def index(rom, extracted):
            made = romequal.new_index(overlaps=True)
            made.add("ROM", table)
            return made
        with tempfile.TemporaryDirectory() as folder, patch.object(romequal, "release_index", index):
            clean, held = Path(folder, "presenter"), Path(folder, "libconker-gpu.so")
            clean.write_bytes(bytes(1000))
            held.write_bytes(bytes(500) + table[20:20 + 63] + bytes(500))

            def run(*programs):
                out, err = io.StringIO(), io.StringIO()
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
                    status = runcheck.main(["--rom", "rom", "--extracted", "x", *map(str, programs)])
                return status, err.getvalue()
            self.assertEqual(run(clean), (0, ""))
            for programs in (held,), (clean, held), (held, clean):
                status, error = run(*programs)
                self.assertEqual(status, 1)
                self.assertIn("libconker-gpu.so: 63 bytes at 500 are bytes of ROM at 0x14", error)
            self.assertEqual(run(clean, Path(folder, "missing"))[0], 1)

    def test_sdl_has_no_xvnc_table(self):
        """The table equals bytes of the ROM by chance. The image must apply the patch before it builds SDL, and a
        changed patch must make a new image. The patch only takes lines out."""
        image = (RELEASE / "Containerfile").read_text()
        patched = image.index("git apply /tmp/sdl2-no-xvnc.patch)")
        self.assertLess(image.index("COPY sdl2-no-xvnc.patch /tmp/sdl2-no-xvnc.patch"), patched)
        self.assertLess(image.index("sha256sum -c - && \\\n    mkdir /tmp/sdl2"), patched)
        self.assertLess(patched, image.index("cmake -S /tmp/sdl2"))
        self.assertIn('image_key=$(cat "$here/Containerfile" "$here/sdl2-no-xvnc.patch" | sha256sum | cut -c1-16)',
                      (RELEASE / "build.sh").read_text())
        lines = (RELEASE / "sdl2-no-xvnc.patch").read_text().split("\n")
        changes = [line for line in lines if re.match(r"[-+](?![-+]{2} )", line)]
        self.assertTrue(changes and all(line[0] == "-" for line in changes))
        self.assertIn("-static const SDL_Scancode xvnc_scancode_table[] = {", changes)


if __name__ == "__main__":
    unittest.main()
