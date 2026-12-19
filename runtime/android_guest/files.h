#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace android
{
    // The host folder that stands for the guest's "/", and a guest file found elsewhere.
    void SetRoot(const std::filesystem::path& folder);
    void MapFile(const std::string& guest, const std::filesystem::path& host);
    // A guest's path without its root. A ".." stops at the root: the path joined to a folder stays inside it.
    std::filesystem::path InsidePath(std::string_view guest);
    std::filesystem::path HostPath(const char* guest);

    // For the looper (ndk.cpp): whether a pipe can be read, and a wait for any of them, or for WakePipes.
    bool PipeHasData(int32_t descriptor);
    void WaitForPipes(std::chrono::milliseconds time);
    void WakePipes();
}
