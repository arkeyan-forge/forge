#!/usr/bin/env python3
"""Checks that kit_relink.py --pack keeps no build-machine path in the link recipe: an Android link's --sysroot becomes
the kit's own sysroot. A fake build.ninja is only listed by ninja -t commands, nothing is compiled."""
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))

with tempfile.TemporaryDirectory() as scratch:
    build, kit = os.path.join(scratch, "build"), os.path.join(scratch, "kit")
    os.makedirs(os.path.join(build, "CMakeFiles", "Arkeyan-Builder.dir"))
    open(os.path.join(build, "CMakeFiles", "Arkeyan-Builder.dir", "main.cpp.o"), "wb").close()
    open(os.path.join(build, "libavcodec.a"), "wb").close()
    with open(os.path.join(build, "build.ninja"), "w") as f:
        f.write("rule link\n  command = clang++ --target=aarch64-none-linux-android28"
                " --sysroot=/opt/android-ndk/sysroot $in -o $out -llog\n"
                "build Arkeyan-Builder: link CMakeFiles/Arkeyan-Builder.dir/main.cpp.o libavcodec.a\n")
    result = subprocess.run([sys.executable, "-I", os.path.join(HERE, "kit_relink.py"), "--pack", build, kit],
                            capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit("FAIL: --pack: " + result.stdout + result.stderr)
    with open(os.path.join(kit, "relink", "arkeyan-builder.json")) as f:
        recipe = json.load(f)
    if "--sysroot=${KIT}/sysroot" not in recipe or any("/opt/" in arg for arg in recipe):
        sys.exit("FAIL: the recipe keeps the build machine's sysroot: " + " ".join(recipe))
print("kit_relink: OK")
