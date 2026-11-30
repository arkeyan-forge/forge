#include "wii/portal.h"
#include "host/env.h"
#include "host/portal.h"
#include "host/portal_async.h"
#include "wii/os.h"
#include "wii/portal_session.h"
#include <cstdio>
#include <memory>
#include <string>

namespace wii::portal
{
    void Start()
    {
        static std::unique_ptr<Session> session;
        static std::unique_ptr<PortalBackend> backend;
        const char* choice = arkeyanenv::Get("ARKEYAN_PORTAL");
        const std::string mode = choice != nullptr ? choice : "auto";
        if (mode == "none")
        {
            SetHidPortal(nullptr);
            fprintf(stderr, "[portal] disabled\n");
            return;
        }
        if (mode == "auto" || mode == "real" || mode == "hid")
        {
            auto device = CreateHidPortal();
            const bool connected = device != nullptr && device->IsConnected();
            if (device != nullptr && (connected || mode != "auto"))
            {
                backend = std::make_unique<AsyncPortal>(std::move(device), connected);
                SetHidPortal(backend.get());
                fprintf(stderr, "[portal] hid%s\n", connected ? "" : " (waiting for a portal)");
                return;
            }
            if (mode != "auto")
            {
                SetHidPortal(nullptr);
                fprintf(stderr, "[portal] hid unavailable\n");
                return;
            }
        }
        session = std::make_unique<Session>(SessionFolder(ARKEYAN_GAME_ID), CollectionFolder());
        session->Start(arkeyanenv::Get("ARKEYAN_PORTAL_PLACE"));
        SetHidPortal(&session->Backend());
        fprintf(stderr, "[portal] emulated\n");
    }
}

// The host's USB backends (Linux, Windows) log the portal's reports when asked, as on the Xbox host (host/portal.cpp).
bool PortalLogEnabled()
{
    static const bool enabled = arkeyanenv::Get("ARKEYAN_PORTAL_LOG") != nullptr;
    return enabled;
}
