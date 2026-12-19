#include "host/portal_online_toys.h"
#include "host/collection/seat_slots.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>

namespace
{
    using collection::Category;

    // The blocks a portal writes (never the serial, never a sector trailer) that differ; bit n: block n.
    uint64_t Differ(const FigureData& a, const FigureData& b)
    {
        uint64_t blocks = 0;
        for (size_t block = 1; block < FigureBlockCount; block++)
            if (block % 4 != 3 &&
                memcmp(a.data() + block * FigureBlockSize, b.data() + block * FigureBlockSize, FigureBlockSize) != 0)
                blocks |= uint64_t(1) << block;
        return blocks;
    }
}

void OnlineToys::Start()
{
    std::thread([this] {
        for (bool finished = false; !finished;)
        {
            Step(Clock::now());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            std::lock_guard lock(m_mutex);
            finished = m_finished;
        }
    }).detach();
}

void OnlineToys::Send(const uint8_t* command, size_t size)
{
    std::lock_guard lock(m_mutex);
    m_toys.Send(command, size);
}

size_t OnlineToys::Model(uint8_t (&id)[4])
{
    std::lock_guard lock(m_mutex);
    return m_toys.Model(id);
}

uint64_t OnlineToys::Failures()
{
    std::lock_guard lock(m_mutex);
    return m_failures;
}

void OnlineToys::Finish(std::chrono::milliseconds limit)
{
    std::unique_lock lock(m_mutex);
    m_finishing = true;
    if (!m_done.wait_for(lock, limit, [this] { return m_finished; }))
        fprintf(stderr, "[portal] online: a real toy was not updated in time\n");
}

void OnlineToys::Step(Clock::time_point now)
{
    bool finishing;
    {
        std::lock_guard lock(m_mutex);
        if (m_finished)
            return;
        finishing = m_finishing;
        m_toys.Pump(now);
    }
    for (const PortalToys::Event& event : m_toys.Take())
        Take(event, now);

    if (!finishing)
    {
        if (!m_leaving.empty() && m_session.TakeOff(m_leaving.front()))
            m_leaving.erase(m_leaving.begin());
        // A toy put on after another was lifted arrives after it has left, as on the portal.
        if (m_leaving.empty())
            for (Toy& toy : m_on)
                if (toy.on && toy.slot < 0 && now >= toy.next)
                    Seat(toy, now);
    }
    if (finishing || now >= m_nextSave)
    {
        m_nextSave = now + SaveEvery;
        for (int slot = 0; slot < int(m_on.size()); slot++)
            if (m_on[size_t(slot)].slot >= 0)
                Save(slot, m_on[size_t(slot)]);
    }
    if (finishing && Saved())
    {
        std::lock_guard lock(m_mutex);
        m_finished = true;
        m_done.notify_all();
    }
}

void OnlineToys::Take(const PortalToys::Event& event, Clock::time_point now)
{
    using Kind = PortalToys::Event::Kind;
    Toy& toy = m_on[size_t(event.slot)];
    if (event.kind == Kind::Placed)
    {
        toy = {};
        toy.on = true;
        toy.toy = event.data;
        toy.next = now;
    }
    else if (event.kind == Kind::Wrote)
    {
        toy.writing = false;
        const uint64_t sent = Differ(toy.toy, toy.target), missed = Differ(event.data, toy.target);
        toy.toy = event.data;
        if (m_copies != nullptr)
            for (int block = 0; block < int(FigureBlockCount); block++)
                if ((sent & ~missed) >> block & 1)
                    m_copies->ToyWrote(toy.target, block, true);
        if (!event.ok)
        {
            toy.failed = toy.target;
            Missed(toy, toy.target);
        }
    }
    else if (event.kind == Kind::Lifted && toy.on)
    {
        if (toy.slot >= 0)
        {
            m_leaving.push_back(toy.slot);
            if (const auto image = m_session.Image(toy.file))
            {
                if (m_copies != nullptr && *image != toy.image)
                    m_copies->Saved(*image);
                if (Differ(toy.toy, *image) != 0 && (!toy.failed || Differ(*toy.failed, *image) != 0))
                    Missed(toy, *image);
            }
            m_seen[ToyKey(toy.toy)] = { toy.file, toy.toy };
        }
        if (m_copies != nullptr)
            m_copies->Lifted(toy.toy);
        toy = {};
    }
}

void OnlineToys::Missed(const Toy& toy, const FigureData& wanted)
{
    const uint64_t blocks = Differ(toy.toy, wanted);
    fprintf(stderr, "[portal] online: the toy in slot %d does not hold all the game wrote\n", toy.slot);
    if (m_copies != nullptr)
        for (int block = 0; block < int(FigureBlockCount); block++)
            if (blocks >> block & 1)
                m_copies->ToyWrote(wanted, block, false);
    std::lock_guard lock(m_mutex);
    m_failures++;
}

void OnlineToys::Seat(Toy& toy, Clock::time_point now)
{
    toy.next = now + AskAgain;
    if (!toy.planned)
    {
        toy.image = toy.toy;
        const auto seen = m_seen.find(ToyKey(toy.toy));
        const auto last = seen != m_seen.end() ? m_session.Image(seen->second.file) : std::nullopt;
        // Back on the portal with a write it missed: each block is the toy's as last seen, or already the game's.
        const bool behind = last && (Differ(toy.toy, seen->second.toy) & Differ(toy.toy, *last)) == 0;
        if (behind)
            toy.image = *last;
        if (m_copies != nullptr)
        {
            const RealCopies::Plan plan = m_copies->Placed(toy.toy);
            if (plan.kind == RealCopies::Plan::Kind::Wait)
                return;
            if (plan.kind == RealCopies::Plan::Kind::Play)
                toy.image = plan.image;
        }
        // Both games still have the figure as it left: only another image is sent again, as a new figure.
        if (last && *last == toy.image)
            toy.file = seen->second.file;
        else
        {
            char name[48];
            snprintf(name, sizeof(name), "/toy-%012llx-%d.sky", (unsigned long long)(ToyKey(toy.toy)), ++m_files);
            toy.file = m_folder + name;
            if (!WriteNewFigure(toy.file, toy.image))
            {
                fprintf(stderr, "[portal] online: cannot write %s\n", toy.file.c_str());
                if (m_copies != nullptr)
                    m_copies->Lifted(toy.toy);
                return;
            }
        }
        toy.planned = true;
    }
    toy.slot = m_session.Put(toy.file);
    const int type = toy.toy[0x10] | toy.toy[0x11] << 8;
    if (toy.slot >= 0)
        fprintf(stderr, "[portal] online: the real portal's toy (type %d) goes on slot %d\n", type, toy.slot);
    else if (!std::exchange(toy.told, true))
        fprintf(stderr, "[portal] online: no seat yet for the real portal's toy (type %d)\n", type);
}

void OnlineToys::Save(int slot, Toy& toy)
{
    const auto image = m_session.Image(toy.file);
    if (!image)
        return;
    if (*image != toy.image)
    {
        toy.image = *image;
        if (m_copies != nullptr)
            m_copies->Saved(toy.image);
    }
    if (toy.writing || Differ(toy.toy, toy.image) == 0 || (toy.failed && Differ(*toy.failed, toy.image) == 0))
        return;
    toy.failed.reset();
    toy.target = toy.image;
    toy.writing = m_toys.Write(slot, toy.target);
}

bool OnlineToys::Saved()
{
    return std::none_of(m_on.begin(), m_on.end(), [](const Toy& toy) {
        return toy.slot >= 0 && (toy.writing || (Differ(toy.toy, toy.image) != 0 && !toy.failed));
    });
}

std::vector<int> ChooseOnlineSeat(const collection::Game& game, const collection::Toy* toy,
    const std::function<bool(int player)>& allowed, const std::function<OnlineSlotUse(int slot)>& use)
{
    using Kind = OnlineSlotUse::Kind;
    const bool top = toy != nullptr && toy->category == Category::SwapTop,
               bottom = toy != nullptr && toy->category == Category::SwapBottom;
    for (const bool room : { false, true })
        for (size_t seat = 0; seat < game.seats.size(); seat++)
        {
            const collection::Seat& target = game.seats[seat];
            if (!allowed(target.player) || !(toy != nullptr ? target.Takes(*toy) : collection::IsPlayerSeat(target)))
                continue;
            const int half = bottom && collection::SeatSlotCount(game, seat) > 1 ? 1 : 0;
            const int own = collection::SeatSlot(game, seat, half), other = collection::SeatSlot(game, seat, 1 - half);
            if (own < 0 || own >= PortalSlots::SlotCount || other >= PortalSlots::SlotCount)
                continue;
            const OnlineSlotUse here = use(own), beside = other >= 0 ? use(other) : OnlineSlotUse{};
            const bool joins = beside.toy != nullptr && ((top && beside.toy->category == Category::SwapBottom) ||
                                                            (bottom && beside.toy->category == Category::SwapTop));
            if (here.kind == Kind::Taken || (beside.kind == Kind::Taken && !joins) ||
                (!room && (here.kind == Kind::Room || beside.kind == Kind::Room)))
                continue;
            std::vector<int> slots{ own };
            if (beside.kind == Kind::Room)
                slots.push_back(other);
            return slots;
        }
    return {};
}
