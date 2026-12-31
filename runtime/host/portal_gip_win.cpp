// Windows (desktop): the Xbox One portal through Windows' own Xbox driver, by the device that driver opens to every
// program, \\.\XboxGIP. Nothing to install and no driver change. Each read gives one message of one accessory: a 20-byte
// header, then the payload; the portal's reports travel in message 0x21 with a 30-byte payload (as in
// host/portal_usb.cpp). Windows does the packets, the power and the acknowledgements.
// Seen on a Trap Team portal (1430:09AA, Windows 11, 2026-12-31): the portal is listed at any time, but Windows passes
// on its reports, and the commands, only while a window of this program is in front (message 0xE0 tells). The
// documented way, a Windows.Gaming.Input.Custom factory as in host/uwp/, is never called for a desktop program there.
#include "host/portal_gip_win.h"
#include "host/portal.h"
#include "host/portal_usb.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
    constexpr DWORD ListAccessories = 0x40001CD0; // Windows announces every accessory again
    constexpr BYTE Announce = 0x02, Status = 0x03, PortalReport = 0x21, InFront = 0xE0;
    constexpr BYTE StatusConnected = 0x80;
    constexpr size_t PortalReportSize = 30;
    constexpr DWORD WriteTimeoutMs = 1000;

#pragma pack(push, 1)
    struct Header
    {
        uint64_t accessory;
        uint8_t message, flags, sequence, unknown;
        uint32_t size, unknown2;
    };
#pragma pack(pop)
    static_assert(sizeof(Header) == 20);

    // The one connection of the process: a thread reads the device for its whole life.
    class Route
    {
    public:
        static Route& Get()
        {
            static Route* route = new Route; // never deleted: its thread reads until the process ends
            return *route;
        }

        // Why the route cannot work, empty when the device is open.
        const std::string& Problem() const { return m_problem; }

        bool Connected()
        {
            std::lock_guard lock(m_mutex);
            return m_portal != 0;
        }

        // Waits up to `ms` for Windows to list a portal.
        bool WaitConnected(unsigned ms)
        {
            std::unique_lock lock(m_mutex);
            return m_changed.wait_for(lock, std::chrono::milliseconds(ms), [this] { return m_portal != 0; });
        }

        // Asks for the accessories again: a portal plugged in since, or its announce missed.
        void List()
        {
            if (m_device == INVALID_HANDLE_VALUE)
                return;
            OVERLAPPED ask{};
            ask.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            DWORD size = 0;
            if (DeviceIoControl(m_device, ListAccessories, nullptr, 0, nullptr, 0, nullptr, &ask) ||
                GetLastError() == ERROR_IO_PENDING)
                GetOverlappedResult(m_device, &ask, &size, TRUE);
            CloseHandle(ask.hEvent);
        }

        bool Send(const uint8_t* command, size_t size)
        {
            uint8_t packet[sizeof(Header) + PortalReportSize]{};
            Header header{};
            {
                std::lock_guard lock(m_mutex);
                if (m_portal == 0)
                    return false;
                header.accessory = m_portal;
                header.sequence = ++m_sequence;
            }
            header.message = PortalReport;
            header.size = PortalReportSize;
            memcpy(packet, &header, sizeof(header));
            memcpy(packet + sizeof(header), command, std::min(size, PortalReportSize));

            OVERLAPPED write{};
            write.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            DWORD error = 0, wrote = 0;
            if (!WriteFile(m_device, packet, sizeof(packet), nullptr, &write))
                error = GetLastError();
            if (error == ERROR_IO_PENDING)
            {
                error = 0;
                if (WaitForSingleObject(write.hEvent, WriteTimeoutMs) != WAIT_OBJECT_0)
                    CancelIoEx(m_device, &write);
                if (!GetOverlappedResult(m_device, &write, &wrote, TRUE))
                    error = GetLastError();
            }
            CloseHandle(write.hEvent);
            if (error != 0)
            {
                fprintf(stderr, "[portal] gip: a command was refused (Windows error %lu)\n", error);
                Detach();
                return false;
            }
            if (std::string line = m_trace.Line(true, packet + sizeof(header), PortalReportSize, PortalLogEnabled());
                !line.empty())
                fprintf(stderr, "[portal] gip: %s\n", line.c_str());
            return true;
        }

        size_t Read(uint8_t* report, size_t capacity)
        {
            std::lock_guard lock(m_mutex);
            if (m_reports.empty())
                return 0;
            const std::vector<uint8_t>& next = m_reports.front();
            const size_t size = std::min(next.size(), capacity);
            memcpy(report, next.data(), size);
            m_reports.pop_front();
            return size;
        }

        // Waits up to `ms` for a report (the probe).
        size_t WaitRead(uint8_t* report, size_t capacity, unsigned ms)
        {
            {
                std::unique_lock lock(m_mutex);
                m_changed.wait_for(lock, std::chrono::milliseconds(ms), [this] { return !m_reports.empty(); });
            }
            return Read(report, capacity);
        }

    private:
        Route()
        {
            m_device = CreateFileW(L"\\\\.\\XboxGIP", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (m_device == INVALID_HANDLE_VALUE)
            {
                m_problem =
                    "Windows' Xbox accessory driver cannot be opened (error " + std::to_string(GetLastError()) + ")";
                fprintf(stderr, "[portal] gip: %s\n", m_problem.c_str());
                return;
            }
            std::thread([this] { Run(); }).detach();
        }

        void Run()
        {
            // Several reads wait at once: Windows drops a message that finds none waiting. They end in order.
            struct Waiting
            {
                OVERLAPPED state{};
                uint8_t bytes[4096];
            };
            static Waiting reads[4];
            auto start = [this](Waiting& read) {
                ResetEvent(read.state.hEvent);
                return ReadFile(m_device, read.bytes, sizeof(read.bytes), nullptr, &read.state) ||
                       GetLastError() == ERROR_IO_PENDING;
            };
            bool reading = true;
            for (Waiting& read : reads)
            {
                read.state.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                reading = reading && start(read);
            }
            List();
            for (size_t i = 0; reading; i = (i + 1) % std::size(reads))
            {
                DWORD size = 0;
                if (!GetOverlappedResult(m_device, &reads[i].state, &size, TRUE))
                    break;
                Take(reads[i].bytes, size);
                reading = start(reads[i]);
            }
            fprintf(
                stderr, "[portal] gip: Windows' Xbox accessory driver stopped answering (error %lu)\n", GetLastError());
            Detach();
        }

        void Take(const uint8_t* bytes, size_t size)
        {
            Header header;
            if (size < sizeof(header))
                return;
            memcpy(&header, bytes, sizeof(header));
            const uint8_t* payload = bytes + sizeof(header);
            size = std::min<size_t>(header.size, size - sizeof(header));

            std::lock_guard lock(m_mutex);
            if (header.message == Announce)
            {
                uint16_t vendor = 0, product = 0;
                if (!portal_usb::GipAnnouncedPortal(payload, size, vendor, product) || m_portal == header.accessory)
                    return;
                m_portal = header.accessory;
                m_reports.clear();
                m_trace.Reset();
                fprintf(stderr, "[portal] Xbox One portal %04X:%04X connected (GIP, Windows' Xbox driver)\n", vendor,
                    product);
                m_changed.notify_all();
            }
            else if (header.accessory == m_portal && header.message == Status && size >= 1 &&
                     (payload[0] & StatusConnected) == 0)
                Forget();
            else if (header.message == InFront && size >= 1 && m_portal != 0)
                fprintf(stderr, "[portal] gip: %s\n",
                    payload[0] != 0 ? "the window is in front: the portal answers"
                                    : "the window is no longer in front: Windows keeps the portal's answers");
            else if (header.accessory == m_portal && header.message == PortalReport)
            {
                if (std::string line = m_trace.Line(false, payload, size, PortalLogEnabled()); !line.empty())
                    fprintf(stderr, "[portal] gip: %s\n", line.c_str());
                if (m_reports.size() >= 64)
                    m_reports.pop_front();
                m_reports.emplace_back(payload, payload + size);
                m_changed.notify_all();
            }
        }

        void Detach()
        {
            std::lock_guard lock(m_mutex);
            Forget();
        }

        // Under m_mutex.
        void Forget()
        {
            if (m_portal != 0)
                fprintf(stderr, "[portal] gip: the Xbox One portal went away\n");
            m_portal = 0;
            m_changed.notify_all();
        }

        HANDLE m_device = INVALID_HANDLE_VALUE;
        std::string m_problem;
        std::mutex m_mutex;
        std::condition_variable m_changed;
        uint64_t m_portal = 0; // under m_mutex, like the rest: Windows' number of the portal, 0 while there is none
        uint8_t m_sequence = 0;
        std::deque<std::vector<uint8_t>> m_reports;
        portal_usb::PacketTrace m_trace;
    };

    // The device also gives every Xbox controller's messages, so it is opened only once a portal is plugged in: looked for
    // every 2 s until then (the Xbox portals' backend asks at each read).
    class GipPortal final : public PortalBackend
    {
    public:
        explicit GipPortal(bool (*plugged)()) : m_plugged(plugged) {}

        const char* Name() const override { return "Xbox One (GIP, Windows)"; }
        bool IsConnected() override
        {
            if (m_route != nullptr && m_route->Connected())
                return true;
            const auto now = std::chrono::steady_clock::now();
            if (now < m_nextLook)
                return false;
            m_nextLook = now + std::chrono::seconds(2);
            if (!m_plugged())
                return false;
            m_route = &Route::Get();
            m_route->List();
            return m_route->Problem().empty() && m_route->WaitConnected(1000);
        }
        bool Write(const uint8_t* command, size_t size) override
        {
            return m_route != nullptr && m_route->Send(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            return m_route != nullptr ? m_route->Read(report, capacity) : 0;
        }

    private:
        bool (*m_plugged)();
        Route* m_route = nullptr;
        std::chrono::steady_clock::time_point m_nextLook{};
    };
}

std::unique_ptr<PortalBackend> CreateGipPortal(bool (*plugged)()) { return std::make_unique<GipPortal>(plugged); }

std::string ProbeGipPortal(PortalProbe& probe, std::string& steps)
{
    Route& route = Route::Get();
    if (!route.Problem().empty())
        return "error: " + route.Problem();
    if (!route.WaitConnected(3000))
        return "error: Windows' Xbox driver did not list the portal within 3 s";
    probe.opened = true;
    steps += "; listed by Windows' Xbox driver";
    uint8_t report[64];
    while (route.Read(report, sizeof(report)) != 0)
    {}
    const uint8_t reset = 'R';
    if (!route.Send(&reset, 1))
        return "error: GIP message 21 refused";
    steps += "; out: 52 (GIP message 21, 30 bytes)";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    for (int packets = 0; std::chrono::steady_clock::now() < deadline;)
    {
        const size_t size = route.WaitRead(report, sizeof(report), 200);
        if (size == 0)
            continue;
        if (packets++ < 4)
            steps += "; in: " + portal_usb::PacketHex(report, size);
        if (report[0] == 'R' && size >= 3)
        {
            NameProbe(probe, report, size);
            return "ok";
        }
    }
    // The test has no window of its own: Windows keeps the portal's answers for the program in front.
    steps += "; no answer read: Windows gives them only to the window in front, the game's while it is played";
    return "ok";
}
