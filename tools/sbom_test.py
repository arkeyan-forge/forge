#!/usr/bin/env python3
"""Checks tools/sbom.py on a fixture repository, and that Arkeyan-Builder's compiler pin matches tools/pins.env."""
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import sbom  # noqa: E402

FORGE = Path(__file__).resolve().parents[1]


def run(root, *args):
    subprocess.run(["git", "-C", str(root), *args], check=True, capture_output=True)


class SbomTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)  # Windows: git's objects are read-only
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def test_submodule_status(self):
        status = ("-" + "a" * 40 + " thirdparty/Lib\n"
                  " " + "b" * 40 + " thirdparty/Top (v1)\n"
                  "+" + "c" * 40 + " thirdparty/Top/deps/inner (heads/main)\n")
        modules = {"": '[submodule "lib"]\n\tpath = thirdparty/Lib\n\turl = https://example.org/lib.git\n'
                       '[submodule "top"]\n\tpath = thirdparty/Top\n\turl = https://example.org/top.git\n',
                   "thirdparty/Top": '[submodule "inner"]\n\tpath = deps/inner\n\turl = https://example.org/in.git\n'}
        found = sbom.submodules(status, lambda folder: modules.get(folder, ""))
        self.assertEqual(found, [("thirdparty/Lib", "a" * 40, "https://example.org/lib.git"),
                                 ("thirdparty/Top", "b" * 40, "https://example.org/top.git"),
                                 ("thirdparty/Top/deps/inner", "c" * 40, "https://example.org/in.git")])
        self.assertEqual(sbom.submodules("-" + "d" * 40 + " gone\n", lambda folder: ""),
                         [("gone", "d" * 40, "NOASSERTION")])

    def test_relative_address(self):
        forge = "https://github.com/arkeyan-forge/forge.git"
        self.assertEqual(sbom.absolute("../giants.git", forge), "https://github.com/arkeyan-forge/giants.git")
        self.assertEqual(sbom.absolute("https://example.org/lib.git", forge), "https://example.org/lib.git")

    def test_document(self):
        for path in ("tools/pins.env", "tools/ffmpeg/build.sh", "tools/linux/kit.Dockerfile"):
            (self.root / path).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(FORGE / path, self.root / path)
        (self.root / "patches").mkdir()
        (self.root / "patches/lib.patch").write_text("one\n")
        run(self.root, "init", "-q")
        run(self.root, "remote", "add", "origin", "https://example.org/forge.git")
        run(self.root, "add", "-A")
        run(self.root, "-c", "user.name=t", "-c", "user.email=t@t", "commit", "-qm", "fixture")
        first = sbom.document(self.root)
        self.assertEqual(first["spdxVersion"], "SPDX-2.3")
        names = {p["name"]: p for p in first["packages"]}
        self.assertIn("llvm-mingw-windows", names)
        self.assertIn("forge:image:ubuntu:24.04", names)
        self.assertEqual(names["ffmpeg"]["versionInfo"],
                         re.search(r"^VERSION=(\S+)", (FORGE / "tools/ffmpeg/build.sh").read_text(), re.M).group(1))
        self.assertEqual(sbom.document(self.root), first)  # same checkout, same record
        (self.root / "patches/lib.patch").write_text("two\n")
        changed = {p["name"]: p for p in sbom.document(self.root)["packages"]}
        self.assertNotEqual(changed["forge:patches/lib.patch"]["checksums"],
                            names["forge:patches/lib.patch"]["checksums"])
        ids = [p["SPDXID"] for p in first["packages"]]
        self.assertEqual(len(ids), len(set(ids)))
        json.dumps(first)

    def test_builder_matches_pins(self):
        pins = sbom.read_env(FORGE / "tools/pins.env")
        builder = (FORGE / "tools/arkeyan-builder/main.cpp").read_text()
        windows = builder[builder.index("#ifdef _WIN32"):builder.index("#elif")]
        self.assertIn(f"llvm-mingw {pins['LLVM_MINGW_VERSION']}", windows)
        self.assertIn(f"/{pins['LLVM_MINGW_VERSION']}/llvm-mingw-{pins['LLVM_MINGW_VERSION']}-ucrt-x86_64.zip", windows)
        self.assertIn(f'"{pins["LLVM_MINGW_SHA256_WINDOWS"]}"', windows)


if __name__ == "__main__":
    unittest.main()
