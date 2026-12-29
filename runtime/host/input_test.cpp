// The controllers as the title reads them (host/input.h): a press made by the runtime (PressButtons) adds to the
// player's own buttons on that controller only, for PressLength, then lets go. No SDL, no game data: ./ArkeyanInputTest
#include "host/input.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

namespace
{
    int g_checks = 0, g_failures = 0;
#define EXPECT(condition)                                                                                              \
    do                                                                                                                 \
    {                                                                                                                  \
        g_checks++;                                                                                                    \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
            g_failures++;                                                                                              \
        }                                                                                                              \
    } while (0)
}

int main()
{
    // ARKEYAN_PRESS_FILE is read once, at the first press of the run: set before anything reads the pads.
    const std::filesystem::path pressFile =
        std::filesystem::temp_directory_path() /
        ("ArkeyanInputTest-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".txt");
#ifdef _WIN32
    _putenv_s("ARKEYAN_PRESS_FILE", pressFile.string().c_str());
#else
    setenv("ARKEYAN_PRESS_FILE", pressFile.string().c_str(), 1); // NOLINT(concurrency-mt-unsafe): one thread yet
#endif
    GamepadState held;
    held.buttons = Button::DpadUp | Button::Home; // Home is the shortcuts' only: no title gets it
    SetHostGamepad(held);
    uint32_t before = 0, packet = 0;
    EXPECT(GetGamepad(before).buttons == Button::DpadUp);

    PressButtons(Button::A);
    GamepadState state = GetGamepad(packet);
    EXPECT(state.buttons == (Button::DpadUp | Button::A)); // over the player's own buttons
    EXPECT(packet != before); // the title sees a new state
    EXPECT(GetGamepad(packet, 1).buttons == 0); // the other controller is untouched

    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT(GetGamepad(packet).buttons == Button::DpadUp); // let go

    PressButtons(Button::Start, 1);
    EXPECT(GetGamepad(packet, 1).buttons == Button::Start);
    EXPECT(GetGamepad(packet).buttons == Button::DpadUp);

    // A press file written in text mode on Windows ends its lines in CRLF; "quit" asks the game to close.
    EXPECT(!PressFileQuit());
    if (FILE* file = fopen(pressFile.string().c_str(), "wb"))
    {
        fputs("a\r\nquit\r\n", file);
        fclose(file);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150)); // the file is read at most every 100 ms
    EXPECT(PressFileQuit());
    EXPECT(GetGamepad(packet).buttons == (Button::DpadUp | Button::A));

    // Players 3 and 4 exist once a line names their pad.
    EXPECT(!GamepadConnected(2) && !GamepadConnected(3));
    if (FILE* file = fopen(pressFile.string().c_str(), "ab"))
    {
        fputs("3 start\n4 a\n", file);
        fclose(file);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    GetGamepad(packet); // reads the file
    EXPECT(GamepadConnected(2) && GetGamepad(packet, 2).buttons == Button::Start);
    EXPECT(GamepadConnected(3) && GetGamepad(packet, 3).buttons == Button::A);
    EXPECT(!GamepadConnected(4));

    // The stick clicks have names too: Spyro's Adventure's "drop out" is the right one.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    if (FILE* file = fopen(pressFile.string().c_str(), "ab"))
    {
        fputs("2 rs\n3 ls\n", file);
        fclose(file);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    GetGamepad(packet);
    EXPECT(GetGamepad(packet, 1).buttons == Button::RightThumb);
    EXPECT(GetGamepad(packet, 2).buttons == Button::LeftThumb);

    // The right stick and a finger on the console's touch screen.
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    float x = -1, y = -1;
    EXPECT(!ScriptedTouch(x, y));
    if (FILE* file = fopen(pressFile.string().c_str(), "ab"))
    {
        fputs("rup\ntouch500x250\n", file);
        fclose(file);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    EXPECT(GetGamepad(packet).thumbRY == 32767 && GetGamepad(packet).thumbRX == 0);
    EXPECT(ScriptedTouch(x, y) && x == 0.5f && y == 0.25f);
    std::error_code ignored;
    std::filesystem::remove(pressFile, ignored);

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
