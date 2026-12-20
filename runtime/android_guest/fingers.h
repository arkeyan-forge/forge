#pragma once

// A touch screen's fingers as the game's motion events (AMOTION_EVENT_ACTION_*): the first finger down and the last
// up are DOWN and UP, the others POINTER_DOWN and POINTER_UP with their index; every event carries every finger. A tap
// shorter than ShortestTap is held down that long: the game reads its fingers once a frame and misses a shorter one (a
// real finger's tap lasts about 100 ms; adb's and some styluses' a few).
#include "ndk.h"
#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace android
{
    class Fingers
    {
    public:
        static constexpr uint64_t ShortestTap = 60; // ms

        // `finger` is the system's id; x and y are the picture's pixels; `now` in ms. A finger starts only on the picture.
        std::optional<InputEvent> Down(uint64_t finger, float x, float y, bool onPicture, uint64_t now)
        {
            if (!onPicture || m_down.size() >= MaxPointers || Find(finger) != m_down.end())
                return std::nullopt;
            m_down.push_back({ finger, FreeId(), x, y, now });
            const uint32_t index = uint32_t(m_down.size() - 1);
            return Event(index == 0 ? Down_ : PointerDown | int32_t(index << 8));
        }
        std::optional<InputEvent> Move(uint64_t finger, float x, float y)
        {
            const auto found = Find(finger);
            if (found == m_down.end())
                return std::nullopt;
            found->x = x;
            found->y = y;
            return Event(Move_);
        }
        // Nothing yet for a tap shorter than ShortestTap: Lifted gives its UP later.
        std::optional<InputEvent> Up(uint64_t finger, float x, float y, uint64_t now)
        {
            const auto found = Find(finger);
            if (found == m_down.end())
                return std::nullopt;
            found->x = x;
            found->y = y;
            if (now < found->downAt + ShortestTap)
            {
                found->liftAt = found->downAt + ShortestTap;
                return std::nullopt;
            }
            return Lift(found);
        }
        // The UP of a held tap whose time has come; call until it gives nothing.
        std::optional<InputEvent> Lifted(uint64_t now)
        {
            const auto found = std::find_if(
                m_down.begin(), m_down.end(), [&](const Finger& f) { return f.liftAt != 0 && f.liftAt <= now; });
            return found == m_down.end() ? std::nullopt : std::optional<InputEvent>(Lift(found));
        }
        bool Any() const { return !m_down.empty(); }

    private:
        static constexpr int32_t Down_ = 0, Up_ = 1, Move_ = 2, PointerDown = 5, PointerUp = 6;
        struct Finger
        {
            uint64_t system;
            int32_t id;
            float x, y;
            uint64_t downAt, liftAt = 0; // liftAt: a held tap's UP time
        };
        std::vector<Finger> m_down;

        std::vector<Finger>::iterator Find(uint64_t finger)
        {
            return std::find_if(
                m_down.begin(), m_down.end(), [&](const Finger& f) { return f.system == finger && f.liftAt == 0; });
        }
        InputEvent Lift(std::vector<Finger>::iterator finger)
        {
            const uint32_t index = uint32_t(finger - m_down.begin());
            const InputEvent event = Event(m_down.size() == 1 ? Up_ : PointerUp | int32_t(index << 8));
            m_down.erase(finger);
            return event;
        }
        // Android keeps a finger's id while it is down and gives a new one the smallest free.
        int32_t FreeId() const
        {
            int32_t id = 0;
            while (std::any_of(m_down.begin(), m_down.end(), [&](const Finger& f) { return f.id == id; }))
                id++;
            return id;
        }
        InputEvent Event(int32_t action) const
        {
            InputEvent event;
            event.action = action;
            event.pointerCount = uint32_t(m_down.size());
            for (size_t i = 0; i < m_down.size(); i++)
                event.pointers[i] = { m_down[i].id, m_down[i].x, m_down[i].y };
            return event;
        }
    };
}
