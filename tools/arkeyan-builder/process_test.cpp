// Run: a stop ends what the child started too, start errors are reported, and (POSIX) a signal during the wait or a
// stop signal sent to the builder. The test runs copies of itself as the children: no other program is needed.
#include "process.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

static int checks = 0, failures = 0;
#define CHECK(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++checks;                                                                                                      \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            ++failures;                                                                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);                                               \
        }                                                                                                              \
    } while (0)

using namespace std::chrono_literals;

// The grandchild: says it is running (its process id in `file`, written whole), then waits to be killed.
static int Sleeper(const fs::path& file)
{
#ifdef _WIN32
    unsigned long id = GetCurrentProcessId();
#else
    unsigned long id = (unsigned long)getpid();
#endif
    std::ofstream(fs::path(file).concat(".part")) << id;
    fs::rename(fs::path(file).concat(".part"), file);
    std::this_thread::sleep_for(60s);
    return 0;
}

// The child: starts the grandchild as a compiler starts its own processes (no group or job of its own), then waits.
static int Starter(const fs::path& self, const fs::path& file)
{
#ifdef _WIN32
    std::wstring line = L"\"" + self.wstring() + L"\" --sleep \"" + file.wstring() + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(
            nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process))
        return 1;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
#else
    std::string selfText = self.string(), fileText = file.string(), flag = "--sleep";
    char* argv[] = { selfText.data(), flag.data(), fileText.data(), nullptr };
    pid_t pid = 0;
    if (posix_spawn(&pid, argv[0], nullptr, nullptr, argv, environ) != 0)
        return 1;
#endif
    std::this_thread::sleep_for(60s);
    return 0;
}

#ifdef _WIN32
static bool EndsWithin(const fs::path& file, DWORD milliseconds)
{
    unsigned long id = 0;
    std::ifstream(file) >> id;
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, DWORD(id));
    if (process == nullptr)
        return id != 0; // already gone
    bool ended = WaitForSingleObject(process, milliseconds) == WAIT_OBJECT_0;
    CloseHandle(process);
    return ended;
}
#else
// Every process started below holds the write end of this pipe: the read end sees its end of file once all of them
// are gone (a zombie, left to a container's init that does not reap, has closed its files already).
static int holders[2] = { -1, -1 };

static void OpenHolders()
{
    if (pipe(holders) != 0)
        perror("pipe");
    fcntl(holders[0], F_SETFD, FD_CLOEXEC);
}

static bool HoldersEndWithin(int milliseconds)
{
    close(holders[1]);
    pollfd wait{ holders[0], POLLIN, 0 };
    char byte = 0;
    bool ended = poll(&wait, 1, milliseconds) == 1 && read(holders[0], &byte, 1) == 0;
    close(holders[0]);
    return ended;
}

static void Nothing(int) {}

static bool AppearsWithin(const fs::path& file, std::chrono::seconds limit)
{
    for (auto end = std::chrono::steady_clock::now() + limit; std::chrono::steady_clock::now() < end;)
    {
        if (fs::exists(file))
            return true;
        std::this_thread::sleep_for(20ms);
    }
    return false;
}
#endif

int main(int argc, char** argv)
{
    if (argc == 3 && std::strcmp(argv[1], "--sleep") == 0)
        return Sleeper(argv[2]);
    if (argc == 4 && std::strcmp(argv[1], "--start") == 0)
        return Starter(argv[2], argv[3]);
    if (argc == 4 && std::strcmp(argv[1], "--exit") == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(argv[3])));
        return std::atoi(argv[2]);
    }
    if (argc == 2 && std::strcmp(argv[1], "--priority") == 0)
    {
#ifdef _WIN32
        printf("%lu\n", (unsigned long)GetPriorityClass(GetCurrentProcess()));
#else
        errno = 0;
        printf("%d\n", getpriority(PRIO_PROCESS, 0));
#endif
        return 0;
    }
#ifndef _WIN32
    if (argc == 4 && std::strcmp(argv[1], "--builder") == 0)
    {
        StopChildrenOnSignal();
        return Run({ argv[2], "--start", argv[2], argv[3] }) == -1 ? 1 : 2;
    }
#endif
    if (argc != 3)
    {
        fprintf(stderr, "usage: ArkeyanBuilderProcessTest <self> <scratch folder>\n");
        return 2;
    }
    const std::string self = argv[1];
    const fs::path scratch = argv[2];
    fs::remove_all(scratch);
    fs::create_directories(scratch);

    // The exit code comes back.
    CHECK(Run({ self, "--exit", "3", "0" }) == 3);
    CHECK(RunStartError() == 0);

    // A stop ends the grandchild too.
    {
        const fs::path file = scratch / "stopped.pid";
#ifndef _WIN32
        OpenHolders();
#endif
        RunOptions options;
        options.poll = [&] { return fs::exists(file); };
        CHECK(Run({ self, "--start", self, file.string() }, options) == -3);
#ifdef _WIN32
        CHECK(EndsWithin(file, 5000));
#else
        CHECK(HoldersEndWithin(5000));
#endif
    }

    // So does a timeout.
    {
        const fs::path file = scratch / "timed-out.pid";
#ifndef _WIN32
        OpenHolders();
#endif
        RunOptions options;
        options.timeoutSeconds = 2;
        CHECK(Run({ self, "--start", self, file.string() }, options) == -2);
#ifdef _WIN32
        CHECK(EndsWithin(file, 5000));
#else
        CHECK(HoldersEndWithin(5000));
#endif
    }

    // Start errors: a missing program, a log in a folder that does not exist, a file that is not a program.
    CHECK(Run({ (scratch / "no-such-program").string() }) == -1);
#ifdef _WIN32
    CHECK(RunStartError() == ERROR_FILE_NOT_FOUND || RunStartError() == ERROR_PATH_NOT_FOUND);
#else
    CHECK(RunStartError() == ENOENT);
#endif
    {
        RunOptions options;
        options.log = scratch / "missing" / "log.txt";
        CHECK(Run({ self, "--exit", "0", "0" }, options) == -1);
#ifdef _WIN32
        CHECK(RunStartError() == ERROR_PATH_NOT_FOUND);
#else
        CHECK(RunStartError() == ENOENT);
#endif
    }
    {
        const fs::path text = scratch / "not-a-program.exe";
        std::ofstream(text) << "text\n";
        CHECK(Run({ text.string() }) == -1);
        CHECK(RunStartError() != 0);
    }
    CHECK(Run({ self, "--exit", "0", "0" }) == 0);
    CHECK(RunStartError() == 0); // cleared by the next start

#ifndef _WIN32
    // Signals during the wait (no SA_RESTART) neither end the wait nor lose the child.
    {
        struct sigaction action{};
        action.sa_handler = Nothing;
        sigemptyset(&action.sa_mask);
        sigaction(SIGALRM, &action, nullptr);
        itimerval every{ { 0, 1000 }, { 0, 1000 } };
        setitimer(ITIMER_REAL, &every, nullptr);
        CHECK(Run({ self, "--exit", "3", "600" }) == 3);
        RunOptions options;
        options.poll = [] { return true; };
        CHECK(Run({ self, "--exit", "0", "5000" }, options) == -3);
        itimerval off{};
        setitimer(ITIMER_REAL, &off, nullptr);
    }

    // SIGTERM to a builder (the launcher's cancel) ends its children's children, and the builder with 128 + 15.
    {
        const fs::path file = scratch / "cancelled.pid";
        OpenHolders();
        std::string fileText = file.string(), selfText = self, flag = "--builder";
        char* builderArgv[] = { selfText.data(), flag.data(), selfText.data(), fileText.data(), nullptr };
        pid_t builder = 0;
        CHECK(posix_spawn(&builder, builderArgv[0], nullptr, nullptr, builderArgv, environ) == 0);
        CHECK(AppearsWithin(file, 10s));
        kill(builder, SIGTERM);
        int status = 0;
        while (waitpid(builder, &status, 0) < 0 && errno == EINTR)
        {}
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 128 + SIGTERM);
        CHECK(HoldersEndWithin(5000));
    }
#endif

    // Last, since it cannot be undone: a lowered builder starts its children lowered too.
    {
        CHECK(LowerPriority());
        RunOptions options;
        options.log = scratch / "priority.txt";
        CHECK(Run({ self, "--priority" }, options) == 0);
        std::string level;
        std::ifstream(options.log) >> level;
#ifdef _WIN32
        CHECK(level == std::to_string(BELOW_NORMAL_PRIORITY_CLASS));
#else
        CHECK(!level.empty() && std::atoi(level.c_str()) >= 10);
#endif
    }

    fs::remove_all(scratch);
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
