#include "process.h"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <sys/sysctl.h>
#endif
extern char** environ;
#endif

// Per thread: the compile workers each run their own children.
static thread_local unsigned long g_startError = 0;

unsigned long RunStartError() { return g_startError; }

static int StartFailed(unsigned long error)
{
    g_startError = error;
    return -1;
}

#ifdef _WIN32
namespace
{
    struct OwnedHandle
    {
        HANDLE handle = nullptr;
        explicit OwnedHandle(HANDLE value) : handle(value) {}
        OwnedHandle(const OwnedHandle&) = delete;
        OwnedHandle& operator=(const OwnedHandle&) = delete;
        ~OwnedHandle() { Close(); }
        bool Valid() const { return handle != nullptr && handle != INVALID_HANDLE_VALUE; }
        void Close()
        {
            if (Valid())
                CloseHandle(handle);
            handle = nullptr;
        }
    };
} // namespace

void StopChildrenOnSignal() {}

static std::wstring Widen(const std::string& text)
{
    if (text.empty())
        return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    std::wstring wide(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), wide.data(), size);
    return wide;
}

static std::string Narrow(const std::wstring& wide)
{
    if (wide.empty())
        return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string text(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), int(wide.size()), text.data(), size, nullptr, nullptr);
    return text;
}

// The quoting CommandLineToArgvW and the C runtimes undo.
static void AppendQuoted(std::wstring& line, const std::wstring& arg)
{
    if (!line.empty())
        line += L' ';
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
    {
        line += arg;
        return;
    }
    line += L'"';
    for (size_t i = 0;; i++)
    {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\')
        {
            i++;
            backslashes++;
        }
        if (i == arg.size())
        {
            line.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"')
            line.append(backslashes * 2 + 1, L'\\');
        else
            line.append(backslashes, L'\\');
        line += arg[i];
    }
    line += L'"';
}

int Run(const std::vector<std::string>& args, const RunOptions& options)
{
    g_startError = 0;
    // No modal error box with no one to answer it: a bad program would block CreateProcessW, a child's missing DLL or
    // crash would block the child (they inherit this mode).
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    std::wstring commandLine;
    for (const std::string& arg : args)
        AppendQuoted(commandLine, Widen(arg));

    SECURITY_ATTRIBUTES inherit{ sizeof(inherit), nullptr, TRUE };
    OwnedHandle output(CreateFileW(options.log.empty() ? L"NUL" : options.log.wstring().c_str(), GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!output.Valid())
        return StartFailed(GetLastError());
    OwnedHandle input(
        CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr));
    if (!input.Valid())
        return StartFailed(GetLastError());

    // Only these two handles are inherited: children started at the same time by other threads must not keep this
    // child's log open (it could not be deleted afterwards).
    HANDLE inherited[2] = { input.handle, output.handle };
    SIZE_T attributesSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributesSize);
    std::vector<char> attributes(attributesSize);
    auto* attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(attributeList, 1, 0, &attributesSize))
        return StartFailed(GetLastError());

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.handle;
    startup.StartupInfo.hStdOutput = output.handle;
    startup.StartupInfo.hStdError = output.handle;
    startup.lpAttributeList = attributeList;
    PROCESS_INFORMATION process{};
    std::wstring cwd = options.cwd.empty() ? std::wstring() : options.cwd.wstring();
    // Suspended until it is in its job, so nothing it starts escapes the job.
    BOOL started = UpdateProcThreadAttribute(attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                       sizeof(inherited), nullptr, nullptr) &&
                   CreateProcessW(nullptr, commandLine.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                       cwd.empty() ? nullptr : cwd.c_str(), &startup.StartupInfo, &process);
    DWORD startError = started ? 0 : GetLastError();
    DeleteProcThreadAttributeList(attributeList);
    output.Close();
    input.Close();
    if (!started)
        return StartFailed(startError);
    OwnedHandle child(process.hProcess);
    OwnedHandle thread(process.hThread);

    // The child and every process it starts, in a job of its own (inside the launcher's: nested jobs, Windows 8);
    // closing it at the end ends whatever is left. Without one, a stop ends the child alone.
    OwnedHandle job(CreateJobObjectW(nullptr, nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job.Valid() &&
        !(SetInformationJobObject(job.handle, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
            AssignProcessToJobObject(job.handle, child.handle)))
        job.Close();
    auto kill = [&] { return job.Valid() ? TerminateJobObject(job.handle, 1) : TerminateProcess(child.handle, 1); };
    if (ResumeThread(thread.handle) == DWORD(-1))
    {
        DWORD error = GetLastError();
        kill();
        return StartFailed(error);
    }
    thread.Close();

    auto start = std::chrono::steady_clock::now();
    while (true)
    {
        DWORD waited = WaitForSingleObject(child.handle, 500);
        if (waited == WAIT_OBJECT_0)
        {
            DWORD code = 0;
            if (!GetExitCodeProcess(child.handle, &code))
                return StartFailed(GetLastError());
            return int(code);
        }
        if (waited == WAIT_FAILED)
        {
            DWORD error = GetLastError();
            kill();
            return StartFailed(error);
        }
        bool timedOut = options.timeoutSeconds > 0 &&
                        std::chrono::steady_clock::now() - start > std::chrono::seconds(options.timeoutSeconds);
        bool stop = !timedOut && options.poll && options.poll();
        if (timedOut || stop)
        {
            if (kill()) // a kill that failed is not waited for (the job's close still ends it)
                WaitForSingleObject(child.handle, INFINITE);
            return timedOut ? -2 : -3;
        }
    }
}

void SetEnv(const char* name, const std::string& value)
{
    SetEnvironmentVariableW(Widen(name).c_str(), value.empty() ? nullptr : Widen(value).c_str());
}

std::string GetEnv(const char* name)
{
    wchar_t buffer[32768];
    DWORD size = GetEnvironmentVariableW(Widen(name).c_str(), buffer, 32768);
    return size > 0 && size < 32768 ? Narrow(std::wstring(buffer, size)) : std::string();
}

uint64_t PhysicalMemoryBytes()
{
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    return GlobalMemoryStatusEx(&status) ? status.ullTotalPhys : 0;
}

fs::path ExecutableDirectory()
{
    wchar_t buffer[32768];
    DWORD size = GetModuleFileNameW(nullptr, buffer, 32768);
    return fs::path(std::wstring(buffer, size)).parent_path();
}

std::string ShortPath(const fs::path& path)
{
    wchar_t buffer[32768];
    DWORD size = GetShortPathNameW(path.wstring().c_str(), buffer, 32768);
    return size > 0 && size < 32768 ? Narrow(std::wstring(buffer, size)) : Narrow(path.wstring());
}

fs::path PathFromUtf8(const std::string& text) { return fs::path(Widen(text)); }

std::string Slashes(const fs::path& path)
{
    std::string text = Narrow(path.wstring());
    for (char& c : text)
        if (c == '\\')
            c = '/';
    return text;
}
#else
// The process group of each running child (each leads its own), for the stop signals' handler: lock-free atomics only.
static std::atomic<pid_t> g_groups[256];
static_assert(std::atomic<pid_t>::is_always_lock_free);

static void StopChildrenAndExit(int signal)
{
    for (std::atomic<pid_t>& group : g_groups)
        if (pid_t pid = group.load(); pid > 0)
            kill(-pid, SIGKILL);
    _exit(128 + signal);
}

void StopChildrenOnSignal()
{
    struct sigaction action{};
    action.sa_handler = StopChildrenAndExit;
    sigemptyset(&action.sa_mask);
    for (int signal : { SIGTERM, SIGINT, SIGHUP })
        sigaction(signal, &action, nullptr);
}

namespace
{
    // shortcut: a signal between the child's start and this misses that child (a few microseconds); a full table too.
    struct TrackedGroup
    {
        std::atomic<pid_t>* slot = nullptr;
        explicit TrackedGroup(pid_t pid)
        {
            for (std::atomic<pid_t>& group : g_groups)
                if (pid_t free = 0; group.compare_exchange_strong(free, pid))
                {
                    slot = &group;
                    return;
                }
        }
        TrackedGroup(const TrackedGroup&) = delete;
        TrackedGroup& operator=(const TrackedGroup&) = delete;
        ~TrackedGroup()
        {
            if (slot != nullptr)
                slot->store(0);
        }
    };
} // namespace

// The child leads a process group of its own; returns 0 or the error that kept it from starting.
#if defined(__ANDROID__) && __ANDROID_API__ < 34
// Bionic has the posix_spawn chdir action from Android 14 only: older systems fork. The child calls only
// async-signal-safe functions before exec (other threads may hold locks at the fork); a setup or exec failure comes back
// through the pipe, which the exec closes.
static int Spawn(std::vector<char*>& argv, const std::string& log, const fs::path& cwd, pid_t* pid)
{
    int report[2];
    if (pipe2(report, O_CLOEXEC) != 0)
        return errno;
    const std::string folder = cwd.string();
    *pid = fork();
    if (*pid == 0)
    {
        setpgid(0, 0);
        int in = open("/dev/null", O_RDONLY);
        int out = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (in >= 0 && out >= 0 && dup2(in, 0) >= 0 && dup2(out, 1) >= 0 && dup2(out, 2) >= 0 &&
            (folder.empty() || chdir(folder.c_str()) == 0))
            execve(argv[0], argv.data(), environ);
        int error = errno;
        (void)!write(report[1], &error, sizeof(error));
        _exit(127);
    }
    int error = *pid < 0 ? errno : 0;
    close(report[1]);
    if (*pid > 0)
    {
        ssize_t got = 0;
        while ((got = read(report[0], &error, sizeof(error))) < 0 && errno == EINTR)
        {}
        if (got == ssize_t(sizeof(error)))
            while (waitpid(*pid, nullptr, 0) < 0 && errno == EINTR)
            {}
        else
            error = 0;
    }
    close(report[0]);
    return error;
}
#else
static int Spawn(std::vector<char*>& argv, const std::string& log, const fs::path& cwd, pid_t* pid)
{
    posix_spawn_file_actions_t actions;
    if (int error = posix_spawn_file_actions_init(&actions); error != 0)
        return error;
    posix_spawnattr_t attributes;
    int error = posix_spawnattr_init(&attributes);
    if (error != 0)
    {
        posix_spawn_file_actions_destroy(&actions);
        return error;
    }
    error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP); // group 0: the child's own
    if (error == 0)
        error = posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
    if (error == 0)
        error = posix_spawn_file_actions_addopen(&actions, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (error == 0)
        error = posix_spawn_file_actions_adddup2(&actions, 1, 2);
    if (error == 0 && !cwd.empty())
    {
        // macOS 26 replaced the _np call with the POSIX one; older systems (the kit's minimum) only have the _np one.
#if defined(__APPLE__) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 260000
        error = posix_spawn_file_actions_addchdir(&actions, cwd.c_str());
#else
        error = posix_spawn_file_actions_addchdir_np(&actions, cwd.c_str());
#endif
    }
    if (error == 0)
        error = posix_spawnp(pid, argv[0], &actions, &attributes, argv.data(), environ);
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    return error;
}
#endif

int Run(const std::vector<std::string>& args, const RunOptions& options)
{
    g_startError = 0;
    std::vector<char*> argv;
    for (const std::string& arg : args)
        argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (int error = Spawn(argv, options.log.empty() ? "/dev/null" : options.log.string(), options.cwd, &pid);
        error != 0)
        return StartFailed(error);
    TrackedGroup tracked(pid);

    auto start = std::chrono::steady_clock::now();
    int ticks = 0;
    while (true)
    {
        int status = 0;
        pid_t done = 0;
        while ((done = waitpid(pid, &status, WNOHANG)) < 0 && errno == EINTR)
        {}
        if (done == pid)
            return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        if (done < 0)
        {
            int error = errno;
            kill(-pid, SIGKILL);
            return StartFailed(error);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (++ticks % 25 != 0)
            continue;
        bool timedOut = options.timeoutSeconds > 0 &&
                        std::chrono::steady_clock::now() - start > std::chrono::seconds(options.timeoutSeconds);
        bool stop = !timedOut && options.poll && options.poll();
        if (timedOut || stop)
        {
            kill(-pid, SIGKILL); // its group: what it started too
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            {}
            return timedOut ? -2 : -3;
        }
    }
}

void SetEnv(const char* name, const std::string& value)
{
    if (value.empty())
        unsetenv(name);
    else
        setenv(name, value.c_str(), 1);
}

std::string GetEnv(const char* name)
{
    const char* value = getenv(name);
    return value != nullptr ? value : "";
}

uint64_t PhysicalMemoryBytes()
{
#ifdef __APPLE__
    uint64_t memory = 0;
    size_t size = sizeof(memory);
    return sysctlbyname("hw.memsize", &memory, &size, nullptr, 0) == 0 ? memory : 0;
#else
    return uint64_t(sysconf(_SC_PHYS_PAGES)) * uint64_t(sysconf(_SC_PAGE_SIZE));
#endif
}

fs::path ExecutableDirectory()
{
#ifdef __APPLE__
    char buffer[4096];
    uint32_t size = sizeof(buffer);
    if (_NSGetExecutablePath(buffer, &size) == 0)
        return fs::weakly_canonical(buffer).parent_path();
    return fs::current_path();
#else
    return fs::read_symlink("/proc/self/exe").parent_path();
#endif
}

std::string ShortPath(const fs::path& path) { return path.string(); }

fs::path PathFromUtf8(const std::string& text) { return fs::path(text); }

std::string Slashes(const fs::path& path) { return path.string(); }
#endif

bool LowerPriority()
{
#ifdef _WIN32
    // A child created with no priority class flag inherits a below-normal parent's class.
    return SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS) != 0;
#else
    errno = 0;
    int nice = getpriority(PRIO_PROCESS, 0);
    if (errno == 0 && nice >= 10) // already lower: raising it back is not ours to do
        return true;
    return setpriority(PRIO_PROCESS, 0, 10) == 0;
#endif
}
