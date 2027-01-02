#!/usr/bin/env python3
"""The forge's own repositories: submodules of this one, listed in .gitmodules from the lowest layer to the highest
(docs/architecture/repositories.md). A repository includes only what stands above it in that list.

    python3 -I tools/repos.py setup            fetch every submodule, install the hooks in this clone and in each
    python3 -I tools/repos.py status           each repository: its folder, branch, pin and local changes
    python3 -I tools/repos.py update [name...] check out origin/main in these (default: all) and stage the new pins
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def git(folder, *args):
    return subprocess.run(["git", "-C", str(folder), *args], check=True, capture_output=True).stdout.decode()


def parse(gitmodules):
    """[(name, path)] of our repositories in a .gitmodules text: those whose address is relative (../<name>.git)."""
    found = []
    for block in re.findall(r"\[submodule [^]]*\]([^[]*)", gitmodules):
        fields = dict(re.findall(r"^\s*(path|url)\s*=\s*(\S+)", block, re.M))
        match = re.fullmatch(r"\.\./([\w.-]+?)(?:\.git)?", fields.get("url", ""))
        if match and "path" in fields:
            found.append((match.group(1), fields["path"]))
    return found


def repositories(root=ROOT):
    path = os.path.join(str(root), ".gitmodules")
    return parse(open(path, encoding="utf-8").read()) if os.path.isfile(path) else []


def files(root=ROOT, *options):
    """`git ls-files <options>` here and in each of our repositories, as paths from this one."""
    found = []
    for prefix in ["", *(path + "/" for _, path in repositories(root))]:
        folder = os.path.join(str(root), prefix)
        if prefix and not os.path.exists(os.path.join(folder, ".git")):
            sys.exit(f"error: {prefix} is empty: run python3 -I tools/repos.py setup")
        found += [prefix + name for name in git(folder, "ls-files", "-z", *options).split("\0") if name]
    return found


def setup():
    # Unix line endings on Windows too: the patches do not apply to thirdparty/ otherwise.
    subprocess.run(["git", "-C", ROOT, "-c", "core.autocrlf=false", "-c", "core.eol=lf",
                    "submodule", "update", "--init", "--recursive"], check=True)
    git(ROOT, "config", "core.hooksPath", "tools/git-hooks")
    git(ROOT, "config", "push.recurseSubmodules", "check")  # never a pin nobody else can fetch
    for name, path in repositories():
        git(os.path.join(ROOT, path), "config", "core.hooksPath", "../" * (path.count("/") + 1) + "tools/git-hooks")
        print(f"{name}: ready in {path}")


def status():
    for name, path in repositories():
        folder = os.path.join(ROOT, path)
        pin = git(ROOT, "ls-tree", "HEAD", path).split()[2]
        head = git(folder, "rev-parse", "HEAD").strip()
        branch = git(folder, "branch", "--show-current").strip() or "(pin)"
        notes = [] if head == pin else [f"{git(folder, 'rev-parse', '--short', 'HEAD').strip()} checked out"]
        if git(folder, "status", "--porcelain").strip():
            notes.append("uncommitted changes")
        print(f"{name:18} {path:26} {pin[:10]} {branch}{': ' if notes else ''}{', '.join(notes)}")


def update(names):
    known = dict(repositories())
    unknown = set(names) - set(known)
    if unknown:
        sys.exit(f"error: no repository {', '.join(sorted(unknown))}")
    for name in names or known:
        folder = os.path.join(ROOT, known[name])
        if git(folder, "status", "--porcelain").strip():
            sys.exit(f"error: {known[name]} has uncommitted changes")
        git(folder, "fetch", "-q", "origin", "main")
        git(folder, "checkout", "-q", "--detach", "FETCH_HEAD")
        git(ROOT, "add", known[name])
        print(f"{name}: {git(folder, 'log', '-1', '--format=%h %s').strip()}")


if __name__ == "__main__":
    command, names = (sys.argv[1:2] or ["help"])[0], sys.argv[2:]
    if command == "setup" and not names:
        setup()
    elif command == "status" and not names:
        status()
    elif command == "update":
        update(names)
    else:
        sys.exit(__doc__)
