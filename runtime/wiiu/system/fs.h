#pragma once

// The game's file system without the guest: /vol/content is g_disc's files (read-only), /vol/save a folder of the host.
// Any thread.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace wiiu::fs
{
    // FSStatus.
    enum Status : int32_t
    {
        Ok = 0,
        End = -2,
        Exists = -5,
        NotFound = -6,
        NotFile = -7,
        NotDirectory = -8,
        AccessError = -9,
        PermissionError = -10,
        StorageFull = -12,
        MediaError = -17,
    };

    constexpr const char* SaveRoot = "/vol/save/";
    constexpr uint32_t SaveQuota = 0x2500000; // the largest account_save_size of the games' meta.xml, Imaginators'

    struct Stat
    {
        bool directory = false;
        uint32_t size = 0;
    };

    // /vol/save is `saves`/v<version>: a game's version refuses the saves of a later one and offers to delete them, so
    // each version keeps its own. A version's first run starts from a copy of the newest earlier version's saves. Empty
    // `saves`: /vol/save does not exist. False when the folder cannot be made or copied.
    bool MountSaves(const std::filesystem::path& saves, uint32_t version, std::string& error);

    // Paths are the console's ("/vol/content/archives/a.pak"), content in any case. A status, 0 or more on success.
    // `mode`: "r", "w", "a", with "+". A save is written when its file is closed, whole, the old one kept until then.
    int32_t Open(std::string_view path, std::string_view mode, uint32_t& handle);
    int32_t Close(uint32_t handle);
    // The bytes read or written at `position`, or at the cursor, which moves then.
    int32_t Read(uint32_t handle, void* buffer, uint32_t bytes, std::optional<uint32_t> position = {});
    int32_t Write(uint32_t handle, const void* buffer, uint32_t bytes, std::optional<uint32_t> position = {});
    int32_t Seek(uint32_t handle, uint32_t position);
    int32_t Tell(uint32_t handle, uint32_t& position);
    int32_t AtEnd(uint32_t handle); // End, else Ok
    int32_t Truncate(uint32_t handle); // at the cursor
    int32_t Append(uint32_t handle, uint32_t bytes); // zeros at the end; the cursor stays
    int32_t StatOpen(uint32_t handle, Stat& stat);

    int32_t GetStat(std::string_view path, Stat& stat);
    int32_t OpenDirectory(std::string_view path, uint32_t& handle);
    int32_t ReadDirectory(uint32_t handle, std::string& name, Stat& stat); // End after the last entry
    int32_t CloseDirectory(uint32_t handle);
    int32_t MakeDirectory(std::string_view path);
    int32_t Remove(std::string_view path); // a save is kept in the backups
    int32_t Rename(std::string_view from, std::string_view to);
    int32_t FreeSpace(std::string_view folder, uint64_t& bytes);

    // StorageFull once after a save could not be written (the game reads the result here, not Close's).
    int32_t Flush();
    bool WritingSaves();
}
