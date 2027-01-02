#include "portal.h"
#include "guest.h"
#include "host/portal_backend.h"
#include <array>
#include <bit>

namespace android::portal
{
    namespace
    {
        constexpr uint32_t DriverSize = 0x600, UpdaterSize = 0x700; // over the largest known: 0x4B4 and 0x6F8 bytes
        constexpr uint32_t TagCount = 16, TagMemory = 1024; // a figure's 1 KB for each
        constexpr uint32_t OffOrOutOfRange = 0, OnAndInRange = 2; // tfbPortalDriver_V2::connected's
        constexpr int Exchanges = 8; // a frame's commands at most: a figure's 64 blocks take 8 frames, not 64

        PortalBackend* g_backend;
        Library g_library;
        uint32_t g_driver, g_report;
        std::array<uint32_t, TagCount> g_updaters;
        bool g_connected;
    }

    void Attach(PortalBackend* backend) { g_backend = backend; }

    void Initialize(const Library& library)
    {
        if (g_driver != 0)
            return;
        g_library = library;
        g_connected = false;
        g_report = AllocateZeroed(PortalReportSize);
        Call(library.driverSetMemory, { AllocateZeroed(TagCount * TagMemory), TagCount * TagMemory });
        const uint32_t driver = AllocateZeroed(DriverSize);
        Call(library.driverConstructor, { driver });
        for (uint32_t i = 0; i < TagCount; i++)
        {
            g_updaters[i] = AllocateZeroed(UpdaterSize);
            Call(library.tagConstructor, { g_updaters[i] });
            Call(library.tagActivate, { g_updaters[i], Call(library.driverGetTag, { driver, i }) });
        }
        g_driver = driver;
        Log("the portal is started");
    }

    // The game stops the portal only to start it again: the objects are kept, as the guest holds their addresses.
    void Shutdown() {}

    void Update(float seconds)
    {
        if (g_driver == 0 || g_backend == nullptr)
            return;
        if (const bool connected = g_backend->IsConnected(); connected != g_connected)
        {
            g_connected = connected;
            Call(g_library.driverConnected, { g_driver, connected ? OnAndInRange : OffOrOutOfRange });
        }
        Call(g_library.driverUpdate, { g_driver, std::bit_cast<uint32_t>(seconds) });
        uint8_t* report = Host<uint8_t>(g_report);
        for (int i = 0; i < Exchanges && g_connected; i++)
        {
            const size_t received = g_backend->Read(report, PortalReportSize);
            if (received != 0)
                Call(g_library.driverReportIn, { g_driver, g_report, uint32_t(received) });
            const uint32_t size = Call(g_library.driverReportOut, { g_driver, g_report, uint32_t(PortalReportSize) });
            if (size != 0)
                g_backend->Write(report, size);
            if (received == 0 && size == 0)
                break;
        }
        for (const uint32_t updater : g_updaters)
            Call(g_library.tagUpdate, { updater });
    }

    uint32_t Driver() { return g_driver; }
    uint32_t TagUpdater(uint32_t index) { return g_driver != 0 && index < TagCount ? g_updaters[index] : 0; }
    bool IsConnected() { return g_connected; }
}
