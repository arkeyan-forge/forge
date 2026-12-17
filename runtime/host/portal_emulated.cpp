// A virtual Portal of Power serving figure dumps, for players without portal hardware.
// Protocol facts come from the title's own portal driver (docs/runtime/host/portal.md) and the public protocol descriptions.
#include "host/portal_backend.h"
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
    // 'A' answer after the activation state: battery level (wired portals report full) and a constant.
    constexpr uint8_t BatteryFull = 0xFF;
    constexpr uint8_t ActivateTrailer = 0x77;
    constexpr uint8_t SpeakerTrailer = 0x19;
    // Second byte of 'Q'/'W' answers: block count in the high nibble, slot in the low nibble; 0x01 means failure.
    constexpr uint8_t OneBlock = 0x10;
    constexpr uint8_t Failure = 0x01;

    bool IsSectorTrailer(size_t block) { return block % 4 == 3; }
}

bool LoadFigure(const std::string& path, FigureData& data)
{
    size_t size = 0;
    void* file = SDL_LoadFile(path.c_str(), &size);
    if (file == nullptr)
        return false;

    // Dumps are the 1 KB tag image; some tools append metadata after it.
    bool valid = size >= data.size();
    if (valid)
        memcpy(data.data(), file, data.size());
    SDL_free(file);
    return valid;
}

bool SaveFigure(const std::string& path, const FigureData& data)
{
    size_t size = 0;
    void* file = SDL_LoadFile(path.c_str(), &size);
    if (file == nullptr)
        return false;
    // Through a temporary renamed over the dump, so a game killed mid-write leaves the old figure whole; what a tool
    // appended after the 1 KB stays.
    std::string bytes(static_cast<const char*>(file), size);
    SDL_free(file);
    bytes.resize(std::max(bytes.size(), data.size()));
    memcpy(bytes.data(), data.data(), data.size());
    const std::string temporary = path + ".tmp";
    if (SDL_SaveFile(temporary.c_str(), bytes.data(), bytes.size()) && SDL_RenamePath(temporary.c_str(), path.c_str()))
        return true;
    SDL_RemovePath(temporary.c_str());
    return false;
}

bool WriteNewFigure(const std::string& path, const FigureData& data)
{
    return SDL_SaveFile(path.c_str(), data.data(), data.size());
}

bool EmulatedPortal::IsActive()
{
    std::lock_guard lock(m_mutex);
    return m_active;
}

// Under m_mutex. Another program reading the dump (Windows opens it unshared) makes a write fail: the figure's data
// stays in memory and is written again at the next chance, so the end of a save is not lost.
void EmulatedPortal::SaveUnsaved()
{
    for (Slot& slot : m_slots)
        if (slot.unsaved && slot.data)
        {
            slot.unsaved = !SaveFigure(slot.path, *slot.data);
            if (slot.unsaved && !slot.saveFailed)
                fprintf(stderr, "[portal] cannot save figure %s, will retry\n", slot.path.c_str());
            slot.saveFailed = slot.unsaved;
        }
}

void EmulatedPortal::Remove(int slot)
{
    {
        std::lock_guard lock(m_mutex);
        SaveUnsaved();
    }
    PortalSlots::Remove(slot);
}

bool EmulatedPortal::Replace(const std::vector<Replacement>& replacements)
{
    {
        std::lock_guard lock(m_mutex);
        SaveUnsaved();
    }
    return PortalSlots::Replace(replacements);
}

EmulatedPortal::Report EmulatedPortal::StatusReport()
{
    SaveUnsaved();
    uint32_t status = StatusBits();

    Report report{};
    report[0] = 'S';
    report[1] = uint8_t(status);
    report[2] = uint8_t(status >> 8);
    report[3] = uint8_t(status >> 16);
    report[4] = uint8_t(status >> 24);
    report[5] = m_statusCounter++;
    report[6] = m_active ? 1 : 0;
    return report;
}

bool EmulatedPortal::Write(const uint8_t* command, size_t size)
{
    if (size == 0)
        return true;

    std::lock_guard lock(m_mutex);
    Report response{};
    response[0] = command[0];
    switch (command[0])
    {
    case 'R':
        m_active = false;
        m_responses.clear();
        // The id of the portal the running game was made for (host/portal_identity.h).
        memcpy(&response[1], m_model.id, m_model.idLength);
        break;

    case 'A':
        m_active = size > 1 && (command[1] & 1) != 0;
        response[1] = m_active ? 1 : 0;
        response[2] = BatteryFull;
        response[3] = ActivateTrailer;
        break;

    case 'S': response = StatusReport(); break;

    case 'C':
        // Colour of the portal light (Giants fades it all the time); real portals send no answer.
        m_light = { size > 1 ? command[1] : uint8_t(0), size > 2 ? command[2] : uint8_t(0),
            size > 3 ? command[3] : uint8_t(0) };
        m_lightCommands++;
        return true;

    case 'M':
        // The speaker, on or off. Trap Team stops reading figures until this is answered, which it asks for as soon
        // as a trap speaks.
        response[1] = size > 1 ? command[1] : uint8_t(0);
        response[3] = SpeakerTrailer;
        break;

    case 'Q':
    case 'W':
    {
        int slot = size > 1 ? command[1] & 0x0F : -1;
        size_t block = size > 2 ? command[2] : FigureBlockCount;
        response[2] = uint8_t(block);
        response[1] = Failure;
        if (slot < 0 || block >= FigureBlockCount)
            break;
        auto& figure = m_slots[slot].data;
        if (!figure)
            break;

        uint8_t* data = figure->data() + block * FigureBlockSize;
        if (command[0] == 'Q')
        {
            memcpy(&response[3], data, FigureBlockSize);
            response[1] = uint8_t(OneBlock | slot);
            break;
        }

        // Block 0 holds the tag's serial and cannot be written; sector trailers are left alone too.
        if (size < 3 + FigureBlockSize || block == 0 || IsSectorTrailer(block))
            break;
        memcpy(data, command + 3, FigureBlockSize);
        m_slots[slot].unsaved = !m_slots[slot].path.empty();
        SaveUnsaved();
        response[1] = uint8_t(OneBlock | slot);
        break;
    }

    default:
        // Later games' commands (J, L, V: lights) are not known to be used by Spyro's Adventure or Giants:
        // logged once each, so that a new one shows up.
        if (!m_unknownSeen[command[0]])
        {
            m_unknownSeen[command[0]] = true;
            fprintf(stderr, "[portal] emulated portal ignores command 0x%02X (%zu bytes)\n", command[0], size);
        }
        return true;
    }

    m_responses.push_back(response);
    return true;
}

size_t EmulatedPortal::Read(uint8_t* report, size_t capacity)
{
    std::lock_guard lock(m_mutex);

    // Answers first. An active portal also streams status reports; an inactive one stays silent (the title takes an
    // unprompted "inactive" status for a portal that was just powered on, and resets it).
    Report next;
    if (!m_responses.empty())
    {
        next = m_responses.front();
        m_responses.pop_front();
    }
    else if (m_active)
    {
        const auto now = m_clock ? m_clock() : std::chrono::steady_clock::now().time_since_epoch();
        if (m_lastStatus && now - *m_lastStatus < m_statusInterval)
            return 0;
        m_lastStatus = now;
        next = StatusReport();
    }
    else
    {
        return 0;
    }

    size_t size = std::min(capacity, next.size());
    memcpy(report, next.data(), size);
    return size;
}
