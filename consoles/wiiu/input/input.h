#pragma once

// The console's controllers and its portal, played with the host's devices (host/console_input.h): the GamePad (vpad) is
// Player 1's, a Pro Controller (padscore) each other player's, the Portal of Power a USB device (nsyshid) in front of
// host/portal.h's portals.
#include "host/console_input.h"

namespace wiiu::input
{
    using consoleinput::MenuHost;
    using consoleinput::MenuTakesTouches;
    using consoleinput::OnEvent;
    using consoleinput::OverlayOpen;
    using consoleinput::SetMenuHost;
    using consoleinput::SetTouchRect;
    using consoleinput::Stop;

    void Start(SDL_Window* window);
    void Pump(); // the rumble the game's pattern ends too
}
