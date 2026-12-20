#include "host/portal_toys.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace
{
    // Second byte of a block answer: the block count in the high nibble, the slot in the low one; 0x01 is a failure.
    constexpr uint8_t Failure = 0x01;
    constexpr uint8_t OneBlock = 0x10;

    bool Writable(int block) { return block != 0 && block % 4 != 3; }
}

bool PortalToys::Write(int slot, const FigureData& image)
{
    if (slot < 0 || slot >= Slots || m_toys[slot].state != State::Ready)
        return false;
    for (const Writing& writing : m_writes)
    {
        if (writing.slot == slot)
            return false;
    }
    Writing writing{ slot, image, {}, true };
    for (int block = 0; block < int(FigureBlockCount); block++)
    {
        const size_t at = size_t(block) * FigureBlockSize;
        if (Writable(block) && memcmp(image.data() + at, m_toys[slot].image.data() + at, FigureBlockSize) != 0)
            writing.blocks.push_back(block);
    }
    if (writing.blocks.empty())
        m_events.push_back({ Event::Kind::Wrote, slot, m_toys[slot].image, true });
    else
        m_writes.push_back(std::move(writing));
    return true;
}

void PortalToys::Stop()
{
    if (!m_started)
        return;
    const uint8_t deactivate[] = { 'A', 0x00 };
    m_portal.Write(deactivate, sizeof(deactivate));
    m_started = false;
}

void PortalToys::Send(const uint8_t* command, size_t size)
{
    if (command[0] == 'C')
        std::erase_if(m_commands, [](const std::vector<uint8_t>& waiting) { return waiting[0] == 'C'; });
    if (m_commands.size() < 64)
        m_commands.emplace_back(command, command + size);
}

std::vector<PortalToys::Event> PortalToys::Take() { return std::exchange(m_events, {}); }

void PortalToys::Pump(Clock::time_point now)
{
    const bool connected = m_portal.IsConnected();
    if (connected && !m_started)
    {
        // As a game starts it: a reset, then active (the portal streams its status reports from then on).
        const uint8_t reset[] = { 'R' }, activate[] = { 'A', 0x01 };
        m_portal.Write(reset, sizeof(reset));
        m_portal.Write(activate, sizeof(activate));
        m_started = true;
    }
    else if (!connected && m_started)
    {
        for (int slot = 0; slot < Slots; slot++)
            Lift(slot);
        m_started = false;
        m_statusSeen = false;
        return;
    }

    // Bounded: an active portal may answer every read with a status report.
    uint8_t report[PortalReportSize];
    for (int i = 0; i < 64; i++)
    {
        const size_t size = m_portal.Read(report, sizeof(report));
        if (size == 0)
            break;
        if (report[0] == 'S' && size >= 5)
        {
            m_statusSeen = true;
            Status(uint32_t(report[1] | report[2] << 8 | report[3] << 16 | uint32_t(report[4]) << 24));
        }
        else if ((report[0] == 'Q' || report[0] == 'W') && size >= 3)
            Answer(report, size);
        else if (report[0] == 'R')
            PortalIdFromReset(report, size, m_model, m_modelLength);
    }

    if (m_started && !m_operation.sent)
    {
        for (const auto& command : m_commands)
            m_portal.Write(command.data(), command.size());
        m_commands.clear();
    }

    if (m_operation.kind == Operation::Kind::None)
        Next();
    Operation& operation = m_operation;
    if (operation.kind == Operation::Kind::None || (operation.sent && now - operation.asked < Retry))
        return;
    if (operation.tries >= Tries)
    {
        const int slot = operation.slot;
        if (operation.kind == Operation::Kind::Read)
        {
            fprintf(stderr, "[portal] toys: block %d of the toy in slot %d never answered\n", operation.block, slot);
            m_toys[slot] = {};
            m_toys[slot].state = State::Unreadable;
            m_events.push_back({ Event::Kind::Unreadable, slot });
        }
        else
        {
            fprintf(stderr, "[portal] toys: block %d did not reach the toy in slot %d\n", operation.block, slot);
            m_writes.front().ok = false;
            m_writes.front().blocks.pop_front();
            if (m_writes.front().blocks.empty())
                Finish(slot, false);
        }
        m_operation = {};
        return;
    }
    uint8_t command[3 + FigureBlockSize] = { operation.kind == Operation::Kind::Write ? uint8_t('W') : uint8_t('Q'),
        uint8_t(OneBlock | operation.slot), uint8_t(operation.block) };
    size_t size = 3;
    if (operation.kind == Operation::Kind::Write)
    {
        memcpy(command + 3, m_writes.front().target.data() + operation.block * FigureBlockSize, FigureBlockSize);
        size = sizeof(command);
    }
    operation.sent = true;
    operation.asked = now;
    operation.tries++;
    m_portal.Write(command, size);
}

void PortalToys::Status(uint32_t bits)
{
    for (int slot = 0; slot < Slots; slot++)
    {
        const bool present = (bits >> (slot * 2) & 1) != 0, changed = (bits >> (slot * 2) & 2) != 0;
        // Present and changed while known: lifted and another toy put on between two reports.
        if (!present || (changed && m_toys[slot].state != State::None && m_toys[slot].state != State::Reading))
            Lift(slot);
        if (present && m_toys[slot].state == State::None)
            m_toys[slot].state = State::Reading;
    }
}

void PortalToys::Answer(const uint8_t* report, size_t size)
{
    Operation& operation = m_operation;
    const uint8_t letter = operation.kind == Operation::Kind::Write ? 'W' : 'Q';
    const bool failed = report[1] == Failure;
    if (operation.kind == Operation::Kind::None || !operation.sent || report[0] != letter ||
        report[2] != operation.block || (!failed && (report[1] & 0x0F) != operation.slot))
        return; // a late answer to a command sent again
    // A refusal is asked again after the usual wait: a toy just put on can refuse a few commands in a row.
    if (failed || (operation.kind != Operation::Kind::Write && size < 3 + FigureBlockSize))
        return;
    const int slot = operation.slot;
    const size_t at = size_t(operation.block) * FigureBlockSize;
    if (operation.kind == Operation::Kind::Read)
    {
        Toy& toy = m_toys[slot];
        memcpy(toy.image.data() + at, report + 3, FigureBlockSize);
        m_operation = {};
        // A toy just put on can answer before it is read whole: a header that fails its checksum is read again.
        if (++toy.block == 2 &&
            FigureChecksum(toy.image.data(), 0x1E) != uint16_t(toy.image[0x1E] | toy.image[0x1F] << 8))
        {
            fprintf(stderr, "[portal] toys: the toy in slot %d read with a bad header (type %d), read again\n", slot,
                toy.image[0x10] | toy.image[0x11] << 8);
            toy.block = 0;
            if (++toy.rereads > Tries)
            {
                m_toys[slot] = {};
                m_toys[slot].state = State::Unreadable;
                m_events.push_back({ Event::Kind::Unreadable, slot });
            }
            return;
        }
        if (toy.block == int(FigureBlockCount))
        {
            fprintf(stderr, "[portal] toys: slot %d read, type %d variant %d\n", slot,
                toy.image[0x10] | toy.image[0x11] << 8, toy.image[0x1C] | toy.image[0x1D] << 8);
            toy.state = State::Ready;
            m_events.push_back({ Event::Kind::Placed, slot, toy.image });
        }
        return;
    }
    if (operation.kind == Operation::Kind::Write)
    {
        operation = { Operation::Kind::Check, slot, operation.block };
        return;
    }
    Writing& writing = m_writes.front();
    if (memcmp(report + 3, writing.target.data() + at, FigureBlockSize) == 0)
        memcpy(m_toys[slot].image.data() + at, report + 3, FigureBlockSize);
    else if (operation.tries < Tries)
        return; // a read-back can answer before the write lands: the same Check again after Retry
    else
    {
        fprintf(stderr, "[portal] toys: block %d of the toy in slot %d read back different\n", operation.block, slot);
        writing.ok = false;
    }
    writing.blocks.pop_front();
    m_operation = {};
    if (writing.blocks.empty())
        Finish(slot, writing.ok);
}

void PortalToys::Lift(int slot)
{
    if (m_operation.kind != Operation::Kind::None && m_operation.slot == slot)
        m_operation = {};
    for (auto writing = m_writes.begin(); writing != m_writes.end();)
    {
        if (writing->slot != slot)
        {
            ++writing;
            continue;
        }
        m_events.push_back({ Event::Kind::Wrote, slot, m_toys[slot].image, false });
        writing = m_writes.erase(writing);
    }
    if (m_toys[slot].state == State::Ready || m_toys[slot].state == State::Unreadable)
        m_events.push_back({ Event::Kind::Lifted, slot });
    m_toys[slot] = {};
}

void PortalToys::Finish(int slot, bool ok)
{
    m_events.push_back({ Event::Kind::Wrote, slot, m_toys[slot].image, ok });
    m_writes.pop_front();
}

void PortalToys::Next()
{
    // A save first: the player waits for it; a toy being read is not shown yet either way.
    if (!m_writes.empty())
    {
        m_operation = { Operation::Kind::Write, m_writes.front().slot, m_writes.front().blocks.front() };
        return;
    }
    for (int slot = 0; slot < Slots; slot++)
    {
        if (m_toys[slot].state == State::Reading)
        {
            m_operation = { Operation::Kind::Read, slot, m_toys[slot].block };
            return;
        }
    }
}
