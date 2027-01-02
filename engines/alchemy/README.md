# engines/alchemy/: the Alchemy engine's hooks (Giants, Swap Force)

> **Purpose:** what code is in this folder and where its documentation is · **Status:** current (2026-10-28) · **Tags:** [Alchemy] [Giants] [SwapForce]

Part of the [Arkeyan forge](https://github.com/arkeyan-forge/forge), which builds, tests and releases it: this repository does
not build by itself. It is the forge's `engines/alchemy/`. Issues, docs and how to send a change are there
([repositories](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/repositories.md)). It holds no game data.

Hooks that belong to the Alchemy engine (class **b**, [docs/architecture/hooks.md](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/hooks.md)).
Compiled into the runtime when `ARKEYAN_GAME=giants` or `swapforce`; the addresses come from `games/*/<id>/addresses.h`. Any `*.cpp` in
this folder is compiled automatically. Put a hook here when it is about Alchemy's own behaviour (its heap, its scene or
movie code) and would be the same in the next Alchemy game; Xbox and XDK hooks (D3D, XMA, Bink) stay in `runtime/`.

| File | What |
|---|---|
| `lzma.cpp` | `LzmaDec_DecodeReal`: the LZMA SDK's decoder loop (every archive chunk) as host code, on the guest's own decoder state; `ARKEYAN_HOST_LZMA=0`, `ARKEYAN_LZMA_CHECK=1` ([lzma.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/lzma.md)) |
| `zone.cpp` | `ARKEYAN_LEVEL` for Swap Force (`Zone_IndexByName`) |
| `ultrawide.cpp` | `Ultrawide_SceneWidth`, `_SceneHeight`, `_SceneTargets`, `_ScenePasses`: the 3D scene's size for ultrawide, kept under the EDRAM budget (the camera's aspect is in `games/giants/giants/adapter.cpp`) |
| `prompt_text.cpp` | `String_Intern`, `Font_CharMetrics`: a press-Start prompt ("PRESS START", "Appuie sur Start", "Druk op Start"...: `prompt_text.h`, tested by `tests/prompt_text_test.cpp`, `ArkeyanPromptTextTest`) shows the Start button's picture of the device in use, for Swap Force, SuperChargers and Imaginators (each game's art.md, "Button pictures") |
| `language.cpp` | `Console_Language`, `Language_Get`, `Language_Find`, `Language_SoundPak`, `Movie_LanguageIndex` [SwapForce] [SuperChargers]: voices in another language than the text, on the languages of the disc in use, and Dutch text (tested per edition by `tests/language_test.cpp`, `ArkeyanAlchemyLanguageTest_<game>`; [boot.md](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/boot.md), "Text and voice language") |
| `heap_guard.cpp` | `TlsfAddPool`, `TlsfMalloc`, `TlsfMemalign`, `TlsfFree` [SuperChargers]: a free of a block from before its pool was made again (the level heap is remade at each zone start; the menus' last object released after it) is dropped, not merged into the new pool (`live_blocks.h`, tested by `tests/live_blocks_test.cpp`, `ArkeyanLiveBlocksTest`; [status.md](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/status.md), the race start) |
| `owner_id.cpp` | `Owner_Fetch`, `Options_MostRecentSlot` [SuperChargers]: the player's offline owner id fetched again once the options save is loaded, so it is the save's and not a new one each session (Arkeyan Launcher issue #28; [figures.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/figures.md) "Owner") |
| `shared_toys.cpp` | The shared collection [SwapForce] [SuperChargers] [Imaginators]: the figures played in any game marked collected when the game loads its collection (`toy_trackers.h`, tested by `tests/toy_trackers_test.cpp`, `ArkeyanToyTrackersTest`; [collection.md](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/host/collection.md) "Shared collection") |
| `nightmare.cpp` | `NightmareUnlocked` (Swap Force, Imaginators) and `ScriptVariable_Get` (Trap Team: the menu's script variable, `nightmare_gate.h`, tested by `tests/nightmare_gate_test.cpp`, `ArkeyanNightmareGateTest`): "Nightmare from the start" (`[<game>] nightmare_from_start`, the adapter's `AlchemySetNightmareFromStart`; [Swap Force history](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/history.md), "Nightmare difficulty"; [Trap Team status](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/status.md), "Nightmare") |
| `dialogue_skip.cpp` | `Sound_Play`, `Sound_Stop`, `ScriptValue_Set` [TrapTeam]: Y skips one spoken line of a cutscene the game keeps unskippable, the cutscene then plays fast to its next line (`dialogue_skip.h`, tested by `tests/dialogue_skip_test.cpp`, `ArkeyanAlchemyDialogueSkipTest`; [dialogue_skip.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/dialogue_skip.md)) |
| `cutscene_skip.cpp` | `CutsceneSkipAllowed` [SwapForce]: Y ends a cutscene seen for the first time, as the game lets it on a replay ([dialogue_skip.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/dialogue_skip.md), "Swap Force") |
| `wiiu/` | the hooks the Wii U games share (Swap Force, SuperChargers, Imaginators, Spyro's Adventure, Trap Team), compiled into their programs only: the engine's frames and pictures, `ARKEYAN_LEVEL`, the movies' skip, the awards; `wiiu/nova/`: those Swap Force, SuperChargers and Imaginators alone share ([docs/runtime/wiiu/](https://github.com/arkeyan-forge/forge/blob/main/docs/runtime/wiiu/README.md)) |

Documentation: [docs/engines/alchemy/README.md](https://github.com/arkeyan-forge/forge/blob/main/docs/engines/alchemy/README.md) (the engine, the formats, the
gotchas).
