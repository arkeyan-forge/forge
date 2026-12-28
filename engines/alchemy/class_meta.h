#pragma once

// Alchemy's class metadata as the menu readers see it (juice_menu.h, gui_menu.h): every object's vtable starts with
// getMeta ("lis rN; lwz r3,lo(rN); blr", loading the class's metadata from a global); the metadata holds the class's
// name at +8 and its fields at +0x14 (the list's size in bytes in the word before it); a field holds its offset in the
// high half of +0x10, its name at +0x1C and a bit field's shift at +0x28. So a reader finds a class and its fields by
// name, with no game address. Plain C++ over a Memory, which the tests fake.
#include <cstdint>
#include <string_view>
#include <vector>

namespace classmeta
{
    // Guest memory as the readers see it.
    class Memory
    {
    public:
        virtual ~Memory() = default;
        // The big-endian word at `address`, 0 where there is no guest memory.
        virtual uint32_t Word(uint32_t address) const = 0;
        // The NUL-terminated text at `address` (up to a length the memory sets, 64 characters or more), empty where
        // there is none.
        virtual std::string_view Text(uint32_t address) const = 0;
    };

    struct Field
    {
        uint32_t offset = 0, shift = 0;
        bool found = false;
    };

    // The object's class metadata, 0 when `object` is not an Alchemy object.
    uint32_t MetaOf(const Memory& memory, uint32_t object);
    // The class's name.
    std::string_view NameOf(const Memory& memory, uint32_t meta);
    // The class's field of that name (found false when it has none).
    Field FieldOf(const Memory& memory, uint32_t meta, std::string_view name);
    // The vtables of the class of that name in the image's words [begin, end): its getMeta is the first entry of each.
    // Empty until the game has registered its classes.
    std::vector<uint32_t> Vtables(const Memory& memory, uint32_t begin, uint32_t end, std::string_view className);
    float Float(const Memory& memory, uint32_t address);
    // The bit field `field` of `object` is set.
    bool Bit(const Memory& memory, uint32_t object, Field field);
}
