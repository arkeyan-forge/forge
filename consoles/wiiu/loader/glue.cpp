#include "wiiu/loader/glue.h"
#include "platform/platform.h"
#include "wiiu/loader/link.h"
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

static_assert(PPC_CODE_BASE == wiiu::loader::CodeWindow && PPC_CODE_SIZE == wiiu::loader::CodeWindowSize &&
              PPC_IMAGE_BASE + PPC_IMAGE_SIZE == wiiu::FunctionTable);

namespace wiiu
{
    namespace
    {
        ImageInfo g_image{};
        uint32_t g_nextSpare = 0, g_spareEnd = 0;

        struct Names
        {
            std::vector<char> text;
            struct Function
            {
                uint32_t address, size, name;
            };
            std::vector<Function> functions;
        };
        Names g_names;

        // An entry of a glue table by its name; the tables are small and looked up rarely after the start.
        const loader::GlueEntry* Find(const loader::GlueEntry* table, std::string_view name)
        {
            for (; table->name != nullptr; table++)
                if (name == table->name)
                    return table;
            return nullptr;
        }

        void KeepNames(const loader::Rpx& rpx)
        {
            for (const loader::FunctionName& function : loader::FunctionNames(rpx))
            {
                g_names.functions.push_back({ function.address, function.size, uint32_t(g_names.text.size()) });
                g_names.text.insert(g_names.text.end(), function.name.begin(), function.name.end());
                g_names.text.push_back('\0');
            }
        }

        // What the console does not map faults here too, instead of reading zeroes.
        void ProtectHoles(uint32_t dataEnd)
        {
            const std::pair<uint64_t, uint64_t> holes[] = {
                { 0x10000, CodeBase },
                { CodeBase + PPC_CODE_SIZE, DataBase },
                { Mem2End, FunctionTable },
                { FunctionTable + PPC_CODE_SIZE * 2, HostBase },
                { 0x80000000, ForegroundBase },
                { ForegroundBase + ForegroundSize, Mem1Base },
                { Mem1Base + Mem1Size, LockedCacheBase },
                { LockedCacheBase + 0x10000, 0x100000000ull },
            };
            for (const auto& [from, to] : holes)
                if (!PlatformProtectNoAccess(g_memory.base + from, size_t(to - from)))
                    fprintf(stderr, "[wiiu] cannot protect 0x%08llX\n", (unsigned long long)from);
        }
    } // namespace

    PPCFunc* FindExport(const char* name)
    {
        const loader::GlueEntry* found = Find(loader::GlueExports, name);
        return found != nullptr ? found->function : nullptr;
    }

    uint32_t SymbolAddress(const char* name)
    {
        const loader::GlueEntry* found = Find(loader::GlueSymbols, name);
        return found != nullptr ? found->address : 0;
    }

    uint32_t DataImportAddress(const char* name)
    {
        const loader::GlueEntry* found = Find(loader::GlueData, name);
        return found != nullptr ? found->address : 0;
    }

    uint32_t GuestAddressOf(PPCFunc* function)
    {
        if (function == nullptr)
            return 0;
        static std::mutex lock;
        static std::unordered_map<PPCFunc*, uint32_t> known;
        std::lock_guard guard(lock);
        if (known.empty())
            for (const loader::GlueEntry* entry = loader::GlueExports; entry->name != nullptr; entry++)
                known.emplace(entry->function, entry->address);
        const auto found = known.find(function);
        if (found != known.end())
            return found->second;
        if (g_nextSpare >= g_spareEnd)
        {
            fprintf(stderr, "[wiiu] no guest address left for the host's functions\n");
            return 0;
        }
        PPC_LOOKUP_FUNC(g_memory.base, g_nextSpare) = function;
        known.emplace(function, g_nextSpare);
        g_nextSpare += 4;
        return g_nextSpare - 4;
    }

    const ImageInfo& Image() { return g_image; }

    std::string FunctionName(uint32_t address)
    {
        char text[32];
        const auto next = std::upper_bound(g_names.functions.begin(), g_names.functions.end(), address,
            [](uint32_t value, const Names::Function& function) { return value < function.address; });
        if (next != g_names.functions.begin())
        {
            const Names::Function& function = *std::prev(next);
            if (address - function.address < std::max(function.size, 4u))
            {
                snprintf(text, sizeof(text), "+0x%X", address - function.address);
                return g_names.text.data() + function.name + std::string(text);
            }
        }
        for (const loader::GlueEntry* entry = loader::GlueExports; entry->name != nullptr; entry++)
            if (entry->address == address)
                return entry->name;
        snprintf(text, sizeof(text), "0x%08X", address);
        return text;
    }

    bool loader::LoadExecutable(const std::vector<uint8_t>& file, uint32_t& entry, std::string& error)
    {
        Rpx rpx;
        loader::Image image;
        if (!ReadRpx(file.data(), file.size(), rpx, error) || !Link(rpx, image, error))
            return false;
        if (image.fingerprint != GlueFingerprint)
        {
            error =
                "This game was installed from other files: with its update, or without it. Install it again in Arkeyan "
                "Launcher.";
            return false;
        }
        // The same link gave the addresses the translated code holds: a difference is a program newer than its code.
        for (const Import& import : image.imports)
        {
            const GlueEntry* known = Find(import.data ? GlueData : GlueExports, import.name);
            if (known == nullptr || known->address != import.address)
            {
                error = "the translated code was made by another version of the link step: build the game again";
                return false;
            }
        }
        ProtectHoles(image.dataEnd);
        for (const Segment& segment : image.segments)
            std::copy(segment.data.begin(), segment.data.end(), g_memory.base + segment.address);
        for (const PPCFuncMapping* mapping = PPCFuncMappings; mapping->host != nullptr; mapping++)
            PPC_LOOKUP_FUNC(g_memory.base, mapping->guest) = mapping->host;
        g_nextSpare = image.spareThunks;
        g_spareEnd = image.spareThunks + SpareThunks * 4;
        g_image = { image.dataEnd, image.stackSize, image.smallData, image.smallData2 };
        entry = image.entry;
        KeepNames(rpx);
        fprintf(stderr, "[wiiu] executable loaded: entry 0x%08X, data to 0x%08X, %zu imports, %zu functions named\n",
            entry, image.dataEnd, image.imports.size(), g_names.functions.size());
        return true;
    }
} // namespace wiiu

// What a library function nobody answers does (the weak wiiu_export_* of ppc_wiiu_glue.cpp).
extern "C" void wiiu_unimplemented_import(const char* name, PPCContext& ctx)
{
    static std::mutex lock;
    static std::unordered_set<std::string_view> seen;
    {
        std::lock_guard guard(lock);
        if (seen.insert(name).second)
            fprintf(stderr, "[wiiu] unimplemented import %s, from %s\n", name,
                wiiu::FunctionName(uint32_t(ctx.lr)).c_str());
    }
    ctx.r3.u64 = 0;
}

// An indirect call to an address without a function (consoles/wiiu/loader/translated.h): skipped, r3 = 0.
extern "C" void SsaBadIndirectCall(PPCContext& ctx, uint8_t* base, uint32_t target)
{
    static std::mutex lock;
    static std::unordered_set<uint64_t> seen;
    {
        std::lock_guard guard(lock);
        if (seen.insert(uint64_t(ctx.lr) << 32 | target).second)
            fprintf(stderr, "[wiiu] a call to 0x%08X, which is not a function, from %s (r3 0x%08X)\n", target,
                wiiu::FunctionName(uint32_t(ctx.lr)).c_str(), ctx.r3.u32);
    }
    ctx.r3.u64 = 0;
}

// The compiler's trap: an assertion of the game failed. The console would stop here.
extern "C" void wiiu_trap(PPCContext& ctx, uint32_t address)
{
    static std::mutex lock;
    static std::unordered_set<uint32_t> seen;
    std::lock_guard guard(lock);
    if (seen.insert(address).second)
        fprintf(stderr, "[wiiu] assertion in %s, called from %s (r3 0x%08X)\n", wiiu::FunctionName(address).c_str(),
            wiiu::FunctionName(uint32_t(ctx.lr)).c_str(), ctx.r3.u32);
}
