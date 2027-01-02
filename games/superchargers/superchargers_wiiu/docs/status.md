# Skylanders SuperChargers, Wii U edition (superchargers_wiiu)

> **Purpose:** which files the Wii U edition needs, how far the port is, what was not reached · **Status:** current (2026-12-25) · **Tags:** [Alchemy] [SuperChargers] [V] [?]

## At a glance

- **Played on:** Windows; macOS (Apple M1 Pro) and Linux (software GPU) up to `intro1`. Scripted runs with an emulated portal, no player yet.
- **Known limits:** Every chapter and every race opens; what follows their end was seen with the end forced, none was played from start to finish. Online races do not connect.

## The files
| | |
|---|---|
| Game | the player's decrypted title `00050000101BFC00` (Europe), a folder with `code/`, `content/` and `meta/`, or a `.wua` |
| Update | the decrypted title `0005000E101BFC00`, version 97; the game plays with it or without it |
| Executable | `code/nova-cafe-fin.rpx`, one in each (SHA-256 of both in `game.txt`), with its symbols |
| Engine | Alchemy, as the Xbox 360 edition ([games/superchargers/superchargers/](../../superchargers/README.md)); compiled by Green Hills, with its class tables readable |

## Game and update
Every hook exists in both executables and is the same function. What the update moves (fields of `CMagicMoment`, `CGuiManager`, `CPortalStatus`)
is read from the engine's class tables ([README](../README.md#one-set-of-hooks-for-the-game-and-its-update)). The update opens
`archives/update.pak` first. Its saves cannot be read without it (slot version 0x4A against 0x49); it reads the base game's.

## What works
| What | Without the update | With the update |
|---|---|---|
| New game: `fmv01`, the tunnel in a vehicle, `intro1` on foot with a figure, the save | [V] | [V], after its licence and chat questions |
| Continue a save | [V] | [V], the base game's too |
| macOS, installed by the kit: `intro1` on foot, scale 2, 30 FPS | not tried | [V] |
| Linux, installed by the kit: `intro1` on foot, the same picture | not tried | [V] |
| Linux, installed from a `.wua` with both titles, by the kit's builder and by the launcher: `intro1` on foot; the game's and the update's archives apart give the same program | not possible | [V] |
| The player's owner id, the same at the next start | [V] | [V] |
| 60 FPS (`[superchargers_wiiu.video] fps_limit=60`, 30 by default) | not measured | 55 to 60 FPS in the menus, the tunnel, `intro1` and the Academy; the speed does not change: a jump is as high (127 against 131), a second of walking goes as far (242 against 237, 328 against 329), a movie lasts as long [V] |
| `language=`, `voice_language=` | French texts with German voices [V] | not tried |
| `skip_intro_movies=1`: the title after 5 s instead of 22 | [V] | [V] |
| The top button ends a story movie | [V] | not tried |
| 21:9: more of the world, the interface centred, the fades over the whole width | the Academy [V] | the Academy [V] |
| Racing, one player: Chompy Garden, part of the first lap of three | not tried | [V] |
| Racing: the 12 tracks (land, sky, sea), eight racers up to the start | not tried | [V] |
| Racing: Chompy Garden, one lap driven by the game's own autopilot, to the results | not tried | [V] |
| Racing, two players in split screen: the same | [V] | the game does not offer it from the title (below) |
| The frame rate changed from the F3 menu, during the run | not tried | 30 to 60 at the title, kept in the settings [V] |
| The F3 menu, row by row at the title: each change in the log and in the settings file, the 10 s performance log, the problem report, Quit | not tried | [V] |
| Its Performance row and Shift+F3 (the debug screen: Compact, Full, the graphs, the threads) | not tried | drawn over the game, kept in the settings [V] |
| [Texture packs](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/gpu/texture_packs.md): dumped, then replaced by pictures twice the size | not tried | the title [V] |
| Achievements: the console has none, but the game completes the Xbox 360's as awards of its own, with their numbers (`engines/alchemy/wiiu/nova/achievements.cpp`): recorded, shown in a banner and in the F3 menu | not tried | two awards completed in memory at the title, unlocked by the game's own check [V] |
| Button pictures on the title's two books: the player's device | not tried | the keyboard's [V] |
| The prompts that float in the levels, which are models (`nova/prompts.cpp`): A, B, X, Y, ZL and R as the player's device has them, called up over the figure in `intro1`; the one beside a character of the Academy | an Xbox pad's in `intro1` [V] | the keyboard's, a PlayStation pad's, an Xbox pad's, changed while shown [V] |
| Cheats | not tried | invincible: the health stays full in a fight that takes it from 210 to 93 without it [V]; Revive: a Skylander beaten, taken off and put back fights again with its full health [V]; gold: 3 coins give 6 at ×2 and 33 at ×10 [V]; XP and gates not tried |

The title offers Racing once a save is past the Academy. The update replaces its menus: without it, a page asks for one
player, two players or online; with it the race's mode comes first, and the race is for the players already in the
game. That is the update's own choice, not an answer of the host's: its `CInputManager::shouldOpenJoinMenu` lost the
exception the base game makes for the racing menus and lets a second player join only where the Magic Moment is
allowed, which the title's zone forbids (`CMagicMoment::prepareForNewZone`), and nothing in it opens the player page
(`AP_MenuSelection_Player`) any more. In a story level the second player joins as before [V]; the Academy's own way to
the races (script `AP_HUB_PanderHack`) was not reached, so a two-player race with the update was never seen. "Online
Race" answers that the network failed and goes back to the menu. The races above were reached with a save's chapter
number changed in memory, as no save past the Academy was at hand.

## The zones
`ARKEYAN_LEVEL=<zone>` from a save at `intro1`, with the update, 30 to 60 s in each with Fiesta on foot (2026-12-25): no crash, no hang.
Without the update, `quest2` and `quest3` were not opened; the others were, 30 FPS in both. A chapter is a checkpoint of the story: the numbers are the game's own
(`CCheckpoint._chapterNumber`, 1 to 52).

| Zone | Chapters | Result |
|---|---|---|
| `intro1` | 1-4 | on foot, one and two players; a hero's jumps and walks measured [V] |
| `academy` | 5, 10, 15... | the hub; Grizzo's talk [V] |
| `sky1` | 6-9 | Mayu's talk, the arrival in the vehicle, on foot [V] |
| `sky2` | 11-14 | on foot [V] |
| `sky3` | 16-19 | the first talk, the arrival [V] |
| `quest1` | 21 | on foot, the first objective [V] |
| `mag1` | 23 | The Spell Punk Library: on foot, the first book's question [V] |
| `nat1` | 25-27 | the opening scene, the arrival [V] |
| `nat2` | 29-32 | Fowl Play: on foot [V] |
| `nat3` | 34-37 | The Last Resort: on foot, a fight; the hero was beaten and the Toy Box asked for another [V] |
| `quest3` | 39 | the first talk [V] |
| `dark1` | 41-43 | Whispering Wilds: on foot [V] |
| `quest2` | 45 | Highway Robbery: Flynn's talk, on foot [V] |
| `final1` | 47-50 | the arrival, the boat's flight, Flynn's talk [V] |
| `final2` | 51 | the last fight, in the vehicle [V] |

The end of a chapter, forced with the call its script makes (`completeLevel`): the results, the save and the way back to the
Academy, for the 14 zones with the update and `sky1` without [V]. A game saved after `intro1` goes on in the Academy [V].

The end of the story: `FMV11.bk2` is the last step of the story's last quest ("The End?"), played while the Academy loads,
then `credits.bk2`, once per save. Seen with the quest made active and the last boss killed by a call [V]; a zone opened with
`ARKEYAN_LEVEL` from an early save has no such quest, so no movie.

Ten minutes and about 30 loads in one run: 30 FPS throughout, the memory in use from 0.7 to 1.5 GB, still growing by about
9 MB a chapter at the end. Cause not looked for.

## Not a fault
- `FMV02`, the first story movie, breaks into white dashes and dots 42 to 48 s in: a bad transmission, drawn in the movie. The Xbox 360 edition's
  shows the same at the same moments [V].

## Not reached
- With the update: a two-player race.
- A chapter, a full race or a boss played by hand to its end; seven elemental zones (fire, water and air opened); the shops; Skystones; the cups; a trophy.
- A real portal, a real pad; Linux with a real GPU (3 FPS in `intro1` on a software one).
- The XP multiplier and the gates cheat.
- An achievement earned by playing; the prompts that float in the levels when they show the right stick (the game's picture, right for any pad).
- HD textures (`--hd-textures`, 12 255 doubled with the update, 12 204 without): played as far as the start of `intro1`,
  297 of 549 textures replaced, 30 FPS, 505 MB of video memory in place of 441 [V]; the rest of the game is untried with them.
