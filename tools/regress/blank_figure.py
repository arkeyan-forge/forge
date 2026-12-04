#!/usr/bin/env python3
"""A never-played figure dump, as CreateBlankFigure (runtime/host/figures/figure_data.cpp) makes it, with a serial drawn
from a seed: two runs of a test get the same figure, so a run with no figure dumps (a fresh machine) still repeats.

    blank_figure.py <out.sky> <toy type> [--variant N] [--seed TEXT]
"""
import argparse
import hashlib
import os
import sys

BLOCK = 16
BLOCKS = 64
ACCESS_READ_ONLY = bytes((0x0F, 0x0F, 0x0F, 0x69))
ACCESS_READ_WRITE = bytes((0x7F, 0x0F, 0x08, 0x69))


def checksum(data):
    """CRC-16/CCITT-FALSE, the checksum Skylanders tags use."""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


def blank_figure(toy_type, variant=0, seed=""):
    data = bytearray(BLOCK * BLOCKS)
    data[0:4] = hashlib.sha256(f"{seed}/{toy_type}/{variant}".encode()).digest()[:4]
    data[4] = data[0] ^ data[1] ^ data[2] ^ data[3]
    data[5:8] = bytes((0x81, 0x01, 0x0F))
    data[0x10:0x12] = toy_type.to_bytes(2, "little")
    data[0x1C:0x1E] = variant.to_bytes(2, "little")
    data[0x1E:0x20] = checksum(data[:0x1E]).to_bytes(2, "little")
    for sector in range(BLOCKS // 4):
        at = (sector * 4 + 3) * BLOCK + 6
        data[at:at + 4] = ACCESS_READ_ONLY if sector == 0 else ACCESS_READ_WRITE
    return bytes(data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("out")
    parser.add_argument("toy_type", type=int)
    parser.add_argument("--variant", type=int, default=0)
    parser.add_argument("--seed", default="")
    args = parser.parse_args()
    if not 0 <= args.toy_type <= 0xFFFF or not 0 <= args.variant <= 0xFFFF:
        sys.exit("toy type and variant are 16-bit")
    with open(args.out, "wb") as out:
        out.write(blank_figure(args.toy_type, args.variant, args.seed))
    os.chmod(args.out, 0o644)


if __name__ == "__main__":
    main()
