#include "host/portal_session.h"
#include "host/local_portal.h"
#include "host/collection/collection.h"
#include "host/collection/datadir.h"
#include "host/portal.h"
#include "host/portal_backend.h"
#include <SDL3/SDL_events.h>
#include <thread>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

namespace
{
    int g_checks = 0, g_failures = 0;
    PortalBackend* g_attached = nullptr;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        ++g_checks;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++g_failures;                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

    namespace fs = std::filesystem;
    using localportal::Session;

    void SetVariable(const char* variable, const std::string& value)
    {
#ifdef _WIN32
        _putenv_s(variable, value.c_str());
#else
        setenv(variable, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    void UnsetVariable(const char* variable)
    {
#ifdef _WIN32
        _putenv_s(variable, "");
#else
        unsetenv(variable); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    }

    void Write(const fs::path& path, const std::string& text)
    {
        fs::create_directories(path.parent_path());
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        file << text;
        file.close();
        EXPECT(!file.fail());
    }

    void Empty(Session& session)
    {
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            EXPECT(session.SlotPath(slot).empty());
    }

    void Restore(const fs::path& root)
    {
        const auto collection = root / "Collection";
        fs::create_directories(collection);
        const std::string first = datadir::Text(collection / "first figure.sky");
        const std::string second = datadir::Text(collection / "second.sky");
        EXPECT(WriteNewFigure(first, CreateBlankFigure(1)));
        EXPECT(WriteNewFigure(second, CreateBlankFigure(2)));
        Write(collection / "broken.sky", "short");
        const auto folder = root / "restore";
        Session missing(folder, collection);
        missing.Start(nullptr);
        Empty(missing);
        EXPECT(!fs::exists(folder / "portal.txt"));
        const std::string text = "15 " + second + "\r\n3 " + first + "\n" + "3 " + second + "\n-1 " + first + "\n16 " +
                                 first + "\n65536 " + first + "\n" + "bad " + first + "\n2x " + first +
                                 "\n1\n4 \n5 missing.sky\n6 broken.sky\n7 new:9\n\n";
        Write(folder / "portal.txt", text);
        Session restored(folder, collection);
        restored.Start(nullptr);
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            EXPECT(restored.SlotPath(slot) == (slot == 3 ? first : slot == 15 ? second : ""));
        EXPECT(!fs::exists(collection / "new_9.sky"));
        EXPECT(Read(folder / "portal.txt") == text);
        restored.Remove(3);
        EXPECT(Read(folder / "portal.txt") == "15 " + second + "\n");
        EXPECT(restored.Place("first figure.sky", 8) == 8);
        EXPECT(Read(folder / "portal.txt") == "8 " + first + "\n15 " + second + "\n");
        restored.Remove(8);
        restored.Remove(15);
        EXPECT(Read(folder / "portal.txt").empty());
        Write(folder / "portal.txt", "unreadable\n0\n10000000000000 missing.sky");
        Session broken(folder, collection);
        broken.Start(nullptr);
        Empty(broken);
        Write(folder / "portal.txt", "0 first figure.sky\n15 second.sky");
        Session names(folder, collection);
        names.Start(nullptr);
        EXPECT(names.SlotPath(0) == first && names.SlotPath(15) == second);
    }

    void Startup(const fs::path& root)
    {
        const auto collection = root / "new collection";
        const auto folder = root / "startup";
        Write(folder / "portal.txt", "9 " + datadir::Text(root / "Collection" / "second.sky") + "\n");
        Session session(folder, collection);
        session.Start("new:100:1206,,new:1,");
        const std::string first = datadir::Text(collection / "new_100_1206.sky");
        const std::string second = datadir::Text(collection / "new_1.sky");
        EXPECT(session.SlotPath(0) == first && session.SlotPath(1) == second);
        EXPECT(session.SlotPath(9).empty());
        EXPECT(Read(folder / "portal.txt") == "0 " + first + "\n1 " + second + "\n");
        FigureData figure{};
        EXPECT(LoadFigure(first, figure));
        EXPECT(figure[0x10] == 100 && figure[0x11] == 0 && figure[0x1C] == 0x06 && figure[0x1D] == 0x12);
        EXPECT(FigureChecksum(figure.data(), 0x1E) == uint16_t(figure[0x1E] | figure[0x1F] << 8));
        for (size_t block = 4; block < FigureBlockCount; ++block)
            if (block % 4 != 3)
                for (size_t byte = 0; byte < FigureBlockSize; ++byte)
                    EXPECT(figure[block * FigureBlockSize + byte] == 0);
        const FigureData blank = figure;
        figure[0x80] = 0x5A;
        EXPECT(SaveFigure(first, figure));
        Session again(folder, collection);
        again.Start("new:100:1206,new:1");
        FigureData kept{};
        EXPECT(LoadFigure(first, kept) && kept == figure && kept != blank);
        // A virtual toy of 2016 without its sector-0 keys (an older build's): the game sees it mended, the file is left as it
        // is until the game writes it.
        const std::string crystal = datadir::Text(collection / "crystal.sky");
        const FigureData old = CreateBlankFigure(680);
        EXPECT(WriteNewFigure(crystal, old));
        const auto trailer = [&](int slot) {
            const uint8_t query[] = { 'Q', uint8_t(0x10 + slot), 3 };
            EXPECT(again.Backend().Write(query, sizeof(query)));
            uint8_t report[PortalReportSize] = {};
            for (int poll = 0; poll < 100 && report[0] != 'Q'; ++poll)
                again.Backend().Read(report, sizeof(report));
            return report[0] == 'Q' ? report[3 + 15] : 0;
        };
        const int placed = again.Place(crystal);
        EXPECT(placed >= 0 && trailer(placed) == 0x51);
        EXPECT(LoadFigure(crystal, kept) && kept == old);
        EXPECT(again.Replace({ { placed, "" } }) && again.Replace({ { placed, crystal } }) && trailer(placed) == 0x51);
        again.Remove(placed);
        for (const char* bad :
            { "new:", "new:-1", "new:65536", "new:1:", "new:1:10000", "new:1:GG", "new:1:1:2", "new:2x" })
            EXPECT(again.Place(bad) == -1);
        EXPECT(Read(folder / "portal.txt") == "0 " + first + "\n1 " + second + "\n");
        Session empty(folder, collection);
        empty.Start("");
        Empty(empty);
        EXPECT(Read(folder / "portal.txt").empty());
        empty.Start(",missing.sky,");
        Empty(empty);
        EXPECT(Read(folder / "portal.txt").empty());
        Write(collection / "new_7.sky", "broken");
        EXPECT(empty.Place("new:7") == -1);
        EXPECT(Read(collection / "new_7.sky") == "broken");
    }

    void Full(const fs::path& root)
    {
        Session session(root / "full", root / "Collection");
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            EXPECT(session.Place("second.sky", slot) == slot);
        const std::string state = Read(root / "full" / "portal.txt");
        EXPECT(session.Place("second.sky") == -1);
        EXPECT(Read(root / "full" / "portal.txt") == state);
        session.Remove(-1);
        session.Remove(16);
        EXPECT(Read(root / "full" / "portal.txt") == state);
        Session restored(root / "full", root / "Collection");
        restored.Start(nullptr);
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            EXPECT(restored.SlotPath(slot) == session.SlotPath(slot));
    }

    void Folders(const fs::path& root)
    {
        SetVariable("ARKEYAN_DATA", datadir::Text(root / "data"));
        SetVariable("ARKEYAN_PROFILE_DIR", "");
        SetVariable("ARKEYAN_COLLECTION", "");
        SetVariable("ARKEYAN_FIGURES", "");
        UnsetVariable("ARKEYAN_SAVE_DIR");
        UnsetVariable("SSA_SAVE_DIR");
        EXPECT(localportal::SessionFolder("test") == root / "data" / "Test");
        EXPECT(localportal::CollectionFolder() == root / "data" / "Collection");
        SetVariable("ARKEYAN_PROFILE_DIR", datadir::Text(root / "profile"));
        EXPECT(localportal::SessionFolder("test") == root / "profile" / "Test");
        SetVariable("ARKEYAN_SAVE_DIR", datadir::Text(root / "save"));
        EXPECT(localportal::SessionFolder("test") == root / "save");
        SetVariable("ARKEYAN_FIGURES", datadir::Text(root / "old collection"));
        EXPECT(localportal::CollectionFolder() == root / "old collection");
        SetVariable("ARKEYAN_COLLECTION", datadir::Text(root / "Collection"));
        EXPECT(localportal::CollectionFolder() == root / "Collection");
        SetVariable("ARKEYAN_PORTAL", "emulated");
        SetVariable("ARKEYAN_PORTAL_PLACE", "new:1");
        g_attached = localportal::Start(nullptr);
        EXPECT(g_attached != nullptr && std::string(g_attached->Name()) == "emulated");
        EXPECT(fs::exists(root / "save" / "portal.txt"));
        const std::string state = Read(root / "save" / "portal.txt");
        SetVariable("ARKEYAN_PORTAL", "none");
        g_attached = localportal::Start(nullptr);
        EXPECT(g_attached == nullptr);
        EXPECT(Read(root / "save" / "portal.txt") == state);
    }

    // The emulated portal's report until `check` holds (the portal sends a status report every 20 ms once active).
    template <typename Check>
    bool ReadUntil(Check check, int polls = 100)
    {
        for (int poll = 0; poll < polls; ++poll)
        {
            uint8_t report[PortalReportSize] = {};
            g_attached->Read(report, sizeof(report));
            if (check())
                return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }

    class FakeUsbPortal final : public PortalBackend
    {
    public:
        const char* Name() const override { return "fake usb"; }
        bool IsConnected() override { return g_plugged; }
        bool IsOpen() override { return g_plugged; }
        bool Write(const uint8_t*, size_t) override { return true; }
        size_t Read(uint8_t* report, size_t) override
        {
            if (!g_answers)
                return 0;
            const uint8_t answer[] = { 'R', 0x01, 0x28 };
            memcpy(report, answer, sizeof(answer));
            return sizeof(answer);
        }
        static inline bool g_plugged = false, g_answers = false;
    };
    std::unique_ptr<PortalBackend> CreateFakeUsb() { return std::make_unique<FakeUsbPortal>(); }

    // The Xbox consoles' portals, on a host that gives the function that finds them.
    void Usb()
    {
        SetVariable("ARKEYAN_PORTAL", "usb");
        EXPECT(
            localportal::Start(nullptr) != nullptr && PortalIsEmulated()); // a host without it keeps the emulated one
        EXPECT(PortalReal() == PortalRealState{});
        FakeUsbPortal::g_plugged = true;
        EXPECT(localportal::Start(CreateFakeUsb) != nullptr && PortalIsMixed() && PortalIsConnected());
        // The Portal page: plugged in, then named once it answered the game.
        EXPECT(PortalReal().real && PortalReal().connected && !PortalReal().answered);
        FakeUsbPortal::g_answers = true;
        g_attached = localportal::Start(CreateFakeUsb);
        EXPECT(ReadUntil([] { return PortalReal().answered; }));
        EXPECT(PortalReal().model != nullptr && PortalReal().verdict == PortalVerdict::Unknown);
        FakeUsbPortal::g_plugged = FakeUsbPortal::g_answers = false;
        EXPECT(localportal::Start(CreateFakeUsb) != nullptr && PortalIsMixed() && !PortalIsConnected());
        EXPECT(PortalReal().real && !PortalReal().connected && !PortalReal().answered);
        SetVariable("ARKEYAN_PORTAL", "none");
        localportal::Start(nullptr);
    }

    bool Key(SDL_Scancode scancode, bool repeat = false)
    {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = scancode;
        event.key.repeat = repeat;
        return localportal::HandleEvent(event);
    }

    // The functions the Toy Box calls (host/portal.h) on the Wii host's portal.
    void Api(const fs::path& root)
    {
        const auto collection = root / "api collection";
        const auto save = root / "api";
        fs::create_directories(collection);
        const std::string first = datadir::Text(collection / "a.sky");
        const std::string second = datadir::Text(collection / "b.sky");
        FigureData trap = CreateBlankFigure(210);
        EXPECT(WriteNewFigure(first, CreateBlankFigure(1)));
        EXPECT(WriteNewFigure(second, trap));
        Write(collection / "notes.txt", "not a figure");
        SetVariable("ARKEYAN_SAVE_DIR", datadir::Text(save));
        SetVariable("ARKEYAN_COLLECTION", datadir::Text(collection));
        UnsetVariable("ARKEYAN_PORTAL_PLACE");
        SetVariable("ARKEYAN_PORTAL", "emulated");
        g_attached = localportal::Start(nullptr);
        EXPECT(PortalIsEmulated() && PortalIsConnected() && !PortalIsMixed());
        EXPECT(fs::path(PortalSessionFolder()) == save);
        EXPECT(PortalSeatWritable(1) && PortalSeatWritable(2) && !PortalSlotIsReal(0));

        EXPECT(PortalPlaceFigureAt(first, 4) == 4);
        EXPECT(PortalSlotFigure(4) == first);
        EXPECT(Read(save / "portal.txt") == "4 " + first + "\n");
        EXPECT(PortalPlaceFigure(second) == 0);
        EXPECT(PortalPlaceFigureAt(datadir::Text(collection / "notes.txt"), 1) == -1);
        EXPECT(!PortalReplaceFigures({ { 4, second }, { 4, "" } }));
        EXPECT(!PortalReplaceFigures({ { 5, datadir::Text(collection / "notes.txt") } }));
        EXPECT(PortalSlotFigure(4) == first && PortalSlotFigure(0) == second);
        EXPECT(PortalReplaceFigures({ { 4, second }, { 0, "" } }));
        EXPECT(PortalSlotFigure(4) == second && PortalSlotFigure(0).empty());
        EXPECT(Read(save / "portal.txt") == "4 " + second + "\n");

        // What the title saw: the portal's arrival, the blocks it read, the light and the resets.
        const uint8_t reset[] = { 'R' }, activate[] = { 'A', 1 }, light[] = { 'C', 0x10, 0x20, 0x30 };
        EXPECT(g_attached->Write(reset, sizeof(reset)) && g_attached->Write(activate, sizeof(activate)));
        EXPECT(g_attached->Write(light, sizeof(light)));
        EXPECT(PortalResets() == 1);
        const PortalLightState shown = PortalLight();
        EXPECT(shown.set && shown.r == 0x10 && shown.g == 0x20 && shown.b == 0x30 && shown.commands == 1);
        EXPECT(ReadUntil([] { return PortalSeen(4).present; }));
        EXPECT(!PortalSeen(0).present && !PortalSeen(-1).present && !PortalSeen(16).present);
        for (uint8_t block : { 0, 1 })
        {
            const uint8_t query[] = { 'Q', 0x14, block };
            EXPECT(g_attached->Write(query, sizeof(query)));
            EXPECT(ReadUntil([block] { return (PortalSeen(4).blocks >> block & 1) != 0; }));
        }
        EXPECT(PortalSeen(4).headRead != 0 && PortalSeen(4).data[0x10] == 210);

        PortalRemoveFigure(4);
        EXPECT(PortalSlotFigure(4).empty() && Read(save / "portal.txt").empty());
        EXPECT(ReadUntil([] { return !PortalSeen(4).present; }));

        // F7 puts the folder's next figure on the portal, in the same slot each time; F8 clears it.
        PortalSetHotkeys(SDL_SCANCODE_F7, SDL_SCANCODE_F8);
        EXPECT(Key(SDL_SCANCODE_F7));
        EXPECT(PortalSlotFigure(0) == first);
        EXPECT(!Key(SDL_SCANCODE_F7, true));
        EXPECT(PortalSlotFigure(0) == first);
        PortalPlaceNextFigure();
        EXPECT(PortalSlotFigure(0) == second && PortalSlotFigure(1).empty());
        EXPECT(Key(SDL_SCANCODE_F7));
        EXPECT(PortalSlotFigure(0) == first);
        EXPECT(PortalPlaceFigureAt(second, 7) == 7);
        EXPECT(!Key(SDL_SCANCODE_F9));
        EXPECT(Key(SDL_SCANCODE_F8));
        for (int slot = 0; slot < PortalSlotCount; ++slot)
            EXPECT(PortalSlotFigure(slot).empty());
        EXPECT(Read(save / "portal.txt").empty());
        PortalSetHotkeys(SDL_SCANCODE_K, SDL_SCANCODE_L);
        EXPECT(!Key(SDL_SCANCODE_F7) && PortalSlotFigure(0).empty());
        // The game has not read the portal since the clear: the figure goes to a slot whose last change it saw.
        const auto placed = [](const std::string& path) {
            int found = -1;
            for (int slot = 0; slot < PortalSlotCount; ++slot)
                if (PortalSlotFigure(slot) == path)
                    found = slot;
            return found;
        };
        EXPECT(Key(SDL_SCANCODE_K) && placed(second) >= 0);
        EXPECT(Key(SDL_SCANCODE_L) && placed(second) == -1);

        // No emulated portal: nothing the Toy Box asks changes a slot.
        SetVariable("ARKEYAN_PORTAL", "none");
        g_attached = localportal::Start(nullptr);
        EXPECT(!PortalIsEmulated() && !PortalIsConnected());
        EXPECT(PortalPlaceFigureAt(first, 2) == -1 && PortalPlaceFigure(first) == -1);
        EXPECT(!PortalReplaceFigures({ { 2, first } }));
        EXPECT(!Key(SDL_SCANCODE_K));
        PortalRemoveAllFigures();
        PortalRemoveFigure(2);
        EXPECT(PortalSlotFigure(2).empty() && Read(save / "portal.txt").empty());
    }

    // A real portal (here the fake one): its toys beside the Toy Box's seats, a copy of each, and what they hold locked.
    void Real(const fs::path& root)
    {
        const fs::path collection = datadir::FromText(collection::Folder());
        const auto save = root / "real";
        const std::string figure = datadir::Text(collection / "figure.sky"), toy = datadir::Text(root / "toy.sky");
        fs::create_directories(collection);
        EXPECT(WriteNewFigure(figure, CreateBlankFigure(1)) && WriteNewFigure(toy, CreateBlankFigure(16)));
        const std::string kept = "3 " + figure + "\n";
        Write(save / "portal.txt", kept);
        SetVariable("ARKEYAN_SAVE_DIR", datadir::Text(save));
        SetVariable("ARKEYAN_COLLECTION", collection::Folder());
        UnsetVariable("ARKEYAN_PORTAL_PLACE");
        SetVariable("ARKEYAN_PORTAL", "fake-real");
        SetVariable("ARKEYAN_PORTAL_FAKE_REAL", toy);
        PortalSetKeepRealCopies(true);
        g_attached = localportal::Start(nullptr);
        EXPECT(g_attached != nullptr && PortalIsConnected());
        EXPECT(PortalIsMixed() && PortalIsEmulated() && PortalKeepsRealCopies());
        EXPECT(PortalSlotFigure(3).empty()); // the virtual portal's figures stay for a run without the real one

        const uint8_t reset[] = { 'R' }, activate[] = { 'A', 1 }, speaker[] = { 'M', 1 };
        EXPECT(g_attached->Write(reset, sizeof(reset)) && g_attached->Write(activate, sizeof(activate)));
        EXPECT(ReadUntil([] { return PortalSeen(0).present; }, 1000));
        EXPECT(PortalSlotIsReal(0) && PortalSlotFigure(0).empty());
        std::string copy; // made while the game plays the toy (MixedPortal::ReadInPlay)
        const auto copied = [&] {
            for (const auto& entry : fs::directory_iterator(collection))
                if (entry.path().extension() == ".sky" && entry.path().filename() != "figure.sky")
                    copy = datadir::Text(entry.path());
            return !copy.empty() && collection::GetLock(copy).game == "test";
        };
        EXPECT(ReadUntil(copied, 1000));

        // This portal has no speaker: the game is answered all the same.
        EXPECT(g_attached->Write(speaker, sizeof(speaker)));
        uint8_t report[PortalReportSize] = {};
        EXPECT(
            g_attached->Read(report, sizeof(report)) >= 4 && report[0] == 'M' && report[1] == 1 && report[3] == 0x19);

        const int seat = PortalPlaceFigure(figure);
        EXPECT(seat > 0 && !PortalSlotIsReal(seat) && PortalSlotFigure(seat) == figure);
        EXPECT(collection::GetLock(figure).game == "test");
        EXPECT(PortalPlaceFigure(copy) == -1); // the toy plays it
        EXPECT(!PortalReplaceFigures({ { 0, figure } }) && !PortalReplaceFigures({ { 0, "" } }));
        EXPECT(ReadUntil([seat] { return PortalSeen(seat).present && PortalSeen(0).present; }));
        PortalRemoveFigure(seat);
        EXPECT(collection::GetLock(figure).game.empty());
        EXPECT(PortalReplaceFigures({ { seat, figure } }) && collection::GetLock(figure).game == "test");
        EXPECT(Read(save / "portal.txt") == kept);

        PortalShutdown();
        EXPECT(collection::GetLock(figure).game.empty() && collection::GetLock(copy).game.empty());
        EXPECT(!PortalIsConnected() && !g_attached->Write(activate, sizeof(activate)));

        PortalSetKeepRealCopies(false);
        g_attached = localportal::Start(nullptr);
        EXPECT(PortalIsMixed() && !PortalKeepsRealCopies() && PortalRealChoices().empty());
        SetVariable("ARKEYAN_PORTAL_VIRTUAL", "0");
        g_attached = localportal::Start(nullptr);
        EXPECT(PortalIsConnected() && !PortalIsMixed() && !PortalIsEmulated() && PortalPlaceFigure(figure) == -1);
        UnsetVariable("ARKEYAN_PORTAL_VIRTUAL");

        // The emulated portal holds its figures the same way, and leaves them at the end.
        SetVariable("ARKEYAN_PORTAL", "emulated");
        g_attached = localportal::Start(nullptr);
        EXPECT(PortalSlotFigure(3) == figure && collection::GetLock(figure).game == "test");
        PortalRemoveAllFigures();
        EXPECT(collection::GetLock(figure).game.empty() && PortalPlaceFigureAt(figure, 3) == 3);
        PortalShutdown();
        EXPECT(collection::GetLock(figure).game.empty() && Read(save / "portal.txt") == kept);
        SetVariable("ARKEYAN_PORTAL", "none");
        localportal::Start(nullptr);
    }
}

int main()
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("portal-session-test-" + std::to_string(stamp));
    if (!fs::create_directory(root))
        return 1;
    SetVariable("ARKEYAN_COLLECTION", datadir::Text(root / "locks")); // read once: the folder whose figures are locked
    collection::Folder();
    Restore(root);
    Startup(root);
    Full(root);
    Folders(root);
    Api(root);
    Usb();
    Real(root);
    fs::remove_all(root);
    printf("portal session test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
