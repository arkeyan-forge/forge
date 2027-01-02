#pragma once

// The Portal of Power in an Android game. The phones' libraries hold the whole driver of the consoles' portal (the
// classes tfbPortalDriver_V2 and TagUpdater) but the functions that give it a device are empty: a game's hooks replace
// them with these. docs/runtime/android_guest/portal.md.
#include <cstdint>

class PortalBackend;

namespace android::portal
{
    // The guest addresses of the library's own functions.
    struct Library
    {
        uint32_t driverConstructor; // tfbPortalDriver_V2::tfbPortalDriver_V2()
        uint32_t driverSetMemory; // ::setMemory(void*, unsigned), static
        uint32_t driverConnected; // ::connected(int)
        uint32_t driverUpdate; // ::update(float)
        uint32_t driverReportOut; // ::reportOut(void*, unsigned), the size to send
        uint32_t driverReportIn; // ::reportIn(void const*, unsigned)
        uint32_t driverGetTag; // ::getTag(unsigned)
        uint32_t tagConstructor; // tfbSpyroTag::tfbSpyroTag(): TagUpdater's own part starts at activate
        uint32_t tagActivate; // TagUpdater::activate(tfbRfidTag*)
        uint32_t tagUpdate; // TagUpdater::update()
    };

    // The portal the game gets, null for none: before the game starts.
    void Attach(PortalBackend* backend);

    // portalInitialize, portalUpdate and portalShutdown, on the game's thread.
    void Initialize(const Library& library);
    void Update(float seconds);
    void Shutdown();
    uint32_t Driver(); // portalGetDriver: 0 before Initialize
    uint32_t TagUpdater(uint32_t index); // portalGetTagUpdater
    bool IsConnected(); // portalIsConnected
}
