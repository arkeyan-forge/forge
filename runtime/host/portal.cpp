#include "host/portal.h"
#include "host/portal_async.h"
#include "host/portal_backend.h"
#include "host/portal_identity.h"
#include "host/portal_online_toys.h"
#include "host/portal_speaker.h"
#include "host/portal_stall.h"
#include "host/portal_toys.h"
#include "host/toybox_link.h"
#include "host/portal_traffic.h"
#include "host/collection/collection.h"
#include "host/collection/datadir.h"
#include "host/collection/seat_slots.h"
#include "host/figures/figure_tag.h"
#include "kernel/objects.h"
#include "netplay/clock.h"
#include "netplay/session_runtime.h"
#include <filesystem>
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "env.h"

namespace
{
    std::mutex g_mutex;
    PortalBackend* g_backend;   // chosen once by PortalInit, kept until exit
    EmulatedPortal* g_emulated; // g_backend when the portal is emulated; the virtual seats of a mixed portal
    MixedPortal* g_mixed;       // g_backend when a real portal is plugged in: its toys and the virtual seats
    AsyncPortal* g_async;       // the real portal's device: behind g_mixed, alone, or the online toys'
    // A real portal is there (alone, or mixed with the virtual seats).
    bool Real() { return g_emulated == nullptr || g_mixed != nullptr; }
    const bool g_log = arkeyanenv::Get("ARKEYAN_PORTAL_LOG") != nullptr;

    constexpr const char* GameId = ARKEYAN_GAME_ID;

    struct OnlineFigure
    {
        bool host = false;
        uint64_t id = 0;
        std::string path, source;
        bool announced = false;
        // The guest's own figure at the last checkpoint both games agreed on (its bytes when sent, at first), what a
        // desync gives back; `posted` waits for the hash check. `read`: its copy was read since it left the portal.
        FigureData agreed{};
        std::optional<FigureData> posted{};
        bool read = false, rolledBack = false;
    };
    std::mutex g_onlineMutex;
    std::vector<OnlineFigure> g_onlineFigures;
    std::array<std::string, PortalSlotCount> g_onlinePlanned;
    std::array<uint8_t, PortalSlotCount> g_onlinePlayers{};
    uint32_t g_onlinePlayerOne = 0; // the slots of Player 1's Skylander seat (not its vehicle)
    std::array<std::array<int, 2>, PortalSlotCount> g_onlineSlots{};
    uint64_t g_nextFigure = 0;
    // The real portal beside the session's emulated one: its toys in play, their slots, and the portal itself.
    OnlineToys* g_onlineToys;       // kept until exit
    PortalBackend* g_onlineDevice;
    std::atomic<uint32_t> g_onlineReal{ 0 };
    // The figure the online room put on each slot: it gives its seat to a real toy, unlike one put on since.
    std::array<std::string, PortalSlotCount> g_onlineRoom;
    bool g_onlineDesync = false;
    bool g_restoring;

    OnlineFigure* OnlineFind(bool host, uint64_t id)
    {
        for (auto& figure : g_onlineFigures)
            if (figure.host == host && figure.id == id)
                return &figure;
        return nullptr;
    }

    std::string OnlinePath(bool host, uint64_t id)
    {
        return datadir::Text(std::filesystem::path(PortalSessionFolder()) / "online-figures" /
                             (std::string(host ? "1-" : "2-") + std::to_string(id) + ".sky"));
    }

    bool InCollection(const std::string& path);
    bool LockForSlot(const std::string& path);

    // After a desync the guest's game is known wrong: its figure goes back to the last agreed checkpoint, in the
    // session's copy (the launcher copies it back) and in the player's file.
    bool RollBack(const OnlineFigure& figure)
    {
        return SaveFigure(figure.path, figure.agreed) && SaveFigure(figure.source, figure.agreed);
    }

    // `real`: for a toy of the real portal; any other change leaves its slots alone.
    bool QueueOnlineLocked(const std::vector<PortalFigureChange>& changes, bool real = false)
    {
        if (changes.empty() || changes.size() > PortalSlotCount)
        {
            fprintf(stderr, "[portal] online: change refused: %zu slots changed at once\n", changes.size());
            return false;
        }
        std::array<netplay::PortalEvent, PortalSlotCount> events{};
        const size_t previousSize = g_onlineFigures.size();
        std::vector<std::string> acquired;
        const auto refuse = [&](const char* why, const std::string& figure = {}) {
            fprintf(
                stderr, "[portal] online: change refused: %s%s%s\n", why, figure.empty() ? "" : ": ", figure.c_str());
            for (const auto& path : acquired)
                collection::Unlock(path);
            for (size_t index = previousSize; index < g_onlineFigures.size(); ++index)
            {
                std::error_code error;
                std::filesystem::remove(g_onlineFigures[index].path, error);
            }
            g_onlineFigures.resize(previousSize);
            return false;
        };
        uint32_t used = 0;
        size_t count = 0;
        for (const auto& change : changes)
        {
            if (change.slot < 0 || change.slot >= PortalSlotCount || (used >> change.slot & 1))
                return refuse("no such slot, or the same slot twice");
            if (!netplay::SeatAllowed(netplay::Hosting(), g_onlinePlayers[change.slot]))
                return refuse(("slot " + std::to_string(change.slot) + " belongs to the other player").c_str());
            if (!real && (g_onlineReal >> change.slot & 1) != 0)
                return refuse(("slot " + std::to_string(change.slot) + " holds a real figure").c_str());
            used |= uint32_t(1) << change.slot;
            auto& event = events[count++];
            event.slot = uint8_t(change.slot);
            if (change.path.empty())
                continue;
            OnlineFigure* known = nullptr;
            for (auto& figure : g_onlineFigures)
                if (figure.host == netplay::Hosting() && figure.source == change.path)
                    known = &figure;
            if (known)
            {
                event.figure = known->id;
                if (!known->announced)
                {
                    event.hasDump = true;
                    if (!LoadFigure(known->path, event.dump))
                        return refuse("the session's copy of the figure cannot be read", known->path);
                }
            }
            else
            {
                FigureData data;
                if (g_onlineFigures.size() >= 4096)
                    return refuse("4096 figures already sent this session");
                if (!LoadFigure(change.path, data))
                    return refuse("the figure cannot be read", change.path);
                if (!real)
                    figures::MendVirtualToy(data);
                if (InCollection(change.path))
                {
                    const bool mine = collection::GetLock(change.path).mine;
                    if (!LockForSlot(change.path))
                        return refuse("the figure is in use by another game", change.path);
                    if (!mine)
                        acquired.push_back(change.path);
                }
                event.figure = ++g_nextFigure;
                event.hasDump = true;
                event.dump = data;
                const auto path = OnlinePath(netplay::Hosting(), event.figure);
                std::error_code error;
                std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
                if (error || !WriteNewFigure(path, data))
                    return refuse("the session's copy cannot be written", path);
                g_onlineFigures.push_back({ netplay::Hosting(), event.figure, path, change.path });
                g_onlineFigures.back().agreed = data;
            }
        }
        for (size_t index = 0; index < count; ++index)
            for (size_t before = 0; before < index; ++before)
                if (events[index].figure && events[index].figure == events[before].figure)
                    events[index].hasDump = false;
        events[count - 1].last = true;
        if (!netplay::QueuePortalEvents(std::span(events).first(count)))
            return refuse("the session did not take the change (not connected, or its queue is full)");
        for (size_t index = 0; index < count; ++index)
        {
            const auto& change = changes[index];
            g_onlinePlanned[change.slot] = change.path;
            g_onlineRoom[change.slot] = g_restoring ? change.path : std::string();
            if (!change.path.empty() && InCollection(change.path))
                collection::Touch(change.path, GameId); // the quick swap wheel fills from these recents
            if (auto* figure = OnlineFind(netplay::Hosting(), events[index].figure))
                figure->announced = true;
        }
        return true;
    }

    bool QueueOnline(const std::vector<PortalFigureChange>& changes)
    {
        std::lock_guard lock(g_onlineMutex);
        return QueueOnlineLocked(changes);
    }

    PortalTraffic g_traffic; // under g_mutex

    // A real portal's id, from its answer to 'R' (the speaker's route). Under g_mutex.
    uint8_t g_realId[4];
    size_t g_realIdLength;

    // The "Portal sound" switch.
    std::atomic<bool> g_sound{ true };
    // Answers the runtime gives in place of a real portal (Read returns them first). Under g_mutex.
    std::deque<std::array<uint8_t, 32>> g_answers;
    // Where the speaker's blocks went last (logged when it changes). Under g_mutex.
    SpeakerRoute g_speakerRoute = SpeakerRoute::Off;
    bool g_speakerRouted = false;

    // A real portal's answer to 'R': its model, once per distinct id.
    void ObserveReset(const uint8_t* report, size_t size)
    {
        uint8_t id[4];
        size_t length;
        if (!PortalIdFromReset(report, size, id, length) ||
            (length == g_realIdLength && memcmp(g_realId, id, length) == 0))
            return;
        memcpy(g_realId, id, length);
        g_realIdLength = length;
        fprintf(stderr, "[portal] model: %s\n", DescribePortal(GameId, id, length).c_str());
        std::string reason;
        PortalVerdict verdict = PortalVerdictFor(GameId, id, length, &reason);
        if (verdict == PortalVerdict::Rejected || verdict == PortalVerdict::Warns)
            fprintf(stderr, "[portal] warning: this portal may not work with this game: %s\n", reason.c_str());
    }

    void ObserveReport(const uint8_t* report, size_t size)
    {
        if (Real() && size > 0 && report[0] == 'R')
            ObserveReset(report, size);
        if (g_traffic.Report(report, size, SDL_GetTicksNS()) != 0)
            HostSpeakerStream().Flush();
    }

    // `M` turns the speaker on (a new line: the decoder starts over) or off (what is queued plays out).
    void ObserveCommand(const uint8_t* command, size_t size)
    {
        g_traffic.Command(command, size, SDL_GetTicksNS());
        if (size >= 2 && command[0] == 'M')
        {
            if (command[1] != 0)
                HostSpeakerStream().Start();
            else
                HostSpeakerStream().Stop();
        }
    }

    // Figures placed with the F7 hotkey: index in the folder listing and the slot it went to.
    int g_hotkeyFigure = -1;
    int g_hotkeySlot = -1;

    // The collection shared with the launcher and the other games (docs/runtime/host/collection.md): ARKEYAN_COLLECTION, ARKEYAN_FIGURES,
    // else <user data>/Skylanders/Collection.
    std::string FigureFolder() { return collection::Folder(); }

    // [portal] keep_real_copies: the collection's side of a mixed portal's copies (collection.h, "Copies of real toys").
    // Called under the mixed portal's lock; the Toy Box's choices come from its own thread.
    class CollectionCopies final : public RealCopies
    {
    public:
        bool Unchanged(const FigureData& head) override
        {
            std::lock_guard lock(m_mutex);
            const bool waiting = std::any_of(m_choices.begin(), m_choices.end(),
                [&](const Choice& choice) { return ToyKey(choice.toy) == ToyKey(head); });
            return !waiting && collection::RealCopyUnchanged(head);
        }
        Plan Placed(const FigureData& toy) override
        {
            std::lock_guard lock(m_mutex);
            std::string error;
            collection::RealCopy copy;
            auto waiting = std::find_if(m_choices.begin(), m_choices.end(),
                [&](const Choice& choice) { return ToyKey(choice.toy) == ToyKey(toy); });
            if (waiting != m_choices.end())
            {
                if (!waiting->chosen)
                    return Wait();
                copy = collection::ChooseRealCopy(waiting->path, toy, waiting->keepToy, &error);
                fprintf(stderr, "[portal] real toy copy: %s, the player kept the %s\n", waiting->path.c_str(),
                    waiting->keepToy ? "toy's progress" : "copy's progress");
                m_choices.erase(waiting);
            }
            else
            {
                copy = collection::SyncRealCopy(toy, &error);
                if (copy.side == collection::RealSide::Both)
                {
                    fprintf(stderr, "[portal] real toy copy: %s and its toy both changed, waiting for the player\n",
                        copy.path.c_str());
                    m_choices.push_back({ copy.path, toy });
                    return Wait();
                }
            }
            if (copy.path.empty() || !collection::Lock(copy.path, GameId))
            {
                fprintf(stderr, "[portal] real toy copy: none (%s), the toy is played directly\n",
                    error.empty() ? "in use" : error.c_str());
                return {};
            }
            collection::Touch(copy.path, GameId);
            m_onPortal[ToyKey(toy)] = copy.path;
            std::vector<std::string> inPlay;
            inPlay.reserve(m_onPortal.size());
            for (const auto& [key, path] : m_onPortal)
                inPlay.push_back(path);
            if (const std::string other = collection::PairRealHalves(copy.path, inPlay); !other.empty())
                fprintf(
                    stderr, "[portal] real toy copy: %s and %s are one swapper\n", copy.path.c_str(), other.c_str());
            static constexpr const char* Sides[] = { "made", "in sync", "updated from the toy", "ahead of the toy",
                "both changed" };
            fprintf(stderr, "[portal] real toy copy: %s, %s (%d block(s) to write to the toy)\n", copy.path.c_str(),
                Sides[int(copy.side)], int(std::popcount(copy.write)));
            Plan plan;
            plan.kind = Plan::Kind::Play;
            plan.image = copy.image;
            plan.write = copy.write;
            return plan;
        }
        void Saved(const FigureData& image) override
        {
            const std::string path = PathOf(image);
            if (!path.empty() && !collection::WriteRealCopy(path, image))
                fprintf(stderr, "[portal] cannot save the real toy copy %s\n", path.c_str());
        }
        void ToyWrote(const FigureData& image, int block, bool confirmed) override
        {
            if (!confirmed)
                m_failures++;
            if (const std::string path = PathOf(image); !path.empty())
                collection::RealCopyWritten(path, image, block, confirmed);
        }
        void Lifted(const FigureData& image) override
        {
            std::lock_guard lock(m_mutex);
            if (auto found = m_onPortal.find(ToyKey(image)); found != m_onPortal.end())
            {
                collection::Unlock(found->second);
                m_onPortal.erase(found);
            }
        }
        void UnlockAll()
        {
            std::lock_guard lock(m_mutex);
            for (const auto& [key, path] : m_onPortal)
                collection::Unlock(path);
        }
        std::vector<PortalRealChoice> Choices()
        {
            std::lock_guard lock(m_mutex);
            std::vector<PortalRealChoice> choices;
            for (const Choice& choice : m_choices)
            {
                if (!choice.chosen)
                    choices.push_back({ choice.path, choice.toy });
            }
            return choices;
        }
        void Choose(const std::string& path, bool keepToy)
        {
            std::lock_guard lock(m_mutex);
            for (Choice& choice : m_choices)
            {
                if (choice.path == path)
                {
                    choice.chosen = true;
                    choice.keepToy = keepToy;
                }
            }
        }
        uint64_t Failures() const { return m_failures; }
        // Under Placed's mutex, so a real toy and an emulated slot never both take the file: one writer each.
        bool LockForSlot(const std::string& path)
        {
            std::lock_guard lock(m_mutex);
            for (const auto& [key, held] : m_onPortal)
            {
                if (held == path)
                    return false;
            }
            return collection::Lock(path, GameId);
        }

    private:
        struct Choice
        {
            std::string path;
            FigureData toy;
            bool chosen = false, keepToy = false;
        };
        static Plan Wait()
        {
            Plan plan;
            plan.kind = Plan::Kind::Wait;
            return plan;
        }
        std::string PathOf(const FigureData& image)
        {
            std::lock_guard lock(m_mutex);
            auto found = m_onPortal.find(ToyKey(image));
            return found != m_onPortal.end() ? found->second : std::string();
        }
        std::mutex m_mutex;
        std::map<uint64_t, std::string> m_onPortal; // the copies in play, locked
        std::vector<Choice> m_choices;
        std::atomic<uint64_t> m_failures{ 0 };
    };
    bool g_keepRealCopies = false;
    CollectionCopies* g_copies; // with a mixed portal and the setting on; kept until exit

    // A collection figure taken for an emulated slot: refused while it is a real toy's copy in play.
    bool LockForSlot(const std::string& path)
    {
        return g_copies != nullptr ? g_copies->LockForSlot(path) : collection::Lock(path, GameId);
    }

    // Figures of the collection are locked while on the portal, so that the launcher leaves them alone.
    bool InCollection(const std::string& path) { return path.rfind(collection::Folder() + "/", 0) == 0; }

    std::string FigurePath(const std::string& name)
    {
        bool absolute = !name.empty() && (name[0] == '/' || name[0] == '\\' || (name.size() > 1 && name[1] == ':'));
        return absolute ? name : FigureFolder() + "/" + name;
    }

    // Figure dumps in the folder, sorted by name.
    std::vector<std::string> ListFigures()
    {
        std::vector<std::string> figures;
        std::string folder = FigureFolder();
        int count = 0;
        if (char** names = SDL_GlobDirectory(folder.c_str(), "*", SDL_GLOB_CASEINSENSITIVE, &count))
        {
            for (int i = 0; i < count; i++)
            {
                std::string name = names[i];
                std::string extension = name.size() > 4 ? name.substr(name.size() - 4) : "";
                std::transform(
                    extension.begin(), extension.end(), extension.begin(), [](char c) { return char(tolower(c)); });
                if (extension == ".sky" || extension == ".bin" || extension == ".dmp")
                {
                    std::string path = folder;
                    path += '/';
                    path += name;
                    figures.push_back(std::move(path));
                }
            }
            SDL_free(reinterpret_cast<void*>(names));
        }
        std::sort(figures.begin(), figures.end());
        return figures;
    }

    // The emulated portal's figures from one session to the next: "<slot> <path>" lines in portal.txt in the save
    // folder (ARKEYAN_SAVE_DIR, else the user's data folder: LocalState on the Xbox), rewritten at every change.
    std::string StatePath()
    {
        std::string folder = PortalSessionFolder();
        return folder.empty() ? std::string("portal.txt") : folder + "/portal.txt";
    }

    void SaveState()
    {
        if (netplay::Online() || g_emulated == nullptr || g_restoring ||
            g_mixed != nullptr) // mixed: the virtual seats last one session
            return;
        std::string text;
        for (int slot = 0; slot < EmulatedPortal::SlotCount; slot++)
        {
            std::string path = g_emulated->SlotPath(slot);
            if (!path.empty() && !PortalSlotIsReal(slot))
                text += std::to_string(slot) + " " + path + "\n";
        }
        std::string state = StatePath();
        if (!SDL_SaveFile(state.c_str(), text.data(), text.size()))
            fprintf(stderr, "[portal] cannot write %s\n", state.c_str());
    }

    int Place(const std::string& path, int slot);

    void RestoreState()
    {
        std::string state = StatePath();
        size_t size = 0;
        char* text = static_cast<char*>(SDL_LoadFile(state.c_str(), &size));
        if (text == nullptr)
        {
            fprintf(stderr, "[portal] empty at start (no %s yet)\n", state.c_str());
            return;
        }
        std::string lines(text, size);
        SDL_free(text);
        int restored = 0;
        g_restoring = true;
        for (size_t begin = 0; begin < lines.size();)
        {
            size_t end = std::min(lines.find('\n', begin), lines.size());
            std::string line = lines.substr(begin, end - begin);
            size_t space = line.find(' ');
            // Paths of an older build's figure folder lead to their copies in the collection.
            if (space != std::string::npos &&
                Place(collection::MigratedPath(line.substr(space + 1)), atoi(line.c_str())) >= 0)
                restored++;
            begin = end + 1;
        }
        g_restoring = false;
        fprintf(stderr, "[portal] %d figure(s) back on the portal from %s\n", restored, state.c_str());
    }

    // "new:<toy type>[:<variant>]" creates a never-played figure of that toy in the folder (once) and places it; the
    // variant is hexadecimal ("new:100:1206" is a LightCore Jet-Vac).
    void PlaceStartupFigure(const std::string& entry)
    {
        std::string path = FigurePath(entry);
        if (entry.rfind("new:", 0) == 0)
        {
            int toyType = atoi(entry.c_str() + 4);
            size_t colon = entry.find(':', 4);
            unsigned variant =
                colon == std::string::npos ? 0 : unsigned(strtoul(entry.c_str() + colon + 1, nullptr, 16));
            char suffix[16] = "";
            if (variant != 0)
                snprintf(suffix, sizeof(suffix), "_%X", variant);
            path = FigurePath("new_" + std::to_string(toyType) + suffix + ".sky");
            SDL_PathInfo info;
            if (!SDL_GetPathInfo(path.c_str(), &info))
            {
                FigureData data = CreateBlankFigure(uint16_t(toyType), uint16_t(variant));
                SDL_CreateDirectory(FigureFolder().c_str());
                if (!SDL_SaveFile(path.c_str(), data.data(), data.size()))
                    fprintf(stderr, "[portal] cannot create %s\n", path.c_str());
            }
        }
        PortalPlaceFigure(path);
    }
}

void PortalPlaceNextFigure()
{
    std::vector<std::string> figures = ListFigures();
    if (figures.empty())
    {
        fprintf(stderr, "[portal] no figure dumps (.sky/.bin/.dmp) in %s\n", FigureFolder().c_str());
        return;
    }

    g_hotkeyFigure = (g_hotkeyFigure + 1) % int(figures.size());
    if (g_hotkeySlot < 0)
        g_hotkeySlot = PortalPlaceFigure(figures[g_hotkeyFigure]);
    else
        PortalReplaceFigures({ { g_hotkeySlot, figures[g_hotkeyFigure] } });
}

namespace
{
    // F7 swaps the hotkey figure for the next dump of the folder, F8 takes every figure off the portal (PortalSetHotkeys).
    std::atomic<int> g_addKey{ SDL_SCANCODE_F7 }, g_clearKey{ SDL_SCANCODE_F8 };

    bool SDLCALL OnHostEvent(void*, SDL_Event* event)
    {
        // A key set to none is SDL_SCANCODE_UNKNOWN: never a hotkey.
        if (event->type != SDL_EVENT_KEY_DOWN || event->key.repeat || event->key.scancode == SDL_SCANCODE_UNKNOWN)
            return true;

        if (int(event->key.scancode) == g_addKey)
        {
            PortalPlaceNextFigure();
        }
        else if (int(event->key.scancode) == g_clearKey)
        {
            PortalRemoveAllFigures();
        }
        return true;
    }

    int Place(const std::string& name, int wanted)
    {
        // A name alone is a figure of the folder (the scripts' "place=<name>"), as for ARKEYAN_PORTAL_PLACE.
        std::error_code ignored; // a name no file can have, or a folder it may not look into: not a file
        const std::string path = std::filesystem::exists(name, ignored) ? name : FigurePath(name);
        if (netplay::Online())
        {
            std::lock_guard lock(g_onlineMutex);
            int slot = wanted;
            if (slot < 0 || slot >= PortalSlotCount || !g_onlinePlanned[slot].empty())
            {
                slot = -1;
                for (int i = 0; i < PortalSlotCount && slot < 0; ++i)
                    if (netplay::SeatAllowed(netplay::Hosting(), g_onlinePlayers[i]) && g_onlinePlanned[i].empty())
                        slot = i;
            }
            return slot >= 0 && QueueOnlineLocked({ { slot, path } }) ? slot : -1;
        }
        if (g_emulated == nullptr)
            return -1;

        FigureData data;
        if (!LoadFigure(path, data))
        {
            fprintf(stderr, "[portal] %s is not a figure dump (1 KB tag image)\n", path.c_str());
            return -1;
        }
        // A toy made by an older build: the game sees it mended, and the file is when the game first writes it.
        if (figures::MendVirtualToy(data))
            fprintf(stderr, "[portal] %s: the 2016 sector keys of a virtual toy set\n", path.c_str());

        bool locked = InCollection(path);
        if (locked && !LockForSlot(path))
        {
            fprintf(stderr, "[portal] %s is in use by %s\n", path.c_str(), collection::GetLock(path).game.c_str());
            return -1;
        }
        int slot = g_emulated->Place(data, path, wanted);
        uint16_t toyType = uint16_t(data[0x10] | data[0x11] << 8);
        fprintf(stderr, "[portal] placed %s (toy type %u) in slot %d\n", path.c_str(), toyType, slot);
        if (locked && slot < 0)
            collection::Unlock(path);
        else if (locked)
            collection::Touch(path, GameId);
        SaveState();
        return slot;
    }
}

static bool ReplaceFigures(const std::vector<PortalFigureChange>& changes, bool real);

namespace
{
    // keep_real_copies online. The online room may have put the toy's own copy on the portal, as a file the launcher
    // writes back to the collection at the end: its progress goes into the copy before the toy takes over, and the file
    // follows the copy after, so that the launcher never puts an older state back.
    class SessionCopies final : public RealCopies
    {
    public:
        explicit SessionCopies(CollectionCopies& copies) : m_copies(copies) {}
        bool Unchanged(const FigureData& head) override { return m_copies.Unchanged(head); }
        Plan Placed(const FigureData& toy) override
        {
            const uint64_t key = ToyKey(toy);
            if (const auto played = Played(key))
                for (const auto& figure : collection::List())
                    if (FigureData copy; figure.realCopy && LoadFigure(figure.path, copy) && ToyKey(copy) == key &&
                                         copy != *played && !collection::GetLock(figure.path).locked)
                        collection::WriteRealCopy(figure.path, *played);
            Plan plan = m_copies.Placed(toy);
            if (plan.kind == Plan::Kind::Play)
            {
                std::lock_guard lock(g_onlineMutex);
                for (auto& figure : g_onlineFigures)
                    if (FigureData data; Room(figure) && LoadFigure(figure.path, data) && ToyKey(data) == key)
                        m_follow.emplace(std::exchange(figure.source, {}), key);
            }
            if (plan.kind == Plan::Kind::Play)
                Follow(plan.image);
            return plan;
        }
        void Saved(const FigureData& image) override
        {
            m_copies.Saved(image);
            Follow(image);
        }
        void ToyWrote(const FigureData& image, int block, bool confirmed) override
        {
            m_copies.ToyWrote(image, block, confirmed);
        }
        void Lifted(const FigureData& image) override { m_copies.Lifted(image); }

    private:
        // A figure file of the session's own, from the online room.
        static bool Room(const OnlineFigure& figure)
        {
            return figure.host == netplay::Hosting() && !figure.source.empty() && !InCollection(figure.source) &&
                   datadir::FromText(figure.source).parent_path() != datadir::FromText(figure.path).parent_path();
        }
        static std::optional<FigureData> Played(uint64_t key)
        {
            std::lock_guard lock(g_onlineMutex);
            for (const auto& figure : g_onlineFigures)
            {
                FigureData data, before;
                if (!Room(figure) || !LoadFigure(figure.path, data) || ToyKey(data) != key)
                    continue;
                if (const auto now = g_emulated->Data(figure.path))
                    data = *now;
                // Only what this session changed: the collection's copy can be newer than an unplayed figure.
                if (LoadFigure(figure.source, before) && before != data)
                    return data;
            }
            return std::nullopt;
        }
        void Follow(const FigureData& image)
        {
            for (const auto& [file, key] : m_follow)
                if (key == ToyKey(image) && !SaveFigure(file, image))
                    fprintf(stderr, "[portal] online: cannot update %s\n", file.c_str());
        }
        CollectionCopies& m_copies;
        std::map<std::string, uint64_t> m_follow; // the room's files of a toy's copy; the toys' thread only
    };

    // The real portal's toys on the session's seats. Once the other player has left, on the portal's directly.
    class OnlineSession final : public OnlineToys::Session
    {
    public:
        int Put(const std::string& file) override
        {
            const auto* game = collection::Catalogue::Get().FindGame(GameId);
            FigureData data;
            if (game == nullptr || !LoadFigure(file, data))
                return -1;
            std::lock_guard lock(g_onlineMutex);
            const bool online = netplay::Online();
            const auto use = [&](int slot) {
                const std::string path = online ? g_onlinePlanned[size_t(slot)] : g_emulated->SlotPath(slot);
                OnlineSlotUse held;
                if (FigureData there; !path.empty() && LoadFigure(path, there))
                    held.toy = collection::Catalogue::Get().Find(figures::ToyType(there));
                if (PortalSlotIsReal(slot) || g_emulated->Holds(slot) || !path.empty())
                    held.kind = PortalSlotIsReal(slot) || path != g_onlineRoom[size_t(slot)]
                                    ? OnlineSlotUse::Kind::Taken
                                    : OnlineSlotUse::Kind::Room;
                // Its removal is on its way to both games: free already.
                if (online && path.empty())
                    held = {};
                return held;
            };
            const std::vector<int> slots = ChooseOnlineSeat(
                *game, collection::Catalogue::Get().Find(figures::ToyType(data)),
                [&](int player) { return !online || netplay::SeatAllowed(netplay::Hosting(), uint8_t(player)); }, use);
            if (slots.empty())
                return -1;
            std::vector<PortalFigureChange> changes{ { slots[0], file } };
            for (size_t i = 1; i < slots.size(); i++)
                changes.push_back({ slots[i], {} });
            if (!(online ? QueueOnlineLocked(changes, true) : ReplaceFigures(changes, true)))
                return -1;
            g_onlineReal |= uint32_t(1) << slots[0];
            return slots[0];
        }
        bool TakeOff(int slot) override
        {
            std::lock_guard lock(g_onlineMutex);
            if (!(netplay::Online() ? QueueOnlineLocked({ { slot, {} } }, true)
                                    : ReplaceFigures({ { slot, {} } }, true)))
                return false;
            g_onlineReal &= ~(uint32_t(1) << slot);
            return true;
        }
        std::optional<FigureData> Image(const std::string& file) override
        {
            std::lock_guard lock(g_onlineMutex);
            std::string path = file;
            for (const auto& figure : g_onlineFigures)
                if (figure.host == netplay::Hosting() && figure.source == file)
                    path = figure.path;
            if (auto data = g_emulated->Data(path))
                return data;
            FigureData data;
            return LoadFigure(path, data) ? std::optional(data) : std::nullopt;
        }
    };

    // The real portal `mode` asks for; null: emulate one. Auto mode keeps a real portal only if one is plugged in now; a
    // forced one waits for it to be plugged in. Real mode takes whichever real portal is plugged in, else waits on the
    // first backend available.
    std::unique_ptr<PortalBackend> OpenPortal(const std::string& mode)
    {
        std::unique_ptr<PortalBackend> backend, waiting;
        if (mode == "stall")
            backend = std::make_unique<StallingPortal>();
        if (mode == "fake-real") // tests: a fake real portal (portal_backend.h)
            backend = CreateFakeRealPortal(arkeyanenv::Get("ARKEYAN_PORTAL_FAKE_REAL") != nullptr
                                               ? arkeyanenv::Get("ARKEYAN_PORTAL_FAKE_REAL")
                                               : "");
        if (mode == "auto" || mode == "real" || mode == "hid")
        {
            backend = CreateHidPortal();
            if (backend != nullptr && (mode == "auto" || mode == "real") && !backend->IsConnected())
            {
                if (mode == "real")
                    waiting = std::move(backend);
                backend.reset();
            }
        }
        if (backend == nullptr && (mode == "auto" || mode == "real" || mode == "usb"))
        {
            backend = CreateUsbPortal();
            if (backend == nullptr)
#ifdef _WIN32
                fprintf(stderr, "[portal] usb: neither winusb.dll nor Windows.Gaming.Input.Custom: no Xbox portal\n");
#else
                fprintf(stderr, "[portal] usb: libusb-1.0 not found, no Xbox 360 or Xbox One portal (install the "
                                "libusb-1.0 package; ARKEYAN_LIBUSB=<path> names another copy)\n");
#endif
            if (backend != nullptr && (mode == "auto" || (mode == "real" && waiting != nullptr)) &&
                !backend->IsConnected())
                backend.reset();
        }
        if (backend == nullptr)
            backend = std::move(waiting);
        return backend;
    }

    // Beside the session's emulated portal, on its own threads.
    void OpenOnlineToys(const std::string& mode)
    {
        std::unique_ptr<PortalBackend> device = OpenPortal(mode);
        if (device == nullptr)
            return;
        fprintf(stderr, "[portal] online: the toys of the %s portal go on this player's seats\n", device->Name());
        const bool connected = device->IsOpen();
        g_async = new AsyncPortal(std::move(device), connected);
        g_onlineDevice = g_async;
        RealCopies* copies = nullptr;
        if (g_keepRealCopies)
        {
            g_copies = new CollectionCopies;
            copies = new SessionCopies(*g_copies);
        }
        const std::string folder = datadir::Text(datadir::FromText(OnlinePath(netplay::Hosting(), 0)).parent_path());
        std::error_code error;
        std::filesystem::create_directories(datadir::FromText(folder), error);
        auto* toys = new OnlineToys(*g_onlineDevice, *new OnlineSession, folder, copies);
        std::lock_guard lock(g_mutex);
        g_onlineToys = toys;
        toys->Start();
    }
}

std::string PortalSessionFolder()
{
    if (const char* saves = arkeyanenv::Get("ARKEYAN_SAVE_DIR"))
        return saves;
    if (std::filesystem::path game = datadir::PlayerGame(ARKEYAN_GAME_ID); !game.empty()) // the player profile's seats
        return datadir::Text(game);
    return {};
}

void PortalInit()
{
    netplay::PrepareSessionSetup();
    const char* modeVariable = arkeyanenv::Get("ARKEYAN_PORTAL");
    std::string mode = modeVariable != nullptr ? modeVariable : "auto", realMode;
    if (netplay::Online())
    {
        // Both games must read the same portal at the same frames: the emulated one, whatever the hardware does.
        realMode = std::exchange(mode, "emulated");
        fprintf(stderr, "[portal] online session: the game reads the emulated portal\n");
        const auto* game = collection::Catalogue::Get().FindGame(GameId);
        for (auto& slots : g_onlineSlots)
            slots.fill(-1);
        int slot = 0;
        if (game)
            for (size_t index = 0; index < game->seats.size() && index < g_onlineSlots.size(); ++index)
            {
                const auto& seat = game->seats[index];
                const uint8_t player = uint8_t(seat.player);
                for (int half = 0; half < collection::SeatSlotCount(*game, index); ++half)
                {
                    slot = collection::SeatSlot(*game, index, half);
                    if (slot < 0 || slot >= PortalSlotCount)
                        break;
                    g_onlinePlayers[size_t(slot)] = player;
                    g_onlinePlayerOne |= player == 1 && collection::IsPlayerSeat(seat) ? uint32_t(1) << slot : 0;
                    g_onlineSlots[index][size_t(half)] = slot;
                    ++slot;
                }
            }
        // Which player puts figures in which slot: a change on another player's slot is refused.
        std::string owners;
        for (int i = 0; i < slot; ++i)
            owners += (i ? ", " : "") + std::to_string(i) + ":" +
                      (g_onlinePlayers[size_t(i)] ? "P" + std::to_string(g_onlinePlayers[size_t(i)]) : "host");
        fprintf(stderr, "[portal] online slots (%s): %s\n", netplay::Hosting() ? "hosting" : "joined", owners.c_str());
    }
    fprintf(stderr, "[portal] mode %s%s\n", mode.c_str(), modeVariable != nullptr ? " (ARKEYAN_PORTAL)" : "");
    if (mode == "none")
    {
        fprintf(stderr, "[portal] disabled\n");
        return;
    }

    std::unique_ptr<PortalBackend> backend = OpenPortal(mode);
    if (backend == nullptr)
    {
        if (mode == "auto")
            fprintf(stderr, "[portal] no real portal plugged in: emulating one\n");
        else if (mode != "emulated")
            fprintf(stderr, "[portal] %s portal unavailable, emulating one\n", mode.c_str());
        g_emulated = new EmulatedPortal;
        g_emulated->SetModel(EmulatedPortalModel(GameId));
        // Trap Team's portal thread reads until a read returns nothing: one status report per 8 ms (below Giants' 12 ms
        // poll) lets it finish and release the lock the main thread waits on.
        g_emulated->SetStatusInterval(std::chrono::milliseconds(8));
        // Online play: the poll that gets a status report is a matter of the game's virtual time, not of this computer's
        // speed (two replays of Giants read them at different polls on the host's clock).
        if (netplay::Enabled())
            g_emulated->SetClock([] { return std::chrono::nanoseconds(int64_t(GuestSystemTime()) * 100); });
        // Tests: another model from the table, by its id ("01 28", "0128"), to see what the game does with it.
        if (const char* wanted = arkeyanenv::Get("ARKEYAN_PORTAL_MODEL"))
        {
            uint8_t id[4];
            size_t length = 0;
            for (const char* p = wanted; *p != '\0' && length < 4;)
            {
                if (isspace(uint8_t(*p)))
                {
                    p++;
                    continue;
                }
                char byte[3] = { p[0], p[1], '\0' };
                id[length++] = uint8_t(strtoul(byte, nullptr, 16));
                p += p[1] != '\0' ? 2 : 1;
            }
            if (const PortalModel* model = FindPortalModel(id, length))
                g_emulated->SetModel(*model);
            else
                fprintf(stderr, "[portal] ARKEYAN_PORTAL_MODEL=%s is not in the table, kept the default\n", wanted);
        }
        backend.reset(g_emulated);
    }
    else
    {
        // Real portals: the device's I/O never runs on the title's threads (host/portal_async.h).
        bool connected = backend->IsOpen();
        auto async = std::make_unique<AsyncPortal>(std::move(backend), connected);
        g_async = async.get();
        backend = std::move(async);
        // With the Toy Box's virtual seats beside its toys (MixedPortal), unless ARKEYAN_PORTAL_VIRTUAL=0.
        if (const char* seats = arkeyanenv::Get("ARKEYAN_PORTAL_VIRTUAL");
            seats == nullptr || std::string(seats) != "0")
        {
            g_emulated = new EmulatedPortal;
            g_mixed = new MixedPortal(std::move(backend), *g_emulated);
            backend.reset(g_mixed);
            if (g_keepRealCopies)
            {
                g_copies = new CollectionCopies;
                g_mixed->SetCopies(g_copies);
            }
        }
    }
    g_backend = backend.release();
    fprintf(stderr, "[portal] %s portal\n", g_backend->Name());

    if (g_emulated == nullptr)
        return;

    if (g_mixed != nullptr)
        fprintf(stderr, "[portal] mixed: the real portal's toys and the Toy Box's virtual seats in one portal%s\n",
            g_copies != nullptr ? ", with a copy of each real toy" : "");
    else
        fprintf(stderr, "[portal] model: %s (emulated)\n",
            DescribePortal(GameId, g_emulated->Model().id, g_emulated->Model().idLength).c_str());
    fprintf(stderr, "[portal] figure folder: %s (F7: next figure, F8: remove all)\n", FigureFolder().c_str());
    if (int cleared = collection::ClearStaleLocks())
        fprintf(stderr, "[portal] %d lock(s) left by programs that are gone removed\n", cleared);
    if (std::string legacy = collection::LegacyFolder(); !legacy.empty())
        collection::Migrate(legacy);
    // The figures on the portal stay locked until the game ends.
    atexit([] {
        for (int slot = 0; slot < EmulatedPortal::SlotCount; slot++)
            collection::Unlock(g_emulated->SlotPath(slot));
        if (g_copies != nullptr)
            g_copies->UnlockAll();
    });
    // Tests: exactly the figures of ARKEYAN_PORTAL_PLACE, whatever the last session left.
    if (const char* list = arkeyanenv::Get("ARKEYAN_PORTAL_PLACE"))
    {
        std::string entries = list;
        for (size_t begin = 0; begin <= entries.size();)
        {
            size_t end = std::min(entries.find(',', begin), entries.size());
            if (end > begin)
                PlaceStartupFigure(entries.substr(begin, end - begin));
            begin = end + 1;
        }
    }
    // With a real portal the virtual seats start empty (portal.txt is the virtual portal's). A session restores them
    // too: the launcher writes the same portal.txt, the same figure files, into both games' session folders.
    else if (g_mixed == nullptr)
        RestoreState();
    if (!realMode.empty() && realMode != "emulated" && realMode != "none")
        OpenOnlineToys(realMode);
    SDL_AddEventWatch(OnHostEvent, nullptr);
}

void PortalSetKeepRealCopies(bool on) { g_keepRealCopies = on; }

std::vector<PortalRealChoice> PortalRealChoices()
{
    return g_copies != nullptr ? g_copies->Choices() : std::vector<PortalRealChoice>{};
}

void PortalChooseReal(const std::string& path, bool keepToy)
{
    if (g_copies != nullptr)
        g_copies->Choose(path, keepToy);
}

uint64_t PortalRealWriteFailures()
{
    return g_copies != nullptr ? g_copies->Failures() : g_onlineToys != nullptr ? g_onlineToys->Failures() : 0;
}

bool PortalKeepsRealCopies() { return g_copies != nullptr; }

PortalLightState PortalLight()
{
    std::lock_guard lock(g_mutex);
    return g_traffic.Light();
}

uint64_t PortalResets()
{
    std::lock_guard lock(g_mutex);
    return g_traffic.Resets();
}

void PortalShutdown()
{
    // Held: the title's own commands must not follow the deactivation.
    std::lock_guard lock(g_mutex);
    if (g_async == nullptr)
        return;
    const uint8_t deactivate[] = { 'A', 0x00 };
    if (g_async->Write(deactivate, sizeof(deactivate)))
        fprintf(stderr, "[portal] deactivated at exit%s\n",
            g_async->Drain(std::chrono::milliseconds(250)) ? "" : " (not sent in time)");
}

bool PortalIsConnected()
{
    std::lock_guard lock(g_mutex);
    return g_backend != nullptr && g_backend->IsConnected();
}

bool PortalWrite(const uint8_t* command, size_t size)
{
    std::lock_guard lock(g_mutex);
    if (g_backend == nullptr)
        return false;
    ObserveCommand(command, size);
    // A real portal without a speaker (any but the Traptanium) may never answer `M`, and Trap Team reads no figure until
    // it is answered: the runtime answers as the speaker would, and the portal is not sent the command.
    if (size >= 2 && command[0] == 'M' && Real() && g_realIdLength != 0 &&
        !PortalModelHasSpeaker(g_realId, g_realIdLength))
    {
        std::array<uint8_t, 32> answer{};
        answer[0] = 'M';
        answer[1] = command[1];
        answer[3] = 0x19; // as the emulated portal answers (host/portal_emulated.cpp)
        g_answers.push_back(answer);
        return true;
    }
    // Online, the real portal shows what the game shows; a portal without a speaker may choke on its switch.
    uint8_t id[4];
    if (size > 0 && g_onlineToys != nullptr && strchr("RASQW", command[0]) == nullptr &&
        (command[0] != 'M' || PortalModelHasSpeaker(id, g_onlineToys->Model(id))))
        g_onlineToys->Send(command, size);
    return g_backend->Write(command, size);
}

void PortalSpeakerSound(const uint8_t* block, size_t size)
{
    std::lock_guard lock(g_mutex);
    if (g_backend == nullptr)
        return;
    PortalBackend* device = g_onlineToys != nullptr ? g_onlineDevice : Real() ? g_backend : nullptr;
    uint8_t onlineId[4];
    const size_t onlineLength = g_onlineToys != nullptr ? g_onlineToys->Model(onlineId) : 0;
    SpeakerRoute route = ChooseSpeakerRoute(g_sound, device != nullptr && device->IsOpen(),
        g_onlineToys != nullptr ? onlineId : g_realId, g_onlineToys != nullptr ? onlineLength : g_realIdLength,
        device != nullptr && device->TakesSound());
    if (!g_speakerRouted || route != g_speakerRoute)
    {
        fprintf(stderr, "[portal] speaker: %s\n",
            route == SpeakerRoute::Device ? "the portal plays the sound"
            : route == SpeakerRoute::Host ? "the computer plays the sound"
                                          : "off (Portal sound)");
        if (route != SpeakerRoute::Host)
            HostSpeakerStream().Flush();
        g_speakerRoute = route;
        g_speakerRouted = true;
    }
    if (route == SpeakerRoute::Device)
        device->WriteSound(block, size);
    else if (route == SpeakerRoute::Host)
        HostSpeakerStream().Push(block, size);
}

void PortalSetSound(bool on)
{
    g_sound = on;
    if (!on)
        HostSpeakerStream().Flush();
}

bool PortalGameHasSpeaker()
{
    const PortalModel& model = EmulatedPortalModel(GameId);
    return PortalModelHasSpeaker(model.id, model.idLength);
}

size_t PortalRead(uint8_t* report, size_t capacity)
{
    std::lock_guard lock(g_mutex);
    if (!g_answers.empty() && capacity >= 4)
    {
        const size_t size = std::min(capacity, g_answers.front().size());
        memcpy(report, g_answers.front().data(), size);
        g_answers.pop_front();
        return size;
    }
    size_t size = g_backend != nullptr ? g_backend->Read(report, capacity) : 0;
    ObserveReport(report, size);
    return size;
}

PortalSlotSeen PortalSeen(int slot)
{
    std::lock_guard lock(g_mutex);
    return g_traffic.Seen(slot);
}

int PortalPlaceFigure(const std::string& path) { return Place(path, -1); }

int PortalPlaceFigureAt(const std::string& path, int slot) { return Place(path, slot); }

static bool ReplaceFigures(const std::vector<PortalFigureChange>& changes, bool real)
{
    std::lock_guard lock(g_mutex);
    if (g_emulated == nullptr)
        return false;

    std::vector<PortalSlots::Replacement> replacements;
    std::vector<std::string> acquired, previous;
    auto refuse = [&]() {
        for (const std::string& path : acquired)
            collection::Unlock(path);
        return false;
    };
    uint32_t used = 0;
    for (const PortalFigureChange& change : changes)
    {
        if (change.slot < 0 || change.slot >= PortalSlotCount || (used >> change.slot & 1) != 0 ||
            (!real && PortalSlotIsReal(change.slot)))
            return refuse();
        used |= uint32_t(1) << change.slot;
        previous.push_back(g_emulated->SlotPath(change.slot));
        PortalSlots::Replacement replacement{ change.slot, std::nullopt, change.path };
        if (!change.path.empty())
        {
            FigureData data;
            if (!LoadFigure(change.path, data))
                return refuse();
            if (real && g_onlineDesync)
                replacement.path.clear(); // nothing is saved any more: the writes stay in memory
            if (!real)
                figures::MendVirtualToy(data);
            if (InCollection(change.path))
            {
                bool mine = collection::GetLock(change.path).mine;
                if (!LockForSlot(change.path))
                    return refuse();
                if (!mine)
                    acquired.push_back(change.path);
            }
            replacement.data = data;
        }
        replacements.push_back(std::move(replacement));
    }
    if (!g_emulated->Replace(replacements))
        return refuse();

    for (const std::string& path : previous)
    {
        bool kept = std::any_of(
            changes.begin(), changes.end(), [&](const PortalFigureChange& change) { return change.path == path; });
        if (!path.empty() && !kept)
            collection::Unlock(path);
    }
    for (const PortalSlots::Replacement& replacement : replacements)
    {
        if (!replacement.data)
            continue;
        if (InCollection(replacement.path))
            collection::Touch(replacement.path, GameId);
        const FigureData& data = *replacement.data;
        uint16_t toyType = uint16_t(data[0x10] | data[0x11] << 8);
        fprintf(stderr, "[portal] placed %s (toy type %u) in slot %d\n", replacement.path.c_str(), toyType,
            replacement.slot);
    }
    SaveState();
    return true;
}

bool PortalReplaceFigures(const std::vector<PortalFigureChange>& changes)
{
    return netplay::Online() ? QueueOnline(changes) : ReplaceFigures(changes, false);
}

void PortalRemoveFigure(int slot)
{
    if (PortalSlotIsReal(slot))
        return;
    if (netplay::Online())
    {
        QueueOnline({ { slot, {} } });
        return;
    }
    if (g_emulated == nullptr)
        return;
    collection::Unlock(g_emulated->SlotPath(slot));
    g_emulated->Remove(slot);
    SaveState();
}

void PortalRemoveAllFigures()
{
    if (netplay::Online())
    {
        std::vector<PortalFigureChange> changes;
        for (int slot = 0; slot < PortalSlotCount; ++slot)
            if (netplay::SeatAllowed(netplay::Hosting(), g_onlinePlayers[slot]) && !PortalSlotIsReal(slot))
                changes.push_back({ slot, {} });
        if (!changes.empty())
            QueueOnline(changes);
        g_hotkeySlot = -1;
        return;
    }
    if (g_emulated == nullptr)
        return;
    for (int slot = 0; slot < EmulatedPortal::SlotCount; slot++)
    {
        if (PortalSlotIsReal(slot))
            continue;
        collection::Unlock(g_emulated->SlotPath(slot));
        g_emulated->Remove(slot);
    }
    g_hotkeySlot = -1;
    SaveState();
    fprintf(stderr, "[portal] removed every figure\n");
}

bool PortalIsEmulated() { return g_emulated != nullptr; }

bool PortalSeatWritable(int player)
{
    return !netplay::Online() || netplay::SeatAllowed(netplay::Hosting(), uint8_t(player));
}

int PortalOnlineSlot(int seat, int half)
{
    return seat >= 0 && seat < PortalSlotCount && half >= 0 && half < 2 ? g_onlineSlots[seat][half] : -1;
}

std::array<uint8_t, PortalSlotCount> PortalOnlinePlayers() { return g_onlinePlayers; }

bool PortalPrepareOnline(bool host, const netplay::PortalEvent& event)
{
    if (!event.figure)
        return true;
    std::lock_guard lock(g_onlineMutex);
    if (OnlineFind(host, event.figure))
        return !event.hasDump;
    if (!event.hasDump || g_onlineFigures.size() >= 4096)
        return false;
    const auto path = OnlinePath(host, event.figure);
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), error);
    if (error || !WriteNewFigure(path, event.dump))
    {
        fprintf(stderr, "[portal] online: the other player's figure cannot be copied to %s\n", path.c_str());
        return false;
    }
    g_onlineFigures.push_back({ host, event.figure, path, {} });
    return true;
}

bool PortalApplyOnline(const netplay::FrameEvents& events)
{
    for (const auto& player : events.players)
        if (player.count)
        {
            std::lock_guard onlineLock(g_onlineMutex);
            std::lock_guard portalLock(g_mutex);
            std::vector<PortalSlots::Replacement> replacements;
            replacements.reserve(PortalSlotCount);
            const bool host = &player == &events.players[0];
            for (size_t index = 0; index < player.count; ++index)
            {
                const auto& event = player.events[index];
                PortalSlots::Replacement replacement{ event.slot, std::nullopt, {} };
                if (event.figure)
                {
                    const auto* figure = OnlineFind(host, event.figure);
                    FigureData data;
                    if (!figure || !LoadFigure(figure->path, data))
                        return false;
                    replacement.data = data;
                    replacement.path = figure->path;
                }
                replacements.push_back(std::move(replacement));
                if (event.last)
                {
                    if (!g_emulated || !(host ? g_emulated->Replace(replacements)
                                              : g_emulated->ReplaceAfter(g_onlinePlayerOne, std::move(replacements))))
                        return false;
                    replacements.clear();
                }
            }
            if (!replacements.empty() || (host && !g_emulated->Flush(g_onlinePlayerOne)))
                return false;
        }
    return true;
}

void PortalCheckpoint(bool agreed)
{
    if (netplay::Hosting() || !g_emulated)
        return;
    std::lock_guard lock(g_onlineMutex);
    for (auto& figure : g_onlineFigures)
        if (!figure.source.empty())
        {
            if (agreed)
            {
                if (figure.posted)
                    figure.agreed = *figure.posted;
            }
            else if (auto data = g_emulated->Data(figure.path))
            {
                figure.posted = data;
                figure.read = false;
            }
            else if (!figure.read) // off the portal, its copy no longer changes: read once
            {
                FigureData copy;
                figure.read = LoadFigure(figure.path, copy);
                if (figure.read)
                    figure.posted = copy;
            }
        }
}

void PortalPeerLeft(bool desync)
{
    std::lock_guard onlineLock(g_onlineMutex);
    std::lock_guard portalLock(g_mutex);
    if (!g_emulated)
        return;
    for (int slot = 0; slot < PortalSlotCount; ++slot)
        if (!netplay::SeatAllowed(netplay::Hosting(), g_onlinePlayers[slot]))
        {
            g_emulated->Remove(slot);
            g_onlinePlanned[slot].clear();
        }
    if (netplay::Hosting())
        g_emulated->DropWaiting();
    else if (!g_emulated->Flush(0))
        fprintf(stderr, "[portal] the figures waiting for Player 1 cannot come in\n");
    // A toy put on or lifted as the session ended: that change was never applied.
    for (int slot = 0; slot < PortalSlotCount && g_onlineToys != nullptr; ++slot)
    {
        const std::string& planned = g_onlinePlanned[size_t(slot)];
        if (!netplay::SeatAllowed(netplay::Hosting(), g_onlinePlayers[slot]))
            continue;
        if (planned.empty())
            g_emulated->Remove(slot);
        for (const auto& figure : g_onlineFigures)
            if (FigureData data; !planned.empty() && figure.source == planned &&
                                 g_emulated->SlotPath(slot) != figure.path && LoadFigure(figure.path, data))
                g_emulated->Replace({ { slot, data, figure.path } });
    }
    g_onlineDesync = desync && !netplay::Hosting();
    for (auto& figure : g_onlineFigures)
        if (!figure.source.empty())
        {
            if (desync && !netplay::Hosting())
            {
                g_emulated->Retarget(figure.path, {}); // the solo game's writes stay in memory
                figure.rolledBack = true;
                if (!RollBack(figure))
                {
                    fprintf(stderr, "[portal] cannot finish an online figure\n");
                    continue;
                }
                collection::Unlock(figure.source);
                figure.source.clear();
                continue;
            }
            FigureData data;
            if (!LoadFigure(figure.path, data) || !SaveFigure(figure.source, data))
            {
                fprintf(stderr, "[portal] cannot finish an online figure\n");
                continue;
            }
            if (!g_emulated->Retarget(figure.path, figure.source))
                collection::Unlock(figure.source);
            figure.source.clear();
        }
}

void PortalFinishOnline()
{
    // First: the toys' thread needs the lock, and reads the figures where the game left them.
    if (g_onlineToys != nullptr)
        g_onlineToys->Finish(std::chrono::seconds(5));
    std::lock_guard lock(g_onlineMutex);
    for (const auto& figure : g_onlineFigures)
        if (!figure.source.empty())
        {
            FigureData data;
            if (figure.rolledBack ? !RollBack(figure)
                                  : (!LoadFigure(figure.path, data) || !SaveFigure(figure.source, data)))
                fprintf(stderr, "[portal] cannot flush an online figure\n");
            collection::Unlock(figure.source);
        }
}

// A session continued alone: the toys of the real portal play beside the virtual seats, as on a mixed portal.
bool PortalIsMixed() { return g_mixed != nullptr || (g_onlineToys != nullptr && !netplay::Online()); }

bool PortalSlotIsReal(int slot)
{
    if (g_mixed != nullptr)
        return g_mixed->IsRealSlot(slot);
    return slot >= 0 && slot < PortalSlotCount && (g_onlineReal >> slot & 1) != 0;
}

std::string PortalSlotFigure(int slot)
{
    if (PortalSlotIsReal(slot))
        return {};
    if (netplay::Online() && slot >= 0 && slot < PortalSlotCount)
    {
        std::lock_guard lock(g_onlineMutex);
        if (netplay::SeatAllowed(netplay::Hosting(), g_onlinePlayers[slot]))
            return g_onlinePlanned[slot];
    }
    return g_emulated ? g_emulated->SlotPath(slot) : std::string();
}

bool PortalLogEnabled() { return g_log; }

int PortalProbeMain()
{
    std::vector<PortalProbe> portals;
    std::pair<const char*, std::string> transports[] = { { "hid", ProbeHidPortals(portals) },
        { "usb", ProbeUsbPortals(portals) } };
    for (const auto& [kind, error] : transports)
    {
        if (!error.empty())
            printf("{\"transport\":\"%s\",\"available\":false,\"status\":%s}\n", kind,
                PortalJsonString("error: " + error).c_str());
    }
    const std::vector<std::string> notes = ProbeNotes();
    for (const std::string& note : notes)
        printf("{\"note\":%s}\n", PortalJsonString(note).c_str());
    // For a person: one block on stderr. For the launcher: the JSON lines on stdout.
    fprintf(stderr, "portal probe: %zu portal(s) found\n", portals.size());
    for (const std::string& note : notes)
        fprintf(stderr, "  %s\n", note.c_str());
    for (const auto& [kind, error] : transports)
    {
        if (!error.empty())
            fprintf(stderr, "  %s: unavailable (%s)\n", kind, error.c_str());
    }
    for (const PortalProbe& probe : portals)
    {
        fprintf(stderr, "  %s %04x:%04x \"%s\": %s%s%s\n", probe.kind, probe.vendor, probe.product, probe.name.c_str(),
            probe.opened ? "opened" : "not opened", probe.details.empty() ? "" : ", ", probe.details.c_str());
        if (!probe.id.empty())
            fprintf(stderr, "    model: %s %s; Spyro's Adventure: %s%s%s%s\n", probe.id.c_str(), probe.model.c_str(),
                probe.verdict.c_str(), probe.verdictReason.empty() ? "" : " (", probe.verdictReason.c_str(),
                probe.verdictReason.empty() ? "" : ")");
        for (const auto& [method, result] : probe.methods)
            fprintf(stderr, "    %-14s %s\n", method.c_str(), result.c_str());
        fprintf(stderr, "    => %s%s\n", probe.status.c_str(),
            probe.write.empty() ? "" : (", the game writes with " + probe.write).c_str());
    }
    fflush(stderr);

    for (const PortalProbe& probe : portals)
    {
        std::string extra;
        if (!probe.methods.empty())
        {
            extra = ",\"write\":" + PortalJsonString(probe.write) + ",\"methods\":{";
            for (size_t i = 0; i < probe.methods.size(); i++)
                extra += (i > 0 ? "," : "") + PortalJsonString(probe.methods[i].first) + ":" +
                         PortalJsonString(probe.methods[i].second);
            extra += "}";
        }
        if (!probe.details.empty())
            extra += ",\"details\":" + PortalJsonString(probe.details);
        if (!probe.id.empty())
            extra += ",\"id\":" + PortalJsonString(probe.id) + ",\"model\":" + PortalJsonString(probe.model) +
                     ",\"verdict\":" + PortalJsonString(probe.verdict) +
                     ",\"verdict_reason\":" + PortalJsonString(probe.verdictReason);
        printf("{\"kind\":\"%s\",\"vid\":\"%04x\",\"pid\":\"%04x\",\"product\":%s,\"opened\":%s,\"status\":%s%s}\n",
            probe.kind, probe.vendor, probe.product, PortalJsonString(probe.name).c_str(),
            probe.opened ? "true" : "false", PortalJsonString(probe.status).c_str(), extra.c_str());
    }
    printf("{\"done\":true,\"count\":%zu}\n", portals.size());
    fflush(stdout);
    return 0;
}

void PortalSetHotkeys(int addScancode, int clearScancode)
{
    g_addKey = addScancode;
    g_clearKey = clearScancode;
}
