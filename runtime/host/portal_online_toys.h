#pragma once

// A real portal in an online session (docs/runtime/host/netplay.md "Portal"): the game only talks to the emulated
// portal, whose changes both computers apply on the same frame. Beside it, on a thread of its own, each toy put on the
// real portal is read whole and its image put on a seat as any figure of the session; what the game then writes to that
// figure goes back to the toy. Nothing read from the device reaches the game any other way.
#include "host/collection/catalogue.h"
#include "host/portal_backend.h"
#include "host/portal_toys.h"
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

// A toy: its type and serial.
inline uint64_t ToyKey(const FigureData& tag)
{
    return uint64_t(tag[0x10] | tag[0x11] << 8) << 32 |
           uint32_t(tag[0] | tag[1] << 8 | tag[2] << 16 | uint32_t(tag[3]) << 24);
}

class OnlineToys
{
public:
    using Clock = PortalToys::Clock;
    // The session's side.
    class Session
    {
    public:
        virtual ~Session() = default;
        // Puts the dump `file` on a seat; its slot, -1 when no seat is free or the session does not take it now.
        virtual int Put(const std::string& file) = 0;
        virtual bool TakeOff(int slot) = 0;
        // `file`'s figure as the game has it now, or as it last left the portal.
        virtual std::optional<FigureData> Image(const std::string& file) = 0;
    };

    // `folder`: where the toys' dumps go. `copies`: the collection's side of keep_real_copies, null when off.
    OnlineToys(PortalBackend& portal, Session& session, std::string folder, RealCopies* copies)
        : m_toys(portal), m_session(session), m_folder(std::move(folder)), m_copies(copies)
    {}

    void Start(); // steps from now on, on a thread of its own; the object then lives until exit
    void Step(Clock::time_point now);
    // A command of the game's that only shows something (lights, the speaker's switch).
    void Send(const uint8_t* command, size_t size);
    // The session ends: waits until each toy on the portal holds what the game wrote, or `limit`.
    void Finish(std::chrono::milliseconds limit);
    // The portal's answer to 'R' without its letter, 0 while unknown.
    size_t Model(uint8_t (&id)[4]);
    // How many times what the game wrote did not reach a toy.
    uint64_t Failures();

    static constexpr std::chrono::milliseconds SaveEvery{ 100 }; // the game's writes to a toy go out together
    static constexpr std::chrono::milliseconds AskAgain{ 250 };

private:
    struct Toy
    {
        bool on = false, writing = false, planned = false, told = false;
        int slot = -1;
        std::string file;
        FigureData toy{};    // what the toy holds
        FigureData image{};  // what the game plays
        FigureData target{}; // the write going on
        std::optional<FigureData> failed; // not sent again until the game writes something else
        Clock::time_point next{};
    };
    struct Seen
    {
        std::string file;
        FigureData toy{};
    };

    void Take(const PortalToys::Event& event, Clock::time_point now);
    void Seat(Toy& toy, Clock::time_point now);
    void Save(int slot, Toy& toy);
    void Missed(const Toy& toy, const FigureData& wanted);
    bool Saved();

    PortalToys m_toys;
    Session& m_session;
    std::string m_folder;
    RealCopies* m_copies;
    std::array<Toy, PortalSlots::SlotCount> m_on;
    std::vector<int> m_leaving;             // the game's slots whose toy was lifted, until the session takes it
    std::map<uint64_t, Seen> m_seen;        // each toy this session, by type and serial
    int m_files = 0;
    Clock::time_point m_nextSave{};

    std::mutex m_mutex; // m_toys' commands and the rest, shared with the game's threads
    std::condition_variable m_done;
    uint64_t m_failures = 0;
    bool m_finishing = false, m_finished = false;
};

// What a slot of the session holds when a real toy looks for a seat.
struct OnlineSlotUse
{
    enum class Kind
    {
        Free,
        Room, // a figure chosen in the online room: it gives its seat to a real toy
        Taken // a real toy, or a figure put on from the Toy Box
    } kind = Kind::Free;
    const collection::Toy* toy = nullptr;
};
// The first seat `toy` fits (null: a toy the catalogue does not know, a player's seat): its slot, then the slots to clear
// for it; a swapper's half joins its other half. Empty: no seat.
std::vector<int> ChooseOnlineSeat(const collection::Game& game, const collection::Toy* toy,
    const std::function<bool(int player)>& allowed, const std::function<OnlineSlotUse(int slot)>& use);
