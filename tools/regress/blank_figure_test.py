#!/usr/bin/env python3
"""Checks tools/regress/blank_figure.py against the layout CreateBlankFigure (runtime/host/figures/figure_data.cpp) writes:
the checksum, the serial and its check byte, the toy type, the variant, the access bits and the zeroed data blocks."""
import os
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import blank_figure  # noqa: E402

failures = 0


def check(condition, what):
    global failures
    if not condition:
        print("FAIL:", what)
        failures += 1


# CRC-16/CCITT-FALSE's published check value.
check(blank_figure.checksum(b"123456789") == 0x29B1, "checksum of 123456789")

tag = blank_figure.blank_figure(3400, 0x4515, "seed")
check(len(tag) == 1024, "1 KB")
check(tag[4] == tag[0] ^ tag[1] ^ tag[2] ^ tag[3], "serial check byte")
check(tag[5:8] == bytes((0x81, 0x01, 0x0F)), "SAK and ATQA")
check(int.from_bytes(tag[0x10:0x12], "little") == 3400, "toy type")
check(int.from_bytes(tag[0x1C:0x1E], "little") == 0x4515, "variant")
check(int.from_bytes(tag[0x1E:0x20], "little") == blank_figure.checksum(tag[:0x1E]), "header checksum")
for sector in range(16):
    at = (sector * 4 + 3) * 16 + 6
    check(tag[at:at + 4] == (bytes((0x0F, 0x0F, 0x0F, 0x69)) if sector == 0 else bytes((0x7F, 0x0F, 0x08, 0x69))),
          f"sector {sector} access bits")
data = [b for block in range(2, 64) if block % 4 != 3 for b in tag[block * 16:block * 16 + 16]]
check(not any(data), "data blocks zero (a never-played figure)")
check(tag == blank_figure.blank_figure(3400, 0x4515, "seed"), "same seed, same figure")
check(tag[:4] != blank_figure.blank_figure(3400, 0x4515, "other")[:4], "another seed, another serial")

with tempfile.TemporaryDirectory() as folder:
    out = os.path.join(folder, "f.sky")
    tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "blank_figure.py")
    status = subprocess.run([sys.executable, "-I", tool, out, "14", "--seed", "s"]).returncode
    check(status == 0 and open(out, "rb").read() == blank_figure.blank_figure(14, 0, "s"), "the command writes it")
    check(subprocess.run([sys.executable, "-I", tool, out, "70000"], capture_output=True).returncode != 0,
          "a toy type over 16 bits is refused")

print("PASS" if failures == 0 else "FAIL")
sys.exit(1 if failures else 0)
