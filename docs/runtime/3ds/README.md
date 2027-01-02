# 3DS runtime: what a Nintendo 3DS game needs from the host

> **Purpose:** what does the forge have for the 3DS versions of the games, and where is each piece? · **Status:** current (2026-12-29) · **Tags:** none

Five of the games came out on the Nintendo 3DS: Spyro's Adventure, Giants, Swap Force, Trap Team (all four on
Alchemy) and SuperChargers Racing. They share one console: an ARM11 processor, the PICA200 GPU and the Horizon system
with its services.

| Piece | State |
|---|---|
| The files: cartridge dumps (NCSD), installable titles (CIA), program contents (NCCH), ExeFS, `.code`'s compression, RomFS | done: [containers.md](containers.md) |
| The code: ArmRecomp on the program's flat image, `svc` to the host | done: [armrecomp.md](../../tools/toolchain/armrecomp.md#a-3ds-program) |
| The host's kernel: memory, handles, threads on two cores | done: [kernel.md](kernel.md) |
| The host's services | done: [services.md](services.md) |
| The window: two screens, the touch, 16:9 and 21:9, the pad | done: [screens.md](screens.md) |
| The GPU: PICA200 commands, vertex shaders, then the draws on the host's GPU in high resolution | done: [pica.md](pica.md) |
| Sound: the DSP's sources mixed on the CPU, played through SDL | movies, music, voices and effects: [sound.md](sound.md) |
| The portal on `ir:USER`, the real ones and the Toy Box | done: [portal.md](portal.md) |
| Movies | Racing's, through `y2r:u`: [services.md](services.md) |
| Player kit, five game recipes and installation from decrypted dumps | done: [3DS games](../../tools/arkeyan-builder.md#3ds-games) |

## Where the code is
[`common/disc/ctr.{h,cpp}`](https://github.com/arkeyan-forge/common/blob/main/disc/ctr.cpp): the readers (`disc::CtrTitle`, `disc::CtrDecompressCode`).
[`consoles/3ds/`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/main.cpp): the kernel (`ctr::Kernel`), the services, the window and the program's
start. A game is `games/*/<id>_3ds/` and a translation: `arkeyan_3ds_game` in
[`consoles/3ds/CMakeLists.txt`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/CMakeLists.txt) makes its program when `ARKEYAN_<ID>_3DS_ARM_DIR` names one.
[`consoles/3ds/pica/`](https://github.com/arkeyan-forge/runtime-3ds/blob/main/pica/gpu.cpp): the GPU's commands; [`runtime/gpu/pica.h`](https://github.com/arkeyan-forge/runtime/blob/main/gpu/pica.h):
its draws on the host's. The settings, the pads, the portal, the Toy Box and the F3 menu are the other consoles' hosts'
([`host/console_input.h`](https://github.com/arkeyan-forge/runtime/blob/main/host/console_input.h)).

## How to test it
`ArkeyanCtrTest` (in `ctest` and `tools/test_all.sh`) builds synthetic files. `ArkeyanCtrTest --disc <file> [--code
<out>] [--exheader <out>]` prints what a real decrypted dump holds and writes its decompressed `.code` and its extended
header (for `private/`, never the tree). `ArkeyanCtrKernelTest` calls the kernel as translated code does;
`ArkeyanPicaTest` checks the shaders, the formats and the draws; `ArkeyanCtrDspTest` mixes synthetic sources; `ArkeyanCtrScreensTest` places
the screens. A game's program takes the file as its argument ([scripted runs](services.md#scripted-runs)).
