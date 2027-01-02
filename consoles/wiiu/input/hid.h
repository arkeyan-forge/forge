#pragma once

// nsyshid's one device: the Portal of Power, in front of a portal of the host.
#include <cstdint>

class PortalBackend;
struct PPCContext;

namespace wiiu::input::hid
{
    void SetPortal(PortalBackend* portal); // before the game starts; null: no portal is ever attached

    // One round of the device's thread: a portal that came or went, the answers to asynchronous calls, a report for the
    // read waiting for one. Runs the game's callbacks.
    void Poll(PPCContext& ctx, uint8_t* base);
}
