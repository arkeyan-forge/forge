#pragma once

#include <algorithm>
#include <cmath>

namespace android
{
    // The pointer a controller moves over the picture of a game made for fingers, and the finger under it. Positions
    // are parts of the picture, 0 to 1 from its left and its top.
    class PadPointer
    {
    public:
        enum class Touch
        {
            None,
            Down,
            Move,
            Up,
        };

        float x = 0.5f, y = 0.5f;
        bool shown = false; // from the controller's first move or press until the mouse moves

        // The stick (-1 to 1, right and down), the button held as the finger, the time since the last call and the
        // picture's width over its height. Returns what the finger does, at x and y.
        Touch Step(float stickX, float stickY, bool finger, float seconds, float aspect)
        {
            constexpr float DeadZone = 0.2f, HeightsPerSecond = 1.3f;
            const float tilt = std::hypot(stickX, stickY);
            bool moved = false;
            if (tilt > DeadZone)
            {
                // Squared: a light push is precise, a full one crosses the picture in a little over a second.
                const float part = std::min((tilt - DeadZone) / (1 - DeadZone), 1.0f);
                const float distance = part * part * HeightsPerSecond * seconds / tilt;
                const float fromX = x, fromY = y;
                x = std::clamp(x + stickX * distance / aspect, 0.0f, 1.0f);
                y = std::clamp(y + stickY * distance, 0.0f, 1.0f);
                moved = x != fromX || y != fromY;
            }
            shown = shown || tilt > DeadZone || finger;
            const bool was = m_finger;
            m_finger = finger;
            if (finger != was)
                return finger ? Touch::Down : Touch::Up;
            return finger && moved ? Touch::Move : Touch::None;
        }

        void MouseMoved(float toX, float toY)
        {
            shown = false;
            if (!m_finger)
            {
                x = std::clamp(toX, 0.0f, 1.0f);
                y = std::clamp(toY, 0.0f, 1.0f);
            }
        }

    private:
        bool m_finger = false;
    };
}
