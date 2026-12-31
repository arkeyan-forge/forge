#include "save_data.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace ctr
{
    namespace fs = std::filesystem;

    namespace
    {
        std::string GenericText(const fs::path& path)
        {
            const std::u8string text = path.generic_u8string();
            return { text.begin(), text.end() };
        }
    }

    bool SaveData::Load(fs::path saves, fs::path folder)
    {
        std::lock_guard lock(m_lock);
        m_saves = std::move(saves);
        m_folder = std::move(folder);
        m_files.clear();
        m_folders.clear();
        bool read = true;
        std::error_code error;
        for (fs::recursive_directory_iterator it(m_folder, error), end; !error && it != end; it.increment(error))
        {
            const std::string path = GenericText(it->path().lexically_relative(m_folder));
            if (it->is_directory(error))
                m_folders[path] = true;
            else if (it->path().extension() != ".savetmp" && it->file_size(error) <= Most)
            {
                std::string& bytes = m_files[path] = savebackup::ReadFile(it->path());
                if (bytes.size() != it->file_size(error))
                {
                    fprintf(stderr, "[saves] %s could not be read\n", path.c_str());
                    read = false;
                }
            }
        }
        m_saved = m_files;
        return read;
    }

    bool SaveData::HasParent(const std::string& path) const
    {
        const size_t slash = path.rfind('/');
        return slash == std::string::npos || m_folders.contains(path.substr(0, slash));
    }

    bool SaveData::IsFile(const std::string& path) const
    {
        std::lock_guard lock(m_lock);
        return m_files.contains(path);
    }
    bool SaveData::IsFolder(const std::string& path) const
    {
        std::lock_guard lock(m_lock);
        return path.empty() || m_folders.contains(path);
    }
    bool SaveData::Create(const std::string& path, uint64_t size)
    {
        std::lock_guard lock(m_lock);
        if (path.empty() || size > Most || m_files.contains(path) || m_folders.contains(path) || !HasParent(path))
            return false;
        m_files[path].resize(size);
        return true;
    }
    bool SaveData::Remove(const std::string& path)
    {
        std::lock_guard lock(m_lock);
        return m_files.erase(path) != 0;
    }
    bool SaveData::CreateFolder(const std::string& path)
    {
        std::lock_guard lock(m_lock);
        if (path.empty() || m_files.contains(path) || !HasParent(path))
            return false;
        return m_folders.emplace(path, true).second;
    }
    void SaveData::Format()
    {
        std::lock_guard lock(m_lock);
        m_files.clear();
        m_folders.clear();
    }

    std::vector<SaveData::Entry> SaveData::List(const std::string& path) const
    {
        std::lock_guard lock(m_lock);
        const std::string prefix = path.empty() ? path : path + '/';
        std::vector<Entry> entries;
        const auto add = [&](const std::string& name, bool folder, uint64_t size) {
            if (name.size() > prefix.size() && name.starts_with(prefix) &&
                name.find('/', prefix.size()) == std::string::npos)
                entries.push_back({ name.substr(prefix.size()), folder, size });
        };
        for (const auto& [name, unused] : m_folders)
            add(name, true, 0);
        for (const auto& [name, bytes] : m_files)
            add(name, false, bytes.size());
        return entries;
    }

    uint64_t SaveData::Size(const std::string& path) const
    {
        std::lock_guard lock(m_lock);
        const auto file = m_files.find(path);
        return file != m_files.end() ? file->second.size() : 0;
    }
    bool SaveData::Resize(const std::string& path, uint64_t size)
    {
        std::lock_guard lock(m_lock);
        const auto file = m_files.find(path);
        if (file == m_files.end() || size > Most)
            return false;
        file->second.resize(size);
        return true;
    }
    uint32_t SaveData::Read(const std::string& path, uint64_t offset, uint8_t* out, uint32_t size) const
    {
        std::lock_guard lock(m_lock);
        const auto file = m_files.find(path);
        if (file == m_files.end() || offset >= file->second.size())
            return 0;
        size = uint32_t(std::min<uint64_t>(size, file->second.size() - offset));
        memcpy(out, file->second.data() + offset, size);
        return size;
    }
    uint32_t SaveData::Write(const std::string& path, uint64_t offset, const uint8_t* data, uint32_t size)
    {
        std::lock_guard lock(m_lock);
        const auto file = m_files.find(path);
        if (file == m_files.end() || offset > Most || size > Most - offset)
            return 0;
        if (file->second.size() < offset + size)
            file->second.resize(offset + size);
        memcpy(file->second.data() + offset, data, size);
        return size;
    }

    bool SaveData::Commit()
    {
        std::lock_guard lock(m_lock);
        if (m_folder.empty())
            return false;
        bool done = true;
        std::error_code error;
        fs::create_directories(m_folder, error);
        for (const auto& [path, unused] : m_folders)
            fs::create_directories(m_folder / datadir::FromText(path), error);
        for (const auto& [path, bytes] : m_files)
        {
            const auto saved = m_saved.find(path);
            if (saved != m_saved.end() && saved->second == bytes)
                continue;
            const fs::path target = m_folder / datadir::FromText(path), temp = savebackup::CreateTemp(target);
            std::ofstream file(temp, std::ios::binary);
            file.write(bytes.data(), std::streamsize(bytes.size()));
            file.close();
            savebackup::Commit commit;
            if (!temp.empty() && file)
                commit = savebackup::CommitFile(temp, target, m_saves);
            else if (!temp.empty())
                fs::remove(temp, error);
            if (!commit.ok)
            {
                fprintf(stderr, "[saves] %s could not be written: %s\n", path.c_str(), commit.error.c_str());
                done = false;
                continue;
            }
            if (commit.backedUp)
                fprintf(stderr, "[saves] backup %s\n", commit.backupStamp.c_str());
            m_saved[path] = bytes;
        }
        for (auto saved = m_saved.begin(); saved != m_saved.end();)
        {
            const fs::path target = m_folder / datadir::FromText(saved->first);
            // A file the program deleted: kept in the backups first.
            if (m_files.contains(saved->first) || !savebackup::BackupFile(m_saves, target).ok)
            {
                ++saved;
                continue;
            }
            fs::remove(target, error);
            saved = m_saved.erase(saved);
        }
        return done;
    }
}
