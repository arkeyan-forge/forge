#include "host/portal_traffic.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

uint32_t PortalTraffic::Report(const uint8_t* report, size_t size, uint64_t now)
{
    uint32_t trapsLeft = 0;
    if (size >= 5 && report[0] == 'S')
    {
        const uint32_t status = uint32_t(report[1] | report[2] << 8 | report[3] << 16 | uint32_t(report[4]) << 24);
        for (int slot = 0; slot < PortalSlotCount; slot++)
        {
            const uint32_t bits = status >> (slot * 2) & 3;
            const bool present = (bits & 1) != 0;
            // Arrived, or changed while present (a toy lifted and another placed between two reports).
            if (present && (!m_seen[slot].present || (bits & 2) != 0))
                m_seen[slot] = { true, now };
            else if (!present && m_seen[slot].present)
            {
                // Traps are toy types 210 to 220.
                const FigureData& data = m_seen[slot].data;
                const unsigned toyType = data[0x10] | data[0x11] << 8;
                if ((m_seen[slot].blocks >> 1 & 1) != 0 && toyType >= 210 && toyType <= 220)
                    trapsLeft |= uint32_t(1) << slot;
                m_seen[slot] = {};
            }
        }
    }
    else if (size >= 3 + FigureBlockSize && report[0] == 'Q' && (report[1] & 0xF0) == 0x10)
    {
        const int slot = report[1] & 0x0F;
        const size_t block = report[2];
        if (block < FigureBlockCount)
        {
            memcpy(m_seen[slot].data.data() + block * FigureBlockSize, report + 3, FigureBlockSize);
            m_seen[slot].blocks |= uint64_t(1) << block;
            m_seen[slot].lastRead = now;
            if (block == 0)
                m_seen[slot].headRead = now;
        }
    }
    return trapsLeft;
}

void PortalTraffic::Command(const uint8_t* command, size_t size, uint64_t now)
{
    if (size >= 1 && command[0] == 'R')
        m_resets++;
    else if (size >= 1 && command[0] == 'C')
    {
        // Missing bytes are zero: the title sends the whole 32-byte report, the log trims trailing zeros.
        uint8_t colour[3] = {};
        memcpy(colour, command + 1, std::min<size_t>(size - 1, 3));
        const bool wasOn = PortalLightOn(m_light);
        m_light.set = true;
        m_light.r = colour[0];
        m_light.g = colour[1];
        m_light.b = colour[2];
        m_light.changed = now;
        if (m_light.commands++ == 0 || wasOn != PortalLightOn(m_light))
            fprintf(stderr, "[portal] light: #%02X%02X%02X (%s)\n", colour[0], colour[1], colour[2],
                PortalLightOn(m_light) ? "on" : "off");
    }
    else if (size >= 3 + FigureBlockSize && command[0] == 'W')
    {
        const int slot = command[1] & 0x0F;
        const size_t block = command[2];
        if (block < FigureBlockCount && (m_seen[slot].blocks >> block & 1) != 0)
            memcpy(m_seen[slot].data.data() + block * FigureBlockSize, command + 3, FigureBlockSize);
    }
}

PortalSlotSeen PortalTraffic::Seen(int slot) const
{
    return slot >= 0 && slot < PortalSlotCount ? m_seen[slot] : PortalSlotSeen{};
}
