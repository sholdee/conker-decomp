"""A long test in several ctest tests, which run beside each other (play/CMakeLists.txt): --part K/N.

The test gives the names of all its groups of cases, in a fixed order, with their usual seconds. Each group goes into
the part that has the least time so far, the longest group first. So each group is in exactly one part, also a group
that is new and has no seconds of its own here, and the parts take about the same time. A group holds the cases that
need each other's files. Without --part the test runs every case, as before."""
import argparse


def part(text):
    """argparse type: "K/N" with 1 <= K <= N."""
    number, _, count = text.partition("/")
    if not (number.isdecimal() and count.isdecimal() and 1 <= int(number) <= int(count)):
        raise argparse.ArgumentTypeError(f"{text!r} is not K/N with K from 1 to N")
    return int(number), int(count)


def chosen(groups, which):
    """The names of the groups in part `which` (part()). groups: {name: seconds}."""
    number, count = which
    if count > len(groups):
        raise SystemExit(f"--part: {count} parts for {len(groups)} groups: a part would test nothing")
    time, names = [0.0] * count, [set() for _ in range(count)]
    for name in sorted(groups, key=lambda name: (-groups[name], name)):
        at = time.index(min(time))
        time[at] += groups[name]
        names[at].add(name)
    return names[number - 1]
