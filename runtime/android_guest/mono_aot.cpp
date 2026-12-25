#include "mono_aot.h"
#include "guest.h"
#include "files.h"
#include "host/collection/datadir.h"
#include "host/env.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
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
        // A list ("a.dll;b.dll"): one run compiles them all, as Android can start the game only once for it. Not a
        // comma: `am start --esa` splits its values on commas.
        std::vector<std::string> names;
        for (std::string_view rest = assembly; !rest.empty();)
        {
            const size_t comma = rest.find(';');
            names.emplace_back(rest.substr(0, comma));
            rest = comma == std::string_view::npos ? std::string_view() : rest.substr(comma + 1);
        }
        // asmonly: no system assembler here. full: every method, as an AOT-only runtime needs them. Without outfile,
        // Mono writes each one beside its assembly.
        std::vector<uint32_t> arguments = { CopyString("mono"),
            CopyString(names.size() == 1 ? ("--aot=full,asmonly,outfile=/aot/" + names[0] + ".s").c_str()
                                         : "--aot=full,asmonly") };
        for (const std::string& name : names)
            arguments.push_back(CopyString(("/mono/lib/mono/2.0/" + name).c_str()));
        arguments.push_back(0);
        const uint32_t argv = AllocateZeroed(uint32_t(arguments.size() * 4));
        for (size_t i = 0; i < arguments.size(); i++)
            Host<uint32_t>(argv)[i] = arguments[i];
        const int result = int(Call(main, { uint32_t(arguments.size() - 1), argv }));
        if (names.size() > 1)
            for (const std::string& name : names)
            {
                std::error_code moved;
                std::filesystem::rename(HostPath(("/mono/lib/mono/2.0/" + name + ".s").c_str()),
                    HostPath(("/aot/" + name + ".s").c_str()), moved);
            }
        Log("Mono's ahead-of-time compiler: %s, result %d", assembly, result);
        // An installed game (Android) tells the build it is done: std::exit skips the activity's own exit file.
        if (const char* exitFile = arkeyanenv::Get("ARKEYAN_EXIT_FILE"); exitFile != nullptr && *exitFile != 0)
            std::ofstream(datadir::FromText(exitFile), std::ios::binary);
        std::exit(result);
    }
}
