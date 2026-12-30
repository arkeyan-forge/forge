#include "host/log.h"
#include "host/runtime_names.h"
#include "host/settings.h"
#include "env.h"
#include "collection/datadir.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#ifdef __ANDROID__
#include "host/android_device.h"
#include <sys/system_properties.h>
#endif
#if defined(__x86_64__) || defined(_M_X64)
#include <cpuid.h>
#endif

#ifndef ARKEYAN_BUILD
#define ARKEYAN_BUILD "unknown"
#endif

namespace
{
    std::string g_path;
    constexpr int StderrFile = 2;
    std::atomic<int64_t> g_mirrored{ -1 }; // bytes of the file the terminal got; -1: no copy

#ifdef _WIN32
    std::wstring Wide(const std::string& text)
    {
        std::wstring wide(text.size() + 1, L'\0');
        int length = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), int(wide.size()));
        wide.resize(length > 0 ? size_t(length - 1) : 0);
        return wide;
    }

    // Shared with readers (the launcher copies the log while the game runs).
    int OpenFile(const std::string& path, bool write)
    {
        int fd = -1;
        int flags = write ? _O_WRONLY | _O_CREAT | _O_TRUNC | _O_BINARY : _O_RDONLY | _O_BINARY;
        _wsopen_s(&fd, Wide(path).c_str(), flags, _SH_DENYNO, _S_IREAD | _S_IWRITE);
        return fd;
    }
#else
    int OpenFile(const std::string& path, bool write)
    {
        return write ? open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644)
                     : open(path.c_str(), O_RDONLY | O_CLOEXEC);
    }
#endif

    // The terminal (or whatever stderr was) gets the lines from the file, so that the file itself is written directly
    // by every print: nothing is lost if the process dies. Raw OS reads: the C runtime's _read stops at the first end
    // of file on Windows.
    void Mirror(int terminal, int file)
    {
#ifdef _WIN32
        HANDLE input = reinterpret_cast<HANDLE>(_get_osfhandle(file)),
               output = reinterpret_cast<HANDLE>(_get_osfhandle(terminal));
#endif
        char buffer[4096];
        while (true)
        {
#ifdef _WIN32
            DWORD size = 0, written = 0;
            if (ReadFile(input, buffer, sizeof(buffer), &size, nullptr) && size > 0)
            {
                WriteFile(output, buffer, size, &written, nullptr);
                g_mirrored += size;
            }
#else
            ssize_t size = read(file, buffer, sizeof(buffer));
            if (size > 0)
            {
                write(terminal, buffer, size_t(size));
                g_mirrored += size;
            }
#endif
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    std::string OsName()
    {
#ifdef _WIN32
        std::string name = "Windows";
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        using RtlGetVersion = LONG(WINAPI*)(OSVERSIONINFOW*);
        if (auto get =
                ntdll != nullptr ? reinterpret_cast<RtlGetVersion>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr)
        {
            OSVERSIONINFOW info{ sizeof(info) };
            if (get(&info) == 0)
                name += " " + std::to_string(info.dwMajorVersion) + "." + std::to_string(info.dwMinorVersion) +
                        " build " + std::to_string(info.dwBuildNumber);
        }
        using WineGetVersion = const char*(CDECL*)();
        if (auto wine = ntdll != nullptr ? reinterpret_cast<WineGetVersion>(GetProcAddress(ntdll, "wine_get_version"))
                                         : nullptr)
            name += std::string(" (Wine ") + wine() + ")";
#if defined(_M_ARM64) || defined(__aarch64__)
        std::string machine = "ARM64";
#else
        std::string machine = "x64";
#endif
        // An x64 build on an Arm PC runs emulated: name the machine under it too.
        using IsWow64Process2 = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
        HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        USHORT process = 0, native = 0;
        if (auto get = kernel != nullptr ? reinterpret_cast<IsWow64Process2>(GetProcAddress(kernel, "IsWow64Process2"))
                                         : nullptr;
            get != nullptr && get(GetCurrentProcess(), &process, &native) && native == IMAGE_FILE_MACHINE_ARM64 &&
            machine != "ARM64")
            machine += " on ARM64";
        return name + ", " + machine;
#else
        std::string name = SDL_GetPlatform();
#ifdef __APPLE__
        char version[64] = {};
        size_t size = sizeof(version);
        if (sysctlbyname("kern.osproductversion", version, &size, nullptr, 0) == 0)
            name += std::string(" ") + version;
#endif
        utsname system{};
        if (uname(&system) == 0)
            name += std::string(" (") + system.sysname + " " + system.release + ", " + system.machine + ")";
        return name;
#endif
    }

    std::string CpuName()
    {
        std::string name;
#if defined(__x86_64__) || defined(_M_X64)
        unsigned int registers[12] = {};
        unsigned int highest = __get_cpuid_max(0x80000000, nullptr);
        for (unsigned int i = 0; i < 3 && highest >= 0x80000004; i++)
            __get_cpuid(
                0x80000002 + i, &registers[i * 4], &registers[i * 4 + 1], &registers[i * 4 + 2], &registers[i * 4 + 3]);
        name.assign(reinterpret_cast<const char*>(registers), sizeof(registers));
        name = name.c_str();
#elif defined(__APPLE__)
        char brand[128] = {};
        size_t size = sizeof(brand);
        if (sysctlbyname("machdep.cpu.brand_string", brand, &size, nullptr, 0) == 0)
            name = brand;
#endif
        size_t begin = name.find_first_not_of(' ');
        return begin == std::string::npos ? "unknown" : name.substr(begin);
    }

#ifdef __ANDROID__
    std::string Property(const char* name)
    {
        char value[PROP_VALUE_MAX] = {};
        return __system_property_get(name, value) > 0 ? value : "";
    }

    void LogDevice()
    {
        const androiddevice::Properties properties{ .manufacturer = Property("ro.product.manufacturer"),
            .model = Property("ro.product.model"),
            .release = Property("ro.build.version.release"),
            .sdk = Property("ro.build.version.sdk"),
            .socManufacturer = Property("ro.soc.manufacturer"),
            .socModel = Property("ro.soc.model"),
            .board = Property("ro.board.platform"),
            .vulkan = Property("ro.hardware.vulkan"),
            .ramMB = SDL_GetSystemRAM() };
        for (const std::string& line : androiddevice::Lines(properties))
            fprintf(stderr, "[device] %s\n", line.c_str());
        if (std::string last = androiddevice::LastExitLine(arkeyanenv::Get("ARKEYAN_LAST_EXIT")); !last.empty())
            fprintf(stderr, "[device] %s\n", last.c_str());
    }
#endif
}

std::string LogPath() { return g_path; }

std::string PreviousLogPath()
{
    if (g_path.empty())
        return {};
    return g_path.size() > 4 && g_path.substr(g_path.size() - 4) == ".log"
               ? g_path.substr(0, g_path.size() - 4) + ".prev.log"
               : g_path + ".prev";
}

void LogInit()
{
    if (const char* chosen = arkeyanenv::Get("ARKEYAN_LOG"))
        g_path = chosen;
    else if (std::filesystem::path folder = datadir::Game(ARKEYAN_GAME_ID); !folder.empty())
    {
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        g_path = datadir::Text(folder / runtime_names::Log);
    }
    if (g_path.empty())
        return;

    std::string previous = g_path.size() > 4 && g_path.substr(g_path.size() - 4) == ".log"
                               ? g_path.substr(0, g_path.size() - 4) + ".prev.log"
                               : g_path + ".prev";
    SDL_PathInfo info;
    if (SDL_GetPathInfo(g_path.c_str(), &info))
        SDL_RenamePath(g_path.c_str(), previous.c_str());

    int file = OpenFile(g_path, true);
    if (file < 0)
    {
        fprintf(stderr, "[log] cannot write %s\n", g_path.c_str());
        g_path.clear();
        return;
    }
    fflush(stderr);
    int terminal = dup(StderrFile);
    int reader = terminal >= 0 ? OpenFile(g_path, false) : -1;
    dup2(file, StderrFile);
#ifdef _WIN32
    SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(StderrFile)));
#endif
    setvbuf(stderr, nullptr, _IONBF, 0);
    if (reader >= 0)
    {
        g_mirrored = 0;
        std::thread(Mirror, terminal, reader).detach();
    }
}

void LogFinish()
{
#ifdef _WIN32
    const int64_t size = _filelengthi64(StderrFile);
#else
    struct stat file{};
    const int64_t size = fstat(StderrFile, &file) == 0 ? int64_t(file.st_size) : 0;
#endif
    for (int i = 0; i < 100 && g_mirrored >= 0 && g_mirrored < size; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

void LogHeader(const RuntimeSettings& settings)
{
    // When the run started, in the computer's local time: a player who pastes several logs can tell them apart.
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    char started[64] = "";
#ifdef _WIN32
    const bool known = localtime_s(&local, &now) == 0;
#else
    const bool known = localtime_r(&now, &local) != nullptr;
#endif
    // strftime leaves the buffer undefined when the text does not fit.
    if (!known || std::strftime(started, sizeof(started), ", started %Y-%m-%d %H:%M:%S (local time)", &local) == 0)
        started[0] = '\0';
    fprintf(stderr, "[log] %s%s\n", g_path.empty() ? "no log file" : g_path.c_str(), started);
    fprintf(stderr, "[version] ArkeyanRuntime %s, build %s\n", ARKEYAN_VERSION, ARKEYAN_BUILD);
    fprintf(stderr, "[system] %s\n", SystemOsName());
    fprintf(stderr, "[system] CPU %s, %d logical cores, AVX %s, AVX2 %s; %d MB RAM\n", SystemCpuName(),
        SDL_GetNumLogicalCPUCores(), SDL_HasAVX() ? "yes" : "no", SDL_HasAVX2() ? "yes" : "no", SDL_GetSystemRAM());
#ifdef __ANDROID__
    LogDevice();
#endif
    fprintf(stderr, "[settings] %s\n", DescribeSettings(settings).c_str());
}

const char* LogBuild() { return ARKEYAN_BUILD; }

const char* SystemOsName()
{
    static const std::string name = OsName();
    return name.c_str();
}

const char* SystemCpuName()
{
    static const std::string name = CpuName();
    return name.c_str();
}
