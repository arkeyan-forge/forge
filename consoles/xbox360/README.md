# The Xbox 360

What replaces the Xbox 360 for its games: start-up and the executable's loader, guest threads, the kernel and XAM, the
D3D layer, XMA sound, and the program around them. The docs: [docs/runtime/xbox360/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/xbox360/README.md).

| Folder / file | What |
|---|---|
| `main.cpp`, `loader.*`, `thread.*`, `guest_layout*`, `thunk_slot.h` | start-up, XEX loading, guest threads, the game's code layout |
| `kernel/` | the kernel and XAM imports |
| `d3d/` | the D3D layer: the command ring, shaders, resolves, movies, ultrawide, upscaling |
| `apu/` | XMA decoding with FFmpeg |
| `host/`, `netplay/` | this console's side of the F3 menu, the button pictures, the portal, the Toy Box and the online session |
| `host/uwp/` | the program for an Xbox in developer mode |
| `inflate.cpp`, `indirect_call_guard.cpp` | the zlib hook, the guard for bad indirect calls |
| `program.cmake`, `tests.cmake` | the program's and the tests' build lists, included by the runtime's |

Part of the [Arkeyan forge](https://github.com/arkeyan-forge/forge), which builds, tests and releases it: this repository does
not build by itself. It is the forge's `consoles/xbox360/`. Issues, docs and how to send a change are there
([repositories](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/repositories.md)). It holds no game data.

MIT ([LICENSE](LICENSE)); [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for the code adapted from another project.
