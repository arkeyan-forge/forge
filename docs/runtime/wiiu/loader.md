# From an RPX to a running program

> **Purpose:** how is a Wii U executable translated, linked and started, with or without its update? · **Status:** current (2026-12-25) · **Tags:** none

An RPX is a 32-bit big-endian ELF: its sections are zlib streams, its imports are sections of their own (`.fimport_coreinit`...), it keeps all its
symbols and its relocations are already applied for the addresses it was linked at, imports aside.

## The link step
[`consoles/wiiu/loader/`](https://github.com/arkeyan-forge/runtime-wiiu/blob/main/loader/link.h) (`ArkeyanWiiuLink`, no guest header: the builder uses it too), command line `ArkeyanRpxLink <rpx> <hooks.txt> <out dir>`:

| Written | What |
|---|---|
| `linked.elf` | the code window (32 MB from 0x02000000) with every import bound, and one symbol a function |
| `recomp.toml`, `switches.toml` | [XenonRecomp's config](../../tools/toolchain/xenonrecomp.md): `espresso`, a fixed image size, the switches, `setjmp` and `longjmp` when the program has them |
| `ppc_wiiu_glue.cpp` | names to addresses: `wiiu_export_*` (weak: an unanswered import is logged once and returns 0), `wiiu_hook_*` / `wiiu_original_*` for `games/*/<id>/hooks.txt`, the tables behind `FindExport`, `SymbolAddress` and `DataImportAddress`, the executable's fingerprint |

- **Functions**: the symbols cover the whole code; a branch into the middle of a function from outside makes a second entry there.
- **Switches**: the compiler always emits `ctr = table + 4 * case; bctr` with the table, made of branches, right after. The table's address is the only
  one relocated into a function's middle, which is how they are all found. The last case may be its code instead of a branch.
- **Undefined weak symbols** are 0: the code tests them; a call to one becomes a `nop`.
- **Imports**: a function gets four bytes from 0x03E00000, sorted by library and name; the 4096 slots after them are `GuestAddressOf`'s, for
  functions the host hands to the game. A data import gets a zeroed page after the image's data.

## One host for every version
A game with its update and without it are two executables, two translations, and one set of prebuilt host objects. So nothing the host is compiled with
depends on the executable: `ppc_config.h` holds the same constants for both (the stub beside `consoles/wiiu/` too), the function table is at 0x60000000, and
the real sizes are read when the program starts. A name of `hooks.txt` that one version lacks is a line in the link step's output: its `SymbolAddress` is 0
and its hook is not called. In a version nobody tried, that stops the builder (`Translation::missing`), so such a game is never built with a hook left out;
a name written `?name` is one that only some versions have and does not count
([editions](../../tools/edition_finder.md#6-wii-u-another-region-or-version)).

**An executable without names** (Swap Force's): `hooks.txt` ends with one section an executable, `[<fingerprint>]` then `<name> <address>` lines, which
also give `setjmp` and `longjmp`. A function's address must be the start of one, or the name counts as missing. Another region or version has another
fingerprint, so none of its names are found and the builder stops.

## The start
`consoles/wiiu/main.cpp`: `<game folder or .wua> [<its update's>]` on the command line, or `iso` and `update` of the game's section of `launcher.ini`. It opens the
title (`runtime/disc/wiiu_title.h`), reads the executable `code/cos.xml` names, links it again (a second), refuses one whose fingerprint is not the glue's,
fills the function table, makes inaccessible what the console does not map, then opens the window and starts the first thread (coreinit). The game's own
`_Exit` ends the process. A closed window is told to the game first; it is stopped after 3 seconds, or 8 while a save is written.

## Finding a problem
- `[wiiu] unimplemented import <library>:<name>, from <function>`: nobody answers it.
- `[wiiu] a call to 0x..., which is not a function` and `[wiiu] assertion in <function>`: the game's own error paths, often after an import answered wrong.
- `ARKEYAN_WIIU_THREADS=<seconds>`: every guest thread, what it waits on and its call chain, that often.
- A crash prints the guest address and the calling thread's chain.
