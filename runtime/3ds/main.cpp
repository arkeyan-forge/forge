// ArkeyanCtrRuntime <game file>: a 3DS game's translated program run on the host's kernel and services
// (docs/runtime/3ds/README.md). ARKEYAN_3DS_SECONDS ends the run after that many seconds with exit code 0; exit code 1
// when the file or the translation does not fit, 3 when the program stops itself.
#include "disc/ctr.h"
#include "host.h"
#include "kernel.h"
#include "platform/platform.h"
#include "services.h"
#include "window.h"
#include <SDL3/SDL_error.h>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <sys/ucontext.h>
#endif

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

#if defined(__APPLE__) && defined(__aarch64__)
    // A fault in translated code: where in the guest's memory, and the host frame (for atos with the slide).
    void Fault(int signal, siginfo_t* info, void* context)
    {
        const auto address = reinterpret_cast<uintptr_t>(info->si_addr), base = reinterpret_cast<uintptr_t>(g_base);
        const auto* state = &static_cast<ucontext_t*>(context)->uc_mcontext->__ss;
        const ctr::Thread* thread = ctr::Kernel::Current();
        fprintf(stderr,
            "[3ds] thread %u: signal %d at %08llX of the guest's memory (host %llx), pc %llx lr %llx, slide %lx\n",
            thread != nullptr ? thread->id : 0, signal, static_cast<unsigned long long>(address - base),
            static_cast<unsigned long long>(address), static_cast<unsigned long long>(state->__pc),
            static_cast<unsigned long long>(state->__lr), static_cast<long>(_dyld_get_image_vmaddr_slide(0)));
        std::_Exit(3);
    }
#endif

    std::string SaveFolder(const disc::CtrTitle& title)
    {
        const char* root = getenv("ARKEYAN_SAVE_DIR");
        char id[17];
        snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(title.ProgramId()));
        return std::string(root != nullptr && *root ? root : ".") + "/3ds/" + id;
    }
}

extern "C" void ArmSystemCall(ArmContext& ctx, uint32_t number) { g_kernel->Call(ctx, number); }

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
    static disc::CtrTitle title;
    std::string error;
    std::vector<uint8_t> code;
    if (!title.Open(argv[1], error) || !title.Code(code, error))
        Stop(1, "the game's file: " + error);
    const disc::CtrTitle::Program& program = title.Info();
    if (program.text.address != g_armLayout.imageBase || program.text.size != g_armLayout.codeSize ||
        code.size() > g_armLayout.imageSize)
        Stop(1, "this translation is of another program than " + title.ProductCode() + "'s");

#if defined(__APPLE__) && defined(__aarch64__)
    struct sigaction action = {};
    action.sa_sigaction = Fault;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, nullptr);
    sigaction(SIGBUS, &action, nullptr);
#endif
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

    static ctr::Host host;
    host.title = &title;
    host.saveFolder = SaveFolder(title);
    static ctr::Kernel kernel(g_base);
    static ctr::Services services(kernel, host);
    g_kernel = &kernel;
    kernel.makeService = [](const std::string& name) { return services.Get(name); };
    kernel.onExit = [](const std::string& why) { Stop(3, why); };

    fprintf(stderr, "[3ds] %s: entry %08X\n", title.ProductCode().c_str(), ctr::CodeBase);
    PlatformStartThread(16u << 20, [] {
        kernel.RunMain(ctr::CodeBase);
        Stop(3, "the main thread returned");
    });

    const char* seconds = getenv("ARKEYAN_3DS_SECONDS");
    const auto end = seconds != nullptr ? std::chrono::steady_clock::now() + std::chrono::seconds(atoi(seconds))
                                        : std::chrono::steady_clock::time_point::max();
    static ctr::PicaEngines gpu(g_base);
    host.gpu = &gpu;
    if (!ctr::RunWindow(host, gpu, end))
    {
        fprintf(stderr, "[3ds] no window: %s\n", SDL_GetError());
        for (auto next = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() < end;)
        {
            next += std::chrono::microseconds(16715); // the LCDs' 59.83 Hz
            std::this_thread::sleep_until(next);
            host.VBlank();
        }
    }
    if (seconds == nullptr)
        Stop(0, "the window was closed");
    Stop(0, "stopped after " + std::string(seconds) + " s");
}
