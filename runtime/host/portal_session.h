#pragma once

#include "host/portal.h"
#include "host/portal_backend.h"
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace localportal
{
    std::filesystem::path SessionFolder(std::string_view gameId);
    std::filesystem::path CollectionFolder();

    class Session
    {
    public:
        Session(const std::filesystem::path& folder, std::filesystem::path collection,
            const PortalModel& model = LocalPortalModel({}));
        void Start(const char* entries);
        int Place(const std::string& entry, int wanted = -1);
        void Remove(int slot);
        // Exact slots together (a swap), all or nothing: false leaves the portal as it was.
        bool Replace(const std::vector<PortalFigureChange>& changes);
        void RemoveAll();
        // The collection's figure dumps (.sky, .bin, .dmp), sorted: what F7 steps through.
        std::vector<std::string> Figures() const;
        std::string SlotPath(int slot) { return m_portal.SlotPath(slot); }
        std::filesystem::path Folder() const { return m_state.parent_path(); }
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
