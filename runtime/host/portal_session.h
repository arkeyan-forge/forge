#pragma once

#include "host/portal.h"
#include "host/portal_backend.h"
#include "host/portal_copies.h"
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
        // `game`: whose name the locks of its figures carry.
        Session(const std::filesystem::path& folder, std::filesystem::path collection,
            const PortalModel& model = LocalPortalModel({}), std::string game = {});
        // `lasting`: the figures come back from portal.txt and every change is kept there. The seats beside a real portal's
        // toys start empty and last one run.
        void Start(const char* entries, bool lasting = true);
        // A real toy's copy in play is refused a seat. Set before Start.
        void SetCopies(CollectionCopies* copies) { m_copies = copies; }
        int Place(const std::string& entry, int wanted = -1);
        void Remove(int slot);
        // Exact slots together (a swap), all or nothing: false leaves the portal as it was.
        bool Replace(const std::vector<PortalFigureChange>& changes);
        void RemoveAll();
        // The figures on the portal stay locked until then (collection.h, Lock). Not in a destructor: the last session dies
        // with the process, after what the collection keeps.
        void Unlock();
        // The collection's figure dumps (.sky, .bin, .dmp), sorted: what F7 steps through.
        std::vector<std::string> Figures() const;
        std::string SlotPath(int slot) { return m_portal.SlotPath(slot); }
        std::filesystem::path Folder() const { return m_state.parent_path(); }
        EmulatedPortal& Backend() { return m_portal; }

    private:
        void Restore();
        void Save();
        int PlacePath(const std::string& path, int wanted);
        std::string FigurePath(const std::string& entry);
        bool Holds(const std::string& path);
        bool Lock(const std::string& path);
        void Unlock(const std::string& path); // unless a slot still holds it

        std::filesystem::path m_state, m_collection;
        const std::string m_game;
        EmulatedPortal m_portal;
        CollectionCopies* m_copies = nullptr;
        bool m_lasting = true;
        bool m_restoring = false;
        bool m_saveFailure = false;
    };
}
