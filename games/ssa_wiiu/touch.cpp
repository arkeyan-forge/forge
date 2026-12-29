// The GamePad's touch screen, which the game's menus answer to (Adapter::menuPointer: a click on the TV's picture is a touch
// there). The game reads the point as 4095ths of the screen from its bottom left corner; the host gives the picture's own
// pixels, 1280x720 from the top left one.
#include "wiiu/guest.h"

namespace
{
    // The device's signals, floats: touched or not, then the point, 0 to 1.
    constexpr uint32_t Touched = 0x154, X = 0x158, Y = 0x15C;
    constexpr float Range = 4095;
}

// (device, signals)
WIIU_ORIGINAL(updateVPAD__Q2_7Display13igInputDeviceFPf);
WIIU_HOOK(updateVPAD__Q2_7Display13igInputDeviceFPf)
{
    const uint32_t signals = ctx.r4.u32;
    WIIU_CALL_ORIGINAL(updateVPAD__Q2_7Display13igInputDeviceFPf);
    if (ctx.r3.u32 == 0 || g_memory.Read<float>(signals + Touched) == 0)
        return;
    g_memory.Write<float>(signals + X, g_memory.Read<float>(signals + X) * Range / 1280);
    g_memory.Write<float>(signals + Y, 1 - g_memory.Read<float>(signals + Y) * Range / 720);
}
