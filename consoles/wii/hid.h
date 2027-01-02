#pragma once

#include "wii/ios.h"
#include <deque>
#include <optional>

class PortalBackend;

namespace wii::hid
{
    class HidDevice : public ios::Device
    {
    public:
        explicit HidDevice(PortalBackend* portal) : m_portal(portal) {}
        ~HidDevice() override;

        int32_t Ioctl(uint32_t command, ios::Buffer in, ios::Buffer out) override;
        // Whether any HID request waits for a report or a change: the host polls only then.
        static bool AnyWaiting();
        int32_t Close() override;
        void Poll() override;

    private:
        struct Waiting
        {
            ios::Buffer buffer;
            ios::Later later;
        };

        PortalBackend* m_portal;
        std::optional<bool> m_attached;
        bool m_changed = true;
        std::deque<Waiting> m_changes;
        std::deque<Waiting> m_reads;

        size_t m_counted = 0;

        int32_t Request(uint32_t command, ios::Buffer in, ios::Buffer out);
        void Recount();
        bool Attached();
        void DeviceList(ios::Buffer out) const;
        int32_t ReadReport(ios::Buffer buffer);
        static void Cancel(std::deque<Waiting>& waiting);
    };
}
