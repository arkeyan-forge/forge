#pragma once

// The Wii remotes the game reads (docs/runtime/wii/remotes.md): remote 1 is always connected and its buttons come from
// the host's input and from scripts for the tests (ARKEYAN_WII_PRESS, ARKEYAN_WII_CLASSIC). Its Classic is always connected.
// The remotes' library above the Bluetooth stack (WPADProbe, KPADRead) is answered by the host, so the radio and the
// remotes' reports are never made.
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace wii::remote
{
    // WPAD's button bits, as KPADStatus holds them.
    namespace button
    {
        constexpr uint32_t Left = 0x0001, Right = 0x0002, Down = 0x0004, Up = 0x0008, Plus = 0x0010;
        constexpr uint32_t Two = 0x0100, One = 0x0200, B = 0x0400, A = 0x0800, Minus = 0x1000, Home = 0x8000;
    }

    namespace classic
    {
        constexpr uint32_t Up = 0x0001, Left = 0x0002, ZR = 0x0004, X = 0x0008, A = 0x0010, Y = 0x0020;
        constexpr uint32_t B = 0x0040, ZL = 0x0080, R = 0x0200, Plus = 0x0400, Home = 0x0800, Minus = 0x1000;
        constexpr uint32_t L = 0x2000, Down = 0x4000, Right = 0x8000;
    }

    // Keep SDL's raw axes so normalization and Y inversion share the sampled button state.
    struct Gamepad
    {
        bool connected = false;
        uint32_t buttons = 0;
        int16_t leftX = 0, leftY = 0, rightX = 0, rightY = 0;
        int16_t leftTrigger = 0, rightTrigger = 0;
    };

    struct Keyboard
    {
        bool up = false, down = false, left = false, right = false;
        bool enter = false, backspace = false, x = false, y = false;
        bool q = false, e = false, z = false, c = false;
        bool equals = false, minus = false, h = false;
    };

    // Keyboard values in KPAD coordinates: Y up, sticks -1..1, triggers 0..1.
    struct KeyboardClassic
    {
        uint32_t buttons = 0;
        float leftX = 0.0f, leftY = 0.0f, leftTrigger = 0.0f, rightTrigger = 0.0f;
    };
    KeyboardClassic KeyboardToClassic(const Keyboard& keys);

    // One scripted press: `buttons` held from read `first` for `count` reads.
    struct Press
    {
        uint32_t buttons = 0, first = 0, count = 0;
    };
    // "A@120+10,B@300": A held for reads 120-129, B for read 300 alone (each name: A B 1 2 + - H U D L R).
    bool ParseScript(const std::string& text, std::vector<Press>& out, std::string& error);

    enum class StickAxis
    {
        None,
        LeftX,
        LeftY,
        RightX,
        RightY
    };
    struct ClassicPress
    {
        uint32_t buttons = 0, first = 0, count = 0;
        StickAxis axis = StickAxis::None;
        float value = 0.0f;
    };
    // "AL@0+10,lx=-0.8@10+20": Classic buttons or one axis in KPAD coordinates, counted in the same reads.
    bool ParseClassicScript(const std::string& text, std::vector<ClassicPress>& out, std::string& error);

    constexpr uint32_t Remotes = 4;
    constexpr uint32_t StatusSize = 0xF0; // KPADStatus in this SDK

    class Remote
    {
    public:
        // The host's buttons, from its input thread.
        void SetHostButtons(uint32_t buttons) { m_host.store(buttons, std::memory_order_relaxed); }
        uint32_t HostButtons() const { return m_host.load(std::memory_order_relaxed); }
        void SetHostGamepad(const Gamepad& gamepad);
        void SetHostKeyboard(const KeyboardClassic& keyboard);
        uint32_t DeviceType() const { return 2; }
        void SetScript(std::vector<Press> presses) { m_script = std::move(presses); }
        void SetClassicScript(std::vector<ClassicPress> presses);

        // KPADRead(remote 1, status, length): one sample, big-endian, into `status` (StatusSize bytes); the read
        // after it is the next in the script's count.
        void Sample(uint8_t* status);
        uint32_t Reads() const { return m_reads; }

    private:
        std::atomic<uint32_t> m_host{ 0 };
        std::vector<Press> m_script;
        uint32_t m_reads = 0, m_held = 0, m_classicHeld = 0;
        std::mutex m_inputMutex;
        Gamepad m_gamepad;
        KeyboardClassic m_keyboard;
        std::vector<ClassicPress> m_classicScript;
    };

    Remote& First(); // remote 1's, the process's
}
