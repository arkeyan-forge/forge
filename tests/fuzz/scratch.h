#pragma once

// A scratch path for the fuzz targets that read files: one per process (libFuzzer's workers are processes), removed at
// exit.
#include <filesystem>
#include <random>
#include <string>

struct FuzzScratch
{
    std::filesystem::path path;
    explicit FuzzScratch(const char* name)
        : path(std::filesystem::temp_directory_path() /
               (std::string("arkeyan-") + name + "-fuzz-" + std::to_string(std::random_device{}())))
    {}
    ~FuzzScratch()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};
