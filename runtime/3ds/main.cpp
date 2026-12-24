// ArkeyanCtrRuntime <game file>: a 3DS game's translated program run from its entry on the host's kernel, up to its
// first request to the service manager (docs/runtime/3ds/README.md). Exit code 0 there, 1 when the file or the
// translation does not fit, 3 when the program stops anywhere else.
#include "disc/ctr.h"
#include "kernel.h"
#include "platform/platform.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

ArmFunc** g_armFuncTable;
uint32_t g_armCodeBase, g_armCodeSize;

namespace
{
    constexpr uint64_t AddressSpace = 0x100000000ull;
    uint8_t* g_base;
    ctr::Kernel* g_kernel;
    std::vector<ArmFunc*> g_table;

    [[noreturn]] void Stop(int code, const std::string& why)
    {
        fprintf(stderr, "[3ds] %s\n", why.c_str());
        fflush(nullptr);
        std::_Exit(code);
    }
}

extern "C" void ArmSystemCall(ArmContext& ctx, uint32_t number)
{
    switch (g_kernel->Call(ctx, number))
    {
    case ctr::Kernel::Outcome::Continue: return;
    case ctr::Kernel::Outcome::Stop: Stop(0, "reached " + g_kernel->StopReason());
    case ctr::Kernel::Outcome::Exit: Stop(3, g_kernel->StopReason());
    }
}

extern "C" void ArmBadCall(ArmContext& __restrict ctx, uint8_t*)
{
    char text[96];
    snprintf(text, sizeof(text), "a call to %08X, where there is no function (from before %08X)", ctx.r[15], ctx.r[14]);
    Stop(3, text);
}

extern "C" void ArmTrap(ArmContext& ctx, uint32_t address)
{
    char text[96];
    snprintf(text, sizeof(text), "the program stopped itself at %08X (r0 %08X, sp %08X)", address, ctx.r[0], ctx.r[13]);
    Stop(3, text);
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        fprintf(stderr, "usage: ArkeyanCtrRuntime <decrypted .3ds, .cci, .cia or .cxi>\n");
        return 1;
    }
    disc::CtrTitle title;
    std::string error;
    std::vector<uint8_t> code;
    if (!title.Open(argv[1], error) || !title.Code(code, error))
        Stop(1, "the game's file: " + error);
    const disc::CtrTitle::Program& program = title.Info();
    if (program.text.address != g_armLayout.imageBase || program.text.size != g_armLayout.codeSize ||
        code.size() > g_armLayout.imageSize)
        Stop(1, "this translation is of another program than " + title.ProductCode() + "'s");

    g_base = PlatformReserveMemory(AddressSpace);
    if (g_base == nullptr)
        Stop(1, "cannot reserve the 4 GB address space");
    // Decompressed, .code is the segments as they lie in memory; BSS after them is already zero.
    memcpy(g_base + g_armLayout.imageBase, code.data(), code.size());
    PlatformProtectNoAccess(g_base, 0x10000);
    g_armCodeBase = g_armLayout.codeBase;
    g_armCodeSize = g_armLayout.codeSize;
    g_table.assign(g_armCodeSize / 4, ArmBadCall);
    for (const ArmFuncMapping* f = g_armFunctions; f->host != nullptr; f++)
        g_table[(f->guest - g_armCodeBase) / 4] = f->host;
    g_armFuncTable = g_table.data();

    ctr::Kernel kernel(g_base);
    g_kernel = &kernel;
    static ArmContext ctx{};
    ctx.r[13] = ctr::StackTop;
    ctx.tls = ctr::ThreadLocalBase;
    ctx.exclusiveAddress = 1;
    fprintf(stderr, "[3ds] %s: entry %08X\n", title.ProductCode().c_str(), ctr::CodeBase);
    arm::Target(ctx, ctr::CodeBase)(ctx, g_base);
    Stop(3, "the entry returned");
}
