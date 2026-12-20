// The toys of a real portal while no game runs (host/portal_toys.h), against an emulated portal reached as a backend.
// Run with no arguments; exit code 0 = pass.
#include "host/portal_toys.h"
#include <cstdio>
#include <cstring>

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

    // The emulated portal as hardware, with faults: commands refused for one block, a portal unplugged.
    class Hardware final : public PortalBackend
    {
    public:
        explicit Hardware(EmulatedPortal& portal) : m_portal(portal) {}
        const char* Name() const override { return "test"; }
        bool IsConnected() override { return connected; }
        bool Write(const uint8_t* command, size_t size) override
        {
            if (size >= 3 && command[0] == refuse && command[2] == refuseBlock)
            {
                const uint8_t answer[3] = { command[0], 0x01, command[2] };
                m_refusals.push_back({ answer, answer + 3 });
                return true;
            }
            return m_portal.Write(command, size);
        }
        size_t Read(uint8_t* report, size_t capacity) override
        {
            if (!m_refusals.empty())
            {
                memcpy(report, m_refusals.back().data(), 3);
                m_refusals.pop_back();
                return 3;
            }
            return m_portal.Read(report, capacity);
        }
        bool connected = true;
        char refuse = 0; // 'Q' or 'W': that command for `refuseBlock` gets a failure answer
        int refuseBlock = -1;

    private:
        EmulatedPortal& m_portal;
        std::vector<std::vector<uint8_t>> m_refusals;
    };

    struct Run
    {
        PortalToys& toys;
        PortalToys::Clock::time_point now{};
        std::vector<PortalToys::Event> events;
        // Pumps until an event of `kind` comes (each pump a retry later), within `pumps`.
        const PortalToys::Event* Until(PortalToys::Event::Kind kind, int pumps = 400)
        {
            events.clear();
            for (int i = 0; i < pumps; i++)
            {
                toys.Pump(now);
                now += PortalToys::Retry;
                for (const PortalToys::Event& event : toys.Take())
                    events.push_back(event);
                for (const PortalToys::Event& event : events)
                {
                    if (event.kind == kind)
                        return &event;
                }
            }
            return nullptr;
        }
    };

    std::vector<uint8_t> BlockOf(EmulatedPortal& portal, int slot, int block)
    {
        const uint8_t query[] = { 'Q', uint8_t(0x10 | slot), uint8_t(block) };
        portal.Write(query, sizeof(query));
        for (int i = 0; i < 50; i++)
        {
            uint8_t report[PortalReportSize];
            if (portal.Read(report, sizeof(report)) >= 3 + FigureBlockSize && report[0] == 'Q')
                return { report + 3, report + 3 + FigureBlockSize };
        }
        return {};
    }
}

int main()
{
    using Kind = PortalToys::Event::Kind;
    EmulatedPortal portal;
    Hardware hardware(portal);
    PortalToys toys(hardware);
    Run run{ toys, {}, {} };

    // The first status report after the reset tells the portal answers.
    CHECK(!toys.StatusSeen());
    toys.Pump(run.now);
    CHECK(toys.StatusSeen());

    // Put on: read whole, then told.
    const FigureData spyro = CreateBlankFigure(14);
    const int slot = portal.Place(spyro, {});
    const PortalToys::Event* placed = run.Until(Kind::Placed);
    CHECK(placed != nullptr && placed->slot == slot && placed->data == spyro);

    // An edit: the blocks that differ reach the toy and are read back; block 0 never.
    FigureData edited = spyro;
    edited[5 * FigureBlockSize] ^= 0xFF;
    edited[0] ^= 0xFF;
    CHECK(toys.Write(slot, edited));
    CHECK(!toys.Write(slot, edited)); // one at a time
    const PortalToys::Event* wrote = run.Until(Kind::Wrote);
    CHECK(wrote != nullptr && wrote->ok && wrote->slot == slot);
    CHECK(BlockOf(portal, slot, 5) ==
          std::vector<uint8_t>(edited.begin() + 5 * FigureBlockSize, edited.begin() + 6 * FigureBlockSize));
    CHECK(BlockOf(portal, slot, 0)[0] == spyro[0]);

    // Nothing to change: done at once.
    CHECK(toys.Write(slot, wrote->data));
    CHECK(run.Until(Kind::Wrote, 1) != nullptr && run.events.back().ok);

    // A block the toy refuses: the save fails, the rest is still sent.
    FigureData refused = wrote->data;
    refused[6 * FigureBlockSize] ^= 0x55;
    refused[8 * FigureBlockSize] ^= 0x55;
    hardware.refuse = 'W';
    hardware.refuseBlock = 6;
    CHECK(toys.Write(slot, refused));
    wrote = run.Until(Kind::Wrote);
    CHECK(wrote != nullptr && !wrote->ok);
    CHECK(BlockOf(portal, slot, 8)[0] == refused[8 * FigureBlockSize]);
    CHECK(BlockOf(portal, slot, 6)[0] != refused[6 * FigureBlockSize]);
    hardware.refuse = 0;

    // Lifted during a save: the save fails, then the toy is gone.
    FigureData late = refused;
    late[9 * FigureBlockSize] ^= 0x11;
    CHECK(toys.Write(slot, late));
    portal.Remove(slot);
    CHECK(run.Until(Kind::Lifted) != nullptr);
    bool failedSave = false;
    for (const PortalToys::Event& event : run.events)
        failedSave = failedSave || (event.kind == Kind::Wrote && !event.ok);
    CHECK(failedSave);
    CHECK(!toys.Write(slot, late));

    // A toy whose block 7 never answers: unreadable, never placed.
    hardware.refuse = 'Q';
    hardware.refuseBlock = 7;
    const int worn = portal.Place(CreateBlankFigure(1), {});
    const PortalToys::Event* unreadable = run.Until(Kind::Unreadable);
    CHECK(unreadable != nullptr && unreadable->slot == worn);
    for (const PortalToys::Event& event : run.events)
        CHECK(event.kind != Kind::Placed);
    hardware.refuse = 0;
    portal.Remove(worn);
    CHECK(run.Until(Kind::Lifted) != nullptr);

    // Two toys, then the portal unplugged: both lifted.
    portal.Place(CreateBlankFigure(2), {});
    portal.Place(CreateBlankFigure(3), {});
    int count = 0;
    for (int i = 0; i < 400 && count < 2; i++)
    {
        run.Until(Kind::Placed, 1);
        for (const PortalToys::Event& event : run.events)
            count += event.kind == Kind::Placed;
    }
    CHECK(count == 2);
    hardware.connected = false;
    run.Until(Kind::Lifted, 1);
    count = 0;
    for (const PortalToys::Event& event : run.events)
        count += event.kind == Kind::Lifted;
    CHECK(count == 2);
    CHECK(!toys.StatusSeen());

    // The session ends: the portal is deactivated (an active portal keeps streaming and drains a wireless one).
    hardware.connected = true;
    toys.Pump(run.now);
    CHECK(portal.IsActive());
    toys.Stop();
    CHECK(!portal.IsActive());

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
