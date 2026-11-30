#pragma once

#include "host/portal_backend.h"
#include <filesystem>
#include <string>
#include <string_view>

namespace wii::portal
{
    std::filesystem::path SessionFolder(std::string_view gameId);
    std::filesystem::path CollectionFolder();

    class Session
    {
    public:
        Session(const std::filesystem::path& folder, std::filesystem::path collection);
        void Start(const char* entries);
        int Place(const std::string& entry, int wanted = -1);
        void Remove(int slot);
        std::string SlotPath(int slot) { return m_portal.SlotPath(slot); }
        PortalBackend& Backend() { return m_portal; }

    private:
        void Restore();
        void Save();
        int PlacePath(const std::string& path, int wanted);
        std::string FigurePath(const std::string& entry);

        std::filesystem::path m_state, m_collection;
        EmulatedPortal m_portal;
        bool m_restoring = false;
        bool m_saveFailure = false;
    };
}
