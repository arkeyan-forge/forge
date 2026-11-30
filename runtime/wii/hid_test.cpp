#include "wii/hid.h"
#include "wii/memory_map.h"
#include "host/portal_backend.h"
#include "memory.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

GuestMemory g_memory;

namespace
{
    int checks = 0, failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    constexpr uint32_t Request = 0x80004000;
    constexpr uint32_t Output = 0x80005000;
    constexpr uint32_t Data = 0x80006000;
    constexpr int32_t NoDevice = -7022;
    constexpr int32_t Pending = wii::ios::Device::Pending;
    constexpr wii::ios::Buffer In{ Request, 32 }, Out{ Output, 1536 };

    class FakePortal : public PortalBackend
    {
    public:
        bool connected = true;
        bool writable = true;
        std::vector<uint8_t> written;
        std::deque<std::vector<uint8_t>> reports;

        const char* Name() const override { return "test"; }
        bool IsConnected() override { return connected; }
        bool Write(const uint8_t* command, size_t size) override
        {
            written.assign(command, command + size);
            return writable;
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            if (reports.empty())
                return 0;
            const size_t size = std::min(capacity, reports.front().size());
            std::copy_n(reports.front().data(), size, report);
            reports.pop_front();
            return size;
        }
    };

    struct Fixture
    {
        FakePortal portal;
        wii::ios::Ios ios;
        int32_t fd;

        Fixture()
        {
            ios.Serve("/dev/usb/hid", [&] { return std::make_unique<wii::hid::HidDevice>(&portal); });
            fd = ios.Open("/dev/usb/hid", 0);
        }
        ~Fixture() { ios.Close(fd); }

        int32_t Call(uint32_t command, wii::ios::Later later = {})
        {
            return ios.Ioctl(fd, command, In, Out, std::move(later));
        }
    };

    void Interrupt(uint32_t endpoint, uint32_t length, uint32_t address = Data)
    {
        memset(g_memory.Translate(Request), 0, 32);
        g_memory.Write<uint32_t>(Request + 16 + 4, endpoint);
        g_memory.Write<uint32_t>(Request + 16 + 8, length);
        g_memory.Write<uint32_t>(Request + 16 + 12, address);
    }

    void Control(uint8_t request, uint16_t length, uint32_t address = Data)
    {
        memset(g_memory.Translate(Request), 0, 32);
        g_memory.Write<uint8_t>(Request + 16 + 4, 0x21);
        g_memory.Write<uint8_t>(Request + 16 + 5, request);
        g_memory.Write<uint16_t>(Request + 16 + 6, 0x0200);
        g_memory.Write<uint16_t>(Request + 16 + 10, length);
        g_memory.Write<uint32_t>(Request + 16 + 12, address);
    }

    void LaterDispatch()
    {
        struct Deferred : wii::ios::Device
        {
            wii::ios::Later saved;
            int32_t Ioctl(uint32_t command, wii::ios::Buffer, wii::ios::Buffer) override
            {
                if (command == 0)
                    return 17;
                saved = TakeLater();
                return Pending;
            }
            int32_t Ioctlv(
                uint32_t, const std::vector<wii::ios::Buffer>&, const std::vector<wii::ios::Buffer>&) override
            {
                saved = TakeLater();
                return Pending;
            }
            void Poll() override
            {
                auto later = std::move(saved);
                saved = {};
                if (later)
                    later(23);
            }
        };
        wii::ios::Ios ios;
        ios.Serve("/dev/deferred", [] { return std::make_unique<Deferred>(); });
        const int32_t fd = ios.Open("/dev/deferred", 0);
        std::vector<int32_t> results;
        auto later = [&](int32_t result) { results.push_back(result); };
        EXPECT(ios.Ioctl(fd, 1, {}, {}, later) == Pending && results.empty());
        ios.Poll();
        EXPECT(results == std::vector<int32_t>{ 23 });
        EXPECT(ios.Ioctlv(fd, 0, {}, {}, later) == Pending);
        ios.Poll();
        EXPECT(results == (std::vector<int32_t>{ 23, 23 }));
        EXPECT(ios.Ioctl(fd, 0, {}, {}, later) == 17);
        EXPECT(ios.Ioctl(fd, 1, {}, {}) == Pending);
        ios.Poll();
        EXPECT(results.size() == 2);
        EXPECT(ios.Ioctl(-1, 1, {}, {}, later) == wii::ios::Invalid);
        EXPECT(ios.Ioctlv(-1, 1, {}, {}, later) == wii::ios::Invalid);
        EXPECT(ios.Close(fd) == 0);
    }

    void DeviceChanges()
    {
        Fixture f;
        EXPECT(f.Call(6) == 0x00040001);
        memset(g_memory.Translate(Output), 0xCC, Out.size);
        EXPECT(f.Call(0) == 0);
        constexpr std::array<uint8_t, 72> Expected = { 0, 0, 0, 68, 0, 0, 0, 0, 18, 1, 2, 0, 0, 0, 0, 64, 0x14, 0x30, 1,
            0x50, 1, 0, 0, 0, 0, 1, 0, 0, 9, 2, 0, 41, 1, 1, 0, 0x80, 50, 0, 0, 0, 9, 4, 0, 0, 2, 3, 0, 0, 0, 0, 0, 0,
            7, 5, 0x81, 3, 0, 64, 1, 0, 7, 5, 2, 3, 0, 64, 1, 0, 0xFF, 0xFF, 0xFF, 0xFF };
        EXPECT(memcmp(g_memory.Translate(Output), Expected.data(), Expected.size()) == 0);
        EXPECT(g_memory.Read<uint32_t>(Output) == 68 && g_memory.Read<uint32_t>(Output + 4) == 0);
        EXPECT(g_memory.Read<uint16_t>(Output + 16) == 0x1430);
        EXPECT(g_memory.Read<uint16_t>(Output + 18) == 0x0150);
        EXPECT(g_memory.Read<uint8_t>(Output + 54) == 0x81);
        EXPECT(g_memory.Read<uint8_t>(Output + 62) == 0x02);
        EXPECT(g_memory.Read<uint32_t>(Output + 68) == 0xFFFFFFFF);
        const auto* bytes = static_cast<const uint8_t*>(g_memory.Translate(Output));
        EXPECT(std::all_of(bytes + Expected.size(), bytes + Out.size, [](uint8_t byte) { return byte == 0; }));
        std::vector<int32_t> results;
        auto later = [&](int32_t result) { results.push_back(result); };
        EXPECT(f.Call(0, later) == Pending && results.empty());
        f.ios.Poll();
        EXPECT(results.empty());
        f.portal.connected = false;
        f.ios.Poll();
        EXPECT(results == std::vector<int32_t>{ 0 });
        EXPECT(g_memory.Read<uint32_t>(Output) == 0xFFFFFFFF);
        EXPECT(std::all_of(bytes + 4, bytes + Out.size, [](uint8_t byte) { return byte == 0; }));
        f.ios.Poll();
        EXPECT(results.size() == 1);
        EXPECT(f.Call(0, later) == Pending);
        f.portal.connected = true;
        f.ios.Poll();
        EXPECT(results == (std::vector<int32_t>{ 0, 0 }));
        EXPECT(!wii::hid::HidDevice::AnyWaiting()); // nothing left: the host stops polling
        EXPECT(g_memory.Read<uint32_t>(Output) == 68);
        f.portal.connected = false;
        f.ios.Poll();
        EXPECT(f.Call(0) == 0 && g_memory.Read<uint32_t>(Output) == 0xFFFFFFFF);

        wii::hid::HidDevice absent(nullptr);
        EXPECT(absent.Ioctl(0, {}, Out) == 0 && g_memory.Read<uint32_t>(Output) == 0xFFFFFFFF);
        EXPECT(absent.Ioctl(2, In, {}) == NoDevice);
        EXPECT(absent.Ioctl(3, In, {}) == NoDevice);
        EXPECT(absent.Ioctl(4, In, {}) == NoDevice);
    }

    void Transfers()
    {
        Fixture f;
        const std::vector<uint8_t> command{ 'R', 0, 0x80, 0xFF };
        memcpy(g_memory.Translate(Data), command.data(), command.size());
        Control(9, uint16_t(command.size()));
        EXPECT(f.Call(2) == 12 && f.portal.written == command);
        Control(9, uint16_t(command.size()), Data & 0x7FFFFFFF);
        EXPECT(f.Call(2) == 12 && f.portal.written == command);
        f.portal.writable = false;
        EXPECT(f.Call(2) == NoDevice);
        f.portal.writable = true;
        Control(0x0A, 0, 0);
        EXPECT(f.Call(2) == 8);
        Control(0x0B, 0, 0);
        EXPECT(f.Call(2) == 8);
        Interrupt(0x02, uint32_t(command.size()), Data & 0x7FFFFFFF);
        EXPECT(f.Call(4) == 4 && f.portal.written == command);
        f.portal.writable = false;
        EXPECT(f.Call(4) == NoDevice);
        f.portal.writable = true;

        Interrupt(0x81, 64);
        f.portal.reports.push_back({ 'S', 1, 2, 3 });
        EXPECT(f.Call(3) == 4);
        EXPECT(g_memory.Read<uint32_t>(Data) == 0x53010203);
        std::vector<int32_t> results;
        auto later = [&](int32_t result) { results.push_back(result); };
        EXPECT(f.Call(3, later) == Pending && results.empty());
        f.ios.Poll();
        EXPECT(results.empty() && wii::hid::HidDevice::AnyWaiting()); // the host keeps polling
        f.portal.reports.push_back({ 'Q', 4, 5 });
        f.ios.Poll();
        EXPECT(results == std::vector<int32_t>{ 3 });
        EXPECT(g_memory.Read<uint8_t>(Data) == 'Q' && g_memory.Read<uint16_t>(Data + 1) == 0x0405);
        f.ios.Poll();
        EXPECT(results.size() == 1);

        Interrupt(0x81, 2, Data & 0x7FFFFFFF);
        memset(g_memory.Translate(Data), 0xCC, 4);
        EXPECT(f.Call(3, later) == Pending);
        f.portal.reports.push_back({ 0xAA, 0xBB, 0xDD });
        f.ios.Poll();
        EXPECT(results == (std::vector<int32_t>{ 3, 2 }));
        EXPECT(g_memory.Read<uint32_t>(Data) == 0xAABBCCCC);
    }

    void Cancellation()
    {
        Fixture f;
        Interrupt(0x81, 64);
        std::vector<int32_t> results;
        auto later = [&](int32_t result) { results.push_back(result); };
        EXPECT(f.Call(3, later) == Pending);
        EXPECT(f.Call(3, later) == Pending);
        EXPECT(f.Call(8) == 0);
        EXPECT(results == (std::vector<int32_t>{ NoDevice, NoDevice }));
        f.ios.Poll();
        EXPECT(results.size() == 2);
        EXPECT(f.Call(3, later) == Pending);
        f.portal.connected = false;
        f.ios.Poll();
        EXPECT(results.size() == 3 && results.back() == NoDevice);
        f.portal.connected = true;
        EXPECT(f.Call(0) == 0);
        EXPECT(f.Call(0, later) == Pending);
        EXPECT(f.Call(3, later) == Pending);
        EXPECT(f.ios.Close(f.fd) == 0);
        EXPECT(results.size() == 5 && results[3] == NoDevice && results[4] == NoDevice);
        f.ios.Poll();
        EXPECT(results.size() == 5);
        EXPECT(f.ios.Open("/dev/usb/hid", 0) == f.fd);
        EXPECT(f.Call(0) == 0);
    }

    void InvalidRequests()
    {
        Fixture f;
        EXPECT(f.Call(1) == 0 && f.Call(5) == 0 && f.Call(7) == 0);
        EXPECT(f.Call(99) == wii::ios::Invalid);
        EXPECT(f.Call(99) == wii::ios::Invalid);
        EXPECT(f.ios.Ioctl(f.fd, 0, {}, { Output, 1535 }) == wii::ios::Invalid);
        EXPECT(f.ios.Ioctl(f.fd, 0, {}, { 0, 1536 }) == wii::ios::Invalid);
        EXPECT(f.ios.Ioctl(f.fd, 2, { Request, 31 }, {}) == wii::ios::Invalid);
        EXPECT(f.ios.Ioctl(f.fd, 3, {}, {}) == wii::ios::Invalid);
        Control(9, 4, 0x01800000);
        EXPECT(f.Call(2) == wii::ios::Invalid);
        Control(1, 0);
        EXPECT(f.Call(2) == wii::ios::Invalid);
        Control(9, 4);
        g_memory.Write<uint8_t>(Request + 16 + 4, 0xA1);
        EXPECT(f.Call(2) == wii::ios::Invalid);
        Interrupt(0x81, 4);
        g_memory.Write<uint32_t>(Request + 16, 1);
        EXPECT(f.Call(3) == NoDevice);
        Interrupt(0x02, 4);
        EXPECT(f.Call(3) == wii::ios::Invalid);
        Interrupt(0x81, 0xFFFFFFFF);
        EXPECT(f.Call(3) == wii::ios::Invalid);
        Interrupt(0x81, 4, 0x81800000);
        EXPECT(f.Call(3) == wii::ios::Invalid);
    }
}

int main()
{
    LaterDispatch();
    std::string error;
    if (!wii::MapAddressSpace(g_memory.base, {}, error))
    {
        fprintf(stderr, "cannot map the address space: %s\n", error.c_str());
        printf("wii hid test: %d checks, %d failures before mapping guest memory\n", checks, failures);
        return 1;
    }
    DeviceChanges();
    Transfers();
    Cancellation();
    InvalidRequests();
    printf("wii hid test: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
