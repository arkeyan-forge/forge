#pragma once
// The names the link step bound to this executable's addresses (ppc_wiiu_glue.cpp, compiled with the translated code), and
// the loading of the executable they were made from.
#include "wiiu/guest.h"
#include <string>
#include <vector>

namespace wiiu::loader
{
    struct GlueEntry
    {
        const char* name;
        uint32_t address;
        PPCFunc* function;
    };
    // Each ends with a null name: the libraries' functions, their data, the names of games/*/<id>/hooks.txt.
    extern const GlueEntry GlueExports[], GlueData[], GlueSymbols[];
    extern const uint64_t GlueFingerprint;

    // Links and loads the executable into g_memory (reserved), fills the function table, leaves inaccessible what the
    // console does not map. `entry`: where the first thread starts. False with `error` set, among others when the
    // translated code was made from another executable.
    bool LoadExecutable(const std::vector<uint8_t>& file, uint32_t& entry, std::string& error);
} // namespace wiiu::loader
