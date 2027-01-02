#!/usr/bin/env python3
"""Refuse kits whose game changed since the previous release while its version stayed the same.

The launcher rebuilds an installed game only when the release offers a different version (games/*/<id>/game.txt), so a
fix shipped without a bump never reaches the players who built that game before. Our other repositories are compared at
the commits each side pins; a release from before the split has every file elsewhere, so every game counts as changed.
Usage: tools/ci/game_versions.py [--since <ref>]  (default: the nearest v* tag behind HEAD, not on HEAD itself)
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import repos  # noqa: E402

GAMES = ("ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators", "racing", "battlegrounds",
         "lostislands", "cloudpatrol", "superchargers_wiiu", "ssa_wiiu", "imaginators_wiiu", "swapforce_wiiu",
         "trapteam_wiiu", "ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds")
# Racing (Wii), Battlegrounds, Lost Islands and Cloud Patrol (Android) and the 3DS editions share no engine folder with
# the others; the Wii U editions share theirs with each other.
ALCHEMY = GAMES[1:6]
# The tools whose changes reach a built game: the builder and what the kit packs or runs to build it.
KIT_TOOLS = ("tools/arkeyan-builder/", "tools/abi/", "tools/shaders/", "tools/thirdparty/", "tools/ffmpeg/",
             "tools/linux/", "tools/parity/", "tools/make_kit.sh", "tools/prepare_game.sh", "tools/build_windows.sh",
             "tools/build_linux.sh")
# The games translated from ARM code: the only ones tools/recompilers/armrecomp/ reaches.
ARM = ("battlegrounds", "lostislands", "cloudpatrol", "ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds",
       "racing_3ds")
CONSOLES = {"xbox360": ("ssa", *ALCHEMY), "wii": ("racing",), "wiiu": tuple(game for game in GAMES if game.endswith("_wiiu")),
            "3ds": tuple(game for game in GAMES if game.endswith("_3ds")), "mobile": ("battlegrounds", "lostislands", "cloudpatrol")}
NOT_BUILT = (".gitmodules", ".github/", "docs/", "tests/", "tools/git-hooks/")


def git(*arguments, folder="."):
    return subprocess.run(["git", "-C", folder, *arguments], check=True, capture_output=True, text=True).stdout


def tree(ref):
    """{path: (folder of its repository, blob)} of every file at a commit, our other repositories included."""
    found, pins = {}, {}
    for line in git("ls-tree", "-r", ref).splitlines():
        kind, blob, path = re.match(r"\S+ (\S+) (\S+)\t(.+)", line).groups()
        (pins if kind == "commit" else found)[path] = (".", blob)
    modules = git("show", f"{ref}:.gitmodules") if ".gitmodules" in found else ""
    for _, folder in repos.parse(modules):
        for line in git("ls-tree", "-r", pins.pop(folder)[1], folder=folder).splitlines():
            kind, blob, path = re.match(r"\S+ (\S+) (\S+)\t(.+)", line).groups()
            found[f"{folder}/{path}"] = (folder, blob)
    return found | pins


def affects(path, game):
    """Whether a changed path can change what the kit builds for this game."""
    if path.endswith(".md") or path.startswith(NOT_BUILT) or re.search(r"_test\.[a-z]+$", path):
        return False
    if path.startswith("tools/recompilers/armrecomp/"):
        return game in ARM
    if path.startswith("tools/"):
        return path.startswith(KIT_TOOLS)
    if path.startswith("games/"):
        folder = path.split("/")[2] if path.count("/") > 2 else ""
        return folder == game or (folder == "lux" and game == "ssa")
    if path.startswith("engines/alchemy/wiiu/"):
        return game.endswith("_wiiu")
    if path.startswith("engines/alchemy/shared/"):
        return game in ALCHEMY or game.endswith("_wiiu")
    if path.startswith("engines/"):
        return game in ALCHEMY
    for folder, games in CONSOLES.items():
        if path.startswith(f"consoles/{folder}/"):
            return game in games
    return True


def version(files, ref, game):
    """A game's version at that commit, None when it has no such game; games/<id>/ is the folder before the split."""
    path = next((p for p in files if re.fullmatch(rf"games/(?:[^/]+/)?{game}/game\.txt", p)), None)
    if path is None:
        return None
    folder, blob = files[path]
    match = re.search(r"^version=([0-9]+)\.([0-9]+)\.([0-9]+)$", git("cat-file", "blob", blob, folder=folder), re.M)
    if match is None:
        raise ValueError(f"{path} at {ref}: no version=X.Y.Z")
    return tuple(int(part) for part in match.groups())


def previous_release():
    excluded = [f"--exclude={tag}" for tag in git("tag", "--points-at", "HEAD", "--list", "v*").split()]
    return git("describe", "--tags", "--abbrev=0", "--match", "v*", *excluded, "HEAD").strip()


def problems(since):
    before, after = tree(since), tree("HEAD")
    blob = lambda files, path: files.get(path, (None, None))[1]
    changed = sorted(path for path in before.keys() | after.keys() if blob(before, path) != blob(after, path))
    found = []
    for game in GAMES:
        old, new = version(before, since, game), version(after, "HEAD", game)
        if old is None:
            continue  # new since that release: nothing to bump yet
        if new is None:
            raise ValueError(f"games/*/{game}/game.txt is gone")
        paths = [path for path in changed if affects(path, game)]
        shown = ".".join(map(str, new))
        if new < old:
            found.append(f"{game}: version {shown} is lower than {'.'.join(map(str, old))} in {since}")
        elif paths and new == old:
            found.append(f"{game}: {len(paths)} file(s) changed since {since} (first: {paths[0]}), version still "
                         f"{shown}: bump games/*/{game}/game.txt")
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--since", help="the previous release's tag or commit")
    args = parser.parse_args()
    since = args.since or previous_release()
    found = problems(since)
    for line in found:
        print(f"error: {line}", file=sys.stderr)
    if not found:
        print(f"game versions: every changed game is bumped since {since}")
    return 1 if found else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (ValueError, subprocess.CalledProcessError) as error:
        print(f"error: {error.stderr.strip() if isinstance(error, subprocess.CalledProcessError) else error}",
              file=sys.stderr)
        sys.exit(1)
