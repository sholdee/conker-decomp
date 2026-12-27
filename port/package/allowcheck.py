#!/usr/bin/env python3
"""Check that each change of the allow list of the packages, port/package/known-tables.tsv, is approved.

    port/package/allowcheck.py [--base REF] [--rulings FILE]

A row of the list lets a package hold bytes that equal bytes of the ROM, so a maintainer approves each change. Each
commit between the base (port/tools/portbase.py; REF names its branch) and HEAD that changes known-tables.tsv needs a
trailer line. It names the reason of the approval, in three words or more:

    Allow-List-Approval: the table grew by one byte and its contents are the same

As every git trailer, it stands in the last paragraph of the message, with the other trailers (Co-Authored-By). A
line in an earlier paragraph does not count. The older form of the trailer, `Owner-Ruling: N`, gives the number of a
decision in a separate list in place of the reason. It stays valid. If the clone has a remote with the name `private`,
only the older form counts.

A merge commit needs a trailer only if its own result of the list differs from all its parents. A change of the list
that is not committed stops the check too. With --rulings FILE (a text file with a list of numbered decisions) each
commit needs the older form, and each number must be in that file. Without it the check tests only that each such
commit has a trailer of a form that counts. port/ci.sh runs it without --rulings. If git cannot give the
base, or the clone has only a part of the history, the check stops with status 1: a missing commit can hold the change.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

REPO = Path(__file__).resolve().parents[2]
sys.path.append(str(REPO / "port/tools"))
import portbase  # noqa: E402

LIST = "port/package/known-tables.tsv"
APPROVAL = "Allow-List-Approval"
KEY = "Owner-Ruling"
VALUE = re.compile(r"(\d+)([a-z]?)")


def git(*args, repo=REPO):
    env = dict(os.environ, GIT_OPTIONAL_LOCKS="0")  # the container mounts the main .git directory read-only
    run = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, env=env)
    if run.returncode:
        raise SystemExit(f"allowcheck: git {' '.join(args)}: {run.stderr.strip()}")
    return run.stdout


def trailers(key, commit, repo=REPO):
    text = git("log", "--no-show-signature", "-1", f"--format=%(trailers:key={key},valueonly,unfold,separator=%x1f)", commit, repo=repo)
    return [value.strip() for value in text.strip().split("\x1f") if value.strip()]


# The first line of a decision in the file of --rulings: "Ruling N", "## Ruling N", a numbered line "N." or "- N:", or a
# part with a line of its own, such as "12b.".
HEAD = re.compile(r"(?:## )?Ruling (\d+)\b|(?:- )?(\d+[a-z]?)[.:](?:\s|$)")


def known_ruling(value, rulings):
    """A decision N is in the file when exactly one line starts it (HEAD). A number that starts two or more lines, for
    example in two numbered lists, names no one decision, and the check refuses it. A part such as 12b is in the file
    as a line of its own ("12b."), or as "(b)" or a line "b." in the block of decision 12: from its first line to the
    next line that starts a decision or a heading of the file."""
    number, part = VALUE.fullmatch(value).groups()
    lines = rulings.splitlines()
    starts = []  # (line index, the decision that the line starts, or None for a heading)
    for i, line in enumerate(lines):
        head = HEAD.match(line)
        if head or line.startswith("#"):
            starts.append((i, head and (head[1] or head[2])))
    own = [k for k, (_, ruling) in enumerate(starts) if ruling == value]
    if own or not part:
        return len(own) == 1
    blocks = [k for k, (_, ruling) in enumerate(starts) if ruling == number]
    if len(blocks) != 1:
        return False
    first = starts[blocks[0]][0]
    end = starts[blocks[0] + 1][0] if blocks[0] + 1 < len(starts) else len(lines)
    return any(f"({part})" in line or re.match(rf"\s*{part}\.(?:\s|$)", line) for line in lines[first:end])


def problems(base=None, rulings=None, repo=REPO):
    try:
        merge_base = portbase.find(repo, base, committed=True).commit
    except portbase.BaseError as e:
        raise SystemExit(f"allowcheck: {e}")
    if portbase.is_shallow(repo):
        raise SystemExit(f"allowcheck: the check reads every commit of the change.{portbase.missing_history(repo)}")
    numbers_only = rulings is not None or portbase.is_private(repo)
    out = []
    # Without --full-history git leaves out a side branch whose end has the same list as the merge, and with it the
    # commits on that branch that changed the list and changed it back.
    commits = git("rev-list", "--no-merges", "--full-history", f"{merge_base}..HEAD", "--", LIST, repo=repo).split()
    for merge in git("rev-list", "--merges", f"{merge_base}..HEAD", repo=repo).split():
        if git("show", "--cc", "--format=", merge, "--", LIST, repo=repo).strip():
            commits.append(merge)
    for commit in commits:
        title = git("log", "--no-show-signature", "-1", "--format=%h %s", commit, repo=repo).strip()
        values, reasons = trailers(KEY, commit, repo), [] if numbers_only else trailers(APPROVAL, commit, repo)
        if not values and (numbers_only or not reasons):
            out.append(f"{title}: changes {LIST} and has no trailer line "
                       + (f"'{KEY}: N'" if numbers_only else f"'{APPROVAL}: REASON'"))
        for reason in reasons:
            if not portbase.is_reason(reason):
                out.append(f"{title}: '{APPROVAL}: {reason}' does not name a reason in three words or more")
        for value in values:
            if not VALUE.fullmatch(value):
                out.append(f"{title}: '{KEY}: {value}' is not a number such as 12 or 12b")
            elif rulings is not None and not known_ruling(value, rulings):
                out.append(f"{title}: number {value} is not in the list of decisions")
    if git("status", "--porcelain", "--", LIST, repo=repo).strip():
        out.append(f"{LIST} has changes that are not committed. Commit them with the trailer "
                   + (f"'{KEY}: N'." if numbers_only else f"'{APPROVAL}: REASON'."))
    return out


def main():
    ap = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    ap.add_argument("--base")
    ap.add_argument("--rulings", type=Path)
    args = ap.parse_args()
    found = problems(args.base, args.rulings.read_text(encoding="utf-8") if args.rulings else None)
    for line in found:
        print(line)
    if found:
        sys.exit(f"allowcheck: each change of {LIST} needs a maintainer's approval (port/package/romequal.py)")
    print(f"allowcheck: each change of {LIST} since the merge base with {portbase.find(REPO, args.base, committed=True).name} is approved")


if __name__ == "__main__":
    main()
