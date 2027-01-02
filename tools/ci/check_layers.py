#!/usr/bin/env python3
"""No repository includes code of a higher one, and no game another game's (docs/architecture/repositories.md).

The order is .gitmodules's, lowest first, then the forge. Run: python3 -I tools/ci/check_layers.py
"""
import os
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import repos  # noqa: E402

# The include roots, in the compilers' order. A name two roots hold is the first one's.
ROOTS = ("common", "consoles", "engines", "runtime", "consoles/mobile", "tools/recompilers/armrecomp")
# What the program common/ is built into provides: the runtime here, Arkeyan Launcher there.
PROVIDED = "runtime/platform/platform.h"


def owner(path, mounts):
    """The index of the repository a file is in; the forge comes last."""
    return next((i for i, mount in enumerate(mounts) if path.startswith(mount + "/")), len(mounts))


def problems(files, mounts, read):
    known, found = set(files), []
    for file in files:
        if file.startswith("thirdparty/") or not re.search(r"\.(cpp|h|mm|inc)$", file):
            continue
        mine = owner(file, mounts)
        for include in re.findall(r'^\s*#\s*include\s+"([^"]+)"', read(file), re.M):
            paths = (os.path.normpath(os.path.join(root, include)).replace(os.sep, "/")
                     for root in (os.path.dirname(file), *ROOTS))
            target = next((path for path in paths if path in known), None)
            if target is None or target == PROVIDED:
                continue
            other = owner(target, mounts)
            games = other < len(mounts) and mounts[other].startswith("games/") and file.startswith("games/")
            if other > mine or (games and other != mine):
                found.append(f"{file}: includes {target}")
    return found


def self_test():
    text = {"common/a.h": "", "runtime/b.h": '#include "a.h"\n', "common/c.cpp": '#include "b.h"\n',
            "games/x/d.h": "", "games/y/e.cpp": '#include "../x/d.h"\n#include "b.h"\n'}
    expected = ["common/c.cpp: includes runtime/b.h", "games/y/e.cpp: includes games/x/d.h"]
    assert sorted(problems(list(text), ["common", "runtime", "games/x", "games/y"], text.get)) == expected


if __name__ == "__main__":
    self_test()
    read = lambda file: Path(repos.ROOT, file).read_text(encoding="utf-8", errors="replace")
    wrong = problems(repos.files(), [path for _, path in repos.repositories()], read)
    print("\n".join(wrong + [f"layers: {len(wrong)} include(s) of a higher repository"]))
    sys.exit(1 if wrong else 0)
