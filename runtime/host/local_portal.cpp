#include "host/local_portal.h"
#include "host/collection/datadir.h"
#include "host/env.h"
#include "host/portal.h"
#include "host/portal_async.h"
#include "host/portal_identity.h"
#include "host/portal_session.h"
#include "host/portal_speaker.h"
#include "host/portal_traffic.h"
#include "host/toybox_host.h"
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_timer.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

namespace
{
    // The game's portal as it sees it, with what the title sends and reads noted for PortalSeen, PortalLight and
    // PortalResets.
    class ObservedPortal final : public PortalBackend
    {
    public:
        void Attach(PortalBackend* inner)
        {
            std::lock_guard lock(m_mutex);
            m_inner = inner;
            m_traffic = {};
        }
        const char* Name() const override { return m_inner != nullptr ? m_inner->Name() : "none"; }
        bool IsConnected() override { return m_inner != nullptr && m_inner->IsConnected(); }
        bool IsOpen() override { return m_inner != nullptr && m_inner->IsOpen(); }
        bool Write(const uint8_t* command, size_t size) override
        {
            {
                std::lock_guard lock(m_mutex);
                m_traffic.Command(command, size, SDL_GetTicksNS());
            }
            if (size >= 2 && command[0] == 'M')
            {
                if (command[1] != 0)
                    HostSpeakerStream().Start();
                else
                    HostSpeakerStream().Stop();
            }
            return m_inner != nullptr && m_inner->Write(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            const size_t size = m_inner != nullptr ? m_inner->Read(report, capacity) : 0;
            std::lock_guard lock(m_mutex);
            if (m_traffic.Report(report, size, SDL_GetTicksNS()) != 0)
                HostSpeakerStream().Flush();
            return size;
        }
        bool TakesSound() override { return m_inner != nullptr && m_inner->TakesSound(); }
        bool WriteSound(const uint8_t* block, size_t size) override
        {
            return m_inner != nullptr && m_inner->WriteSound(block, size);
        }

        PortalSlotSeen Seen(int slot)
        {
            std::lock_guard lock(m_mutex);
            return m_traffic.Seen(slot);
        }
        PortalLightState Light()
        {
            std::lock_guard lock(m_mutex);
            return m_traffic.Light();
        }
        uint64_t Resets()
        {
            std::lock_guard lock(m_mutex);
            return m_traffic.Resets();
        }

    private:
        std::mutex m_mutex;
        PortalBackend* m_inner = nullptr;
        PortalTraffic m_traffic;
    };

    ObservedPortal g_observed;
    std::atomic<bool> g_sound{ true };
    std::unique_ptr<PortalBackend> g_real;
    // The emulated portal's session; the Toy Box's thread and the main thread change it, under g_sessionMutex.
    std::mutex g_sessionMutex;
    std::unique_ptr<localportal::Session> g_session;
    int g_hotkeyFigure = -1, g_hotkeySlot = -1;
    std::atomic<int> g_addKey{ SDL_SCANCODE_F7 }, g_clearKey{ SDL_SCANCODE_F8 };

    void Attach(PortalBackend* backend) { g_observed.Attach(backend); }
}

namespace localportal
{
    PortalBackend* Start(std::unique_ptr<PortalBackend> (*createUsb)())
    {
        std::lock_guard lock(g_sessionMutex);
        Attach(nullptr);
        g_session.reset();
        g_real.reset();
        g_hotkeyFigure = g_hotkeySlot = -1;
        const char* choice = arkeyanenv::Get("ARKEYAN_PORTAL");
        const std::string mode = choice != nullptr ? choice : "auto";
        if (mode == "none")
        {
            fprintf(stderr, "[portal] disabled\n");
            return nullptr;
        }
        if (mode == "auto" || mode == "real" || mode == "hid" || (mode == "usb" && createUsb != nullptr))
        {
            auto device = mode != "usb" ? CreateHidPortal() : nullptr;
            const char* kind = "hid";
            if (createUsb != nullptr && mode != "hid" && (device == nullptr || !device->IsConnected()))
                if (auto usb = createUsb(); usb != nullptr && (device == nullptr || usb->IsConnected()))
                {
                    device = std::move(usb);
                    kind = "usb";
                }
            const bool connected = device != nullptr && device->IsConnected();
            if (device != nullptr && (connected || mode != "auto"))
            {
                g_real = std::make_unique<AsyncPortal>(std::move(device), connected);
                Attach(g_real.get());
                fprintf(stderr, "[portal] %s%s\n", kind, connected ? "" : " (waiting for a portal)");
                return &g_observed;
            }
            if (mode != "auto")
            {
                fprintf(stderr, "[portal] %s unavailable\n", mode.c_str());
                return nullptr;
            }
        }
        g_session = std::make_unique<Session>(
            SessionFolder(ARKEYAN_GAME_ID), CollectionFolder(), LocalPortalModel(ARKEYAN_GAME_ID));
        g_session->Start(arkeyanenv::Get("ARKEYAN_PORTAL_PLACE"));
        Attach(&g_session->Backend());
        fprintf(stderr, "[portal] emulated\n");
        return &g_observed;
    }

    bool HandleEvent(const SDL_Event& event)
    {
        if (event.type != SDL_EVENT_KEY_DOWN || event.key.repeat || !PortalIsEmulated())
            return false;
        if (int(event.key.scancode) == g_addKey)
        {
            PortalPlaceNextFigure();
            return true;
        }
        if (int(event.key.scancode) == g_clearKey)
        {
            PortalRemoveAllFigures();
            return true;
        }
        return false;
    }
}

// The host/portal.h functions the Toy Box calls, over this portal. No online play, mixed portal or
// copies of real toys: those answer "none".

const char* ToyboxGameId() { return ARKEYAN_GAME_ID; }

bool PortalIsEmulated()
{
    std::lock_guard lock(g_sessionMutex);
    return g_session != nullptr;
}

bool PortalIsConnected() { return g_observed.IsConnected(); }

void PortalShutdown() {}

bool PortalIsMixed() { return false; }

bool PortalSlotIsReal(int) { return false; }

bool PortalSeatWritable(int) { return true; }

int PortalOnlineSlot(int, int) { return -1; }

bool PortalKeepsRealCopies() { return false; }

std::vector<PortalRealChoice> PortalRealChoices() { return {}; }

void PortalChooseReal(const std::string&, bool) {}

uint64_t PortalRealWriteFailures() { return 0; }

std::string PortalSessionFolder() { return datadir::Text(localportal::SessionFolder(ARKEYAN_GAME_ID)); }

std::string PortalSlotFigure(int slot)
{
    std::lock_guard lock(g_sessionMutex);
    return g_session != nullptr && slot >= 0 && slot < PortalSlotCount ? g_session->SlotPath(slot) : std::string();
}

int PortalPlaceFigure(const std::string& path) { return PortalPlaceFigureAt(path, -1); }

int PortalPlaceFigureAt(const std::string& path, int slot)
{
    std::lock_guard lock(g_sessionMutex);
    if (g_session == nullptr)
        return -1;
    const int placed = g_session->Place(path, slot);
    if (placed >= 0)
        fprintf(stderr, "[portal] placed %s in slot %d\n", path.c_str(), placed);
    return placed;
}

bool PortalReplaceFigures(const std::vector<PortalFigureChange>& changes)
{
    std::lock_guard lock(g_sessionMutex);
    return g_session != nullptr && g_session->Replace(changes);
}

void PortalRemoveFigure(int slot)
{
    std::lock_guard lock(g_sessionMutex);
    if (g_session != nullptr && slot >= 0 && slot < PortalSlotCount)
        g_session->Remove(slot);
}

void PortalRemoveAllFigures()
{
    std::lock_guard lock(g_sessionMutex);
    if (g_session == nullptr)
        return;
    g_session->RemoveAll();
    g_hotkeySlot = -1;
    fprintf(stderr, "[portal] removed every figure\n");
}

void PortalPlaceNextFigure()
{
    std::lock_guard lock(g_sessionMutex);
    if (g_session == nullptr)
        return;
    const std::vector<std::string> figures = g_session->Figures();
    if (figures.empty())
    {
        fprintf(stderr, "[portal] no figure dumps (.sky/.bin/.dmp) in %s\n",
            datadir::Text(localportal::CollectionFolder()).c_str());
        return;
    }
    g_hotkeyFigure = (g_hotkeyFigure + 1) % int(figures.size());
    const std::string& path = figures[size_t(g_hotkeyFigure)];
    if (g_hotkeySlot < 0 || g_session->SlotPath(g_hotkeySlot).empty())
        g_hotkeySlot = g_session->Place(path);
    else if (!g_session->Replace({ { g_hotkeySlot, path } }))
    {
        fprintf(stderr, "[portal] %s is not a figure dump (1 KB tag image)\n", path.c_str());
        return;
    }
    if (g_hotkeySlot >= 0)
        fprintf(stderr, "[portal] placed %s in slot %d\n", path.c_str(), g_hotkeySlot);
}

void PortalSetHotkeys(int addScancode, int clearScancode)
{
    g_addKey = addScancode;
    g_clearKey = clearScancode;
}

PortalSlotSeen PortalSeen(int slot) { return g_observed.Seen(slot); }

PortalLightState PortalLight() { return g_observed.Light(); }

uint64_t PortalResets() { return g_observed.Resets(); }

// shortcut: always the computer's sound, never a real portal's own speaker; WriteSound takes the Xbox 360's coded
// blocks, so a real Traptanium portal here needs a way to send it samples.
void PortalSpeakerSamples(const int16_t* samples, size_t count)
{
    if (g_sound)
        HostSpeakerStream().PushSamples(samples, count);
}

void PortalSetSound(bool on)
{
    g_sound = on;
    if (!on)
        HostSpeakerStream().Flush();
}

bool PortalGameHasSpeaker()
{
    const PortalModel& model = LocalPortalModel(ARKEYAN_GAME_ID);
    return PortalModelHasSpeaker(model.id, model.idLength);
}

// The host's USB backends (Linux, Windows) log the portal's reports when asked, as on the Xbox host (host/portal.cpp).
bool PortalLogEnabled()
{
    static const bool enabled = arkeyanenv::Get("ARKEYAN_PORTAL_LOG") != nullptr;
    return enabled;
}
