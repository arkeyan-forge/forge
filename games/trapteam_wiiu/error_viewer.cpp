// The console's own error screen, a library the game loads at its start: a PC has none, so it is never on the screen. Its
// functions are pointers found in that library, left empty here, and the game calls them every frame.
#include "wiiu/guest.h"

WIIU_HOOK(GetStateErrorViewer__Q2_2nn7erreulaFv) { wiiu::Return(ctx, 0); } // not shown
WIIU_HOOK(IsAppearHomeNixSign__Q2_2nn7erreulaFv) { wiiu::Return(ctx, 0); }
WIIU_HOOK(Calc__Q2_2nn7erreulaFRCQ3_2nn7erreula14ControllerInfo) {}
WIIU_HOOK(DrawTV__Q2_2nn7erreulaFv) {}
WIIU_HOOK(DrawDRC__Q2_2nn7erreulaFv) {}
WIIU_HOOK(AppearErrorViewer__Q2_2nn7erreulaFRCQ3_2nn7erreula9AppearArg) {}
WIIU_HOOK(DisappearErrorViewer__Q2_2nn7erreulaFv) {}
WIIU_HOOK(AppearHomeNixSign__Q2_2nn7erreulaFRCQ3_2nn7erreula14HomeNixSignArg) {}
WIIU_HOOK(DisappearHomeNixSign__Q2_2nn7erreulaFv) {}
