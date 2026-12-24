#pragma once

// An Android ARMv7 shared library as its process sees it once loaded: its segments at a fixed address, its relocations
// applied, its imports given addresses. Formats: the ELF specification and "ELF for the ARM Architecture" (IHI 0044).
#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace armrecomp
{
    struct Range
    {
        uint32_t begin = 0, end = 0;
        bool Holds(uint32_t address) const { return address >= begin && address < end; }
    };

    struct Import
    {
        std::string name;
        uint32_t address = 0;
        bool data = false;
    };

    struct Image
    {
        uint32_t base = 0;
        std::vector<uint8_t> bytes; // from base, the zeroed data included
        uint32_t readOnlyEnd = 0; // what lies before it never changes: a load from there is a constant
        std::vector<Range> code; // the sections holding instructions, without the import stubs
        std::map<uint32_t, uint32_t> data; // within `code`, words the assembler marked as data: begin -> end
        std::map<uint32_t, uint32_t> sized; // the functions whose symbol has a size: begin -> end
        Range plt; // the import stubs
        std::map<uint32_t, std::string> functions; // known starts, with a name when the library exports one
        std::map<std::string, uint32_t> exports;
        std::set<uint32_t> pointers; // relocated words that hold an address in `code`
        uint32_t got = 0; // what the code adds to a local symbol's offset
        std::vector<uint32_t> initializers; // in call order
        std::vector<Import> imports; // by address; some may be an earlier library's
        std::map<uint32_t, std::string> linked; // the functions of earlier libraries it may call
        uint32_t codeBase = 0, codeEnd = 0; // the imported functions, then the image up to its last instruction
        uint32_t end = 0; // after the imported objects
        // Words that may be the address of a function (a program without relocations): a start when it reads as code.
        std::set<uint32_t> guesses;
        bool systemCalls = false; // svc goes to the host's kernel (a console's), not Linux's cacheflush

        bool IsCode(uint32_t address) const;
        bool InsideSymbolOf(
            uint32_t address, uint32_t from) const; // past the start of the sized function holding `from`
        bool Contains(uint32_t address, uint32_t size) const;
        uint32_t Word(uint32_t address) const; // throws outside the image
        const Import* FindImport(uint32_t address) const;
    };

    // Each imported object gets this much: the system library's own are smaller (__sF, three FILEs, is the largest).
    constexpr uint32_t ImportedObjectSize = 1024;

    // Throws std::runtime_error, with what is wrong, for anything but a 32-bit little-endian ARM shared library it can
    // place whole. `base` is page-aligned; the imported functions are just below it. A symbol comes from the first library
    // of `before` that has it, else from the system, at one address for all the libraries.
    Image LoadElf(std::span<const uint8_t> file, uint32_t base, std::span<const Image> before = {});

    // Where the library after this one goes: 64 KB are left for its imported functions.
    uint32_t BaseAfter(const Image& image);
}
