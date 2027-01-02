#include "host/log.h"
#include "host/runtime_names.h"
#include "host/settings.h"
#include "host/env.h"
#include "host/collection/datadir.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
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
    const std::chrono::steady_clock::time_point g_start = std::chrono::steady_clock::now();

    double Seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count(); }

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

    // Raw OS reads and writes: the C runtime's _read stops at the first end of file on Windows.
    int64_t ReadSome(int file, char* buffer, size_t size)
    {
#ifdef _WIN32
        DWORD done = 0;
        return ReadFile(reinterpret_cast<HANDLE>(_get_osfhandle(file)), buffer, DWORD(size), &done, nullptr) ? done : 0;
#else
        return read(file, buffer, size);
#endif
    }

    void WriteAll(int file, const char* data, size_t size)
    {
        while (file >= 0 && size > 0)
        {
#ifdef _WIN32
            DWORD done = 0;
            if (!WriteFile(reinterpret_cast<HANDLE>(_get_osfhandle(file)), data, DWORD(size), &done, nullptr))
                return;
#else
            const ssize_t done = write(file, data, size);
            if (done < 0)
                return;
#endif
            if (done == 0)
                return;
            data += done;
            size -= size_t(done);
        }
    }

    bool IsFile(int fd)
    {
#ifdef _WIN32
        return GetFileType(reinterpret_cast<HANDLE>(_get_osfhandle(fd))) == FILE_TYPE_DISK;
#else
        struct stat file{};
        return fstat(fd, &file) == 0 && S_ISREG(file.st_mode);
#endif
    }

    // The terminal (or whatever stderr was) gets the lines from the file, so that the file itself is written directly
    // by every print: nothing is lost if the process dies.
    struct Copy
    {
        int terminal = -1, clear = -1; // clear: Arkeyan.clear.log, when no launcher keeps the terminal's lines
        int log = -1;
        bool plain = false; // the lines as they are
        std::atomic<int64_t> done{ 0 }; // bytes of the log both have
        std::atomic<bool> finish{ false }, finished{ false };
        std::atomic<bool> taken{ false }; // LogFinish copies the rest itself

        void Write(const std::string& text) const
        {
            if (taken)
                return;
            WriteAll(terminal, text.data(), text.size());
            WriteAll(clear, text.data(), text.size());
        }
    };
    Copy* g_copy; // never freed: its thread runs to the end

    void Mirror(Copy& copy)
    {
        logtext::Clearer clearer(true);
        std::string buffer(16384, '\0');
        while (!copy.taken)
        {
            const bool last = copy.finish; // read before the file: what was printed before it is in the file
            const int64_t size = ReadSome(copy.log, buffer.data(), buffer.size());
            const std::string_view text(buffer.data(), size_t(std::max<int64_t>(size, 0)));
            const std::string out = copy.plain ? std::string(text) : clearer.Feed(text, Seconds());
            if (!out.empty())
                copy.Write(out);
            copy.done += int64_t(text.size());
            if (!text.empty())
                continue;
            if (last)
            {
                if (!copy.plain)
                    copy.Write(clearer.Finish(Seconds()));
                copy.finished = true;
                return;
            }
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
            OSVERSIONINFOW info{};
            info.dwOSVersionInfoSize = sizeof(info);
            if (get(&info) == 0)
            {
                const wchar_t* key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
                wchar_t release[32] = {}; // "24H2"
                DWORD size = sizeof(release), update = 0;
                std::string marketing = info.dwMajorVersion == 10 && info.dwBuildNumber >= 22000 ? " 11"
                                        : info.dwMajorVersion == 10                              ? " 10"
                                                                                                 : "";
                if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"DisplayVersion", RRF_RT_REG_SZ, nullptr, release, &size) ==
                    ERROR_SUCCESS)
                    marketing += " " + std::string(release, release + wcslen(release));
                size = sizeof(update);
                RegGetValueW(HKEY_LOCAL_MACHINE, key, L"UBR", RRF_RT_REG_DWORD, nullptr, &update, &size);
                name += marketing + " (" + std::to_string(info.dwMajorVersion) + "." +
                        std::to_string(info.dwMinorVersion) + " build " + std::to_string(info.dwBuildNumber) +
                        (update != 0 ? "." + std::to_string(update) : "") + ")";
            }
        }
        using WineGetVersion = const char*(CDECL*)();
        if (auto wine = ntdll != nullptr ? reinterpret_cast<WineGetVersion>(GetProcAddress(ntdll, "wine_get_version"))
                                         : nullptr)
        {
            name += std::string(" (Wine ") + wine();
            using WineGetHost = void(CDECL*)(const char**, const char**);
            const char *host = nullptr, *release = nullptr;
            if (auto get = reinterpret_cast<WineGetHost>(GetProcAddress(ntdll, "wine_get_host_version")))
                get(&host, &release);
            if (host != nullptr && release != nullptr)
                name += std::string(" on ") + host + " " + release;
            name += std::getenv("STEAM_COMPAT_DATA_PATH") != nullptr ? ", Proton)" : ")";
        }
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
#if defined(__linux__) && !defined(__ANDROID__)
        std::ifstream release("/etc/os-release");
        for (std::string line; std::getline(release, line);)
            if (line.starts_with("PRETTY_NAME="))
            {
                std::erase(line, '"');
                name += " " + line.substr(12);
            }
#endif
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

    // What the game runs in, where it matters: the desktop's session, a handheld, a sandbox, Rosetta.
    std::string SessionName()
    {
        std::string text;
        auto add = [&text](const std::string& part) {
            if (!part.empty())
                text += (text.empty() ? "" : ", ") + part;
        };
#if defined(__APPLE__)
        int translated = 0;
        size_t size = sizeof(translated);
        if (sysctlbyname("sysctl.proc_translated", &translated, &size, nullptr, 0) == 0 && translated == 1)
            add("Rosetta (an Intel build on an Apple chip)");
        char model[64] = {};
        size = sizeof(model);
        if (sysctlbyname("hw.model", model, &size, nullptr, 0) == 0)
            add(model);
#elif defined(__linux__) && !defined(__ANDROID__)
        auto variable = [](const char* name) {
            const char* value = std::getenv(name); // NOLINT(concurrency-mt-unsafe)
            return std::string(value != nullptr ? value : "");
        };
        std::string session = variable("XDG_SESSION_TYPE");
        if (session.empty())
            session = !variable("WAYLAND_DISPLAY").empty() ? "wayland" : !variable("DISPLAY").empty() ? "x11" : "";
        add(session);
        add(variable("XDG_CURRENT_DESKTOP"));
        std::string product;
        std::getline(std::ifstream("/sys/devices/virtual/dmi/id/product_name") >> std::ws, product);
        add(product == "Jupiter" ? "Steam Deck LCD" : product == "Galileo" ? "Steam Deck OLED" : "");
        if (std::ifstream("/.flatpak-info"))
            add("Flatpak");
        if (!variable("APPIMAGE").empty())
            add("AppImage");
#endif
        // NOLINTNEXTLINE(concurrency-mt-unsafe)
        if (std::getenv("SteamDeck") != nullptr && text.find("Steam Deck") == std::string::npos)
            add("Steam Deck");
        return text;
    }

    int FreeMemoryMB()
    {
#ifdef _WIN32
        MEMORYSTATUSEX memory{};
        memory.dwLength = sizeof(memory);
        return GlobalMemoryStatusEx(&memory) ? int(memory.ullAvailPhys >> 20) : 0;
#elif defined(__linux__)
        std::ifstream file("/proc/meminfo");
        for (std::string line; std::getline(file, line);)
            if (line.starts_with("MemAvailable:"))
                return int(std::strtoll(line.c_str() + 13, nullptr, 10) / 1024);
        return 0;
#else
        return 0;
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

    std::vector<std::string> DeviceLines()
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
        std::vector<std::string> lines = androiddevice::Lines(properties);
        if (std::string last = androiddevice::LastExitLine(arkeyanenv::Get("ARKEYAN_LAST_EXIT")); !last.empty())
            lines.push_back(last);
        return lines;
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

namespace
{
    std::atomic<bool> g_ended{ false };

    void OnExit()
    {
        if (!g_ended)
            LogEnd(logtext::Reason::Error);
    }
}

void LogInit()
{
    const char* chosen = arkeyanenv::Get("ARKEYAN_LOG");
    if (chosen != nullptr)
        g_path = chosen;
    else if (std::filesystem::path folder = datadir::Game(ARKEYAN_GAME_ID); !folder.empty())
    {
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        g_path = datadir::Text(folder / runtime_names::Log);
    }
    if (g_path.empty())
        return;
    std::atexit(OnExit);
    logproblem::g_ending = [](int code) { LogEnd(logtext::Reason::Game, code); };

    std::error_code none; // no log yet
    const std::filesystem::path log = datadir::FromText(g_path), previous = datadir::FromText(PreviousLogPath());
    std::filesystem::remove(runtime_names::ClearLog(previous), none);
    if (std::filesystem::exists(log, none))
    {
        std::filesystem::rename(runtime_names::ClearLog(log), runtime_names::ClearLog(previous), none);
        std::filesystem::rename(log, previous, none);
    }

    int file = OpenFile(g_path, true);
    if (file < 0)
    {
        fprintf(stderr, "[log] cannot write %s\n", g_path.c_str());
        g_path.clear();
        return;
    }
    fflush(stderr);
    int terminal = dup(StderrFile);
    int reader = OpenFile(g_path, false);
    dup2(file, StderrFile);
#ifdef _WIN32
    SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(StderrFile)));
#endif
    setvbuf(stderr, nullptr, _IONBF, 0);
    const bool plain = chosen != nullptr && arkeyanenv::Get("ARKEYAN_LOG_CLEAR") == nullptr;
    const int clear =
        plain || (terminal >= 0 && IsFile(terminal)) ? -1 : OpenFile(datadir::Text(runtime_names::ClearLog(log)), true);
    if (reader >= 0 && (terminal >= 0 || clear >= 0))
    {
        g_copy = new Copy;
        g_copy->terminal = terminal;
        g_copy->clear = clear;
        g_copy->log = reader;
        g_copy->plain = plain;
        std::thread(Mirror, std::ref(*g_copy)).detach();
    }
}

void LogFinish()
{
    if (g_copy == nullptr)
        return;
    g_copy->finish = true;
    for (int i = 0; i < 100 && !g_copy->finished; i++)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (g_copy->finished || g_copy->taken.exchange(true))
        return;
    // Its thread is stuck, as when the crash holds the heap's lock: the rest as it is, without an allocation.
#ifdef _WIN32
    _lseeki64(g_copy->log, g_copy->done, SEEK_SET);
#else
    lseek(g_copy->log, off_t(g_copy->done), SEEK_SET);
#endif
    char buffer[4096];
    for (int64_t size; (size = ReadSome(g_copy->log, buffer, sizeof(buffer))) > 0;)
    {
        WriteAll(g_copy->terminal, buffer, size_t(size));
        WriteAll(g_copy->clear, buffer, size_t(size));
    }
}

void LogEnd(logtext::Reason reason, int code)
{
    if (!g_ended.exchange(true))
    {
        char line[160];
        logtext::EndLine(line, reason, code, Seconds());
        fputs(line, stderr);
    }
    LogFinish();
}

void LogCrashed() { LogEnd(logtext::Reason::Crash); }

void LogHeader(const RuntimeSettings& settings, const LogGame& game)
{
    logtext::Header header;
    header.file = g_path;
    // When the run started, in the computer's local time: a player who pastes several logs can tell them apart.
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    char started[64] = "";
#ifdef _WIN32
    const bool known = localtime_s(&local, &now) == 0;
#else
    const bool known = localtime_r(&now, &local) != nullptr;
#endif
    if (known && std::strftime(started, sizeof(started), "%Y-%m-%d %H:%M:%S", &local) != 0)
        header.started = started;
    header.version = ARKEYAN_VERSION;
    header.build = ARKEYAN_BUILD;
    header.system = SystemOsName();
    header.session = SessionName();
    header.cpu = SystemCpuName();
    header.cores = SDL_GetNumLogicalCPUCores();
    header.avx = SDL_HasAVX();
    header.avx2 = SDL_HasAVX2();
    header.ramMB = SDL_GetSystemRAM();
    header.freeMB = FreeMemoryMB();
#ifdef __ANDROID__
    header.device = DeviceLines();
#endif
    header.game = game.name;
    header.gameVersion = game.version;
    header.console = game.console;
    header.settings = DescribeSettings(settings);
    fprintf(stderr, "%s", logtext::HeaderLines(header).c_str());
}

void LogGameFile(const std::string& edition, const std::filesystem::path& file)
{
    std::error_code error;
    const std::string type = datadir::Text(file.extension());
    fprintf(stderr, "[game] %s%s%s\n", edition.c_str(), edition.empty() ? "" : ", ",
        std::filesystem::is_directory(file, error) ? "from a folder"
        : type.empty()                             ? "from a file"
                                                   : ("from a " + type + " file").c_str());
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
