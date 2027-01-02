#include "wiiu/system/fs.h"
#include "disc/layer.h"
#include "host/collection/datadir.h"
#include "host/collection/save_backup.h"
#include "platform/platform.h"
#include "read_fully.h"
#include "vfs.h"
#include "write_watch.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace wiiu::fs
{
    namespace
    {
        namespace stdfs = std::filesystem;

        constexpr std::string_view ContentRoot = "/vol/content";

        struct HostFile
        {
            PlatformFile file;
            explicit HostFile(const std::string& path) : file(PlatformOpenFile(path.c_str())) {}
            HostFile(const HostFile&) = delete;
            HostFile& operator=(const HostFile&) = delete;
            ~HostFile()
            {
                if (file != InvalidPlatformFile)
                    PlatformCloseFile(file);
            }
        };

        struct File
        {
            std::mutex mutex;
            uint32_t position = 0;
            // A file of the title.
            const DiscFileSystem::Entry* entry = nullptr;
            std::shared_ptr<HostFile> host;
            // A save, whole in memory: a crash in the middle of a write leaves the old one.
            stdfs::path target;
            std::vector<uint8_t> data;
            bool writable = false;
            // A folder's entries.
            bool directory = false;
            std::vector<std::pair<std::string, Stat>> entries;

            uint32_t Size() const { return entry != nullptr ? entry->size : uint32_t(data.size()); }
        };

        // Few enough for macOS's default of 256 open files.
        constexpr size_t KeptHostFiles = 64;

        std::mutex g_mutex; // the tables below; never held during a read
        std::vector<std::shared_ptr<File>> g_files;
        std::unordered_map<const DiscFileSystem::Entry*, std::shared_ptr<HostFile>> g_hostFiles;
        stdfs::path g_saves, g_saveFolder;
        std::atomic<bool> g_writeFailed{ false };

        uint32_t AddFile(std::shared_ptr<File> file)
        {
            std::lock_guard lock(g_mutex);
            size_t slot = 0;
            while (slot < g_files.size() && g_files[slot] != nullptr)
                slot++;
            if (slot == g_files.size())
                g_files.emplace_back();
            g_files[slot] = std::move(file);
            return uint32_t(slot + 1);
        }

        std::shared_ptr<File> Find(uint32_t handle, bool directory = false)
        {
            std::lock_guard lock(g_mutex);
            if (handle - 1 >= g_files.size() || g_files[handle - 1] == nullptr ||
                g_files[handle - 1]->directory != directory)
            {
                fprintf(stderr, "[wiiu] file handle %u is not open\n", handle);
                return nullptr;
            }
            return g_files[handle - 1];
        }

        std::shared_ptr<File> Take(uint32_t handle, bool directory)
        {
            std::shared_ptr<File> file = Find(handle, directory);
            std::lock_guard lock(g_mutex);
            if (file != nullptr)
                g_files[handle - 1] = nullptr;
            return file;
        }

        std::shared_ptr<HostFile> OpenHostFile(const DiscFileSystem::Entry& entry)
        {
            std::lock_guard lock(g_mutex);
            std::shared_ptr<HostFile>& kept = g_hostFiles[&entry];
            if (kept != nullptr)
                return kept;
            auto host = std::make_shared<HostFile>(entry.host);
            if (host->file == InvalidPlatformFile)
            {
                g_hostFiles.erase(&entry);
                return nullptr;
            }
            kept = host;
            if (g_hostFiles.size() > KeptHostFiles)
                std::erase_if(g_hostFiles, [](const auto& item) { return item.second.use_count() == 1; });
            return host;
        }

        // `path` from the title's content folder, as g_disc takes it; nothing when it is not under /vol/content.
        std::optional<std::string> InContent(std::string_view path)
        {
            if (!path.starts_with(ContentRoot) || (path.size() > ContentRoot.size() && path[ContentRoot.size()] != '/'))
                return std::nullopt;
            std::string relative;
            for (char c : path.substr(ContentRoot.size()))
                if (c != '/' || (!relative.empty() && relative.back() != '/'))
                    relative += c;
            return relative;
        }

        // The host's file for a path under /vol/save, empty for any other or one that would leave the folder.
        stdfs::path InSaves(std::string_view path)
        {
            const std::string_view root = std::string_view(SaveRoot).substr(0, strlen(SaveRoot) - 1);
            if (g_saveFolder.empty() || !path.starts_with(root) ||
                (path.size() > root.size() && path[root.size()] != '/'))
                return {};
            path.remove_prefix(root.size());
            stdfs::path host = g_saveFolder;
            while (!path.empty())
            {
                const size_t slash = std::min(path.find('/'), path.size());
                const std::string_view part = path.substr(0, slash);
                path.remove_prefix(std::min(slash + 1, path.size()));
                if (part.empty() || part == ".")
                    continue;
                if (part == ".." || part.find_first_of("\\:") != std::string_view::npos)
                    return {};
                host /= datadir::FromText(part);
            }
            return host;
        }

        bool ReadWhole(const stdfs::path& path, std::vector<uint8_t>& data)
        {
            std::error_code error;
            const uint64_t size = stdfs::file_size(path, error);
            const std::string bytes = error ? std::string() : savebackup::ReadFile(path);
            data.assign(bytes.begin(), bytes.end());
            return !error && bytes.size() == size;
        }

        bool Commit(const File& file)
        {
            const stdfs::path temp = savebackup::CreateTemp(file.target);
            std::string error = "no temporary file";
            if (!temp.empty())
            {
                std::FILE* out =
#ifdef _WIN32
                    _wfopen(temp.c_str(), L"wb");
#else
                    std::fopen(temp.c_str(), "wb");
#endif
                bool written =
                    out != nullptr && std::fwrite(file.data.data(), 1, file.data.size(), out) == file.data.size();
                if (out != nullptr && std::fclose(out) != 0)
                    written = false;
                if (written)
                {
                    const savebackup::Commit commit = savebackup::CommitFile(temp, file.target, g_saves);
                    if (commit.backedUp)
                        fprintf(stderr, "[saves] backup %s\n", commit.backupStamp.c_str());
                    if (commit.ok)
                        return true;
                    error = commit.error;
                }
                else
                {
                    error = "the disk is full or cannot be written";
                    std::error_code ignored;
                    stdfs::remove(temp, ignored);
                }
            }
            fprintf(stderr, "[saves] %s was not written, the previous save is kept: %s\n",
                datadir::Text(file.target.filename()).c_str(), error.c_str());
            return false;
        }

        // A save being written that no host file shows yet.
        std::shared_ptr<File> Writer(const stdfs::path& target)
        {
            std::lock_guard lock(g_mutex);
            for (const auto& file : g_files)
                if (file != nullptr && file->writable && file->target == target)
                    return file;
            return nullptr;
        }

        bool CopySaves(const stdfs::path& from, const stdfs::path& to)
        {
            std::error_code error;
            stdfs::create_directories(to, error);
            for (stdfs::recursive_directory_iterator it(from, error), end; !error && it != end; it.increment(error))
            {
                const stdfs::path target = to / it->path().lexically_relative(from);
                if (it->is_directory(error))
                    stdfs::create_directories(target, error);
                else if (it->path().extension() != ".savetmp" && !savebackup::CopyFileAtomic(it->path(), target))
                    return false;
                if (error)
                    return false;
            }
            return !error;
        }
    }

    bool MountSaves(const stdfs::path& saves, uint32_t version, std::string& error)
    {
        g_saves = saves;
        g_saveFolder.clear();
        g_hostFiles.clear(); // kept by entry: another title's may have the same address
        if (saves.empty())
            return true;
        const stdfs::path folder = saves / ("v" + std::to_string(version));
        std::error_code failed;
        if (!stdfs::exists(folder, failed))
        {
            uint32_t newest = 0;
            stdfs::path from;
            for (stdfs::directory_iterator it(saves, failed), end; !failed && it != end; it.increment(failed))
            {
                const std::string name = datadir::Text(it->path().filename());
                char* last = nullptr;
                const uint32_t found = name[0] == 'v' ? uint32_t(strtoul(name.c_str() + 1, &last, 10)) : 0;
                if (last == nullptr || last == name.c_str() + 1 || *last != 0 || found >= version ||
                    (!from.empty() && found <= newest))
                    continue;
                newest = found;
                from = it->path();
            }
            if (!from.empty())
            {
                // Under another name until it is whole: a copy cut short is started again.
                stdfs::path part = folder;
                part += ".part";
                stdfs::remove_all(part, failed);
                failed.clear();
                if (CopySaves(from, part))
                    stdfs::rename(part, folder, failed);
                if (!stdfs::exists(folder, failed))
                {
                    error = "the saves of version " + std::to_string(newest) + " could not be copied for version " +
                            std::to_string(version);
                    return false;
                }
                fprintf(stderr, "[saves] version %u starts from version %u's saves\n", version, newest);
            }
        }
        failed.clear();
        stdfs::create_directories(folder / "common", failed); // the console makes it when it installs the title
        if (failed)
        {
            error = "the saves folder cannot be made: " + failed.message();
            return false;
        }
        g_saveFolder = folder;
        return true;
    }

    int32_t Open(std::string_view path, std::string_view mode, uint32_t& handle)
    {
        auto file = std::make_shared<File>();
        const bool plus = mode.find('+') != std::string_view::npos;
        const char kind = mode.empty() ? 'r' : mode[0];
        const bool writable = plus || kind != 'r';
        if (const std::optional<std::string> content = InContent(path))
        {
            if (writable)
                return PermissionError;
            file->entry = g_disc.Find(*content);
            if (file->entry == nullptr)
                return NotFound;
            if (file->entry->directory)
                return NotFile;
            if (file->entry->archive == nullptr)
                file->host = OpenHostFile(*file->entry);
            if (file->entry->archive == nullptr && file->host == nullptr)
            {
                fprintf(stderr, "[file] %s cannot be opened: system error %d\n", file->entry->host.c_str(),
                    PlatformLastError());
                return AccessError;
            }
            handle = AddFile(std::move(file));
            return Ok;
        }
        file->target = InSaves(path);
        if (file->target.empty())
            return NotFound;
        std::error_code error;
        if (stdfs::is_directory(file->target, error))
            return NotFile;
        const bool exists = stdfs::exists(file->target, error);
        if (!exists && (kind == 'r' || !stdfs::is_directory(file->target.parent_path(), error)))
            return NotFound;
        if (exists && kind != 'w' && !ReadWhole(file->target, file->data))
        {
            fprintf(stderr, "[saves] %s cannot be read\n", datadir::Text(file->target.filename()).c_str());
            return MediaError;
        }
        file->writable = writable;
        if (kind == 'a')
            file->position = file->Size();
        handle = AddFile(std::move(file));
        return Ok;
    }

    int32_t Close(uint32_t handle)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        // Still in the table while it is written, for WritingSaves.
        const bool written = !file->writable || Commit(*file);
        Take(handle, false);
        if (!written)
            g_writeFailed = true;
        return written ? Ok : StorageFull;
    }

    int32_t Read(uint32_t handle, void* buffer, uint32_t bytes, std::optional<uint32_t> position)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::unique_lock lock(file->mutex, std::defer_lock);
        if (!position || file->entry == nullptr) // reads of the title's files at a position run side by side
            lock.lock();
        const uint32_t at = position.value_or(file->position), size = file->Size();
        bytes = at < size ? std::min(bytes, size - at) : 0;
        if (bytes == 0)
            return 0;
        if (file->entry == nullptr)
            memcpy(buffer, file->data.data() + at, bytes);
        else
        {
            const writewatch::HostWrite writing(buffer, bytes);
            const readfully::Result result = readfully::Read(
                static_cast<uint8_t*>(buffer), bytes, at,
                [&](uint8_t* into, uint32_t count, uint64_t offset) -> int64_t {
                    if (file->host == nullptr)
                        return g_disc.Read(*file->entry, offset, into, count) == count ? int64_t(count) : -1;
                    const auto own = [&](uint8_t* place, uint32_t part, uint64_t from) {
                        return PlatformReadFile(file->host->file, place, part, from);
                    };
                    return file->entry->layered != nullptr ? file->entry->layered->Read(into, count, offset, own)
                                                           : own(into, count, offset);
                },
                PlatformLastError);
            if (result.bytes != bytes)
            {
                static std::atomic<uint32_t> logged{ 0 };
                if (logged++ < 50)
                    fprintf(stderr, "[file] read %s @%u len %u: %u read, system error %d\n", file->entry->name.c_str(),
                        at, bytes, result.bytes, result.error);
                return MediaError;
            }
        }
        if (!position)
            file->position = at + bytes;
        return int32_t(bytes);
    }

    int32_t Write(uint32_t handle, const void* buffer, uint32_t bytes, std::optional<uint32_t> position)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        if (!file->writable)
            return PermissionError;
        const uint32_t at = position.value_or(file->position);
        if (uint64_t(at) + bytes > SaveQuota)
            return StorageFull;
        if (at + bytes > file->data.size())
            file->data.resize(at + bytes);
        if (bytes != 0)
            memcpy(file->data.data() + at, buffer, bytes);
        if (!position)
            file->position = at + bytes;
        return int32_t(bytes);
    }

    int32_t Seek(uint32_t handle, uint32_t position)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        file->position = position;
        return Ok;
    }

    int32_t Tell(uint32_t handle, uint32_t& position)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        position = file->position;
        return Ok;
    }

    int32_t AtEnd(uint32_t handle)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        return file->position >= file->Size() ? End : Ok;
    }

    int32_t Truncate(uint32_t handle)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        if (!file->writable)
            return PermissionError;
        if (file->position > SaveQuota)
            return StorageFull;
        file->data.resize(file->position);
        return Ok;
    }

    int32_t Append(uint32_t handle, uint32_t bytes)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        if (!file->writable)
            return PermissionError;
        if (uint64_t(file->data.size()) + bytes > SaveQuota)
            return StorageFull;
        file->data.resize(file->data.size() + bytes);
        return Ok;
    }

    int32_t StatOpen(uint32_t handle, Stat& stat)
    {
        const std::shared_ptr<File> file = Find(handle);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        stat = { false, file->Size() };
        return Ok;
    }

    int32_t GetStat(std::string_view path, Stat& stat)
    {
        if (const std::optional<std::string> content = InContent(path))
        {
            const DiscFileSystem::Entry* entry = g_disc.Find(*content);
            if (entry == nullptr)
                return NotFound;
            stat = { entry->directory, entry->size };
            return Ok;
        }
        const stdfs::path target = InSaves(path);
        if (target.empty())
            return NotFound;
        if (const std::shared_ptr<File> writer = Writer(target))
        {
            std::lock_guard lock(writer->mutex);
            stat = { false, writer->Size() };
            return Ok;
        }
        std::error_code error;
        if (stdfs::is_directory(target, error))
        {
            stat = { true, 0 };
            return Ok;
        }
        const uint64_t size = stdfs::file_size(target, error);
        if (error)
            return NotFound;
        stat = { false, uint32_t(size) };
        return Ok;
    }

    int32_t OpenDirectory(std::string_view path, uint32_t& handle)
    {
        Stat stat;
        if (const int32_t status = GetStat(path, stat); status != Ok)
            return status;
        if (!stat.directory)
            return NotDirectory;
        auto file = std::make_shared<File>();
        file->directory = true;
        if (const std::optional<std::string> content = InContent(path))
        {
            for (const DiscFileSystem::Entry* child : g_disc.List(*content))
                file->entries.push_back({ child->name, { child->directory, child->size } });
        }
        else
        {
            std::error_code error;
            for (stdfs::directory_iterator it(InSaves(path), error), end; !error && it != end; it.increment(error))
            {
                std::error_code ignored;
                const bool directory = it->is_directory(ignored);
                if (it->path().extension() != ".savetmp")
                    file->entries.push_back({ datadir::Text(it->path().filename()),
                        { directory, directory ? 0 : uint32_t(it->file_size(ignored)) } });
            }
        }
        handle = AddFile(std::move(file));
        return Ok;
    }

    int32_t ReadDirectory(uint32_t handle, std::string& name, Stat& stat)
    {
        const std::shared_ptr<File> file = Find(handle, true);
        if (file == nullptr)
            return AccessError;
        std::lock_guard lock(file->mutex);
        if (file->position >= file->entries.size())
            return End;
        std::tie(name, stat) = file->entries[file->position++];
        return Ok;
    }

    int32_t CloseDirectory(uint32_t handle) { return Take(handle, true) != nullptr ? Ok : AccessError; }

    int32_t MakeDirectory(std::string_view path)
    {
        const stdfs::path target = InSaves(path);
        std::error_code error;
        if (target.empty())
            return PermissionError;
        if (stdfs::exists(target, error))
            return Exists;
        if (!stdfs::is_directory(target.parent_path(), error))
            return NotFound;
        return stdfs::create_directory(target, error) ? Ok : StorageFull;
    }

    int32_t Remove(std::string_view path)
    {
        const stdfs::path target = InSaves(path);
        std::error_code error;
        if (target.empty())
            return PermissionError;
        if (!stdfs::exists(target, error))
            return NotFound;
        if (!stdfs::is_directory(target, error))
        {
            const savebackup::Backup backup = savebackup::BackupFile(g_saves, target);
            if (!backup.ok)
            {
                fprintf(stderr, "[saves] %s is not deleted, it cannot be backed up: %s\n",
                    datadir::Text(target.filename()).c_str(), backup.error.c_str());
                return MediaError;
            }
        }
        return stdfs::remove(target, error) ? Ok : AccessError; // a folder that is not empty stays
    }

    int32_t Rename(std::string_view from, std::string_view to)
    {
        const stdfs::path source = InSaves(from), target = InSaves(to);
        std::error_code error;
        if (source.empty() || target.empty())
            return PermissionError;
        if (!stdfs::exists(source, error) || !stdfs::is_directory(target.parent_path(), error))
            return NotFound;
        if (stdfs::exists(target, error))
            return Exists;
        stdfs::rename(source, target, error);
        return error ? AccessError : Ok;
    }

    int32_t FreeSpace(std::string_view folder, uint64_t& bytes)
    {
        const stdfs::path target = InSaves(folder);
        std::error_code error;
        if (target.empty() || !stdfs::is_directory(target, error))
            return NotFound;
        uint64_t used = 0;
        for (stdfs::recursive_directory_iterator it(target, error), end; !error && it != end; it.increment(error))
            if (it->is_regular_file(error))
                used += it->file_size(error);
        bytes = SaveQuota - std::min<uint64_t>(used, SaveQuota);
        return Ok;
    }

    int32_t Flush() { return g_writeFailed.exchange(false) ? StorageFull : Ok; }

    bool WritingSaves()
    {
        std::lock_guard lock(g_mutex);
        return std::any_of(
            g_files.begin(), g_files.end(), [](const auto& file) { return file != nullptr && file->writable; });
    }
}
