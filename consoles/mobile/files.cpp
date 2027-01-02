// bionic's files. The guest's paths live in one host folder, but the few files mapped one by one (the OBB).
#include "files.h"
#include "guest_stdio.h"
#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace android;

namespace
{
    constexpr int NotFound = 2, IoError = 5, BadFile = 9, Exists = 17, InvalidArgument = 22;
    constexpr uint32_t FileSize = 84; // bionic's FILE, of which __sF holds three
    // A new stream with its descriptor in _file, which bionic's fileno macro reads.
    uint32_t NewStream(int32_t descriptor)
    {
        const uint32_t stream = AllocateZeroed(FileSize);
        *Host<int16_t>(stream + 14) = int16_t(descriptor);
        return stream;
    }

    fs::path g_root;
    std::map<std::string, fs::path> g_mapped;

    struct File
    {
        std::mutex mutex;
        FILE* host = nullptr;
        fs::path path; // for fstat
        bool append = false;
        int32_t pushedBack = -1;
        // A pipe instead: both ends share its bytes.
        std::shared_ptr<std::deque<uint8_t>> pipe;
        bool ended = false, failed = false;

        ~File()
        {
            if (host != nullptr)
                fclose(host);
        }
    };
    std::mutex g_mutex;
    std::map<int32_t, std::shared_ptr<File>> g_files; // by descriptor
    std::map<uint32_t, int32_t> g_streams; // a FILE's address to its descriptor
    int32_t g_nextFile = 3;

    std::mutex g_pipeMutex;
    std::condition_variable g_pipeChanged;

    std::shared_ptr<File> Find(int32_t descriptor)
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_files.find(descriptor);
        return it != g_files.end() ? it->second : nullptr;
    }
    std::shared_ptr<File> FindStream(uint32_t stream)
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_streams.find(stream);
        return it != g_streams.end() ? g_files[it->second] : nullptr;
    }
    int32_t Add(std::shared_ptr<File> file)
    {
        std::lock_guard lock(g_mutex);
        g_files[g_nextFile] = std::move(file);
        return g_nextFile++;
    }
    int32_t Fail(int error)
    {
        SetErrno(error);
        return -1;
    }

    FILE* OpenHost(const fs::path& path, const char* mode)
    {
#ifdef _WIN32
        return _wfopen(path.c_str(), fs::path(mode).c_str());
#else
        return fopen(path.c_str(), mode);
#endif
    }
    int64_t Tell(FILE* file)
    {
#ifdef _WIN32
        return _ftelli64(file);
#else
        return ftello(file);
#endif
    }
    bool Seek(FILE* file, int64_t offset, int origin)
    {
#ifdef _WIN32
        return _fseeki64(file, offset, origin) == 0;
#else
        return fseeko(file, off_t(offset), origin) == 0;
#endif
    }

    // Returns -1 and sets errno when there is no such file. `mode` is fopen's.
    int32_t Open(const char* path, std::string mode)
    {
        const fs::path host = HostPath(path);
        std::error_code error;
        if (fs::is_directory(host, error))
            return Fail(21); // EISDIR
        auto file = std::make_shared<File>();
        if (mode.find('b') == std::string::npos)
            mode += 'b';
        file->host = OpenHost(host, mode.c_str());
        file->path = host;
        static const bool trace = getenv("ARKEYAN_ANDROID_FILES") != nullptr;
        if (trace)
            Log("open %s (%s): %s", path, mode.c_str(), file->host != nullptr ? "ok" : "not found");
        if (file->host == nullptr)
            return Fail(NotFound);
        return Add(file);
    }

    // stdout and stderr: what the game prints goes to the log, line by line.
    void Print(std::string_view text)
    {
        thread_local std::string line;
        for (const char c : text)
            if (c == '\n')
            {
                Log("%s", line.c_str());
                line.clear();
            }
            else
                line += c;
    }
    uint32_t WriteStream(uint32_t stream, const void* data, uint32_t size)
    {
        const auto file = FindStream(stream);
        if (file == nullptr)
        {
            Print({ static_cast<const char*>(data), size });
            return size;
        }
        std::lock_guard lock(file->mutex);
        return uint32_t(fwrite(data, 1, size, file->host));
    }

    // struct stat of 32-bit ARM Android.
    struct GuestStat
    {
        uint64_t device;
        uint32_t pad0, shortInode, mode, links, user, group;
        uint64_t special;
        uint32_t pad1, pad2;
        int64_t size;
        uint32_t blockSize, pad3;
        uint64_t blocks;
        uint32_t accessed[2], modified[2], changed[2];
        uint64_t inode;
    };
    static_assert(sizeof(GuestStat) == 104);

    struct Directory
    {
        std::vector<std::pair<std::string, bool>> entries; // a name, and whether it is a folder
        size_t next = 0;
        uint32_t entry = 0; // the guest's struct dirent
    };
    std::map<uint32_t, Directory> g_directories;
}

namespace android
{
    int32_t ReadFileAt(int32_t descriptor, uint64_t offset, uint8_t* to, uint32_t size)
    {
        const auto file = Find(descriptor);
        if (file == nullptr || file->host == nullptr)
            return -1;
        std::lock_guard lock(file->mutex);
        const int64_t kept = Tell(file->host);
        if (!Seek(file->host, int64_t(offset), SEEK_SET))
            return -1;
        const auto count = int32_t(fread(to, 1, size, file->host));
        Seek(file->host, kept, SEEK_SET);
        return count;
    }
    void SetRoot(const std::filesystem::path& folder) { g_root = folder; }
    void MapFile(const std::string& guest, const std::filesystem::path& host) { g_mapped[guest] = host; }

    std::filesystem::path InsidePath(std::string_view guest)
    {
        guest.remove_prefix(std::min(guest.find_first_not_of('/'), guest.size())); // "//" would start a network path
        return fs::path("/" + std::string(guest)).lexically_normal().relative_path();
    }
    std::filesystem::path HostPath(const char* guest)
    {
        const fs::path inside = InsidePath(guest);
        const auto mapped = g_mapped.find("/" + inside.generic_string());
        return mapped != g_mapped.end() ? mapped->second : g_root / inside;
    }

    bool PipeHasData(int32_t descriptor)
    {
        const auto file = Find(descriptor);
        std::lock_guard lock(g_pipeMutex);
        return file != nullptr && file->pipe != nullptr && !file->pipe->empty();
    }
    void WaitForPipes(std::chrono::milliseconds time)
    {
        Blocking blocking;
        std::unique_lock lock(g_pipeMutex);
        g_pipeChanged.wait_for(lock, time);
    }
    void WakePipes()
    {
        std::lock_guard lock(g_pipeMutex);
        g_pipeChanged.notify_all();
    }
}

// ---- Descriptors
ANDROID_IMPORT(open, [](const char* path, uint32_t flags) {
    const bool write = (flags & 3) != 0, create = (flags & 0100) != 0, truncate = (flags & 01000) != 0;
    std::error_code error;
    const bool exists = fs::exists(HostPath(path), error);
    if (!exists && !create)
        return Fail(NotFound);
    if (exists && create && (flags & 0200) != 0)
        return Fail(Exists);
    return Open(path, !write ? "rb" : truncate || !exists ? "w+b" : (flags & 02000) != 0 ? "a+b" : "r+b");
})
ANDROID_IMPORT(close, [](int32_t descriptor) {
    std::lock_guard lock(g_mutex);
    return g_files.erase(descriptor) != 0 ? 0 : -1;
})
ANDROID_IMPORT(pipe, [](int32_t* ends) {
    const auto bytes = std::make_shared<std::deque<uint8_t>>();
    for (int i = 0; i < 2; i++)
    {
        auto file = std::make_shared<File>();
        file->pipe = bytes;
        ends[i] = Add(file);
    }
    return 0;
})
ANDROID_IMPORT(read, [](int32_t descriptor, uint8_t* to, uint32_t size) {
    const auto file = Find(descriptor);
    if (file == nullptr)
        return Fail(BadFile);
    if (file->pipe != nullptr)
    {
        Blocking blocking;
        std::unique_lock lock(g_pipeMutex);
        g_pipeChanged.wait(lock, [&] { return !file->pipe->empty(); });
        const uint32_t count = std::min(size, uint32_t(file->pipe->size()));
        std::copy_n(file->pipe->begin(), count, to);
        file->pipe->erase(file->pipe->begin(), file->pipe->begin() + count);
        return int32_t(count);
    }
    std::lock_guard lock(file->mutex);
    fseek(file->host, 0, SEEK_CUR); // C asks for one between a write and a read
    return int32_t(fread(to, 1, size, file->host));
})
ANDROID_IMPORT(write, [](int32_t descriptor, const uint8_t* from, uint32_t size) {
    if (descriptor == 1 || descriptor == 2)
    {
        Print({ reinterpret_cast<const char*>(from), size });
        return int32_t(size);
    }
    const auto file = Find(descriptor);
    if (file == nullptr)
        return Fail(BadFile);
    if (file->pipe != nullptr)
    {
        std::lock_guard lock(g_pipeMutex);
        file->pipe->insert(file->pipe->end(), from, from + size);
        g_pipeChanged.notify_all();
        return int32_t(size);
    }
    std::lock_guard lock(file->mutex);
    fseek(file->host, 0, SEEK_CUR);
    const size_t written = fwrite(from, 1, size, file->host);
    return fflush(file->host) == 0 && written == size ? int32_t(written) : Fail(IoError);
})
ANDROID_IMPORT(lseek, [](int32_t descriptor, int32_t offset, int origin) {
    const auto file = Find(descriptor);
    if (file == nullptr || file->host == nullptr)
        return Fail(BadFile);
    std::lock_guard lock(file->mutex);
    return Seek(file->host, offset, origin) ? int32_t(Tell(file->host)) : Fail(InvalidArgument);
})
namespace
{
    // pread and pwrite leave the position alone.
    int32_t At(int32_t descriptor, int32_t offset, const std::function<size_t(FILE*)>& body)
    {
        const auto file = Find(descriptor);
        if (file == nullptr || file->host == nullptr)
            return Fail(BadFile);
        std::lock_guard lock(file->mutex);
        const int64_t before = Tell(file->host);
        const int32_t done = Seek(file->host, offset, SEEK_SET) ? int32_t(body(file->host)) : Fail(InvalidArgument);
        Seek(file->host, before, SEEK_SET);
        return done;
    }
}
ANDROID_IMPORT(pread, [](int32_t descriptor, uint8_t* to, uint32_t size, int32_t offset) {
    return At(descriptor, offset, [&](FILE* file) { return fread(to, 1, size, file); });
})
ANDROID_IMPORT(pwrite, [](int32_t descriptor, const uint8_t* from, uint32_t size, int32_t offset) {
    return At(descriptor, offset, [&](FILE* file) { return fwrite(from, 1, size, file); });
})
ANDROID_IMPORT(ftruncate, [](int32_t, int32_t size) {
    Log("ftruncate(%d) is not implemented", size);
    return Fail(InvalidArgument);
})
ANDROID_IMPORT(fcntl, []() { return 0; })
ANDROID_IMPORT(select, []() { return 0; })

// ---- Streams
ANDROID_IMPORT(fopen, [](const char* path, const char* mode) -> uint32_t {
    const int32_t descriptor = Open(path, mode);
    if (descriptor < 0)
        return 0;
    const uint32_t stream = NewStream(descriptor);
    std::lock_guard lock(g_mutex);
    g_streams[stream] = descriptor;
    return stream;
})
ANDROID_IMPORT(fclose, [](uint32_t stream) {
    {
        std::lock_guard lock(g_mutex);
        const auto it = g_streams.find(stream);
        if (it == g_streams.end())
            return -1;
        g_files.erase(it->second);
        g_streams.erase(it);
    }
    Free(stream);
    return 0;
})
ANDROID_IMPORT(fread, [](uint8_t* to, uint32_t size, uint32_t count, uint32_t stream) -> uint32_t {
    const auto file = FindStream(stream);
    if (file == nullptr || size == 0)
        return 0;
    std::lock_guard lock(file->mutex);
    return uint32_t(fread(to, size, count, file->host));
})
ANDROID_IMPORT(fwrite, [](const uint8_t* from, uint32_t size, uint32_t count, uint32_t stream) {
    return size != 0 ? WriteStream(stream, from, size * count) / size : 0;
})
ANDROID_IMPORT(fseek, [](uint32_t stream, int32_t offset, int origin) {
    const auto file = FindStream(stream);
    if (file == nullptr)
        return Fail(BadFile);
    std::lock_guard lock(file->mutex);
    return Seek(file->host, offset, origin) ? 0 : Fail(InvalidArgument);
})
ANDROID_IMPORT(ftell, [](uint32_t stream) {
    const auto file = FindStream(stream);
    if (file == nullptr)
        return Fail(BadFile);
    std::lock_guard lock(file->mutex);
    return int32_t(Tell(file->host));
})
ANDROID_IMPORT(fflush, [](uint32_t stream) {
    if (const auto file = FindStream(stream); file != nullptr)
    {
        std::lock_guard lock(file->mutex);
        return fflush(file->host);
    }
    return 0;
})
ANDROID_IMPORT(setvbuf, []() { return 0; })
ANDROID_IMPORT(fdopen, [](int32_t descriptor, const char*) -> uint32_t {
    if (Find(descriptor) == nullptr)
        return 0;
    const uint32_t stream = NewStream(descriptor);
    std::lock_guard lock(g_mutex);
    g_streams[stream] = descriptor;
    return stream;
})
namespace
{
    int32_t GetCharacter(uint32_t stream)
    {
        const auto file = FindStream(stream);
        if (file == nullptr)
            return -1;
        std::lock_guard lock(file->mutex);
        if (const int32_t pushed = std::exchange(file->pushedBack, -1); pushed >= 0)
            return pushed;
        const int c = fgetc(file->host);
        return c == EOF ? -1 : c;
    }
}
ANDROID_IMPORT(getc, [](uint32_t stream) { return GetCharacter(stream); })
ANDROID_IMPORT(ungetc, [](int32_t c, uint32_t stream) {
    const auto file = FindStream(stream);
    if (file == nullptr || c < 0)
        return -1;
    std::lock_guard lock(file->mutex);
    file->pushedBack = c & 0xFF;
    return c & 0xFF;
})
ANDROID_IMPORT(fgets, [](char* to, int32_t size, uint32_t stream) -> char* {
    int32_t count = 0;
    while (count + 1 < size)
    {
        const int32_t c = GetCharacter(stream);
        if (c < 0)
            break;
        to[count++] = char(c);
        if (c == '\n')
            break;
    }
    if (count == 0 || size <= 0)
        return nullptr;
    to[count] = 0;
    return to;
})
ANDROID_IMPORT(clearerr, [](uint32_t) {})
ANDROID_IMPORT(fputc, [](int32_t c, uint32_t stream) {
    const char byte = char(c);
    return WriteStream(stream, &byte, 1) == 1 ? c & 0xFF : -1;
})
ANDROID_IMPORT(putc, [](int32_t c, uint32_t stream) {
    const char byte = char(c);
    return WriteStream(stream, &byte, 1) == 1 ? c & 0xFF : -1;
})
ANDROID_IMPORT(putchar, [](int32_t c) {
    Print(std::string(1, char(c)));
    return c & 0xFF;
})
ANDROID_IMPORT(fputs, [](const char* text, uint32_t stream) {
    WriteStream(stream, text, uint32_t(strlen(text)));
    return 0;
})
ANDROID_IMPORT(puts, [](const char* text) {
    Print(std::string(text) + "\n");
    return 0;
})
ANDROID_IMPORT(printf, [](const char* format, VarArgs arguments) {
    const std::string text = Format(format, arguments);
    Print(text);
    return int(text.size());
})
ANDROID_IMPORT(vprintf, [](const char* format, uint32_t list) {
    VarArgs arguments(Arguments(Current().ctx), list);
    const std::string text = Format(format, arguments);
    Print(text);
    return int(text.size());
})
ANDROID_IMPORT(fprintf, [](uint32_t stream, const char* format, VarArgs arguments) {
    const std::string text = Format(format, arguments);
    return int(WriteStream(stream, text.data(), uint32_t(text.size())));
})

// ---- The file system
namespace
{
    int32_t StatOf(const fs::path& host, GuestStat* to)
    {
        std::error_code error;
        const fs::file_status status = fs::status(host, error);
        if (!fs::exists(status))
            return Fail(NotFound);
        *to = {};
        const bool folder = fs::is_directory(status);
        to->mode = folder ? 0040770 : 0100660;
        to->links = 1;
        to->size = folder ? 4096 : int64_t(fs::file_size(host, error));
        to->blockSize = 4096;
        to->blocks = uint64_t(to->size + 511) / 512;
        const auto age = fs::file_time_type::clock::now() - fs::last_write_time(host, error);
        const auto written = std::chrono::system_clock::now() - std::chrono::duration_cast<std::chrono::seconds>(age);
        const uint32_t seconds =
            uint32_t(std::chrono::duration_cast<std::chrono::seconds>(written.time_since_epoch()).count());
        to->accessed[0] = to->modified[0] = to->changed[0] = seconds;
        return 0;
    }
}
ANDROID_IMPORT(stat, [](const char* path, GuestStat* to) { return StatOf(HostPath(path), to); })
ANDROID_IMPORT(lstat, [](const char* path, GuestStat* to) { return StatOf(HostPath(path), to); }) // no links here
ANDROID_IMPORT(fstat, [](int32_t descriptor, GuestStat* to) {
    const auto file = Find(descriptor);
    if (file == nullptr || file->host == nullptr)
        return Fail(BadFile);
    std::lock_guard lock(file->mutex);
    fflush(file->host);
    return StatOf(file->path, to);
})
ANDROID_IMPORT(access, [](const char* path, int) {
    std::error_code error;
    return fs::exists(HostPath(path), error) ? 0 : Fail(NotFound);
})
ANDROID_IMPORT(getcwd, [](char* to, uint32_t size) -> char* {
    if (to == nullptr || size < 2)
        return nullptr;
    strcpy(to, "/"); // the game never changes it
    return to;
})
ANDROID_IMPORT(chdir, [](const char*) { return 0; })
ANDROID_IMPORT(readlink, []() { return Fail(InvalidArgument); }) // no links
ANDROID_IMPORT(chmod, []() { return 0; })
ANDROID_IMPORT(utime, []() { return 0; })
ANDROID_IMPORT(fsync, []() { return 0; })
ANDROID_IMPORT(flock, []() { return 0; })
ANDROID_IMPORT(mkdir, [](const char* path) {
    const fs::path host = HostPath(path);
    std::error_code error;
    if (fs::exists(host, error))
        return Fail(Exists);
    return fs::create_directory(host, error) ? 0 : Fail(NotFound);
})
ANDROID_IMPORT(rename, [](const char* from, const char* to) {
    std::error_code error;
    fs::rename(HostPath(from), HostPath(to), error);
    return error ? Fail(NotFound) : 0;
})
namespace
{
    int32_t Remove(const char* path, bool folder)
    {
        const fs::path host = HostPath(path);
        std::error_code error;
        // The game deletes inside the root only, never a file mapped from elsewhere nor the root itself.
        if (host == g_root || fs::is_directory(host, error) != folder ||
            std::any_of(g_mapped.begin(), g_mapped.end(), [&](const auto& m) { return m.second == host; }))
            return Fail(NotFound);
        return fs::remove(host, error) ? 0 : Fail(NotFound);
    }
}
ANDROID_IMPORT(unlink, [](const char* path) { return Remove(path, false); })
ANDROID_IMPORT(rmdir, [](const char* path) { return Remove(path, true); })
ANDROID_IMPORT(opendir, [](const char* path) -> uint32_t {
    std::error_code error;
    fs::directory_iterator it(HostPath(path), error);
    if (error)
    {
        SetErrno(NotFound);
        return 0;
    }
    Directory directory;
    for (; it != fs::directory_iterator(); it.increment(error))
    {
        const std::u8string name = it->path().filename().u8string();
        directory.entries.emplace_back(std::string(name.begin(), name.end()), it->is_directory(error));
    }
    directory.entry = AllocateZeroed(19 + 256 + 5);
    std::lock_guard lock(g_mutex);
    const uint32_t handle = directory.entry;
    g_directories[handle] = std::move(directory);
    return handle;
})
ANDROID_IMPORT(readdir, [](uint32_t handle) -> uint32_t {
    std::lock_guard lock(g_mutex);
    const auto it = g_directories.find(handle);
    if (it == g_directories.end() || it->second.next == it->second.entries.size())
        return 0;
    const auto& [name, folder] = it->second.entries[it->second.next++];
    // struct dirent: inode, offset (8 bytes each), record size, type, name.
    uint8_t* entry = Host<uint8_t>(handle);
    entry[18] = folder ? 4 : 8;
    snprintf(reinterpret_cast<char*>(entry) + 19, 256, "%s", name.c_str());
    return handle;
})
ANDROID_IMPORT(closedir, [](uint32_t handle) {
    std::lock_guard lock(g_mutex);
    if (g_directories.erase(handle) != 0)
        Free(handle);
    return 0;
})
ANDROID_IMPORT(statfs, [](const char*, uint32_t* to) {
    // 4 GB free, whatever the host has: the game only asks whether there is enough.
    memset(to, 0, 88);
    constexpr uint64_t Blocks = 1 << 20;
    to[0] = 0xEF53;
    to[1] = 4096;
    for (int i = 2; i <= 6; i += 2)
        memcpy(to + i, &Blocks, 8);
    to[17] = 255;
    to[18] = 4096;
    return 0;
})
