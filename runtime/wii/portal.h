#pragma once

union SDL_Event;

namespace wii::portal
{
    // IOS keeps the selected backend for the whole boot, so selection precedes its first request. The emulated portal's
    // figures then change through host/portal.h (the Toy Box, the F7 / F8 keys); a real portal's do not.
    void Start();

    // Main thread, every window event: the add and clear keys (PortalSetHotkeys, F7 and F8 by default). True when one
    // of them changed the portal.
    bool HandleEvent(const SDL_Event& event);
}
