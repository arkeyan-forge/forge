# Project and product names

> **Purpose:** current names, their history and the identifiers retained for compatibility · **Status:** current (2026-11-18) · **Tags:** none

The project is **Arkeyan**. Its runtime is **ArkeyanRuntime**, its player application is **Arkeyan Launcher**,
and its kit build driver is **Arkeyan-Builder**. **SSA** means Spyro's Adventure, one of the six games.
The licence holder is **the Arkeyan contributors**.

The project was called SSARecomp, then Skylanders-Recomp, before Arkeyan. The launcher was Skylauncher.
The builder was SSABuild through 0.5.x and SkyBuild from 0.6.0 to 0.7.2; it became Arkeyan-Builder in 0.8.0.
The shared libraries, tests and build variables adopted Arkeyan names on 2026-11-09, the environment variables and
the CMake options (`ARKEYAN_*`, formerly `SKY_*`) on 2026-11-30.

## Compatibility identifiers

These names remain because installed files, settings or package identities depend on them:

| Identifier | Reason |
|---|---|
| `SKY_*`, `SKY_LAUNCHER_*`, `SKYLANDERS_DATA`; older `SSA_*`, `SKYLAUNCHER_*`, `SSA_LAUNCHER_*` | Former spellings of the `ARKEYAN_*` and `ARKEYAN_LAUNCHER_*` environment variables, read when the current one is unset (`runtime/host/env.h`) |
| `skypack`, `skyportable`, `skytoybox` | Headers of the portable pack, its info file and the Toy Box link file, which existing games and their files carry |
| Cached CMake `SSA_<X>` and `SKY_<X>` options | Migrated once to `ARKEYAN_<X>` (`cmake/OlderNames.cmake`); `SSA_ISO` still names SSA's disc |
| `SSARecomp`, `SGRecomp`, `SSFRecomp`, `TTRecomp` executable names | The launcher accepts older installs until a rebuild writes the game's full title |
| `SSARecomp` data folder and `SSARecomp.log` | Migration inputs; new logs are `Arkeyan.log` |
| `Skylanders` data folder | The data root until 0.10.0: a migration input, and still the root while its move to `Arkeyan` fails (`datadir::DefaultRoot`); the Xbox publisher cache folder keeps the name |
| `SSABuild`, `ssabuild-work`, `ssabuild-ready.txt` | Older kit executable, work folder and compiler marker; existing caches remain usable |
| `skylauncher-game.log`, `skylauncher-game.prev.log`, `Skylauncher` data folder | Existing launcher settings, support logs and migration inputs |
| `org.ssarecomp.SSARecomp` | Stable macOS bundle identity preserves caches and Dock entries |
| Xbox `SSARecomp.*`, `CN=SSARecomp Local`, packaged `SSARecomp.exe` | Stable package identity permits upgrades |
| `SSARecomp.rc`, `SSARecomp.manifest` | Existing Windows resource filenames in `runtime/platform/win32/` |
| Catalogue runtime field `"SSARecomp"`, `libSSARecompLib.a` | Older recorded installs and locally built game libraries |
| `SSAP`, `SSAK` | On-disk pipeline magic and guest binding marker |
| `SSA_symbols`, `SSA_switch_tables`, `private/ssa/` | Spyro's Adventure-specific inputs, not shared product names |
| `skylauncher` as a figure lock's holder | Lock files written by launchers before the rename (`runtime/host/toybox/model.cpp`) |
| `SKYLAUNCHER_VERSION` | Arkeyan Launcher's CMake still reads it when `LAUNCHER_VERSION` is unset |
| Arkeyan Launcher's icon `skylauncher-128.png`, `io.github.mflr0.skylauncher` | Released launchers load that icon by its address on `main` (Discord); the bundle id keeps macOS permissions and preferences |
| `tsapZ/SSARecomp` | Another project's name, in its attribution |

Names of other projects in source attribution remain their published names. `tools/ci/check_names.py` (a job of
`tools/ci/run.sh`) fails on a former name outside `tools/ci/naming_allow.txt`, which says where each of these may appear.
`tools/rename_arkeyan.py` maintains the source-identifier migration; new prose uses the current product names.
