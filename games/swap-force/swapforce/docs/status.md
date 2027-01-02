# Skylanders: Swap Force (swapforce)

> **Purpose:** which disc Swap Force needs, where the port stands, where to start, and the dated news of the port · **Status:** current (2026-11-29) · **Tags:** [Xbox] [XDK] [Alchemy] [SwapForce]

## At a glance

- **Played on:** macOS (the test suite, the owner); Windows (issue #26); Linux on a Steam Deck (issue #23).
- **Known limits:** A plain green picture after some minutes in Wildwoods (#84): fixed 2026-11-22, to confirm on players' machines; not every mode played.

(The source of the README's game table: `python3 -I tools/game_status.py` writes it from this section and `game.txt`.)

## Disc
| | |
|---|---|
| Release | 2013, Vicarious Visions (with Beenox); Redump "Skylanders - Swap Force (USA, Australia) (En,Fr)", 8738846720 bytes: the **reference disc** (decided 2026-10-26) |
| Title ID, media ID, version | `415608E9`, `22F1FB91`, `0x00000021` (base version the same; disc 1 of 1) |
| `default.xex` SHA-256 | `5d9a3bc3...` (full: `5d9a3bc3c2d85ed59684a9c5f94daf6bffcfdfedcef7650a866737edbf3f4ac3`), 18563072 bytes; the image is 0x014B0000 bytes at `0x82000000`, entry `0x82F422E8` |
| Engine | **Alchemy** (like Giants), XDK **2.0.21250** (Giants 21076, SSA 20500); D3D linked as **`D3D9`**, not `D3D9LTCG` |

The user's disc stays outside git (`private/discs/` or the path given on the command line); everything derived from it goes to
`private/swapforce/` (day 1: `private/swapforce/day1/`).

## Status
Swap Force is ported, merged and in the kit. It boots to the title and the tutorial and plays past the cutscenes; 1081 of
1081 shaders translate; the zone tour reaches 158 of 195 zones to the end (the 37 staging areas are black as expected),
with 0 faults. Every figure type works; the lava shimmer is fixed (polygon offset). The kit builds it (about 5 min).
The Nightmare difficulty is locked until beaten and can start unlocked (`nightmare_from_start`). The other Redump disc
(Europe, Es/It) runs with the same code. The dated entries, with the numbers: [history.md](history.md).
Feature by feature against SSA: [parity.md](parity.md); what is left: [100.md](100.md).

## Where to start
- The procedure: [the day-1 walkthrough](https://github.com/arkeyan-forge/forge/blob/main/docs/porting/day1.md); the engine:
  [docs/engines/alchemy/README.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/README.md); the previous Alchemy port:
  [games/giants/giants/docs/boot.md](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/boot.md).
- Day 1 again: `tools/day1.sh swapforce <disc .iso>`, then Giants' inventory
  ([sigmatch.md](https://github.com/arkeyan-forge/forge/blob/main/docs/tools/toolchain/sigmatch.md), "Giants' inventory").
- **Run it** [V]: `-DARKEYAN_GAME=swapforce`, `nice ninja -C build-swapforce -j4 ArkeyanRuntime`, then the isolation block of
  [testing.md](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/testing.md) with `"./build-swapforce/ArkeyanRuntime/Skylanders Swap Force"`,
  `ARKEYAN_SKIP_MOVIES=1 ARKEYAN_PORTAL=emulated ARKEYAN_PORTAL_PLACE=new:9` (Eruptor) and an A every 2 s from 14 to 50 s
  (`ARKEYAN_PRESS=a:14,a:16,...,a:50`): the tutorial plays at ~25 s on a quiet machine, ~45-60 s under a heavy load
  ([testing.md](https://github.com/arkeyan-forge/forge/blob/main/docs/getting-started/testing.md#swap-force-to-the-tutorial-in-25-60-s-swapforce)). Another
  level: `ARKEYAN_LEVEL=barrens/brn1` (a zone of `zoneinfos.pak`, [debugging.md](https://github.com/arkeyan-forge/forge/blob/main/docs/porting/debugging.md)).
- **Test it**: `SWAPFORCE_ISO=<disc> tools/test_all.sh --only swapforce` (build, unit tests, one 75 s run to the
  tutorial with the fault/stub, expected-point, fps, frame and audio checks; `--record` once on a good build).

## Open problems
- Not compared with a console yet: a `k_16_16_16_16_FLOAT` resolve nothing drew, a purple HUD panel in some frames,
  the portal's magic moment ([boot.md](boot.md), "Still open").
- **Player 2 with a swapper remains untested**; a Player 1 swapper is placed through the Toy Box in the scripted test (`tools/regress/swapper_toybox.sh`).
- **The 37 staging areas are black when started alone** [V]: they are pieces of their Swap Zone, not playable zones
  ([history.md](history.md), "Zone tour"). Nothing to fix.

## The light buffer read before it is written (2026-11-10) [V]
The tutorial's frame at 80 s (`ARKEYAN_DUMP_FRAME=80 ARKEYAN_DUMP_FLOATS=1`): the RGBA16F 2560x1440 target that the deferred
lighting `F0A0A5A4AB9A1935` reads is resolved without a draw or a clear in the frame, and on the Mac it holds NaN in red,
blue and alpha (every texel) and 0 in green. Trap Team's same pass clears it first (`[dump] clear target 0 fmt 10`). The
Mac's picture is right, so the lighting does not keep those values there, but what such a target held was undefined
in D3D12 and Vulkan: another GPU could read other bits [?]. `TargetFor` now clears newly created colour targets to
zero before their first use ([EDRAM model](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/edram_resolve_tiling.md)); reused targets retain
their contents. This removes the undefined initial read. It has not been compared in a game run and is not proof of
the reported green-screen cause ([issue #26](https://github.com/mflr0/Arkeyan-Launcher/issues/26)): that is a movie read that fails, retried since 2026-11-12 ([bink.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/lux/bink.md#movie-data-that-stops-arriving-issue-26)).

## The green picture after in-level events (2026-11-15) [?]
Launcher #125: in Wildwoods (`ww2`), after a pickup, coins, a broken object or a new figure, the whole picture turns
(0, 153, 0) and stays so while the game runs on, on D3D12 (NVIDIA) and Vulkan (AMD), at scale 1 and 2. No movie is
open and no read fails, so the #26 cause does not fit. The suspect: a bright effect writes a value its 7e3 or 16-bit
fixed-point target would have clamped, or a NaN, which the host's half-float target keeps and a buffer the game carries
from frame to frame then spreads. Colour exports are now stored as the console stores them
([shaders.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/shaders.md#colour-exports-stored-as-the-targets-format-2026-11-15)). Not
reproduced here: to confirm by the player, or by `ARKEYAN_DUMP_FLOATS` on a green frame.

**The game's own out-of-memory screen (2026-11-21, fixed 2026-11-22)** [V]: three players' `[stall]` reports (0.9.9 and
0.9.10b1, Windows and Linux, in `ww2` after the `TurboZones/WW2_Flyer` zone) present a texture of mean colour (0, 153, 0)
with no draw call, the render thread in `sub_82B15F58`: the handler a memory pool's allocate (`sub_82472370` and its
siblings) calls through the pointer at `0x83403E9C` when it has no room. It clears to `0xFF009900` and presents in a loop
that never exits; the pool's lock stays held, so the main thread waits for ever too. Reproduced on a Mac (a kit build,
`ww2`, about 4 minutes of play): the `[memory]` line ([debugging.md](https://github.com/arkeyan-forge/forge/blob/main/docs/porting/debugging.md)) named pool 10,
the 247 MB physical pool the game asks for at boot (write-combined, `MmAllocatePhysicalMemoryEx(0x0F700000, 0x20000404)`).
The level's data fills it to about 207 MB (186 MB from the archives' loader); the rest grew in play from one site,
`sub_825176C8` (called from `0x824DDD9C`): a render buffer's CPU copy, made only when `MmQueryAddressProtect` on the
buffer's memory lacks `PAGE_WRITECOMBINE` (`0x400`). The runtime answered `PAGE_READWRITE` for everything, so every
dynamic buffer got a copy: 12.8 MB in 596 blocks when the pool ran out. The kernel now answers the protection the memory
was allocated with (`kernel/address_protect.h`): no copy is made, the pool holds 200 MB with 18 MB free in `ww2`, and
its allocations drop from about 1800 to a few a second. The scene's size (1040x620 or 1280x720), the frame rate and
figure swaps did not change the pool's use.

## The mouse in the game's menus (2026-11-25) [V]
The pointer works in the game's own menus whatever the mouse switch says: the title, the main menu, the save slots, the
difficulty and the pause menu with its pages. Hover moves the focus, a click picks the item; the focus moves by d-pad
presses, as in Giants. The menus are Juice pages, read through the game's class metadata, so the code is the engine's
and no address is Swap Force's: [input.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/xbox360/input.md), "Juice menus". Test:
`tools/regress/swapforce_menu_mouse.sh <disc>`. Not tried: Arena Modes, the collection and upgrade pages, the shops.

## Online (2026-11-29) [SwapForce] [V]
Two players, each on their own computer, play one Swap Force game through Arkeyan Launcher's Online tab (version 0.6.0).
Online both players see the game's own Xbox 360 buttons and the title's "PRESS START" in words: the buttons are pictures
the game copies into its strings, so they are guest memory both computers must hold alike. Two instances on one Mac kept
every checkpoint equal in the tutorial while both played, at 30 and 60 FPS, on a slow network, through cuts, with one
computer slowed and with a PlayStation pad on one side: [netplay.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/netplay.md), "Swap Force, SuperChargers and Imaginators".
