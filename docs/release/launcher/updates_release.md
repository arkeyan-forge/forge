# Updates, kit download, the release flow

> **Purpose:** how does Arkeyan Launcher update itself and the kit, and how is a release published? (the one page of the release steps) · **Status:** current (2026-11-13) · **Tags:** none

Detail in Arkeyan Launcher's own `docs/updates.md`; the checks before a tag: [../release.md](../release.md). The user publishes; **Arkeyan Launcher pushes only when asked; a force-push or release deletion needs the user** (give them the exact `! command`).

## The updater (`src/launcher/updater.{h,cpp}`, window side `ui/update_page.cpp`)
No telemetry: the only request is `GET https://api.github.com/repos/<repo>/releases/latest`, then the asset. HTTPS goes through **`curl`** (`curl.exe` ships with Windows 10/11; macOS and most Linux have it): `--proto =https --tlsv1.2`, 15 s connect timeout, no redirect to plain http.
1. **Check** at **every** start (`[update] last_check` keeps the time), unless `[update] auto_check=0` or `ARKEYAN_LAUNCHER_NO_UPDATE_CHECK`; and on demand in Settings > General > Check for updates. Offline: silent.
2. The tag (`vX.Y.Z`) is compared as semver with the built version (`LAUNCHER_VERSION`, the CMake cache variable the release build sets from the tag). Pre-releases and tags that are not versions are never offered.
3. A **banner** pushes the page down 56 px: "Update available: vX.Y.Z", **Update now**, **What's new** (the release's notes), **Later**.
4. **Update now**: the asset for this OS is downloaded next to the running program (`.skylauncher-update/`), its SHA-256 checked against the release's **`SHA256SUMS`** asset, then swapped in. **A release without `SHA256SUMS`, or a wrong hash, is refused and deleted.**
5. Then **Restart now**.

| OS | Asset | Swap |
|---|---|---|
| Windows | `ArkeyanLauncher.exe` | the running exe is renamed `<its name>.old`, the new one moved in, the old deleted at the next start |
| macOS | `ArkeyanLauncher-macOS.zip` (the `.app`) | replaced if its folder is writable (`.old` kept until the next start); otherwise `ArkeyanLauncher-macOS.dmg` is downloaded, verified and opened |
| Linux | `ArkeyanLauncher-x86_64.AppImage` | the AppImage (`$APPIMAGE`) is replaced the same way; not an AppImage: the release page opens |
If the second move fails the first is undone (`ReplaceInPlace`); a copy that is not installed (a build folder) opens the release page. `ARKEYAN_LAUNCHER_UPDATE_URL` points at a fake `latest.json` (tests; `file://` works).

## The game kit as a release asset
`[update] kit_repo=owner/name` (default `Arkeyan-Launcher`). **First install**: with no kit, INSTALL downloads the release tagged `v<launcher version>`, else the latest; the zip is verified against that release's `SHA256SUMS` (a mismatch or missing line refuses it), unpacked into `kit/<release tag>/`. **Game updates** (2026-10-27, Arkeyan Launcher 0.4.3): each game has its own version (`version=` in `games/*/<id>/game.txt`: SSA 0.9.0, Giants 0.8.0, Swap Force 0.4.0; 1.0 = the game at 100 %, each fix bumps the last number), carried by the kit (`kit.txt` `game_version.<id>`) and said by one hidden line of the release's notes, `<!-- games: ssa=0.9.1 giants=0.8.1 -->` ([kit_contract.md](kit_contract.md)). A game whose version there is higher than the built one shows **UPDATE** (with its download and time) in place of PLAY and a small link **Play without updating**; one click fetches the kit of the release the notes belong to if needed and rebuilds the game (incremental). **No tools are ever downloaded in the background** (the old sidebar "Downloading tools" line is gone); the launcher's own update stays offered at start.

## Releasing
1. Bump `LAUNCHER_VERSION` in `CMakeLists.txt`, commit.
2. Tag `vX.Y.Z`, **push the tag** and check it out: **only a pushed tag matching the version publishes**.
3. In the launcher, on a Mac with Docker: `tools/release_local.sh vX.Y.Z --kits <this checkout>`. It runs every check
   of the launcher's `tools/ci/run.sh` with that version, builds `ArkeyanLauncher.exe`, `ArkeyanLauncher-x86_64.AppImage`,
   `ArkeyanLauncher-macOS.dmg`, `ArkeyanLauncher-macOS.zip` and **`SHA256SUMS`** (`sha256sum` format, one line per
   asset), refuses a file holding the home folder's path, and makes the **draft**. `--kits` then runs this repo's
   `tools/ci/kits_local.sh --attach vX.Y.Z` (below).
4. Kits built some other way: build in this repo
   (`tools/make_kit.sh windows macos linux`, [../../tools/arkeyan-builder.md](../../tools/arkeyan-builder.md)), then
   in Arkeyan Launcher run `tools/release_kit.sh vX.Y.Z skylanders-kit-windows-x64.zip skylanders-kit-macos-arm64.zip skylanders-kit-linux-x64.zip`
   (needs `gh`). The launcher helper uploads only the canonical names, merges kit checksums into `SHA256SUMS`,
   and replaces the hidden `<!-- games: ... -->` line using the kits' matching game versions; `DRY_RUN=1` prints
   the notes and upload list without changes. **A game fix**: bump its `version=` first. Format-2 candidates remain
   subject to the [parity gate](kits_without_disc.md#parity-gate-the-owners-requirement-2026-11-12) and launcher
   contract integration; a successful candidate build alone is not release acceptance.
**The kit follows the launcher** (Arkeyan Launcher 0.4.1; its `docs/updates.md`): a launcher never builds with a kit from an older release than its own (before INSTALL or UPDATE, never in the background, it fetches the kit of `v<its version>` or the one the games line names, `[update] kit_fetched` remembers it), and never runs Arkeyan-Builder on a disc its kit's `games=` lacks (the right kit is fetched first); a kit next to the launcher that is older than a downloaded one, or cannot build the game while the downloaded one can, is not used; the player's own (`ARKEYAN_LAUNCHER_KIT`, `[launcher] kit=`) is never replaced. Cause (2026-10-26, a Windows PC): 0.4.0 updated itself, the 0.3.1 kit next to it stayed, and its Arkeyan-Builder 0.1.0 refused the Giants disc with "is it Spyro's Adventure?". So **every launcher release must carry the kit of the same tag** (`tools/release_kit.sh`), even when the kit did not change.
A kit-only update is a new release the same way. Kit names must be exactly the ones of [kit_contract.md](kit_contract.md) ("The release assets"): the new name only.

## Swap Force release checklist
Arkeyan Launcher plays Swap Force (`Skylanders Swap Force`) since the launcher that lists it; a launcher release with it must carry a kit whose `games=` lists `swapforce`.
1. Build the kits with Swap Force: `KIT_GAMES="ssa giants swapforce" tools/make_kit.sh windows macos linux`; check `kit.txt` says `games=ssa,giants,swapforce` ([kit_contract.md](kit_contract.md)). The default `KIT_GAMES` of `make_kit.sh` stays `ssa giants` until the user decides.
2. `ARKEYAN_LAUNCHER_TEST_GIANTS_ISO=<giants iso> ARKEYAN_LAUNCHER_TEST_SWAPFORCE_ISO=<swap force iso> ArkeyanLauncherTest <spyro iso> <scratch>` passes (each disc accepted by its own game, refused by the others, pictures and portraits read into `SwapForce/`).
3. `tools/test_all.sh` passes with `SWAPFORCE_ISO` set; then `tools/release_kit.sh` as above, with the kit of the same tag.

## Local builds (no hosted CI since 2026-11-15)
**Checks** (`tools/ci/run.sh`, here and in the launcher, [testing.md](../../getting-started/testing.md#checks-toolscirunsh)): the
format, the tests on macOS natively, and in Docker on Linux, with sanitizers and on Windows under Wine (the launcher
runs its Linux checks on the host's architecture; the workshop's need amd64 for the x86_64 dxc). The
launcher's Windows build uses clang-cl and lld-link with the CRT and SDK fetched by `xwin`, in an image built locally and
never pushed (Microsoft's licence covers building, not redistributing them).

**Player kits** (`tools/ci/kits_local.sh [--attach vX.Y.Z] [--serial] [macos] [linux] [windows] [android]`, an Apple
Silicon Mac; the Windows kit alone also off a Mac, below): the four kits with `KIT_LAYOUT_RECORD=1` (public headers, no
disc), `KIT_DEPS=/tmp/kit-deps` (the same path in Docker), macOS natively, Windows cross-built with the Mac-hosted llvm-mingw, Linux in its image, built for the Docker
host's architecture (arm64 on the Mac: zig cross-compiles the x86-64 kit natively, about 9 minutes cold alone against 38
in the former amd64 image under emulation, with the same `files.sha256` but for the configure line FFmpeg keeps,
`--arch=x86_64`), Android in its own image (`tools/android/build.sh toolchain tools shaders kit`, [android.md](android.md):
its toolchain is cached in `ANDROID_DEPS`, which the first run builds for hours; the kit takes `LAUNCHER_TAG` for its
`version=`). The launcher's release builds its APK from this checkout's Android kit and toolchain. `tools/make_kit.sh
prepare` first applies the submodule patches, emits the public headers and unpacks the FFmpeg source, which the
platforms share; the four then build at the same time (`JOBS` each, one log each in `.scratch/kits/`), and the first
failure stops the others. `--serial` builds them one after the other (100 to 166 minutes cold, before the six
runtimes shared one tree). Each platform builds its six runtimes in one tree, one game after the other
(`tools/make_kit.sh`, `build_runtime`): only the files that depend on the game compile again, so a cold run of the
three side by side, with the Linux image native to the Mac, took 7 minutes for macOS, 8 for Windows and 8 for Linux, 9 in all (13, 16 and 45 with the runtimes built per game and the Linux image emulated).
Compiles go through ccache (`KIT_CCACHE=1`, `KIT_CCACHE_DIR`, default `$KIT_DEPS/ccache`, mounted in the Linux image;
`KIT_CCACHE=0` builds cold). Its key holds every flag, the checkout's `-ffile-prefix-map` among them, and the
compiler's `--version` (`zig version` on Linux): only a checkout at the same path reuses the cache, so build each
release's kits in a fresh clone at one fixed path, with `KIT_CCACHE_DIR` outside it. A macOS kit built warm has the same
`files.sha256` as one built cold (Windows and Linux not checked warm yet). Each kit
passes `tools/ci/check_kit.sh`: the ZIP's inventory and format-2 ABI metadata, re-extract, scan with
`tools/kit_scan.sh` (`files.sha256` included), executable modes, Mac signatures and rpaths. `--attach` then runs
`tools/ci/kits.py publish` with the local `gh` login: it needs an existing draft holding the launcher's files and
`SHA256SUMS`, checks the four ZIPs and their matching game versions (the Android kit has no Racing, Battlegrounds or Lost Islands yet), uploads them, merges the kit lines into
`SHA256SUMS`, replaces the hidden games line, downloads and verifies what it uploaded, and leaves the draft
unpublished. A different existing kit or a published release is refused; matching kit assets permit a retry. Format-2
candidates still need the [parity gate](kits_without_disc.md#parity-gate-the-owners-requirement-2026-11-12)
([step 6](kits_without_disc.md#step-6-candidate-kit-builds)).

**The Windows kit off a Mac** (any amd64 machine with Docker: Linux, or a Windows PC): the same script in the Linux kit
image, with the llvm-mingw built for Linux, from a clone (a git worktree's `.git` names its main checkout by a path of
the host, which the container cannot read):

```sh
docker build -q --platform linux/amd64 -t arkeyan-kit-linux-amd64 -f tools/linux/kit.Dockerfile tools/linux
docker run --rm --init --platform linux/amd64 --user "$(id -u):$(id -g)" -v "$PWD:/src" -w /src \
    -e KIT_SCAN_USER="$(id -un)" arkeyan-kit-linux-amd64 tools/ci/kits_local.sh windows
```

From Git Bash on Windows, put `MSYS_NO_PATHCONV=1` before `docker` and use `$(pwd -W)` for `$PWD`. The
submodules need LF line endings, as `tools/repos.py setup` clones them (a clone made before 0.10.4 may have CRLF):
`cmake/patches.cmake` cannot apply the patches to CRLF files. For a release kit, mount the local word list too
(`-v <list>:/kit_scan_words.txt:ro -e KIT_SCAN_WORDS=/kit_scan_words.txt`). The image has no `gh`: `--attach` stays on
the Mac.

## Releases so far
0.1.x (CI only); **v0.2.0** (2026-10-24, the first tag release; re-released after the history rewrites of that day:
[../release.md](../release.md)); **v0.3.0** (2026-10-25: INSTALL downloads the kit; collection bugs S-01/S-02/S-03/S-15
fixed, issue #9); **v0.3.1** (2026-10-25, latest: the Linux kit, the Windows portal fix, one `Skylanders` data folder);
**0.4.0** in progress on `main` (with the 0.5.0 multi-game kits). Version rule (issue #7, decided): bump, tag, push the
tag; the CI version comes from the tag.
