# Arkeyan-Builder and the player kit

> **Purpose:** how does Arkeyan-Builder build a game on the player's machine (Linux: zig), and how is a kit made? · **Status:** current (2026-11-09) · **Tags:** [Xbox]

The game is never distributed: a player builds it on their own machine from their own disc. The **kit**
(`skylanders-kit-<platform>.zip`, made by `tools/make_kit.sh`) holds everything but the game: Arkeyan-Builder (the build driver, so
the player needs no bash, Python, CMake or git), XenonRecomp and XenosRecomp (the code and shader translators,
separate programs), the prebuilt runtime of every game (`lib/`, `include/`, `commands/`), `config/<id>/`, `res/`, dxc
and `licenses/`. Arkeyan-Builder picks Xbox games by the SHA-256 of the disc's `default.xex`, Wii games by their
disc ID and Wii U games by their title ID and the SHA-256 of their `.rpx`. It translates the game code (and Xbox shaders), compiles it against that game's runtime and links it. Nothing of the disc is in a kit (`make_kit.sh` refuses
`.xex`, `.iso`, `ppc_recomp*`, `shader_cache.cpp`, `.lsa`, `image.bin`), and `tools/kit_scan.sh` refuses anything
personal (user names, build paths, e-mail addresses) in any file, binaries included.

**The contract** with Arkeyan Launcher (asset names, `kit.txt` fields, `config/<id>/game.txt`, the event lines, the layout)
is [../release/launcher/kit_contract.md](../release/launcher/kit_contract.md); this page is how Arkeyan-Builder and
`make_kit.sh` work. Code: `tools/arkeyan-builder/` (`main.cpp`, `igz_shaders.cpp` for Giants', Swap Force's and Trap Team's shaders, `kit_commands.py`),
`tools/make_kit.sh`.

## Running Arkeyan-Builder

    Arkeyan-Builder --iso <disc .iso, Wii .rvz, Android .xapk or .apk, Wii U game folder or .wua, or copied game data folder> [--update <Wii U update folder or .wua>] --out <game folder> [--kit <kit folder>] [--jobs N] [--toolchain <folder>] [--icon-only] [--hd-textures off|2x|auto]

For module-link checks outside the player flow (no kit required):

    Arkeyan-Builder --rso-link <elf> <rso> <module addr> <bss addr> <out.elf> [--exports <addr> <count>] [--hash <file>]

This uses the builder's C++ linker; `tools/rso_link.py` remains the reference ([Wii modules](../runtime/wii/modules.md)).

`--kit` defaults to Arkeyan-Builder's own folder; `--jobs` to what the CPU and memory allow (1 GB per compiler, 2 GB left free; [Compile memory](#compile-memory)); `--toolchain`
is needed only for a Windows kit run on another OS (an llvm-mingw folder); on Windows and Linux it may also name an
extracted compiler (llvm-mingw, zig) or the folder to cache the download in. A second run redoes only what changed. `--icon-only` makes the game's icon alone and stops (a check, no build). `Arkeyan-Builder --iso <disc> --menu-music <file.wav> [--kit <kit folder>]` decodes the game's main menu theme into a looping WAV and stops (Arkeyan Launcher's game page; [game_music.md](../runtime/host/game_music.md); the kit's Arkeyan-Builder links the static FFmpeg for it). `Arkeyan-Builder --iso <disc> --logo <file.png> [--kit <kit folder>]` writes the game's logo as its manifest gives it and stops; `--scenes <list.txt>` writes its scenes as `<name>.png` beside the list, and their names in it (Arkeyan Launcher before 0.10.0 asked it for a Wii disc's; [game_art.md](../runtime/host/game_art.md)).
`--languages <disc>|off` (optional) adds the languages of another edition's disc to a game that has one, or removes them
([disc_languages.md](disc_languages.md)); the step is `languages`.
`--hd-textures off|2x|auto` (optional, off when absent) doubles the game's textures from the player's disc into the pack
folder `<game data>/textures-hd/` after the build, or alone when there is no `--out`; a rerun with the same disc and
mode is a no-op, `off` removes the folder ([hd_textures.md](hd_textures.md)).
The first `@log` line names Arkeyan-Builder's kit `version` and `build` from `kit.txt`; a disc whose `default.xex` is in no
`config/<id>/game.txt`, and whose loaded image is no release's `image_sha256` either (a header-only edition is accepted),
stops at once with an `@error` listing the supported games. `Arkeyan-Builder --edition-report <disc> [--kit <kit folder>]`
prints what the disc is, as plain text, and stops ([edition_finder.md](edition_finder.md)).
`Arkeyan-Builder --capabilities [--json]` needs no disc or kit: it prints one JSON line and exits with code 0, for
example `{"protocol":1,"builder":"0.10.0","capabilities":["hd_textures","edition_report","games_directory","languages"]}`.
`builder` is the kit's version (`ARKEYAN_KIT_VERSION`, `0.0.0` outside a kit). `protocol` changes only with the shape of
the output, and names are only ever added (`tools/arkeyan-builder/capabilities.h`). Arkeyan Launcher reads it to know
what a kit can do. A builder older than this answers with its usage and exit code 2, and the launcher then searches the
builder's file for each option's name instead.

**Stopping.** Each program Arkeyan-Builder starts (the compilers, XenosRecomp, `tar`, the movie pass's game run) leads a
process group of its own (Windows: a job of its own, nested in the launcher's), so a timeout or a stop ends it with
whatever it started (`clang++`'s own processes, `tar`'s `xz`). On macOS, Linux and Android, `SIGTERM`, `SIGINT` and
`SIGHUP` kill every running group, then end the builder with exit code 128 + the signal: Arkeyan Launcher's cancel
(`SIGTERM`, then `SIGKILL` 3 s later) no longer leaves compilers running. A program that cannot start, or a wait that
fails, makes `Run` return -1 with the system's error (`RunStartError`, per thread, errno or the Windows error), which
the install's message names. [V] `ArkeyanBuilderProcessTest` (forge issues #571, #573).

**The game's title and filenames.** The `name` and `runtime` fields of each game's metadata are
`Skylanders Spyro's Adventure`, `Skylanders Giants`, `Skylanders Swap Force`, `Skylanders Trap Team`,
`Skylanders SuperChargers`, `Skylanders Imaginators` and `Skylanders SuperChargers Racing`.
The executable uses that name (plus `.exe` on Windows); the macOS bundle uses it plus `.app`, and both
`CFBundleName` and `CFBundleDisplayName` show it. Bundle identifiers stay stable. Process launches use argument
arrays and response files, so spaces, accented folders and SSA's apostrophe need no shell escaping. **zig (Linux, macOS) gets
every argument on its command line, never a response file** (`WithResponseFile`, 2026-11-09, issue #20): zig's own
response-file reader opens a quote at any apostrophe and never closes it, even inside double quotes (`\'` turns into
`"`), so the link of `.../Skylanders Spyro's Adventure` failed with `: unrecognized file extension`, and a home folder
like `O'Brien` would break every compile and link. Linux's command line holds the whole link. [V] the Linux kit's
Arkeyan-Builder from this change, in `ssa-player-ubuntu24`: SSA to `@done /game/out/Skylanders Spyro's Adventure`, then
90 s of play to `level_027` (`tools/linux/kit_test.sh`); and with the kit at `/opt/o'kit` and the output at
`/game/o'brien out`, the whole install to `@done`. Test: `ArkeyanVersionResourceTest` ("zig keeps apostrophes on argv").
Windows (llvm-mingw's clang) keeps its response files: clang reads an apostrophe inside double quotes as itself.
For a shell, quote the entire path, for example `"./Skylanders Spyro's Adventure"`. On Linux, Arkeyan-Builder also
writes `game.desktop` beside the executable, with the title and quoted executable path.
The launcher accepts the old `SSARecomp`, `SGRecomp`, `SSFRecomp` and `TTRecomp` names alongside the new ones;
a valid recorded install path is kept, including installs made by the 0.8.0 candidate (once 0.7.3), 0.6.1 and beta kits. Changing the title requires no reinstall.
After a successful rebuild and signing, Arkeyan-Builder removes the old executable or bundle of that game. Failed links
keep the old install; settings, saves and launcher shortcuts stay in place. Recorded old paths resolve to the new
filename beside them until the launcher records the rebuild.

**The game's icon.** The same recipe applies to every game, Racing included: the disc's title logo (`art::ReadLogo`),
cropped at alpha greater than 16, centred on transparency with a margin of 1/24 of the square's size.
Each size is rendered from the original with area averaging in premultiplied colour.
Arkeyan-Builder writes the family beside the built game: `game_icon.png` (512 px), `game_icon.ico`
(16, 24, 32, 48, 64, 128 and 256 px PNG entries), and `game_icon.icns`
(16 through 1024 px, including Retina entries). Generation works on every host without `sips` or `iconutil`.
Windows embeds every ICO size in the executable; the window loads the same PNG. macOS copies the ICNS into
Resources before signing the bundle. Linux uses the PNG for the window and desktop entry.
Shortcuts reuse the installed ICO/ICNS bytes and the PNG; older installs without the family keep their PNG fallback.
If no logo is readable, the disc's title icon is decoded and fitted with exactly the same rule.
If neither can be read, Arkeyan-Builder logs the reason and uses platform defaults (the kit's neutral icon on macOS).
No disc art is tracked or shipped in a kit. More: [game_art.md](../runtime/host/game_art.md#the-app-icon).

Local CMake builds use the same names and can take this locally generated family through `ARKEYAN_GAME_ICON_DIR`
(default `private/<game>/icon`). Without those files they clearly report platform defaults.
Kit builds deliberately omit local art; Arkeyan-Builder adds the player's own family when linking.
Synthetic icon decoding, sizes, centring, margins and transparency are checked by `ArkeyanBuilderTest`;
launcher tests cover current and legacy runtime names across all three layouts. Desktop appearance, pinned taskbar
icons, Dock caching and actual disc logo readers still require a manual run on each system.

**The executables' details** (Windows). Arkeyan-Builder writes a VERSIONINFO for the built game (name and version from `game.txt`,
`tools/arkeyan-builder/version_resource.h`) in the `game_icon.rc` of the icon, so a game whose icon failed has one too;
`Arkeyan-Builder.exe` carries the kit's version (`ARKEYAN_KIT_VERSION`, set by `make_kit.sh`, `arkeyan-builder.rc.in`). Check:
`llvm-readobj --coff-resources <exe>` lists VERSIONINFO, or the exe's Details tab; `ArkeyanVersionResourceTest`.

**Names and compatibility identifiers:** [naming.md](../naming.md). The builder sets `ARKEYAN_*` environment
variables; older `SSA_*` aliases remain supported.

**The run-time shaders of the Alchemy games** (`igz:` recipes) are compiled into `default.xex`: before the `shaders` step the builder
reads them from its loaded image into `shaders/input/runtime/` (`ImageShaders`,
[Swap Force's shaders](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/shaders.md#from-the-disc-the-kits-path)). With `movie_shaders` of them
or more, the movie pass below does not run the game: it stays for SSA, and for an executable that gives fewer.

**The movie pass** (`movies` step): the built game runs headless with scratch settings, saves and collection and
`ARKEYAN_DUMP_SHADERS`; the shaders it builds at run time that the cache lacks are translated and the game relinked. By
default no portal or presses. A game's `game.txt` may
set `movie_portal` (`ARKEYAN_PORTAL`), `movie_press` (presses, written to the run's `ARKEYAN_PRESS_FILE` at their times) and
`movie_shaders` (end once that many are dumped; at most 120 s either way): Swap Force needs an empty emulated portal and presses through the menus to reach its 7th
shader ([kit_contract.md](../release/launcher/kit_contract.md), [Swap Force's shaders](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/shaders.md)).
The 120 s and the press times count from the game's first file open (the first `[file] open` line of `movies/game.log`),
not from the process start (`movie_pass.h`): one Windows PC took 92 s to open its first archive, and the old clock
killed the game on its legal screen. A game that opens no file in 300 s is stopped. Both cases say so in the error
(`timed out 120 s after the game started, which took 92 s`, `the game opened no file in 300 s`).

All current games declare a target. A short or empty capture fails with `@error` and keeps complete captured containers
for the next install attempt, unless `game.txt` has `movie_short=warn` (Swap Force, Trap Team: the missing shaders only
black out movies; Giants' would black out the whole picture): the install then finishes with
`@warn movies-incomplete <text>` and `@done`, without `movies/done.txt`, so the next build runs the pass again. A game
that does not start at all (exit -1) still fails. A Windows illegal-instruction exit also fails, with the CPU's SSE4.2 and
POPCNT requirements instead of a retry suggestion. The legacy recipe without a target stops 8 s after its first new shader; that heuristic
cannot prove completeness, and it left SuperChargers' and Imaginators' 0.9.0 installs on a slow start without Bink's two shaders (movies black,
[render_bugs.md](../runtime/gpu/render_bugs.md)): every game now declares a target (`tools/regress/movie_targets.py`). The completion marker is written only after translation, compilation and linking succeed;
every retained run-time shader must exist in the translated cache. A cross build needs a complete native capture.

**Shader translation** (`shaders` step): XenosRecomp runs one worker per logical core (each worker translates a shader, compiles its DXIL and SPIR-V in process; Metal keeps text), then compresses the DXIL, Metal and SPIR-V caches side by side (zstd level 12 with a 128 MB long-distance window: Giants' AIR in 4 s instead of 59 s at level 22, for about a fifth more bytes). **Only the streams the game reads are compiled**: Arkeyan-Builder names them in a fifth argument, `air` on macOS, `spirv` on Linux, `dxil,spirv` on Windows; the others are written empty. Without that argument (the developer tools, `tools/shaders/build_cache.sh`) every stream of the build is compiled, so one cache serves every build. `ARKEYAN_WINDOWS_SHADERS=1` adds Windows' two on macOS or Linux, for the cross build below; a player's install never sets it. On macOS the Metal compiler is given a precompiled header of `shader_common.h` (made once per run; each shader's own copy of the header is skipped by its include guard): its 0.37 s per shader were nearly all spent reading that header (Metal's texture templates), 0.07 s are left. The Metal code is the same (all 399 shaders of a Giants sample compared, `metal-objdump -d` with the metadata numbers set aside); only the AIR's metadata differs, about 40 bytes per shader. It prints `Progress <done> <total>` (flushed) and Arkeyan-Builder turns it into `@progress` lines while it runs. Arkeyan-Builder gives it a fourth argument, `shaders/cache`: every compiled shader (DXIL, SPIR-V, AIR, errors) is kept there, keyed by the hash of its translated text, so the movie pass compiles only the shaders the game built at run time and a game update with a new translator compiles only the shaders whose text changed. The folder is emptied when the kit's DXC libraries change, and it stays in the work folder (200 MB for Giants; it may be deleted with the rest). Where the time went (Giants, 399 of its shaders, 8-core Apple silicon Mac, 2026-11-02): 215 CPU s with every stream at level 22 (the Metal compiler 83 %, DXIL 10 %), 84 s with every stream now, 47 s with the AIR alone (a macOS install); a cache of an older kit is reused whole (0.6 s). To check that two caches hold the same shaders: `python3 -I tools/shaders/compare_cache.py a.cpp b.cpp` (DXIL and SPIR-V byte for byte, AIR by size: the Metal compiler writes a random temporary name into every AIR, so no two runs match byte for byte; a cache of a kit before the precompiled header differs by its AIR sizes too).

**What each step's freshness depends on** (a rerun, or an update that unpacks a new kit in `kit/<tag>/`, redoes a step only
when one of these changed; **content decides, never a file time or the kit's folder or `build=`**):

| Step | Redone when |
|---|---|
| `disc` | the disc image's stamp (path, size, time) changed, or any extracted input differs from `disc/shaders.txt` (names and SHA-256). Older work folders without this inventory reread the disc once. A reread clears the old inputs and movie capture so another disc cannot reuse them. Trap Team's 1916 archives are decoded one per job at once and written in disc order (the same files and log as one by one) |
| `recompile` | the disc, the SHA-256 of **XenonRecomp**, of every file of `config/<id>/` but `game.txt`, of `share/ppc_context.h`, or the kit's `ppc_config_sha256.<id>` / `ppc_context_sha256` changed (a `kit_format=2` kit: the SHA-256s of the translated `ppc_config.h` and `ppc_context.h` once they carry its `abi.policy.<id>` and `abi.context`, the same values, so only a change of `config/<id>/` translates again; a policy or context that differs stops the install). The translated files are written only where they differ, so unchanged functions keep their object. A runtime-only update keeps `ppc/` |
| `recompile`: the layout record | only with a kit whose `kit.txt` has `layout_record=`, at the end of `recompile` (no `@step` of its own, so the launcher's checklist is unchanged; #72, [kits_without_disc.md](../release/launcher/kits_without_disc.md#step-3-done-2026-11-12)): `layout/stamp.txt` differs (the disc, the SHA-256 of `ppc/ppc_config.h` and of the kit's `share/guest_layout.h`, the record version). It parses `disc/default.xex`, refuses generated bounds that are not the executable's (code range: the envelope of its code sections) or that `CheckGuestLayout` rejects, and writes `layout/guest_layout_record.cpp` (version, bounds, the image's SHA-256) beside a copy of `guest_layout.h`, only where its text changed. Another `layout_record` version or no header: the install stops ("update the game tools") |
| `shaders` | the disc, the run-time shader list (`default.xex`, movie pass), the SHA-256 of **XenosRecomp** or of `share/shader_common.h`, or the streams asked for (`ARKEYAN_WINDOWS_SHADERS`) changed. XenosRecomp then translates every shader again (seconds) but **compiles only the ones whose translated HLSL is new**: `shaders/cache/` holds the DXIL/SPIR-V/Metal text keyed by the hash of the translated text (plus pixel/vertex, point size and specialisation mask), and is emptied only when the kit's DXC libraries (`bin/`, all but the two translators) change; the translated text starts with `shader_common.h`, so a new one is covered. An entry records its streams: one with all of them (every cache of an older kit) serves any request, one made for the AIR alone is compiled again when DXIL or SPIR-V are asked for |
| `compile` | per object: it is missing or its `obj/<name>.key` differs. The key is the SHA-256 of the source's content, of the compile command with the kit's folder written `<kit>`, of the compiler's version (the first line of `--version`, `zig version` on Linux and macOS: a `--toolchain` keeps its path across compiler updates), of the content of the kit's `include/` and of the `ppc/*.h`. File times are not looked at: a source copied or restored with an old time is still compiled again. Hashing the sources costs about 1.3 s for Imaginators' 432 files (340 MB) with the files cached, 3.4 s from disk (Windows, forge issue #574). A new kit with the same headers and flags keeps every object. `shader_cache` is compiled from `obj/shader_cache_literals.cpp`, a copy with its byte arrays as string literals (the same bytes; clang reads Giants' 200 MB of numbers in 30 s, the literals in 2 s; `shader_cache_literals.h`), deleted after the compile; `ppc/shader_cache.cpp` stays as XenosRecomp wrote it. A layout-record kit adds `layout/guest_layout_record.cpp` with `compile.args`, as `obj/guest_layout_record.o`, its key also covering the copied `guest_layout.h`; the header is in the kit's `share/`, not `include/`, so the game objects' keys are the same with either kit |
| `link` | `link.key` differs (the link command with the kit's folder written `<kit>`, plus the content of every kit library and runtime object it names, and each object's `.key`, or the content of an object without one, the Windows resources), never file times. A kit whose runtime libraries changed always relinks. The link must name exactly one `guest_layout_record` object with a layout-record kit (the install's, from the object list) and none with another kit, or the install stops before linking; a failed or cancelled link leaves the previous game in place and removes `link.key` |
| `movies` | `movies/done.txt` is missing/invalid or the complete containers in `shaders/input/runtime/` number fewer than `movie_shaders`. A rerun resumes a short capture; it retries a failed rebuild before committing the marker. Required run-time translations are checked even on cached installs |
| `prepare` (macOS) | always: the new game compiles its shaders (`--prepare-shaders`), which takes no time when macOS still has them. A failure is a warning: the game does it at its first start ([shaders.md](../runtime/gpu/shaders.md#metal-compiled-on-the-players-mac)) |

So an update whose only change is the runtime (the usual case) redoes `link` and nothing else (a minute or two); a fixed
XenonRecomp redoes `recompile` and compiles only the files whose translation changed; a fixed XenosRecomp redoes
`shaders` and compiles only the shaders whose text changed, then the objects it feeds (`shader_cache`) and `link`. The
`.key` files are new in 0.5.3: a game built by an older Arkeyan-Builder is rebuilt once, then updates are incremental.
Since 0.10.0 the keys hold the source and the compiler's version: that Arkeyan-Builder's first install compiles
everything once.
Measured: the update from the earlier 0.8.0 candidate kit (before this change) to this Arkeyan-Builder and XenosRecomp, on an installed game, takes 2 s (SSA, Swap
Force), 3 s (Trap Team) and 10 s (Giants): `shaders` reuses every compiled shader (none compiled), then `shader_cache` and
`link`.

Where a clean install's time goes (8-core Apple silicon Mac, other work running, 2026-11-02; `finish` is the pass after
`movies`; the earlier 0.8.0 candidate kit took 155, 543, 214 and 630 s):

| Step | SSA | Giants | Swap Force | Trap Team |
|---|---|---|---|---|
| `disc` | 0 % | 0 % | 0 % | 52 % (75 s) |
| `recompile` | 4 % | 1 % | 3 % | 1 % |
| `shaders` | 25 % (18 s) | 62 % (95 s) | 10 % (15 s) | 12 % (18 s) |
| `compile` | 68 % (48 s) | 24 % (37 s) | 62 % (90 s) | 28 % (41 s) |
| `link` | 0 % | 1 % | 0 % | 0 % |
| `movies` | 1 % | 5 % | 23 % (33 s) | 5 % |
| `finish` | 1 % | 6 % (9 s) | 1 % | 1 % |
| total | 71 s | 152 s | 144 s | 144 s |

Arkeyan-Builder prints one event per line on stdout, UTF-8:

| Line | Meaning |
|---|---|
| `@step <id> <title>` | a stage starts: `toolchain`, `disc`, `recompile`, `shaders`, `compile`, `link`, then `movies` ("Adding the movie shaders": the movie pass repeats `shaders`, `compile`, `link`) |
| `@progress <done> <total>` | progress of the current stage (files, or the stage's own unit) |
| `@log <text>` | information, including the last lines of a failed tool's log |
| `@warn <text>` | launcher-visible degradation or advice: `@warn movies-incomplete <text>` for a short movie pass that still installed the game (the launcher shows its own notice for that first word); skipped disc shaders, unavailable D3D12 versions (use Vulkan), unsupported archive entries, icon/resource fallback, or low free space; one UTF-8 line, CR/LF replaced with spaces. This can precede `@done`; the launcher should retain and show it |
| `@run-game <file>` | Android only, in the movie pass: the launcher installs the APK the file names and runs it once as it says, while Arkeyan-Builder waits ([android.md](../release/launcher/android.md#the-shaders)) |
| `@error <text>` | the build failed; the process exits with 1 (2 for bad arguments) |
| `@done <path>` | the game was built; `<path>` is its executable: `<runtime>.exe`, `<runtime>.app/Contents/MacOS/<runtime>`, or `<runtime>` on Linux, with `<runtime>` from `game.txt` (the full titles listed above); exit 0 |

Incomplete required shader capture or rebuilding emits `@error <text>`, exits 1 and emits no `@done` (a short capture of a
`movie_short=warn` game: `@warn movies-incomplete`, then `@done`).
The full failure/skip audit and proof limits are in [the install audit](https://github.com/arkeyan-forge/builder/blob/main/INSTALL_AUDIT.md).

Work files stay in `<game folder>/arkeyan-work` (2-3 GB); an existing `ssabuild-work` from an older kit is reused
in place for compatibility. The player may delete the work folder once the game runs.

The game is linked into `arkeyan-work/stage/` (the runtime or its `.app`, `fonts/`, the notices), and the movie pass runs
it there. Only once every step has passed, just before `@done`, is each staged entry copied to the game folder as
`<name>.new` and then renamed over `<name>`. A folder is switched with two renames: `<name>` to `<name>.old`, then
`<name>.new` to `<name>`. An install that stops early, an update above all, therefore leaves the previous game whole. At
its start the next run finishes a folder switch that was cut between its two renames, and removes any other `.new` or
`.old` left behind. An entry whose content has not changed is not copied again.

A Windows kit run on macOS or Linux (cross build, for tests under Wine) reuses the `ppc/` and shader cache of a native
run and stops with an `@error` saying so when they are missing, or when that run was made without `ARKEYAN_WINDOWS_SHADERS=1`
(its cache then has no DXIL and no SPIR-V).
To check a Windows kit on the Mac: copy `arkeyan-work/{disc,ppc,shaders}` of a native (macOS) run made with `ARKEYAN_WINDOWS_SHADERS=1` into a new game folder's `arkeyan-work/`, then run the
**macOS kit's** `Arkeyan-Builder --iso <disc> --out <new folder> --kit <the Windows kit> --toolchain <llvm-mingw 20260922, macOS build>`: it compiles and links
`"Skylanders Spyro's Adventure.exe"` / `"Skylanders Giants.exe"` with the Windows kit's libraries and templates (~2 min), which `tools/windows/wine_smoke_test.sh` (`EXE=`) then runs.

## Wii games

`game.txt` defaults to `platform=xbox360`. A Wii game sets `platform=wii` and a comma-separated `wii_ids` list;
the builder identifies an `.rvz` by its disc ID. [SuperChargers Racing](https://github.com/arkeyan-forge/racing/blob/main/racing/README.md) accepts `SKNP52`.
Its `wii_elf` and `wii_rso` fields name the disc files, `wii_module` and `wii_exports` are hexadecimal addresses, and
`wii_export_count` is decimal. These describe the game's module-link recipe without putting its addresses in the builder.

For a kit listing `racing` in `games=` with `config/racing/` and XenonRecomp, the builder reads the ELF and RSO into
`arkeyan-work/disc/source.elf` and `module.rso`, links `main.elf` with BSS immediately after the RSO's size rounded up
to 32 bytes, and writes `ppc_module_link.h`. The disc stamp includes the recipe and all four files' hashes; an unchanged,
complete extraction is reused. The translation uses `Racing.toml`'s input path relative to the staged config, and puts
the translated code and module hash header in `arkeyan-work/ppc/`. Its stamp also covers the linked ELF, module header,
config, translator and context header, plus an inventory of the generated files. Missing or changed output is
translated again. No Xbox runtime ABI headers or per-game ABI policy are required for this translation.

After translation the builder compiles the generated `.cpp` files with `commands/racing/compile.args`, then links
the objects with `commands/racing/link.args` and the kit's prebuilt Wii host. The forced include of
`include/wii/gather_pipe.h` comes from the compile template extracted from `ArkeyanWiiRecompLib`; no Wii compiler flags
are embedded in the builder. `runtime=Skylanders SuperChargers Racing` in `game.txt` names the installed executable
(and its macOS bundle). A successful link emits `@done <path>` without running the game. Compiler setup and downloads
use the same platform toolchain as Xbox installs. There are no shader, movie-capture or code-layout-record steps;
Menu music and HD texture extraction are unsupported. Its icon is the Xbox games' (below), from the logo its
manifest names in its disc's packages; the window loads the PNG as an Xbox game's.

Compilation and linking use the common freshness keys: changes to generated headers, the gather header or compile
flags rebuild the affected objects; a changed runtime library or link template relinks. Complete unchanged results
are reused. `ArkeyanWiiBuilderTest` checks metadata, disc-ID matching, extraction, module linking, layout and stamps
with synthetic ELF/RSO files. `ArkeyanBuilderGuardTest` intercepts child calls to check translation caching, compile
and link argument lists, freshness keys and failed retries on Windows, macOS and Linux. `ArkeyanKitCommandsTest`
extracts recipes from tiny synthetic Ninja trees, checks the forced include and shared-library handling, and verifies
that adding the Wii runtime preserves the Xbox files byte for byte.

The default kit includes `racing` after the six Xbox games. Its host is built in a separate `wii-runtime/` tree against
all `ppc_*.h` copied from `private/racing/ppc/` into a stub with an empty mapping source. No translated game object
is built or shipped. `KIT_LAYOUT_RECORD=1` supports Xbox only: select the Xbox games explicitly with `KIT_GAMES`;
including `racing` in that mode fails before building its runtime.

## The shared header, precompiled

Every `ppc_recomp.*.cpp` includes `ppc_recomp_shared.h`, XenonRecomp's declaration of each of the game's functions
(109,327 for Imaginators, 3.4 MB): parsing it took about 0.5 s of every file's compile. The compile step now parses it
once into a precompiled header, `obj/ppc_recomp_shared.pch` (the kit's `compile.args` with the header as input, `-c`
dropped and `-x c++-header` before it), and adds `-include-pch` before `-c` for each `ppc_recomp.*.cpp`; the mapping, the
layout record, the shader cache and a translation without that header compile as before. It is made only when a file
that uses it is to compile, before the others, and deleted after the step (about 50 MB). Measured on a Mac with the
players' compilers and the kit's flags, every Imaginators file one at a time (CPU seconds, 2026-11-30; forge issue #47):
llvm-mingw 511 s without, 331 s with (35 % less), the header itself 1.3 s; zig gives the same gain on the files tried.
The objects are byte for byte the same with and without it, for all 426 files. A changed recipe (the new argument)
compiles every file once more after an update. [V] `ArkeyanBuilderGuardTest` (`TestSharedHeaderPch`).

An ARM game's `arm_recomp.*.cpp` and `arm_recomp_shared.h` (the Android and 3DS games) go the same way. Five files of
Spyro's Adventure 3DS on Windows (2026-12-29, the best of three runs each, llvm-mingw): 23.0 s of CPU without, 15.7 s with
(32 % less), the header itself 2.8 s once (32 MB). The whole compile step with 3 jobs, one run each on a PC in use: 231 s
without, 140 s with; the 137 objects are byte for byte the same.

## Compile memory

The compile step runs one compiler per thread while the memory allows (`compile_budget.h`): it counts the memory less 2 GB
in 1 GB units; a game code file holds one unit while it compiles, the shader cache about 24 times its string-literal copy
(`shader_cache_literals.h`), at most every unit. Files take their units in their order, largest first, so the shader
cache waits for its units instead of being overtaken. Up to kit 0.9.10b1 the rule was 2 GB per compiler: a 16 GB PC with 12
threads compiled with 7 jobs. [V] `ArkeyanBuilderTest` (`TestCompileBudget`).
The HD textures step alone (`--hd-textures` with no `--out`) takes the same default.

**Priority:** the builder lowers its own CPU priority when it starts (below normal on Windows, nice 10 elsewhere;
`LowerPriority`, `process.cpp`), and every compiler it starts inherits it. A build still takes every thread on an idle
machine, but the player's own programs come first: two builds at normal priority left a 16-thread Windows PC nearly
frozen. `ARKEYAN_BUILD_PRIORITY=normal` keeps the normal priority (benchmarks). [V] `ArkeyanBuilderProcessTest`.

Peak memory per compiler (2026-11-22, measured on a Mac with the players' compilers: llvm-mingw 20260922 and zig 0.17.0,
clang 22; Apple clang 21; the kit's flags; 315 files of the six games: the 25 largest of each and every 8th of the rest):

| File | Peak |
|---|---|
| Game code, median per game | 200-300 MB |
| Game code, largest (SSA, 12 MB of source) | 741 MB |
| Giants' shader cache, Windows (DXIL and SPIR-V, 48 MB literal copy) | 1.2 GB |
| Giants' shader cache with the Metal shaders too (189 MB literal copy) | 4.2 GB |

The shader cache costs about 65 bytes of compiler memory per byte of compressed shaders whatever its form: a list of
numbers takes 3.0 GB for the Windows file above, string literals 1.2 GB, `#embed` about the same as literals; literals
compile fastest. The Linux kit compiles with `-g0`: zig's clang writes debug info at `-O2` otherwise, which costs 10-27 %
more compile time, 7-31 % more memory and objects 3-6x larger (SuperChargers' game: 343 MB on Linux, 94 MB on
Windows).

## Compatibility checks

The retained file, binary and setting names are listed in [naming.md](../naming.md).

**Compatibility** (each has a unit test):

| Rule | How | Test |
|---|---|---|
| No save, setting, collection or figure moves; `Skylanders`, `SSARecomp`, `Skylauncher` keep their names | the data folder helper and its migration are unchanged; a 0.7.x data folder is left as it is | `ArkeyanDatadirTest` (`TestRenameKeepsData`) |
| An install in `ssabuild-work` keeps working without a rebuild | the builder uses an existing `ssabuild-work` in place (`WorkFolder`, `game_config.h`); a new install uses `arkeyan-work`; the launcher cleans either | `ArkeyanBuilderTest` (`TestWorkFolder`), `ArkeyanLauncherTest` (install housekeeping) |
| The launcher accepts a kit with `Arkeyan-Builder`, or `SkyBuild` (to 0.7.2), or `SSABuild` (0.4.x) | `BuilderNames` and the kit zip check, in that order | `ArkeyanLauncherTest` (shell checks: kit zip and lookup) |
| Older launchers use the kit tagged for their release | until the 0.9.0 kit `make_kit.sh` put a copy of the builder named `SkyBuild[.exe]` in every kit; the 0.9.2 kit has none (a launcher fetches the kit of its own tag, and from 0.8.0 runs `Arkeyan-Builder` first; only an older launcher whose own tag has no release would fall back to the latest kit and not find a builder) | recorded install/update runs |
| A game's log is read under either name | `runtime_names::ReadLog` (`common/host/runtime_names.h`, copied to the launcher): the newer of the two | `ArkeyanDatadirTest`, `ArkeyanLauncherTest` (game log, problem report) |
| `launcher.ini` keys, the self-update, the kit lookup by tag, the release names `skylanders-kit-*` and `ArkeyanLauncher*` | unchanged | `ArkeyanLauncherTest` (`UpgradeChecks`, release names) |
| A game built by an old kit starts from the new launcher | the launcher runs the recorded `runtime=`; the game's own `ARKEYAN_LOG` is now `Arkeyan.log` | recorded install/update runs |

## The compiler's download beside the next steps

On Windows and Linux the first install of a computer downloads and extracts the compiler (below): 22 s and 43 s on the
two Windows testers, 6 s on Linux (forge issue #47). The `disc`, `recompile` and `shaders` steps do not need it, so the
`toolchain` step only starts the download on a thread (`BackgroundTask`, `tools/arkeyan-builder/background_task.h`) and
ends at once; `compile` waits for it first (`WaitForToolchain`) and only then sets `CXX`, because the compile's
freshness keys hold the compiler's path. The log says `downloading <compiler> beside the next steps`, `compiler ready
after <s> s` and `waited <s> s for the compiler`: that wait is inside `timing compile`. The download sends no
`@progress` (the running step owns it). A download that fails fails the install at `compile`, with the same message as
before; an install that fails first stops the download (`HttpDownload` and `ExtractZip` take a progress callback that
returns false to stop; curl and tar are killed through `RunOptions::poll`). [V] `ArkeyanBackgroundTaskTest`,
`ArkeyanToolchainFetchTest` (a stopped extraction). A compiler already in `toolchains/`, or given with `--toolchain`, is
used at once, as before.

## Windows: the compiler (0.9.2)

Arkeyan-Builder downloads **llvm-mingw 20260922** (`llvm-mingw-20260922-ucrt-x86_64.zip` from GitHub, 190.7 MB, SHA-256 pinned in
`tools/arkeyan-builder/main.cpp`) into the data folder's `toolchains/` (750 MB extracted) without starting another program:
`HttpDownload` (WinHTTP, the system proxy settings, redirects, 3 retries 5 s apart) and `ExtractZip` (`toolchain_fetch.cpp`,
miniz's inflate and CRC-32 with our own zip directory reader; 9053 files in 15 s on an M1). Before 0.9.2 it ran the system's `curl.exe` and
`tar.exe`: two more programs for antivirus heuristics to weigh on a program that already downloads and unpacks a compiler. `ExtractZip` refuses an entry that would leave the folder (`..`, absolute or
drive paths), a symbolic link, an encrypted or Zip64 archive and a bad CRC-32 or size; the archive's SHA-256 is checked
first, as before. [V] `ArkeyanToolchainFetchTest` (invented archives, every refusal; with `ARKEYAN_LLVM_ZIP=<the real zip>` also the
real one). macOS and Linux are unchanged (Linux below).
The extracted folder (and the finished download) is moved into place by `MoveIntoPlace`: an antivirus that is still
scanning the new files makes Windows refuse the rename ("Access is denied", a tester's Trap Team install, 2026-11-12), so it
tries again for about ten seconds, then copies and deletes; if that fails too, the install stops with "another program,
often the antivirus, keeps its files open; press Retry in a minute" [?] (not reproduced on a Windows PC yet).
An antivirus may also quarantine some of the compiler's files after the extraction: its `--version` check still passes,
but the compile ends with a Windows start-failure code (`0xC0000135` DLL not found, `0xC0000142`, `0xC000007B`) on every
retry (a tester's PC, 2026-12-17; deleting the folder fixed it). `Compile` takes such a code as a broken compiler, not a
compile error: it downloads and extracts the compiler again once (under the same lock) and compiles again; a second
failure stops with "the compiler cannot start (<code>): one of its files is missing or blocked by an antivirus". A
compiler given with `--toolchain` is never fetched again. [V] `ArkeyanToolchainFetchTest` (`CompilerDidNotStart`); the
repair itself is not run on a Windows PC yet [?].

## Linux: the compiler

Arkeyan-Builder on Linux downloads **zig 0.17.0** (`zig-x86_64-linux-0.17.0.tar.xz` from ziglang.org, 57.3 MB, SHA-256
`1cbe9df9...2026` pinned in `tools/arkeyan-builder/main.cpp`), extracts it with `tar -xJf` into
the data folder's `toolchains/` (`$XDG_DATA_HOME/Arkeyan/toolchains`, else `~/.local/share/Arkeyan/toolchains`; 406 MB) and compiles with `zig c++
-target x86_64-linux-gnu.2.34`, zig's clang 22. Its global cache (`zig-x86_64-linux-0.17.0-cache` next to it) gets
the libc++ zig builds for that target on the first link (about 90 MB, a few minutes once); its local cache, which
copies every object and the game, is `arkeyan-work/zig-cache`, emptied after each compile and link. curl, else wget,
downloads it.

Why zig:
- **No root, no -dev package.** zig carries clang, lld, libc++/libc++abi/libunwind sources, the Linux kernel headers,
  and the glibc headers with link stubs for any glibc version. Nothing comes from the system: it works the same on a
  read-only SteamOS, Ubuntu, Fedora or Arch, with no gcc, no libc6-dev, no libstdc++-dev.
- **One C++ library and ABI.** The kit's runtime libraries are built with the same zig in the kit image
  (`tools/linux/kit.Dockerfile`), so they and the player's game code are compiled against zig's libc++ headers and
  linked with zig's libc++ (statically). The system libstdc++ is never involved, so the distribution's GCC version does
  not matter. `kit.txt` records `zig=0.17.0`; Arkeyan-Builder refuses a kit made with another zig.
- **A fixed glibc baseline.** Every binary of the kit and the game target glibc 2.34 (Ubuntu 22.04 has 2.35, Debian 12
  2.36, SteamOS 3.5+ and Fedora/Arch newer), whatever glibc the build machine has. 2.34 is the floor anyway: the
  prebuilt dxc (XenosRecomp's dxc-bin, Microsoft's Linux build) needs GLIBC_2.34 and GLIBCXX_3.4.29 (libstdc++ of GCC
  11+), and libz.so.1; every desktop has those runtime libraries (they are not -dev packages).
- **Small.** 57 MB to download. An LLVM release (`LLVM-23.1.4-Linux-X64`) is 1.19 GB (zstd) or 2.0 GB (xz), and still
  needs a glibc sysroot and a C++ library built for it; that is what zig already packs.
- **The game code needs clang** (`__builtin_assume`, `__builtin_rotateleft*`): zig's driver is clang.
- **The system clang** would need clang, lld and the libc/libstdc++ -dev packages (root), and its libstdc++ ABI would
  differ from the kit's libraries: not used, not even as a fallback (`--toolchain` takes a zig folder).

What the built game needs to start: `NEEDED` is only `libc.so.6`, `libm.so.6` and `ld-linux-x86-64.so.2` (see
below for the measured list); SDL loads X11, Wayland, the audio servers, libudev and libusb itself at run time (dlopen),
volk loads `libvulkan.so.1`. zlib (Ubuntu's `libz.a`), FFmpeg and libc++ are linked in.

The portal: `/dev/hidraw*` (HID portals) and `/dev/bus/usb/*` (Xbox portals, through libusb) belong to root. The kit's
`README.txt` gives the udev rules, the only step that needs sudo (on the Steam Deck: `passwd` first):

    printf '%s\n' 'SUBSYSTEM=="hidraw", ATTRS{idVendor}=="1430", ATTRS{idProduct}=="0150", MODE="0660", TAG+="uaccess"' 'SUBSYSTEM=="usb", ATTRS{idVendor}=="1430", MODE="0660", TAG+="uaccess"' 'SUBSYSTEM=="usb", ATTRS{idVendor}=="24c6", ATTRS{idProduct}=="fa00", MODE="0660", TAG+="uaccess"' | sudo tee /etc/udev/rules.d/70-skylanders-portal.rules
    sudo udevadm control --reload-rules && sudo udevadm trigger

When a portal is listed but cannot be opened, the game logs `[portal] hid: Linux needs this udev rule ...` or
`[portal] usb: Linux needs this udev rule ...` with the rule. Before 0.9.4 the rule covered the HID portals only
([portal.md](../runtime/host/portal.md), "Linux: the Xbox portals need their own udev rule"). Arkeyan Launcher's README and
`docs/install.md` still show the one-line HID rule: they need the same three lines (its repository).

## macOS: the compiler

The same **zig 0.17.0** (`zig-aarch64-macos-0.17.0.tar.xz`, 54 MB, 422 MB once extracted in
`~/Library/Application Support/Arkeyan/toolchains`; #844). No Xcode, on any Mac, also where it is installed: one
compiler for everybody, whatever state `xcode-select` is in.

- **The kit's libraries are still built with Xcode's clang** on the machine that makes the kit; zig compiles and links the
  player's code only. `kit_commands.py` writes its commands (`-target aarch64-macos.<version>`).
- **Apple's SDK is replaced by stubs**: `kit_sdk_stubs.py` lists every system symbol the kit's own link uses and writes
  the `.tbd` text files that name them (`sdk/Frameworks`, `sdk/lib`). Nothing of Apple's is copied.
- **Two traps.** The Objective-C libraries are built with `-fno-objc-msgsend-selector-stubs` (only Apple's linker makes
  those stubs), and the kit's libraries are never stripped (`make_kit.sh` says why).
- Its caches are beside it, as on Linux. `--toolchain <folder>` still gives another compiler.

## Wii U games

A Wii U game sets `platform=wiiu`. `--iso` is the player's decrypted folder (`code/`, `content/`, `meta/`); the optional
`--update` is the decrypted folder of its update, whose files win over the game's. Both are read in place, never copied.

| Key | What |
|---|---|
| `wiiu_titles` | the title IDs of the game (`meta/meta.xml`), comma separated |
| `wiiu_product` | what its product code says in every region (`BL6` in `WUP-P-BL6P`): a title ID not in the list is this game too |
| `wiiu_rpx`, `wiiu_rpx_sha256` | the executable, and the accepted ones: the game's own, then its updates' |
| `wiiu_shaders` | the packages with the game's shaders; one that only the update has is skipped without it |

An update alone, another game's update and an incomplete folder each stop with their own `@error`. An executable whose hash
is not in the list is tried, with a line in the log: it builds if it has every name of `hooks.txt`, else it is refused
([edition_finder.md](edition_finder.md#6-wii-u-another-region-or-version)). The `disc` step links the RPX (`consoles/wiiu/loader`) into `arkeyan-work/disc/linked/`; its stamp holds the title
version and the hashes of the executable and the shader packages, so adding or removing the update builds the other version
over the first one, and the same folders again reuse everything. `bin/ArkeyanLatteRecomp` translates the shaders of the
executable and the packages, with the output lines of XenosRecomp. The `compile` and `link` steps are the common ones, with
`commands/<id>/` from `ArkeyanWiiuRecompLib` and `ArkeyanWiiuRuntime`; the forced include is `include/translated.h`. There are
no movie or code-layout steps. The runtime is always built from public sources (`consoles/wiiu/stub/`),
in its own tree. Tests: `ArkeyanWiiuTitleTest`, `ArkeyanWiiBuilderTest`, `ArkeyanBuilderGuardTest`.

## Android games

`platform=android` in `game.txt` is a game for Android ([Battlegrounds](https://github.com/arkeyan-forge/battlegrounds/blob/main/battlegrounds/README.md),
[Lost Islands](https://github.com/arkeyan-forge/lost-islands/blob/main/lostislands/README.md), [Cloud Patrol](https://github.com/arkeyan-forge/cloud-patrol/blob/main/cloudpatrol/README.md)). `--iso` then
takes an `.xapk` (a zip of the APK and its OBB) or the `.apk` with the `.obb` beside it, under the name `obb=` gives.

| Key | What |
|---|---|
| `apk_sha256` | the accepted APKs, comma separated: they identify the game; a modified APK is refused |
| `obb`, `obb_sha256` | the data file's name and hash, checked at each extraction |
| `apk_library` | the game's ARMv7 code in the APK |
| `apk_libraries` | libraries it loads, comma separated, translated after it in this order (Unity: `libmono.so`, `libunity.so`, ...) |
| `mono_assemblies` | a Unity game's C# assemblies, a folder of the APK, compiled ahead of time (below) |
| `apk_icon` | a PNG in the APK, fitted as the games' icon |

`android_package.cpp` puts the code and the icon in `arkeyan-work/disc/`, and what the game reads in
`<game folder>/game-files/` (the OBB, `assets/`). [ArmRecomp](toolchain/armrecomp.md) (`bin/ArkeyanArmRecomp`) writes its
C++ to `arkeyan-work/ppc/`; the common compile and link steps then use `commands/<id>/`, and `game-image.bin` is put beside
the program. Both steps have stamps, and a missing or cut file is made again. There are no shader, movie, code-layout,
menu music, picture or HD texture steps. `ArkeyanAndroidPackageTest` covers the packages with invented archives.

**A Unity game's C# (`mono_assemblies`).** Mono runs only code compiled ahead of time, made from the player's own
assemblies by the game's own `libmono.so`. Before `recompile`, the libraries up to `libmono.so` are translated,
compiled and linked into a first program in `arkeyan-work/mono/` (its own `recompile`, `compile` and `link` steps; a few
thousand functions). Then, in a `mono` step, that program runs Mono's compiler once per assembly
(`ARKEYAN_MONO_AOT`, [`mono_aot.h`](https://github.com/arkeyan-forge/runtime-mobile/blob/main/mono_aot.h): no window), `mono_aot.cpp` makes its ARM
assembly fit LLVM's assembler, and the compiler assembles it (`--target=armv7a-linux-androideabi -c`) into
`arkeyan-work/aot/<assembly>.so`, an object: the translator lays it out as a linker would, so no ARM linker is needed.
The modules are translated after the libraries. The step has its stamp (the libraries' and the assemblies' hashes).
Such a game also keeps its APK as `game-files/game.apk`: Unity reads its data in the package itself.

`make_kit.sh` builds each host (`ArkeyanBattlegrounds`, `ArkeyanLostIslands`, `ArkeyanCloudPatrol`) in `arm-runtime/` against an empty `arm_func_mapping.cpp`: nothing
of the game is needed to make the kit. Format 2 has no `abi.policy.<id>` for them. The Android kit has the three
(`tools/android/build.sh`); on a device the C# step runs the first program as an installed app
([android.md](../release/launcher/android.md#a-unity-games-c)).

## Making a kit

    tools/make_kit.sh [windows] [macos] [linux]

Default: `windows macos`. `KIT_GAMES="ssa"` packs some games only (default `ssa giants swapforce swapforce_wiiu trapteam trapteam_wiiu superchargers superchargers_wiiu ssa_wiiu imaginators imaginators_wiiu racing battlegrounds lostislands cloudpatrol ssa_3ds giants_3ds swapforce_3ds trapteam_3ds racing_3ds`). Needs the submodules,
`private/<id>/ppc/ppc_config.h` and `ppc_context.h` of every game (SSA: `tools/prepare_game.sh <disc>`; the Alchemy games:
Arkeyan-Builder's output or XenonRecomp on `games/*/<id>/config/`; the runtime is compiled against these two headers, no game code; `ppc_context.h` must be the same
for every game; Racing also needs `ppc_recomp_shared.h` and `ppc_module_link.h`), `games/*/<id>/game.txt` whose hashes `games/*/<id>/info.cpp` accepts, and for Windows llvm-mingw 20260922
and the minimal FFmpeg. Racing uses `ARKEYAN_WII_PPC_DIR` and the `ArkeyanWiiRuntime` target; its public metadata
has no Xbox image hashes. The kit's version is `version=` in `make_kit.sh`; `kit.txt`
gets `platform`, `version`, `build`, `games`, `compiler`, `zig` (Linux) or `llvm_mingw` (Windows),
`game_version.<id>` and `ppc_config_sha256.<id>` per game and one `ppc_context_sha256`. `KIT_LAYOUT_RECORD=1` (#72, off by
default), including `KIT_GAMES=racing` or mixed Xbox/Wii lists, builds a format-2 kit from public sources only: Xbox
runtimes compile with `ARKEYAN_LAYOUT_RECORD`, without a record object, and the Wii runtime keeps that option off.
All compile against the headers `tools/abi/headers.py` emits (`build-kit-abi/<id>/`); no `private/<id>/ppc`, no
disc variable, no `fingerprints.txt`; `share/guest_layout.h`, `kit_format=2`, `layout_record=1` and the ABI ids
`abi.context`, `abi.policy.<id>` (including `abi.policy.racing`, with no legacy header hashes;
[kit_contract.md](../release/launcher/kit_contract.md)). Racing's public `ppc_config.h` and `ppc_context.h` use the same
emitter as Xbox with its 750CL paired-single policy. Its public `ppc_recomp_shared.h` contains only
`PPC_EXTERN_FUNC(sub_XXXXXXXX);` declarations scanned each time from the C++ sources in `consoles/wii/` and
`games/racing/racing/`, including `GAME_HOOK_*` targets in `addresses.h`; no translated code, image/code bounds or
`ppc_module_link.h`. `hooks.cpp` builds without that optional header; the builder still checks the player's module
link at install. Wii installs add no code layout record. `headers.py check` compares the public context, policies and
ABI probes with each available local translation and checks that the public Wii declarations are a subset of its
shared header; absent translations are skipped. The public Wii runtime obtains function-table bounds through
`consoles/wii/translated_bounds.h`: the existing forced include `gather_pipe.h` emits the accessors from the player's
generated constants when compiling translated objects. No bound values or extra layout object ship in the kit;
builds against private headers retain their constants. It runs from a checkout with no
`private/`: `KIT_DEPS=<folder>` holds llvm-mingw (`toolchains/`), the FFmpeg prefixes and source (`ffmpeg/`); the Linux
container mounts it, and `KIT_SCAN_WORDS`, when they are outside the checkout. `KIT_HEADERS_FROM_PRIVATE=1` builds the
same kit against `private/<id>/ppc` (the parity gate only): `python3 -I tools/tree_parity.py <that kit> <public kit>
--rules tools/parity/public.rules` must find every file identical for Xbox games. Racing's public runtime uses the
accessors and omits the private module-link check, so its runtime objects differ from a private-header build.
Compare a record kit with the default kit with
`--rules tools/parity/kit.rules`, and two installs of one disc with `tools/parity/install.rules`. `linux` runs in Docker on any host: it builds the image `arkeyan-kit-linux-<arch>` from `tools/linux/kit.Dockerfile` (Ubuntu
24.04 for the Docker host's architecture, amd64 or arm64, zig 0.17.0 for that host checked by SHA-256; the x86-64 inputs
from Ubuntu's amd64 packages: `libz.a`, the -dev headers SDL's configure looks for, binutils for x86-64, and the runtime
libraries of the x86-64 programs the build runs, such as dxc, emulated on arm64) and runs the same script in it
with the checkout mounted at `/src`; FFmpeg goes to `$KIT_DEPS/ffmpeg/linux-x64` (`tools/ffmpeg/build.sh linux-x64`).
`tools/linux/kit_test.sh` runs a kit on a player's machine (`tools/linux/player.Dockerfile`: Ubuntu 22.04 or Arch with
no compiler) from the disc to `@done`, then optionally the game offscreen. Every
compile maps the checkout path to `.` (`-ffile-prefix-map`), binaries and libraries are stripped, and
`tools/kit_scan.sh` must pass before a kit is zipped. `make_kit.sh` deletes macOS metadata (`._*`, `.DS_Store`) and zips with `COPYFILE_DISABLE=1`.

## Trap Team and disc-free checks

`games/trap-team/trapteam/game.txt` now supplies `shaders=igz:all`: Arkeyan-Builder walks all `.arc` and `.bld` files from the disc's
read-only index, reads IGA v11 / IGZ v8 with `igz_shaders.cpp`, and writes each distinct container once across the archives.
Decoding the LZMA of the 1916 archives is the step's time: one archive per job at once (`CollectArchiveShaders`), written
in disc order (`WriteArchiveShaders`), 246 s one by one and 43 s with 8 jobs on an Apple silicon Mac (2026-11-01).
The existing `igz:<path>` recipes still read one archive for Giants and Swap Force; SSA still reads its LSA files and XEX image.
The measured Trap Team disc has 862 containers. The 18 run-time containers are in no archive: they
come from `default.xex`, and are never shipped. Details and the manual merge:
[Trap Team's shaders](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/shaders.md).

To verify without game data, a kit build, or a game run (from the repository root):

    cmake --build build --target Arkeyan-Builder ArkeyanBuilderTest ArkeyanVersionResourceTest -j4
    ctest --test-dir build -R '^ArkeyanBuilderTest$' --output-on-failure
    build/tools/arkeyan-builder/ArkeyanVersionResourceTest
    sh -n tools/make_kit.sh
    python3 -I tools/check_docs.py

The existing `build/` must be configured with `ARKEYAN_TOOLS_ONLY=ON`. `ArkeyanBuilderTest` reads the games' actual metadata,
checks each accepted hash against its runtime's check (including both Swap Force editions), rejects an unknown hash, and
checks the old shader recipes and movie defaults. Synthetic IGA v8/v10/v11 and IGZ v6/v7/v8 fixtures check the container
bytes, pixel/vertex pairing, unsupported input and deduplication across archives. Fixtures stay in the build folder.
These tests do not prove a full disc extraction, native/cross linking or the run-time collection; those require separate
validation with the player's disc.

## 3DS games

The kit includes `ssa_3ds`, `giants_3ds`, `swapforce_3ds`, `trapteam_3ds` and `racing_3ds`.
Give `--iso` your own decrypted `.3ds`, `.cci`, `.cia` or `.cxi` dump. Its product code, but the last letter (the region),
says which game it is (`ctr_products=` of `config/<id>/game.txt`). An encrypted file or another game is refused.

The European editions were tried: CTR-P-ASPP, CTR-P-AG6P, CTR-P-BSFP, CTR-P-BS9P and CTR-P-BL5P. Another region or program
(an uncompressed `.code` whose SHA-256 is not in `code_sha256=`) is accepted and logged as never tried, with its product
code and hash: nothing of the host depends on the program's addresses, the player's own `.code` is what is translated.

The disc step writes `arkeyan-work/disc/code.bin` and `exheader.bin`, only when they change. `ArkeyanArmRecomp --3ds`
translates the program, then the common compile and link steps build the game against the kit's host. The icon is the
game's logo. No shader, movie, layout or HD pass runs. **The dump is never copied**: the installed program reads the
player's file in place, from its argument or `[<id>] iso=` of `launcher.ini`, so the file must stay where it is. Saves use the game's usual
player folder, or `ARKEYAN_SAVE_DIR` when set, in a folder named after the program id.

The [3DS runtime status](../runtime/3ds/README.md) records the current host limitations.
