// ExtractZip on archives built here (no network, no game data): stored and deflated entries, directories, and every
// refusal a hostile or damaged archive must get; and the lock two installs take on one compiler cache.
#include "toolchain_fetch.h"
#include "zip_fixture.h"
#include "host/env.h"
#include <miniz.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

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

static std::string Read(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

static std::string Pseudo(size_t size)
{
    std::string text(size, '\0');
    uint32_t state = 12345;
    for (char& c : text)
    {
        state = state * 1664525 + 1013904223;
        c = char(state >> 24);
    }
    return text;
}

// Extracts `zip` into a fresh folder; the result and the error text.
static bool Extract(const fs::path& root, const std::string& zip, const std::string& name, std::string& error)
{
    fs::path archive = root / (name + ".zip"), folder = root / name;
    std::ofstream(archive, std::ios::binary) << zip;
    return ExtractZip(archive, folder, [](uint64_t, uint64_t) { return true; }, error);
}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    fs::path root = fs::absolute(argv[1]);
    fs::remove_all(root);
    fs::create_directories(root);
    std::string error;

    // Entries bigger than the 32 KB inflate window and the 64 KB read block, so the streaming loops wrap.
    std::string text;
    for (int i = 0; text.size() < 300000; ++i)
        text += "line " + std::to_string(i) + " of a compressible file\n";
    std::string noise = Pseudo(200000);
    std::string good = MakeZip({ { "pkg/", "", false }, { "pkg/bin/", "", false }, { "pkg/bin/text.txt", text, true },
        { "pkg/bin/noise.bin", noise, true }, { "pkg/stored.bin", noise, false }, { "pkg/empty", "", false },
        { "pkg\\win.txt", "backslash", false } });
    CHECK(Extract(root, good, "good", error));
    CHECK(error.empty());
    CHECK(Read(root / "good/pkg/bin/text.txt") == text);
    CHECK(Read(root / "good/pkg/bin/noise.bin") == noise);
    CHECK(Read(root / "good/pkg/stored.bin") == noise);
    CHECK(fs::exists(root / "good/pkg/empty") && fs::file_size(root / "good/pkg/empty") == 0);
    CHECK(Read(root / "good/pkg/win.txt") == "backslash");

    // Nothing may land outside the folder.
    for (const char* name : { "../evil", "a/../../evil", "/abs", "C:/evil", "a/../../../evil" })
    {
        CHECK(!Extract(root, MakeZip({ { name, "x", false } }), "slip", error));
        CHECK(!error.empty());
        CHECK(!fs::exists(root / "evil") && !fs::exists(root.parent_path() / "evil"));
    }
    CHECK(!Extract(root, MakeZip({ { "ok", "x", true, true } }), "crc", error));
    CHECK(error.find("ok") != std::string::npos);
    CHECK(!Extract(root, MakeZip({ { "link", "target", false, false, 3, 0120777u << 16 } }), "link", error));
    CHECK(error.find("link") != std::string::npos);
    CHECK(Extract(root, MakeZip({ { "file", "x", false, false, 3, 0100644u << 16 } }), "unixfile", error));
    CHECK(!Extract(root, good.substr(0, good.size() / 2), "cut", error));
    CHECK(!Extract(root, "not a zip archive at all", "junk", error));
    CHECK(!Extract(root, std::string(), "empty", error));
    CHECK(!ExtractZip(root / "missing.zip", root / "missing", [](uint64_t, uint64_t) { return true; }, error));

    // A stop asked after the first file: the extraction ends there, as the install's failure needs.
    {
        fs::path archive = root / "stop.zip";
        std::ofstream(archive, std::ios::binary)
            << MakeZip({ { "one", "1", false, false, 3, 0 }, { "two", "2", false, false, 3, 0 } });
        int calls = 0;
        CHECK(!ExtractZip(archive, root / "stop", [&](uint64_t, uint64_t) { return ++calls < 1; }, error));
        CHECK(error == "stopped");
        CHECK(calls == 1);
        CHECK(!fs::exists(root / "stop/two"));
    }

    // Two installs on one compiler cache: separate opens of one lock file conflict in one process as across two, so the
    // second waits while the first holds it, gets it once released, and gives up when its install stops.
    {
        fs::path file = root / "compiler.lock";
        FileLock first, second;
        int waits = 0;
        CHECK(first.Acquire(file, [] { return false; }));
        CHECK(!second.Acquire(file, [] { return true; }, [&] { ++waits; }));
        CHECK(waits == 0);
        std::atomic<bool> stop{ false }, got{ false };
        std::thread other([&] { got = second.Acquire(file, [&] { return stop.load(); }, [&] { ++waits; }); });
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        CHECK(!got && waits == 1);
        first.Release();
        other.join();
        CHECK(got);
        std::thread stopped([&] { got = first.Acquire(file, [&] { return stop.load(); }); });
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        stop = true;
        stopped.join();
        CHECK(!got);
        second.Release();
        CHECK(first.Acquire(file, [] { return true; }));
        CHECK(!FileLock().Acquire(root / "missing" / "compiler.lock", [] { return false; }));
    }

    // Windows' codes for a program it could not start, as a process exit code; a compile error is not one.
    CHECK(CompilerDidNotStart(-1073741515)); // 0xC0000135, a DLL not found
    CHECK(CompilerDidNotStart(int(0xC0000142u)));
    CHECK(CompilerDidNotStart(int(0xC000007Bu)));
    CHECK(!CompilerDidNotStart(0));
    CHECK(!CompilerDidNotStart(1));
    CHECK(!CompilerDidNotStart(-1));
    CHECK(!CompilerDidNotStart(int(0xC0000005u))); // a crash of the compiler itself

    // The real compiler archive, when given (ARKEYAN_LLVM_ZIP): extracted, with its compiler present.
    if (const char* real = arkeyanenv::Get("ARKEYAN_LLVM_ZIP"))
    {
        CHECK(ExtractZip(real, root / "real", [](uint64_t, uint64_t) { return true; }, error));
        CHECK(fs::exists(root / "real/llvm-mingw-20260922-ucrt-x86_64/bin/x86_64-w64-mingw32-clang++.exe"));
    }

    fs::remove_all(root);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
