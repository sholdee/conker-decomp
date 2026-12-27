"""Helpers for the tests of the port's check scripts."""
import subprocess
import sys
from pathlib import Path

TOOLS = Path(__file__).resolve().parent.parent / "tools"
sys.path.insert(0, str(TOOLS))


def git(repo, *args):
    env = {"GIT_AUTHOR_NAME": "t", "GIT_AUTHOR_EMAIL": "t@t", "GIT_COMMITTER_NAME": "t", "GIT_COMMITTER_EMAIL": "t@t",
           "HOME": str(repo), "PATH": "/usr/bin:/bin"}
    subprocess.run(["git", "-C", str(repo), *args], check=True, capture_output=True, env=env)


def repo_with_base(tmp, files):
    """A git repository whose branch `port` has `files` ({path: text}), checked out on a branch `work`. It has a remote with
    the name `private` (port/tools/portbase.py). test_portbase.py makes repositories without one."""
    git(tmp, "init", "-q", "-b", "port")
    git(tmp, "remote", "add", "private", "nowhere")
    for rel, text in files.items():
        (tmp / rel).parent.mkdir(parents=True, exist_ok=True)
        (tmp / rel).write_text(text)
    git(tmp, "add", "-A")
    git(tmp, "commit", "-q", "-m", "base")
    git(tmp, "checkout", "-q", "-b", "work")
