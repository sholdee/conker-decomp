"""Check the extents of the linked display lists that the picture's asset tables declare.

usage: python3 -B picture_asset_sizes.py CONKER SOURCE...

Each declaration `extern Gfx NAME[N]` (several names may share one) in a SOURCE file gives the extent that
picture.c may read from that list. The script compares N * 8 with the size of NAME in the symbol table of the
linked program CONKER (`nm -S`). A smaller N cuts a list short; a larger N lets the walker read past it.
A private list or vertex array has no declaration. A comment line `sizes: Gfx NAME[N], ...` or
`sizes: Vtx NAME[N], ...` gives its extent (8 bytes per command, 16 per vertex) for the same check.
"""
import re
import subprocess
import sys

DECL = re.compile(r'^extern\s+(?:const\s+)?(Gfx)\s+([^;]+);', re.M)
SIZES = re.compile(r'^\s*sizes:\s+(Gfx|Vtx)\s+(.+?)(?:\*/)?$', re.M)
BYTES = {'Gfx': 8, 'Vtx': 16}
NAME = re.compile(r'\s*(\w+)\s*\[\s*(\d+)\s*\]\s*$')


def main():
    program, sources = sys.argv[1], sys.argv[2:]
    sizes = {}
    nm = subprocess.run(['nm', '-S', '--defined-only', program], capture_output=True, text=True, check=True)
    for line in nm.stdout.splitlines():
        parts = line.split()
        if len(parts) == 4:
            sizes[parts[3]] = int(parts[1], 16)
    bad, checked = 0, 0
    for path in sources:
        text = open(path).read()
        for decl in list(DECL.finditer(text)) + list(SIZES.finditer(text)):
            size = BYTES[decl[1]]
            for item in decl[2].split(','):
                m = NAME.match(item)
                if not m:
                    continue
                name, count = m[1], int(m[2])
                checked += 1
                if sizes.get(name) != count * size:
                    print(f'{path}: {name}[{count}] is {count * size} bytes; the program has {sizes.get(name)}')
                    bad += 1
    print(f'{checked} lists checked, {bad} differ')
    return 1 if bad or not checked else 0


if __name__ == '__main__':
    sys.exit(main())
