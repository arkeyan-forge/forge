// Checks the Toy Box built as a library without the Xbox host (ArkeyanToybox and its default host, no ArkeyanRuntime):
// its open key opens it, and a place from it reaches the portal's functions (a fake emulated portal here).
// usage: ArkeyanToyboxLibraryTest (SDL's dummy video; scratch folders from ARKEYAN_TEST_DIR or the temp folder)
#include "host/portal.h"
#include "host/portal_backend.h"
#include "host/portal_setup.h"
#include "host/toybox.h"
#include "host/toybox/model.h"
#include "host/toybox_host.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
    int g_checks = 0, g_failures = 0;

#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)

    std::vector<std::string> g_placed;
    std::string g_folder;
    int g_players[2] = { 1, 0 }; // the game's player of each slot's figure

    void Key(SDL_Keycode key, bool down)
    {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = key;
        event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
        event.key.down = down;
        ToyboxHandleEvent(event);
    }

    void Press(SDL_Keycode key, int times = 1)
    {
        for (int i = 0; i < times; i++)
        {
            Key(key, true);
            Key(key, false);
        }
    }
}

// The host's game: this test's.
const char* ToyboxGameId() { return "test"; }

// A fake emulated portal: the Toy Box's places land in g_placed.
void PortalSetKeepRealCopies(bool) {}
std::vector<PortalRealChoice> PortalRealChoices() { return {}; }
void PortalChooseReal(const std::string&, bool) {}
uint64_t PortalRealWriteFailures() { return 0; }
bool PortalKeepsRealCopies() { return false; }
bool PortalIsConnected() { return true; }
int PortalPlaceFigure(const std::string& path)
{
    g_placed.push_back(path);
    return int(g_placed.size()) - 1;
}
int PortalPlaceFigureAt(const std::string& path, int) { return PortalPlaceFigure(path); }
bool PortalReplaceFigures(const std::vector<PortalFigureChange>& changes)
{
    for (const PortalFigureChange& change : changes)
    {
        g_placed.resize(std::max(g_placed.size(), size_t(change.slot) + 1));
        g_placed[size_t(change.slot)] = change.path;
    }
    return true;
}
void PortalRemoveFigure(int) {}
void PortalPlaceNextFigure() {}
void PortalRemoveAllFigures() { g_placed.clear(); }
void PortalSetHotkeys(int, int) {}
bool PortalIsEmulated() { return true; }
bool PortalIsMixed() { return false; }
bool PortalSlotIsReal(int) { return false; }
std::string PortalSlotFigure(int slot)
{
    return slot >= 0 && slot < int(g_placed.size()) ? g_placed[size_t(slot)] : std::string();
}
std::string PortalSessionFolder() { return g_folder; }
bool PortalSeatWritable(int) { return true; }
PortalSlotSeen PortalSeen(int) { return {}; }
PortalLightState PortalLight() { return {}; }
uint64_t PortalResets() { return 0; }
PortalRealState PortalReal() { return {}; }
PortalProblem PortalSystemProblem() { return PortalProblem::None; }
bool PortalLogEnabled() { return false; }
int PortalOnlineSlot(int, int) { return -1; }
bool LoadFigure(const std::string&, FigureData&) { return false; }

// Four players, each with a pad or the keyboard, and `user` (0 to 3) opened it (`crossed`: the second pad started the
// game and plays Player 1): the focus passes over the others' seats
// on its way to Add, and the figure made there is offered to them, under their name.
static void AddAs(int user, bool crossed)
{
    using toybox::Command;
    toybox::Owner owner;
    owner.player = user;
    if (crossed)
        std::swap(owner.plays[0], owner.plays[1]);
    const int player = owner.PlayerOf(user);
    owner.pads[1] = owner.pads[2] = owner.pads[3] = true;
    toybox::Model model;
    model.owner = &owner;
    model.game = "ssa";
    model.localPlayers = 4;
    model.Init(false);
    CHECK(model.seats.size() == 6); // four players, magic item, adventure
    model.Open(toybox::Screen::Home, -1);
    CHECK(model.seat == player);
    model.homeRow = toybox::Model::Row::Seats;
    for (int moves = 0; moves < 8 && model.column < int(model.seats.size()); moves++)
    {
        CHECK(model.SeatWritable(model.column));
        model.Run(Command::Right);
    }
    CHECK(model.column == int(model.seats.size()));
    model.Run(Command::Accept);
    CHECK(model.screen == toybox::Screen::Add);
    model.Run(Command::Accept); // its versions
    model.Run(Command::Accept); // made
    CHECK(model.screen == toybox::Screen::Name);
    const std::string number = std::to_string(player + 1);
    int named = 0;
    for (const std::string& suggestion : model.name.suggestions)
        named += suggestion.starts_with("Player ") ? 1 : 0;
    CHECK(named == 1);
    model.Run(Command::Accept);
    CHECK(!model.dialogs.empty() && model.dialogs.back().buttons[0] == "Put it on Player " + number + " now");
    // The wheel and LB/RB pass over them too, back to the opener's.
    model.dialogs.clear();
    model.OpenWheel(player);
    for (int step = 0; step < 3; step++)
    {
        CHECK(model.SeatWritable(model.wheel.seat));
        model.WheelSeat(1);
    }
    CHECK(model.wheel.seat == player);
}

// SDL_setenv_unsafe sets only the Win32 environment on Windows, which getenv does not read.
static void SetVariable(const char* name, const std::string& value)
{
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
}

// The launcher's answers to the portal's setup (its portal_driver.h): anything else is a refusal.
static void CheckSetupAnswers()
{
    using portalsetup::FromExitCode, portalsetup::State;
    CHECK(FromExitCode(0x20000001) == State::Done && FromExitCode(0x20000002) == State::Replug);
    CHECK(FromExitCode(0x20000003) == State::Gone && FromExitCode(0x20000004) == State::NoDriver);
    CHECK(FromExitCode(0x20000006) == State::Declined && FromExitCode(0x20000007) == State::Late);
    for (uint32_t other : { 0u, 1u, 0x20000000u, 0x20000005u, 0x20000008u, 0xC0000005u })
        CHECK(FromExitCode(other) == State::Refused);
    // Nothing to ask without a launcher, or with a path that is not one.
    CHECK(!portalsetup::Available());
    SetVariable("ARKEYAN_LAUNCHER_EXE", "launcher.exe");
    CHECK(!portalsetup::Available());
    portalsetup::Start();
    CHECK(portalsetup::Now() == State::Idle);
}

int main()
{
    CheckSetupAnswers();
    const char* base = getenv("ARKEYAN_TEST_DIR"); // NOLINT(concurrency-mt-unsafe)
    std::filesystem::path scratch =
        std::filesystem::path(base != nullptr ? base : std::filesystem::temp_directory_path().string()) /
        "arkeyan-toybox-library-test";
    std::error_code error;
    std::filesystem::remove_all(scratch, error);
    std::filesystem::create_directories(scratch / "collection");
    g_folder = scratch.string();
    // Scratch folders only: never the player's collection, settings or saves.
    SetVariable("ARKEYAN_COLLECTION", (scratch / "collection").string());
    SetVariable("ARKEYAN_SAVE_DIR", scratch.string());
    SetVariable("ARKEYAN_SETTINGS", (scratch / "settings.ini").string());
    SetVariable("ARKEYAN_LAUNCHER_INI", (scratch / "launcher.ini").string());
    SetVariable("ARKEYAN_DATA", (scratch / "data").string());
    SetVariable("ARKEYAN_TOYBOX_SCRIPT", "place=figure.bin:0");
    // The offscreen driver needs OpenGL for a window; the Toy Box draws on the CPU.
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        fprintf(stderr, "SKIP: no video (%s)\n", SDL_GetError());
        return 77;
    }
    SDL_Window* window = SDL_CreateWindow("toybox", 1280, 720, 0);
    if (window == nullptr)
        fprintf(stderr, "no window: %s\n", SDL_GetError());
    CHECK(window != nullptr);

    ToyboxInit(window);
    CHECK(!ToyboxOverlayOpen());
    Key(SDLK_F6, true);
    Key(SDLK_F6, false);
    CHECK(ToyboxOverlayOpen());

    ToyboxUpdate();
    CHECK(g_placed.size() == 1 && g_placed[0] == "figure.bin");

    // Left from the page's leftmost element is the rail; Back there gives the focus back without closing.
    Key(SDLK_LEFT, true);
    Key(SDLK_LEFT, false);
    Key(SDLK_ESCAPE, true);
    Key(SDLK_ESCAPE, false);
    CHECK(ToyboxOverlayOpen());

    // The same from the first seat (Up from the empty state): Left past it is the rail, not a stop.
    Press(SDLK_UP);
    Press(SDLK_LEFT, 4);
    Press(SDLK_ESCAPE);
    CHECK(ToyboxOverlayOpen());

    // Without a game menu the rail holds the Toy Box alone (the other pages are the menu's): Down stays on it, A opens
    // it again.
    Press(SDLK_LEFT);
    Press(SDLK_DOWN, 4);
    Press(SDLK_RETURN);
    CHECK(ToyboxOverlayOpen());
    Press(SDLK_ESCAPE);
    CHECK(!ToyboxOverlayOpen());

    Key(SDLK_F6, true);
    Key(SDLK_F6, false);
    CHECK(ToyboxOverlayOpen());
    Key(SDLK_ESCAPE, true);
    Key(SDLK_ESCAPE, false);
    CHECK(!ToyboxOverlayOpen());

    // A report names the toys on the portal as the catalogue does, never as the player does.
    {
        toybox::Model model;
        collection::Figure figure;
        figure.path = "alice.bin";
        figure.label = "Alice's own";
        figure.toy = collection::Catalogue::Get().Find(16);
        CHECK(figure.toy != nullptr);
        model.figures = { figure };
        model.seats.assign(3, {});
        model.seats[0].seat.id = "p1";
        model.seats[0].path = figure.path;
        model.seats[2].seat.id = "p2";
        model.seats[2].physical = true; // a real toy the game has not read
        CHECK(figure.toy != nullptr &&
              model.ToysForReport() == figure.toy->name + " (p1) + an unknown toy (p2, real portal)");
    }

    for (int user = 0; user < 4; user++)
    {
        AddAs(user, false);
        AddAs(user, true);
    }
    // Every seat free (one player, on the second pad that started the game): still the seat they play.
    {
        toybox::Owner owner;
        owner.player = owner.keyboard = 1;
        std::swap(owner.plays[0], owner.plays[1]);
        toybox::Model model;
        model.owner = &owner;
        model.game = "ssa";
        model.Init(false);
        model.Open(toybox::Screen::Home, -1);
        CHECK(model.SeatWritable(0) && model.SeatWritable(1) && model.seat == 0);
    }

    // The game gives the figure of the second slot to Player 1: the seats hold what each player plays.
    {
        const std::string first = collection::Create(16), second = collection::Create(9);
        CHECK(!first.empty() && !second.empty());
        toybox::Model model;
        model.game = "ssa"; // one that reads them
        model.Init(false);
        model.seats.assign(2, {});
        for (size_t i = 0; i < 2; i++)
            model.seats[i].seat = { i == 0 ? "p1" : "p2", int(i) + 1, { collection::Category::Core } };
        g_placed = { first, second };
        model.swapInTurn = true;
        model.playerOfSlot = [](int slot) { return slot > 1 ? -1 : g_players[slot]; };
        uint64_t now = SDL_GetTicksNS() + 1'000'000'000;
        model.Tick(now);
        CHECK(model.seats[0].path == second && model.seats[0].slot == 1 && model.seats[0].seat.id == "p1");
        CHECK(model.seats[1].path == first && model.seats[1].slot == 0 && model.seats[1].seat.id == "p2");

        // Swap players: both leave, and each comes once the game has the players as the seats show them.
        CHECK(model.RemoteSwap().empty() && model.seats[0].path.empty() && model.seats[1].path.empty());
        CHECK(model.Swapping(0) && model.Swapping(1) && !model.RemoteSwap().empty());
        model.Tick(now += 300'000'000);
        CHECK(model.seats[0].path.empty()); // the game has not seen them leave
        g_players[0] = g_players[1] = -1;
        model.Tick(now += 300'000'000);
        CHECK(model.seats[0].path == first && model.seats[0].slot == 0 && !model.Swapping(0));
        model.Tick(now += 300'000'000);
        CHECK(model.seats[1].path.empty() && model.Swapping(1));
        g_players[0] = 0;
        model.Tick(now += 300'000'000);
        CHECK(model.seats[0].path == first && model.seats[1].path == second && !model.Swapping(1));
    }

    SDL_DestroyWindow(window);
    SDL_Quit();
    std::filesystem::remove_all(scratch, error);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
