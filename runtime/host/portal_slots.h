#pragma once

#include "host/figures/figure_data.h"
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The virtual portal's slots. Status reports and block commands share this mutex with replacements, so a card's
// halves and a player swap become visible together. Kept independent of the device and file APIs for unit tests.
// A replacement on an occupied slot is shown as a real portal shows a hand swap: one status report without the old
// toy, then the new one. Imaginators ignores a toy changed in place while the previous one's arrival still loads.
class PortalSlots
{
public:
    static constexpr int SlotCount = 16;

    struct Replacement
    {
        int slot;
        std::optional<FigureData> data; // empty: an actual removal
        std::string path;
    };

    // Exact slots, all or nothing. The caller has loaded and locked every new figure before replacing anything.
    // If one of them is occupied, every new figure of the batch arrives together, after the removal's report.
    bool Replace(const std::vector<Replacement>& replacements)
    {
        std::lock_guard lock(m_mutex);
        uint32_t used = 0;
        bool lift = false;
        for (const Replacement& replacement : replacements)
        {
            int slot = replacement.slot;
            if (slot < 0 || slot >= SlotCount || ((m_reserved | used) >> slot & 1) != 0)
                return false;
            used |= uint32_t(1) << slot;
            lift |= m_slots[slot].Held() != nullptr;
        }
        for (const Replacement& replacement : replacements)
        {
            Slot& slot = m_slots[replacement.slot];
            slot.changed |= !lift || slot.data.has_value(); // an empty slot stays unchanged until the arrival
            slot.path = replacement.data ? replacement.path : std::string();
            slot.data = lift ? std::nullopt : replacement.data;
            slot.pending = lift ? replacement.data : std::nullopt;
            slot.due = false;
            slot.unsaved = slot.saveFailed = false;
        }
        return true;
    }
    // The games number players in the order their figures arrive: an online joiner's batch waits, in order, until a
    // slot of first (a mask) holds a figure. Flush(0) applies the waiting batches whatever the slots hold. The caller
    // serialises these calls.
    bool ReplaceAfter(uint32_t first, std::vector<Replacement> replacements)
    {
        m_waiting.push_back(std::move(replacements));
        return Flush(first);
    }
    bool Flush(uint32_t first)
    {
        bool arrived = !first;
        for (int slot = 0; slot < SlotCount && !arrived; ++slot)
            arrived = (first >> slot & 1) && Holds(slot);
        if (!arrived)
            return true;
        for (const auto& batch : m_waiting)
            if (!Replace(batch))
                return false;
        m_waiting.clear();
        return true;
    }
    void DropWaiting() { m_waiting.clear(); }

    // Takes wanted if free, else the first free slot; -1 when full. An empty path keeps writes in memory.
    int Place(const FigureData& data, const std::string& path, int wanted = -1);
    void Remove(int slot);
    // Leaving a session changes the local figure's save destination without lifting it from the portal.
    bool Retarget(const std::string& from, const std::string& to)
    {
        std::lock_guard lock(m_mutex);
        bool found = false;
        for (auto& slot : m_slots)
            if (slot.Held() && slot.path == from)
            {
                slot.path = to;
                slot.unsaved = slot.unsaved && !to.empty(); // an empty path keeps writes in memory: nothing to retry
                found = true;
            }
        return found;
    }
    // The figure the host has for `path` (arrived or not), with the title's writes; empty when no slot has it.
    std::optional<FigureData> Data(const std::string& path)
    {
        std::lock_guard lock(m_mutex);
        for (const auto& slot : m_slots)
            if (slot.Held() && slot.path == path)
                return *slot.Held();
        return std::nullopt;
    }
    // A real portal's reset renumbers its toys from slot 0, each arriving again (the fake real portal's tests).
    void Renumber();
    // First four bytes of block 0: the tag serial. Returns -1 for none.
    int SlotOfSerial(const uint8_t* serial);
    std::string SlotPath(int slot);
    bool Holds(int slot);
    uint32_t TakeStatus();
    // Bit n: slot n belongs to a real toy of a mixed portal and cannot be placed or replaced here.
    void SetReserved(uint32_t slots)
    {
        std::lock_guard lock(m_mutex);
        m_reserved = slots;
    }

protected:
    struct Slot
    {
        std::optional<FigureData> data;    // what the title sees
        std::optional<FigureData> pending; // placed after the next report, which shows the slot empty
        std::string path;
        bool changed = false;
        bool due = false;     // pending arrives with the next report: until then the title cannot read or write it
        bool unsaved = false; // the host could not write data to path; retried until it can
        bool saveFailed = false; // the last retry failed too: logged once

        // The figure the host has on this slot, arrived or not.
        const FigureData* Held() const { return data ? &*data : pending ? &*pending : nullptr; }
    };

    uint32_t StatusBits(); // under m_mutex: presence and change bits, clearing the change bits
    std::mutex m_mutex;
    Slot m_slots[SlotCount];
    uint32_t m_reserved = 0;
    std::vector<std::vector<Replacement>> m_waiting;
};

inline int PortalSlots::Place(const FigureData& data, const std::string& path, int wanted)
{
    std::lock_guard lock(m_mutex);

    // Prefer a slot whose last change was already reported. Replacements use Replace rather than remove/place.
    auto free = [this](int i) { return m_slots[i].Held() == nullptr && (m_reserved >> i & 1) == 0; };
    int slot = wanted >= 0 && wanted < SlotCount && free(wanted) ? wanted : -1;
    for (int i = 0; i < SlotCount && slot < 0; i++)
    {
        if (free(i) && !m_slots[i].changed)
            slot = i;
    }
    for (int i = 0; i < SlotCount && slot < 0; i++)
    {
        if (free(i))
            slot = i;
    }
    if (slot < 0)
        return -1;

    m_slots[slot].data = data;
    m_slots[slot].path = path;
    m_slots[slot].changed = true;
    return slot;
}

inline void PortalSlots::Remove(int slot)
{
    std::lock_guard lock(m_mutex);
    if (slot < 0 || slot >= SlotCount || m_slots[slot].Held() == nullptr)
        return;

    m_slots[slot].changed |= m_slots[slot].data.has_value();
    m_slots[slot].data.reset();
    m_slots[slot].pending.reset();
    m_slots[slot].due = false;
    m_slots[slot].unsaved = m_slots[slot].saveFailed = false;
    m_slots[slot].path.clear();
}

inline void PortalSlots::Renumber()
{
    std::lock_guard lock(m_mutex);
    int next = 0;
    for (int i = 0; i < SlotCount; i++)
    {
        Slot toy = std::move(m_slots[i]);
        m_slots[i] = {};
        if (toy.Held() == nullptr)
            continue;
        if (toy.pending)
            toy.data = std::exchange(toy.pending, std::nullopt);
        toy.due = false;
        toy.changed = true;
        m_slots[next++] = std::move(toy);
    }
}

inline int PortalSlots::SlotOfSerial(const uint8_t* serial)
{
    std::lock_guard lock(m_mutex);
    for (int i = 0; i < SlotCount; i++)
    {
        const FigureData* held = m_slots[i].Held();
        if (held != nullptr && memcmp(held->data(), serial, 4) == 0)
            return i;
    }
    return -1;
}

inline std::string PortalSlots::SlotPath(int slot)
{
    std::lock_guard lock(m_mutex);
    return slot >= 0 && slot < SlotCount && m_slots[slot].Held() != nullptr ? m_slots[slot].path : std::string();
}

inline bool PortalSlots::Holds(int slot)
{
    std::lock_guard lock(m_mutex);
    return slot >= 0 && slot < SlotCount && m_slots[slot].Held() != nullptr;
}

inline uint32_t PortalSlots::TakeStatus()
{
    std::lock_guard lock(m_mutex);
    return StatusBits();
}

// 'S' <LE32: 2 bits per slot, bit 0 = present, bit 1 = changed since the last report> <counter> <active>
inline uint32_t PortalSlots::StatusBits()
{
    uint32_t status = 0;
    for (int i = 0; i < SlotCount; i++)
    {
        Slot& slot = m_slots[i];
        if (slot.due)
        {
            slot.data = std::exchange(slot.pending, std::nullopt);
            slot.changed = true;
            slot.due = false;
        }
        uint32_t bits = (slot.data ? 1 : 0) | (slot.changed ? 2 : 0);
        slot.changed = false;
        // Not before this report, which shows the slot empty, is read: a write meant for the old toy must not land
        // on the new one.
        slot.due = slot.pending.has_value();
        status |= bits << (i * 2);
    }
    return status;
}
