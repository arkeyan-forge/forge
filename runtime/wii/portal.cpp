#include "wii/portal.h"
#include "host/collection/datadir.h"
#include "host/env.h"
#include "host/portal.h"
#include "host/portal_async.h"
#include "wii/os.h"
#include "wii/portal_session.h"
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_timer.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>

namespace
{
    std::unique_ptr<wii::portal::Session> g_session; // the emulated portal; null with a real one or none
    std::unique_ptr<PortalBackend> g_device;         // a real portal

    // What the title saw of the portal (PortalSeen, PortalLight, PortalResets). Under g_mutex.
    // shortcut: the protocol half of host/portal.cpp's ObserveReport and ObserveCommand, copied (without the Xbox's
    // speaker and real-portal model); share it once the Toy Box builds without the Xbox host (#388).
    std::mutex g_mutex;
    PortalSlotSeen g_seen[PortalSlotCount];
    PortalLightState g_light;
    uint64_t g_resets = 0;

    void ObserveReport(const uint8_t* report, size_t size)
    {
        const uint64_t now = SDL_GetTicksNS();
        std::lock_guard lock(g_mutex);
        if (size >= 5 && report[0] == 'S')
        {
            const uint32_t status = uint32_t(report[1] | report[2] << 8 | report[3] << 16 | uint32_t(report[4]) << 24);
            for (int slot = 0; slot < PortalSlotCount; slot++)
            {
                const uint32_t bits = status >> (slot * 2) & 3;
                const bool present = (bits & 1) != 0;
                if (present && (!g_seen[slot].present || (bits & 2) != 0))
                    g_seen[slot] = { true, now };
                else if (!present && g_seen[slot].present)
                    g_seen[slot] = {};
            }
        }
        else if (size >= 3 + FigureBlockSize && report[0] == 'Q' && (report[1] & 0xF0) == 0x10)
        {
            const int slot = report[1] & 0x0F;
            const size_t block = report[2];
            if (block < FigureBlockCount)
            {
                memcpy(g_seen[slot].data.data() + block * FigureBlockSize, report + 3, FigureBlockSize);
                g_seen[slot].blocks |= uint64_t(1) << block;
                g_seen[slot].lastRead = now;
                if (block == 0)
                    g_seen[slot].headRead = now;
            }
        }
    }

    void ObserveCommand(const uint8_t* command, size_t size)
    {
        std::lock_guard lock(g_mutex);
        if (size >= 1 && command[0] == 'R')
            g_resets++;
        else if (size >= 1 && command[0] == 'C')
        {
            uint8_t colour[3] = {};
            memcpy(colour, command + 1, std::min<size_t>(size - 1, 3));
            g_light.set = true;
            g_light.r = colour[0];
            g_light.g = colour[1];
            g_light.b = colour[2];
            g_light.changed = SDL_GetTicksNS();
            g_light.commands++;
        }
        else if (size >= 3 + FigureBlockSize && command[0] == 'W')
        {
            const int slot = command[1] & 0x0F;
            const size_t block = command[2];
            if (block < FigureBlockCount && (g_seen[slot].blocks >> block & 1) != 0)
                memcpy(g_seen[slot].data.data() + block * FigureBlockSize, command + 3, FigureBlockSize);
        }
    }

    // The portal the game's USB HID device reaches, its traffic observed on the way.
    class ObservedPortal final : public PortalBackend
    {
    public:
        PortalBackend* inner = nullptr;
        const char* Name() const override { return inner->Name(); }
        bool IsConnected() override { return inner->IsConnected(); }
        bool IsOpen() override { return inner->IsOpen(); }
        bool Write(const uint8_t* command, size_t size) override
        {
            ObserveCommand(command, size);
            return inner->Write(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            const size_t size = inner->Read(report, capacity);
            ObserveReport(report, size);
            return size;
        }
        bool TakesSound() override { return inner->TakesSound(); }
        bool WriteSound(const uint8_t* block, size_t size) override { return inner->WriteSound(block, size); }
    };
    ObservedPortal g_observed;

    void Attach(PortalBackend* backend)
    {
        g_observed.inner = backend;
        wii::SetHidPortal(backend != nullptr ? &g_observed : nullptr);
    }

    // Figures placed with the add key: index in the collection's listing and the slot it went to (host/portal.cpp).
    int g_hotkeyFigure = -1;
    int g_hotkeySlot = -1;
    std::atomic<int> g_addKey{ SDL_SCANCODE_F7 }, g_clearKey{ SDL_SCANCODE_F8 };

    bool SDLCALL OnHostEvent(void*, SDL_Event* event)
    {
        if (event->type != SDL_EVENT_KEY_DOWN || event->key.repeat)
            return true;
        if (int(event->key.scancode) == g_addKey)
            PortalPlaceNextFigure();
        else if (int(event->key.scancode) == g_clearKey)
            PortalRemoveAllFigures();
        return true;
    }
}

namespace wii::portal
{
    void Start()
    {
        g_session.reset();
        g_device.reset();
        g_hotkeySlot = -1;
        const char* choice = arkeyanenv::Get("ARKEYAN_PORTAL");
        const std::string mode = choice != nullptr ? choice : "auto";
        if (mode == "none")
        {
            Attach(nullptr);
            fprintf(stderr, "[portal] disabled\n");
            return;
        }
        if (mode == "auto" || mode == "real" || mode == "hid")
        {
            auto device = CreateHidPortal();
            const bool connected = device != nullptr && device->IsConnected();
            if (device != nullptr && (connected || mode != "auto"))
            {
                g_device = std::make_unique<AsyncPortal>(std::move(device), connected);
                Attach(g_device.get());
                fprintf(stderr, "[portal] hid%s\n", connected ? "" : " (waiting for a portal)");
                return;
            }
            if (mode != "auto")
            {
                Attach(nullptr);
                fprintf(stderr, "[portal] hid unavailable\n");
                return;
            }
        }
        g_session = std::make_unique<Session>(SessionFolder(ARKEYAN_GAME_ID), CollectionFolder());
        g_session->Start(arkeyanenv::Get("ARKEYAN_PORTAL_PLACE"));
        Attach(&g_session->Backend());
        fprintf(stderr, "[portal] emulated\n");
    }
}

// host/portal.h on the Wii host: the emulated portal is wii::portal::Session; online play, the mixed portal and the
// copies of real toys do not exist here, so their functions answer none.
bool PortalIsEmulated() { return g_session != nullptr; }
bool PortalIsConnected() { return g_observed.inner != nullptr && g_observed.inner->IsConnected(); }
int PortalPlaceFigure(const std::string& path) { return PortalPlaceFigureAt(path, -1); }
int PortalPlaceFigureAt(const std::string& path, int slot) { return g_session ? g_session->Place(path, slot) : -1; }
bool PortalReplaceFigures(const std::vector<PortalFigureChange>& changes)
{
    return g_session != nullptr && g_session->Replace(changes);
}
void PortalRemoveFigure(int slot)
{
    if (g_session != nullptr)
        g_session->Remove(slot);
}
std::string PortalSlotFigure(int slot) { return g_session ? g_session->SlotPath(slot) : std::string(); }
std::string PortalSessionFolder() { return datadir::Text(wii::portal::SessionFolder(ARKEYAN_GAME_ID)); }

void PortalRemoveAllFigures()
{
    if (g_session == nullptr)
        return;
    std::vector<PortalFigureChange> changes;
    for (int slot = 0; slot < PortalSlotCount; slot++)
        changes.push_back({ slot, {} });
    g_session->Replace(changes);
    g_hotkeySlot = -1;
    fprintf(stderr, "[portal] removed every figure\n");
}

void PortalPlaceNextFigure()
{
    if (g_session == nullptr)
        return;
    std::vector<std::string> figures;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(g_session->Collection(), error))
    {
        std::string extension = entry.path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](char c) { return char(tolower(c)); });
        if (extension == ".sky" || extension == ".bin" || extension == ".dmp")
            figures.push_back(datadir::Text(entry.path()));
    }
    if (figures.empty())
    {
        fprintf(stderr, "[portal] no figure dumps (.sky/.bin/.dmp) in %s\n",
            datadir::Text(g_session->Collection()).c_str());
        return;
    }
    std::sort(figures.begin(), figures.end());
    g_hotkeyFigure = (g_hotkeyFigure + 1) % int(figures.size());
    if (g_hotkeySlot < 0)
        g_hotkeySlot = PortalPlaceFigure(figures[size_t(g_hotkeyFigure)]);
    else
        PortalReplaceFigures({ { g_hotkeySlot, figures[size_t(g_hotkeyFigure)] } });
}

// Also starts listening for the keys (SDL's event watch, as the Xbox host's PortalInit): call once SDL's video is up.
void PortalSetHotkeys(int addScancode, int clearScancode)
{
    g_addKey = addScancode;
    g_clearKey = clearScancode;
    static const bool watching = SDL_AddEventWatch(OnHostEvent, nullptr);
    (void)watching;
}

PortalSlotSeen PortalSeen(int slot)
{
    std::lock_guard lock(g_mutex);
    return slot >= 0 && slot < PortalSlotCount ? g_seen[slot] : PortalSlotSeen{};
}
PortalLightState PortalLight()
{
    std::lock_guard lock(g_mutex);
    return g_light;
}
uint64_t PortalResets()
{
    std::lock_guard lock(g_mutex);
    return g_resets;
}

bool PortalIsMixed() { return false; }
bool PortalSlotIsReal(int) { return false; }
bool PortalKeepsRealCopies() { return false; }
std::vector<PortalRealChoice> PortalRealChoices() { return {}; }
void PortalChooseReal(const std::string&, bool) {}
uint64_t PortalRealWriteFailures() { return 0; }
bool PortalSeatWritable(int) { return true; }
int PortalOnlineSlot(int, int) { return -1; }

// The host's USB backends (Linux, Windows) log the portal's reports when asked, as on the Xbox host (host/portal.cpp).
bool PortalLogEnabled()
{
    static const bool enabled = arkeyanenv::Get("ARKEYAN_PORTAL_LOG") != nullptr;
    return enabled;
}
