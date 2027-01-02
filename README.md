# ArkeyanRuntime: native Skylanders on PC, Mac and Linux

> **Purpose:** what this repository is, the status of each game, a quick start and the map of the tree · **Status:** current (2026-11-15) · **Tags:** none

Native ports of the **Skylanders** games for the Xbox 360, made by **static recompilation**: the game's PowerPC code and
Xenos shaders are translated into C++ and host shaders on the player's own machine, from the player's own disc, and a
hand-written runtime stands in for the Xbox (kernel and XAM, graphics through Metal, Vulkan or D3D12, audio, input, the
Portal of Power, the Toy Box and a shared figure collection).

**This repository contains no game data and never will:** no disc image, game file, translated code, shader, artwork or
figure dump. The player brings a disc image they dumped themselves.

## Why
Play the games natively on current machines, keep the real Portal of Power and the figures working, and do it in a way
that distributes nothing from the games: the **player kit** (tools plus the prebuilt runtime, no game code) builds the
game on the player's machine from their ISO. Why local recompilation: [docs/release/release.md](docs/release/release.md).

## Status of each game (2026-11-12)

Versions are those of the current kits; "Played on" counts real machines only, each with its evidence on the game's
status page (written by `tools/game_status.py` from those pages).

<!-- game-status:begin -->
| Game | Engine | Version | Played on | Known limits |
|---|---|---|---|---|
| [Spyro's Adventure (SSA, 2011)](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/status.md) | Lux | 0.10.11 | macOS, Windows, Linux | Some bosses and Heroic Challenges not yet confirmed (#58) |
| [Giants (2012)](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/status.md) | Alchemy | 0.9.10 | macOS, Windows, Linux | 6 of the 45 Heroic Challenges not yet checked: the game's select does not offer them |
| [Swap Force (2013)](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/status.md) | Alchemy | 0.6.10 | macOS, Windows, Linux | A plain green picture after some minutes in Wildwoods (#84): fixed 2026-11-22, to confirm on players' machines; not every mode played |
| [Trap Team (2014)](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/status.md) | Alchemy | 0.2.10 | macOS, Windows | Linux not tried yet; Spy Rise dark on macOS (#50); separate voice language and LB fixed in 0.9.6, to confirm (#51) |
| [SuperChargers (2015)](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/status.md) | Alchemy | 0.2.10 | macOS, Windows, Linux | The figure owner fix of 0.9.6 to confirm with a real portal (#28) |
| [Imaginators (2016)](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/status.md) | Alchemy | 0.2.10 | macOS, Windows | Linux not tried yet; a created character's HUD portrait fixed in 0.9.6 (#47) |
<!-- game-status:end -->

Per platform: [docs/getting-started/platforms/](docs/getting-started/platforms/README.md). Live status: the per-game status pages above.

## Quick start
1. `git clone https://github.com/arkeyan-forge/forge.git forge && cd forge && python3 -I tools/repos.py setup`
2. `tools/prepare_game.sh "<your SSA disc>.iso"` (translates the code and shaders into `private/ssa/ppc/`)
3. `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo && ninja -C build ArkeyanRuntime` (Giants: `-DARKEYAN_GAME=giants` in `build-giants/`)
4. `"build/ArkeyanRuntime/Skylanders Spyro's Adventure" "<disc>.iso"`

Build instructions, controls, the portal and the Toy Box:
[docs/getting-started/building-and-playing.md](docs/getting-started/building-and-playing.md). Players who do not build
from source use **Arkeyan Launcher**, which downloads the kit and builds the game for them
([docs/release/launcher/README.md](docs/release/launcher/README.md)).

## Map of the repository
The folders of the first four lines and two of `tools/` are repositories of their own, submodules here:
[docs/architecture/repositories.md](docs/architecture/repositories.md).

| Path | What |
|---|---|
| `common/`, `runtime/`, `consoles/` | what Arkeyan Launcher needs too; the runtime every console shares ([README](https://github.com/arkeyan-forge/runtime/blob/main/README.md)); the Xbox 360, Wii, Wii U, 3DS and phone ones |
| `engines/alchemy/`, `games/spyros-adventure/lux/` | hooks of one engine each ([alchemy](https://github.com/arkeyan-forge/alchemy/blob/main/README.md), [lux](https://github.com/arkeyan-forge/spyros-adventure/blob/main/lux/README.md)) |
| `games/<repository>/<id>/` | one game, every edition side by side: addresses, adapter, disc identity, recompiler config, pipeline baseline and `docs/` notes; see the game table above |
| `tools/` | scripts and small programs: `prepare_game.sh`, `make_kit.sh`, `repos.py`, `recompilers/`, `arkeyan-builder/`, `sigmatch/`, `check_docs.py`, Xbox packaging |
| `tests/fuzz/` | fuzz targets of the parsers of untrusted input, with synthetic corpora ([testing.md](docs/getting-started/testing.md#checks-toolsci-runsh)) |
| `docs/` | **the documentation, one tree**: start at [docs/README.md](docs/README.md) |
| `patches/`, `thirdparty/` | our changes to the submodules; the submodules (SDL, imgui, plume, XenonRecomp, XenosRecomp) |
| `resources/`, `cmake/`, `ArkeyanRecompLib/` | non-code assets and licences; CMake helpers; the target that compiles a game's generated code |
| `private/` | everything derived from a disc (git-ignored): `private/<game>/ppc/`, shader caches, dumps, toolchains |

## Documentation at a glance
[docs/README.md](docs/README.md) indexes the public documentation; [old paths](docs/old_paths.md) maps retired pages.
Sections: [getting-started](docs/getting-started/README.md), [architecture](docs/architecture/README.md),
[runtime](docs/runtime/README.md), [engines](docs/engines/README.md), [tools](docs/tools/README.md),
[release](docs/release/README.md), [porting](docs/porting/README.md). Checked by
`python3 -I tools/check_docs.py` (broken links and paths).

## Contributing and AI tools

AI tools are welcome in contributions, under one rule: whoever submits a change owns it. Every pull request must be
understood by its author, who has tested it and can explain any part of it. If a contribution turns out to be a problem
(a bug, malicious code, a license violation), its author is held solely responsible, never the tool. The project itself
is developed with the help of AI tools, under the same rule: the reverse engineering, the architecture and every design
decision are the author's own.

How to send a change: [CONTRIBUTING.md](CONTRIBUTING.md). The full rules, and what happens when they are broken, are in
the [code of conduct](CODE_OF_CONDUCT.md).

## Licence
MIT ([LICENSE](LICENSE)); third-party components and their obligations: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md),
[docs/release/licensing.md](docs/release/licensing.md). *Skylanders* and its characters belong to their owners; this
project is not affiliated with them.
