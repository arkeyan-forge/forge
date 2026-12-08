#pragma once

#include "host/portal.h"
#include <cstddef>
#include <cstdint>

// What the title saw of the portal (PortalSeen, PortalLight, PortalResets), from the commands it sent and the reports it
// read. Shared by both hosts; not locked: the caller holds its portal's lock.
class PortalTraffic
{
public:
    // A report the title read. Returns the slots (bit n: slot n) whose trap just left the portal: its voice ends at once.
    uint32_t Report(const uint8_t* report, size_t size, uint64_t now);
    // A command the title sent: blocks written keep the copy current; `C r g b` is the light, `R` a reset.
    void Command(const uint8_t* command, size_t size, uint64_t now);

    PortalSlotSeen Seen(int slot) const;
    PortalLightState Light() const { return m_light; }
    uint64_t Resets() const { return m_resets; }

private:
    PortalSlotSeen m_seen[PortalSlotCount];
    PortalLightState m_light;
    uint64_t m_resets = 0;
};
