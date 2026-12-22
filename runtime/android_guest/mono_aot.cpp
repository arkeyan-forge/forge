#include "mono_aot.h"
#include "guest.h"
#include "files.h"
#include "host/env.h"
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace android::monoaot
{
    bool Asked()
    {
        const char* assembly = arkeyanenv::Get("ARKEYAN_MONO_AOT");
        return assembly != nullptr && *assembly != 0;
    }

    void RunIfAsked()
    {
        if (!Asked())
            return;
        const char* assembly = arkeyanenv::Get("ARKEYAN_MONO_AOT");
        const uint32_t main = Export("libmono.so", "mono_main"), dirs = Export("libmono.so", "mono_set_dirs"),
                       path = Export("libmono.so", "mono_set_assemblies_path");
        if (main == 0 || dirs == 0 || path == 0)
        {
            Log("Mono's ahead-of-time compiler: the game has no libmono.so");
            std::exit(2);
        }
        std::error_code made; // Mono writes its output without making the folder
        std::filesystem::create_directories(HostPath("/aot"), made);
        Call(dirs, { CopyString("/mono/lib"), CopyString("/mono/etc") });
        Call(path, { CopyString("/mono/lib/mono/2.0") });
        const std::string name = assembly;
        // asmonly: no system assembler here. full: every method, as an AOT-only runtime needs them.
        const std::vector<uint32_t> arguments = { CopyString("mono"),
            CopyString(("--aot=full,asmonly,outfile=/aot/" + name + ".s").c_str()),
            CopyString(("/mono/lib/mono/2.0/" + name).c_str()), 0 };
        const uint32_t argv = AllocateZeroed(uint32_t(arguments.size() * 4));
        for (size_t i = 0; i < arguments.size(); i++)
            Host<uint32_t>(argv)[i] = arguments[i];
        const int result = int(Call(main, { uint32_t(arguments.size() - 1), argv }));
        Log("Mono's ahead-of-time compiler: %s, result %d", assembly, result);
        std::exit(result);
    }
}
