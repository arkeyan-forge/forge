#pragma once

#include <memory>

union SDL_Event;

class PortalBackend;

// The portal of a host with no online play and no mixed portal (the Wii and the Android hosts): a real one, or the
// emulated one with its session. Defines host/portal.h's functions.
namespace localportal
{
    // The portal the game gets, for the whole run; null for none (ARKEYAN_PORTAL=none). The emulated portal's figures
    // then change through host/portal.h (the Toy Box, the F7 / F8 keys); a real portal's do not.
    // `createUsb` (CreateUsbPortal, on a host that links it) also finds the Xbox consoles' portals.
    PortalBackend* Start(std::unique_ptr<PortalBackend> (*createUsb)() = nullptr);

    // Main thread, every window event: the add and clear keys (PortalSetHotkeys, F7 and F8 by default). True when one
    // of them changed the portal.
    bool HandleEvent(const SDL_Event& event);
}
