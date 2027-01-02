#pragma once
// platform=wiiu: a Wii U game's executable (RPX) made into what XenonRecomp translates, from the player's folders
// (runtime/disc/wiiu_title.h). The base game's executable and its update's are two translations: the keys below hold the
// one in use, so adding or removing the update never mixes them.
#include "wiiu/loader/link.h"
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace arkeyan_builder
{
    // What the link writes (consoles/wiiu/loader/link.h): XenonRecomp's config, and the glue between the names of the
    // imports and hooks and this executable's addresses.
    constexpr const char *WiiUElf = "linked.elf", *WiiUConfig = "recomp.toml", *WiiUGlue = "ppc_wiiu_glue.cpp";

    // The RPX's bytes and the hooked names (hooks.txt) to a translation; false with `error`.
    using WiiULinker = std::function<bool(
        const std::vector<uint8_t>& rpx, const std::string& hooks, wiiu::loader::Translation& out, std::string& error)>;
    bool LinkWiiUExecutable(
        const std::vector<uint8_t>& rpx, const std::string& hooks, wiiu::loader::Translation& out, std::string& error);

    // <work>/disc/linked/: the ELF and the link's files. `title` is the game's stamp, `tools` what links it (the kit's
    // version), `log` takes the link's messages. `tried`: a version the port was made with; another one must have every
    // name the port needs. False: up to date. Throws std::runtime_error.
    bool PrepareWiiUTitle(const std::filesystem::path& work, const std::string& title, const std::string& tools,
        const std::filesystem::path& rpx, const std::string& hooks, const WiiULinker& link,
        const std::function<void(const std::string&)>& log, bool tried = true);
}
