# Documentation index

> **Purpose:** the public documentation, its subject indexes, page headers and tags, and retired-path mappings · **Status:** current (2026-11-12) · **Tags:** none

## The tree

```
README.md         the project: what, why, status of each game, quick start
docs/             getting-started, architecture, runtime, engines, tools, release, porting
games/<repository>/<id>/  one game: code, config, docs/ pages for status, boot, research and game-specific systems
engines/alchemy/  one engine's hooks (docs in docs/engines/alchemy/)
```

## Conventions: one page per subject, one header, eight tags

- **One page per subject.** Add to the canonical page (this index says which); never open a second page for a subject
  that has one. A moved or merged page gets a row in the old-path table of [old_paths.md](old_paths.md) (`python3 -I tools/docs_move.py <old> <new>`
  moves a page and rewrites every reference to it).
- **Every page** (`docs/`, `games/*/*/docs/`) starts with its title and this one line, checked by `tools/check_docs.py`:

  `> **Purpose:** <the question it answers> · **Status:** current (<date>) | design (not built yet) | archive (history, not maintained) · **Tags:** <tags or none>`
- **An area README** (e.g. `docs/runtime/gpu/`, `docs/engines/lux/`, `docs/release/launcher/`) has the same sections: What it is,
  Where the code is, How to test it, Gotchas, Pages.
- **Tags**, the only ones (`tools/check_docs.py` refuses other spellings):

  | Tag | Means |
  |---|---|
  | **[Xbox]** | console, kernel or hardware facts, and host facts, true for every game |
  | **[XDK]** | the Xbox development kit's libraries linked into the titles (D3D9LTCG, XAudio2, XMA, XAM by XDK build) |
  | **[Lux]** / **[Alchemy]** | an engine (SSA is Lux; Giants is Alchemy) |
  | **[SSA]** / **[Giants]** / **[SwapForce]** | one game's binary: addresses, data, behaviour |
  | **[V]** / **[?]** | verified (a run, a test, the disassembly) / a lead (inferred, not proved) |

  Evidence goes after the tag, in parentheses: `[V] (perf2 run)`, `[?] (one public source)`.

## The areas (one line each; every page of an area is listed in that area's README)

| Area | Answers |
|---|---|
| [getting-started/](getting-started/README.md) | How to build, run, configure and test the games ([platforms/](getting-started/platforms/README.md): what runs where) |
| [architecture/](architecture/README.md) | How the code is organised (runtime, engines, games) |
| [runtime/](runtime/README.md) | What replaces the Xbox 360: [xbox360/](runtime/xbox360/README.md) console, [gpu/](runtime/gpu/README.md) graphics, [host/](runtime/host/README.md) portal, figures, collection |
| [runtime/host/game_music.md](runtime/host/game_music.md) | Each game’s disc theme, decoding and launcher cache |
| [engines/](engines/README.md) | Which engine each game runs on: [lux/](engines/lux/README.md), [alchemy/](engines/alchemy/README.md) |
| [tools/](tools/README.md) | The tools that turn a disc into a port ([toolchain/](tools/toolchain/README.md)), build it and ship the kit |
| [release/](release/README.md) | Shipping: the kit, Arkeyan Launcher ([launcher/](release/launcher/README.md)), licences, identity, hygiene |
| [releases/v0.9.5.md](releases/v0.9.5.md) | What 0.9.5 changes for players |
| [releases/v0.9.6.md](releases/v0.9.6.md) | What 0.9.6 changes for players |
| [porting/](porting/README.md) | How to port a game and what porting SSA and Giants taught ([game_template/](porting/game_template/README.md)); [perfect_port.md](porting/perfect_port.md) (every fix before a game is perfect); [perf_audit_090.md](porting/perf_audit_090.md) (where the time goes after 0.9.0); per-game research is indexed below |
| [status/STATUS.md](status/STATUS.md), [COVERAGE.md](status/COVERAGE.md) | Every game's catalogue (levels, challenges, arenas, modes, credits, figures) and how its automatic run went; what is not covered, and why |
| [CONVENTIONS.md](CONVENTIONS.md) | The rules for our own code: format, naming, placement, memory, errors, tests, commits |
| [old_paths.md](old_paths.md) | Where retired public pages were moved or merged |
| [naming.md](naming.md) | Current product names, their history and compatibility identifiers |

## Per game: `games/<repository>/<id>/docs/`

The same pages for every game ([template](porting/game_template/README.md)); `status.md` is the current state.

| Game | Pages |
|---|---|
| SSA | [status](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/status.md), [100](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/100.md), [boot](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/boot.md), [parity](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/parity.md), [playtest](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/playtest.md), [research](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/research.md), [shaders](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/shaders.md), [art](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/art.md) |
| Giants | [status](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/status.md), [100](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/100.md), [boot](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/boot.md), [parity](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/parity.md), [playtest](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/playtest.md), [research](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/research.md), [shaders](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/shaders.md), [art](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/art.md) |
| Swap Force | [status](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/status.md), [100](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/100.md), [boot](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/boot.md), [parity](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/parity.md), [playtest](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/playtest.md), [research](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/research.md), [shaders](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/shaders.md), [art](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/art.md) |
| Trap Team | [status](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/status.md), [100](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/100.md), [010](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/010.md), [boot](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/boot.md), [research](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/research.md), [shaders](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/shaders.md), [glyphs](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/glyphs.md), [art](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/art.md), [toybox](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/toybox.md), [complete_save](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/complete_save.md), [players](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam/docs/players.md) |
| SuperChargers | [status](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/status.md), [boot](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/boot.md), [research](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/research.md), [shaders](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/shaders.md), [art](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/art.md), [toybox](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/toybox.md), [complete save](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers/docs/complete_save.md) |
| Imaginators | [status](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/status.md), [boot](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/boot.md), [research](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/research.md), [art](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/art.md), [toybox](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/toybox.md), [complete save](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators/docs/complete_save.md) |
| SuperChargers Racing (Wii) | [status](https://github.com/arkeyan-forge/racing/blob/main/racing/docs/status.md) |
| SuperChargers (Wii U) | [status](https://github.com/arkeyan-forge/superchargers/blob/main/superchargers_wiiu/docs/status.md) |
| SSA (Wii U) | [status](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa_wiiu/docs/status.md) |
| Imaginators (Wii U) | [status](https://github.com/arkeyan-forge/imaginators/blob/main/imaginators_wiiu/docs/status.md) |
| Swap Force (Wii U) | [status](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce_wiiu/docs/status.md) |
| Trap Team (Wii U) | [status](https://github.com/arkeyan-forge/trap-team/blob/main/trapteam_wiiu/docs/status.md) |

Port records: [SSA](https://github.com/arkeyan-forge/spyros-adventure/blob/main/ssa/docs/history.md), [Giants](https://github.com/arkeyan-forge/giants/blob/main/giants/docs/history.md),
[Swap Force](https://github.com/arkeyan-forge/swap-force/blob/main/swapforce/docs/history.md).
