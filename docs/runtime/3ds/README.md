# 3DS runtime: what a Nintendo 3DS game needs from the host

> **Purpose:** what does the forge have for the 3DS versions of the games, and where is each piece? · **Status:** current (2026-12-24) · **Tags:** none

Five of the games came out on the Nintendo 3DS: Spyro's Adventure, Giants, Swap Force, Trap Team (all four on
Alchemy) and SuperChargers Racing. They share one console: an ARM11 processor, the PICA200 GPU and the Horizon system
with its services. Spyro's Adventure comes first. This area grows one piece per pull request.

| Piece | State |
|---|---|
| The files: cartridge dumps (NCSD), installable titles (CIA), program contents (NCCH), ExeFS, `.code`'s compression, RomFS | done: [containers.md](containers.md) |
| The code: ArmRecomp on the program's flat image, `svc` to the host | done: [armrecomp.md](../../tools/toolchain/armrecomp.md#a-3ds-program) |
| The host's kernel: memory, handles, the entry run to the first request to `srv:` | done: [kernel.md](kernel.md) |
| The host's services, threads, the GPU, sound, input, the portal on `ir:USER` | not started |

## Where the code is
[`runtime/disc/ctr.{h,cpp}`](../../../runtime/disc/ctr.cpp): the readers (`disc::CtrTitle`, `disc::CtrDecompressCode`).
[`runtime/3ds/`](../../../runtime/3ds/kernel.cpp): the kernel (`ctr::Kernel`) and `ArkeyanCtrRuntime`, built when
`ARKEYAN_3DS_ARM_DIR` names a translation.

## How to test it
`ArkeyanCtrTest` (in `ctest` and `tools/test_all.sh`) builds synthetic files. `ArkeyanCtrTest --disc <file> [--code
<out>] [--exheader <out>]` prints what a real decrypted dump holds and writes its decompressed `.code` and its extended
header (for `private/`, never the tree). `ArkeyanCtrKernelTest` calls the kernel as translated code does;
`ArkeyanCtrRuntime <file>` runs a game to its first service request ([kernel.md](kernel.md#running-it)).
