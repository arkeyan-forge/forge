#include "wiiu/input/hid.h"
#include "wiiu/guest.h"
#include "host/portal.h"
#include "host/portal_backend.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>
#include <utility>

namespace wiiu::input::hid
{
    namespace
    {
        // HIDDevice, as the game reads it: the ids are little-endian, as the USB descriptor has them.
        constexpr uint32_t DeviceSize = 0x14, Handle = 1, ReportSize = 32;
        constexpr uint16_t Vendor = 0x1430, Product = 0x0150, PacketSize = 0x40;
        constexpr uint32_t Failed = uint32_t(-1);
        constexpr uint32_t ConfigurationType = 2;
        constexpr size_t SoundSize = 64; // the speaker's writes; a command is a ReportSize one
        // USB 2.0's descriptors of the portal: one interface, reports in on endpoint 1 and out on endpoint 2.
        constexpr uint8_t Configuration[] = {
            9,
            ConfigurationType,
            41,
            0,
            1,
            1,
            0,
            0x80,
            250, // the configuration, its whole length, 500 mA
            9,
            4,
            0,
            0,
            2,
            3,
            0,
            0,
            0,                       // the interface: a HID device
            9,
            0x21,
            0x11,
            0x01,
            0,
            1,
            0x22,
            29,
            0,          // HID 1.11, one report descriptor
            7,
            5,
            0x81,
            3,
            PacketSize,
            0,
            1,                 // endpoint 1, in
            7,
            5,
            0x02,
            3,
            PacketSize,
            0,
            1,                 // endpoint 2, out
        };
        static_assert(sizeof(Configuration) == 41);
        constexpr auto PollInterval = std::chrono::milliseconds(1); // the portal's endpoint, once a USB frame

        struct Transfer
        {
            uint32_t buffer = 0, length = 0, callback = 0, user = 0;
            uint32_t error = 0;
        };

        std::mutex g_mutex; // what follows; never held over a call to the game
        PortalBackend* g_portal = nullptr;
        uint32_t g_client = 0, g_attach = 0, g_device = 0;
        bool g_attached = false, g_threadStarted = false;
        std::optional<Transfer> g_read;
        std::vector<Transfer> g_done;

        // (handle, error, buffer, bytes, user)
        void Answer(PPCContext& ctx, uint8_t* base, const Transfer& transfer)
        {
            wiiu::CallGuest(ctx, base, transfer.callback,
                { Handle, transfer.error, transfer.buffer, transfer.length, transfer.user });
        }

        uint32_t Device()
        {
            if (g_device == 0)
            {
                g_device = g_memory.SystemAlloc(DeviceSize);
                g_memory.Write<uint32_t>(g_device, Handle);
                g_memory.Write<uint32_t>(g_device + 4, 1); // the physical device
                g_memory.Write<uint16_t>(g_device + 8, __builtin_bswap16(Vendor));
                g_memory.Write<uint16_t>(g_device + 0xA, __builtin_bswap16(Product));
                g_memory.Write<uint16_t>(g_device + 0x10, PacketSize);
                g_memory.Write<uint16_t>(g_device + 0x12, PacketSize);
            }
            return g_device;
        }

        bool Valid(uint32_t handle)
        {
            std::lock_guard lock(g_mutex);
            return handle == Handle && g_attached;
        }

        // A finished call: its result, or its callback on the device's thread.
        uint32_t Finish(const Transfer& transfer)
        {
            if (transfer.callback == 0)
                return transfer.error != 0 ? transfer.error : transfer.length;
            std::lock_guard lock(g_mutex);
            g_done.push_back(transfer);
            return 0;
        }

        // One report into the guest's buffer; 0: none yet.
        uint32_t ReadReport(PortalBackend& portal, uint32_t buffer, uint32_t length)
        {
            uint8_t report[ReportSize] = {};
            const size_t size = std::min(portal.Read(report, sizeof(report)), size_t(length));
            memcpy(g_memory.Translate(buffer), report, size);
            return uint32_t(size);
        }

        void Run(PPCContext& ctx, uint8_t* base)
        {
            while (true)
            {
                Poll(ctx, base);
                std::this_thread::sleep_for(PollInterval);
            }
        }
    }

    void SetPortal(PortalBackend* portal)
    {
        std::lock_guard lock(g_mutex);
        g_portal = portal;
    }

    void Poll(PPCContext& ctx, uint8_t* base)
    {
        std::vector<Transfer> done;
        uint32_t client = 0, attach = 0, device = 0;
        bool changed = false, attached = false;
        std::optional<Transfer> read;
        PortalBackend* portal = nullptr;
        {
            std::lock_guard lock(g_mutex);
            portal = g_portal;
            client = g_client;
            attach = g_attach;
            attached = client != 0 && portal != nullptr && portal->IsConnected();
            changed = attached != g_attached;
            g_attached = attached;
            if (!attached)
                g_read.reset(); // the game's detach callback forgets its read too
            device = Device();
            done.swap(g_done);
            read = g_read;
        }
        if (changed && attach != 0)
        {
            fprintf(stderr, "[wiiu] portal %s\n", attached ? "attached" : "detached");
            wiiu::CallGuest(ctx, base, attach, { client, device, attached ? 1u : 0u });
        }
        for (const Transfer& transfer : done)
            Answer(ctx, base, transfer);
        if (!read)
            return;
        read->length = ReadReport(*portal, read->buffer, read->length);
        if (read->length == 0)
            return;
        {
            std::lock_guard lock(g_mutex);
            g_read.reset(); // before its callback, which asks for the next one
        }
        Answer(ctx, base, *read);
    }
}

using namespace wiiu::input::hid;

// (client, callback(client, device, attached))
WIIU_EXPORT(HIDAddClient)
{
    bool start = false;
    {
        std::lock_guard lock(g_mutex);
        g_client = wiiu::Arg(ctx, base, 0);
        g_attach = wiiu::Arg(ctx, base, 1);
        start = !std::exchange(g_threadStarted, true);
    }
    if (start)
        wiiu::StartGuestThread("HID", 2, 15, Run);
    wiiu::Return(ctx, 0);
}

WIIU_EXPORT(HIDDelClient)
{
    std::lock_guard lock(g_mutex);
    g_client = g_attach = 0;
    g_attached = false;
    g_read.reset();
    wiiu::Return(ctx, 0);
}

// (handle, interface, protocol, callback, user)
WIIU_EXPORT(HIDSetProtocol)
{
    const Transfer transfer{ .callback = wiiu::Arg(ctx, base, 3),
        .user = wiiu::Arg(ctx, base, 4),
        .error = Valid(wiiu::Arg(ctx, base, 0)) ? 0 : Failed };
    wiiu::Return(ctx, Finish(transfer));
}

// (handle, interface, report, duration, callback, user)
WIIU_EXPORT(HIDSetIdle)
{
    const Transfer transfer{ .callback = wiiu::Arg(ctx, base, 4),
        .user = wiiu::Arg(ctx, base, 5),
        .error = Valid(wiiu::Arg(ctx, base, 0)) ? 0 : Failed };
    wiiu::Return(ctx, Finish(transfer));
}

// (handle, type, report, buffer, length, callback, user): the portal's commands.
WIIU_EXPORT(HIDSetReport)
{
    Transfer transfer{ .buffer = wiiu::Arg(ctx, base, 3),
        .length = wiiu::Arg(ctx, base, 4),
        .callback = wiiu::Arg(ctx, base, 5),
        .user = wiiu::Arg(ctx, base, 6) };
    uint8_t command[ReportSize] = {};
    const size_t size = std::min(transfer.length, ReportSize);
    memcpy(command, g_memory.Translate(transfer.buffer), size);
    if (!Valid(wiiu::Arg(ctx, base, 0)) || !g_portal->Write(command, size))
        transfer.error = Failed, transfer.length = 0;
    wiiu::Return(ctx, Finish(transfer));
}

// (handle, type, index, language, buffer, length, callback, user): the game looks for the endpoints in it.
WIIU_EXPORT(HIDGetDescriptor)
{
    Transfer transfer{ .buffer = wiiu::Arg(ctx, base, 4),
        .length = wiiu::Arg(ctx, base, 5),
        .callback = wiiu::Arg(ctx, base, 6),
        .user = wiiu::Arg(ctx, base, 7) };
    if (!Valid(wiiu::Arg(ctx, base, 0)) || wiiu::Arg(ctx, base, 1) != ConfigurationType)
        transfer.error = Failed, transfer.length = 0;
    else
    {
        transfer.length = std::min(transfer.length, uint32_t(sizeof(Configuration)));
        memcpy(g_memory.Translate(transfer.buffer), Configuration, transfer.length);
    }
    wiiu::Return(ctx, Finish(transfer));
}

// (handle, buffer, length, callback, user): a command, or 32 little-endian samples for the portal's speaker.
WIIU_EXPORT(HIDWrite)
{
    Transfer transfer{ .buffer = wiiu::Arg(ctx, base, 1),
        .length = wiiu::Arg(ctx, base, 2),
        .callback = wiiu::Arg(ctx, base, 3),
        .user = wiiu::Arg(ctx, base, 4) };
    alignas(int16_t) uint8_t bytes[SoundSize] = {};
    const size_t size = std::min(size_t(transfer.length), sizeof(bytes));
    memcpy(bytes, g_memory.Translate(transfer.buffer), size);
    if (!Valid(wiiu::Arg(ctx, base, 0)) || (size <= ReportSize && !g_portal->Write(bytes, size)))
        transfer.error = Failed, transfer.length = 0;
    else if (size > ReportSize)
        PortalSpeakerSamples(reinterpret_cast<const int16_t*>(bytes), size / sizeof(int16_t));
    wiiu::Return(ctx, Finish(transfer));
}

// (handle, buffer, length, callback, user): the portal's next report.
WIIU_EXPORT(HIDRead)
{
    Transfer transfer{ .buffer = wiiu::Arg(ctx, base, 1),
        .length = wiiu::Arg(ctx, base, 2),
        .callback = wiiu::Arg(ctx, base, 3),
        .user = wiiu::Arg(ctx, base, 4) };
    const uint32_t handle = wiiu::Arg(ctx, base, 0);
    if (!Valid(handle))
        return wiiu::Return(ctx, Failed);
    if (transfer.callback != 0)
    {
        std::lock_guard lock(g_mutex);
        g_read = transfer;
        return wiiu::Return(ctx, 0);
    }
    uint32_t size = 0;
    while (Valid(handle) && (size = ReadReport(*g_portal, transfer.buffer, transfer.length)) == 0)
        std::this_thread::sleep_for(PollInterval);
    wiiu::Return(ctx, size != 0 ? size : Failed);
}

// (error, category*, code*): an error of ours is none of the console's.
WIIU_EXPORT(HIDDecodeError)
{
    g_memory.Write<uint32_t>(wiiu::Arg(ctx, base, 1), 0);
    g_memory.Write<uint32_t>(wiiu::Arg(ctx, base, 2), 0);
}
