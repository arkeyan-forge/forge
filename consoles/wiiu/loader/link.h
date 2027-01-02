#pragma once
// Links an RPX for the host: every import gets a guest address (a thunk in the code window for a function, zeroed memory
// after the image's data for a data import) and the relocations are applied. The translation (tools/wiiu) and the host's
// loader do the same link, so the addresses the translated code holds are the ones the host fills.
#include "wiiu/loader/rpx.h"
#include <utility>

namespace wiiu::loader
{
    // The same for every executable: the host's objects are built once.
    constexpr uint32_t CodeWindow = 0x02000000, CodeWindowSize = 0x02000000, Thunks = 0x03E00000, SpareThunks = 4096;
    constexpr uint32_t DataImportSize = 0x1000;

    struct Import
    {
        std::string library, name; // coreinit, OSReport
        uint32_t address;
        bool data;
    };

    struct Segment
    {
        uint32_t address, size;
        std::vector<uint8_t> data; // empty: zeroed
        bool code;
    };

    struct Image
    {
        uint32_t entry = 0, dataEnd = 0, stackSize = 0, smallData = 0, smallData2 = 0;
        uint64_t fingerprint = 0;
        uint32_t spareThunks = 0; // the first address after the imports' thunks
        std::vector<Segment> segments;
        std::vector<Import> imports; // the ones the executable refers to, by library then name
    };

    bool Link(const Rpx& rpx, Image& out, std::string& error);

    // What XenonRecomp and the compiler need, from a linked image.
    struct Translation
    {
        std::vector<uint8_t> elf;                               // the code window and its functions
        std::vector<std::pair<std::string, std::string>>
            files; // name, text: recomp.toml, switches.toml, the glue's C++
        std::vector<std::string> messages;                      // what the caller should print
        std::vector<std::string> missing; // the hooks this executable lacks, without the ones marked '?'
    };
    // `hooks`: the text of games/*/<id>/hooks.txt. A name this executable lacks is a message, never an error; the caller
    // decides about `missing`. "?name": a name only some versions have. After a line "[<fingerprint>]", "<name> <address>":
    // where that executable has it, for a game built without names.
    bool Translate(const Rpx& rpx, const Image& image, std::string_view hooks, Translation& out, std::string& error);

    // The functions' names, for a crash's report: sorted by address.
    struct FunctionName
    {
        uint32_t address, size;
        std::string_view name; // points into the Rpx
    };
    std::vector<FunctionName> FunctionNames(const Rpx& rpx);
} // namespace wiiu::loader
