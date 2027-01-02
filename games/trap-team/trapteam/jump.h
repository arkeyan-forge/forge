#pragma once

// A jump as high and as long at a frame rate above 30 as at 30 (jump.cpp, games/trap-team/trapteam/docs/research.md "Jumps").
// Plain C++, checked by TTJumpTest.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace trapteam
{
    // Follows the movement script's update of each mover (a character it moves) by the three numbers it sets on the way.
    // The update that starts a jump moves the character at its full take-off speed, no gravity taken off. At 30 FPS that
    // step lasts 1/30 s, at 60 half as long, and the jump ends lower and shorter. The next update, the first in the air,
    // gives the difference back: it takes less gravity off, once.
    class JumpGravity
    {
    public:
        // The script's time step at 30 FPS: it counts 1.02 s a second.
        static constexpr float ConsoleStep = 1.02f / 30.0f;

        // 'time since last update' is set: `mover`'s update starts (any number that tells the movers apart, not 0).
        void Start(uint32_t mover, float step)
        {
            m_mover = mover;
            m_step = step;
            m_jump = false;
            const auto air = std::find(m_air.begin(), m_air.end(), mover);
            m_wasInAir = air != m_air.end();
            if (m_wasInAir)
                *air = 0;
        }

        // 'vertical difference last update' is set to `speed`, up: this update is in the air.
        void InAir(float speed)
        {
            m_jump = !m_wasInAir && speed > 0.0f;
            if (std::find(m_air.begin(), m_air.end(), m_mover) != m_air.end())
                return;
            auto slot = std::find(m_air.begin(), m_air.end(), 0u);
            if (slot == m_air.end()) // full of movers gone while in the air: the next one in turn
                slot = m_air.begin() + std::ptrdiff_t(m_turn++ % m_air.size());
            *slot = m_mover;
        }

        // 'gravity velocity' is set to `gravity`, what this update takes off the speed: what it must be.
        float Gravity(float gravity) const
        {
            if (!m_jump || gravity <= 0.0f || m_step <= 0.0f || m_step >= ConsoleStep)
                return gravity;
            return std::max(0.0f, gravity * (1.0f - (ConsoleStep - m_step) / (2.0f * m_step)));
        }

    private:
        std::array<uint32_t, 64> m_air{}; // the movers whose last update was in the air
        size_t m_turn = 0;
        uint32_t m_mover = 0;
        float m_step = 0.0f;
        bool m_wasInAir = false, m_jump = false;
    };
}
