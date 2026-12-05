#!/usr/bin/env python3
"""Checks that tools/ffmpeg/build.sh leaves a prefix built by the current recipe (build.sh and arkeyan_trig.h) alone,
and builds again one made by another recipe or by a build.sh from before the recipe was kept. Nothing is downloaded or
compiled: a build that goes past the up-to-date check stops at the checksum of a fake source archive."""
import os
import re
import shutil
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, "build.sh")
TRIG = os.path.join(HERE, "arkeyan_trig.h")
with open(BUILD, encoding="utf-8") as f:
    VERSION = re.search(r"^VERSION=(\S+)$", f.read(), re.M).group(1)

failures = 0


def check(condition, what, result=None):
    global failures
    if not condition:
        print("FAIL:", what)
        if result is not None:
            print(result.stdout, result.stderr)
        failures += 1


def prefix(root, recipe=True, libs=("libavcodec.a", "libavutil.a"), trig_extra=b"", build_extra=b""):
    os.makedirs(os.path.join(root, "lib"))
    for lib in libs:
        open(os.path.join(root, "lib", lib), "wb").close()
    if recipe:
        kept = os.path.join(root, "share", "ffmpeg-recipe")
        os.makedirs(kept)
        for source, extra in ((BUILD, build_extra), (TRIG, trig_extra)):
            with open(source, "rb") as f, open(os.path.join(kept, os.path.basename(source)), "wb") as out:
                out.write(f.read() + extra)
    return root


with tempfile.TemporaryDirectory() as scratch:
    work = os.path.join(scratch, "work")

    def run(name, **kwargs):
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(work)
        with open(os.path.join(work, f"ffmpeg-{VERSION}.tar.xz"), "wb") as f:
            f.write(b"not the FFmpeg source")
        return subprocess.run(["sh", BUILD, "host", prefix(os.path.join(scratch, name), **kwargs)],
                              env=dict(os.environ, FFMPEG_WORK=work), capture_output=True, text=True)

    result = run("current")
    check(result.returncode == 0 and "up to date" in result.stdout, "the current recipe is up to date", result)
    check(sorted(os.listdir(work)) == [f"ffmpeg-{VERSION}.tar.xz"], "an up-to-date prefix leaves the source alone")

    for name, kwargs in (("before-the-recipe", {"recipe": False}),
                         ("other-trig", {"trig_extra": b"/* older */\n"}),
                         ("other-build", {"build_extra": b"# older\n"}),
                         ("no-libavutil", {"libs": ("libavcodec.a",)})):
        result = run(name, **kwargs)
        check(result.returncode != 0 and "SHA-256" in result.stderr, f"{name}: built again", result)

if failures:
    raise SystemExit(f"{failures} failure(s)")
print("FFmpeg recipe checks passed")
