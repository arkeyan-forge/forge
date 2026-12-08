// The Toy Box on the Wii host: its key, sent through the window's event pump (wii::video::Pump), opens it; the game's
// input is held back while it is open; a figure it places reaches the emulated portal's session and portal.txt.
// usage: ArkeyanWiiToyboxTest (SDL's dummy video; scratch folders from ARKEYAN_TEST_DIR or the temp folder)
#include "host/collection/datadir.h"
#include "host/figures/figure_data.h"
#include "host/portal.h"
#include "host/portal_backend.h"
#include "host/toybox.h"
#include "wii/portal.h"
#include "wii/remote.h"
#include "wii/video.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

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

    namespace fs = std::filesystem;

    void Key(SDL_Keycode key, bool down)
    {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.key = key;
        event.key.scancode = SDL_GetScancodeFromKey(key, nullptr);
        event.key.down = down;
        SDL_PushEvent(&event);
    }

    void Press(SDL_Keycode key)
    {
        Key(key, true);
        Key(key, false);
        CHECK(wii::video::Pump());
    }

    std::string Read(const fs::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
    }
}

// The game's USB device list (wii/ios_devices.cpp, not in this test): the portal the emulated session attaches.
namespace wii
{
    void SetHidPortal(PortalBackend*) {}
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

int main()
{
    const char* base = getenv("ARKEYAN_TEST_DIR"); // NOLINT(concurrency-mt-unsafe)
    const fs::path scratch =
        fs::path(base != nullptr ? base : fs::temp_directory_path().string()) / "arkeyan-wii-toybox-test";
    std::error_code error;
    fs::remove_all(scratch, error);
    fs::create_directories(scratch / "collection");
    const std::string figure = datadir::Text(scratch / "collection" / "a.sky");
    CHECK(WriteNewFigure(figure, CreateBlankFigure(1)));
    // Scratch folders only: never the player's collection, settings or saves.
    SetVariable("ARKEYAN_COLLECTION", datadir::Text(scratch / "collection"));
    SetVariable("ARKEYAN_SAVE_DIR", datadir::Text(scratch / "save"));
    SetVariable("ARKEYAN_SETTINGS", datadir::Text(scratch / "settings.ini"));
    SetVariable("ARKEYAN_LAUNCHER_INI", datadir::Text(scratch / "launcher.ini"));
    SetVariable("ARKEYAN_DATA", datadir::Text(scratch / "data"));
    SetVariable("ARKEYAN_PORTAL", "emulated");
    SetVariable("ARKEYAN_LAUNCHER_NO_UPDATE_CHECK", "1");
    // Enter held for the game from the start (A on the remote); the figure placed from the Toy Box.
    SetVariable("ARKEYAN_TOYBOX_SCRIPT", ("hold=Return*600:0,place=" + figure + ":0"));
    // The offscreen driver needs OpenGL for a window; the Toy Box draws on the CPU.
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        fprintf(stderr, "SKIP: no video (%s)\n", SDL_GetError());
        return 77;
    }
    SDL_Window* window = SDL_CreateWindow("toybox", 1280, 960, 0);
    CHECK(window != nullptr);

    wii::portal::Start();
    CHECK(PortalIsEmulated());
    ToyboxInit(window);

    // Closed: the game gets Enter (held by the script from the first pump's Toy Box update on).
    CHECK(wii::video::Pump());
    CHECK(wii::video::Pump());
    CHECK(!ToyboxOverlayOpen());
    CHECK((wii::remote::First().HostButtons() & wii::remote::button::A) != 0);

    // F6 through the pump opens it; the game gets nothing while it is open.
    Press(SDLK_F6);
    CHECK(ToyboxOverlayOpen());
    CHECK(wii::remote::First().HostButtons() == 0);

    // The Toy Box's place reached the session and portal.txt.
    CHECK(PortalSlotFigure(0) == figure);
    CHECK(Read(scratch / "save" / "portal.txt").find(figure) != std::string::npos);

    // Escape closes it; Enter, held from before, reaches the game again.
    Press(SDLK_ESCAPE);
    CHECK(!ToyboxOverlayOpen());
    CHECK((wii::remote::First().HostButtons() & wii::remote::button::A) != 0);

    SDL_DestroyWindow(window);
    SDL_Quit();
    fs::remove_all(scratch, error);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
