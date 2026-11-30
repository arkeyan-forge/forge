#include "class_meta.h"
#include <algorithm>
#include <bit>

namespace classmeta
{
    namespace
    {
        constexpr uint32_t MetaName = 8, MetaFields = 0x14, FieldOffset = 0x10, FieldName = 0x1C, FieldShift = 0x28;
        constexpr uint32_t MaxFields = 256;

        bool IsGetMeta(uint32_t first, uint32_t second, uint32_t third, uint32_t& global)
        {
            // lis rN,high; lwz r3,low(rN); blr
            const uint32_t reg = (first >> 21) & 31;
            if (first >> 26 != 15 || ((first >> 16) & 31) != 0 || second >> 26 != 32 || ((second >> 21) & 31) != 3 ||
                ((second >> 16) & 31) != reg || third != 0x4E800020)
                return false;
            global = (first << 16) + uint32_t(int32_t(int16_t(second & 0xFFFF)));
            return true;
        }
    }

    uint32_t MetaOf(const Memory& memory, uint32_t object)
    {
        if (object == 0 || (object & 3) != 0)
            return 0;
        const uint32_t vtable = memory.Word(object);
        const uint32_t getMeta = vtable != 0 && (vtable & 3) == 0 ? memory.Word(vtable) : 0;
        if (getMeta == 0 || (getMeta & 3) != 0)
            return 0;
        uint32_t global = 0;
        if (!IsGetMeta(memory.Word(getMeta), memory.Word(getMeta + 4), memory.Word(getMeta + 8), global))
            return 0;
        return memory.Word(global);
    }

    std::string_view NameOf(const Memory& memory, uint32_t meta)
    {
        return meta != 0 ? memory.Text(memory.Word(meta + MetaName)) : std::string_view();
    }

    Field FieldOf(const Memory& memory, uint32_t meta, std::string_view name)
    {
        const uint32_t data = memory.Word(meta + MetaFields);
        const uint32_t count = data != 0 ? memory.Word(data - 4) / 4 : 0;
        for (uint32_t i = 0; i < std::min(count, MaxFields); ++i)
        {
            const uint32_t field = memory.Word(data + 4 * i);
            if (field != 0 && memory.Text(memory.Word(field + FieldName)) == name)
                return { memory.Word(field + FieldOffset) >> 16, memory.Word(field + FieldShift), true };
        }
        return {};
    }

    std::vector<uint32_t> Vtables(const Memory& memory, uint32_t begin, uint32_t end, std::string_view className)
    {
        std::vector<uint32_t> getMetas;
        for (uint32_t address = begin; address + 12 <= end && address >= begin; address += 4)
        {
            uint32_t global = 0;
            if (!IsGetMeta(memory.Word(address), memory.Word(address + 4), memory.Word(address + 8), global))
                continue;
            const uint32_t meta = memory.Word(global);
            if (meta != 0 && NameOf(memory, meta) == className)
                getMetas.push_back(address);
        }
        std::vector<uint32_t> vtables;
        if (getMetas.empty())
            return vtables;
        for (uint32_t address = begin; address + 4 <= end && address >= begin; address += 4)
            if (std::find(getMetas.begin(), getMetas.end(), memory.Word(address)) != getMetas.end())
                vtables.push_back(address);
        return vtables;
    }

    float Float(const Memory& memory, uint32_t address) { return std::bit_cast<float>(memory.Word(address)); }

    bool Bit(const Memory& memory, uint32_t object, Field field)
    {
        return field.shift < 32 && ((memory.Word(object + field.offset) >> field.shift) & 1) != 0;
    }
}
