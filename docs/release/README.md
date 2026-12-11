# Release

> **Purpose:** which page answers what about shipping: the kit, Arkeyan Launcher, licences, identity and hygiene? · **Status:** current (2026-10-26) · **Tags:** none

Index of the whole tree: [../README.md](../README.md). The runtime's own `--launcher` window is not here:
[../runtime/host/runtime_launcher.md](../runtime/host/runtime_launcher.md).

| Page | Answers |
|---|---|
| [release.md](release.md) | Decisions, identity, history rewrites, kit hygiene, the checklist before a tag. |
| [test_095_windows.md](test_095_windows.md) | 0.9.5 on a Windows PC with a Wii/PS3/PC portal: the owner's checklist and what to send back. |
| [test_096_pacing.md](test_096_pacing.md) | 0.9.6 frame pacing on a Windows PC at 144 Hz: the drop to 30 and VSync, the owner's checklist. |
| [test_096_xbox.md](test_096_xbox.md) | 0.9.6 with an Xbox portal (Trap Team's Xbox One one; an Xbox 360 one): the owner's checklist on macOS and Windows. |
| [licensing.md](licensing.md) | What may be distributed and under which obligations? |
| [launcher/README.md](launcher/README.md) | Arkeyan Launcher (the public launcher): its relation to this repo, who changes what, its code, `launcher.ini` keys. |
| [launcher/kit_contract.md](launcher/kit_contract.md) | **The kit contract**: assets, `kit.txt`, `config/<id>/game.txt`, Arkeyan-Builder's CLI and events, layout, licences. |
| [launcher/updates_release.md](launcher/updates_release.md) | The updater, the kit download, **the release steps**, the local builds. |
| [launcher/install_flow.md](launcher/install_flow.md) | Arkeyan Launcher's INSTALL: the progress card, resume, where things live, the fake kit. |
| [launcher/collection_toybox.md](launcher/collection_toybox.md) | Arkeyan Launcher's Collection page (links to the runtime's collection and Toy Box pages). |
| [launcher/support_portal_probe.md](launcher/support_portal_probe.md) | Logs, the crash dialog, "Report a problem", the portal card. |
| [windows_defender.md](windows_defender.md) | Why Defender may flag our Windows programs, what 0.9.6 changed, the signing options. |

## Components
Each launcher release carries `sbom.spdx.json` (listed in `SHA256SUMS`), written by `python3 -I tools/sbom.py
--launcher <launcher checkout> -o sbom.spdx.json`: the forge and launcher commits, every submodule commit and URL, the
SHA-256 of each `patches/*.patch`, the pinned downloads (`tools/pins.env`, FFmpeg) and the Docker base images (pinned by
digest in each `Dockerfile`). Test: `python3 -I tools/sbom_test.py`. A toolchain update changes `tools/pins.env` only;
`tools/arkeyan-builder/main.cpp` keeps its own copy, which the test checks.
