#include "wii/portal_session.h"
#include "wii/portal.h"
#include "host/collection/datadir.h"
#include "host/portal.h"
#include <SDL3/SDL.h>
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
    using wii::portal::Session;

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
        EXPECT(wii::portal::SessionFolder("test") == root / "data" / "Test");
        EXPECT(wii::portal::CollectionFolder() == root / "data" / "Collection");
        SetVariable("ARKEYAN_PROFILE_DIR", datadir::Text(root / "profile"));
        EXPECT(wii::portal::SessionFolder("test") == root / "profile" / "Test");
        SetVariable("ARKEYAN_SAVE_DIR", datadir::Text(root / "save"));
        EXPECT(wii::portal::SessionFolder("test") == root / "save");
        SetVariable("ARKEYAN_FIGURES", datadir::Text(root / "old collection"));
        EXPECT(wii::portal::CollectionFolder() == root / "old collection");
        SetVariable("ARKEYAN_COLLECTION", datadir::Text(root / "Collection"));
        EXPECT(wii::portal::CollectionFolder() == root / "Collection");
        SetVariable("ARKEYAN_PORTAL", "emulated");
        SetVariable("ARKEYAN_PORTAL_PLACE", "new:1");
        wii::portal::Start();
        EXPECT(g_attached != nullptr && std::string(g_attached->Name()) == "emulated");
        EXPECT(fs::exists(root / "save" / "portal.txt"));
        const std::string state = Read(root / "save" / "portal.txt");
        SetVariable("ARKEYAN_PORTAL", "none");
        wii::portal::Start();
        EXPECT(g_attached == nullptr);
        EXPECT(Read(root / "save" / "portal.txt") == state);
    }

    void Key(SDL_Scancode key)
    {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = key;
        event.key.down = true;
        EXPECT(SDL_PushEvent(&event));
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    }

    // host/portal.h over the session, as the Toy Box and the add / clear keys use it.
    void HostFunctions(const fs::path& root)
    {
        const auto collection = root / "host collection";
        const auto folder = root / "host";
        fs::create_directories(collection);
        const std::string a = datadir::Text(collection / "a.sky"), b = datadir::Text(collection / "b.sky");
        EXPECT(WriteNewFigure(a, CreateBlankFigure(1)));
        EXPECT(WriteNewFigure(b, CreateBlankFigure(2)));
        SetVariable("ARKEYAN_PORTAL", "emulated");
        SetVariable("ARKEYAN_SAVE_DIR", datadir::Text(folder));
        SetVariable("ARKEYAN_COLLECTION", datadir::Text(collection));
        UnsetVariable("ARKEYAN_PORTAL_PLACE");
        wii::portal::Start();
        EXPECT(PortalIsEmulated() && PortalIsConnected() && !PortalIsMixed());
        EXPECT(fs::path(datadir::FromText(PortalSessionFolder())) == folder);
        EXPECT(PortalPlaceFigureAt("a.sky", 3) == 3 && PortalSlotFigure(3) == a);
        EXPECT(Read(folder / "portal.txt") == "3 " + a + "\n");
        EXPECT(PortalReplaceFigures({ { 3, b }, { 5, "a.sky" } }));
        EXPECT(PortalSlotFigure(3) == b && PortalSlotFigure(5) == a);
        EXPECT(Read(folder / "portal.txt") == "3 " + b + "\n5 " + a + "\n");
        EXPECT(!PortalReplaceFigures({ { 3, "missing.sky" } }) && !PortalReplaceFigures({ { 3, {} }, { 3, a } }));
        EXPECT(PortalSlotFigure(3) == b);
        PortalRemoveFigure(5);
        EXPECT(Read(folder / "portal.txt") == "3 " + b + "\n");

        // What the title sees, through the device the game's HID reaches.
        const uint8_t colour[] = { 'C', 1, 2, 3 }, reset[] = { 'R' }, activate[] = { 'A', 1 };
        EXPECT(g_attached != nullptr && g_attached->Write(colour, sizeof(colour)) && g_attached->Write(reset, 1));
        const PortalLightState light = PortalLight();
        EXPECT(light.set && light.r == 1 && light.g == 2 && light.b == 3 && light.commands == 1 && PortalResets() == 1);
        EXPECT(g_attached->Write(activate, sizeof(activate)));
        uint8_t report[64];
        for (int i = 0; i < 200 && !PortalSeen(3).present; ++i)
        {
            g_attached->Read(report, sizeof(report));
            SDL_Delay(5);
        }
        EXPECT(PortalSeen(3).present && !PortalSeen(4).present);

        // F7 places the collection's figures in turn in one slot, F8 clears the portal.
        EXPECT(SDL_Init(SDL_INIT_EVENTS));
        PortalSetHotkeys(SDL_SCANCODE_F7, SDL_SCANCODE_F8);
        Key(SDL_SCANCODE_F7);
        EXPECT(PortalSlotFigure(0) == a);
        Key(SDL_SCANCODE_F7);
        EXPECT(PortalSlotFigure(0) == b && PortalSlotFigure(1).empty());
        Key(SDL_SCANCODE_F8);
        for (int slot = 0; slot < PortalSlotCount; ++slot)
            EXPECT(PortalSlotFigure(slot).empty());
        EXPECT(Read(folder / "portal.txt").empty());
        Key(SDL_SCANCODE_F7);
        EXPECT(Read(folder / "portal.txt").find(a) != std::string::npos); // a slot whose change was reported first
        PortalRemoveAllFigures();
        SDL_Quit();

        SetVariable("ARKEYAN_PORTAL", "none");
        wii::portal::Start();
        EXPECT(!PortalIsEmulated() && !PortalIsConnected() && PortalPlaceFigureAt(a, 0) == -1);
        EXPECT(!PortalReplaceFigures({ { 0, a } }) && PortalSlotFigure(3).empty());
    }
}

namespace wii
{
    void SetHidPortal(PortalBackend* portal) { g_attached = portal; }
}

int main()
{
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("portal-session-test-" + std::to_string(stamp));
    if (!fs::create_directory(root))
        return 1;
    Restore(root);
    Startup(root);
    Full(root);
    Folders(root);
    HostFunctions(root);
    fs::remove_all(root);
    printf("portal session test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
