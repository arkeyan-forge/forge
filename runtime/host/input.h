#pragma once

#include <cstdint>

// XINPUT_GAMEPAD as the title sees it.
struct GamepadState
{
    uint16_t buttons = 0;
    uint8_t leftTrigger = 0;
    uint8_t rightTrigger = 0;
    int16_t thumbLX = 0;
    int16_t thumbLY = 0;
    int16_t thumbRX = 0;
    int16_t thumbRY = 0;
};

namespace Button
{
    constexpr uint16_t DpadUp = 0x0001, DpadDown = 0x0002, DpadLeft = 0x0004, DpadRight = 0x0008;
    constexpr uint16_t Start = 0x0010, Back = 0x0020, LeftThumb = 0x0040, RightThumb = 0x0080;
    constexpr uint16_t LeftShoulder = 0x0100, RightShoulder = 0x0200;
    constexpr uint16_t A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000;
    constexpr uint16_t Home = 0x0400; // the pad's own Home (Xbox, PS) button: for the shortcuts, never given to a title
}

// Four controllers, as on the console: user 0 (the keyboard, the first gamepad), user 1 (the second gamepad, Player 2),
// users 2 and 3 (the third and fourth gamepads, Players 3 and 4). Users 1 to 3 are reported to the title only once they
// have a device (SetHostGamepad, or a script: ARKEYAN_PRESS2 to ARKEYAN_PRESS4, a press file line "3 start").
constexpr int MaxUsers = 4;

// Called on the host's main thread with the latest physical state (gamepad, keyboard) of a user. `connected` false removes
// the device of users 1 to 3 (user 0 is always there). Button::Home stops here.
void SetHostGamepad(const GamepadState& state, int user = 0, bool connected = true);

// Whether the title sees a controller for this user.
bool GamepadConnected(int user);

// The state the title reads for a controller, and a counter that changes whenever it does.
GamepadState GetGamepad(uint32_t& packetNumber, int user = 0);

// ARKEYAN_PRESS="start:6,a:9,lup:20:3" presses a button for 150 ms at each time (seconds since launch), for unattended
// runs; a third field holds it that many seconds. lup/ldown/lleft/lright push the left stick all the way, rup/rdown/rleft/
// rright the right one; touch500x250 is a finger at these thousandths of the console's touch screen. ARKEYAN_PRESS2
// to ARKEYAN_PRESS4 are the same script for the other controllers (users 1 to 3), which then exist.
void LoadInputScript(const char* script, int user = 0);

// A "touch" item of the first script held now, 0 to 1.
bool ScriptedTouch(float& x, float& y);

// Presses these buttons on a user's controller for as long as a ARKEYAN_PRESS item (150 ms) from now, over the player's own:
// the title sees a real press. A game's menu pointer picks an item with it (host/mouse.h, MenuPointer). Any thread.
void PressButtons(uint16_t buttons, int user = 0);
// A "quit" line of ARKEYAN_PRESS_FILE: the harness asks the game to close as its window would (Windows has no SIGTERM).
bool PressFileQuit();

// The vibration the title asked for (XamInputSetState): both motors, 0-65535, per user. The host's main loop sends it to
// that user's pad, scaled by the player's rumble setting (pad_map.h). `serial` changes with every request.
void SetHostVibration(int user, uint16_t left, uint16_t right);
void GetHostVibration(int user, uint16_t& left, uint16_t& right, uint32_t& serial);
