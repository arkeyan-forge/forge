#pragma once

// Spyro's Adventure: when a hero the edge guard holds for good is put back where it last stood free (trapped_hero.cpp).
// Only its arguments and + - * / sqrt, so both computers of an online game agree. No game data.
#include <cmath>

namespace ssatrap
{
    struct Vec
    {
        float x = 0, y = 0, z = 0; // z: up
    };

    struct Contact
    {
        Vec normal; // towards the hero
        bool scenery = false; // a body the physics does not move (terrain, a push block); false: one it does
    };

    // One physics step of a hero the player controls.
    struct Step
    {
        float dt = 0; // seconds
        float stickX = 0, stickY = 0; // as the hero got it, up to 1
        Vec position;
        const Contact* contacts = nullptr;
        int count = 0;
        bool refused = false; // the edge guard found no ground under the hero and undid its move
    };

    inline float Distance(const Vec& a, const Vec& b)
    {
        const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
        return std::sqrt(x * x + y * y + z * z);
    }

    class Detector
    {
    public:
        // True when the hero is trapped: `back` is then the place to put it back to.
        bool Update(const Step& step, Vec& back);

    private:
        static constexpr float Hold = 1.0f; // seconds refused, the stick pushed
        static constexpr float Turned = 0.4f; // of them, seconds with the stick pushed the other way
        static constexpr float StickHeld = 0.5f;
        static constexpr float Moved = 1.0f; // farther than this, the hero is not held (it shakes by up to 0.7)
        static constexpr float Floor = 0.8f; // a normal's z: the ground the hero stands on (36 degrees at most)
        static constexpr float Apart =
            1.0f; // a free place is one the hero left by this far and was still on the ground
        static constexpr float Farthest = 15.0f; // a place farther away is from before a jump of the game's own

        Vec m_anchor, m_last, m_free;
        bool m_hasLast = false, m_hasFree = false;
        float m_time = 0, m_turned = 0, m_firstX = 0, m_firstY = 0;
    };

    inline bool Detector::Update(const Step& step, Vec& back)
    {
        bool ground = false, clear = true, scenery = true;
        for (int i = 0; i < step.count; i++)
        {
            const bool floor = step.contacts[i].normal.z >= Floor;
            ground = ground || floor;
            clear = clear && floor;
            scenery = scenery && step.contacts[i].scenery;
        }
        if (ground && clear && scenery && !step.refused && (!m_hasLast || Distance(m_last, step.position) >= Apart))
        {
            m_free = m_last;
            m_hasFree = m_hasLast;
            m_last = step.position;
            m_hasLast = true;
        }

        if (!scenery || Distance(m_anchor, step.position) > Moved)
        {
            m_anchor = step.position;
            m_time = m_turned = 0;
            return false;
        }
        const float push = std::sqrt(step.stickX * step.stickX + step.stickY * step.stickY);
        // The way back from a cliff's edge is allowed, and so is every step at a plain wall: neither is refused both ways.
        if (push < StickHeld || !step.refused || clear)
            return false;
        const float x = step.stickX / push, y = step.stickY / push;
        if (m_time == 0)
        {
            m_firstX = x;
            m_firstY = y;
        }
        m_time += step.dt;
        if (x * m_firstX + y * m_firstY < -0.5f)
            m_turned += step.dt;
        if (m_time < Hold || m_turned < Turned)
            return false;

        const float away = Distance(m_free, step.position);
        if (!m_hasFree || away < Apart || away > Farthest)
            return false;
        back = m_last = m_free;
        m_time = m_turned = 0;
        return true;
    }
}
