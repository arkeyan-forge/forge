// The Xbox host's answers to the Toy Box library (host/toybox_host.h); the rest it defines in its own files.
#include "host/toybox_host.h"
#include "xbox360/d3d/ultrawide.h"

const char* ToyboxGameId() { return ARKEYAN_GAME_ID; }
bool ToyboxMoviePlaying() { return ultrawide::MoviePlaying(); }
bool ToyboxHasGameMenu() { return true; }
