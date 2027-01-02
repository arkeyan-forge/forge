"""Writes arm_samples.inc again: each line's name is the sample's assembly, the rest comes from a processor.

    python3 -I tools/recompilers/armrecomp/record_samples.py <scratch folder> <command that runs an ARM Linux program>...

The command gets the program's path last, the samples on its input and gives the checksums on its output, for example
`qemu-arm -cpu cortex-a9`. Needs clang and lld on PATH. To add a sample, add a line `{ "<assembly>", {}, 0 },`.
"""

import re
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
TARGET = ["clang++", "--target=armv7a-linux-gnueabi", "-march=armv7-a", "-mfpu=neon", "-mfloat-abi=softfp"]
MARK = 0xFFFFFFFF  # between the samples: no instruction
FAULT = 0xDEAD


def assemble(samples: list[str], scratch: Path) -> list[list[int]]:
    """The words of each sample, from the section of a linked image."""
    lines = [f".long {MARK}\n" + sample.replace("; ", "\n") for sample in samples]
    source = scratch / "samples.s"
    source.write_text(".syntax unified\n.arm\n" + "\n".join(lines) + f"\n.long {MARK}\n")
    image = scratch / "samples.bin"
    link = ["-nostdlib", "-fuse-ld=lld", "-Wl,--oformat=binary", "-Wl,-Ttext=0", "-Wl,-e0"]
    subprocess.run([*TARGET, *link, str(source), "-o", str(image)], check=True)
    data = image.read_bytes()
    words = struct.unpack_from(f"<{len(data) // 4}I", data)
    groups: list[list[int]] = []
    for word in words:
        if word == MARK:
            groups.append([])
        else:
            groups[-1].append(word)
    return groups[:-1]  # after the last mark: what the linker adds


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 2
    scratch = Path(sys.argv[1])
    table = HERE / "arm_samples.inc"
    samples = re.findall(r'^\{ "([^"]+)"', table.read_text(), re.M)
    groups = assemble(samples, scratch)
    if len(groups) != len(samples):
        sys.exit(f"{len(samples)} samples, {len(groups)} assembled")
    program = scratch / "sample_runner"
    flags = ["-O1", "-ffreestanding", "-fno-builtin", "-fno-exceptions", "-fno-rtti", "-nostdlib", "-static"]
    subprocess.run([*TARGET, *flags, "-fuse-ld=lld", str(HERE / "sample_runner.cpp"), "-o", str(program)], check=True)
    stdin = b"".join(struct.pack(f"<I{len(group)}I", len(group), *group) for group in groups)
    stdout = subprocess.run([*sys.argv[2:], str(program)], input=stdin, stdout=subprocess.PIPE, check=True).stdout
    sums = struct.unpack(f"<{len(samples)}Q", stdout)
    for name, checksum in zip(samples, sums):
        if checksum == FAULT:
            sys.exit(f"{name}: the processor refuses it")
    with table.open("w", newline="\n") as out:
        out.write("// clang-format off\n")
        for name, group, checksum in zip(samples, groups, sums):
            out.write(f'{{ "{name}", {{ {", ".join(f"0x{word:08X}" for word in group)} }}, 0x{checksum:016X} }},\n')
    print(f"{len(samples)} samples")
    return 0


if __name__ == "__main__":
    sys.exit(main())
