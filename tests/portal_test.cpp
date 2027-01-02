// Protocol test of the emulated portal: the command sequence Spyro's Adventure sends (docs/runtime/host/portal.md), figure
// placement and removal, block reads and writes, and figure write-back. Run with no arguments; exit code 0 = pass.
#include "host/portal_backend.h"
#include "host/portal_identity.h"
#include "host/portal_prompt.h"
#include "giants_portal_prompt.h"
#include "ssa_portal_prompt.h"
#include "superchargers_portal_prompt.h"
#include "swapforce_portal_prompt.h"
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <thread>
#include <vector>

namespace
{
    int g_checks;
    int g_failures;

    void Check(bool condition, const char* what, int line)
    {
        g_checks++;
        if (!condition)
        {
            g_failures++;
            fprintf(stderr, "FAIL line %d: %s\n", line, what);
        }
    }
#define CHECK(condition) Check((condition), #condition, __LINE__)

    std::vector<uint8_t> Send(EmulatedPortal& portal, std::initializer_list<uint8_t> command)
    {
        std::vector<uint8_t> bytes(command);
        portal.Write(bytes.data(), bytes.size());
        return bytes;
    }

    std::vector<uint8_t> Receive(EmulatedPortal& portal)
    {
        uint8_t report[PortalReportSize];
        size_t size = portal.Read(report, sizeof(report));
        return std::vector<uint8_t>(report, report + size);
    }

    uint32_t Status(const std::vector<uint8_t>& report)
    {
        return report[1] | report[2] << 8 | report[3] << 16 | uint32_t(report[4]) << 24;
    }
}

namespace
{
    // The hardware of the mixed portal's checks: an emulated portal the test places toys on, reached as a backend.
    class Hardware final : public PortalBackend
    {
    public:
        explicit Hardware(EmulatedPortal& portal) : m_portal(portal) {}
        const char* Name() const override { return "test"; }
        bool IsConnected() override { return true; }
        bool Write(const uint8_t* command, size_t size) override { return m_portal.Write(command, size); }
        size_t Read(uint8_t* report, size_t capacity) override { return m_portal.Read(report, capacity); }

    private:
        EmulatedPortal& m_portal;
    };

    std::vector<uint8_t> Ask(PortalBackend& portal, std::initializer_list<uint8_t> command, char answer)
    {
        std::vector<uint8_t> bytes(command);
        portal.Write(bytes.data(), bytes.size());
        for (int i = 0; i < 20; i++)
        {
            uint8_t report[PortalReportSize];
            size_t size = portal.Read(report, sizeof(report));
            if (size > 0 && report[0] == uint8_t(answer))
                return std::vector<uint8_t>(report, report + size);
        }
        return {};
    }

    // The next status report the game reads.
    uint32_t NextStatus(PortalBackend& portal)
    {
        for (int i = 0; i < 20; i++)
        {
            uint8_t report[PortalReportSize];
            size_t size = portal.Read(report, sizeof(report));
            if (size >= 5 && report[0] == 'S')
                return report[1] | report[2] << 8 | report[3] << 16 | uint32_t(report[4]) << 24;
        }
        return 0xFFFFFFFF;
    }

    uint16_t ToyOf(const std::vector<uint8_t>& answer)
    {
        return answer.size() >= 5 ? answer[3] | answer[4] << 8 : 0xFFFF;
    }

    // A real portal with Player 1 on a real figure and Player 2 on a virtual one, then the slots crossing (docs/runtime/host/
    // portal.md "Mixed portal").
    void MixedChecks()
    {
        EmulatedPortal real, seats;
        MixedPortal mixed(std::make_unique<Hardware>(real), seats);
        // Reset and activate are the real portal's.
        std::vector<uint8_t> reset = Ask(mixed, { 'R' }, 'R');
        CHECK(reset.size() >= 3 && reset[1] == real.Model().id[0]);
        CHECK(!Ask(mixed, { 'A', 0x01 }, 'A').empty() && real.IsActive() && !seats.IsActive());

        // Player 1: a real Spyro, in the real portal's slot 0, the game's slot 0.
        CHECK(real.Place(CreateBlankFigure(16), {}) == 0);
        uint32_t status = NextStatus(mixed);
        CHECK((status & 3) == 3 && mixed.IsRealSlot(0) && mixed.RealSlotOf(0) == 0);
        CHECK(ToyOf(Ask(mixed, { 'Q', 0x10, 1 }, 'Q')) == 16);
        // Player 2: a virtual Whirlwind. Slot 0 is the real toy's: it takes slot 1.
        CHECK(seats.Place(CreateBlankFigure(0), {}, 0) == 1);
        status = NextStatus(mixed);
        CHECK((status & 3) == 1 && (status >> 2 & 3) == 3);
        std::vector<uint8_t> read = Ask(mixed, { 'Q', 0x11, 1 }, 'Q');
        CHECK(read.size() >= 3 && read[1] == 0x11 && ToyOf(read) == 0);
        CHECK(ToyOf(Ask(mixed, { 'Q', 0x10, 1 }, 'Q')) == 16); // and the real one still answers for slot 0
        CHECK(!mixed.IsRealSlot(1));
        // An empty slot fails as a portal's does.
        read = Ask(mixed, { 'Q', 0x15, 1 }, 'Q');
        CHECK(read.size() >= 2 && read[1] == 0x01);

        // Spyro lifted: the game sees it go, and slot 0 is free for a virtual figure.
        real.Remove(0);
        status = NextStatus(mixed);
        CHECK((status & 3) == 2 && !mixed.IsRealSlot(0));
        CHECK(seats.Place(CreateBlankFigure(14), {}, 0) == 0);
        NextStatus(mixed);
        // A real toy arriving in the real slot 0 again: the game's 0 and 1 are virtual, so it gets slot 2.
        CHECK(real.Place(CreateBlankFigure(1), {}) == 0);
        status = NextStatus(mixed);
        CHECK((status >> 4 & 3) == 3 && mixed.IsRealSlot(2) && mixed.RealSlotOf(2) == 0);
        read = Ask(mixed, { 'Q', 0x12, 1 }, 'Q');
        CHECK(read.size() >= 3 && read[1] == 0x12 && ToyOf(read) == 1); // the real toy's block, under the game's slot
        CHECK(ToyOf(Ask(mixed, { 'Q', 0x10, 1 }, 'Q')) == 14); // slot 0 is the virtual Gill Grunt
        // A virtual figure never takes a real toy's slot.
        seats.Remove(1);
        const int placed = seats.Place(CreateBlankFigure(2), {}, 2);
        CHECK(placed >= 0 && placed != 2 && mixed.IsRealSlot(2));
        // A block written to the real toy reaches the real portal.
        std::vector<uint8_t> write = { 'W', 0x12, 8 };
        write.resize(3 + FigureBlockSize, 0x5A);
        mixed.Write(write.data(), write.size());
        uint8_t answer[PortalReportSize];
        CHECK(mixed.Read(answer, sizeof(answer)) > 0 && answer[0] == 'W' && answer[1] == 0x12);
        read = Ask(real, { 'Q', 0x10, 8 }, 'Q');
        CHECK(read.size() >= 4 && read[3] == 0x5A);
        // A reset: the real toy the game never read by its block 0 is not held; it arrives again where it can.
        Ask(mixed, { 'R' }, 'R');
        CHECK(!mixed.IsRealSlot(2) && !mixed.IsHeld(2));
        Ask(mixed, { 'A', 0x01 }, 'A');
        status = NextStatus(mixed);
        CHECK(mixed.RealSlotOf(2) == 0 && (status >> 4 & 1) == 1);
    }

    // A real portal that, like the hardware in issue #20, numbers its toys anew from slot 0 on each reset, each arriving again.
    class RenumberingHardware final : public PortalBackend
    {
    public:
        explicit RenumberingHardware(EmulatedPortal& portal) : m_portal(portal) {}
        const char* Name() const override { return "test"; }
        bool IsConnected() override { return true; }
        bool Write(const uint8_t* command, size_t size) override
        {
            if (size > 0 && command[0] == 'R')
                m_portal.Renumber();
            return m_portal.Write(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override { return m_portal.Read(report, capacity); }

    private:
        EmulatedPortal& m_portal;
    };

    // Reads until a status report, failing on any Q answer the game did not ask for (the identification is not shown).
    uint32_t NextStatusNoStray(PortalBackend& portal, bool& stray)
    {
        for (int i = 0; i < 40; i++)
        {
            uint8_t report[PortalReportSize];
            const size_t size = portal.Read(report, sizeof(report));
            if (size >= 5 && report[0] == 'S')
                return report[1] | report[2] << 8 | report[3] << 16 | uint32_t(report[4]) << 24;
            stray = stray || (size > 0 && report[0] == 'Q');
        }
        return 0xFFFFFFFF;
    }

    // Giants' scan loop (issue #20): the game resets the portal while it loads; a renumbering portal must not make the toy
    // it read arrive again.
    void RenumberChecks()
    {
        EmulatedPortal real, seats;
        MixedPortal mixed(std::make_unique<RenumberingHardware>(real), seats, std::chrono::milliseconds(200));
        Ask(mixed, { 'R' }, 'R');
        Ask(mixed, { 'A', 0x01 }, 'A');
        // Camo on, then Tree Rex beside it, then Camo lifted: Tree Rex sits in the real portal's slot 1, the game's 1.
        CHECK(real.Place(CreateBlankFigure(24), {}) == 0);
        NextStatus(mixed);
        const FigureData treeRex = CreateBlankFigure(112);
        CHECK(real.Place(treeRex, {}) == 1);
        uint32_t status = NextStatus(mixed);
        CHECK((status >> 2 & 3) == 3 && mixed.RealSlotOf(1) == 1);
        real.Remove(0);
        status = NextStatus(mixed);
        CHECK((status & 3) == 2 && !mixed.IsRealSlot(0));
        // The game reads Tree Rex (block 0 first, as the titles do).
        std::vector<uint8_t> block = Ask(mixed, { 'Q', 0x21, 0 }, 'Q');
        CHECK(block.size() >= 7 && block[1] == 0x11 && memcmp(&block[3], treeRex.data(), 4) == 0);

        // Resets in a burst: the real portal moves Tree Rex to its slot 0, arriving; the game's slot 1 holds it.
        Ask(mixed, { 'R' }, 'R');
        CHECK(mixed.IsHeld(1) && !mixed.IsRealSlot(1));
        Ask(mixed, { 'R' }, 'R');
        Ask(mixed, { 'A', 0x01 }, 'A');
        // A block asked of the held slot gets no answer; a status says it is still there, unchanged.
        uint8_t query[] = { 'Q', 0x11, 1 };
        mixed.Write(query, sizeof(query));
        bool stray = false;
        for (int i = 0; i < 4; i++)
        {
            status = NextStatusNoStray(mixed, stray);
            CHECK((status >> 2 & 3) == 1 && (status & 3) == 0);
        }
        CHECK(!stray);
        // Identified by its serial: the game's slot 1 again, never seen to leave or arrive.
        CHECK(!mixed.IsHeld(1) && mixed.RealSlotOf(1) == 0);
        block = Ask(mixed, { 'Q', 0x11, 1 }, 'Q');
        CHECK(block.size() >= 5 && block[1] == 0x11 && block[3] == 112);

        // Another toy put on during a reset, the first one lifted: the new one arrives, the held one leaves.
        Ask(mixed, { 'R' }, 'R');
        CHECK(mixed.IsHeld(1));
        real.Remove(0);
        const FigureData spyro = CreateBlankFigure(16);
        CHECK(real.Place(spyro, {}) >= 0);
        Ask(mixed, { 'A', 0x01 }, 'A');
        bool arrived = false;
        for (int i = 0; i < 4 && !arrived; i++)
        {
            status = NextStatus(mixed);
            for (int g = 0; g < EmulatedPortal::SlotCount; g++)
                arrived = arrived || (g != 1 && (status >> (g * 2) & 3) == 3 && mixed.IsRealSlot(g));
        }
        CHECK(arrived);
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        bool left = false;
        for (int i = 0; i < 3 && !left; i++)
            left = (NextStatus(mixed) >> 2 & 3) == 2;
        CHECK(left && !mixed.IsHeld(1) && !mixed.IsRealSlot(1));
        // A toy the game never read by its block 0 is not held by a reset.
        Ask(mixed, { 'R' }, 'R');
        for (int g = 0; g < EmulatedPortal::SlotCount; g++)
            CHECK(!mixed.IsHeld(g));
    }

    // A real portal whose toy can refuse writes (a toy lifted halfway, a worn tag): each 'W' fails while `failWrites` is set,
    // and each 'Q' until `refuseReadsUntil` (a toy just put on that is not ready yet).
    class FlakyHardware final : public PortalBackend
    {
    public:
        explicit FlakyHardware(EmulatedPortal& portal) : m_portal(portal) {}
        bool failWrites = false;
        bool dropNextRead = false;
        int refuseBlock = -1; // a worn tag: each read of that block fails
        int refused = 0;
        std::string sent; // each command's letter, in order
        std::chrono::steady_clock::time_point refuseReadsUntil{};
        const char* Name() const override { return "test"; }
        bool IsConnected() override { return true; }
        bool Write(const uint8_t* command, size_t size) override
        {
            if (size > 0)
                sent += char(command[0]);
            if (failWrites && size >= 3 && command[0] == 'W')
            {
                m_failed.push_back({ 'W', 0x01, command[2] });
                return true;
            }
            if (size >= 3 && command[0] == 'Q' && dropNextRead)
            {
                dropNextRead = false;
                return true;
            }
            if (size >= 3 && command[0] == 'Q' &&
                (command[2] == refuseBlock || std::chrono::steady_clock::now() < refuseReadsUntil))
            {
                refused++;
                m_failed.push_back({ 'Q', 0x01, command[2] });
                return true;
            }
            return m_portal.Write(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            if (!m_failed.empty())
            {
                const size_t size = std::min(capacity, m_failed.front().size());
                memcpy(report, m_failed.front().data(), size);
                m_failed.pop_front();
                return size;
            }
            return m_portal.Read(report, capacity);
        }

    private:
        EmulatedPortal& m_portal;
        std::deque<std::vector<uint8_t>> m_failed;
    };

    // The collection's side of the copies, kept in memory: what each call got, and the plan the next placement gets.
    class TestCopies final : public RealCopies
    {
    public:
        Plan next; // its image: the toy's own when `ownImage` is false
        bool ownImage = false;
        bool unchanged = false; // the copy holds the last sync: the toy plays at once, read in play
        std::vector<FigureData> placed;
        FigureData saved{};
        int saves = 0, lifted = 0;
        std::vector<std::pair<int, bool>> toyWrites;

        bool Unchanged(const FigureData&) override { return unchanged; }
        Plan Placed(const FigureData& toy) override
        {
            placed.push_back(toy);
            Plan plan = next;
            if (!ownImage)
                plan.image = toy;
            return plan;
        }
        void Saved(const FigureData& image) override
        {
            saved = image;
            saves++;
        }
        void ToyWrote(const FigureData&, int block, bool confirmed) override
        {
            toyWrites.push_back({ block, confirmed });
        }
        void Lifted(const FigureData&) override { lifted++; }
        bool Wrote(int block, bool confirmed) const
        {
            return std::find(toyWrites.begin(), toyWrites.end(), std::make_pair(block, confirmed)) != toyWrites.end();
        }
    };

    std::vector<uint8_t> AskWith(PortalBackend& portal, const std::vector<uint8_t>& command, char answer)
    {
        portal.Write(command.data(), command.size());
        for (int i = 0; i < 20; i++)
        {
            uint8_t report[PortalReportSize];
            const size_t size = portal.Read(report, sizeof(report));
            if (size > 0 && report[0] == uint8_t(answer))
                return std::vector<uint8_t>(report, report + size);
        }
        return {};
    }

    // Reads until the game's slot shows a toy, noting any block answer the game did not ask for.
    bool WaitArrival(PortalBackend& portal, int slot, bool& stray, int reads = 2000)
    {
        for (int i = 0; i < reads; i++)
        {
            uint8_t report[PortalReportSize];
            const size_t size = portal.Read(report, sizeof(report));
            if (size >= 5 && report[0] == 'S')
            {
                const uint32_t status = report[1] | report[2] << 8 | report[3] << 16 | uint32_t(report[4]) << 24;
                if ((status >> (slot * 2) & 1) != 0)
                    return true;
            }
            stray = stray || (size > 0 && (report[0] == 'Q' || report[0] == 'W'));
            if (size == 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }

    // Reads (as the game polls) for a while, so the mixed portal's own traffic with the toy goes on.
    void Poll(PortalBackend& portal, int reads = 400)
    {
        for (int i = 0; i < reads; i++)
        {
            uint8_t report[PortalReportSize];
            if (portal.Read(report, sizeof(report)) == 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    // Polls for that long: a refused command is asked again after the mixed portal's 250 ms wait.
    void PollFor(PortalBackend& portal, std::chrono::milliseconds time)
    {
        const auto end = std::chrono::steady_clock::now() + time;
        while (std::chrono::steady_clock::now() < end)
            Poll(portal, 10);
    }

    std::vector<uint8_t> BlockOf(EmulatedPortal& portal, int slot, int block)
    {
        std::vector<uint8_t> answer = Ask(portal, { 'Q', uint8_t(0x10 | slot), uint8_t(block) }, 'Q');
        return answer.size() >= 3 + FigureBlockSize ? std::vector<uint8_t>(answer.begin() + 3, answer.begin() + 19)
                                                    : std::vector<uint8_t>{};
    }

    // [portal] keep_real_copies (docs/runtime/host/portal.md "Copies of real toys"): a toy put on is read whole before the
    // game sees it, the game plays its copy, and each block it writes goes to the copy and to the toy, read back.
    void CopyChecks()
    {
        EmulatedPortal real, seats;
        auto hardware = std::make_unique<FlakyHardware>(real);
        FlakyHardware& flaky = *hardware;
        MixedPortal mixed(std::move(hardware), seats);
        TestCopies copies;
        copies.next.kind = RealCopies::Plan::Kind::Play;
        mixed.SetCopies(&copies);
        Ask(mixed, { 'R' }, 'R');
        Ask(mixed, { 'A', 0x01 }, 'A');

        // The toy is read whole before the first status that shows it, and none of that reaches the game.
        const FigureData toy = CreateBlankFigure(16);
        CHECK(real.Place(toy, {}) == 0);
        bool stray = false;
        CHECK(WaitArrival(mixed, 0, stray));
        CHECK(!stray && copies.placed.size() == 1 && copies.placed[0] == toy && mixed.IsRealSlot(0));

        // The game reads the copy: here the collection's copy is ahead in block 8, which the toy is sent at once.
        real.Remove(0);
        Poll(mixed, 50);
        CHECK(copies.lifted == 1 && !mixed.IsRealSlot(0));
        FigureData ahead = toy;
        ahead[8 * FigureBlockSize] = 0x42;
        copies.next.image = ahead;
        copies.next.write = uint64_t(1) << 8;
        copies.ownImage = true;
        CHECK(real.Place(toy, {}) == 0);
        CHECK(WaitArrival(mixed, 0, stray));
        std::vector<uint8_t> read = Ask(mixed, { 'Q', 0x10, 8 }, 'Q');
        CHECK(read.size() >= 4 && read[1] == 0x10 && read[2] == 8 && read[3] == 0x42);
        Poll(mixed);
        CHECK(copies.Wrote(8, true) && BlockOf(real, 0, 8).at(0) == 0x42);

        // A block the game writes: answered at once, saved in the copy, then written to the toy and read back.
        std::vector<uint8_t> write = { 'W', 0x10, 9 };
        write.resize(3 + FigureBlockSize, 0x5A);
        std::vector<uint8_t> written = AskWith(mixed, write, 'W');
        CHECK(written.size() >= 3 && written[1] == 0x10 && written[2] == 9);
        CHECK(copies.saves == 1 && copies.saved[9 * FigureBlockSize] == 0x5A);
        Poll(mixed);
        CHECK(copies.Wrote(9, true) && BlockOf(real, 0, 9).at(0) == 0x5A);

        // The toy refuses a write: the game still saved (the copy holds it), the toy is left as it was.
        flaky.failWrites = true;
        write[2] = 10;
        written = AskWith(mixed, write, 'W');
        CHECK(written.size() >= 3 && written[1] == 0x10 && copies.saved[10 * FigureBlockSize] == 0x5A);
        PollFor(mixed, std::chrono::milliseconds(1500));
        CHECK(copies.Wrote(10, false) && !copies.Wrote(10, true) && BlockOf(real, 0, 10).at(0) != 0x5A);
        flaky.failWrites = false;
        // Block 0 and the sector trailers are never written.
        write[2] = 0;
        written = AskWith(mixed, write, 'W');
        CHECK(written.size() >= 2 && written[1] == 0x01);

        // Lifted: the game sees it go and the copy is let go.
        real.Remove(0);
        CHECK((NextStatus(mixed) & 3) == 2 || (NextStatus(mixed) & 3) == 2);
        CHECK(copies.lifted == 2 && !mixed.IsRealSlot(0));

        // Both sides changed: the toy waits, unseen, until the player has chosen (asked again meanwhile).
        copies.next = {};
        copies.next.kind = RealCopies::Plan::Kind::Wait;
        copies.ownImage = false;
        const size_t asked = copies.placed.size();
        CHECK(real.Place(toy, {}) == 0);
        CHECK(!WaitArrival(mixed, 0, stray, 600));
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(!WaitArrival(mixed, 0, stray, 20));
        CHECK(copies.placed.size() > asked + 1 && !mixed.IsRealSlot(0));
        copies.next.kind = RealCopies::Plan::Kind::Play;
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(WaitArrival(mixed, 0, stray));
        CHECK(!stray && mixed.IsRealSlot(0));
        real.Remove(0);
        Poll(mixed, 50);

        // No copy (the collection could not make one): the game reads the toy itself, as without the setting.
        copies.next.kind = RealCopies::Plan::Kind::Toy;
        CHECK(real.Place(CreateBlankFigure(14), {}) == 0);
        CHECK(WaitArrival(mixed, 0, stray));
        CHECK(ToyOf(Ask(mixed, { 'Q', 0x10, 1 }, 'Q')) == 14);
        write[2] = 12;
        AskWith(mixed, write, 'W');
        CHECK(BlockOf(real, 0, 12).at(0) == 0x5A && copies.saves == 2);
        real.Remove(0);
        Poll(mixed, 50);

        // A toy that refuses its first reads for a moment is still read whole: its copy is played, the changes made to
        // the copy reach it (issue #526: the tries ran out in a few milliseconds and the toy was played without a copy).
        copies.next = {};
        copies.next.kind = RealCopies::Plan::Kind::Play;
        const size_t placedBefore = copies.placed.size();
        flaky.refuseReadsUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        CHECK(real.Place(toy, {}) == 0);
        PollFor(mixed, std::chrono::milliseconds(600));
        CHECK(WaitArrival(mixed, 0, stray) || mixed.IsRealSlot(0));
        CHECK(copies.placed.size() == placedBefore + 1 && copies.placed.back() == toy && mixed.IsRealSlot(0));

        real.Remove(0);
        Poll(mixed, 50);
        flaky.dropNextRead = true;
        CHECK(real.Place(toy, {}) == 0);
        PollFor(mixed, std::chrono::milliseconds(600));
        CHECK(WaitArrival(mixed, 0, stray) || mixed.IsRealSlot(0));
        CHECK(!flaky.dropNextRead && copies.placed.size() == placedBefore + 2 && copies.placed.back() == toy);

        real.Remove(0);
        Poll(mixed, 50);
        CHECK(real.Place(toy, {}) == 0);
        CHECK(NextStatus(mixed) == 0);
        CHECK(!Ask(mixed, { 'R' }, 'R').empty());
        CHECK(copies.placed.size() == placedBefore + 2);
    }

    // A toy whose copy has not changed since the last sync is played at once and read in play; the game's light waits
    // while a block command of the mixed portal's own is unanswered (issue #418).
    void InPlayChecks()
    {
        EmulatedPortal real, seats;
        auto hardware = std::make_unique<FlakyHardware>(real);
        FlakyHardware& flaky = *hardware;
        MixedPortal mixed(std::move(hardware), seats);
        TestCopies copies;
        copies.next.kind = RealCopies::Plan::Kind::Play;
        copies.unchanged = true;
        mixed.SetCopies(&copies);
        Ask(mixed, { 'R' }, 'R');
        Ask(mixed, { 'A', 0x01 }, 'A');

        // Shown after its first two blocks; meanwhile the game reads and writes the toy itself.
        const FigureData toy = CreateBlankFigure(16);
        CHECK(real.Place(toy, {}) == 0);
        bool stray = false;
        CHECK(WaitArrival(mixed, 0, stray));
        CHECK(!stray && mixed.IsRealSlot(0) && copies.placed.empty());
        CHECK(ToyOf(Ask(mixed, { 'Q', 0x10, 1 }, 'Q')) == 16);
        std::vector<uint8_t> write = { 'W', 0x10, 9 };
        write.resize(3 + FigureBlockSize, 0x5A);
        AskWith(mixed, write, 'W');
        CHECK(BlockOf(real, 0, 9).at(0) == 0x5A && copies.saves == 0);

        // Left alone, the rest is read: the copy holds the game's write, and the game plays the copy from then on.
        PollFor(mixed, std::chrono::milliseconds(1500));
        CHECK(copies.placed.size() == 1 && mixed.IsRealSlot(0));
        CHECK(!copies.placed.empty() && copies.placed[0][9 * FigureBlockSize] == 0x5A &&
              memcmp(copies.placed[0].data(), toy.data(), 9 * FigureBlockSize) == 0);
        write[2] = 10;
        AskWith(mixed, write, 'W');
        CHECK(copies.saves == 1 && copies.saved[10 * FigureBlockSize] == 0x5A);

        // Lifted before it is read whole: nothing synced, the copy waits for the next placement.
        real.Remove(0);
        Poll(mixed, 50);
        CHECK(real.Place(toy, {}) == 0);
        CHECK(WaitArrival(mixed, 0, stray));
        real.Remove(0);
        PollFor(mixed, std::chrono::milliseconds(700));
        CHECK(copies.placed.size() == 1 && !mixed.IsRealSlot(0));

        // The game resets the portal before it is read whole (Trap Team as it starts): the same toy to the game, and its
        // copy is made all the same.
        CHECK(real.Place(toy, {}) == 0);
        CHECK(WaitArrival(mixed, 0, stray));
        Ask(mixed, { 'R' }, 'R');
        Ask(mixed, { 'A', 0x01 }, 'A');
        PollFor(mixed, std::chrono::milliseconds(1500));
        CHECK(copies.placed.size() == 2 && mixed.IsRealSlot(0));
        real.Remove(0);
        Poll(mixed, 50);

        // A block of it that cannot be read: no copy, and it stays the one toy the game plays.
        flaky.refuseBlock = 40;
        flaky.refused = 0;
        CHECK(real.Place(toy, {}) == 0);
        CHECK(WaitArrival(mixed, 0, stray));
        for (int i = 0; i < 200 && flaky.refused == 0; i++)
            PollFor(mixed, std::chrono::milliseconds(5));
        // The game's own reads in between do not make us ask it again sooner.
        for (int i = 0; i < 5; i++)
        {
            CHECK(ToyOf(Ask(mixed, { 'Q', 0x10, 1 }, 'Q')) == 16);
            Poll(mixed, 2);
        }
        CHECK(flaky.refused == 1);
        PollFor(mixed, std::chrono::milliseconds(2500));
        int seen = 0;
        for (int slot = 0; slot < EmulatedPortal::SlotCount; slot++)
            seen += mixed.IsRealSlot(slot);
        CHECK(copies.placed.size() == 2 && seen == 1 && mixed.IsRealSlot(0));
        flaky.refuseBlock = -1;
        real.Remove(0);
        Poll(mixed, 50);

        // Read before it is shown, a block of ours unanswered: the game's light is sent after its answer, not behind it.
        copies.unchanged = false;
        flaky.dropNextRead = true;
        CHECK(real.Place(toy, {}) == 0);
        for (int i = 0; i < 200 && flaky.dropNextRead; i++)
            Poll(mixed, 1);
        flaky.sent.clear();
        const uint8_t light[] = { 'C', 0x10, 0x20, 0x30 };
        mixed.Write(light, sizeof(light));
        CHECK(flaky.sent.empty());
        PollFor(mixed, std::chrono::milliseconds(600));
        CHECK(flaky.sent.size() > 1 && flaky.sent[0] == 'C' && flaky.sent.find('Q') != std::string::npos);
        CHECK(copies.placed.size() == 3 && mixed.IsRealSlot(0));
    }

    // A real portal that answers after a while and holds one block command: a second one sent before the first is answered
    // gets the first one's data under its own number, then its own (a Wii Traptanium portal).
    class OneAtATimeHardware final : public PortalBackend
    {
    public:
        explicit OneAtATimeHardware(EmulatedPortal& portal) : m_portal(portal)
        {
            m_portal.SetStatusInterval(std::chrono::milliseconds(20)); // a real portal's pace
        }
        const char* Name() const override { return "test"; }
        bool IsConnected() override { return true; }
        bool Busy() const { return !m_asked.empty(); }
        bool Write(const uint8_t* command, size_t size) override
        {
            if (size < 3 || (command[0] != 'Q' && command[0] != 'W'))
                return m_portal.Write(command, size);
            m_asked.push_back({ command, command + size });
            m_answer = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
            return true;
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            if (!Busy() || std::chrono::steady_clock::now() < m_answer)
                return m_portal.Read(report, capacity);
            const std::vector<uint8_t> answer = AskWith(m_portal, m_asked.front(), char(m_asked.front()[0]));
            const std::vector<uint8_t> last = m_asked.back();
            m_asked.pop_front();
            const size_t size = std::min(capacity, answer.size());
            memcpy(report, answer.data(), size);
            report[1] = uint8_t(0x10 | (last[1] & 0x0F));
            report[2] = last[2];
            return size;
        }

    private:
        EmulatedPortal& m_portal;
        std::deque<std::vector<uint8_t>> m_asked;
        std::chrono::steady_clock::time_point m_answer{};
    };

    // One block command at a time on the real portal, the game's and the mixed portal's own together.
    void OneAtATimeChecks()
    {
        EmulatedPortal real, seats;
        auto hardware = std::make_unique<OneAtATimeHardware>(real);
        OneAtATimeHardware& portal = *hardware;
        MixedPortal mixed(std::move(hardware), seats);
        TestCopies copies;
        copies.next.kind = RealCopies::Plan::Kind::Play;
        copies.unchanged = true;
        mixed.SetCopies(&copies);
        Ask(mixed, { 'R' }, 'R');
        Ask(mixed, { 'A', 0x01 }, 'A');

        FigureData toys[] = { CreateBlankFigure(16), CreateBlankFigure(24) };
        for (int toy = 0; toy < 2; toy++)
        {
            for (int block = 8; block < int(FigureBlockCount); block++)
                toys[toy][block * FigureBlockSize] = uint8_t(toy * 0x80 + block);
            CHECK(real.Place(toys[toy], {}) == toy);
        }
        bool stray = false;
        CHECK(WaitArrival(mixed, 0, stray) && WaitArrival(mixed, 1, stray));

        // What the game gets for a block of a toy, asked while the mixed portal waits for a block of its own.
        auto right = [&](int slot, int block) {
            for (int i = 0; i < 40 && !portal.Busy(); i++)
                Poll(mixed, 1);
            const uint8_t query[] = { 'Q', uint8_t(0x10 | slot), uint8_t(block) };
            mixed.Write(query, sizeof(query));
            int answers = 0, good = 0;
            for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(60);
                std::chrono::steady_clock::now() < end;)
            {
                uint8_t report[PortalReportSize];
                if (mixed.Read(report, sizeof(report)) >= 3 + FigureBlockSize && report[0] == 'Q')
                {
                    answers++;
                    good += report[1] == query[1] && report[2] == block &&
                            memcmp(report + 3, &toys[slot][block * FigureBlockSize], FigureBlockSize) == 0;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            return answers == 1 && good == 1;
        };
        for (int slot = 0; slot < 2; slot++)
        {
            for (int block : { 0, 1, 8, 9 })
                CHECK(right(slot, block));
        }

        // Two toys back after a reset: each in the slot the game knows it by, never one in the other's place.
        for (int turn = 0; turn < 2; turn++)
        {
            Ask(mixed, { 'R' }, 'R');
            Ask(mixed, { 'A', 0x01 }, 'A');
            for (int i = 0; i < 200 && (mixed.IsHeld(0) || mixed.IsHeld(1)); i++)
                Poll(mixed, 1);
            CHECK(mixed.RealSlotOf(0) == 0 && mixed.RealSlotOf(1) == 1);
        }

        // Left alone, both are read whole, as they are.
        PollFor(mixed, std::chrono::milliseconds(2500));
        CHECK(copies.placed.size() == 2);
        for (const FigureData& read : copies.placed)
            CHECK(read == toys[0] || read == toys[1]);
    }

    // A dump in the temporary folder, named per run: two checkouts' runs at once must not share it.
    std::string ScratchDump(const char* name)
    {
        static const std::string run = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        return (std::filesystem::temp_directory_path() / ("ArkeyanPortalTest_" + run + "_" + name + ".sky")).string();
    }
}

int main()
{
    // CRC-16/CCITT-FALSE check value.
    CHECK(FigureChecksum(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0x29B1);

    // Blank figure: serial check byte, toy type, header checksum, access bits.
    FigureData figure = CreateBlankFigure(14);
    CHECK(figure[4] == (figure[0] ^ figure[1] ^ figure[2] ^ figure[3]));
    CHECK(figure[0x10] == 14 && figure[0x11] == 0);
    CHECK((figure[0x1E] | figure[0x1F] << 8) == FigureChecksum(figure.data(), 0x1E));
    CHECK(memcmp(&figure[3 * 16 + 6], "\x0F\x0F\x0F\x69", 4) == 0);
    CHECK(memcmp(&figure[7 * 16 + 6], "\x7F\x0F\x08\x69", 4) == 0);

    // A dump on disk, so that writes can be checked for persistence.
    // In the system's temporary folder, never in the user's application data.
    std::string path = ScratchDump("figure");
    CHECK(SDL_SaveFile(path.c_str(), figure.data(), figure.size()));
    FigureData loaded{};
    CHECK(LoadFigure(path, loaded) && loaded == figure);

    EmulatedPortal portal;
    CHECK(portal.Place(loaded, path) == 0);

    // An inactive portal only answers commands.
    CHECK(Receive(portal).empty());

    // Reset: firmware version, which the title requires to be at least 0x011F.
    Send(portal, { 'R', 0x00 });
    auto reply = Receive(portal);
    CHECK(reply.size() == PortalReportSize && reply[0] == 'R' && (reply[1] << 8 | reply[2]) >= 0x011F);
    CHECK(Receive(portal).empty());

    // The title deactivates the portal first, then activates it.
    Send(portal, { 'A', 0x00 });
    reply = Receive(portal);
    CHECK(reply[0] == 'A' && reply[1] == 0 && reply[2] == 0xFF);
    CHECK(Receive(portal).empty());
    Send(portal, { 'A', 0x01 });
    reply = Receive(portal);
    CHECK(reply[0] == 'A' && reply[1] == 1 && reply[2] > 164); // battery above the title's "too low" level

    // Explicit status, then unprompted ones: the new figure is "present + changed" once, then "present".
    Send(portal, { 'S' });
    reply = Receive(portal);
    CHECK(reply[0] == 'S' && (Status(reply) & 3) == 3 && reply[6] == 1);
    uint8_t counter = reply[5];
    reply = Receive(portal);
    CHECK(reply[0] == 'S' && (Status(reply) & 3) == 1 && reply[5] == uint8_t(counter + 1));

    // Block reads: answer carries one block, slot in the low nibble.
    Send(portal, { 'Q', 0x10, 0x01 });
    reply = Receive(portal);
    CHECK(reply[0] == 'Q' && reply[1] == 0x10 && reply[2] == 0x01 && memcmp(&reply[3], &figure[16], 16) == 0);
    Send(portal, { 'Q', 0x31, 0x01 }); // empty slot 1 (the title asks for several blocks in the high nibble)
    reply = Receive(portal);
    CHECK(reply[0] == 'Q' && reply[1] == 0x01);
    Send(portal, { 'Q', 0x10, 0x40 });
    CHECK(Receive(portal)[1] == 0x01);

    // Block write, verified by reading back, and saved to the dump.
    std::vector<uint8_t> write = { 'W', 0x10, 0x08 };
    for (int i = 0; i < 16; i++)
        write.push_back(uint8_t(0xA0 + i));
    portal.Write(write.data(), write.size());
    reply = Receive(portal);
    CHECK(reply[0] == 'W' && reply[1] == 0x10 && reply[2] == 0x08);
    Send(portal, { 'Q', 0x10, 0x08 });
    reply = Receive(portal);
    CHECK(memcmp(&reply[3], &write[3], 16) == 0);
    CHECK(LoadFigure(path, loaded) && memcmp(&loaded[8 * 16], &write[3], 16) == 0);

    // The serial block and sector trailers are not writable.
    write[2] = 0x00;
    portal.Write(write.data(), write.size());
    CHECK(Receive(portal)[1] == 0x01);
    write[2] = 0x07;
    portal.Write(write.data(), write.size());
    CHECK(Receive(portal)[1] == 0x01);

    // Colour has no answer: the next report is a status.
    Send(portal, { 'C', 0xFF, 0x00, 0x00 });
    CHECK(Receive(portal)[0] == 'S');
    // The portal's light (Giants fades it with C all the time): the last colour and the count are kept, a short report
    // is zero-filled, and a command no game here is known to send is ignored without an answer.
    CHECK(portal.LightCommands() == 1 && portal.LightColor().r == 0xFF && portal.LightColor().g == 0 &&
          portal.LightColor().b == 0);
    Send(portal, { 'C', 0x00, 0x80 });
    Send(portal, { 'C', 0x10, 0x20, 0x30 });
    Send(portal, { 'C' });
    CHECK(portal.LightCommands() == 4 && portal.LightColor().r == 0 && portal.LightColor().g == 0 &&
          portal.LightColor().b == 0);
    Send(portal, { 'C', 0x00, 0x80 });
    CHECK(portal.LightColor().g == 0x80);
    Send(portal, { 'J', 0x01, 0x02 });
    CHECK(Receive(portal)[0] == 'S' && portal.LightCommands() == 5);

    // The speaker is answered, on and off.
    for (uint8_t on : { 1, 0 })
    {
        Send(portal, { 'M', on });
        reply = Receive(portal);
        CHECK(reply[0] == 'M' && reply[1] == on && reply[3] == 0x19);
    }

    // Removal: "changed" once, then absent. A new figure avoids the slot whose removal was not reported yet.
    portal.Remove(0);
    CHECK(portal.Place(CreateBlankFigure(16), "") == 1);
    reply = Receive(portal);
    CHECK((Status(reply) & 0xF) == 0b1110);
    reply = Receive(portal);
    CHECK((Status(reply) & 0xF) == 0b0100);

    // Reset deactivates and drops pending answers.
    Send(portal, { 'Q', 0x11, 0x00 });
    Send(portal, { 'R' });
    CHECK(Receive(portal)[0] == 'R');
    CHECK(Receive(portal).empty() && !portal.IsActive());

    // Portal identity: the emulated portal answers with the id of the portal its game was made for.
    {
        EmulatedPortal ssa;
        Send(ssa, { 'R', 0x00 });
        std::vector<uint8_t> id = Receive(ssa);
        CHECK(id.size() == PortalReportSize && id[0] == 'R' && id[1] == 0x01 && id[2] == 0x28 && id[3] == 0);
        CHECK(FindPortalModel(&id[1], 2) != nullptr &&
              strcmp(FindPortalModel(&id[1], 2)->name, "Spyro's Adventure portal (Xbox 360)") == 0);

        // A four-byte id (SuperChargers) goes through whole.
        EmulatedPortal four;
        four.SetModel(*FindPortalModel(reinterpret_cast<const uint8_t*>("\x02\x0A\x03\x02"), 4));
        Send(four, { 'R' });
        id = Receive(four);
        CHECK(id[1] == 0x02 && id[2] == 0x0A && id[3] == 0x03 && id[4] == 0x02);
        uint8_t parsed[4];
        size_t length = 0;
        CHECK(PortalIdFromReset(id.data(), id.size(), parsed, length) && length == 4 &&
              PortalIdText(parsed, length) == "02 0A 03 02");
    }
    {
        // The table: names, and what Spyro's Adventure makes of each id (its check is version >= 0x011F).
        const uint8_t wiiPs3[] = { 0x01, 0x29 }, xbox360[] = { 0x01, 0x28 }, pc[] = { 0x01, 0x2C },
                      giants[] = { 0x01, 0x3D }, swap[] = { 0x02, 0x03 }, trap[] = { 0x02, 0x1B },
                      superChargers[] = { 0x02, 0x0A, 0x03, 0x02 }, imaginators[] = { 0x02, 0x0A, 0x05, 0x08 },
                      unknown[] = { 0x02, 0x7F }, old[] = { 0x00, 0x90 }, wiiBug[] = { 0x90, 0x00 };
        // The wired portals are named by model, not console: a Wii Trap Team portal answered 02 1B.
        CHECK(strcmp(FindPortalModel(wiiPs3, 2)->name, "Spyro's Adventure portal") == 0);
        CHECK(strcmp(FindPortalModel(pc, 2)->name, "Spyro's Adventure portal") == 0);
        CHECK(strcmp(FindPortalModel(xbox360, 2)->name, "Spyro's Adventure portal (Xbox 360)") == 0);
        CHECK(strcmp(FindPortalModel(giants, 2)->name, "Giants portal") == 0);
        CHECK(strcmp(FindPortalModel(swap, 2)->name, "Swap Force portal") == 0);
        CHECK(strcmp(FindPortalModel(trap, 2)->name, "Traptanium portal") == 0);
        CHECK(strcmp(FindPortalModel(superChargers, 4)->name, "SuperChargers portal") == 0);
        // 02 0A 05 08 names the electronics, not the box: Imaginators portals and a Wii Swap Force one answer it.
        CHECK(strcmp(FindPortalModel(imaginators, 4)->name, "Imaginators-era portal (Imaginators, some Swap Force)") ==
              0);
        // Giants plays with its own Xbox 360 portal's id and with 02 0A 05 08 (runs); under SSA's floor it is unknown.
        CHECK(PortalVerdictFor("giants", imaginators, 4) == PortalVerdict::Works);
        CHECK(PortalVerdictFor("giants", EmulatedPortalModel("giants").id, 2) == PortalVerdict::Works);
        CHECK(PortalVerdictFor("giants", old, 2) == PortalVerdict::Unknown);
        CHECK(FindPortalModel(superChargers, 2) == nullptr); // a four-byte id is not its first two bytes
        CHECK(FindPortalModel(unknown, 2) == nullptr);
        for (const uint8_t* id : { wiiPs3, xbox360, pc, giants, swap, trap })
            CHECK(PortalVerdictFor("ssa", id, 2) == PortalVerdict::Works);
        CHECK(PortalVerdictFor("ssa", superChargers, 4) == PortalVerdict::Works);
        CHECK(PortalVerdictFor("ssa", unknown, 2) == PortalVerdict::Works); // newer than any it knows: version only
        std::string reason;
        CHECK(PortalVerdictFor("ssa", old, 2, &reason) == PortalVerdict::Rejected && !reason.empty());
        CHECK(PortalVerdictFor("ssa", wiiBug, 1) == PortalVerdict::Unknown);
        CHECK(PortalVerdictFor("trapteam", xbox360, 2) == PortalVerdict::Unknown);
        CHECK(
            DescribePortal("ssa", xbox360, 2) == "01 28 Spyro's Adventure portal (Xbox 360); Spyro's Adventure: works");
        CHECK(DescribePortal(nullptr, unknown, 2) == "02 7F unknown portal");
        CHECK(DescribePortal("ssa", old, 2).find("rejects it") != std::string::npos);
        // The emulated id per game is in the table, and Spyro's Adventure accepts it.
        for (const char* game : { "ssa", "giants", "swapforce" })
        {
            const PortalModel& model = EmulatedPortalModel(game);
            CHECK(FindPortalModel(model.id, model.idLength) == &model);
        }
        CHECK(LocalPortalModel("superchargers_wiiu").idLength == 4 && !LocalPortalModel("ssa_wiiu").speaker);
        CHECK(LocalPortalModel("trapteam_wiiu").id[1] == 0x1B && LocalPortalModel("trapteam_wiiu").speaker);
        CHECK(!LocalPortalModel("trapteam_3ds").speaker); // the 3DS's wireless portal has none
        CHECK(EmulatedPortalModel("ssa").id[1] == 0x28 && EmulatedPortalModel("giants").id[1] == 0x48);
        // Swap Force: older portals (first byte 1) get "Wrong Portal Version"; its own and every later one plays.
        const uint8_t giants360[] = { 0x01, 0x48 };
        CHECK(EmulatedPortalModel("swapforce").id[0] == 0x02 && EmulatedPortalModel("swapforce").id[1] == 0x03);
        for (const uint8_t* id : { wiiPs3, xbox360, giants, giants360 })
            CHECK(PortalVerdictFor("swapforce", id, 2) == PortalVerdict::Rejected);
        for (const uint8_t* id : { swap, trap, unknown })
            CHECK(PortalVerdictFor("swapforce", id, 2) == PortalVerdict::Works);
        CHECK(PortalVerdictFor("swapforce", superChargers, 4) == PortalVerdict::Works);
        CHECK(PortalVerdictFor("swapforce", old, 2) == PortalVerdict::Rejected);
        CHECK(DescribePortal("swapforce", swap, 2) == "02 03 Swap Force portal; Swap Force: works");
        CHECK(DescribePortal("swapforce", xbox360, 2).find("Wrong Portal Version") != std::string::npos);
        // The probe names a real portal from its answer to 'R'.
        PortalProbe probe{ "hid", 0x1430, 0x0150, "Spyro Porta" };
        const uint8_t answer[PortalReportSize] = { 'R', 0x01, 0x29 };
        NameProbe(probe, answer, sizeof(answer));
        CHECK(probe.id == "01 29" && probe.model == "Spyro's Adventure portal" && probe.verdict == "works");
        PortalProbe silent{ "hid", 0x1430, 0x0150, "" };
        const uint8_t status[] = { 'S', 0, 0, 0, 0 };
        NameProbe(silent, status, sizeof(status));
        CHECK(silent.id.empty());
    }

    {
        // The prompt: Spyro's Adventure's screen is up when the mode is 2; the text's hash says who is asked.
        using namespace portalprompt;
        CHECK(ClassifySsa(0, SsaPlayer1Hash) == Prompt{});
        CHECK(ClassifySsa(4, SsaPlayer1Hash) == Prompt{});
        CHECK(ClassifySsa(2, SsaPlayer1Hash) == (Prompt{ Kind::Player, 1 }));
        CHECK(ClassifySsa(2, SsaPlayer2Hash) == (Prompt{ Kind::Player, 2 }));
        // Player 3 or 4 joining through Player 2's slot: Player 2's text asks them (the Toy Box has no seat for them,
        // so it leaves Player 2's figure alone).
        CHECK(ClassifySsa(2, SsaPlayer2Hash, 3) == (Prompt{ Kind::Player, 3 }));
        CHECK(ClassifySsa(2, SsaPlayer1Hash, 4) == (Prompt{ Kind::Player, 1 }));
        CHECK(ClassifySsa(2, 0xCE3BDD24).kind == Kind::TooMany); // "too many Skylanders"
        CHECK(ClassifySsa(2, 0).kind == Kind::TooMany);

        // Giants: the message's key and the state say who is asked.
        CHECK(ClassifyGiants("", "Portal Control - In Game - 0 - Idle") == Prompt{});
        CHECK(ClassifyGiants("203_PortalError_TagTypeNotOnPortal", "Portal Control - Portal - 0 - Idle P1 Only") ==
              (Prompt{ Kind::Player, 1 }));
        CHECK(ClassifyGiants("203_PortalError_TagTypeNotOnPortal", "Portal Control - Portal - 0 - Idle P2 Only") ==
              (Prompt{ Kind::Player, 2 }));
        // Which pad plays which player.
        CHECK(GiantsControllerUser("physical controller 1") == 0 && GiantsControllerUser("physical controller 4") == 3);
        CHECK(GiantsControllerUser("physical controller 5") == -1 && GiantsControllerUser("controller 1") == -1);
        const auto plays = [](int player1User, int player2User, std::array<int, 4> players) {
            for (int user = 0; user < 4; user++)
                if (GiantsPlayerOfUser(user, player1User, player2User) != players[size_t(user)])
                    return false;
            return true;
        };
        CHECK(plays(-1, -1, { 0, 1, 2, 3 }) && plays(0, -1, { 0, 1, 2, 3 }) && plays(0, 1, { 0, 1, 2, 3 }));
        CHECK(plays(1, 0, { 1, 0, 2, 3 }));
        CHECK(GiantsPlayerOfFigure(7, 7, 0) == 0 && GiantsPlayerOfFigure(7, 9, 7) == 1);
        CHECK(GiantsPlayerOfFigure(7, 9, 0) == -1 && GiantsPlayerOfFigure(0, 0, 0) == -1);
        CHECK(plays(1, -1, { 1, 0, 2, 3 })); // the first pad has not joined: Player 2's place is its
        CHECK(plays(2, 0, { 1, 2, 0, 3 }));
        CHECK(ClassifyGiants("301_PortalError_ToyMissing", "") == (Prompt{ Kind::Player, 1 }));
        CHECK(ClassifyGiants("304_PortalError_NeedsRemoval_Minion", "Portal Control - Portal - 0 - Idle P2 Only") ==
              (Prompt{ Kind::Player, 2 }));
        CHECK(ClassifyGiants("102_PortalError_TooManyMinions", "Portal Control - Portal - 0 - Idle P1 Only").kind ==
              Kind::TooMany);
        CHECK(ClassifyGiants("103_PortalError_TooManyItems", "").kind == Kind::TooMany);
        CHECK(ClassifyGiants("306_PortalError_ConfirmPVP", "") == Prompt{}); // a question the game's own buttons answer

        // Swap Force: the CMagicMoment state and the player index.
        CHECK(ClassifySwapForce(0, ~0u) == Prompt{}); // Inactive: in play
        CHECK(ClassifySwapForce(3, 0) == Prompt{}); // the zoom out to the portal
        CHECK(ClassifySwapForce(5, 0) == (Prompt{ Kind::Player, 1 })); // Idle: the prompt is up
        CHECK(ClassifySwapForce(5, 1) == (Prompt{ Kind::Player, 2 }));
        CHECK(ClassifySwapForce(13, 0) ==
              (Prompt{ Kind::Player, 1, true })); // Dead: the Skylander died, the game waits for the next
        CHECK(ClassifySwapForce(13, 1) == (Prompt{ Kind::Player, 2, true }) &&
              !ClassifySwapForce(5, 0).defeated); // Idle is not a death
        CHECK(
            !(ClassifySwapForce(13, 0) == ClassifySwapForce(5, 0))); // so a death after an Idle prompt is a new episode
        CHECK(ClassifySwapForce(5, ~0u) == Prompt{}); // nobody asked
        CHECK(ClassifySwapForce(7, 0) == Prompt{}); // IdleOutro: a figure came
        CHECK(ClassifySwapForce(16, ~0u).kind == Kind::TooMany); // Error: a "too many" screen

        // A figure arriving (the Toy Box holds the next swap): the CMagicMoment's bring-in states, never the prompt.
        for (uint32_t state : { 1u, 2u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 21u })
            CHECK(SwapForceArriving(state));
        for (uint32_t state : { 0u, 3u, 4u, 5u, 13u, 14u, 15u, 16u })
            CHECK(!SwapForceArriving(state));
        for (uint32_t state : { 1u, 2u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u })
            CHECK(SuperChargersArriving(state));
        for (uint32_t state : { 0u, 3u, 4u, 5u, 14u, 17u, 18u })
            CHECK(!SuperChargersArriving(state));
        CHECK(GiantsArriving("Portal Control - Magic Moment - 1 - Waiting To Init Object Loading P1"));
        CHECK(GiantsArriving("Portal Control - Magic Moment - 4 - Show Minion P1"));
        CHECK(!GiantsArriving("Portal Control - Magic Moment - Z - Canceled P1"));
        CHECK(!GiantsArriving("Portal Control - In Game - 0 - Idle"));
        CHECK(!GiantsArriving("Portal Control - Portal - 0 - Idle P1 Only"));
        CHECK(SsaArriving(4) && !SsaArriving(2) && !SsaArriving(0));

        // SuperChargers: the state, the reason (13: a vehicle is required) and the player index, as run mmC saw them.
        CHECK(ClassifySuperChargers(0, 0, ~0u) == Prompt{}); // Inactive: in play
        CHECK(ClassifySuperChargers(3, 13, ~0u) == Prompt{}); // TransitionIn: the zoom out to the portal
        CHECK(ClassifySuperChargers(5, 13, ~0u) == (Prompt{ Kind::Player, 1, false, true })); // "place a LAND VEHICLE"
        CHECK(ClassifySuperChargers(5, 12, ~0u) == (Prompt{ Kind::Player, 1, false, true })); // still up (run scP3)
        CHECK(ClassifySuperChargers(5, 0, 0) == (Prompt{ Kind::Player, 1 })); // then a Skylander for player 1
        CHECK(!(ClassifySuperChargers(5, 0, 0) == ClassifySuperChargers(5, 13, ~0u))); // two episodes, two seats
        CHECK(ClassifySuperChargers(14, 0, 1) == (Prompt{ Kind::Player, 2, true })); // Dead
        CHECK(ClassifySuperChargers(5, 0, ~0u) == Prompt{}); // nobody asked
        CHECK(ClassifySuperChargers(7, 12, ~0u) == Prompt{}); // FirstVehicleSequence: a vehicle came
        CHECK(ClassifySuperChargers(5, 6, ~0u) == Prompt{}); // another reason with nobody named
        CHECK(ClassifySuperChargers(8, 12, ~0u) == Prompt{}); // IdleOutro
        CHECK(ClassifySuperChargers(17, 11, ~0u).kind == Kind::TooMany); // Error: too many vehicles

        // One event per episode, after the prompt held steady for Stable polls.
        Tracker tracker;
        Prompt got;
        auto poll = [&](const Prompt& p, int times) {
            Tracker::Event last = Tracker::Event::None;
            for (int i = 0; i < times; i++)
            {
                Tracker::Event e = tracker.Update(p, got);
                if (e != Tracker::Event::None)
                    last = e;
            }
            return last;
        };
        const Prompt p1{ Kind::Player, 1 }, p2{ Kind::Player, 2 }, many{ Kind::TooMany, 0 };
        CHECK(poll({}, 10) == Tracker::Event::None);
        CHECK(poll(p1, Tracker::Stable - 1) == Tracker::Event::None); // not steady yet
        CHECK(poll(p1, 1) == Tracker::Event::Appeared && got == p1);
        CHECK(poll(p1, 50) == Tracker::Event::None); // the menu is not opened again
        CHECK(poll({}, Tracker::Stable) == Tracker::Event::Gone);
        CHECK(poll(p2, Tracker::Stable) == Tracker::Event::Appeared && got == p2);
        CHECK(poll(p1, 1) == Tracker::Event::None && poll({}, 1) == Tracker::Event::None); // a flicker is ignored
        CHECK(poll(p2, Tracker::Stable) == Tracker::Event::None && tracker.Current() == p2);
        CHECK(poll(p1, Tracker::Stable) == Tracker::Event::Appeared &&
              got == p1); // straight from one player to the other
        CHECK(poll(many, Tracker::Stable) == Tracker::Event::Gone); // "too many" is not a request
        CHECK(poll(many, 20) == Tracker::Event::None);
        CHECK(poll({}, Tracker::Stable) == Tracker::Event::None);
        // A death (Swap Force's Dead state) arrives as its own episode with the flag, straight after the Idle prompt too.
        const Prompt dead{ Kind::Player, 1, true };
        CHECK(poll(dead, Tracker::Stable) == Tracker::Event::Appeared && got.defeated && got.player == 1);
        CHECK(poll(p1, Tracker::Stable) == Tracker::Event::Appeared && !got.defeated);
        CHECK(poll(dead, Tracker::Stable) == Tracker::Event::Appeared && got.defeated);
        CHECK(poll({}, Tracker::Stable) == Tracker::Event::Gone);
    }

    // A variant figure (Series 2 Eruptor, variant 0x1801 at block 1 0x1C): the portal hands the title the tag as it
    // is. Spyro's Adventure reads the toy type (0x10), Giants also the variant (docs/runtime/host/figures.md).
    {
        FigureData series = CreateBlankFigure(9);
        series[0x1C] = 0x01;
        series[0x1D] = 0x18;
        uint16_t crc = FigureChecksum(series.data(), 0x1E);
        series[0x1E] = uint8_t(crc);
        series[0x1F] = uint8_t(crc >> 8);
        EmulatedPortal other;
        CHECK(other.Place(series, "") == 0);
        Send(other, { 'R' });
        Send(other, { 'A', 0x01 });
        Send(other, { 'Q', 0x10, 0x01 });
        std::vector<uint8_t> block;
        for (int i = 0; i < 8 && (block.empty() || block[0] != 'Q'); i++)
            block = Receive(other);
        CHECK(block.size() > 19 && block[0] == 'Q' && block[3] == 9 && block[3 + 0x0C] == 0x01 &&
              block[3 + 0x0D] == 0x18);
    }

    // A status interval: an active portal sends no second unprompted status before it has passed, so a title that reads
    // until nothing is left comes to the end of its loop (Trap Team's portal thread).
    {
        EmulatedPortal paced;
        paced.SetStatusInterval(std::chrono::milliseconds(40));
        Send(paced, { 'A', 0x01 });
        CHECK(Receive(paced)[0] == 'A');
        CHECK(Receive(paced)[0] == 'S');
        CHECK(Receive(paced).empty());
        Send(paced, { 'S' });
        CHECK(Receive(paced)[0] == 'S'); // an answer is never held back
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        CHECK(Receive(paced)[0] == 'S');
    }

    // Online play's clock (docs/runtime/host/netplay.md, step 0d): with the game's virtual time, the unprompted status
    // reports follow that time only, so two games given the same inputs read the same reports whatever the host's speed.
    {
        EmulatedPortal paced;
        std::chrono::nanoseconds virtualNow{ 0 };
        paced.SetClock([&] { return virtualNow; });
        paced.SetStatusInterval(std::chrono::milliseconds(8));
        Send(paced, { 'A', 0x01 });
        CHECK(Receive(paced)[0] == 'A');
        CHECK(Receive(paced)[0] == 'S');
        std::this_thread::sleep_for(std::chrono::milliseconds(20)); // wall time passes, virtual time does not
        CHECK(Receive(paced).empty());
        virtualNow += std::chrono::milliseconds(7);
        CHECK(Receive(paced).empty());
        virtualNow += std::chrono::milliseconds(1);
        CHECK(Receive(paced)[0] == 'S');
        CHECK(Receive(paced).empty());
    }

    SDL_RemovePath(path.c_str());

    // An online session's copy of a figure is a new file: a save only updates a dump that exists, a new copy is created.
    const std::string copy = ScratchDump("session_copy");
    SDL_RemovePath(copy.c_str());
    CHECK(!SaveFigure(copy, figure) && !std::filesystem::exists(copy));
    CHECK(WriteNewFigure(copy, figure));
    FigureData copied{};
    CHECK(LoadFigure(copy, copied) && copied == figure);
    SDL_RemovePath(copy.c_str());

    // A swap: a write the title sends for the lifted toy before the report that shows the new one does not reach it.
    {
        EmulatedPortal swap;
        Send(swap, { 'A', 0x01 });
        Receive(swap);
        CHECK(swap.Place(CreateBlankFigure(14), "") == 0);
        CHECK((Status(Receive(swap)) & 3) == 3);
        const FigureData next = CreateBlankFigure(16);
        CHECK(swap.Replace({ { 0, next, {} } }));
        CHECK((Status(Receive(swap)) & 3) == 2);
        std::vector<uint8_t> late = { 'W', 0x10, 0x08 };
        late.resize(3 + 16, 0x5A);
        swap.Write(late.data(), late.size());
        CHECK(Receive(swap)[1] == 0x01);
        CHECK((Status(Receive(swap)) & 3) == 3);
        Send(swap, { 'Q', 0x10, 0x08 });
        reply = Receive(swap);
        CHECK(reply[1] == 0x10 && memcmp(&reply[3], &next[8 * 16], 16) == 0);
    }

    // A save that fails (another program has the dump open) is written again at the next report, not lost.
    {
        const std::string held = ScratchDump("held");
        SDL_RemovePath(held.c_str());
        EmulatedPortal saving;
        Send(saving, { 'A', 0x01 });
        Receive(saving);
        CHECK(saving.Place(CreateBlankFigure(14), held) == 0);
        CHECK((Status(Receive(saving)) & 3) == 3);
        std::vector<uint8_t> block = { 'W', 0x10, 0x08 };
        block.resize(3 + 16, 0x5A);
        saving.Write(block.data(), block.size());
        CHECK(Receive(saving)[1] == 0x10 && !std::filesystem::exists(held));
        CHECK(WriteNewFigure(held, CreateBlankFigure(14))); // the other program let go
        Receive(saving);
        FigureData saved{};
        CHECK(LoadFigure(held, saved) && saved[8 * 16] == 0x5A);
        SDL_RemovePath(held.c_str());
    }

    // A save is a temporary renamed over the dump (a game killed mid-write leaves the old figure); bytes a tool appended
    // after the 1 KB stay.
    {
        const std::string tailed = ScratchDump("tailed");
        std::string bytes(reinterpret_cast<const char*>(figure.data()), figure.size());
        bytes += "meta";
        CHECK(SDL_SaveFile(tailed.c_str(), bytes.data(), bytes.size()));
        FigureData changed = figure;
        changed[8 * 16] = 0x5A;
        CHECK(SaveFigure(tailed, changed));
        size_t size = 0;
        void* file = SDL_LoadFile(tailed.c_str(), &size);
        CHECK(file && size == bytes.size() && memcmp(file, changed.data(), changed.size()) == 0 &&
              memcmp(static_cast<const char*>(file) + changed.size(), "meta", 4) == 0);
        SDL_free(file);
        CHECK(!std::filesystem::exists(tailed + ".tmp"));
        SDL_RemovePath(tailed.c_str());
    }

    // After an online desync the guest's figure stops reaching its file: writes stay in memory, the game still reads
    // them, and Data gives what the title wrote (the figure as the last agreed checkpoint saw it).
    {
        const std::string session = ScratchDump("desync");
        CHECK(WriteNewFigure(session, CreateBlankFigure(14)));
        EmulatedPortal online;
        Send(online, { 'A', 0x01 });
        Receive(online);
        CHECK(online.Place(CreateBlankFigure(14), session) == 0);
        CHECK((Status(Receive(online)) & 3) == 3);
        std::vector<uint8_t> block = { 'W', 0x10, 0x08 };
        block.resize(3 + 16, 0x5A);
        online.Write(block.data(), block.size());
        CHECK(Receive(online)[1] == 0x10);
        const auto agreed = online.Data(session);
        CHECK(agreed && (*agreed)[8 * 16] == 0x5A && !online.Data("elsewhere"));
        CHECK(online.Retarget(session, {}));
        block = { 'W', 0x10, 0x08 };
        block.resize(3 + 16, 0x6B);
        online.Write(block.data(), block.size());
        Receive(online);
        Receive(online);
        FigureData kept{};
        CHECK(LoadFigure(session, kept) && kept[8 * 16] == 0x5A);
        Send(online, { 'Q', 0x10, 0x08 });
        reply = Receive(online);
        CHECK(reply[1] == 0x10 && reply[3] == 0x6B);
        SDL_RemovePath(session.c_str());
    }

    // Online, the games number players in the order their figures arrive: the joiner's changes wait, in order, until
    // a Player 1 slot holds a figure.
    {
        const uint32_t playerOne = 1; // slot 0
        EmulatedPortal seats;
        CHECK(seats.ReplaceAfter(playerOne, { { 1, CreateBlankFigure(14), {} } }) && !seats.Holds(1));
        CHECK(seats.ReplaceAfter(playerOne, { { 1, std::nullopt, {} } }));
        CHECK(seats.ReplaceAfter(playerOne, { { 2, CreateBlankFigure(16), {} } }) && !seats.Holds(2));
        CHECK(seats.Replace({ { 0, CreateBlankFigure(0), {} } }) && seats.Flush(playerOne));
        CHECK(seats.Holds(0) && !seats.Holds(1) && seats.Holds(2));
        CHECK(seats.ReplaceAfter(playerOne, { { 1, CreateBlankFigure(14), {} } }) && seats.Holds(1));
        EmulatedPortal alone; // the host left: the joiner's figures come in anyway
        CHECK(alone.ReplaceAfter(playerOne, { { 1, CreateBlankFigure(14), {} } }) && !alone.Holds(1));
        CHECK(alone.Flush(0) && alone.Holds(1));
    }

    MixedChecks();
    RenumberChecks();
    CopyChecks();
    InPlayChecks();
    OneAtATimeChecks();
    printf("portal test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
