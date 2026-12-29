// The menus take the console's A (the right button) to accept and B (the bottom one) to go back, against every pad of a
// PC. The two actions change places in each controller's mapping; the button legend reads the mapping, so its pictures
// follow. In play the buttons stay where they are, which is where the Xbox 360 edition has them.
#include "wiiu/guest.h"

namespace
{
    // CController: the signal of each XBUTTON, a word each (getSignalFromButton__11CControllerCF7XBUTTON).
    constexpr uint32_t Signals = 0xC, Jump = 4, MenuAccept = 20, MenuBack = 21;
}

WIIU_ORIGINAL(setControllerMappings__13CInputManagerSFP11CController);
WIIU_HOOK(setControllerMappings__13CInputManagerSFP11CController)
{
    const uint32_t signals = ctx.r3.u32 + Signals;
    WIIU_CALL_ORIGINAL(setControllerMappings__13CInputManagerSFP11CController);
    const auto accept = g_memory.Read<uint32_t>(signals + MenuAccept * 4);
    const auto back = g_memory.Read<uint32_t>(signals + MenuBack * 4);
    // Only where the bottom button, which jumps, goes back: the GamePad and the Pro Controller.
    if (back != g_memory.Read<uint32_t>(signals + Jump * 4) || accept == back)
        return;
    g_memory.Write<uint32_t>(signals + MenuAccept * 4, back);
    g_memory.Write<uint32_t>(signals + MenuBack * 4, accept);
}
