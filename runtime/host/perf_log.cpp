// The performance log's file (docs/runtime/host/gamemenu.md, "Performance log"), on every host with a logs folder; its
// lines are gamemenu_debug.cpp's.
#include "host/collection/datadir.h"
#include "host/env.h"
#include "host/gamemenu.h"
#include "host/report.h"
#include "host/toybox_host.h"
#include <SDL3/SDL_timer.h>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace
{
    std::string g_perfLogName; // the file's name
}

bool gamemenu::SetPerfLog(bool on)
{
    if (std::FILE* stopped = PerfLogStopped())
        fclose(stopped);
    if (!on)
    {
        if (std::FILE* file = SwapPerfLog(nullptr))
            fclose(file);
        fprintf(stderr, "[gamemenu] perf_log = off\n");
        return true;
    }
    if (PerfLogOn())
        return true;
    // The logs folder (ARKEYAN_LAUNCHER_LOG_DIR as for the report), a file per recording: <game>-perf-<date>-<time>.csv.
    fs::path folder = datadir::Logs();
    if (const char* chosen = arkeyanenv::Get("ARKEYAN_LAUNCHER_LOG_DIR"))
        folder = datadir::FromText(chosen);
    std::error_code error;
    fs::create_directories(folder, error);
    std::string name = report::FileName(ToyboxGameId());
    if (size_t at = name.find("-report-"); at != std::string::npos)
        name.replace(at, 8, "-perf-");
    if (size_t dot = name.rfind(".txt"); dot != std::string::npos)
        name.replace(dot, 4, ".csv");
    fs::path path = folder / datadir::FromText(name.c_str());
#if defined(_WIN32)
    std::FILE* file = _wfopen(path.c_str(), L"wb");
#else
    std::FILE* file = fopen(path.c_str(), "wb");
#endif
    if (file == nullptr)
    {
        fprintf(stderr, "[gamemenu] cannot write the performance log %s\n", name.c_str());
        return false;
    }
    if (std::FILE* before = SwapPerfLog(file))
        fclose(before);
    g_perfLogName = name;
    fprintf(stderr, "[gamemenu] perf_log = %s\n", name.c_str());
    return true;
}

bool gamemenu::RecordPerfLogFor(uint64_t seconds)
{
    if (PerfLogOn() || !SetPerfLog(true))
        return false;
    StopPerfLogAt(SDL_GetTicksNS() + seconds * 1'000'000'000ull);
    return true;
}

std::string gamemenu::FinishedPerfLog()
{
    std::FILE* stopped = PerfLogStopped();
    if (stopped == nullptr)
        return {};
    fclose(stopped);
    fprintf(stderr, "[gamemenu] perf_log = off (%s finished)\n", g_perfLogName.c_str());
    return g_perfLogName;
}
