# runtime/: the shared runtime

> **Purpose:** what is in the `runtime/` code folder and where is it documented? · **Status:** current (2027-01-02) · **Tags:** none

Part of the [Arkeyan forge](https://github.com/arkeyan-forge/forge), which builds, tests and releases it: this repository does
not build by itself. It is the forge's `runtime/`. Issues, docs and how to send a change are there
([repositories](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/repositories.md)). It holds no game data.

## What it is

What every console's games share: the host GPU, the window, audio, input, the portal, the Toy Box, the F3 menu,
settings, online play, guest memory and the disc. What replaces one console is that console's repository, `consoles/` in the forge
([Xbox 360](https://github.com/arkeyan-forge/runtime-xbox360)). Nothing here names a game: addresses come from
`games/*/<id>/addresses.h` (`game_hooks.h`), per-game questions are answered by the game's adapter (`game.h`), and engine
behaviour lives in `engines/`. The documentation: [docs/runtime/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/README.md).

## Where the code is

| Folder / file | What |
|---|---|
| `memory.*`, `write_watch.*`, `vfs.*`, `disc/` | the 4 GB guest address space, the watch on its pages, the disc |
| `game.h`, `game_hooks.h` | the adapter a game implements; the `GAME_HOOK` / `GAME_IMP` macros hooks are written with |
| `gpu/` | the host GPU through plume ([gpu/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/README.md)) |
| `d3d/`, `kernel/` | the few pieces of the Xbox 360's that other consoles use too: texture formats, render scale, upscaling's settings, the guest's printf, the frame rate's interface |
| `host/` | window, input, audio out, settings, portal, figures, collection, Toy Box, art, the `--launcher` window ([host/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/README.md)) |
| `netplay/` | the online session |
| `platform/` | OS-specific code |

One line per file: [docs/architecture/layout.md](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/layout.md). Per subsystem (files, invariants):
[docs/architecture/subsystems.md](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/subsystems.md). Every hook:
[docs/architecture/hooks.md](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/hooks.md).

## How to test it

`tools/test_all.sh` (both games, every unit test): [docs/getting-started/testing.md](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/testing.md).

## Gotchas

Every game run isolates the user's files (`ARKEYAN_SETTINGS`, `ARKEYAN_LAUNCHER_INI`, `ARKEYAN_COLLECTION`, `ARKEYAN_SAVE_DIR`,
`ARKEYAN_DATA`, `ARKEYAN_LOG`), see testing.md. Settings and environment variables:
[settings.md](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/settings.md), [debugging.md](https://github.com/arkeyan-forge/forge/blob/main/docs/porting/debugging.md).
