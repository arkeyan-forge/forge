#include "host/local_portal.h"
#include "host/collection/collection.h"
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
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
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
        void Attach(PortalBackend* inner, bool real)
        {
            std::lock_guard lock(m_mutex);
            m_inner = inner;
            m_real = real;
            m_idLength = 0;
            m_answers.clear();
            m_traffic = {};
        }
        const char* Name() const override { return m_inner != nullptr ? m_inner.load()->Name() : "none"; }
        bool IsConnected() override
        {
            PortalBackend* const inner = m_inner; // the game's threads still ask while PortalShutdown takes it away
            return inner != nullptr && inner->IsConnected();
        }
        bool IsOpen() override
        {
            PortalBackend* const inner = m_inner;
            return inner != nullptr && inner->IsOpen();
        }
        bool Write(const uint8_t* command, size_t size) override
        {
            std::lock_guard lock(m_mutex);
            if (m_inner == nullptr)
                return false;
            m_traffic.Command(command, size, SDL_GetTicksNS());
            if (size >= 2 && command[0] == 'M')
            {
                if (command[1] != 0)
                    HostSpeakerStream().Start();
                else
                    HostSpeakerStream().Stop();
                // As host/portal.cpp: a real portal without a speaker may never answer, and Trap Team reads no figure
                // until it has.
                if (m_real && m_idLength != 0 && !PortalModelHasSpeaker(m_id, m_idLength))
                {
                    m_answers.push_back({ 'M', command[1], 0, 0x19 });
                    return true;
                }
            }
            return m_inner.load()->Write(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            std::lock_guard lock(m_mutex);
            if (!m_answers.empty() && capacity >= 4)
            {
                const size_t size = std::min(capacity, m_answers.front().size());
                memcpy(report, m_answers.front().data(), size);
                m_answers.pop_front();
                return size;
            }
            const size_t size = m_inner != nullptr ? m_inner.load()->Read(report, capacity) : 0;
            if (m_real && size > 0 && report[0] == 'R')
                ReadId(report, size);
            if (m_traffic.Report(report, size, SDL_GetTicksNS()) != 0)
                HostSpeakerStream().Flush();
            return size;
        }
        bool TakesSound() override
        {
            PortalBackend* const inner = m_inner;
            return inner != nullptr && inner->TakesSound();
        }
        bool WriteSound(const uint8_t* block, size_t size) override
        {
            PortalBackend* const inner = m_inner;
            return inner != nullptr && inner->WriteSound(block, size);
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
        // The real portal's id, empty before its first answer.
        std::pair<std::array<uint8_t, 4>, size_t> Id()
        {
            std::lock_guard lock(m_mutex);
            return { { m_id[0], m_id[1], m_id[2], m_id[3] }, m_idLength };
        }
        uint64_t Resets()
        {
            std::lock_guard lock(m_mutex);
            return m_traffic.Resets();
        }

    private:
        // A real portal's answer to 'R': its model, logged once per distinct id.
        void ReadId(const uint8_t* report, size_t size)
        {
            uint8_t id[4];
            size_t length;
            if (!PortalIdFromReset(report, size, id, length) || (length == m_idLength && memcmp(m_id, id, length) == 0))
                return;
            memcpy(m_id, id, length);
            m_idLength = length;
            fprintf(stderr, "[portal] model: %s\n", DescribePortal(nullptr, id, length).c_str());
        }

        std::mutex m_mutex;
        std::atomic<PortalBackend*> m_inner{ nullptr }; // changed under m_mutex
        bool m_real = false;
        uint8_t m_id[4] = {};
        size_t m_idLength = 0;
        std::deque<std::array<uint8_t, PortalReportSize>> m_answers; // given in place of a real portal, read first
        PortalTraffic m_traffic;
    };

    ObservedPortal g_observed;
    std::atomic<bool> g_sound{ true };
    bool g_keepRealCopies = false;
    // The Toy Box's seats: the emulated portal's session, or the virtual seats beside a real portal's toys. The Toy Box's
    // thread and the main thread change them, under g_sessionMutex.
    std::mutex g_sessionMutex;
    std::unique_ptr<CollectionCopies> g_copies; // with a mixed portal and the setting on
    std::unique_ptr<localportal::Session> g_session;
    std::unique_ptr<PortalBackend> g_real; // the mixed portal, or the real one alone; it uses the two above
    MixedPortal* g_mixed = nullptr;        // g_real
    AsyncPortal* g_async = nullptr;        // the real portal's device: behind g_mixed, or alone
    int g_hotkeyFigure = -1, g_hotkeySlot = -1;
    std::atomic<int> g_addKey{ SDL_SCANCODE_F7 }, g_clearKey{ SDL_SCANCODE_F8 };

    std::unique_ptr<localportal::Session> OpenSession()
    {
        return std::make_unique<localportal::Session>(localportal::SessionFolder(ARKEYAN_GAME_ID),
            localportal::CollectionFolder(), LocalPortalModel(ARKEYAN_GAME_ID), ARKEYAN_GAME_ID);
    }

    // The real portal `mode` asks for, plugged in or not; null: this computer has no way to one.
    std::unique_ptr<PortalBackend> OpenPortal(
        const std::string& mode, std::unique_ptr<PortalBackend> (*createUsb)(), const char*& kind)
    {
        kind = "fake-real";
        if (mode == "fake-real") // tests (portal_backend.h)
        {
            const char* dumps = arkeyanenv::Get("ARKEYAN_PORTAL_FAKE_REAL");
            return CreateFakeRealPortal(dumps != nullptr ? dumps : "", LocalPortalModel(ARKEYAN_GAME_ID));
        }
        kind = "hid";
        auto device = mode != "usb" ? CreateHidPortal() : nullptr;
        if (createUsb != nullptr && mode != "hid" && (device == nullptr || !device->IsConnected()))
            if (auto usb = createUsb(); usb != nullptr && (device == nullptr || usb->IsConnected()))
            {
                device = std::move(usb);
                kind = "usb";
            }
        return device;
    }
}

namespace localportal
{
    PortalBackend* Start(std::unique_ptr<PortalBackend> (*createUsb)())
    {
        std::lock_guard lock(g_sessionMutex);
        g_observed.Attach(nullptr, false);
        g_mixed = nullptr;
        g_async = nullptr;
        g_real.reset();
        if (g_session != nullptr)
            g_session->Unlock();
        g_session.reset();
        if (g_copies != nullptr)
            g_copies->UnlockAll();
        g_copies.reset();
        g_hotkeyFigure = g_hotkeySlot = -1;
        const char* choice = arkeyanenv::Get("ARKEYAN_PORTAL");
        const std::string mode = choice != nullptr ? choice : "auto";
        if (mode == "none")
        {
            fprintf(stderr, "[portal] disabled\n");
            return nullptr;
        }
        const char* place = arkeyanenv::Get("ARKEYAN_PORTAL_PLACE");
        if (const int cleared = collection::ClearStaleLocks())
            fprintf(stderr, "[portal] %d lock(s) left by programs that are gone removed\n", cleared);
        if (mode == "auto" || mode == "real" || mode == "hid" || mode == "fake-real" ||
            (mode == "usb" && createUsb != nullptr))
        {
            const char* kind;
            auto device = OpenPortal(mode, createUsb, kind);
            const bool connected = device != nullptr && device->IsConnected();
            if (device != nullptr && (connected || mode != "auto"))
            {
                auto async = std::make_unique<AsyncPortal>(std::move(device), connected);
                g_async = async.get();
                g_real = std::move(async);
                fprintf(stderr, "[portal] %s%s\n", kind, connected ? "" : " (waiting for a portal)");
                if (const char* seats = arkeyanenv::Get("ARKEYAN_PORTAL_VIRTUAL");
                    seats == nullptr || std::string(seats) != "0")
                {
                    g_session = OpenSession();
                    auto mixed = std::make_unique<MixedPortal>(std::move(g_real), g_session->Backend());
                    g_mixed = mixed.get();
                    if (g_keepRealCopies)
                    {
                        g_copies = std::make_unique<CollectionCopies>(ARKEYAN_GAME_ID);
                        g_mixed->SetCopies(g_copies.get());
                        g_session->SetCopies(g_copies.get());
                    }
                    g_session->Start(place, false);
                    g_real = std::move(mixed);
                    fprintf(stderr, "[portal] mixed: the real portal's toys and the Toy Box's virtual seats%s\n",
                        g_copies != nullptr ? ", with a copy of each real toy" : "");
                }
                g_observed.Attach(g_real.get(), true);
                return &g_observed;
            }
            if (mode != "auto")
            {
                fprintf(stderr, "[portal] %s unavailable\n", mode.c_str());
                return nullptr;
            }
        }
        g_session = OpenSession();
        g_session->Start(place);
        g_observed.Attach(&g_session->Backend(), false);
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

// The host/portal.h functions the Toy Box calls, over this portal. No online play.

const char* ToyboxGameId() { return ARKEYAN_GAME_ID; }

bool PortalIsEmulated()
{
    std::lock_guard lock(g_sessionMutex);
    return g_session != nullptr;
}

bool PortalIsConnected() { return g_observed.IsConnected(); }

void PortalShutdown()
{
    std::lock_guard lock(g_sessionMutex);
    g_observed.Attach(nullptr, false); // the title's own commands must not follow the deactivation
    if (g_session != nullptr)
        g_session->Unlock();
    if (g_copies != nullptr)
        g_copies->UnlockAll();
    if (g_async == nullptr)
        return;
    const uint8_t deactivate[] = { 'A', 0x00 };
    if (g_async->Write(deactivate, sizeof(deactivate)))
        fprintf(stderr, "[portal] deactivated at exit%s\n",
            g_async->Drain(std::chrono::milliseconds(250)) ? "" : " (not sent in time)");
}

bool PortalIsMixed() { return g_mixed != nullptr; }

bool PortalSlotIsReal(int slot) { return g_mixed != nullptr && g_mixed->IsRealSlot(slot); }

bool PortalSeatWritable(int) { return true; }

int PortalOnlineSlot(int, int) { return -1; }

void PortalSetKeepRealCopies(bool on) { g_keepRealCopies = on; }

bool PortalKeepsRealCopies() { return g_copies != nullptr; }

std::vector<PortalRealChoice> PortalRealChoices()
{
    return g_copies != nullptr ? g_copies->Choices() : std::vector<PortalRealChoice>{};
}

void PortalChooseReal(const std::string& path, bool keepToy)
{
    if (g_copies != nullptr)
        g_copies->Choose(path, keepToy);
}

uint64_t PortalRealWriteFailures() { return g_copies != nullptr ? g_copies->Failures() : 0; }

std::string PortalSessionFolder() { return datadir::Text(localportal::SessionFolder(ARKEYAN_GAME_ID)); }

std::string PortalSlotFigure(int slot)
{
    std::lock_guard lock(g_sessionMutex);
    return g_session != nullptr && slot >= 0 && slot < PortalSlotCount && !PortalSlotIsReal(slot)
               ? g_session->SlotPath(slot)
               : std::string();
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
    return g_session != nullptr && std::none_of(changes.begin(), changes.end(), [](const PortalFigureChange& change) {
        return PortalSlotIsReal(change.slot);
    }) && g_session->Replace(changes);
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

PortalRealState PortalReal()
{
    if (g_async == nullptr)
        return {};
    const auto [id, length] = g_observed.Id();
    return RealPortalState(g_async->IsConnected(), ARKEYAN_GAME_ID, id.data(), length);
}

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
