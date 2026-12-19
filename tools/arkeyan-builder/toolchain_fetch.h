// The Windows compiler fetch without curl.exe and tar.exe: an HTTPS download (WinHTTP) and a .zip extraction (miniz's
// inflate), both inside Arkeyan-Builder. Errors come back as text, never as an exception.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

// Downloads `url` to `file`, following redirects, three attempts 5 seconds apart. `progress` gets the bytes received
// and returns false to stop (no retry, the error is "stopped"). Windows only (WinHTTP); elsewhere it fails at once.
bool HttpDownload(const std::string& url, const std::filesystem::path& file,
    const std::function<bool(uint64_t)>& progress, std::string& error);

// Extracts every file of `archive` below `folder`. Refuses an entry that would land outside it, an encrypted or a
// symbolic-link entry, a Zip64 archive, and a file whose CRC-32 or size is wrong. `progress` gets (bytes, total) after
// each file and returns false to stop (the error is "stopped"). `wanted`, when given, picks the entries by name.
bool ExtractZip(const std::filesystem::path& archive, const std::filesystem::path& folder,
    const std::function<bool(uint64_t, uint64_t)>& progress, std::string& error,
    const std::function<bool(const std::string&)>& wanted = {});

// True for an exit code by which Windows says it could not start the program: a DLL missing (0xC0000135), failing
// to initialise (0xC0000142), or a damaged image (0xC000007B). A compiler that returns one never ran.
bool CompilerDidNotStart(int exitCode);

// An exclusive lock on `file` between processes (LockFileEx on Windows, flock elsewhere): two installs never prepare
// the shared compiler cache at once. The system drops it when the process ends, so a crash never leaves it held.
class FileLock
{
public:
    FileLock() = default;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    ~FileLock() { Release(); }

    // Waits for the lock: true once held. False when `stop` returns true first, or when `file` cannot be opened.
    // `waiting` runs once, when the lock is taken by someone else.
    bool Acquire(const std::filesystem::path& file, const std::function<bool()>& stop,
        const std::function<void()>& waiting = {});
    void Release();

private:
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};
