// Test helpers that make a real file write fail, so a test can check what the failed write left behind. Tests only:
// the product code has no hook for them.
#pragma once

#include <filesystem>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/resource.h>
#endif

namespace writefaults
{
#if defined(_WIN32)
    // A handle that lets others read and write `file` but not delete or replace it, as an antivirus or a backup tool
    // opens it.
    inline HANDLE Hold(const std::filesystem::path& file)
    {
        return CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
    }

    // Wine lets a held file be replaced (it ignores sharing modes): a held-file test means nothing there.
    inline bool HeldFileRefused(const std::filesystem::path& folder)
    {
        const std::filesystem::path probe = folder / "held-probe", other = folder / "held-probe.new";
        std::filesystem::create_directories(folder);
        for (const auto& file : { probe, other })
            CloseHandle(
                CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        HANDLE held = Hold(probe);
        const bool refused = !MoveFileExW(other.c_str(), probe.c_str(), MOVEFILE_REPLACE_EXISTING);
        CloseHandle(held);
        std::error_code error;
        std::filesystem::remove(probe, error);
        std::filesystem::remove(other, error);
        return refused;
    }
#else
    // A full disk for this process: every write that grows a file fails (EFBIG), as ENOSPC would. False when the limit
    // could not be set or restored.
    template <class Action>
    bool WithFullDisk(Action action)
    {
        rlimit previous{};
        if (getrlimit(RLIMIT_FSIZE, &previous) != 0)
            return false;
        const auto handler = std::signal(SIGXFSZ, SIG_IGN);
        if (handler == SIG_ERR)
            return false;
        rlimit full = previous;
        full.rlim_cur = 0;
        const bool set = setrlimit(RLIMIT_FSIZE, &full) == 0;
        if (set)
            action();
        const bool restored = !set || setrlimit(RLIMIT_FSIZE, &previous) == 0;
        return std::signal(SIGXFSZ, handler) != SIG_ERR && set && restored;
    }
#endif
}
