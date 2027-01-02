# Repositories: what each one holds, and how to work across them

> **Purpose:** which repository holds which code, what may depend on what, and how a change that touches several is made, reviewed and pinned · **Status:** current (2027-01-02) · **Tags:** none

The code is in several repositories of [arkeyan-forge](https://github.com/arkeyan-forge). The
[forge](https://github.com/arkeyan-forge/forge) puts them together: each one is a submodule at a fixed commit (its
**pin**), and the forge alone builds, tests and releases. None of the others builds by itself.

## The repositories, lowest layer first

| Repository | Folder in the forge | Holds | May include |
|---|---|---|---|
| [common](https://github.com/arkeyan-forge/common) | `common/` | figures, collection, catalogue, pictures read from a disc, disc formats: what Arkeyan Launcher needs too | nothing of ours (`platform/platform.h` comes from the program it is built into) |
| [recompilers](https://github.com/arkeyan-forge/recompilers) | `tools/recompilers/` | our ARM translator, the PowerPC decoder and its tests, the XEX reader | nothing of ours |
| [runtime](https://github.com/arkeyan-forge/runtime) | `runtime/` | the shared runtime (window, sound, input, portal, Toy Box, settings, online, GPU) | common |
| [runtime-xbox360](https://github.com/arkeyan-forge/runtime-xbox360) | `consoles/xbox360/` | the Xbox 360: kernel, XAM, D3D layer, XMA sound, the loader and the program | runtime and below |
| [runtime-wii](https://github.com/arkeyan-forge/runtime-wii) | `consoles/wii/` | the Wii | runtime and below |
| [runtime-wiiu](https://github.com/arkeyan-forge/runtime-wiiu) | `consoles/wiiu/` | the Wii U | runtime and below |
| [runtime-3ds](https://github.com/arkeyan-forge/runtime-3ds) | `consoles/3ds/` | the 3DS | runtime and below, recompilers |
| [runtime-mobile](https://github.com/arkeyan-forge/runtime-mobile) | `consoles/mobile/` | the phone games' Android | runtime and below, recompilers |
| [alchemy](https://github.com/arkeyan-forge/alchemy) | `engines/alchemy/` | the hooks of the engine five games share | the consoles and below |
| [builder](https://github.com/arkeyan-forge/builder) | `tools/arkeyan-builder/` | the program that builds a game on the player's computer | the consoles and below |
| one per game: [spyros-adventure](https://github.com/arkeyan-forge/spyros-adventure), [giants](https://github.com/arkeyan-forge/giants), [swap-force](https://github.com/arkeyan-forge/swap-force), [trap-team](https://github.com/arkeyan-forge/trap-team), [superchargers](https://github.com/arkeyan-forge/superchargers), [racing](https://github.com/arkeyan-forge/racing), [imaginators](https://github.com/arkeyan-forge/imaginators), [battlegrounds](https://github.com/arkeyan-forge/battlegrounds), [cloud-patrol](https://github.com/arkeyan-forge/cloud-patrol), [lost-islands](https://github.com/arkeyan-forge/lost-islands) | `games/<repository>/` | every edition of the game, one folder per game id (`games/swap-force/swapforce_wiiu/`): addresses, hooks, configuration, docs, tests | everything above, never another game |
| [forge](https://github.com/arkeyan-forge/forge) | the root | the build, the pins, the tests that cross repositories, the kits, the tools, the general docs, every issue | everything |

`tools/ci/check_layers.py` (the pre-push hook) refuses an include that goes up. What two games share goes down a layer: `engines/alchemy/shared/`, or a console. The folder of a game id is
`tools/game_dir.sh <id>` in a script and `arkeyan_game_dir(<variable> <id>)` in CMake.

## Work on a change

```sh
git clone https://github.com/arkeyan-forge/forge.git && cd forge
python3 -I tools/repos.py setup       # every submodule, the hooks in each
python3 -I tools/repos.py status      # where each one stands
```

1. In the forge, a branch: `git switch -c fix/12-portal origin/main`. In each repository the change touches, a branch of
   the same name: `git -C runtime switch -c fix/12-portal origin/main`.
2. Build and test from the forge, as always: it builds what is checked out, committed or not.
3. Commit in each repository, then in the forge, which commits the new pins (`git add runtime`).
4. Push the lowest layer first, the forge last: the forge's push is refused while a pin is not pushed.
5. One pull request per repository, each linking the others. Issues stay in the forge: write `arkeyan-forge/forge#12` in
   another repository.
6. Merge the lowest layer first. A squash merge makes a new commit, so the forge's branch then takes it
   (`python3 -I tools/repos.py update runtime`, commit, push), and the forge's pull request merges last.

A change inside one game alone is the same with two pull requests: the game's, then the forge's that moves its pin.

`tools/ci/run.sh`, `tools/check_docs.py`, `tools/leak_scan.py` and the names check read every repository. A link between
pages of two repositories is a full address (`https://github.com/arkeyan-forge/<repository>/blob/main/...`), which
`tools/check_docs.py` checks in the folders here.

## Issues

- Players report on [Arkeyan Launcher](https://github.com/mflr0/Arkeyan-Launcher/issues), one place for every game.
- Work on the code is an issue of the [forge](https://github.com/arkeyan-forge/forge/issues), whichever repository holds
  the code: a label per repository says which. The others have no issues of their own, as a fix often touches two.
  An issue that comes from a player's report starts with `Launcher issue: mflr0/Arkeyan-Launcher#<n>`.
- The forge's pull request says `Closes #12`, so the issue closes when everything is merged. In another repository, write
  `Part of arkeyan-forge/forge#12`, never `Closes`: it merges first.

## Releases

Only the forge is tagged: its pins say which commit of each repository a release holds. `tools/ci/game_versions.py`
compares the two releases' pins to tell which games need a new version.
