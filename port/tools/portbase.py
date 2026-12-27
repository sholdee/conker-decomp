"""The base commit of the checks that compare a change with what was there before.

port/tools/ratchet.py (with warnlimit.py and porteditcheck.py), port/tools/equiv/deep.py, port/oracle/check_attract.py
and port/package/allowcheck.py find their base here, so all of them compare with the same commit.

The base is the merge base of HEAD and a branch. The branch is the first of these:
1. the one that the check's own option names (--base or --base-ref),
2. the one that the variable PORT_BASE_REF names (port/toolchain/run.sh passes it into the container),
3. `private/port`, if the clone has a remote with the name `private`,
4. `origin/master`: the clone of the published repository.

A name REMOTE/BRANCH is always the remote's branch (refs/remotes/REMOTE/BRANCH), also if a local branch or a tag has the
same name.

In a clone with no remote named `private`, the base must differ from the tree under check. The tree of a fresh
clone is the published commit itself, and a comparison of a tree with itself finds nothing and passes. So if the tracked
files equal the merge base, the base is the nearest commit before it (by first parents) that differs, and the check reads
the last published change. New files that git does not track do not change this choice. In a clone with a remote named
`private` the merge base stays as it is.

If git cannot give the base, the check fails (BaseError) and says what is missing. It never goes on with another branch:
a name that does not exist, a clone with too little history, and a first commit with no parent are all errors. It also
fails if nobody named a branch, the repository has port/, and the merge base with `origin/master` has no port/. Then
`origin/master` is not the branch that this port comes from.

What the checks promise in a public clone: they compare your change, committed or not, with the published commit that it
starts from. If you changed nothing, they compare the last published change with the commit before it. They do not check
older published commits again. They cannot see a change that the original's compiler removes without a trace, for example
the body of `if (sizeof(long) == 8)`, and they do not know what a port edit does. For example, a new loop of the
decompilation far around a port edit also changes how often the port edit runs. porteditcheck.py reports such a change as
a change of the decompilation, and a person must read it. Bad intent is out of scope: the checks find the mistakes of an honest contributor. They do not stop a person who hides a
change on purpose, changes the checks themselves, or writes an approval that nobody gave. A maintainer runs the checks of
the published commit on each change and reads the trailers.

The user's settings of git must not change a result. So the git commands here and in the checks name their options for
color, prefixes, renames, relative paths and external tools on the command line.
"""
import os
import re
import subprocess
from pathlib import Path
from typing import NamedTuple

VARIABLE = "PORT_BASE_REF"
PRIVATE_REMOTE = "private"
PRIVATE_BRANCH = "private/port"
PORT_FOLDER = "port"
PUBLIC_BRANCH = "origin/master"


class BaseError(Exception):
    """git cannot give the base commit."""


class Base(NamedTuple):
    top: Path     # the top directory of the repository
    commit: str   # the full hash
    name: str     # for messages: the branch, or "the commit before BRANCH"
    published: bool = False  # True: the tracked files have no change, so the base is before the published commit


def git(where, *args):
    env = dict(os.environ, GIT_OPTIONAL_LOCKS="0")  # the container mounts the main .git directory read-only
    return subprocess.run(["git", "-C", str(where), *args], capture_output=True, text=True, errors="replace", env=env)


def paths(where, *args):
    """The paths that a git command with -z prints. Without -z git writes a name such as `é.c` in quotes, with escapes."""
    env = dict(os.environ, GIT_OPTIONAL_LOCKS="0")
    run = subprocess.run(["git", "-C", str(where), *args], capture_output=True, env=env)
    if run.returncode != 0:
        raise BaseError(f"git {args[0]}: {run.stderr.decode(errors='replace').strip()}")
    return [os.fsdecode(name) for name in run.stdout.split(b"\0") if name]


def is_reason(text):
    """True if the text of a trailer names a reason: three different words or more, each with two letters or more."""
    words = (re.sub(r"[\W\d_]", "", word).lower() for word in text.split())
    return len({word for word in words if len(word) >= 2}) >= 3


def is_private(where):
    """True if the repository has the remote `private`."""
    return PRIVATE_REMOTE in git(where, "remote").stdout.split()


def branch(where, ref=None):
    """The name of the branch that a change is compared with (the list above)."""
    return ref or os.environ.get(VARIABLE) or (PRIVATE_BRANCH if is_private(where) else PUBLIC_BRANCH)


def full_name(where, name):
    """The full name of a remote's branch, so that git cannot take a local branch or a tag of that name."""
    remotes = {PRIVATE_REMOTE, PUBLIC_BRANCH.split("/")[0], *git(where, "remote").stdout.split()}
    return f"refs/remotes/{name}" if any(name.startswith(remote + "/") for remote in remotes) else name


def is_shallow(where):
    return git(where, "rev-parse", "--is-shallow-repository").stdout.strip() == "true"


def missing_history(where):
    if is_shallow(where):
        return " This clone has only a part of the history: run `git fetch --unshallow` first."
    return ""


def unchanged(where, commit, committed=False):
    """True if the tracked files of the working tree (committed: the files of HEAD) equal the tree of commit."""
    diff = git(where, "diff", "--no-ext-diff", "--quiet", commit, *(["HEAD"] if committed else []), "--", ":/")
    if diff.returncode not in (0, 1):
        raise BaseError(f"git diff with {commit[:10]}: {diff.stderr.strip()}")
    return diff.returncode == 0


def find(where, ref=None, committed=False):
    """The Base for the repository that holds `where`. BaseError if git cannot give it. committed: for a check that reads
    commits only, so changes that are not committed do not choose the base."""
    top = git(where, "rev-parse", "--show-toplevel")
    if top.returncode != 0:
        raise BaseError(f"git cannot read the repository at {where}: {top.stderr.strip()}")
    top = Path(top.stdout.strip()).resolve()
    name = branch(top, ref)
    if git(top, "rev-parse", "--verify", "--quiet", f"{full_name(top, name)}^{{commit}}").returncode != 0:
        remote = name.split("/")[0] if name in (PRIVATE_BRANCH, PUBLIC_BRANCH) else None
        raise BaseError(f"the base {name} is not a commit of this repository. "
                        + (f"Fetch it (git fetch {remote}), or name" if remote else "Name")
                        + f" the branch that the change merges into with the option of the check or with {VARIABLE}=REF.")
    base = git(top, "merge-base", "HEAD", full_name(top, name))
    if base.returncode != 0:
        raise BaseError(f"no merge base of HEAD and {name}.{missing_history(top)}")
    commit = base.stdout.strip()
    if is_private(top):
        return Base(top, commit, name)
    if not (ref or os.environ.get(VARIABLE)) and (top / PORT_FOLDER).exists() and \
            git(top, "cat-file", "-e", f"{commit}:{PORT_FOLDER}").returncode != 0:
        raise BaseError(f"this repository has {PORT_FOLDER}/, but its merge base with {name} ({commit[:10]}) has none. So "
                        f"{name} is not the branch that this port comes from. Name the branch with the option of the check "
                        f"or with {VARIABLE}=REF. A remote with the name `{PRIVATE_REMOTE}` gives {PRIVATE_BRANCH}.")
    if not unchanged(top, commit, committed):
        return Base(top, commit, name)
    before, steps = commit, 0
    while unchanged(top, before, committed):  # more than one step only if a commit changed nothing
        parent = git(top, "rev-parse", "--verify", "--quiet", f"{before}^1^{{commit}}")
        if parent.returncode != 0:
            raise BaseError(f"the tree under check is the tree of {name} ({commit[:10]}), and git has no commit before "
                            f"it to compare with.{missing_history(top)}")
        before, steps = parent.stdout.strip(), steps + 1
    return Base(top, before, f"the commit before {name}" if steps == 1 else f"the last different commit before {name}", True)


def changed_files(base):
    """The paths, from the top directory, that differ between the base and the working tree, with the new files that
    git does not ignore."""
    return sorted({*paths(base.top, "diff", "-z", "--name-only", "--no-relative", "--no-renames", base.commit, "--", ":/"),
                   *paths(base.top, "ls-files", "-z", "--others", "--exclude-standard", "--full-name", "--", ":/")})
