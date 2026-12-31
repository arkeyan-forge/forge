// The bottom button accepts in the menus, the right one goes back, as in the later games (engines/alchemy/wiiu/nova/
// menu_buttons.cpp): here each button has up to three signals and their count, and the legend names the actions' buttons
// by itself.
#include "wiiu/guest.h"

namespace
{
    constexpr uint32_t Signals = 0x14, EntrySize = 16, Jump = 4, MenuAccept = 20, MenuBack = 21; // CController, XBUTTON
    constexpr uint32_t LegendAccept = 1, LegendBack = 2; // EButtonLegendButton
}

// (controller, "cafe-drc", "cafe-pro", ...)
WIIU_ORIGINAL(setMappings__11CControllerFPCc);
WIIU_HOOK(setMappings__11CControllerFPCc)
{
    const auto signal = [entries = ctx.r3.u32 + Signals](uint32_t button) { return entries + button * EntrySize; };
    WIIU_CALL_ORIGINAL(setMappings__11CControllerFPCc);
    const auto accept = g_memory.Read<uint32_t>(signal(MenuAccept));
    const auto back = g_memory.Read<uint32_t>(signal(MenuBack));
    // Only where the bottom button, which jumps, goes back: the GamePad and the Pro Controller.
    if (back != g_memory.Read<uint32_t>(signal(Jump)) || accept == back)
        return;
    g_memory.Write<uint32_t>(signal(MenuAccept), back);
    g_memory.Write<uint32_t>(signal(MenuBack), accept);
}

// (an action of the legend, the controller) -> the button whose picture it shows, in the legend and in "Press ... to begin"
WIIU_ORIGINAL(getXButtonFromButtonLegendButton__24CGuiBehaviorButtonLegendSF19EButtonLegendButton11EController);
WIIU_HOOK(getXButtonFromButtonLegendButton__24CGuiBehaviorButtonLegendSF19EButtonLegendButton11EController)
{
    if (ctx.r3.u32 == LegendAccept || ctx.r3.u32 == LegendBack)
        ctx.r3.u64 = LegendAccept + LegendBack - ctx.r3.u32;
    WIIU_CALL_ORIGINAL(
        getXButtonFromButtonLegendButton__24CGuiBehaviorButtonLegendSF19EButtonLegendButton11EController);
}
