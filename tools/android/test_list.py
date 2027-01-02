"""Packs the host tests of an Android build for a device (tools/android/build.sh tests).

    ctest --show-only=json-v1 | python3 -I test_list.py <build dir> <output dir>

Copies each test's program into the output folder and writes tests.txt, one test a line: name, environment
(space-separated NAME=value), timeout in seconds, the exit code that means skipped (or nothing), where it runs ("app":
labelled android_app, in the test app; else "shell"), and the command with the program's name, separated by the unit
separator (0x1F: a tab is blank to the shell's read, and two in a row would merge); the command is shell-quoted. A test
whose arguments name a file of the build machine cannot run on a device: it is left out, and named.
"""
import json
import os
import shlex
import shutil
import sys

build, out = sys.argv[1:3]
tests = json.load(sys.stdin)["tests"]
lines = []
left_out = []
for test in tests:
    command = test.get("command") or []
    if not command:
        continue
    program = command[0]
    args = command[1:]
    if any(a.startswith("/") for a in args):
        left_out.append(test["name"])
        continue
    properties = {p["name"]: p["value"] for p in test.get("properties", [])}
    env = properties.get("ENVIRONMENT", [])
    name = os.path.basename(program)
    target = os.path.join(out, name)
    if not os.path.exists(target):
        shutil.copy2(program, target)
    timeout = int(float(properties.get("TIMEOUT", 120)))
    skip = str(properties.get("SKIP_RETURN_CODE", ""))
    mode = "app" if "android_app" in properties.get("LABELS", []) else "shell"
    lines.append("\x1f".join([test["name"], " ".join(env), str(timeout), skip, mode, shlex.join(["./" + name] + args)]))
with open(os.path.join(out, "tests.txt"), "w", newline="\n") as f:
    f.write("\n".join(lines) + "\n")
if left_out:
    print("left out (arguments name build files): " + " ".join(left_out))
