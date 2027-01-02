// coreinit's FS functions and nn_save, on wiiu/system/fs.h. Most wait for their answer; the reads and writes that do not
// are answered by a thread of their own, in the order asked.
#include "gpu/frame_stats.h"
#include "host/env.h"
#include "wiiu/guest.h"
#include "wiiu/system/fs.h"
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <utility>

namespace
{
    using wiiu::Arg;
    namespace fs = wiiu::fs;

    constexpr uint32_t ClientSize = 0x1700, BlockSize = 0xA80, StatSize = 0x64, NameSize = 0x100;
    constexpr uint32_t DirectoryFlag = 0x80000000;
    constexpr uint8_t CommonSlot = 0xFF;

    const char* Text(uint32_t guest) { return static_cast<const char*>(g_memory.Translate(guest)); }

    // The errors the caller handles are the bits of its last argument; on the console any other one stops the program with
    // a system message. Here the caller gets it like the others, after a line in the log.
    void Finish(PPCContext& ctx, const char* function, const char* path, int32_t status, uint32_t handled)
    {
        static const bool trace = arkeyanenv::Get("ARKEYAN_TRACE_FILES") != nullptr;
        if (trace && path[0] != 0)
            fprintf(stderr, "[file] %s %s: %d\n", function, path, status);
        if (status < fs::End)
        {
            const uint32_t bit = status >= -14 ? 1u << (-status - 3) : 0x80000000u;
            static std::atomic<uint32_t> logged{ 0 };
            if ((handled & bit) == 0 && logged++ < 50)
                fprintf(stderr, "[wiiu] %s %s: error %d, which the game does not expect\n", function, path, status);
        }
        wiiu::Return(ctx, uint32_t(status));
    }

    void WriteStat(uint32_t guest, const fs::Stat& stat)
    {
        memset(g_memory.Translate(guest), 0, StatSize);
        g_memory.Write<uint32_t>(guest, stat.directory ? DirectoryFlag : 0);
        g_memory.Write<uint32_t>(guest + 4, 0x660); // read and write, owner and group
        g_memory.Write<uint32_t>(guest + 0x10, stat.size);
        g_memory.Write<uint32_t>(guest + 0x14, stat.size);
    }

    // Reads and writes answer in elements of `size` bytes.
    int32_t Elements(int32_t bytes, uint32_t size) { return bytes > 0 ? int32_t(uint32_t(bytes) / size) : bytes; }

    int32_t ReadElements(
        uint32_t buffer, uint32_t size, uint32_t count, uint32_t handle, std::optional<uint32_t> position)
    {
        const uint64_t bytes = uint64_t(size) * count;
        if (bytes == 0)
            return 0;
        if (bytes > INT32_MAX || buffer + bytes > UINT32_MAX)
            return fs::AccessError;
        gpu::framestats::NoteFileRead(); // a hitch's "loading" cause
        return Elements(fs::Read(handle, g_memory.Translate(buffer), uint32_t(bytes), position), size);
    }

    int32_t WriteElements(
        uint32_t buffer, uint32_t size, uint32_t count, uint32_t handle, std::optional<uint32_t> position)
    {
        const uint64_t bytes = uint64_t(size) * count;
        if (bytes == 0)
            return 0;
        if (bytes > fs::SaveQuota)
            return fs::StorageFull;
        return Elements(fs::Write(handle, g_memory.Translate(buffer), uint32_t(bytes), position), size);
    }

    // A read or write whose answer goes to the game's function (client, block, status, context).
    struct Transfer
    {
        bool write;
        uint32_t client, block, buffer, size, count, position, handle, callback, context;
    };
    std::mutex g_transferLock;
    std::condition_variable g_transferAsked;
    std::deque<Transfer> g_transfers; // the oldest first

    void AnswerTransfers(PPCContext& ctx, uint8_t* base)
    {
        for (;;)
        {
            Transfer t;
            {
                std::unique_lock lock(g_transferLock);
                g_transferAsked.wait(lock, [] { return !g_transfers.empty(); });
                t = g_transfers.front();
                g_transfers.pop_front();
            }
            const int32_t status =
                (t.write ? WriteElements : ReadElements)(t.buffer, t.size, t.count, t.handle, t.position);
            if (status < 0)
                fprintf(stderr, "[wiiu] an asynchronous %s of %u bytes: error %d\n", t.write ? "write" : "read",
                    t.size * t.count, status);
            wiiu::CallGuest(ctx, base, t.callback, { t.client, t.block, uint32_t(status), t.context });
        }
    }

    // (client, block, buffer, size, count, position, handle, flags, errors handled, { callback, context, message queue })
    void AskTransfer(PPCContext& ctx, uint8_t* base, bool write)
    {
        const auto argument = [&](uint32_t index) { return Arg(ctx, base, index); };
        const uint32_t answer = argument(9);
        const uint32_t callback = g_memory.Read<uint32_t>(answer);
        if (callback == 0)
        {
            fprintf(stderr, "[wiiu] an asynchronous file answer by message queue: refused\n");
            return wiiu::Return(ctx, uint32_t(fs::AccessError));
        }
        static std::once_flag once;
        std::call_once(once, [] { wiiu::StartGuestThread("FS", wiiu::CurrentCore(), 9, AnswerTransfers); });
        {
            std::lock_guard lock(g_transferLock);
            g_transfers.push_back({ write, argument(0), argument(1), argument(2), argument(3), argument(4), argument(5),
                argument(6), callback, g_memory.Read<uint32_t>(answer + 4) });
        }
        g_transferAsked.notify_one();
        wiiu::Return(ctx, fs::Ok);
    }

    // The save folder of an account slot, by its persistent id (the first account's), or the one every account shares.
    std::string SavePath(uint32_t slot, const char* path)
    {
        std::string full = std::string(fs::SaveRoot) + (uint8_t(slot) == CommonSlot ? "common" : "80000001");
        if (path[0] != 0)
            full += '/';
        return full + path;
    }

    void OpenFile(
        PPCContext& ctx, const char* function, const std::string& path, uint32_t mode, uint32_t out, uint32_t handled)
    {
        uint32_t handle = 0;
        const int32_t status = fs::Open(path, Text(mode), handle);
        if (status == fs::Ok)
            g_memory.Write<uint32_t>(out, handle);
        Finish(ctx, function, path.c_str(), status, handled);
    }

    void GetStat(PPCContext& ctx, const char* function, const std::string& path, uint32_t out, uint32_t handled)
    {
        fs::Stat stat;
        const int32_t status = fs::GetStat(path, stat);
        if (status == fs::Ok)
            WriteStat(out, stat);
        Finish(ctx, function, path.c_str(), status, handled);
    }

    // A path outside what the host mounts: opening it answers "not found", as before the console's Mii library is there.
    void SharedPath(PPCContext& ctx, uint8_t* base, const char* kind)
    {
        char* out = static_cast<char*>(g_memory.Translate(Arg(ctx, base, 3)));
        const int length = snprintf(out, Arg(ctx, base, 4), "/vol/%s/%s", kind, Text(Arg(ctx, base, 2)));
        wiiu::Return(ctx, uint32_t(length < int64_t(Arg(ctx, base, 4)) ? fs::Ok : fs::AccessError));
    }
}

WIIU_EXPORT(FSInit) {}
WIIU_EXPORT(FSShutdown) {}

WIIU_EXPORT(FSAddClient)
{
    memset(g_memory.Translate(Arg(ctx, base, 0)), 0, ClientSize);
    wiiu::Return(ctx, fs::Ok);
}

WIIU_EXPORT(FSDelClient) { wiiu::Return(ctx, fs::Ok); }

WIIU_EXPORT(FSInitCmdBlock) { memset(g_memory.Translate(Arg(ctx, base, 0)), 0, BlockSize); }

// Read by the callback of the volume's state only, which never changes here (no disc to take out).
WIIU_EXPORT(FSSetStateChangeNotification) {}
WIIU_EXPORT(FSGetLastError) { wiiu::Return(ctx, 0); }
WIIU_EXPORT(FSGetLastErrorCodeForViewer) { wiiu::Return(ctx, 0); }

WIIU_EXPORT(FSOpenFile)
{
    OpenFile(ctx, "FSOpenFile", Text(Arg(ctx, base, 2)), Arg(ctx, base, 3), Arg(ctx, base, 4), Arg(ctx, base, 5));
}

WIIU_EXPORT(FSCloseFile) { Finish(ctx, "FSCloseFile", "", fs::Close(Arg(ctx, base, 2)), Arg(ctx, base, 3)); }

WIIU_EXPORT(FSReadFile)
{
    Finish(ctx, "FSReadFile", "",
        ReadElements(Arg(ctx, base, 2), Arg(ctx, base, 3), Arg(ctx, base, 4), Arg(ctx, base, 5), {}),
        Arg(ctx, base, 7));
}

WIIU_EXPORT(FSReadFileWithPos)
{
    Finish(ctx, "FSReadFileWithPos", "",
        ReadElements(Arg(ctx, base, 2), Arg(ctx, base, 3), Arg(ctx, base, 4), Arg(ctx, base, 6), Arg(ctx, base, 5)),
        Arg(ctx, base, 8));
}

WIIU_EXPORT(FSWriteFile)
{
    Finish(ctx, "FSWriteFile", "",
        WriteElements(Arg(ctx, base, 2), Arg(ctx, base, 3), Arg(ctx, base, 4), Arg(ctx, base, 5), {}),
        Arg(ctx, base, 7));
}

WIIU_EXPORT(FSWriteFileWithPos)
{
    Finish(ctx, "FSWriteFileWithPos", "",
        WriteElements(Arg(ctx, base, 2), Arg(ctx, base, 3), Arg(ctx, base, 4), Arg(ctx, base, 6), Arg(ctx, base, 5)),
        Arg(ctx, base, 8));
}

WIIU_EXPORT(FSReadFileWithPosAsync) { AskTransfer(ctx, base, false); }
WIIU_EXPORT(FSWriteFileWithPosAsync) { AskTransfer(ctx, base, true); }

WIIU_EXPORT(FSSetPosFile)
{
    Finish(ctx, "FSSetPosFile", "", fs::Seek(Arg(ctx, base, 2), Arg(ctx, base, 3)), Arg(ctx, base, 4));
}

WIIU_EXPORT(FSGetPosFile)
{
    uint32_t position = 0;
    const int32_t status = fs::Tell(Arg(ctx, base, 2), position);
    if (status == fs::Ok)
        g_memory.Write<uint32_t>(Arg(ctx, base, 3), position);
    Finish(ctx, "FSGetPosFile", "", status, Arg(ctx, base, 4));
}

WIIU_EXPORT(FSIsEof) { Finish(ctx, "FSIsEof", "", fs::AtEnd(Arg(ctx, base, 2)), Arg(ctx, base, 3)); }

WIIU_EXPORT(FSTruncateFile) { Finish(ctx, "FSTruncateFile", "", fs::Truncate(Arg(ctx, base, 2)), Arg(ctx, base, 3)); }

WIIU_EXPORT(FSAppendFile)
{
    const uint64_t bytes = uint64_t(Arg(ctx, base, 2)) * Arg(ctx, base, 3);
    Finish(ctx, "FSAppendFile", "",
        bytes > fs::SaveQuota ? fs::StorageFull : fs::Append(Arg(ctx, base, 4), uint32_t(bytes)), Arg(ctx, base, 5));
}

WIIU_EXPORT(FSGetStatFile)
{
    fs::Stat stat;
    const int32_t status = fs::StatOpen(Arg(ctx, base, 2), stat);
    if (status == fs::Ok)
        WriteStat(Arg(ctx, base, 3), stat);
    Finish(ctx, "FSGetStatFile", "", status, Arg(ctx, base, 4));
}

WIIU_EXPORT(FSGetStat) { GetStat(ctx, "FSGetStat", Text(Arg(ctx, base, 2)), Arg(ctx, base, 3), Arg(ctx, base, 4)); }

WIIU_EXPORT(FSOpenDir)
{
    const char* path = Text(Arg(ctx, base, 2));
    uint32_t handle = 0;
    const int32_t status = fs::OpenDirectory(path, handle);
    if (status == fs::Ok)
        g_memory.Write<uint32_t>(Arg(ctx, base, 3), handle);
    Finish(ctx, "FSOpenDir", path, status, Arg(ctx, base, 4));
}

WIIU_EXPORT(FSReadDir)
{
    std::string name;
    fs::Stat stat;
    const int32_t status = fs::ReadDirectory(Arg(ctx, base, 2), name, stat);
    if (status == fs::Ok)
    {
        const uint32_t entry = Arg(ctx, base, 3);
        WriteStat(entry, stat);
        snprintf(static_cast<char*>(g_memory.Translate(entry + StatSize)), NameSize, "%s", name.c_str());
    }
    Finish(ctx, "FSReadDir", "", status, Arg(ctx, base, 4));
}

WIIU_EXPORT(FSCloseDir) { Finish(ctx, "FSCloseDir", "", fs::CloseDirectory(Arg(ctx, base, 2)), Arg(ctx, base, 3)); }

WIIU_EXPORT(FSMakeDir)
{
    const char* path = Text(Arg(ctx, base, 2));
    Finish(ctx, "FSMakeDir", path, fs::MakeDirectory(path), Arg(ctx, base, 3));
}

WIIU_EXPORT(FSRemove)
{
    const char* path = Text(Arg(ctx, base, 2));
    Finish(ctx, "FSRemove", path, fs::Remove(path), Arg(ctx, base, 3));
}

WIIU_EXPORT(FSRename)
{
    const char* path = Text(Arg(ctx, base, 2));
    Finish(ctx, "FSRename", path, fs::Rename(path, Text(Arg(ctx, base, 3))), Arg(ctx, base, 4));
}

WIIU_EXPORT(FSFlushQuota) { Finish(ctx, "FSFlushQuota", "", fs::Flush(), Arg(ctx, base, 3)); }

WIIU_EXPORT(SAVEInit) { wiiu::Return(ctx, fs::Ok); }
WIIU_EXPORT(SAVEShutdown) {}

WIIU_EXPORT(SAVEInitSaveDir)
{
    const std::string path = SavePath(Arg(ctx, base, 0), "");
    const int32_t status = fs::MakeDirectory(path);
    Finish(ctx, "SAVEInitSaveDir", path.c_str(), status == fs::Exists ? fs::Ok : status, ~0u);
}

WIIU_EXPORT(SAVEOpenFile)
{
    OpenFile(ctx, "SAVEOpenFile", SavePath(Arg(ctx, base, 2), Text(Arg(ctx, base, 3))), Arg(ctx, base, 4),
        Arg(ctx, base, 5), Arg(ctx, base, 6));
}

WIIU_EXPORT(SAVEGetStat)
{
    GetStat(
        ctx, "SAVEGetStat", SavePath(Arg(ctx, base, 2), Text(Arg(ctx, base, 3))), Arg(ctx, base, 4), Arg(ctx, base, 5));
}

WIIU_EXPORT(SAVERemove)
{
    const std::string path = SavePath(Arg(ctx, base, 2), Text(Arg(ctx, base, 3)));
    Finish(ctx, "SAVERemove", path.c_str(), fs::Remove(path), Arg(ctx, base, 4));
}

WIIU_EXPORT(SAVERename)
{
    const std::string from = SavePath(Arg(ctx, base, 2), Text(Arg(ctx, base, 3)));
    Finish(ctx, "SAVERename", from.c_str(), fs::Rename(from, SavePath(Arg(ctx, base, 2), Text(Arg(ctx, base, 4)))),
        Arg(ctx, base, 5));
}

WIIU_EXPORT(SAVEFlushQuota) { Finish(ctx, "SAVEFlushQuota", "", fs::Flush(), Arg(ctx, base, 3)); }

WIIU_EXPORT(SAVEGetFreeSpaceSize)
{
    uint64_t bytes = 0;
    const int32_t status = fs::FreeSpace(SavePath(Arg(ctx, base, 2), ""), bytes);
    if (status == fs::Ok)
        g_memory.Write<uint64_t>(Arg(ctx, base, 3), bytes);
    Finish(ctx, "SAVEGetFreeSpaceSize", "", status, Arg(ctx, base, 4));
}

// The Mii library's own data, in titles the player does not have: (u64 title, name, char* out, size).
WIIU_EXPORT(SAVEGetSharedDataTitlePath) { SharedPath(ctx, base, "shared"); }
WIIU_EXPORT(SAVEGetSharedSaveDataPath) { SharedPath(ctx, base, "sharedsave"); }
