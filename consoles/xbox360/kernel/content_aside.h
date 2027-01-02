#pragma once

// A save package the game replaces (XamContentCreate with CREATE_ALWAYS or TRUNCATE_EXISTING) is renamed aside, not
// deleted, until the game closes it. A file another program holds makes the rename fail whole, with nothing deleted;
// a game that stops before writing anything of the new package gets the old one back at the next mount.
#include <filesystem>
#include <system_error>

namespace contentaside
{
    // <saves>/.replacing/<type>/<name> for <saves>/<type>/<name>; empty for a folder outside `saves`. The games list
    // the packages of <saves>/<type> only, so an aside one is never shown.
    inline std::filesystem::path AsideOf(const std::filesystem::path& saves, const std::filesystem::path& folder)
    {
        const std::filesystem::path relative = folder.lexically_normal().lexically_relative(saves.lexically_normal());
        if (saves.empty() || relative.empty() || *relative.begin() == ".." || *relative.begin() == ".")
            return {};
        return saves / ".replacing" / relative;
    }

    // Before the replacement. False, with `folder` untouched, when it can't be moved aside.
    inline bool SetAside(const std::filesystem::path& saves, const std::filesystem::path& folder)
    {
        const std::filesystem::path aside = AsideOf(saves, folder);
        if (aside.empty())
            return false;
        std::error_code error;
        std::filesystem::remove_all(aside, error);
        std::filesystem::create_directories(aside.parent_path(), error);
        error.clear();
        std::filesystem::rename(folder, aside, error);
        return !error;
    }

    // At a mount, for a replacement the game never closed: when nothing of the new package was written (its folder is
    // missing or empty) the old one comes back; otherwise the new one stands and the old goes (it is in the backups).
    inline void Recover(const std::filesystem::path& saves, const std::filesystem::path& folder)
    {
        const std::filesystem::path aside = AsideOf(saves, folder);
        std::error_code error;
        if (aside.empty() || !std::filesystem::is_directory(aside, error))
            return;
        const bool exists = std::filesystem::exists(folder, error);
        if (!exists || std::filesystem::is_empty(folder, error))
        {
            std::filesystem::remove(folder, error);
            error.clear();
            std::filesystem::rename(aside, folder, error); // when it fails, the aside copy waits for the next mount
            return;
        }
        std::filesystem::remove_all(aside, error);
    }

    // The game closed the package: its replacement is done.
    inline void Drop(const std::filesystem::path& saves, const std::filesystem::path& folder)
    {
        const std::filesystem::path aside = AsideOf(saves, folder);
        std::error_code error;
        if (!aside.empty())
            std::filesystem::remove_all(aside, error);
    }
}
