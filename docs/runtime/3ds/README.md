# 3DS runtime: what a Nintendo 3DS game needs from the host

> **Purpose:** what does the forge have for the 3DS versions of the games, and where is each piece? · **Status:** current (2026-12-24) · **Tags:** none

Five of the games came out on the Nintendo 3DS: Spyro's Adventure, Giants, Swap Force, Trap Team (all four on
Alchemy) and SuperChargers Racing. They share one console: an ARM11 processor, the PICA200 GPU and the Horizon system
with its services. Spyro's Adventure comes first. This area grows one piece per pull request.

| Piece | State |
|---|---|
| The files: cartridge dumps (NCSD), installable titles (CIA), program contents (NCCH), ExeFS, `.code`'s compression, RomFS | done: [containers.md](containers.md) |
| The code: ArmRecomp on the program's flat image, `svc` to the host | done: [armrecomp.md](../../tools/toolchain/armrecomp.md#a-3ds-program) |
| The host's kernel: memory, handles, threads on two cores | done: [kernel.md](kernel.md) |
| The host's services, the window, input | Spyro's Adventure into its first level, Giants, Swap Force and Trap Team into play; SuperChargers Racing to its vehicle choice: [services.md](services.md) |
| The CPU renderer: PICA200 commands, shaders, textures and framebuffer transfers | done: [pica.md](pica.md) |
| Sound: the DSP's sources mixed on the CPU, played through SDL | the movie sound; FMOD's music silent so far: [sound.md](sound.md) |
| The portal on `ir:USER` | the emulated portal summons figures in the four Alchemy games and a driver in SuperChargers Racing: [portal.md](portal.md) |
| Movies | Racing's, through `y2r:u`: [services.md](services.md) |
| Player kit, five game recipes and installation from decrypted dumps | done: [3DS games](../../tools/arkeyan-builder.md#3ds-games) |

## Where the code is
[`runtime/disc/ctr.{h,cpp}`](../../../runtime/disc/ctr.cpp): the readers (`disc::CtrTitle`, `disc::CtrDecompressCode`).
[`runtime/3ds/`](../../../runtime/3ds/kernel.cpp): the kernel (`ctr::Kernel`), the services, the window and
`ArkeyanCtrRuntime`, built when `ARKEYAN_3DS_ARM_DIR` names a translation; [`runtime/3ds/pica/`](../../../runtime/3ds/pica/gpu.cpp):
the renderer.

## How to test it
`ArkeyanCtrTest` (in `ctest` and `tools/test_all.sh`) builds synthetic files. `ArkeyanCtrTest --disc <file> [--code
<out>] [--exheader <out>]` prints what a real decrypted dump holds and writes its decompressed `.code` and its extended
header (for `private/`, never the tree). `ArkeyanCtrKernelTest` calls the kernel as translated code does;
`ArkeyanPicaTest` draws with the renderer; `ArkeyanCtrDspTest` mixes synthetic sources; `ArkeyanCtrRuntime <file>` runs a game in a window ([kernel.md](kernel.md#running-it),
[scripted runs](services.md#scripted-runs)).
