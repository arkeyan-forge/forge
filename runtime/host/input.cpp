#include "host/input.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include "host/env.h"
#include "netplay/clock.h"

namespace
{
    struct ScriptedPress
    {
        std::chrono::steady_clock::duration at;
        std::chrono::steady_clock::duration length;
        uint16_t button = 0;
        int16_t stickX = 0, stickY = 0; // left stick, for "lup", "ldown", "lleft", "lright"
        int16_t rightX = 0, rightY = 0; // right stick, for "rup", "rdown", "rleft", "rright"
        uint8_t leftTrigger = 0, rightTrigger = 0; // for "lt", "rt"
        float touchX = -1, touchY = -1; // a finger, for "touch500x250": thousandths of the console's touch screen
    };

    constexpr auto PressLength = std::chrono::milliseconds(150);

    struct User
    {
        GamepadState host;
        uint32_t hostPacket = 0;
        std::vector<ScriptedPress> script;
        uint16_t pressed = 0; // PressButtons
        std::chrono::steady_clock::time_point pressedUntil;
        bool connected = false;
        uint16_t vibrationLeft = 0, vibrationRight = 0;
        uint32_t vibrationSerial = 0;
    };

    std::mutex g_mutex;
    User g_users[MaxUsers]; // user 0 is always connected
    const auto g_launch = std::chrono::steady_clock::now();

    uint16_t ButtonByName(const std::string& name)
    {
        static const std::pair<const char*, uint16_t> names[] = {
            { "start", Button::Start },
            { "back", Button::Back },
            { "a", Button::A },
            { "b", Button::B },
            { "x", Button::X },
            { "y", Button::Y },
            { "up", Button::DpadUp },
            { "down", Button::DpadDown },
            { "left", Button::DpadLeft },
            { "right", Button::DpadRight },
            { "lb", Button::LeftShoulder },
            { "rb", Button::RightShoulder },
            { "ls", Button::LeftThumb },
            { "rs", Button::RightThumb },
        };
        for (const auto& [text, button] : names)
        {
            if (name == text)
                return button;
        }
        return 0;
    }

    ScriptedPress PressByName(
        const std::string& name, std::chrono::steady_clock::duration at, std::chrono::steady_clock::duration length)
    {
        const auto axis = [&name](const char* negative, const char* positive) {
            return int16_t(name == negative ? -32767 : name == positive ? 32767 : 0);
        };
        ScriptedPress press{ .at = at, .length = length, .button = ButtonByName(name) };
        press.stickX = axis("lleft", "lright");
        press.stickY = axis("ldown", "lup");
        press.rightX = axis("rleft", "rright");
        press.rightY = axis("rdown", "rup");
        press.leftTrigger = uint8_t(name == "lt" ? 255 : 0);
        press.rightTrigger = uint8_t(name == "rt" ? 255 : 0);
        unsigned x = 0, y = 0;
        if (sscanf(name.c_str(), "touch%ux%u", &x, &y) == 2)
        {
            press.touchX = float(std::min(x, 1000u)) / 1000;
            press.touchY = float(std::min(y, 1000u)) / 1000;
        }
        return press;
    }

    std::chrono::steady_clock::duration ScriptTime()
    {
        return std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(netplay::TimerSeconds(netplay::Enabled(), netplay::g_clock.Elapsed(),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - g_launch).count())));
    }
}

void SetHostGamepad(const GamepadState& pad, int user, bool connected)
{
    GamepadState state = pad;
    state.buttons &= uint16_t(~Button::Home);
    std::lock_guard lock(g_mutex);
    User& u = g_users[user];
    u.connected = user == 0 || connected;
    if (memcmp(&state, &u.host, sizeof(state)) != 0)
    {
        u.host = state;
        u.hostPacket++;
    }
}

void SetHostVibration(int user, uint16_t left, uint16_t right)
{
    if (user < 0 || user >= MaxUsers)
        return;
    std::lock_guard lock(g_mutex);
    User& u = g_users[user];
    if (u.vibrationLeft != left || u.vibrationRight != right)
    {
        u.vibrationLeft = left;
        u.vibrationRight = right;
        u.vibrationSerial++;
    }
}

void GetHostVibration(int user, uint16_t& left, uint16_t& right, uint32_t& serial)
{
    std::lock_guard lock(g_mutex);
    const User& u = g_users[user];
    left = u.vibrationLeft;
    right = u.vibrationRight;
    serial = u.vibrationSerial;
}

bool GamepadConnected(int user)
{
    std::lock_guard lock(g_mutex);
    // The first controller is there from the start (a game that saw no pad at its title may wait for one).
    return user >= 0 && user < MaxUsers && (user == 0 || g_users[user].connected || !g_users[user].script.empty());
}

// ARKEYAN_PRESS_FILE=<file>: lines appended to it while the game runs are presses made at once, "<button>[:<hold seconds>]"
// for the first controller, "2 <button>[:<hold>]" for the second, "3 ..." and "4 ..." for the others (an unattended
// run steered from outside, by looking at the frames it writes; the same names as ARKEYAN_PRESS). A "quit" line closes
// the game (PressFileQuit).
static bool g_pressQuit = false;
static void ReadPressFile()
{
    static const char* path = arkeyanenv::Get("ARKEYAN_PRESS_FILE");
    static size_t offset = 0;
    static auto lastCheck = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    if (path == nullptr || now - lastCheck < std::chrono::milliseconds(100))
        return;
    lastCheck = now;
    FILE* file = fopen(path, "rb");
    if (file == nullptr)
        return;
    fseek(file, 0, SEEK_END);
    size_t size = size_t(ftell(file));
    std::string text(size > offset ? size - offset : 0, '\0');
    fseek(file, long(offset), SEEK_SET);
    size_t got = text.empty() ? 0 : fread(text.data(), 1, text.size(), file);
    fclose(file);
    text.resize(got);
    size_t end = text.rfind('\n');
    if (end == std::string::npos)
        return;
    offset += end + 1;
    size_t start = 0;
    while (start < end)
    {
        size_t stop = text.find('\n', start);
        std::string line = text.substr(start, stop - start);
        start = stop + 1;
        if (!line.empty() && line.back() == '\r') // a file written in text mode on Windows
            line.pop_back();
        int user = 0;
        if (line.size() > 2 && line[0] >= '2' && line[0] < '1' + MaxUsers && line[1] == ' ')
        {
            user = line[0] - '1';
            line.erase(0, 2);
        }
        std::string name = line.substr(0, line.find(':'));
        if (user == 0 && name == "quit")
        {
            g_pressQuit = true;
            continue;
        }
        size_t hold = line.find(':');
        auto length = hold != std::string::npos ? std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                                      std::chrono::duration<double>(atof(line.c_str() + hold + 1)))
                                                : std::chrono::steady_clock::duration(PressLength);
        g_users[user].script.push_back(PressByName(name, now - g_launch, length));
    }
}

bool PressFileQuit()
{
    std::lock_guard lock(g_mutex);
    ReadPressFile();
    return g_pressQuit;
}

void PressButtons(uint16_t buttons, int user)
{
    if (user < 0 || user >= MaxUsers)
        return;
    std::lock_guard lock(g_mutex);
    User& u = g_users[user];
    u.pressed = buttons;
    u.pressedUntil = std::chrono::steady_clock::now() + PressLength;
}

GamepadState GetGamepad(uint32_t& packetNumber, int user)
{
    std::lock_guard lock(g_mutex);
    ReadPressFile();
    const User& u = g_users[user];
    GamepadState state = u.host;
    packetNumber = u.hostPacket;
    if (u.pressed != 0 && std::chrono::steady_clock::now() < u.pressedUntil)
    {
        state.buttons |= u.pressed;
        packetNumber += 0x20000; // distinct from host-only states
    }

    const auto now = ScriptTime();
    for (const auto& press : u.script)
    {
        if (now >= press.at && now < press.at + press.length)
        {
            state.buttons |= press.button;
            if (press.stickX != 0)
                state.thumbLX = press.stickX;
            if (press.stickY != 0)
                state.thumbLY = press.stickY;
            if (press.rightX != 0)
                state.thumbRX = press.rightX;
            if (press.rightY != 0)
                state.thumbRY = press.rightY;
            state.leftTrigger = std::max(state.leftTrigger, press.leftTrigger);
            state.rightTrigger = std::max(state.rightTrigger, press.rightTrigger);
            packetNumber += 0x10000; // distinct from host-only states
        }
    }
    return state;
}

bool ScriptedTouch(float& x, float& y)
{
    std::lock_guard lock(g_mutex);
    const auto now = ScriptTime();
    for (const auto& press : g_users[0].script)
        if (press.touchX >= 0 && now >= press.at && now < press.at + press.length)
        {
            x = press.touchX;
            y = press.touchY;
            return true;
        }
    return false;
}

void LoadInputScript(const char* script, int user)
{
    std::lock_guard lock(g_mutex);
    std::string text = script;
    size_t start = 0;
    while (start < text.size())
    {
        size_t end = text.find(',', start);
        std::string item = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        size_t colon = item.find(':');
        if (colon != std::string::npos)
        {
            using std::chrono::duration_cast;
            using Duration = std::chrono::steady_clock::duration;
            auto at = std::chrono::duration<double>(atof(item.c_str() + colon + 1));
            size_t hold = item.find(':', colon + 1);
            Duration length =
                hold != std::string::npos
                    ? duration_cast<Duration>(std::chrono::duration<double>(atof(item.c_str() + hold + 1)))
                    : PressLength;
            std::string name = item.substr(0, colon);
            g_users[user].script.push_back(PressByName(name, duration_cast<Duration>(at), length));
        }
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
}
