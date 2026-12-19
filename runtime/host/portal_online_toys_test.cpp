// A real portal's toys in an online session (host/portal_online_toys.h): one emulated portal stands for the hardware, the
// other for the game's. Run with no arguments; exit code 0 = pass.
#include "host/portal_online_toys.h"
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace
{
    int g_checks;
    int g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    class Hardware final : public PortalBackend
    {
    public:
        const char* Name() const override { return "test"; }
        bool IsConnected() override { return true; }
        bool Write(const uint8_t* command, size_t size) override
        {
            if (command[0] == 'W' && refuseWrites)
                return true;
            if (command[0] == 'Q' || command[0] == 'W')
                waiting = true;
            else if (command[0] == 'C')
                lightDuringBlock |= waiting;
            return portal.Write(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            const size_t size = portal.Read(report, capacity);
            if (size > 0 && (report[0] == 'Q' || report[0] == 'W'))
                waiting = false;
            return size;
        }
        EmulatedPortal portal;
        bool refuseWrites = false, waiting = false, lightDuringBlock = false;
    };

    // One seat, on slot 3, applied at once.
    class Game final : public OnlineToys::Session
    {
    public:
        int Put(const std::string& file) override
        {
            FigureData image;
            if (busy || portal.Holds(3) || !LoadFigure(file, image))
                return -1;
            puts.push_back(file);
            return portal.Place(image, file, 3);
        }
        bool TakeOff(int slot) override
        {
            if (busy)
                return false;
            takenOff.push_back(slot);
            portal.Remove(slot);
            return true;
        }
        std::optional<FigureData> Image(const std::string& file) override
        {
            if (auto data = portal.Data(file))
                return data;
            FigureData data;
            return LoadFigure(file, data) ? std::optional(data) : std::nullopt;
        }
        void Write(int block, uint8_t value)
        {
            uint8_t command[3 + FigureBlockSize] = { 'W', 0x13, uint8_t(block) };
            memset(command + 3, value, FigureBlockSize);
            portal.Write(command, sizeof(command));
        }
        EmulatedPortal portal;
        std::vector<std::string> puts;
        std::vector<int> takenOff;
        bool busy = false;
    };

    class Copies final : public RealCopies
    {
    public:
        bool Unchanged(const FigureData&) override { return false; }
        Plan Placed(const FigureData& toy) override
        {
            asked++;
            Plan plan;
            plan.kind = wait ? Plan::Kind::Wait : Plan::Kind::Play;
            plan.image = toy;
            plan.image[8 * FigureBlockSize] = 0x77; // the copy is ahead of the toy
            return plan;
        }
        void Saved(const FigureData& image) override { saved = image; }
        void ToyWrote(const FigureData&, int block, bool confirmed) override
        {
            (confirmed ? written : missed) |= uint64_t(1) << block;
        }
        void Lifted(const FigureData&) override { lifted++; }
        bool wait = true;
        int asked = 0, lifted = 0;
        uint64_t written = 0, missed = 0;
        FigureData saved{};
    };

    struct Run
    {
        OnlineToys& toys;
        OnlineToys::Clock::time_point now{ std::chrono::seconds(1) };
        void For(int steps)
        {
            for (int i = 0; i < steps; i++, now += std::chrono::milliseconds(20))
                toys.Step(now);
        }
    };

    uint8_t ByteOf(EmulatedPortal& portal, const FigureData& toy, int block)
    {
        const int slot = portal.SlotOfSerial(toy.data());
        const uint8_t query[] = { 'Q', uint8_t(0x10 | slot), uint8_t(block) };
        portal.Write(query, sizeof(query));
        uint8_t report[PortalReportSize];
        for (int i = 0; i < 50; i++)
            if (portal.Read(report, sizeof(report)) > 3 && report[0] == 'Q')
                return report[3];
        return 0;
    }

    void Toys(const std::string& folder)
    {
        Hardware hardware;
        Game game;
        OnlineToys toys(hardware, game, folder, nullptr);
        Run run{ toys };
        run.For(5);
        CHECK(game.puts.empty());
        uint8_t id[4];
        CHECK(toys.Model(id) == 2);

        // Put on: read whole, one placement for both games.
        const FigureData spyro = CreateBlankFigure(14);
        hardware.portal.Place(spyro, {});
        run.For(200);
        CHECK(game.puts.size() == 1 && game.portal.Holds(3) && game.Image(game.puts[0]) == spyro);

        // What the game writes reaches the toy; the light goes between the blocks.
        const uint8_t light[] = { 'C', 1, 2, 3 };
        game.Write(9, 0x5A);
        for (int i = 0; i < 40; i++)
        {
            toys.Send(light, sizeof(light));
            run.For(1);
        }
        CHECK(ByteOf(hardware.portal, spyro, 9) == 0x5A && toys.Failures() == 0);
        CHECK(hardware.portal.LightColor().b == 3 && !hardware.lightDuringBlock);

        // Lifted with a write that did not reach it: reported. The session is busy at first: one removal all the same.
        hardware.refuseWrites = true;
        game.Write(10, 0x6B);
        run.For(10);
        game.busy = true;
        const int slot = hardware.portal.SlotOfSerial(spyro.data());
        FigureData lifted = spyro;
        memset(lifted.data() + 9 * FigureBlockSize, 0x5A, FigureBlockSize);
        hardware.portal.Remove(slot);
        run.For(20);
        CHECK(toys.Failures() >= 1 && game.takenOff.empty());
        game.busy = false;
        run.For(20);
        CHECK(game.takenOff == std::vector<int>{ 3 } && !game.portal.Holds(3));

        // Back on: the same figure, and the block it missed is written.
        hardware.refuseWrites = false;
        hardware.portal.Place(lifted, {});
        run.For(250);
        CHECK(game.puts.size() == 2 && game.puts[1] == game.puts[0]);
        CHECK(ByteOf(hardware.portal, spyro, 10) == 0x6B);

        // Played elsewhere meanwhile: the toy's own progress comes in, as a new figure.
        hardware.portal.Remove(hardware.portal.SlotOfSerial(spyro.data()));
        run.For(20);
        FigureData elsewhere = lifted;
        elsewhere[12 * FigureBlockSize] = 0x33;
        hardware.portal.Place(elsewhere, {});
        run.For(250);
        CHECK(game.puts.size() == 3 && game.puts[2] != game.puts[0] && game.Image(game.puts[2]) == elsewhere);

        // The end: the last write reaches the toy before Finish returns.
        game.Write(13, 0x44);
        toys.Start();
        toys.Finish(std::chrono::seconds(5));
        CHECK(ByteOf(hardware.portal, spyro, 13) == 0x44);
    }

    void KeptCopies(const std::string& folder)
    {
        Hardware hardware;
        Game game;
        Copies copies;
        OnlineToys toys(hardware, game, folder, &copies);
        Run run{ toys };
        const FigureData spyro = CreateBlankFigure(14);
        hardware.portal.Place(spyro, {});
        run.For(200);
        CHECK(copies.asked > 1 && game.puts.empty()); // the player has not chosen yet
        copies.wait = false;
        run.For(200);
        CHECK(game.puts.size() == 1 && copies.written == uint64_t(1) << 8);
        CHECK(ByteOf(hardware.portal, spyro, 8) == 0x77);
        game.Write(9, 0x5A);
        run.For(50);
        CHECK(copies.saved[9 * FigureBlockSize] == 0x5A && copies.written == uint64_t(3) << 8 && copies.missed == 0);
        // Lifted before the last write was sent: the copy knows what the toy misses.
        game.Write(10, 0x6B);
        hardware.portal.Remove(hardware.portal.SlotOfSerial(spyro.data()));
        run.For(20);
        CHECK(copies.lifted == 1 && copies.missed == uint64_t(1) << 10 && copies.saved[10 * FigureBlockSize] == 0x6B);
    }

    void Seats()
    {
        using collection::Category;
        using Kind = OnlineSlotUse::Kind;
        collection::Game game;
        for (const int player : { 1, 2 })
            game.seats.push_back(
                { "p" + std::to_string(player), player, { Category::Core, Category::SwapTop, Category::SwapBottom } });
        game.seats.push_back({ "item", 0, { Category::MagicItem } });
        collection::Toy core, top, bottom, item;
        top.category = Category::SwapTop;
        bottom.category = Category::SwapBottom;
        item.category = Category::MagicItem;
        OnlineSlotUse slots[5];
        const auto use = [&](int slot) { return slots[slot]; };
        const auto host = [](int player) { return player != 2; };
        const auto guest = [](int player) { return player == 2; };
        using Slots = std::vector<int>;

        CHECK(ChooseOnlineSeat(game, &core, host, use) == Slots{ 0 });
        CHECK(ChooseOnlineSeat(game, &core, guest, use) == Slots{ 2 });
        CHECK(ChooseOnlineSeat(game, nullptr, guest, use) == Slots{ 2 });
        CHECK(ChooseOnlineSeat(game, &item, host, use) == Slots{ 4 });
        CHECK(ChooseOnlineSeat(game, &item, guest, use).empty());
        // A swapper of the room gives both slots; one put on in play keeps its seat.
        slots[2] = { Kind::Room, &top };
        slots[3] = { Kind::Room, &bottom };
        CHECK((ChooseOnlineSeat(game, &core, guest, use) == Slots{ 2, 3 }));
        CHECK((ChooseOnlineSeat(game, &bottom, guest, use) == Slots{ 3, 2 }));
        slots[2].kind = slots[3].kind = Kind::Taken;
        CHECK(ChooseOnlineSeat(game, &core, guest, use).empty());
        // A half joins the other half, never a whole Skylander.
        slots[3] = {};
        CHECK(ChooseOnlineSeat(game, &bottom, guest, use) == Slots{ 3 });
        CHECK(ChooseOnlineSeat(game, &top, guest, use).empty());
        slots[2].toy = &core;
        CHECK(ChooseOnlineSeat(game, &bottom, guest, use).empty());
    }
}

int main()
{
    const std::filesystem::path folder =
        std::filesystem::temp_directory_path() /
        ("ArkeyanOnlineToysTest_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(folder);
    Seats();
    KeptCopies(folder.string());
    Toys(folder.string());
    std::filesystem::remove_all(folder);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
