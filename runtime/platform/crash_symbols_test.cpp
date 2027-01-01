// Checks that a fault report can name the recompiled function it stopped in: dladdr finds the sub_XXXXXXXX symbols of
// the executable and the report reads the guest address in them. On Linux an executable's own functions are only in its
// dynamic symbol table when it is linked with ENABLE_EXPORTS, as ArkeyanRuntime is; without it every Linux report said
// "none named on the host stack".
// usage: ArkeyanCrashSymbolsTest
#include "platform/guest_symbol.h"
#include <cstdio>
#include <dlfcn.h>
#include <initializer_list>

// As the translations declare them: the original has a C name, the function a hook replaces a C++ one. The Wii U's
// addresses have 7 digits.
int sub_82000000(int value);
int sub_2000000(int value);
extern "C" int __imp__sub_2000010(int value);

__attribute__((noinline)) int sub_82000000(int value) { return value * 3 + 1; }
__attribute__((noinline)) int sub_2000000(int value) { return value * 5 + 1; }
extern "C" __attribute__((noinline)) int __imp__sub_2000010(int value) { return value * 7 + 1; }

namespace
{
    int g_failures;

    void Expect(const char* symbol, uint32_t address)
    {
        const uint32_t read = GuestAddressOfSymbol(symbol);
        if (read == address)
            return;
        fprintf(stderr, "FAIL: %s reads as 0x%08X, not 0x%08X\n", symbol, read, address);
        g_failures++;
    }

    void ExpectNamed(int (*function)(int), uint32_t address)
    {
        Dl_info info{};
        if (dladdr(reinterpret_cast<void*>(function), &info) != 0 && info.dli_sname != nullptr)
            return Expect(info.dli_sname, address);
        fprintf(stderr, "FAIL: dladdr does not name the function of 0x%08X\n", address);
        g_failures++;
    }
}

int main()
{
    ExpectNamed(sub_82000000, 0x82000000);
    ExpectNamed(sub_2000000, 0x02000000);
    ExpectNamed(__imp__sub_2000010, 0x02000010);

    Expect("sub_82000000", 0x82000000);
    Expect("sub_2000000", 0x02000000);
    Expect("sub_0010ABCD", 0x0010ABCD);
    Expect("__imp__sub_2000000", 0x02000000);
    Expect("_Z11sub_2000000R10PPCContextPh", 0x02000000);
    Expect("_Z12sub_822A95C0R10PPCContextPh", 0x822A95C0);
    Expect("sub_2000000.cold.1", 0x02000000);

    for (const char* host : { "main", "sub_", "sub_200000", "sub_820000000", "sub_2000000_table", "sub_2000000x",
             "mix_sub_2000000", "SDL_sub_82000000", "_Z15mix_sub_2000000v", "_ZN5Mixer11sub_2000000Ev",
             "_Z17sub_2000000_tablev", "simde_mm_sub_epi16" })
        Expect(host, 0);

    if (g_failures != 0)
        return 1;
    printf("ArkeyanCrashSymbolsTest: all passed\n");
    return 0;
}
