# Skylanders: Spyro's Adventure

The native port of each edition: the game's addresses, hooks, recompiler configuration, notes and tests.

| Edition | Folder | |
|---|---|---|
| Xbox 360 | [`ssa/`](ssa/README.md) | [status](ssa/docs/status.md) |
| Wii U | [`ssa_wiiu/`](ssa_wiiu/README.md) | [status](ssa_wiiu/docs/status.md) |
| 3DS | [`ssa_3ds/`](ssa_3ds/README.md) | |

`lux/` holds the hooks of the Lux engine, which only this game runs on.

Part of the [Arkeyan forge](https://github.com/arkeyan-forge/forge), which builds, tests and releases it: this repository does
not build by itself. It is the forge's `games/spyros-adventure/`. Issues, docs and how to send a change are there
([repositories](https://github.com/arkeyan-forge/forge/blob/main/docs/architecture/repositories.md)). It holds no game data.

MIT ([LICENSE](LICENSE)). *Skylanders* belongs to its owners; this project is not affiliated with them.
