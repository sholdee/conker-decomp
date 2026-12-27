"""The ratchet rules that the port's count checks share (port/tools/warnlimit.py, port/tools/porteditcheck.py).

A limit file has one row `KEY LIMIT` or `KEY LIMIT pending=N` for each class. The key is every field but
the limit and the pending amount, so it can hold a space (`gcc game -Wformat 3`). `#` starts a comment.
PENDING is the part of the limit that a merged raise gave and that no change has used yet (0 if left out).
The rules follow tools/devicecheck.py, for a check that runs locally and not in CI:

- The base rows are the limit file of the base commit: the merge base of HEAD and the base branch
  (the branch that changes merge into; port/tools/portbase.py finds it), read with `git show`. When the base commit has no such file (the change adds it), the change's own file is the
  base. When git cannot give a base commit, the check fails (BaseError): only an explicit option of the
  check may skip the base.
- The invariant, for every row of the change's own file: count + pending == limit. A change that adds k
  sites lowers pending by k. A change that removes k sites lowers the limit by k and keeps pending. On the
  base branch itself the merge base is HEAD, so the invariant is checked there too. Pending is never
  below 0.
- A count above its base limit fails.
- A raise: a row whose limit or pending is above the base row's. Both must go up by the same amount, and
  the change must touch the limit files (LIMIT_FILES) and nothing else: a raise-only change. It is merged
  first; then the change that adds the sites uses the pending amount.
- A caller that can give the base's counts (base_counts) also gets the invariant checked on the base rows,
  so headroom that no raise gave (two merged changes that each lowered the limit for one removed site)
  fails at once.
"""
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import portbase  # noqa: E402
from portbase import BaseError  # noqa: E402,F401  (the callers catch ratchet.BaseError)


LIMIT_FILES = ("port/portedits_max.txt", "port/warnings_max.txt")


def parse_limits(text, source="limit file"):
    """{key: (limit, pending)} of a limit file."""
    limits = {}
    for number, line in enumerate(text.splitlines(), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        fields = line.split()
        pending = 0
        if fields and re.fullmatch(r"pending=-?\d+", fields[-1]):
            pending = int(fields.pop()[len("pending="):])
        if len(fields) < 2 or not fields[-1].isdigit():
            raise ValueError(f"{source}:{number}: expected 'KEY LIMIT' or 'KEY LIMIT pending=N', found {line!r}")
        key = " ".join(fields[:-1])
        if key in limits:
            raise ValueError(f"{source}:{number}: {key} is given twice")
        limits[key] = (int(fields[-1]), pending)
    return limits


def format_row(key, limit, pending=0):
    return f"{key} {limit}" + (f" pending={pending}" if pending else "")


def read_limits(path):
    return parse_limits(Path(path).read_text(), str(path))


def base_text(path, base_ref=None):
    """(text of `path` at the base (portbase.find) or None if the base has no such file, a note, the base commit).
    Raises BaseError when there is no base."""
    path = Path(path).resolve()
    top, commit, base_ref, _ = portbase.find(path.parent, base_ref)
    rel = path.relative_to(top).as_posix()
    shown = subprocess.run(["git", "-C", str(top), "show", f"{commit}:{rel}"], capture_output=True, text=True)
    if shown.returncode != 0:
        return None, f"{rel} is new (not in {base_ref} at {commit[:10]}): the change's own limits are the base", commit
    return shown.stdout, f"base limits: {rel} at {commit[:10]} ({base_ref})", commit


def base_limits(path, base_ref=None):
    """The limits of `path` at the merge base (None when the base has no such file) and a note."""
    text, note, _ = base_text(path, base_ref)
    return (None if text is None else parse_limits(text, f"{Path(path).name} of the base")), note


def changed_paths(where, commit, *paths):
    """The paths under `paths` (default: the whole repository) that differ between `commit` and the working
    tree, new files that git does not ignore included."""
    paths = paths or (":/",)
    return sorted({*portbase.paths(where, "diff", "-z", "--name-only", "--no-relative", "--no-renames", commit, "--", *paths),
                   *portbase.paths(where, "ls-files", "-z", "--others", "--exclude-standard", "--full-name", "--", *paths)})


def other_changes(where, commit):
    """The changed paths, against commit, that are not limit files: a raise-only change has none."""
    return [p for p in changed_paths(where, commit) if p not in LIMIT_FILES]


def compare(counts, own, base=None, open_keys=False, limit_name="the limit file", other_paths=None,
            base_counts=None):
    """Apply the ratchet. counts: KEY -> count now. own, base: KEY -> (limit, pending) or KEY -> limit, of the
    change's file and of the base (None: own). open_keys: a key that a file does not name has the row (0, 0)
    (warning classes); otherwise every key of counts needs a row. other_paths: the paths that the change
    touches besides the limit files (None: unknown, so no raise passes). base_counts: KEY -> count at the
    base, for the keys that the caller can count there. Returns (failures, notes, rows); rows are (key,
    count, base limit)."""
    row = lambda v: v if isinstance(v, tuple) else (v, 0)
    own = {k: row(v) for k, v in own.items()}
    base = own if base is None else {k: row(v) for k, v in base.items()}
    base_counts = base_counts or {}
    failures, notes, rows = [], [], []
    keys = sorted(set(counts) | set(base) | set(own)) if open_keys else list(counts)
    if not open_keys:
        failures += [f"{key}: {limit_name} names a class that does not exist." for key in own if key not in counts]

    def row_of(limits, key):
        return limits.get(key, (0, 0) if open_keys else None)

    for key in keys:
        n, b, mine = counts.get(key, 0), row_of(base, key), row_of(own, key)
        rows.append((key, n, b[0] if b else None))
        if b is None:
            failures.append(f"{key}: the base limit file has no row for this class.")
            continue
        if mine is None:
            failures.append(f"{key}: {limit_name} in this change has no row for this class.")
            continue
        (limit, pending), (base_limit, base_pending) = mine, b
        if key in base_counts and base_counts[key] + base_pending != base_limit:
            failures.append(f"{key}: at the base, the count {base_counts[key]} + pending {base_pending} is not the "
                            f"limit {base_limit}. The base has headroom that no raise gave: fix the base first.")
        if n > base_limit:
            failures.append(f"{key}: {n} is {n - base_limit} above the base limit {base_limit}. Remove what you "
                            f"added, or raise the limit and pending first, in a raise-only change that is merged "
                            "before this one.")
        if pending < 0:
            failures.append(f"{key}: pending is {pending}. It is never below 0.")
        elif n + pending != limit:
            fix = (format_row(key, n + pending, pending) if n < limit - pending
                   else format_row(key, limit, limit - n) if limit >= n else None)
            failures.append(f"{key}: the count {n} + pending {pending} is not the limit {limit} in {limit_name}."
                            + (f" Write `{fix}`." if fix else ""))
        if limit > base_limit or pending > base_pending:
            if limit - base_limit != pending - base_pending:
                failures.append(f"{key}: a raise must raise the limit and pending by the same amount (the limit "
                                f"{base_limit} -> {limit}, pending {base_pending} -> {pending}).")
            elif other_paths is None or other_paths:
                which = "it cannot tell what else the change touches" if other_paths is None else \
                    f"it also changes {len(other_paths)} other files ({', '.join(other_paths[:3])})"
                failures.append(f"{key}: this change raises the limit from {base_limit} to {limit}, but {which}. A "
                                f"raise changes the limit files ({', '.join(LIMIT_FILES)}) and nothing else.")
            else:
                notes.append(f"NOTE: {key}: this raise-only change raises the limit and pending by "
                             f"{limit - base_limit}. Merge it into the base first.")
    return failures, notes, rows
