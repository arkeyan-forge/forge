#include "host/portal_session.h"
#include "host/collection/collection.h"
#include "host/collection/datadir.h"
#include "host/env.h"
#include "host/figures/figure_tag.h"
#include <SDL3/SDL_iostream.h>
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <utility>

namespace localportal
{
    namespace
    {
        bool Number(std::string_view text, uint16_t& value, int base = 10)
        {
            if (text.empty())
                return false;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value, base);
            return result.ec == std::errc() && result.ptr == text.data() + text.size();
        }

        // A toy made by an older build: the game sees it mended, and the file is when the game first writes it.
        bool Load(const std::string& path, FigureData& data)
        {
            if (!LoadFigure(path, data))
                return false;
            if (figures::MendVirtualToy(data))
                fprintf(stderr, "[portal] %s: the 2016 sector keys of a virtual toy set\n", path.c_str());
            return true;
        }

        bool InCollection(const std::string& path)
        {
            return datadir::FromText(path).parent_path() == datadir::FromText(collection::Folder());
        }
    }

    std::filesystem::path SessionFolder(std::string_view gameId)
    {
        if (const char* folder = arkeyanenv::Get("ARKEYAN_SAVE_DIR"))
            return datadir::FromText(folder);
        return datadir::PlayerGame(gameId);
    }

    std::filesystem::path CollectionFolder()
    {
        for (const char* variable : { "ARKEYAN_COLLECTION", "ARKEYAN_FIGURES" })
            if (const char* folder = arkeyanenv::Get(variable); folder != nullptr && *folder != '\0')
                return datadir::FromText(folder);
        return datadir::Root() / "Collection";
    }

    Session::Session(const std::filesystem::path& folder, std::filesystem::path collection, const PortalModel& model,
        std::string game)
        : m_state(folder / "portal.txt"), m_collection(std::move(collection)), m_game(std::move(game))
    {
        m_portal.SetModel(model);
        m_portal.SetStatusInterval(std::chrono::milliseconds(20));
    }

    std::string Session::FigurePath(const std::string& entry)
    {
        const std::filesystem::path path = datadir::FromText(entry);
        std::error_code error;
        return path.is_absolute() || std::filesystem::exists(path, error) ? entry : datadir::Text(m_collection / path);
    }

    bool Session::Holds(const std::string& path)
    {
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            if (datadir::FromText(m_portal.SlotPath(slot)) == datadir::FromText(path)) // either separator on Windows
                return true;
        return false;
    }

    // As host/portal.cpp: a figure on the portal is the game's alone, the launcher and the other games leave it.
    bool Session::Lock(const std::string& path)
    {
        if (!InCollection(path) || (m_copies != nullptr ? m_copies->LockForSlot(path) : collection::Lock(path, m_game)))
            return true;
        fprintf(stderr, "[portal] %s is in use by %s\n", path.c_str(), collection::GetLock(path).game.c_str());
        return false;
    }

    void Session::Unlock(const std::string& path)
    {
        if (!path.empty() && InCollection(path) && !Holds(path))
            collection::Unlock(path);
    }

    void Session::Unlock()
    {
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            if (const std::string path = m_portal.SlotPath(slot); !path.empty() && InCollection(path))
                collection::Unlock(path);
    }

    int Session::Place(const std::string& entry, int wanted)
    {
        if (entry.empty())
            return -1;
        std::string path;
        if (entry.starts_with("new:"))
        {
            const std::string_view spec(entry.data() + 4, entry.size() - 4);
            const size_t colon = spec.find(':');
            uint16_t toy = 0, variant = 0;
            if (!Number(spec.substr(0, colon), toy) ||
                (colon != std::string_view::npos && !Number(spec.substr(colon + 1), variant, 16)))
                return -1;
            char suffix[16] = "";
            if (variant != 0)
                snprintf(suffix, sizeof(suffix), "_%X", unsigned(variant));
            const auto target = m_collection / ("new_" + std::to_string(toy) + suffix + ".sky");
            path = datadir::Text(target);
            std::error_code error;
            const bool exists = std::filesystem::exists(target, error);
            if (error)
                return -1;
            if (!exists)
            {
                std::filesystem::create_directories(m_collection, error);
                if (error || !WriteNewFigure(path, CreateBlankFigure(toy, variant)))
                {
                    fprintf(stderr, "[portal] cannot create %s\n", path.c_str());
                    return -1;
                }
            }
        }
        else
            path = FigurePath(entry);
        return PlacePath(path, wanted);
    }

    int Session::PlacePath(const std::string& path, int wanted)
    {
        FigureData data;
        if (!Load(path, data))
        {
            fprintf(stderr, "[portal] %s is not a figure dump (1 KB tag image)\n", path.c_str());
            return -1;
        }
        if (!Lock(path))
            return -1;
        const int slot = m_portal.Place(data, path, wanted);
        if (slot < 0)
        {
            Unlock(path);
            return -1;
        }
        if (InCollection(path))
            collection::Touch(path, m_game);
        Save();
        return slot;
    }

    void Session::Remove(int slot)
    {
        const std::string path = m_portal.SlotPath(slot);
        m_portal.Remove(slot);
        Unlock(path);
        Save();
    }

    bool Session::Replace(const std::vector<PortalFigureChange>& changes)
    {
        std::vector<PortalSlots::Replacement> replacements;
        std::vector<std::string> before;
        const auto refuse = [&] {
            for (const PortalSlots::Replacement& replacement : replacements)
                Unlock(replacement.path);
            return false;
        };
        for (const PortalFigureChange& change : changes)
        {
            before.push_back(m_portal.SlotPath(change.slot));
            PortalSlots::Replacement replacement{ change.slot, std::nullopt, {} };
            if (!change.path.empty())
            {
                replacement.path = FigurePath(change.path);
                FigureData data;
                if (!Load(replacement.path, data) || !Lock(replacement.path))
                    return refuse();
                replacement.data = data;
            }
            replacements.push_back(std::move(replacement));
        }
        if (!m_portal.Replace(replacements))
            return refuse();
        for (const std::string& path : before)
            Unlock(path);
        for (const PortalSlots::Replacement& replacement : replacements)
            if (replacement.data && InCollection(replacement.path))
                collection::Touch(replacement.path, m_game);
        Save();
        return true;
    }

    void Session::RemoveAll()
    {
        Unlock();
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            m_portal.Remove(slot);
        Save();
    }

    std::vector<std::string> Session::Figures() const
    {
        std::vector<std::string> figures;
        std::error_code error, status;
        for (std::filesystem::directory_iterator entry(m_collection, error), end; !error && entry != end;
            entry.increment(error))
        {
            std::string extension = datadir::Text(entry->path().extension());
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](char c) { return char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
            if (entry->is_regular_file(status) && (extension == ".sky" || extension == ".bin" || extension == ".dmp"))
                figures.push_back(datadir::Text(entry->path()));
        }
        std::sort(figures.begin(), figures.end());
        return figures;
    }

    void Session::Start(const char* entries, bool lasting)
    {
        m_lasting = lasting;
        if (entries == nullptr)
        {
            if (lasting)
                Restore();
            return;
        }
        m_restoring = true;
        Unlock();
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
            m_portal.Remove(slot);
        const std::string list(entries);
        for (size_t begin = 0; begin < list.size();)
        {
            const size_t end = std::min(list.find(',', begin), list.size());
            if (end > begin)
                Place(list.substr(begin, end - begin));
            begin = end + 1;
        }
        m_restoring = false;
        Save();
    }

    void Session::Restore()
    {
        std::ifstream file(m_state, std::ios::binary);
        m_restoring = true;
        std::string line;
        while (std::getline(file, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const size_t space = line.find(' ');
            uint16_t slot = 0;
            if (space == std::string::npos || !Number(std::string_view(line).substr(0, space), slot) ||
                slot >= EmulatedPortal::SlotCount || line.size() == space + 1 || m_portal.Holds(slot))
                continue;
            PlacePath(FigurePath(line.substr(space + 1)), slot);
        }
        m_restoring = false;
    }

    void Session::Save()
    {
        if (m_restoring || !m_lasting)
            return;
        std::string text;
        for (int slot = 0; slot < EmulatedPortal::SlotCount; ++slot)
        {
            const std::string path = m_portal.SlotPath(slot);
            if (!path.empty())
                text += std::to_string(slot) + " " + path + "\n";
        }
        std::error_code error;
        if (!m_state.parent_path().empty())
            std::filesystem::create_directories(m_state.parent_path(), error);
        if ((error || !SDL_SaveFile(datadir::Text(m_state).c_str(), text.data(), text.size())) && !m_saveFailure)
        {
            m_saveFailure = true;
            fprintf(stderr, "[portal] cannot write %s\n", datadir::Text(m_state).c_str());
        }
    }
}
