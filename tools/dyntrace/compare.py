#!/usr/bin/env python3
"""compare.py A.ppm B.ppm [...]: compare raw frames (m64run.py --raw) numerically.

For each pair (A with each later file) it prints the mean absolute difference per channel (0-255) and the
share of pixels that differ by more than 24 in any channel. For one file it prints its mean brightness.
No packages are needed: the frames are binary PPM (P6) files.
"""
import sys


def load(path):
    data = open(path, "rb").read()
    parts = data.split(b"\n", 1)
    magic, w, h, _ = parts[0].split()
    assert magic == b"P6", path
    return int(w), int(h), parts[1]


def main():
    files = sys.argv[1:]
    if not files:
        sys.exit(__doc__)
    w, h, a = load(files[0])
    print("%s: %dx%d, mean %.1f" % (files[0], w, h, sum(a) / len(a)))
    for other in files[1:]:
        w2, h2, b = load(other)
        if (w2, h2) != (w, h):
            print("%s: size differs" % other)
            continue
        diff = sum(abs(x - y) for x, y in zip(a, b)) / len(a)
        changed = sum(1 for i in range(0, len(a), 3)
                      if max(abs(a[i] - b[i]), abs(a[i + 1] - b[i + 1]), abs(a[i + 2] - b[i + 2])) > 24)
        print("%s: mean %.1f, mean abs diff %.2f, pixels changed %.1f%%" % (
            other, sum(b) / len(b), diff, 100.0 * changed / (w * h)))


if __name__ == "__main__":
    main()
