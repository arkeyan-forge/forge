#pragma once

// What a host gives the Toy Box library (ArkeyanToybox, docs/runtime/host/figures.md, "Code").
// Every host defines:
//   - the portal's functions of host/portal.h and LoadFigure (host/portal_backend.h) (the Xbox host: host/portal.cpp;
//     the Wii host: host/local_portal.cpp; both: host/portal_emulated.cpp);
//   - ToyboxGameId, below;
//   - the collection, the pictures and the disc: ArkeyanHostFiles (the Wii host links it; the Xbox host compiles them).
// The rest the Toy Box calls (online play, the F3 menu, the game's adapter, the video's extras) has offline defaults in
// ArkeyanToyboxHost (host/toybox_host/*.cpp): no session, no F3 page, a blank game adapter. The Xbox host
// defines all of it itself and does not link that library. Another host may define the functions of one of those
// files to replace its defaults: all of that file's functions, since the linker takes a file whole or not at all.

// The catalogue id of the running game ("ssa", "giants"): its figures, pictures and launcher link.
const char* ToyboxGameId();

// With a default (none playing): a movie plays, so the Toy Box does not open by itself over it.
bool ToyboxMoviePlaying();
// With a default (none): the host has the F3 menu's settings (host/gamemenu.h), so F3 opens its page.
bool ToyboxHasGameMenu();
