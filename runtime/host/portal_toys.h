#pragma once

// The toys on a real portal that no game reads (--portal-toys, docs/runtime/host/portal_toys.md; an online session,
// host/portal_online_toys.h): each toy put on is read whole, and the edits are written to it block by block, each block
// read back.
#include "host/portal_backend.h"
#include <chrono>
#include <cstring>
#include <deque>
#include <vector>

class PortalToys
{
public:
    using Clock = std::chrono::steady_clock;
    struct Event
    {
        enum class Kind
        {
            Placed,     // `data`: the toy, read whole
            Lifted,     // gone (or a different toy put on in its place, then Placed follows)
            Unreadable, // on the portal, but some block never answered: left alone until lifted
            Wrote       // the end of a Write: `ok` when every block was read back as sent
        } kind;
        int slot = -1;
        FigureData data{};
        bool ok = false;
    };

    explicit PortalToys(PortalBackend& portal) : m_portal(portal) {}
    // The toy in `slot` becomes `image`: only the blocks that differ from it, never block 0 or a sector trailer. False
    // when no toy read whole is there or a write is already going on for it.
    bool Write(int slot, const FigureData& image);
    // Sends what is due and reads every report waiting; call every few milliseconds.
    void Pump(Clock::time_point now);
    // A command that is not about a toy (lights, the speaker's switch): sent by Pump once no block command waits for its
    // answer, as a light command right after one makes the portal drop it (#418). Only the last colour waits.
    void Send(const uint8_t* command, size_t size);
    // The portal's answer to 'R' without its letter: its length, 0 while unknown.
    size_t Model(uint8_t (&id)[4]) const
    {
        memcpy(id, m_model, sizeof(id));
        return m_modelLength;
    }
    std::vector<Event> Take();
    // Deactivates the portal at the session's end: active, it keeps streaming status reports (a wireless one's battery).
    void Stop();
    // A status report came since the portal was reset: it answers (an empty portal reports too).
    bool StatusSeen() const { return m_statusSeen; }
    // How long an unanswered block command waits before it is sent again, and how many tries before giving up.
    static constexpr std::chrono::milliseconds Retry{ 250 };
    static constexpr int Tries = 4;

private:
    static constexpr int Slots = 16;
    enum class State
    {
        None,
        Reading,
        Ready,
        Unreadable
    };
    struct Toy
    {
        State state = State::None;
        int block = 0; // Reading: the next block
        int rereads = 0; // its header read back with a bad checksum
        FigureData image{};
    };
    struct Operation
    {
        enum class Kind
        {
            None,
            Read,  // a block of a toy being read whole
            Write, // a block of `target`, then
            Check  // read back
        } kind = Kind::None;
        int slot = -1, block = 0, tries = 0;
        bool sent = false;
        Clock::time_point asked{};
    };
    struct Writing
    {
        int slot;
        FigureData target;
        std::deque<int> blocks;
        bool ok = true;
    };

    void Status(uint32_t bits);
    void Answer(const uint8_t* report, size_t size);
    void Lift(int slot);
    void Finish(int slot, bool ok);
    void Next();

    PortalBackend& m_portal;
    bool m_started = false;
    bool m_statusSeen = false;
    Toy m_toys[Slots];
    Operation m_operation;
    std::deque<Writing> m_writes; // the front one is going on
    std::vector<Event> m_events;
    std::vector<std::vector<uint8_t>> m_commands;
    uint8_t m_model[4] = {};
    size_t m_modelLength = 0;
};
