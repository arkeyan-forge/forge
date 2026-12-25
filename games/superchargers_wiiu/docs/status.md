# Skylanders SuperChargers, Wii U edition (superchargers_wiiu)

> **Purpose:** which files the Wii U edition needs, how far the port is, and what is next · **Status:** current (2026-12-25) · **Tags:** [Alchemy] [SuperChargers] [V] [?]

## The files
| | |
|---|---|
| Game | the player's decrypted title `00050000101BFC00` (Europe), a folder with `code/`, `content/` and `meta/` |
| Update | the decrypted title `0005000E101BFC00`, version 97; the game plays with it or without it |
| Executable | `code/nova-cafe-fin.rpx`, one in each (SHA-256 of both in `game.txt`), with its symbols |
| Engine | Alchemy, as the Xbox 360 edition ([games/superchargers/](../../superchargers/README.md)); compiled by Green Hills, with its class tables readable |

## Game and update
Every hook exists in both executables and is the same function. What the update moves (fields of `CMagicMoment`, `CGuiManager`, `CPortalStatus`) is read from
the engine's class tables ([README](../README.md#one-set-of-hooks-for-the-game-and-its-update)). The update opens `archives/update.pak` first. Its saves cannot be read without it (slot version
0x4A against 0x49); it reads the base game's.

## Status
| Step | Result |
|---|---|
| Without the update | a new game, `fmv01`, the tunnel in a vehicle, then `intro1` on foot with a figure; the save is written [V] |
| With the update | the same, after its licence and chat questions [V] |
| 60 FPS | `[superchargers_wiiu.video] fps_limit=60`: 58 to 60 FPS in the menus and in `intro1`. The game measures its frames, so its speed does not change: a jump is as high (127 against 131) and as long, a second of walking goes as far (242 against 237, 328 against 329), a movie lasts as long [V] |
