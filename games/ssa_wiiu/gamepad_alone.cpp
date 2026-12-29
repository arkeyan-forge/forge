// The game asks at its start whether to play on the GamePad alone, and its settings ask again. The television then stays on
// and is painted black, so the window has to be told to show the GamePad's picture.
#include "wiiu/guest.h"
#include "wiiu/gx2/gx2.h"

namespace
{
    // tfbApplication's screens in use, set here every frame from the script variable "drc only play".
    constexpr uint32_t Screens = 0x70, GamePadAlone = 2;
}

WIIU_ORIGINAL(updateAlternateSurfaces__Q2_11tfbViewport19cafeGraphicsUpdaterFv);
WIIU_HOOK(updateAlternateSurfaces__Q2_11tfbViewport19cafeGraphicsUpdaterFv)
{
    static const uint32_t instance =
        wiiu::SymbolAddress("_instance__S__Q2_4Core48igTSingleton__tm__28_Q2_7tfbCore14tfbApplication");
    WIIU_CALL_ORIGINAL(updateAlternateSurfaces__Q2_11tfbViewport19cafeGraphicsUpdaterFv);
    const uint32_t application = g_memory.Read<uint32_t>(instance);
    wiiu::gx2::PlayOnGamePad(application != 0 && g_memory.Read<uint32_t>(application + Screens) == GamePadAlone);
}
