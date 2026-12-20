#include "input.h"
#include <algorithm>
#include <cmath>
#include <mutex>

namespace android
{
    std::vector<InputEvent> Pinch(float x, float y, float clicks, int width, int height)
    {
        std::vector<InputEvent> events;
        if (clicks == 0)
            return events;
        // Distances of a finger from the centre: a click is a fifth more, the whole gesture stays on the surface.
        const float most = float(height) * 0.4f, least = float(height) * 0.04f;
        const float ratio = std::min(std::pow(1.2f, std::abs(clicks)), most / least);
        const float small = std::clamp(float(height) * 0.15f, least, most / ratio), large = small * ratio;
        const float from = clicks > 0 ? small : large, to = clicks > 0 ? large : small;
        x = std::clamp(x, large, std::max(large, float(width) - 1 - large));
        auto add = [&](int32_t action, uint32_t fingers, float distance) {
            InputEvent event;
            event.action = action;
            event.pointerCount = fingers;
            event.pointers[0] = { 0, x - distance, y };
            event.pointers[1] = { 1, x + distance, y };
            events.push_back(event);
        };
        constexpr int32_t Down = 0, Up = 1, Move = 2, SecondDown = 5 | 1 << 8, SecondUp = 6 | 1 << 8;
        constexpr int Moves = 5;
        add(Down, 1, from);
        add(SecondDown, 2, from);
        for (int i = 1; i <= Moves; i++)
            add(Move, 2, from + (to - from) * float(i) / Moves);
        add(SecondUp, 2, to);
        add(Up, 1, to);
        return events;
    }
}

namespace android::keyboard
{
    namespace
    {
        std::mutex g_mutex;
        std::string g_text;
        bool g_open;
    }

    void Open()
    {
        std::lock_guard lock(g_mutex);
        g_open = true;
    }
    void Close()
    {
        std::lock_guard lock(g_mutex);
        g_open = false;
    }
    bool IsOpen()
    {
        std::lock_guard lock(g_mutex);
        return g_open;
    }
    void Clear()
    {
        std::lock_guard lock(g_mutex);
        g_text.clear();
    }
    std::string Text()
    {
        std::lock_guard lock(g_mutex);
        return g_text;
    }
    void Type(std::string_view text)
    {
        std::lock_guard lock(g_mutex);
        if (g_open)
            g_text += text;
    }
    void Erase()
    {
        std::lock_guard lock(g_mutex);
        while (!g_text.empty() && (uint8_t(g_text.back()) & 0xC0) == 0x80)
            g_text.pop_back();
        if (!g_text.empty())
            g_text.pop_back();
    }
}
