#include "wiiu/system/system.h"
#include "disc/wiiu_title.h"
#include "host/collection/save_backup.h"
#include "host/profiles.h"
#include "platform/platform.h"
#include "wiiu/guest.h"
#include "wiiu/system/fs.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

WIIU_EXPORT(FSOpenFile);
WIIU_EXPORT(FSReadFileWithPos);
WIIU_EXPORT(FSReadFileWithPosAsync);
WIIU_EXPORT(FSWriteFileWithPosAsync);
WIIU_EXPORT(FSReadDir);
WIIU_EXPORT(FSOpenDir);
WIIU_EXPORT(SAVEInitSaveDir);
WIIU_EXPORT(SAVEOpenFile);
WIIU_EXPORT(FSWriteFile);
WIIU_EXPORT(FSCloseFile);
WIIU_EXPORT(SAVEGetStat);
WIIU_EXPORT(inet_aton);
WIIU_EXPORT(MICInit);
WIIU_EXPORT(MICOpen);
WIIU_EXPORT(MICGetStatus);
WIIU_EXPORT(MICGetState);
WIIU_EXPORT(MICSetDataConsumed);
WIIU_EXPORT(SYSLaunchSettings);

// The players, which the account calls read (kernel/xam_user.cpp): none here.
const std::array<profiles::Profile, 2>& profiles::Current()
{
    static const std::array<Profile, 2> none{};
    return none;
}

namespace
{
    namespace stdfs = std::filesystem;
    namespace fs = wiiu::fs;
    int g_failures = 0;

    void Check(bool condition, int line)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL line %d\n", line);
            ++g_failures;
        }
    }
#define CHECK(condition) Check((condition), __LINE__)

    void Put(const stdfs::path& path, const std::string& text)
    {
        stdfs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    void PutTitle(const stdfs::path& folder, const char* id, const char* version)
    {
        Put(folder / "code/app.xml", std::string("<app><title_id type=\"hexBinary\" length=\"8\">") + id +
                                         "</title_id><title_version type=\"hexBinary\" length=\"2\">" + version +
                                         "</title_version></app>");
        Put(folder / "meta/meta.xml", "<menu><region type=\"hexBinary\" length=\"4\">00000002</region></menu>");
    }

    std::string ReadAll(const std::string& path)
    {
        uint32_t handle = 0;
        if (fs::Open(path, "r", handle) != fs::Ok)
            return "(none)";
        std::string text(64, 0);
        const int32_t read = fs::Read(handle, text.data(), 64);
        text.resize(size_t(std::max(read, 0)));
        CHECK(fs::Close(handle) == fs::Ok);
        return text;
    }

    int32_t WriteAll(const std::string& path, const std::string& text)
    {
        uint32_t handle = 0;
        if (const int32_t status = fs::Open(path, "w", handle); status != fs::Ok)
            return status;
        CHECK(fs::Write(handle, text.data(), uint32_t(text.size())) == int32_t(text.size()));
        CHECK(wiiu::system::WritingSaves());
        return fs::Close(handle);
    }

    void Files(bool updated)
    {
        CHECK(ReadAll("/vol/content/archives/main.pak") == (updated ? "0123456789updated" : "0123456789"));
        CHECK(ReadAll("/vol/content/ARCHIVES//Main.PAK") == ReadAll("/vol/content/archives/main.pak"));
        CHECK(ReadAll("/vol/content/readme.txt") == "base");
        CHECK(ReadAll("/vol/content/archives/update.pak") == (updated ? "new" : "(none)"));
        uint32_t handle = 0;
        CHECK(fs::Open("/vol/content/none.pak", "r", handle) == fs::NotFound);
        CHECK(fs::Open("/vol/content/archives", "r", handle) == fs::NotFile);
        CHECK(fs::Open("/vol/content/readme.txt", "r+", handle) == fs::PermissionError);
        CHECK(fs::Open("/vol/contents/readme.txt", "r", handle) == fs::NotFound);
        CHECK(fs::Open("/vol/shared/FFLResHigh.dat", "r", handle) == fs::NotFound);

        CHECK(fs::Open("/vol/content/archives/main.pak", "r", handle) == fs::Ok);
        char text[16] = {};
        uint32_t position = 0;
        CHECK(fs::Read(handle, text, 4) == 4 && std::string(text, 4) == "0123");
        CHECK(fs::Read(handle, text, 2, 8) == 2 && std::string(text, 2) == "89");
        CHECK(fs::Tell(handle, position) == fs::Ok && position == 4); // a read at a position leaves the cursor
        CHECK(fs::Seek(handle, 9) == fs::Ok && fs::AtEnd(handle) == fs::Ok);
        CHECK(fs::Read(handle, text, 16) == (updated ? 8 : 1) && fs::AtEnd(handle) == fs::End);
        CHECK(fs::Read(handle, text, 16) == 0);
        CHECK(fs::Read(handle, text, 16, 1000) == 0);
        CHECK(fs::Write(handle, text, 1) == fs::PermissionError);
        CHECK(fs::Close(handle) == fs::Ok);
        CHECK(fs::Close(handle) == fs::AccessError);

        // Several threads on one file.
        CHECK(fs::Open("/vol/content/archives/main.pak", "r", handle) == fs::Ok);
        std::atomic<int> wrong{ 0 };
        std::vector<std::thread> threads;
        for (uint32_t t = 0; t < 4; t++)
            threads.emplace_back([&, t] {
                for (uint32_t i = 0; i < 500; i++)
                {
                    char c = 0;
                    if (fs::Read(handle, &c, 1, (i + t) % 10) != 1 || c != char('0' + (i + t) % 10))
                        wrong++;
                }
            });
        for (std::thread& thread : threads)
            thread.join();
        CHECK(wrong == 0);
        CHECK(fs::Close(handle) == fs::Ok);

        uint32_t names = 0;
        std::string name;
        fs::Stat stat;
        CHECK(fs::OpenDirectory("/vol/content/readme.txt", handle) == fs::NotDirectory);
        CHECK(fs::OpenDirectory("/vol/content/archives/", handle) == fs::Ok);
        while (fs::ReadDirectory(handle, name, stat) == fs::Ok)
            names++;
        CHECK(names == (updated ? 2u : 1u));
        CHECK(fs::ReadDirectory(handle, name, stat) == fs::End && fs::CloseDirectory(handle) == fs::Ok);
    }

    void Saves()
    {
        const std::string slot = "/vol/save/80000001/";
        CHECK(WriteAll(slot + "a.sav", "one") == fs::NotFound); // before the slot's folder is made
        CHECK(fs::MakeDirectory("/vol/save/80000001") == fs::Ok);
        CHECK(fs::MakeDirectory("/vol/save/80000001") == fs::Exists);
        CHECK(WriteAll(slot + "a.sav", "one") == fs::Ok && ReadAll(slot + "a.sav") == "one");
        CHECK(WriteAll(slot + "../../../a.sav", "one") == fs::NotFound);

        // Nothing changes until the file is closed.
        uint32_t handle = 0;
        fs::Stat stat;
        CHECK(fs::Open(slot + "a.sav", "w", handle) == fs::Ok);
        CHECK(fs::Write(handle, "second", 6) == 6 && fs::Write(handle, "S", 1, 0) == 1);
        CHECK(ReadAll(slot + "a.sav") == "one");
        CHECK(fs::GetStat(slot + "a.sav", stat) == fs::Ok && stat.size == 6);
        PPCContext ctx{};
        wiiu_export_SYSLaunchSettings(ctx, g_memory.base); // the console closes the game for its settings
        CHECK(!wiiu::system::Exiting());
        CHECK(fs::Close(handle) == fs::Ok && wiiu::system::Exiting());
        CHECK(ReadAll(slot + "a.sav") == "Second");

        CHECK(fs::Open(slot + "a.sav", "r+", handle) == fs::Ok);
        CHECK(fs::Seek(handle, 3) == fs::Ok && fs::Truncate(handle) == fs::Ok);
        CHECK(fs::StatOpen(handle, stat) == fs::Ok && stat.size == 3);
        CHECK(fs::Write(handle, "x", 1, fs::SaveQuota) == fs::StorageFull);
        CHECK(fs::Close(handle) == fs::Ok && ReadAll(slot + "a.sav") == "Sec");

        // A longer file: zeros at its end, the cursor where it was.
        uint32_t cursor = 0;
        CHECK(WriteAll(slot + "d.sav", "one") == fs::Ok && fs::Open(slot + "d.sav", "r+", handle) == fs::Ok);
        CHECK(fs::Seek(handle, 1) == fs::Ok && fs::Append(handle, 2) == fs::Ok);
        CHECK(fs::Tell(handle, cursor) == fs::Ok && cursor == 1);
        CHECK(fs::Append(handle, fs::SaveQuota - 4) == fs::StorageFull);
        CHECK(fs::Close(handle) == fs::Ok && ReadAll(slot + "d.sav") == std::string("one\0\0", 5));
        CHECK(fs::Remove(slot + "d.sav") == fs::Ok);

        CHECK(WriteAll(slot + "b.sav", "b") == fs::Ok);
        CHECK(fs::Rename(slot + "a.sav", slot + "b.sav") == fs::Exists);
        CHECK(fs::Rename(slot + "a.sav", slot + "c.sav") == fs::Ok);
        CHECK(fs::GetStat(slot + "a.sav", stat) == fs::NotFound && ReadAll(slot + "c.sav") == "Sec");
        CHECK(fs::Remove(slot + "b.sav") == fs::Ok && fs::Remove(slot + "b.sav") == fs::NotFound);
        CHECK(fs::Remove("/vol/content/readme.txt") == fs::PermissionError);
        uint64_t space = 0;
        CHECK(fs::FreeSpace("/vol/save/80000001", space) == fs::Ok && space == fs::SaveQuota - 3);
        CHECK(fs::Flush() == fs::Ok);
    }

    // The console's calls: the arguments' order, the ninth on the stack, big-endian answers.
    std::mutex g_answerLock;
    std::condition_variable g_answered;
    std::vector<std::vector<uint32_t>> g_answers; // the function, then its arguments

    void Calls()
    {
        g_memory.Reserve();
        uint8_t* base = g_memory.base;
        constexpr uint32_t Path = 0x11000, Mode = 0x11100, Out = 0x11200, Buffer = 0x12000, Stack = 0x18000;
        // NOLINTNEXTLINE(clang-analyzer-security.insecureAPI.strcpy)
        auto text = [&](uint32_t at, const char* value) { strcpy(reinterpret_cast<char*>(base + at), value); };
        auto call = [&](auto function, std::initializer_list<uint32_t> arguments) {
            PPCContext ctx{};
            ctx.r1.u32 = Stack;
            PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9,
                &ctx.r10 };
            uint32_t i = 0;
            for (const uint32_t argument : arguments)
            {
                if (i < 8)
                    registers[i]->u64 = argument;
                else
                    g_memory.Write<uint32_t>(Stack + 8 + (i - 8) * 4, argument);
                i++;
            }
            function(ctx, base);
            return int32_t(ctx.r3.u32);
        };
        text(Path, "/vol/content/archives/main.pak");
        text(Mode, "r");
        CHECK(call(wiiu_export_FSOpenFile, { 0, 0, Path, Mode, Out, ~0u }) == 0);
        const uint32_t handle = g_memory.Read<uint32_t>(Out);
        CHECK(call(wiiu_export_FSReadFileWithPos, { 0, 0, Buffer, 3, 2, 1, handle, 0, ~0u }) == 2);
        CHECK(std::string(reinterpret_cast<char*>(base + Buffer), 6) == "123456");
        CHECK(call(wiiu_export_FSReadFileWithPos, { 0, 0, Buffer, 16, 1, 9, handle, 0, ~0u }) ==
              0); // not a whole element
        CHECK(call(wiiu_export_FSCloseFile, { 0, 0, handle, 0 }) == 0);

        text(Path, "/vol/content/archives");
        CHECK(call(wiiu_export_FSOpenDir, { 0, 0, Path, Out, ~0u }) == 0);
        CHECK(call(wiiu_export_FSReadDir, { 0, 0, g_memory.Read<uint32_t>(Out), Buffer, ~0u }) == 0);
        CHECK(std::string(reinterpret_cast<char*>(base + Buffer + 0x64)) == "Main.pak");
        CHECK(g_memory.Read<uint32_t>(Buffer) == 0 && g_memory.Read<uint32_t>(Buffer + 0x10) == 10);

        CHECK(call(wiiu_export_SAVEInitSaveDir, { 1 }) == 0 && call(wiiu_export_SAVEInitSaveDir, { 1 }) == 0);
        text(Path, "call.sav");
        text(Mode, "w");
        CHECK(call(wiiu_export_SAVEOpenFile, { 0, 0, 1, Path, Mode, Out, ~0u }) == 0);
        CHECK(call(wiiu_export_FSWriteFile, { 0, 0, Buffer, 5, 1, g_memory.Read<uint32_t>(Out), 0, ~0u }) == 1);
        CHECK(call(wiiu_export_FSCloseFile, { 0, 0, g_memory.Read<uint32_t>(Out), 0 }) == 0);
        CHECK(call(wiiu_export_SAVEGetStat, { 0, 0, 1, Path, Buffer, ~0u }) == 0);

        // A recording starts, as the sound library does it, and has one silent sample for ever (a start that fails leaks).
        CHECK(call(wiiu_export_MICInit, { 0, 0, Buffer, Out }) == 0 && g_memory.Read<uint32_t>(Out) == 0);
        CHECK(call(wiiu_export_MICOpen, { 0 }) == 0);
        for (int i = 0; i < 2; i++)
        {
            CHECK(call(wiiu_export_MICGetStatus, { 0, Out }) == 0);
            CHECK(g_memory.Read<uint32_t>(Out + 4) == 1 && g_memory.Read<uint32_t>(Out + 8) == 0);
            CHECK(call(wiiu_export_MICGetState, { 0, 3, Out }) == 0);
            CHECK(call(wiiu_export_MICSetDataConsumed, { 0, 1 }) == 0);
        }
        CHECK(g_memory.Read<uint32_t>(Buffer + 0x10) == 5);
        CHECK(call(wiiu_export_SAVEGetStat, { 0, 0, 0xFF, Path, Buffer, ~0u }) == fs::NotFound);

        // Asynchronous: the answers come in the order asked, each to its own context; an error is an answer too.
        constexpr uint32_t Answer = 0x13000, Function = 0x1234;
        text(Path, "/vol/save/80000001/call.sav");
        text(Mode, "r+");
        CHECK(call(wiiu_export_FSOpenFile, { 0, 0, Path, Mode, Out, ~0u }) == 0);
        const uint32_t save = g_memory.Read<uint32_t>(Out);
        text(Buffer, "abcde");
        const auto ask = [&](auto function, uint32_t buffer, uint32_t size, uint32_t position, uint32_t file,
                             uint32_t n) {
            g_memory.Write<uint32_t>(Answer, Function);
            g_memory.Write<uint32_t>(Answer + 4, n);
            return call(function, { 1, 2, buffer, size, 1, position, file, 0, 0, Answer });
        };
        CHECK(ask(wiiu_export_FSWriteFileWithPosAsync, Buffer, 5, 0, save, 10) == 0);
        CHECK(ask(wiiu_export_FSReadFileWithPosAsync, Buffer + 0x100, 3, 1, save, 11) == 0);
        CHECK(ask(wiiu_export_FSReadFileWithPosAsync, Buffer, 3, 0, 9999, 12) == 0);
        {
            std::unique_lock lock(g_answerLock);
            CHECK(g_answered.wait_for(lock, std::chrono::seconds(20), [] { return g_answers.size() == 3; }));
            CHECK((g_answers == std::vector<std::vector<uint32_t>>{ { Function, 1, 2, 1, 10 },
                                    { Function, 1, 2, 1, 11 }, { Function, 1, 2, uint32_t(fs::AccessError), 12 } }));
        }
        CHECK(std::string(reinterpret_cast<char*>(base + Buffer + 0x100), 3) == "bcd");
        CHECK(call(wiiu_export_FSCloseFile, { 0, 0, save, 0 }) == 0);
        g_memory.Write<uint32_t>(Answer, 0); // no function to answer to
        CHECK(call(wiiu_export_FSReadFileWithPosAsync, { 1, 2, Buffer, 1, 1, 0, 1, 0, 0, Answer }) < 0);

        text(Path, "192.168.1.20");
        CHECK(call(wiiu_export_inet_aton, { Path, Out }) == 1 && g_memory.Read<uint32_t>(Out) == 0xC0A80114);
        text(Path, "host.example");
        CHECK(call(wiiu_export_inet_aton, { Path, Out }) == 0);
    }
}

namespace wiiu
{
    uint32_t CurrentCore() { return 1; }
    void StartGuestThread(const char*, uint32_t, uint32_t, void (*body)(PPCContext&, uint8_t*))
    {
        std::thread([body] { body(*std::make_unique<PPCContext>(), g_memory.base); }).detach();
    }
    uint32_t CallGuest(PPCContext&, uint8_t*, uint32_t function, std::initializer_list<uint32_t> arguments)
    {
        std::vector<uint32_t> answer{ function };
        answer.insert(answer.end(), arguments);
        std::lock_guard lock(g_answerLock);
        g_answers.push_back(answer);
        g_answered.notify_one();
        return 0;
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
        return 2;
    PlatformInit();
    const stdfs::path scratch = argv[1], saves = scratch / "saves";
    std::error_code ignored;
    stdfs::remove_all(scratch, ignored);
    PutTitle(scratch / "base", "0005000010101000", "0001");
    Put(scratch / "base/content/Archives/Main.pak", "0123456789");
    Put(scratch / "base/content/readme.txt", "base");
    PutTitle(scratch / "update", "0005000E10101000", "0061");
    Put(scratch / "update/content/archives/main.pak", "0123456789updated");
    Put(scratch / "update/content/archives/update.pak", "new");

    disc::WiiUTitle base, updated;
    CHECK(base.Open(scratch / "base", {}) == disc::WiiUProblem::None);
    CHECK(updated.Open(scratch / "base", scratch / "update") == disc::WiiUProblem::None);
    std::string error;
    fs::Stat stat;

    // Without saves (nowhere to write them).
    CHECK(wiiu::system::Init(base, {}, error));
    CHECK(fs::GetStat("/vol/save/common", stat) == fs::NotFound);
    wiiu::system::Shutdown();

    CHECK(wiiu::system::Init(base, saves, error) && wiiu::system::Region() == 2);
    CHECK(savebackup::GameRunning(saves));
    Files(false);
    Saves();
    Calls();
    wiiu::system::Shutdown();
    CHECK(!savebackup::GameRunning(saves));

    // The update starts from the base's saves; then each has its own, whichever the player runs.
    const std::string save = "/vol/save/80000001/c.sav";
    Put(saves / "v97.part/80000001/c.sav", "a copy cut short");
    CHECK(wiiu::system::Init(updated, saves, error));
    Files(true);
    CHECK(ReadAll(save) == "Sec" && WriteAll(save, "from the update") == fs::Ok);
    wiiu::system::Shutdown();
    CHECK(wiiu::system::Init(base, saves, error));
    CHECK(ReadAll(save) == "Sec" && WriteAll(save, "from the base") == fs::Ok);
    wiiu::system::Shutdown();
    CHECK(wiiu::system::Init(updated, saves, error));
    CHECK(ReadAll(save) == "from the update");

    // A save that cannot be written: the old one stays and the game is told once.
    stdfs::remove_all(saves / "v97/80000001", ignored);
    CHECK(stdfs::create_directories(saves / "v97/80000001"));
    uint32_t handle = 0;
    CHECK(fs::Open(save, "w", handle) == fs::Ok);
    stdfs::remove_all(saves / "v97/80000001", ignored);
    CHECK(fs::Close(handle) == fs::StorageFull);
    // NOLINTNEXTLINE(misc-redundant-expression)
    CHECK(fs::Flush() == fs::StorageFull && fs::Flush() == fs::Ok && !fs::WritingSaves());
    wiiu::system::Shutdown();

    wiiu::system::SetLanguage("fr");
    CHECK(wiiu::system::ConsoleLanguage() == 2);
    wiiu::system::SetLanguage("sv");
    CHECK(wiiu::system::ConsoleLanguage() == 1 && wiiu::system::Language() == "sv");

    if (g_failures == 0)
        printf("system: ok\n");
    fflush(stdout);
    std::_Exit(g_failures != 0); // the asynchronous files' thread is still there
}
