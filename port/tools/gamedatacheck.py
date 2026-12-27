#!/usr/bin/env python3
r"""Fail if a file under port/ holds game data: a ROM, an asset, a large data table, or bytes of the ROM.

    gamedatacheck.py [--root DIR] [--rom ROM]... [--extracted DIR]... [--window W] [--stride S]

The files are those that git tracks under DIR (default port/), and the new files that git does not ignore,
so the check sees a file before it is committed. Without git it walks DIR and skips build/. The rest of the
repository is not read: port/tools/porteditcheck.py fails any change outside port/ and counted port edits.

The file checks (no ROM needed). A file fails:
- if its type is a ROM, an archive, an object or an asset type (BLOCKED_SUFFIXES),
- if it is binary: it holds a NUL byte or it is not UTF-8 text,
- if it is larger than MAX_FILE_BYTES, or than its own limit in FILE_BYTE_LIMITS,
- if its data lines hold more than MAX_TABLE_NUMBERS byte tokens in all, or than its own limit in
  FILE_NUMBER_LIMITS. A byte token is a number literal, a char literal (`'\xNN'`, `'a'`), a `\x` or octal
  escape, or a word of hex digits (each pair counts once). A data line holds byte tokens and nothing else
  but separators: spaces, quotes, commas, braces and any other character that is not a letter, a digit or
  `_`. Comments are left out before the test, and the line is also tested with them in. One token on a line
  counts. The count is for the whole file, so splitting a table into many arrays or many strings does not
  help. The two case sources of FILE_WORD_LIMITS have a second limit, on a wider count: the byte tokens of
  their data lines, and the word literals of every other line. A word literal is a C integer literal (hex
  or decimal) with a value of 256 or more, whatever its padding, outside strings and char literals; and,
  inside a comment, a hex literal (`0x...`) with a value of 256 or more, or a bare word of 5 or more hex
  digits with at least one decimal digit (the form of the mode tuples in the notes). These are the words of
  the cases (modes, combiners, colour registers, layout, packet and depth words), wherever they sit: in a
  row with a name, a call, an assignment, an expression or a comment. A word whose value is in PORT_WORDS
  (a test pattern of the port's own) does not count. The words of a data line count once, as byte tokens;
  the comments of a line that is a data line only without them count as word literals.
  FILE_NUMBER_LIMITS still limits the byte tokens of the data lines alone,
- if it holds more than MAX_BLOB_CHARS characters of encoded data in all: lines that are one hex or base64
  word of 16 characters or more (quotes, commas and `\n` aside), so wrapped base64 and hex count across
  lines; hex dumps (lines of 8 or more two-digit hex words); and, inside other lines, words of 72 or more
  hex or base64 characters without `/`, or 256 or more with it. A commit hash (40 hex) or a path inside
  a line of text does not count.

The copy check. With --rom (the user's own ROM; any byte order: .z64, .v64 or .n64) the check also fails if
a file holds a run of bytes from the ROM. --extracted adds the files under a directory as more sources, for
example the decompressed assets that `make extract` writes to assets/. The method:
- Each source is cut into windows of W bytes (default 32) that start every S bytes (default 32). The hash
  of each window goes into a set. A window with fewer than 4 different byte values is left out, so fill
  and padding (zeros, 0xFF, spaces) do not match. A window of identifier and path characters only
  (A-Z, a-z, 0-9, `_./-`) is left out too: the game's data holds its source file paths and symbol names,
  which the repository uses as code (CONTRIBUTING.md, "What never goes into the repository").
- Each byte string below is read at every byte offset, and the hash of the W bytes there is looked up. A
  hit is confirmed by a direct search for the bytes in the source, so a hash collision never fails the
  check. The run is then extended as far as it goes, from the best of the first 16 places in the source.
- The byte strings of a file:
  - its raw bytes;
  - its C string literals with the escapes decoded (`\xNN`, octal, `\n` and the others), joined in file
    order;
  - its byte tokens: every char literal, `\x` or octal escape, and number literal up to 255, in file
    order, whatever separates them. A larger number is skipped. This string is made twice: from the
    whole text, and from the text without its comments, so numbers in comments between the rows of a
    table do not break the run;
  - its hex words: every word of hex digits (with no `0x` and no `\x`) read as pairs, in file order,
    whatever separates them. So `"8a 3c ..."`, `8a, 3c` and `8a3c 5e7f` give their bytes. This string
    is also made twice, with and without the comments;
  - each run of data lines as 16-bit and 32-bit words, big- and little-endian, and with each value at
    its own width;
  - its encoded words and hex dumps, decoded as hex and as base64.
- Any copied run of W + S - 1 bytes or more holds a whole window, so it is found (63 bytes by default).
What the copy check cannot find:
- a run shorter than W + S - 1 bytes (a shorter one is found only when it holds a whole window),
- data that the ROM stores compressed, unless --extracted gives its decompressed form: most of Conker's
  code and assets are compressed in the ROM,
- data that is transformed in any other way: XOR or other ciphers, compression, bit packing, deltas,
  values in float text, other word widths, mixed or reordered tables, byte-swapped strings,
- one run that mixes decimal numbers and bare hex words, or byte tokens with numbers between them that
  are not in comments (the numbers are part of the run),
- a window of path and identifier characters only (see above), and fill.
The file checks catch the bulk forms (types, binary, large tables, long blobs) without a ROM.

OWNER_ART pins the project's own artwork (the program icon, port/package/icon/) by path and SHA-256. Those files skip
the file checks and still get the copy check on their raw bytes. Other bytes at a pinned path fail.

ALLOW (default port/gamedata_allow.tsv) lists reviewed copies that are not game data, one row
`FILE<TAB>SHA1<TAB>REASON`: the file (as the check prints it) and the sha1 of the copied run, so the list
holds no ROM bytes. It is empty. With a ROM, a row that matches no copy fails the check, so the list cannot
go stale. A new row changes the gate: it needs the maintainer's review.
"""
import argparse
import base64
import binascii
import hashlib
import re
import subprocess
import sys
from pathlib import Path

PORT = Path(__file__).resolve().parent.parent

BLOCKED_SUFFIXES = {
    # ROMs and disk images
    ".z64", ".n64", ".v64", ".rom", ".ndd", ".d64",
    # archives and asset containers
    ".o2r", ".otr", ".zip", ".7z", ".rar", ".gz", ".xz", ".bz2", ".zst", ".tar", ".rzip",
    # build objects and raw data
    ".bin", ".o", ".a", ".so", ".elf", ".exe", ".dll", ".dat", ".raw",
    # images, textures and models
    ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tga", ".tif", ".tiff", ".ci4", ".ci8", ".i4", ".i8", ".ia4",
    ".ia8", ".ia16", ".rgba16", ".rgba32", ".obj", ".glb", ".gltf",
    # audio
    ".wav", ".aif", ".aiff", ".aifc", ".mp3", ".ogg", ".flac", ".mid", ".midi", ".seq", ".ctl", ".tbl", ".sbk",
}
MAX_FILE_BYTES = 512 * 1024
# The files with their own size limit, in place of MAX_FILE_BYTES. Every other test still reads them.
FILE_BYTE_LIMITS = {
    # The raster table holds only case names, hashes, pixel counts and a status (one row of about 75 bytes for
    # each generated case of port/tests/test_raster_table.c). The maintainer set this limit.
    "port/tests/raster_table.tsv": 2 * 1024 * 1024,
    # The generated-case source of the raster table: case builders, layouts and the case parameters of each
    # measured row, which grow with each opened row. Its game values stay under FILE_NUMBER_LIMITS and every
    # other test. The maintainer set this limit.
    "port/tests/test_raster_table.c": 1024 * 1024,
}
MAX_TABLE_NUMBERS = 1024
# The files with their own table-number limit, in place of MAX_TABLE_NUMBERS. Every other test still reads them.
FILE_NUMBER_LIMITS = {
    # The generated-case sources of the raster and rect tables: each case carries a few game values (shades,
    # window triangles, layout words). The maintainer set these limits.
    "port/tests/test_raster_table.c": 4608,
    "port/tests/test_rect_table.c": 4096,
}
# The limit on the wider count of each case source (see the docstring), beside its limit in FILE_NUMBER_LIMITS on the
# data lines alone. Raster: 9,810 counted when the wider count was added, plus the 635 that were left under 4,608.
# Rect: 4,111 counted, plus a margin of 20 words.
FILE_WORD_LIMITS = {
    "port/tests/test_raster_table.c": 10445,
    "port/tests/test_rect_table.c": 4131,
}
# Word values that are test patterns of the port's own, so they do not count as word literals. A game word with the
# same value is not counted either. A value counts again as soon as it leaves this list. A new value needs the
# maintainer's review.
PORT_WORDS = {
    0x01234567: "a counting pattern (a seed)",
    0x12345678: "a counting pattern (a seed)",
    0x00123456: "a counting pattern (a depth gradient of the port's own)",
    0x02345678: "a counting pattern (a depth gradient of the port's own)",
    0xffedcbaa: "a counting pattern (a depth gradient of the port's own)",
    0xfdcba988: "a counting pattern (a depth gradient of the port's own)",
    0x9abcdef0: "a counting pattern (a seed)",
    0x9e3779b9: "the golden-ratio constant of hash functions (a seed)",
    0xdeadbeef: "a filler pattern (a seed)",
    0x55aa55aa: "alternate bits (a seed)",
    0x5a5a5a5a: "alternate bits (a seed)",
}
MAX_BLOB_CHARS = 1024
# The project's own artwork, the program icon of port/package/icon/README.md. These files are images and not text, so
# the file tests would refuse them. Each is pinned by its path and SHA-256: a pinned file skips only the file tests
# (type, binary, size), and its raw bytes still get the copy check. Other bytes at a pinned path fail, and the same
# bytes at another path get every test.
OWNER_ART = {
    "port/package/icon/Sloprano64.ico": "f86012e7ee7d233ba939cc050ce0158b84657f4a19cb0c73efbf34b04f1368bc",
    "port/package/icon/Sloprano64.icns": "bfe4281d12bfa85f7a773031c79e61c7aee93573be85b3742fe135ffe5f3ec67",
    "port/package/icon/Sloprano64-master.png": "8b1ab225b5e5eace511c141f0f72e244093c5aa362b33d8adf16ca86b3a45126",
    "port/package/icon/png/sloprano64-16.png": "83057ecc4e19738efea5082bda23ab05f561fe0f4a324f52941f85c2b97dc9da",
    "port/package/icon/png/sloprano64-20.png": "6ad1544099d4deb1e1d10ad847e2f427a73295adbfce0f884750a2a234318109",
    "port/package/icon/png/sloprano64-24.png": "30f30226153d9d80497d1ae33e84963be99a3d3b759b8cd060c93111d6f88776",
    "port/package/icon/png/sloprano64-32.png": "93e3ed590b72d6a88df3d87d459840df023b5a2a712f9ced10121498f39989ae",
    "port/package/icon/png/sloprano64-40.png": "75285e52788cfc943a0344db144befea682f06a454465154a0adb5df987f0081",
    "port/package/icon/png/sloprano64-48.png": "f692ba020dfff2330b49fe09658d855da49cf86f0512dff736e7f15491cceed2",
    "port/package/icon/png/sloprano64-64.png": "01c6fda90373a9affbfec2432b5da589391be315d9d27d18b4dd94326205f53a",
    "port/package/icon/png/sloprano64-96.png": "9fa48a138b7535ffd774a08b7274200ad3ef40179378bdaa1da259e513ec5787",
    "port/package/icon/png/sloprano64-128.png": "84544c69c042da293daaf658190daa8e5576eb9ad8627f008692fecc4c352ea2",
    "port/package/icon/png/sloprano64-256.png": "bb105088f95cbcf4cea6c0f560d4677d7f969722f2acac68b25e99f79319b4ec",
    "port/package/icon/png/sloprano64-512.png": "01f9eb372529ed381d7d4262f7d6b6e32e34efc53e6363c5be160c04c1de0753",
    "port/package/icon/png/sloprano64-1024.png": "9879f1151bc9dd8ea42a69b3e69ecc459507f5bd2cb3a96d52354caf0d6f7fc5",
}
NUMBER = re.compile(r"[-+]?(?:0[xX][0-9a-fA-F]+|0[bB][01]+|\d+\.?\d*(?:[eE][-+]?\d+)?)[uUlLfF]*")
CHAR = r"'(?:\\(?:x[0-9A-Fa-f]+|[0-7]{1,3}|.)|[^'\\\n])'"
ESC = r"\\(?:x[0-9A-Fa-f]+|[0-7]{1,3})"
INT = r"(?<![\w.])(?:0[xX][0-9a-fA-F]+|0[bB][01]+|\d+)[uUlL]*(?![\w.])"
HEXWORD = r"(?<![\w\\])[0-9A-Fa-f]+(?![\w])"
# The tokens of a data line, in the order of the test: a char literal or an escape first, then a number
# (with a float), then a hex word.
LINE_TOKEN = re.compile(f"(?P<char>{CHAR})|(?P<esc>{ESC})|(?P<num>(?<![\\w.]){NUMBER.pattern}(?![\\w.]))|"
                        f"(?P<hex>{HEXWORD})")
BYTE_TOKEN = re.compile(f"(?P<char>{CHAR})|(?P<esc>{ESC})|(?P<num>{INT})")
HEX_TOKEN = re.compile(HEXWORD)
SEPARATORS = re.compile(r"[^\w]*")
COMMENTS = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
# A word literal (see the docstring): in code, and inside a comment. The comments, strings and char literals are
# found in file order, so that a `//` or `/*` inside a string does not start a comment and a quote inside a comment
# does not start a string.
WORD_LITERAL = re.compile(r"(?<![\w.])(?:0[xX](?P<hex>[0-9a-fA-F]+)|(?P<dec>\d+))[uUlL]*(?![\w.])")
COMMENT_WORD = re.compile(r"(?<!\w)(?:0[xX](?P<hex>[0-9a-fA-F]+)[uUlL]*|(?P<bare>(?=[a-fA-F]*\d)[0-9a-fA-F]{5,}))(?!\w)")
NOT_CODE = re.compile(r'(?P<comment>//[^\n]*|/\*.*?\*/)|"(?:[^"\\\n]|\\.)*"|' + CHAR, re.S)
NOT_LINE_BREAK = re.compile(r"[^\n\r\v\f\x1c\x1d\x1e\x85\u2028\u2029]")  # str.splitlines() breaks at the others
BLOB_LINE = re.compile(r"^[A-Za-z0-9+/=]{16,}$")
# Inside a line: hex or base64 without `/` of 72 or more characters (longer than a sha256, and a path has
# `/`), or any word of the base64 alphabet of 256 or more.
BLOB_WORD = re.compile(r"(?<![A-Za-z0-9+/=])(?:[A-Za-z0-9+=]{72,}|[A-Za-z0-9+/=]{256,})(?![A-Za-z0-9+/=])")
HEX_DUMP = re.compile(r"^(?:[0-9A-Fa-f]+:\s*)?((?:[0-9A-Fa-f]{2}\s+){7,}[0-9A-Fa-f]{2})\b")
STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
ESCAPE = re.compile(r"\\(x[0-9A-Fa-f]+|[0-7]{1,3}|.)", re.S)
SIMPLE_ESCAPES = {"n": 10, "t": 9, "r": 13, "a": 7, "b": 8, "f": 12, "v": 11, "e": 27}
PATHLIKE = re.compile(rb"[A-Za-z0-9_./-]+")
ROM_MAGIC = {b"\x80\x37\x12\x40": None, b"\x37\x80\x40\x12": 2, b"\x40\x12\x37\x80": 4}


def list_files(root):
    root = Path(root).resolve()
    top = subprocess.run(["git", "-C", str(root), "rev-parse", "--show-toplevel"], capture_output=True, text=True)
    if top.returncode == 0:
        out = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--cached", "--others", "--exclude-standard",
                              "--", "."], capture_output=True, text=True, check=True).stdout
        return sorted(root / p for p in set(out.split("\0")) if p and (root / p).is_file())
    skip = {"build", "__pycache__", ".git"}
    return sorted(p for p in root.rglob("*") if p.is_file() and not skip & set(p.relative_to(root).parts))


def strip_comment(line):
    return re.sub(r"//.*|/\*.*?\*/", "", line)


def data_line(line):
    """The tokens of a data line, (kind, text) in order, or None if the line is not one (see the docstring)."""
    best = None
    for form in (strip_comment(line), line):
        tokens = [(m.lastgroup, m.group()) for m in LINE_TOKEN.finditer(form)]
        if tokens and SEPARATORS.fullmatch(LINE_TOKEN.sub(" ", form)):
            if best is None or token_count(tokens) > token_count(best):
                best = tokens
    return best


def token_count(tokens):
    return sum(max(1, len(text) // 2) if kind == "hex" else 1 for kind, text in tokens)


def data_runs(text):
    """The tokens of each run of data lines, as lists of (kind, text)."""
    runs, current = [], []
    for line in text.splitlines():
        tokens = data_line(line)
        if tokens:
            current += tokens
        elif strip_comment(line).strip():
            if current:
                runs.append(current)
            current = []
    if current:
        runs.append(current)
    return runs


def word_literals(text):
    """The word literals of the lines that are not data lines (see the docstring), as strings in file order."""
    # The code (spaces in place of each comment, string and char literal) and the comments (spaces in place of the
    # rest). Line breaks stay, so the lines stay paired.
    code, comments, at = [], [], 0
    for m in NOT_CODE.finditer(text):
        code += [text[at:m.start()], NOT_LINE_BREAK.sub(" ", m.group())]
        comments += [NOT_LINE_BREAK.sub(" ", text[at:m.start()]),
                     m.group() if m.group("comment") else NOT_LINE_BREAK.sub(" ", m.group())]
        at = m.end()
    code.append(text[at:])
    comments.append(NOT_LINE_BREAK.sub(" ", text[at:]))
    words = []
    for line, code_line, comment_line in zip(text.splitlines(), "".join(code).splitlines(),
                                             "".join(comments).splitlines(), strict=True):
        # A data line counts as byte tokens. If it is one only without its comments, its comments still count here.
        if data_line(line):
            if SEPARATORS.fullmatch(LINE_TOKEN.sub(" ", line)):
                continue
            code_line = ""
        found = [(m.start(), m) for m in WORD_LITERAL.finditer(code_line)]
        found += [(m.start(), m) for m in COMMENT_WORD.finditer(comment_line)]
        for _, m in sorted(found, key=lambda f: f[0]):
            digits = m.group("hex") or m.groupdict().get("bare")
            value = int(digits, 16) if digits else int(m.group("dec"))
            if value >= 256 and value not in PORT_WORDS:
                words.append(m.group())
    return words


def number_runs(text):
    """The number literals of each run of data lines, as lists of strings."""
    return [numbers for run in data_runs(text) if (numbers := [t for kind, t in run if kind == "num"])]


def char_value(literal):
    """The byte of a char literal or an escape."""
    body = literal[1:-1] if literal.startswith("'") else literal
    if body.startswith("\\"):
        e = body[1:]
        if e[0] == "x":
            return int(e[1:], 16) & 0xFF
        if e[0] in "01234567":
            return int(e, 8) & 0xFF
        return SIMPLE_ESCAPES.get(e, ord(e) & 0xFF)
    return ord(body) & 0xFF


def token_bytes(text):
    """The byte tokens of text in order (see the docstring): char literals, escapes, numbers up to 255."""
    out = bytearray()
    for m in BYTE_TOKEN.finditer(text):
        if m.lastgroup == "num":
            value = int_literal(m.group())
            if value < 256:
                out.append(value)
        else:
            out.append(char_value(m.group()))
    return bytes(out)


def hex_bytes(text):
    """The hex words of text, read as pairs in order. A word of odd length gives no bytes."""
    return bytes.fromhex("".join(w for w in HEX_TOKEN.findall(text) if len(w) % 2 == 0))


def int_literal(text):
    """The value of a C integer literal: a leading 0 means octal, as in C."""
    text = re.sub(r"[uUlL]+$", "", text)
    if re.fullmatch(r"[-+]?0[0-7]+", text):
        return int(text, 8)
    return int(text, 0) if re.match(r"[-+]?0[xXbB]", text) else int(text, 10)


def int_values(numbers):
    try:
        return [int_literal(n) & 0xFFFFFFFF for n in numbers]
    except ValueError:
        return []  # a float or a malformed literal: the run is not read as bytes


def table_decodings(numbers):
    """The byte strings that a run of integer literals can stand for (see the docstring)."""
    values = int_values(numbers)
    if not values:
        return []
    out = []
    for size in (1, 2, 4):
        if all(v < 1 << (8 * size) for v in values):
            out.append(b"".join(v.to_bytes(size, "big") for v in values))
            if size > 1:
                out.append(b"".join(v.to_bytes(size, "little") for v in values))
    width = lambda v: 1 if v < 0x100 else 2 if v < 0x10000 else 4
    for order in ("big", "little"):
        out.append(b"".join(v.to_bytes(width(v), order) for v in values))
    return out


def string_bytes(text):
    """The bytes of the file's C string literals, escapes decoded, joined in file order. A backslash-x with no hex
    digit after it (a Windows path in a Python raw string, for example) stands for the letter x."""
    def unescape(m):
        e = m.group(1)
        if e[0] == "x" and len(e) > 1:
            return chr(int(e[1:], 16) & 0xFF)
        if e[0] in "01234567":
            return chr(int(e, 8) & 0xFF)
        return chr(SIMPLE_ESCAPES.get(e, ord(e) & 0xFF))
    return b"".join(ESCAPE.sub(unescape, m.group(1)).encode("latin-1", "replace") for m in STRING.finditer(text))


def encoded_words(text):
    """(number of encoded characters, the words in file order) of the file's hex and base64 forms."""
    words, chars = [], 0
    for line in text.splitlines():
        if m := HEX_DUMP.match(line.strip()):
            hexdump = "".join(m.group(1).split())
            words.append(hexdump)
            chars += len(hexdump)
            continue
        bare = re.sub(r'\\n|["\',;]', "", line).strip()
        if BLOB_LINE.match(bare):
            words.append(bare)
            chars += len(bare)
        else:
            found = BLOB_WORD.findall(line)
            words += found
            chars += sum(len(w) for w in found)
    return chars, words


def decode_words(words):
    """The byte strings that the encoded words give, joined across lines: as hex and as base64."""
    out, joined = [], "".join(words)
    hex_only = re.sub(r"[^0-9A-Fa-f]", "", joined)
    if len(hex_only) >= 2:
        out.append(binascii.unhexlify(hex_only[:len(hex_only) // 2 * 2]))
    b64 = re.sub(r"[^A-Za-z0-9+/]", "", joined)
    if len(b64) >= 4:
        out.append(base64.b64decode(b64[:len(b64) // 4 * 4] + "", validate=False))
    return out


def check_text(rel, data):
    failures = []
    limit = FILE_BYTE_LIMITS.get(rel, MAX_FILE_BYTES)
    if len(data) > limit:
        failures.append(f"{rel}: {len(data)} bytes, more than {limit}. A source file this large is data.")
    if b"\0" in data:
        return failures + [f"{rel}: a binary file (it holds a NUL byte)."]
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        return failures + [f"{rel}: a binary file (it is not UTF-8 text)."]
    numbers = sum(token_count(run) for run in data_runs(text))
    number_limit = FILE_NUMBER_LIMITS.get(rel, MAX_TABLE_NUMBERS)
    if numbers > number_limit:
        failures.append(f"{rel}: data tables of {numbers} numbers in all (the limit is {number_limit}).")
    if rel in FILE_WORD_LIMITS:
        words = len(word_literals(text))
        if numbers + words > FILE_WORD_LIMITS[rel]:
            failures.append(f"{rel}: {numbers + words} numbers and words in all: data tables of {numbers} and "
                            f"{words} word literals on other lines (the limit is {FILE_WORD_LIMITS[rel]}).")
    chars, _ = encoded_words(text)
    if chars > MAX_BLOB_CHARS:
        failures.append(f"{rel}: {chars} characters of hex or base64 data in all (the limit is {MAX_BLOB_CHARS}).")
    return failures


class Index:
    """Hashed windows of the source bytes (see the docstring)."""

    def __init__(self, window=32, stride=32, every_window=False):
        """every_window also keeps the windows of names and paths, which this check leaves out (PATHLIKE). The search of
        the packages (port/package/romequal.py) keeps them: a program must not hold such bytes of the game either."""
        self.window, self.stride, self.every_window = window, stride, every_window
        self.sources, self.hashes = [], set()

    def add(self, name, data):
        self.sources.append((name, data))
        w = self.window
        for pos in range(0, len(data) - w + 1, self.stride):
            chunk = data[pos:pos + w]
            if len(set(chunk)) >= 4 and (self.every_window or not PATHLIKE.fullmatch(chunk)):
                self.hashes.add(hash(chunk))

    def longest(self, data, off):
        """The longest confirmed copy that holds data[off:off + window]: (start, source, offset, length)."""
        chunk, best = data[off:off + self.window], None
        for name, src in self.sources:
            at, tries = src.find(chunk), 0
            while at >= 0 and tries < 16:
                start, s = off, at
                while start > 0 and s > 0 and data[start - 1] == src[s - 1]:
                    start, s = start - 1, s - 1
                end = off + self.window
                while end < len(data) and s + end - start < len(src) and data[end] == src[s + end - start]:
                    end += 1
                if best is None or end - start > best[3]:
                    best = (start, name, s, end - start)
                at, tries = src.find(chunk, at + 1), tries + 1
        return best

    def find(self, data):
        """Each confirmed copy in data, in order: (offset in data, source name, offset in source, length)."""
        w, off = self.window, 0
        while off <= len(data) - w:
            hit = self.longest(data, off) if hash(data[off:off + w]) in self.hashes else None
            if hit:
                yield hit
                off = hit[0] + hit[3]
            else:
                off += 1


def rom_bytes(path):
    data = Path(path).read_bytes()
    swap = ROM_MAGIC.get(data[:4])
    if swap:
        out = bytearray(data[:len(data) - len(data) % swap])
        for i in range(swap):
            out[i::swap] = data[swap - 1 - i:len(out):swap]
        data = bytes(out)
    return data


def byte_strings(data):
    """(what, bytes) for each byte string of a file that the copy check reads."""
    out = [("", data)]
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        return out
    out.append(("its string literals hold ", string_bytes(text)))
    for run in number_runs(text):
        out += [("a number table holds ", blob) for blob in table_decodings(run)]
    out += [("its hex or base64 text holds ", blob) for blob in decode_words(encoded_words(text)[1])]
    out.append(("its byte tokens hold ", token_bytes(text)))
    out.append(("its byte tokens outside comments hold ", token_bytes(COMMENTS.sub(" ", text))))
    out.append(("its hex words hold ", hex_bytes(text)))
    out.append(("its hex words outside comments hold ", hex_bytes(COMMENTS.sub(" ", text))))
    return out


def copies(rel, data, index, allowed):
    """Failures for the source bytes in the byte strings of a file."""
    failures, seen = [], set()
    for what, blob in byte_strings(data):
        if len(blob) < index.window:
            continue
        for off, name, at, n in index.find(blob):
            digest = hashlib.sha1(blob[off:off + n]).hexdigest()
            if (rel, digest) in allowed:
                allowed[rel, digest] = True
                continue
            if digest in seen:
                continue
            seen.add(digest)
            where = f"bytes {off}..{off + n} are" if not what else what.rstrip()
            failures.append(f"{rel}: {where} {n} bytes of {name} at offset {at:#x} (sha1 {digest}).")
    return failures


def read_allow(path):
    """{(file, sha1): False} from the allow-list: reviewed copies that are not game data."""
    rows = {}
    if Path(path).exists():
        for number, line in enumerate(Path(path).read_text().splitlines(), 1):
            if line.strip() and not line.startswith("#"):
                fields = line.split("\t")
                if len(fields) != 3:
                    sys.exit(f"FAIL: {path}:{number}: expected FILE<TAB>SHA1<TAB>REASON")
                rows[fields[0], fields[1]] = False
    return rows


def check(root, index=None, allowed=None):
    root = Path(root).resolve()
    allowed = {} if allowed is None else allowed
    failures = []
    files = list_files(root)
    for path in files:
        rel = path.relative_to(root.parent).as_posix() if root.parent in path.parents else str(path)
        if rel in OWNER_ART:
            data = path.read_bytes()
            digest = hashlib.sha256(data).hexdigest()
            if digest != OWNER_ART[rel]:
                failures.append(f"{rel}: not the pinned file (SHA-256 {digest}, pinned {OWNER_ART[rel]}).")
            elif index is not None:
                failures += copies(rel, data, index, allowed)
            continue
        if path.suffix.lower() in BLOCKED_SUFFIXES:
            failures.append(f"{rel}: a {path.suffix} file. ROMs, archives, objects and assets never go into the "
                            "repository.")
            continue
        data = path.read_bytes()
        failures += check_text(rel, data)
        if index is not None:
            failures += copies(rel, data, index, allowed)
    if index is not None:
        failures += [f"{rel}: the allow-list row with sha1 {digest} matches no copy. Remove the row."
                     for (rel, digest), used in allowed.items() if not used]
    return files, failures


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--root", type=Path, default=PORT)
    ap.add_argument("--rom", type=Path, action="append", default=[])
    ap.add_argument("--extracted", type=Path, action="append", default=[])
    ap.add_argument("--allow", type=Path, default=PORT / "gamedata_allow.tsv")
    ap.add_argument("--window", type=int, default=32)
    ap.add_argument("--stride", type=int, default=32)
    args = ap.parse_args()
    index = None
    if args.rom or args.extracted:
        index = Index(args.window, args.stride)
        for rom in args.rom:
            index.add(rom.name, rom_bytes(rom))
        for top in args.extracted:
            for path in sorted(p for p in top.rglob("*") if p.is_file()):
                index.add(str(path.relative_to(top)), path.read_bytes())
    files, failures = check(args.root, index, read_allow(args.allow))
    what = f", compared with {len(index.sources)} sources ({len(index.hashes)} windows)" if index else ""
    print(f"game data check: {len(files)} files{what}")
    if failures:
        sys.exit("FAIL:\n  " + "\n  ".join(failures))


if __name__ == "__main__":
    main()
