# games/racing/: Skylanders SuperChargers Racing (Wii)

> **Purpose:** what is in SuperChargers Racing's game folder, how its code is translated, and where its docs are · **Status:** current (2026-11-23) · **Tags:** none

Status: the game's code and its module translate, compile and boot on the Wii host into the main loop, its GX commands read, nothing drawn yet ([status](docs/status.md)). Not in the kit, not
a build target (`ARKEYAN_GAME` does not take it yet). The Wii's other pieces: [docs/runtime/wii/](../../docs/runtime/wii/README.md).

| File | What |
|---|---|
| `game.txt` | Wii platform, supported disc IDs and the ELF/RSO module-link recipe for Arkeyan-Builder |
| `config/Racing.toml` | XenonRecomp's input: the disc's ELF with `gamelogic.rso` linked in, `paired_singles`, the CodeWarrior register-save helpers |
| `config/Racing_switch_tables.toml` | the 231 jump tables (30 the module's), from [`tools/elf_switch_tables.py`](../../tools/elf_switch_tables.py) |
| `addresses.h` | the SDK functions the Wii host answers (`GAME_HOOK_<Name>`, found by name in the ELF) |
| `hooks.cpp` | each bound to the host's answer ([`runtime/wii/os.h`](../../runtime/wii/os.h)) |

Translate: [Arkeyan-Builder](../../docs/tools/arkeyan-builder.md#wii-games) now performs the extraction, module link
and translation: `Arkeyan-Builder --iso <disc.rvz> --out <work folder> --kit <kit folder>`. The kit must list `racing`
and supply `config/racing/` (this folder's `game.txt` and `config/` contents), XenonRecomp and its context header.
The European disc ID is `SKNP52`. The builder reads `files/goliath.engine.wii.final.elf` and
`files/Data/gamelogic.rso`, links the module at `0x81800000` with BSS after its 32-byte-aligned size and the exports at
`0x80510498` (206 entries), then stages `main.elf` at the input path in `Racing.toml`
([modules.md](../../docs/runtime/wii/modules.md)). The translation and `ppc_module_link.h` stay in
`arkeyan-work/ppc/`; stamps let a rerun reuse complete results. The builder then fails explicitly because the Wii host
is not in the kit yet, before compilation or installation. No shaders are translated. A new disc version: `python3 -I
tools/elf_switch_tables.py "<work folder>/arkeyan-work/disc/main.elf" > games/racing/config/Racing_switch_tables.toml`.
Boot: `cmake -S . -B build-wii -G Ninja -DSKY_TESTS_ONLY=ON -DARKEYAN_WII_PPC_DIR=$PWD/private/racing/ppc`, `ninja -C
build-wii ArkeyanWiiRuntime`, then `build-wii/ArkeyanWiiRuntime <disc.rvz> <NAND folder>` ([memory_boot.md](../../docs/runtime/wii/memory_boot.md)).

## Docs
| Page | What |
|---|---|
| [docs/status.md](docs/status.md) | the disc, the translation, the first boot, what is next |
