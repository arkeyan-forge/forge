#pragma once

// The program's save data, as its console keeps it: what the program writes stays in memory until it commits, then
// every file that changed goes to the player's folder, each at once and with a backup of the one before
// (host/collection/save_backup.h).
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace ctr
{
    class SaveData
    {
    public:
        // Reads `folder`, inside the game's saves (whose backups its files go to); an empty or a missing one is a new
        // save. False when one is there and cannot be read: the program would start a new game over it.
        bool Load(std::filesystem::path saves, std::filesystem::path folder);

        // Paths are relative, "/" between their parts ("a/b.bin"); "" is the root.
        bool IsFile(const std::string& path) const;
        bool IsFolder(const std::string& path) const;
        bool Create(const std::string& path, uint64_t size); // false: it is there, its folder is not, or too large
        bool Remove(const std::string& path);
        bool CreateFolder(const std::string& path);
        void Format(); // empty

        struct Entry
        {
            std::string name;
            bool folder;
            uint64_t size;
        };
        std::vector<Entry> List(const std::string& path) const;

        uint64_t Size(const std::string& path) const;
        bool Resize(const std::string& path, uint64_t size);
        uint32_t Read(const std::string& path, uint64_t offset, uint8_t* out, uint32_t size) const;
        uint32_t Write(const std::string& path, uint64_t offset, const uint8_t* data, uint32_t size);

        bool Commit(); // false: a file could not be written, its old version is still there

    private:
        static constexpr uint64_t Most = 0x1000000; // far above a card's; what a damaged size may ask for
        mutable std::mutex m_lock;
        std::filesystem::path m_saves, m_folder;
        std::map<std::string, std::string> m_files, m_saved; // as the program sees them, as they are on the disk
        std::map<std::string, bool> m_folders;

        bool HasParent(const std::string& path) const;
    };
}
