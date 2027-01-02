# games/racing/racing/: Skylanders SuperChargers Racing (Wii)

> **Purpose:** what is in SuperChargers Racing's game folder, how its code is translated, and where its docs are · **Status:** current (2026-11-23) · **Tags:** none

Status: the game's code and its module translate, compile and boot on the Wii host into the main loop, its GX commands read, nothing drawn yet ([status](docs/status.md)). Included in the player kit through the separate
`ArkeyanWiiRuntime` target (`ARKEYAN_GAME` still selects the Xbox host). The Wii's other pieces: [docs/runtime/wii/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wii/README.md).

| File | What |
|---|---|
| `game.txt` | Wii platform, supported disc IDs and the ELF/RSO module-link recipe for Arkeyan-Builder |
| `config/Racing.toml` | XenonRecomp's input: the disc's ELF with `gamelogic.rso` linked in, `paired_singles`, the CodeWarrior register-save helpers |
| `config/Racing_switch_tables.toml` | the 231 jump tables (30 the module's), from [`tools/elf_switch_tables.py`](https://github.com/arkeyan-forge/forge/blob/main/tools/elf_switch_tables.py) |
| `addresses.h` | the SDK functions the Wii host answers (`GAME_HOOK_<Name>`, found by name in the ELF) |
| `hooks.cpp` | each bound to the host's answer ([`consoles/wii/os.h`](https://github.com/arkeyan-forge/runtime-wii/blob/main/os.h)) |

Translate: [Arkeyan-Builder](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/arkeyan-builder.md#wii-games) now performs the extraction, module link
and translation: `Arkeyan-Builder --iso <disc.rvz> --out <work folder> --kit <kit folder>`. The kit must list `racing`
and supply `config/racing/` (this folder's `game.txt` and `config/` contents), XenonRecomp, its context header,
`commands/racing/` and the prebuilt Wii runtime in `lib/`.
The European disc ID is `SKNP52`. The builder reads `files/goliath.engine.wii.final.elf` and
`files/Data/gamelogic.rso`, links the module at `0x81800000` with BSS after its 32-byte-aligned size and the exports at
`0x80510498` (206 entries), then stages `main.elf` at the input path in `Racing.toml`
([modules.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wii/modules.md)). The translation and `ppc_module_link.h` stay in
`arkeyan-work/ppc/`; stamps let a rerun reuse complete results. The builder compiles these sources using the kit's
`compile.args` (including its forced gather-pipe header), then links with `link.args`. The installed name comes from
`runtime=Skylanders SuperChargers Racing` in `game.txt`; success emits `@done` without starting the game. No shaders
or movie capture are involved. Compilation and linking reuse unchanged objects and freshness keys. A new disc version: `python3 -I
tools/elf_switch_tables.py "<work folder>/arkeyan-work/disc/main.elf" > games/racing/racing/config/Racing_switch_tables.toml`.
Kit preparation: translate the supported disc once outside the kit build, put its `ppc_*.h` in
`private/racing/ppc/` (including `ppc_config.h`, `ppc_context.h`, `ppc_recomp_shared.h` and `ppc_module_link.h`), then
run `JOBS=4 KIT_GAMES="racing" tools/make_kit.sh <platform>` for a Wii-only kit, or omit `KIT_GAMES` for all seven games.
The script copies the headers into a stub, builds the Wii host's link inputs except `ArkeyanWiiRecompLib`, and packs
the CMake command templates. `KIT_LAYOUT_RECORD=1` currently requires an Xbox-only `KIT_GAMES` list. Disc-free checks:
`ArkeyanWiiBuilderTest`, `ArkeyanWiiLaunchTest`, `ArkeyanBuilderGuardTest` and `ArkeyanKitCommandsTest`. A real kit and
native/cross links still need validation with the supported disc and platform dependencies.

Boot: `cmake -S . -B build-wii -G Ninja -DARKEYAN_TESTS_ONLY=ON -DARKEYAN_WII_PPC_DIR=$PWD/private/racing/ppc`, `ninja -C
build-wii -j4 ArkeyanWiiRuntime`. The installed application starts without arguments. Like the Xbox host, it reads
`[racing] iso` from `launcher.ini`
(`ARKEYAN_SETTINGS` > `ARKEYAN_LAUNCHER_INI` > the file under the data root, overridden by `ARKEYAN_DATA`). The launcher
remembers the RVZ path. Its NAND is `<game saves>/nand`, created on first use: `ARKEYAN_SAVE_DIR/nand` when set and nonempty,
otherwise `<ARKEYAN_PROFILE_DIR>/Racing/saves/nand` for a selected profile, otherwise `<data root>/Racing/saves/nand`.
The explicit form `build-wii/ArkeyanWiiRuntime <disc.rvz> <NAND folder>` overrides both paths for isolated runs.
A missing disc prints one error line and exits with code 1; details and scratch-only startup tests:
[memory_boot.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wii/memory_boot.md#starting-the-host).

## Docs
| Page | What |
|---|---|
| [docs/status.md](docs/status.md) | the disc, the translation, the first boot, what is next |
