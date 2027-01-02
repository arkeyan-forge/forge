#include "wii/hid.h"
#include "host/portal_backend.h"
#include "wii/memory_map.h"
#include "memory.h"
#include <algorithm>
#include <atomic>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>

namespace wii::hid
{
    namespace
    {
        constexpr int32_t NoDevice = -7022;
        constexpr uint32_t DeviceListSize = 1536;
        // A transfer's block: 16 bytes IOS leaves to the caller (the SDK keeps its callback there), then the request.
        constexpr uint32_t Block = 16;

        std::atomic<size_t> g_waiting{ 0 };

        uint32_t Virtual(uint32_t address) { return address < 0x80000000 ? address | 0x80000000 : address; }

        bool Fits(ios::Buffer buffer, uint32_t size)
        {
            return buffer.address != 0 && buffer.size >= size && InMemory(buffer.address, size);
        }
    }

    bool HidDevice::Attached()
    {
        const bool attached = m_portal != nullptr && m_portal->IsConnected();
        if (!m_attached || *m_attached != attached)
            m_changed = true;
        m_attached = attached;
        return attached;
    }

    void HidDevice::DeviceList(ios::Buffer out) const
    {
        std::array<uint8_t, DeviceListSize> bytes{};
        size_t end = 0;
        if (m_attached.value_or(false))
        {
            constexpr std::array<uint8_t, 68> Entry = { 0, 0, 0, 68, 0, 0, 0, 0, 18, 1, 0x02, 0, 0, 0, 0, 64, 0x14,
                0x30, 0x01, 0x50, 0x01, 0, 0, 0, 0, 1, 0, 0, 9, 2, 0, 41, 1, 1, 0, 0x80, 50, 0, 0, 0, 9, 4, 0, 0, 2, 3,
                0, 0, 0, 0, 0, 0, 7, 5, 0x81, 3, 0, 64, 1, 0, 7, 5, 0x02, 3, 0, 64, 1, 0 };
            std::copy(Entry.begin(), Entry.end(), bytes.begin());
            end = Entry.size();
        }
        std::fill_n(bytes.begin() + end, 4, 0xFF);
        memcpy(g_memory.Translate(out.address), bytes.data(), bytes.size());
    }

    int32_t HidDevice::ReadReport(ios::Buffer buffer)
    {
        std::array<uint8_t, 64> report{};
        const size_t size = m_portal->Read(report.data(), report.size());
        if (size == 0)
            return Pending;
        const size_t count = std::min({ size, report.size(), size_t(buffer.size) });
        memcpy(g_memory.Translate(buffer.address), report.data(), count);
        return int32_t(count);
    }

    void HidDevice::Cancel(std::deque<Waiting>& waiting)
    {
        if (waiting.empty())
            return;
        auto cancelled = std::move(waiting);
        waiting.clear();
        for (auto& request : cancelled)
            if (request.later)
                request.later(NoDevice);
    }

    HidDevice::~HidDevice() { g_waiting -= m_counted; }

    bool HidDevice::AnyWaiting() { return g_waiting.load(std::memory_order_relaxed) != 0; }

    void HidDevice::Recount()
    {
        const size_t now = m_reads.size() + m_changes.size();
        g_waiting += now;
        g_waiting -= m_counted;
        m_counted = now;
    }

    int32_t HidDevice::Close()
    {
        Cancel(m_reads);
        Cancel(m_changes);
        Recount();
        return ios::Ok;
    }

    int32_t HidDevice::Ioctl(uint32_t command, ios::Buffer in, ios::Buffer out)
    {
        const int32_t result = Request(command, in, out);
        Recount();
        return result;
    }

    int32_t HidDevice::Request(uint32_t command, ios::Buffer in, ios::Buffer out)
    {
        switch (command)
        {
        case 0:
            if (!Fits(out, DeviceListSize))
                return ios::Invalid;
            Attached();
            if (m_changed)
            {
                DeviceList(out);
                m_changed = false;
                return ios::Ok;
            }
            m_changes.push_back({ out, TakeLater() });
            return Pending;
        case 1:
        case 5:
        case 7: return ios::Ok;
        case 6: return 0x00040001;
        case 8: Cancel(m_reads); return ios::Ok;
        case 2:
        {
            if (!Fits(in, 32))
                return ios::Invalid;
            if (!Attached() || g_memory.Read<uint32_t>(in.address + Block) != 0)
                return NoDevice;
            const uint8_t type = g_memory.Read<uint8_t>(in.address + Block + 4);
            const uint8_t request = g_memory.Read<uint8_t>(in.address + Block + 5);
            const uint16_t length = g_memory.Read<uint16_t>(in.address + Block + 10);
            const uint32_t data = Virtual(g_memory.Read<uint32_t>(in.address + Block + 12));
            if (type != 0x21)
                return ios::Invalid;
            if (request == 9)
            {
                if (!InMemory(data, length))
                    return ios::Invalid;
                if (!m_portal->Write(static_cast<const uint8_t*>(g_memory.Translate(data)), length))
                    return NoDevice;
            }
            else if (request != 0x0A && request != 0x0B)
                return ios::Invalid;
            return 8 + length;
        }
        case 3:
        case 4:
        {
            if (!Fits(in, 32))
                return ios::Invalid;
            if (!Attached() || g_memory.Read<uint32_t>(in.address + Block) != 0)
                return NoDevice;
            const uint32_t endpoint = g_memory.Read<uint32_t>(in.address + Block + 4);
            const uint32_t length = g_memory.Read<uint32_t>(in.address + Block + 8);
            const uint32_t data = Virtual(g_memory.Read<uint32_t>(in.address + Block + 12));
            if (endpoint != (command == 3 ? 0x81u : 0x02u) || length == 0 ||
                length > uint32_t(std::numeric_limits<int32_t>::max()) || !InMemory(data, length))
                return ios::Invalid;
            if (command == 4)
                return m_portal->Write(static_cast<const uint8_t*>(g_memory.Translate(data)), length) ? int32_t(length)
                                                                                                      : NoDevice;
            const ios::Buffer buffer{ data, length };
            const int32_t result = ReadReport(buffer);
            if (result == Pending)
                m_reads.push_back({ buffer, TakeLater() });
            return result;
        }
        default:
        {
            static std::set<uint32_t> logged;
            if (logged.insert(command).second)
                fprintf(stderr, "[hid] command 0x%02X: not known\n", command);
            return ios::Invalid;
        }
        }
    }

    void HidDevice::Poll()
    {
        const bool attached = Attached();
        if (m_changed && !m_changes.empty())
        {
            auto changes = std::move(m_changes);
            m_changes.clear();
            m_changed = false;
            for (auto& request : changes)
            {
                DeviceList(request.buffer);
                if (request.later)
                    request.later(ios::Ok);
            }
        }
        if (!attached)
        {
            Cancel(m_reads);
            Recount();
            return;
        }
        while (!m_reads.empty())
        {
            const int32_t result = ReadReport(m_reads.front().buffer);
            if (result == Pending)
                break;
            auto later = std::move(m_reads.front().later);
            m_reads.pop_front();
            if (later)
                later(result);
        }
        Recount();
    }
}
