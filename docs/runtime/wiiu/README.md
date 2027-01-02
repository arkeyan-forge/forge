# Wii U runtime: what a Wii U game needs from the host

> **Purpose:** what does the forge have for a Wii U game (SuperChargers, Imaginators, SSA, Trap Team), and where is each piece? · **Status:** current (2026-12-28) · **Tags:** none

A Wii U game's executable (RPX) imports the console's libraries by name. The link step writes the glue between those names and the host's functions
(`WIIU_EXPORT` in `consoles/wiiu/guest.h`), one folder of `consoles/wiiu/` for each area.

| Page | What |
|---|---|
| [loader.md](loader.md) | the executable: the link step, one host for every version, the start, finding a problem |
| [picture.md](picture.md) | GX2's draws, the shaders' translation, the textures |
| [sound.md](sound.md) | AX's voices, FMOD's and Bink's mix, the output |
| [system.md](system.md) | the threads, the files, the saves, the pads and the portal |
| [title_archive.md](title_archive.md) | the `.wua` archive: its layout, how it is read |
