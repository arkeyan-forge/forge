"""The macOS kit's sdk/: what a game's link needs of Apple's SDK, so that a player needs no Xcode (tools/make_kit.sh).

    python3 -I kit_sdk_stubs.py <kit dir>

A stub (.tbd) names a system library and the symbols a program takes from it, nothing else. Each game's own link, without
the player's objects, is run here with Apple's linker; the program's import table then says which symbols the games take
from which library. The compiler has the C and C++ libraries already. A library the linker added by itself (a framework's
own dependency) is added to the game's link.args: the player's linker does not look for it.
"""
import collections
import os
import pathlib
import re
import subprocess
import sys
import tempfile

BUILT_IN = ("libSystem", "libc++")


def run(*command):
    return subprocess.run(command, check=True, capture_output=True, text=True).stdout


def apple_link(args, kit, out):
    """The player's link command for Apple's clang; the symbols of the game's code are left undefined."""
    version = args[args.index("-target") + 1].removeprefix("aarch64-macos.")
    result = ["/usr/bin/clang++", "-arch", "arm64", "-mmacosx-version-min=" + version, "-Wl,-undefined,dynamic_lookup"]
    for arg in args[args.index("-target") + 2:]:
        if arg != "${OBJECTS}" and not arg.startswith(("-F${KIT}", "-L${KIT}")):
            result.append(arg.replace("${KIT}", str(kit)).replace("${OUT}", str(out)))
    return result


def libraries(otool):
    """otool -L's libraries, by the name dyld_info gives them."""
    paths = [line.split(" (")[0].strip() for line in otool.splitlines()[1:]]
    return {pathlib.PurePosixPath(path).name.split(".")[0]: path for path in paths}


def imports(dyld_info):
    # Some programs' tables start each line with the import's number.
    found = re.findall(r"^\s+(?:0x[0-9A-Fa-f]+\s+)?(\S+).*\(from ([^)]+)\)$", dyld_info, re.MULTILINE)
    return [(library, symbol) for symbol, library in found]


def stub(path, symbols):
    text = "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-macos ]\ninstall-name: '%s'\n" % path
    if symbols:
        names = ", ".join("'%s'" % symbol for symbol in sorted(symbols))
        text += "exports:\n  - targets: [ arm64-macos ]\n    symbols: [ %s ]\n" % names
    return text + "...\n"


def linked(args, paths):
    """`args` and the libraries among `paths` it does not name."""
    missing = []
    for name, path in paths.items():
        if ".framework/" in path and name not in args:
            missing += ["-framework", name]
        elif ".framework/" not in path and "-l" + name.removeprefix("lib") not in args:
            missing.append("-l" + name.removeprefix("lib"))
    return args + missing


def main(kit):
    symbols, paths = collections.defaultdict(set), {}
    for recipe in sorted((kit / "commands").glob("*/link.args")):
        args = recipe.read_text().splitlines()
        with tempfile.TemporaryDirectory() as folder:
            out = pathlib.Path(folder) / "game"
            subprocess.run(apple_link(args, kit, out), check=True, stdout=subprocess.DEVNULL)
            found = {name: path for name, path in libraries(run("otool", "-L", str(out))).items() if name not in BUILT_IN}
            table = imports(run("xcrun", "dyld_info", "-imports", str(out)))
        if not any(library in found for library, _ in table):
            sys.exit("%s: dyld_info names no symbol of a system library" % recipe.parent.name)
        for library, symbol in table:
            if library in found:
                symbols[library].add(symbol)
        paths.update(found)
        recipe.write_text("\n".join(linked(args, found)) + "\n")
    for name, path in paths.items():
        folder = kit / "sdk" / ("Frameworks/%s.framework" % name if ".framework/" in path else "lib")
        folder.mkdir(parents=True, exist_ok=True)
        (folder / (name + ".tbd")).write_text(stub(path, symbols[name]))
    # Apple's linker writes these call stubs itself, the player's does not: the game would crash on the first one.
    for library in (kit / "lib").rglob("*.[ao]"):
        if "_objc_msgSend$" in run("nm", "-u", str(library)):
            sys.exit("%s calls Objective-C through selector stubs: compile it with -fno-objc-msgsend-selector-stubs"
                     % library.relative_to(kit))
    print("sdk/: %d system libraries, %d symbols" % (len(paths), sum(map(len, symbols.values()))))


if __name__ == "__main__":
    os.environ["LC_ALL"] = "C"
    main(pathlib.Path(sys.argv[1]).resolve())
