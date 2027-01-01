// The Wii U host's controllers and portal, with stand-ins for the guest's threads: the samples' layout, the scripted
// presses, the portal's transfers with two Skylanders and two vehicles on it, the overlay and the touch screen.
// usage: ArkeyanWiiuInputTest (SDL's dummy video; scratch folders from ARKEYAN_TEST_DIR or the temp folder)
#include "wiiu/guest.h"
#include "wiiu/input/hid.h"
#include "wiiu/input/input.h"
#include "wiiu/input/samples.h"
#include "host/collection/datadir.h"
#include "host/audio.h"
#include "host/cheats.h"
#include "host/figures/figure_data.h"
#include "host/gamemenu.h"
#include "host/log.h"
#include "host/portal.h"
#include "host/portal_backend.h"
#include "host/portal_speaker.h"
#include "host/second_screen.h"
#include "host/texture_pack.h"
#include "game.h"
#include "platform/platform.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace wiiu::input;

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

    // The game's callbacks, by made-up addresses.
    constexpr uint32_t AttachCallback = 0x02000100, ReadCallback = 0x02000200, ConnectCallback = 0x02000300;
    constexpr uint32_t Client = 0x1234;
    uint32_t g_device = 0, g_connected = 0;
    std::vector<uint32_t> g_connections; // channel, reason, ...
    std::vector<std::vector<uint8_t>> g_reports;
    uint32_t g_buffer = 0;
    uint32_t g_threads = 0;

    PPCContext g_ctx{};

    uint32_t Call(void (*function)(PPCContext& __restrict, uint8_t*), std::initializer_list<uint32_t> arguments)
    {
        PPCRegister* const registers[] = { &g_ctx.r3, &g_ctx.r4, &g_ctx.r5, &g_ctx.r6, &g_ctx.r7, &g_ctx.r8, &g_ctx.r9,
            &g_ctx.r10 };
        size_t i = 0;
        for (uint32_t argument : arguments)
            registers[i++]->u64 = argument;
        function(g_ctx, g_memory.base);
        return g_ctx.r3.u32;
    }
}

WIIU_EXPORT(HIDAddClient);
WIIU_EXPORT(HIDDelClient);
WIIU_EXPORT(HIDRead);
WIIU_EXPORT(HIDSetIdle);
WIIU_EXPORT(HIDSetProtocol);
WIIU_EXPORT(HIDSetReport);
WIIU_EXPORT(HIDGetDescriptor);
WIIU_EXPORT(HIDWrite);
WIIU_EXPORT(VPADRead);
WIIU_EXPORT(VPADControlMotor);
WIIU_EXPORT(KPADRead);
WIIU_EXPORT(KPADSetConnectCallback);
WIIU_EXPORT(WPADProbe);

// --- The rest of the host ---------------------------------------------------------------------------------------------

uint32_t wiiu::CallGuest(PPCContext&, uint8_t*, uint32_t function, std::initializer_list<uint32_t> arguments)
{
    const std::vector<uint32_t> a(arguments);
    if (function == AttachCallback)
    {
        CHECK(a.size() == 3 && a[0] == Client);
        g_device = a[1];
        g_connected = a[2];
        return 1;
    }
    if (function == ReadCallback)
    {
        CHECK(a.size() == 5 && a[1] == 0 && a[2] == g_buffer && a[4] == 77);
        const auto* bytes = static_cast<const uint8_t*>(g_memory.Translate(a[2]));
        g_reports.emplace_back(bytes, bytes + a[3]);
        // As the game does: the next read is asked from inside the callback.
        CHECK(Call(wiiu_export_HIDRead, { a[0], g_buffer, 32, ReadCallback, 77 }) == 0);
        return 0;
    }
    CHECK(function == ConnectCallback);
    g_connections.insert(g_connections.end(), a.begin(), a.end());
    return 0;
}

void wiiu::StartGuestThread(const char*, uint32_t, uint32_t, void (*)(PPCContext&, uint8_t*)) { g_threads++; }

// The sound, the log and the level the debug screen shows.
bool HostAudioActive() { return false; }
uint32_t HostAudioQueuedFrames() { return 0; }
uint32_t AudioUnderruns() { return 0; }
uint32_t AudioVoicesActive() { return 0; }
size_t texpack::Files() { return 0; }
const char* SystemOsName() { return "an OS"; }
const char* SystemCpuName() { return "a CPU"; }
const char* LogBuild() { return "a build"; }
void game::CopyCurrentLevel(char* text, size_t capacity) { snprintf(text, capacity, "a level"); }
uint32_t game::Accent() { return 0xFFFFFF; }
bool g_nightmare = false; // what the game was told of nightmare_from_start
const game::Adapter& game::Current()
{
    static const GameInfo info{ "test", "Test", {}, "Test" };
    static const Adapter adapter = [] {
        Adapter value{ info, nullptr, false, nullptr, {}, {} };
        value.cheats = cheats::Multiplier;
        value.menuPointer = true;
        value.SetNightmareFromStart = [](bool on) { g_nightmare = on; };
        return value;
    }();
    return adapter;
}
static bool g_menuLevel = false;
bool game::InMenuLevel() { return g_menuLevel; }
bool game::FigureArriving() { return false; }
void game::LevelStarted(std::string_view) {}

std::string LogPath() { return {}; }
std::string PreviousLogPath() { return {}; }

namespace
{
    // SDL_setenv_unsafe sets only the Win32 environment on Windows, which getenv does not read.
    void SetVariable(const char* name, const std::string& value)
    {
#ifdef _WIN32
        _putenv_s(name, value.c_str());
#else
        setenv(name, value.c_str(), 1); // NOLINT(concurrency-mt-unsafe)
#endif
    }

    void Samples()
    {
        const uint32_t status = g_memory.SystemAlloc(0x200);
        memset(g_memory.Translate(status), 0xEE, 0x200);
        GamepadState state;
        state.buttons = Button::A | Button::Start;
        state.rightTrigger = 255;
        state.thumbLX = 32767;
        state.thumbRY = -32767;
        state.thumbLY = 3000; // in the dead zone's direction only: the stick is pushed right
        uint32_t held = 0;
        WriteVpad(status, state, { true, 640, 360 }, held);
        const uint32_t vpad = 0x4000 | 0x8 | 0x40; // the bottom button is the console's B
        CHECK(g_memory.Read<uint32_t>(status) == vpad);
        CHECK(g_memory.Read<uint32_t>(status + 4) == vpad);
        CHECK(g_memory.Read<uint32_t>(status + 8) == 0);
        CHECK(g_memory.Read<float>(status + 0xC) > 0.99f);
        CHECK(g_memory.Read<float>(status + 0x18) < -0.99f);
        CHECK(g_memory.Read<uint16_t>(status + 0x52) == 640 && g_memory.Read<uint16_t>(status + 0x54) == 360);
        CHECK(g_memory.Read<uint16_t>(status + 0x56) == 1 && g_memory.Read<uint16_t>(status + 0x58) == 0);
        CHECK(g_memory.Read<uint8_t>(status + VpadStatusSize) == 0xEE); // nothing past the sample
        state.buttons = Button::B;
        WriteVpad(status, state, {}, held);
        CHECK(g_memory.Read<uint32_t>(status + 4) == 0x8000);
        CHECK(g_memory.Read<uint32_t>(status + 8) == (0x4000 | 0x8));

        memset(g_memory.Translate(status), 0xEE, 0x200);
        held = 0;
        WritePro(status, state, held);
        CHECK(g_memory.Read<uint8_t>(status + 0x5C) == 31 && g_memory.Read<uint8_t>(status + 0x5D) == 0);
        CHECK(g_memory.Read<uint8_t>(status + 0x5F) == 0x16);
        CHECK(g_memory.Read<uint32_t>(status + 0x60) == (0x10 | 0x4)); // A and ZR
        CHECK(g_memory.Read<float>(status + 0x6C) > 0.99f);
        CHECK(g_memory.Read<uint8_t>(status + KpadStatusSize) == 0xEE);

        CHECK(StickOf(5000, -5000).x == 0 && StickOf(5000, -5000).y == 0); // a stick at rest never drifts
        CHECK(StickOf(-32768, 0).x == -1);
    }

    void Command(std::initializer_list<uint8_t> bytes)
    {
        std::vector<uint8_t> command(bytes);
        command.resize(32);
        const uint32_t buffer = g_buffer + 32;
        memcpy(g_memory.Translate(buffer), command.data(), command.size());
        CHECK(Call(wiiu_export_HIDSetReport, { 1, 2, 0, buffer, 32, 0, 0 }) == 32);
    }

    // The next report that answers `command`, through the asynchronous read.
    std::vector<uint8_t> Answer(uint8_t command)
    {
        g_reports.clear();
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (std::chrono::steady_clock::now() < end)
        {
            hid::Poll(g_ctx, g_memory.base);
            for (const std::vector<uint8_t>& report : g_reports)
                if (!report.empty() && report[0] == command)
                    return report;
        }
        return std::vector<uint8_t>(32);
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    }

    void Portal(const fs::path& scratch)
    {
        // Two Skylanders and two vehicles: Spitfire on Hot Streak, Stormblade on Sky Slicer.
        const uint16_t toys[] = { 3412, 3224, 3406, 3232 };
        std::vector<std::string> paths;
        for (uint16_t toy : toys)
        {
            paths.push_back(datadir::Text(scratch / "collection" / (std::to_string(toy) + ".sky")));
            CHECK(WriteNewFigure(paths.back(), CreateBlankFigure(toy)));
        }

        g_buffer = g_memory.SystemAlloc(64);
        CHECK(Call(wiiu_export_HIDRead, { 1, g_buffer, 32, ReadCallback, 77 }) == uint32_t(-1)); // no device yet
        CHECK(Call(wiiu_export_HIDAddClient, { Client, AttachCallback }) == 0);
        CHECK(g_threads == 1);
        hid::Poll(g_ctx, g_memory.base);
        CHECK(g_connected == 1);
        CHECK(g_memory.Read<uint32_t>(g_device) == 1);
        const auto* device = static_cast<const uint8_t*>(g_memory.Translate(g_device));
        CHECK(device[8] == 0x30 && device[9] == 0x14 && device[10] == 0x50 && device[11] == 0x01);
        CHECK(g_memory.Read<uint16_t>(g_device + 0x10) == 0x40);

        // As the game starts it.
        CHECK(Call(wiiu_export_HIDSetProtocol, { 1, 0, 0, 0, 0 }) == 0);
        CHECK(Call(wiiu_export_HIDSetIdle, { 1, 0, 0, 0, 0, 0 }) == 0);
        CHECK(Call(wiiu_export_HIDRead, { 1, g_buffer, 32, ReadCallback, 77 }) == 0);
        CHECK(g_reports.empty()); // never answered from inside the call
        Command({ 'R' });
        const std::vector<uint8_t> reset = Answer('R');
        CHECK(reset.size() == 32 && reset[1] == 2 && reset[2] >= 5); // the hardware of SuperChargers' portal
        Command({ 'A', 1 });
        CHECK(Answer('A')[1] == 1);

        for (size_t i = 0; i < paths.size(); i++)
            CHECK(PortalPlaceFigureAt(paths[i], int(i)) == int(i));
        uint32_t present = 0;
        for (int i = 0; i < 20 && present != 0x55; i++)
        {
            const std::vector<uint8_t> status = Answer('S');
            present = status[1] & 0x55u; // two bits a slot, the low one: there
        }
        CHECK(present == 0x55);
        for (uint8_t slot = 0; slot < 4; slot++)
        {
            Command({ 'Q', slot, 1 });
            const std::vector<uint8_t> block = Answer('Q');
            CHECK(block[1] == (0x10 | slot) && block[2] == 1);
            CHECK((block[3] | block[4] << 8) == toys[slot]);
        }
        // What the game writes reaches the figure's file.
        const std::string before = Read(datadir::FromText(paths[1]));
        Command({ 'W', 1, 8, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 });
        CHECK(Answer('W')[1] == 0x11);
        const std::string after = Read(datadir::FromText(paths[1]));
        CHECK(after != before && after.size() == before.size() && after[8 * 16] == 1 && after[8 * 16 + 15] == 16);

        // The Traptanium portal's calls: the endpoint of the speaker, a command, then 32 samples once it is on.
        CHECK(Call(wiiu_export_HIDGetDescriptor, { 1, 2, 0, 0, g_buffer, 10, 0, 0 }) == 10);
        const auto* bytes = static_cast<const uint8_t*>(g_memory.Translate(g_buffer));
        CHECK(bytes[0] == 9 && bytes[1] == 2 && bytes[2] == 41);
        CHECK(Call(wiiu_export_HIDGetDescriptor, { 1, 2, 0, 0, g_buffer, 64, 0, 0 }) == 41);
        CHECK(bytes[36] == 0x02); // out, on endpoint 2
        const uint32_t sound = g_memory.SystemAlloc(64);
        memset(g_memory.Translate(sound), 0, 64);
        g_memory.Write<uint8_t>(sound, 'M');
        g_memory.Write<uint8_t>(sound + 1, 1);
        CHECK(Call(wiiu_export_HIDWrite, { 1, sound, 32, 0, 0 }) == 32);
        CHECK(Answer('M')[1] == 1);
        CHECK(HostSpeakerStream().Queued() == 0);
        CHECK(Call(wiiu_export_HIDWrite, { 1, sound, 64, 0, 0 }) == 64);
        CHECK(HostSpeakerStream().Queued() == 32);
        PortalSetSound(false);
        CHECK(Call(wiiu_export_HIDWrite, { 1, sound, 64, 0, 0 }) == 64);
        CHECK(HostSpeakerStream().Queued() == 32); // "Portal sound" off

        CHECK(Call(wiiu_export_HIDDelClient, { Client }) == 0);
        CHECK(Call(wiiu_export_HIDSetReport, { 1, 2, 0, g_buffer, 32, 0, 0 }) == uint32_t(-1));
    }

    void Key(SDL_Scancode key, bool down)
    {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = SDL_GetKeyFromScancode(key, SDL_KMOD_NONE, false);
        event.key.scancode = key;
        event.key.down = down;
        OnEvent(event);
    }

    void Press(SDL_Scancode key)
    {
        Key(key, true);
        Key(key, false);
        Pump();
    }

    void Click(bool down, float x, float y, SDL_Window* window = nullptr)
    {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = SDL_GetWindowID(window);
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = x;
        event.button.y = y;
        OnEvent(event);
    }

    uint32_t g_status = 0;

    uint32_t VpadHold()
    {
        CHECK(Call(wiiu_export_VPADRead, { 0, g_status, 16, g_status + 0x800 }) == 1);
        CHECK(g_memory.Read<uint32_t>(g_status + 0x800) == 0);
        return g_memory.Read<uint32_t>(g_status);
    }

    // The GamePad's screen: hidden at first, in its own window once chosen, touched there, and hidden by its close button.
    void GamePadWindow()
    {
        using secondscreen::View;
        CHECK(secondscreen::Current().view == View::Hidden);
        Press(SDL_SCANCODE_F10); // key_screens
        CHECK(secondscreen::Current().view == View::Inset);
        CHECK(gamemenu::Current().screensTitle != nullptr && gamemenu::Current().screensWindow);
        CHECK(gamemenu::SetScreens(uint32_t(View::Window)));
        secondscreen::Update();
        SDL_Window* pad = secondscreen::Window();
        CHECK(pad != nullptr);
        if (pad == nullptr)
            return;
        SDL_SetWindowSize(pad, 640, 360);
        SDL_SyncWindow(pad);
        Click(true, 160, 90, pad);
        VpadHold();
        CHECK(g_memory.Read<uint16_t>(g_status + 0x56) == 1);
        CHECK(g_memory.Read<uint16_t>(g_status + 0x52) == 320 && g_memory.Read<uint16_t>(g_status + 0x54) == 180);
        // The window closes under the finger: the touch ends, and the game goes on.
        SDL_Event close{};
        close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
        close.window.windowID = SDL_GetWindowID(pad);
        CHECK(secondscreen::IsFor(close) && OnEvent(close));
        secondscreen::Update();
        Pump();
        VpadHold();
        CHECK(g_memory.Read<uint16_t>(g_status + 0x56) == 0);
        CHECK(secondscreen::Window() == nullptr && secondscreen::Current().view == View::Hidden);
        Press(SDL_SCANCODE_F10);
        CHECK(secondscreen::Current().view == View::Window); // the player's choice, not the corner
        secondscreen::Choose(View::Hidden);
    }

    void Controllers(const fs::path& scratch)
    {
        g_status = g_memory.SystemAlloc(0x1000);
        Pump();
        Pump();
        // ARKEYAN_PRESS holds the bottom button, the Toy Box's script the key of the left bumper.
        const uint32_t scripted = 0x4000, key = 0x20;
        CHECK(VpadHold() == (scripted | key));
        CHECK(Call(wiiu_export_VPADRead, { 1, g_status, 16, g_status + 0x800 }) == 0); // one GamePad only
        CHECK(g_memory.Read<uint32_t>(g_status + 0x800) == uint32_t(-2));

        // Player 2 (ARKEYAN_PRESS2) is a Pro Controller, told to the game once the GamePad is its first controller.
        const uint32_t type = g_status + 0x800;
        CHECK(Call(wiiu_export_KPADSetConnectCallback, { 0, ConnectCallback }) == 0);
        CHECK(Call(wiiu_export_WPADProbe, { 0, type }) != 0);
        CHECK(g_connections.empty());
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        CHECK(Call(wiiu_export_WPADProbe, { 0, type }) == 0 && g_memory.Read<uint32_t>(type) == 31);
        CHECK(Call(wiiu_export_WPADProbe, { 0, type }) == 0);
        CHECK(g_connections == std::vector<uint32_t>({ 0, 0 })); // once
        CHECK(Call(wiiu_export_KPADRead, { 0, g_status, 16 }) == 1);
        CHECK(g_memory.Read<uint32_t>(g_status + 0x60) == 0x400); // Plus
        CHECK(Call(wiiu_export_WPADProbe, { 1, type }) != 0);
        CHECK(Call(wiiu_export_KPADRead, { 1, g_status, 16 }) == 0);

        // The rumble's pattern: half of it on.
        const uint32_t pattern = g_status + 0x900;
        for (uint32_t i = 0; i < 15; i++)
            g_memory.Write<uint8_t>(pattern + i, 0x55);
        CHECK(Call(wiiu_export_VPADControlMotor, { 0, pattern, 120 }) == 0);
        uint16_t left = 0, right = 0;
        uint32_t serial = 0;
        GetHostVibration(0, left, right, serial);
        CHECK(left == 20000 && right == 20000);

        // The GamePad's picture on the window's right half.
        SetTouchRect(640, 0, 640, 360);
        Click(true, 100, 100);
        VpadHold();
        CHECK(g_memory.Read<uint16_t>(g_status + 0x56) == 0); // outside
        Click(false, 100, 100);
        Click(true, 960, 180);
        VpadHold();
        CHECK(g_memory.Read<uint16_t>(g_status + 0x56) == 1);
        CHECK(g_memory.Read<uint16_t>(g_status + 0x52) == 640 && g_memory.Read<uint16_t>(g_status + 0x54) == 360);
        Click(false, 960, 180);
        VpadHold();
        CHECK(g_memory.Read<uint16_t>(g_status + 0x56) == 0);
        // The TV's picture is the one to touch only in the game's menus.
        CHECK(!MenuTakesTouches());
        g_menuLevel = true;
        CHECK(MenuTakesTouches());
        g_menuLevel = false;
        GamePadWindow();

        // The Toy Box takes the keyboard while it is open.
        Press(SDL_SCANCODE_F6);
        CHECK(OverlayOpen());
        CHECK(VpadHold() == scripted);
        Press(SDL_SCANCODE_ESCAPE);
        CHECK(!OverlayOpen());
        CHECK(VpadHold() == (scripted | key));
        // The F3 menu opens, and saves in the game's own sections.
        Press(SDL_SCANCODE_F3);
        CHECK(OverlayOpen());
        Press(SDL_SCANCODE_F3);
        CHECK(!OverlayOpen());
        CHECK(gamemenu::SetVolume(40));
        CHECK(!gamemenu::RestartNeeded());
        CHECK(gamemenu::SetCheatMultiplier(5) && cheats::ActiveMultiplier() == 5);
        CHECK(gamemenu::SetCheatXpLock(true) && cheats::XpFactor() == 0);
        CHECK(!gamemenu::RestartNeeded());
        CHECK(gamemenu::SetVsync(false));
        CHECK(gamemenu::RestartNeeded());
        // The debug screen, as Shift+F3 steps it, and the performance log.
        CHECK(gamemenu::CycleDebugScreen() && gamemenu::UpdateDebugScreen());
        CHECK(gamemenu::DebugScreenText().find("WiiU-1.2.3") != std::string::npos);
        CHECK(gamemenu::CycleDebugScreen() && gamemenu::UpdateDebugScreen());
        CHECK(gamemenu::DebugScreenText().find("scene 1024x576") != std::string::npos);
        CHECK(gamemenu::DebugScreenText().find("7 running") != std::string::npos);
        CHECK(gamemenu::SetPerfLog(true) && gamemenu::PerfLogOn());
        CHECK(gamemenu::SetPerfLog(false) && !gamemenu::PerfLogOn());
        CHECK(!fs::is_empty(scratch / "logs"));
        const std::string saved = Read(scratch / "launcher.ini");
        CHECK(saved.find("debug_screen=2") != std::string::npos);
        CHECK(saved.find("cheat_multiplier=5") != std::string::npos);
        CHECK(saved.find("cheat_xp_lock=1") != std::string::npos);
        CHECK(saved.find("[superchargers_wiiu.audio]") != std::string::npos);
        CHECK(saved.find("[superchargers_wiiu.video]") != std::string::npos);
        const gamemenu::ReportResult report = gamemenu::WriteProblemReport();
        CHECK(report.ok && !Read(datadir::FromText(report.path)).empty());
    }
}

int main()
{
    const char* base = getenv("ARKEYAN_TEST_DIR"); // NOLINT(concurrency-mt-unsafe)
    const fs::path scratch =
        fs::path(base != nullptr ? base : fs::temp_directory_path().string()) / "arkeyan-wiiu-input-test";
    std::error_code error;
    fs::remove_all(scratch, error);
    fs::create_directories(scratch / "collection");
    // Scratch folders only: never the player's collection, settings or saves.
    for (const auto& [name, folder] : { std::pair{ "ARKEYAN_COLLECTION", "collection" }, { "ARKEYAN_SAVE_DIR", "save" },
             { "ARKEYAN_SETTINGS", "launcher.ini" }, { "ARKEYAN_LAUNCHER_INI", "launcher.ini" },
             { "ARKEYAN_DATA", "data" }, { "ARKEYAN_REPORT_DIR", "report" }, { "ARKEYAN_LAUNCHER_LOG_DIR", "logs" } })
        SetVariable(name, datadir::Text(scratch / folder));
    SetVariable("ARKEYAN_PORTAL", "emulated");
    SetVariable("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
    SetVariable("ARKEYAN_PRESS", "a:0:600");
    SetVariable("ARKEYAN_PRESS2", "start:0:600");
    SetVariable("ARKEYAN_TOYBOX_SCRIPT", "hold=Q*600:0");
    SetVariable("ARKEYAN_SECOND_SCREEN_SNAPSHOT", datadir::Text(scratch / "second")); // a window without a display
    std::ofstream(scratch / "launcher.ini")
        << "[input]\nkey_lb = Q\nkey_screens = F10\n[superchargers_wiiu]\nnightmare_from_start = 1\n";

    PlatformInit();
    g_memory.Reserve();
    Samples();

    // The offscreen driver needs OpenGL for a window; the Toy Box draws on the CPU.
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        fprintf(stderr, "SKIP: no video (%s)\n", SDL_GetError());
        return 77;
    }
    SDL_Window* window = SDL_CreateWindow("input", 1280, 720, 0);
    CHECK(window != nullptr);
    SetMenuHost({ .gameVersion = "WiiU-1.2.3", .guestThreads = [] { return 7u; } });
    Start(window);
    CHECK(PortalIsEmulated());
    CHECK(g_nightmare); // before the game starts
    Portal(scratch);
    Controllers(scratch);
    Stop();
    const std::string left = Read(scratch / "launcher.ini");
    CHECK(left.find("screens=top") != std::string::npos && left.find("screens_window=") != std::string::npos);
    SDL_DestroyWindow(window);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    fflush(nullptr);
    if (g_failures == 0)
        fs::remove_all(scratch, error);
    std::_Exit(g_failures == 0 ? 0 : 1); // the Toy Box's threads are still there
}
