#!/usr/bin/env python3
"""Writes the SPDX 2.3 JSON record of what a release is built from (docs/release/README.md, "Components").

    python3 -I tools/sbom.py [--launcher <checkout>] [-o sbom.spdx.json]

From the forge checkout holding this file, and the launcher checkout when given: each checkout's commit, every
submodule commit (`git submodule status --recursive`) with its URL, the SHA-256 of each patches/*.patch and each
checkout's Docker base images pinned by digest; then the pinned downloads of tools/pins.env and FFmpeg
(tools/ffmpeg/build.sh). The creation time is SOURCE_DATE_EPOCH, else the forge commit's time, so the same checkouts
give the same file.
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

FORGE = Path(__file__).resolve().parents[1]


def git(root, *args):
    return subprocess.run(["git", "-C", str(root), *args], check=True, capture_output=True, text=True).stdout


def read_env(path):
    pins = {}
    for line in Path(path).read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            name, value = line.split("=", 1)
            pins[name] = value
    return pins


def submodules(status, gitmodules):
    """(path, commit, url) of each `git submodule status --recursive` line; gitmodules(dir) gives that folder's
    .gitmodules text, or "" when it is not there (a submodule not initialised: its nested ones are not listed)."""
    found = []
    for line in status.splitlines():
        match = re.match(r"^[ +U-]?([0-9a-f]{40}) (\S+)", line)
        if not match:
            continue
        commit, path = match.groups()
        parent = max((p for p, _, _ in found if path.startswith(p + "/")), key=len, default="")
        relative = path[len(parent) + 1:] if parent else path
        url = "NOASSERTION"
        for block in re.findall(r"\[submodule [^]]*\]([^[]*)", gitmodules(parent)):
            fields = dict(re.findall(r"^\s*(path|url)\s*=\s*(\S+)", block, re.M))
            if fields.get("path") == relative:
                url = fields.get("url", url)
        found.append((path, commit, url))
    return found


def absolute(url, origin):
    """A submodule's address, as git reads a relative one (../<name>.git): from its parent's own."""
    while url.startswith("../"):
        origin, url = origin.rstrip("/").rpartition("/")[0], url[3:]
        if not url.startswith("../"):
            return f"{origin}/{url}"
    return url


def package(name, version, location, sha256=None, comment=None):
    ident = "SPDXRef-" + re.sub(r"[^A-Za-z0-9.-]", "-", name)
    entry = {"name": name, "SPDXID": ident, "versionInfo": version, "downloadLocation": location,
             "filesAnalyzed": False, "licenseConcluded": "NOASSERTION", "licenseDeclared": "NOASSERTION",
             "copyrightText": "NOASSERTION"}
    if sha256:
        entry["checksums"] = [{"algorithm": "SHA256", "checksumValue": sha256}]
    if comment:
        entry["comment"] = comment
    return entry


def checkout(root, name):
    root = Path(root)
    head = git(root, "rev-parse", "HEAD").strip()
    origin = git(root, "remote", "get-url", "origin").strip()
    top = package(name, head, "git+" + origin + "@" + head)

    def modules(folder):
        path = root / folder / ".gitmodules"
        return path.read_text() if path.is_file() else ""

    parts = [package(f"{name}:{path}", commit, f"git+{absolute(url, origin)}@{commit}" if url != "NOASSERTION" else url)
             for path, commit, url in submodules(git(root, "submodule", "status", "--recursive"), modules)]
    for patch in sorted((root / "patches").glob("*.patch")):
        parts.append(package(f"{name}:patches/{patch.name}", head, "NOASSERTION",
                             hashlib.sha256(patch.read_bytes()).hexdigest(), "applied to a submodule at build time"))
    images = set()
    for dockerfile in sorted((root / "tools").rglob("*Dockerfile")):
        images.update(re.findall(r"^FROM (?:--\S+ )*(\S+)@sha256:([0-9a-f]{64})", dockerfile.read_text(), re.M))
    for image, digest in sorted(images):
        location = f"docker://{image}@sha256:{digest}"
        parts.append(package(f"{name}:image:{image}", image.split(":")[-1], location, digest))
    return top, parts


def pinned(forge):
    pins = read_env(forge / "tools/pins.env")
    version = pins["LLVM_MINGW_VERSION"]
    base = f"https://github.com/mstorsjo/llvm-mingw/releases/download/{version}/llvm-mingw-{version}-ucrt-"
    parts = [package(f"llvm-mingw-{host}", version, base + asset, pins[f"LLVM_MINGW_SHA256_{host.upper()}"])
             for host, asset in (("macos", "macos-universal.tar.xz"), ("linux", "ubuntu-22.04-x86_64.tar.xz"),
                                 ("windows", "x86_64.zip"))]
    ffmpeg = (forge / "tools/ffmpeg/build.sh").read_text()
    version = re.search(r"^VERSION=(\S+)", ffmpeg, re.M).group(1)
    sha = re.search(r"^SHA256=([0-9a-f]{64})", ffmpeg, re.M).group(1)
    parts.append(package("ffmpeg", version, f"https://ffmpeg.org/releases/ffmpeg-{version}.tar.xz", sha))
    return parts


def document(forge, launcher=None, epoch=None):
    tops, parts = [], []
    for root, name in ((forge, "forge"), (launcher, "launcher")):
        if root:
            top, more = checkout(root, name)
            tops.append(top)
            parts += more
    parts += pinned(Path(forge))
    if epoch is None:
        epoch = int(git(forge, "log", "-1", "--format=%ct").strip())
    created = datetime.datetime.fromtimestamp(epoch, datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    commits = "-".join(top["versionInfo"][:12] for top in tops)
    relations = [{"spdxElementId": "SPDXRef-DOCUMENT", "relationshipType": "DESCRIBES",
                  "relatedSpdxElement": top["SPDXID"]} for top in tops]
    relations += [{"spdxElementId": tops[0]["SPDXID"], "relationshipType": "CONTAINS",
                   "relatedSpdxElement": part["SPDXID"]} for part in parts]
    return {"spdxVersion": "SPDX-2.3", "dataLicense": "CC0-1.0", "SPDXID": "SPDXRef-DOCUMENT",
            "name": "arkeyan-" + commits, "documentNamespace": "https://github.com/arkeyan-forge/forge/sbom/" + commits,
            "creationInfo": {"created": created, "creators": ["Tool: arkeyan-forge-sbom"]},
            "packages": tops + parts, "relationships": relations}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--launcher", type=Path)
    parser.add_argument("-o", "--output", type=Path)
    args = parser.parse_args()
    epoch = int(os.environ["SOURCE_DATE_EPOCH"]) if "SOURCE_DATE_EPOCH" in os.environ else None
    text = json.dumps(document(FORGE, args.launcher, epoch), indent=1, sort_keys=True) + "\n"
    if args.output:
        args.output.write_text(text)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
