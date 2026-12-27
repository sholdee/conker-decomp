#!/usr/bin/env python3
"""Compare the port's final save with the original's: all 2,048 bytes of the 16K EEPROM.

    savecompare.py PORT.eep REFERENCE.eep

PORT.eep is the file that the port's replay writes when it finishes (PORT_ORACLE_EEPROM_OUT, port/src/platform/cont.c).
REFERENCE.eep is the original's final.eep from the same session (port/oracle/README.md, "The EEPROM"). The first line
of the output says the result. Exit status: 0 when all 2,048 bytes are equal, 1 when they differ, 2 when a file is
missing or is not 2,048 bytes.
"""
import sys
from pathlib import Path

SIZE = 2048


def read_image(path):
    try:
        data = Path(path).read_bytes()
    except OSError as error:
        raise ValueError(f"save: cannot read {path}: {error.strerror}") from error
    if len(data) != SIZE:
        raise ValueError(f"save: {path} has {len(data)} bytes, not {SIZE}")
    return data


def compare(port, reference):
    """Returns (status, report): status 0 when the images are equal, else 1."""
    differ = [i for i in range(SIZE) if port[i] != reference[i]]
    if not differ:
        return 0, f"save: all {SIZE} bytes equal"
    first = differ[0]
    return 1, (f"save: {len(differ)} of {SIZE} bytes differ; the first is byte {first} (block {first // 8}): "
               f"port 0x{port[first]:02X}, original 0x{reference[first]:02X}")


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 2:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    try:
        port, reference = read_image(argv[0]), read_image(argv[1])
    except ValueError as error:
        print(error)
        return 2
    status, report = compare(port, reference)
    print(report)
    return status


if __name__ == "__main__":
    sys.exit(main())
