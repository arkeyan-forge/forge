#include "script_objects.h"
#include "memory.h"
#include <chrono>
#include <cstring>
#include <thread>

namespace trapteam::script
{
    uint32_t W(uint32_t a) { return a >= 0x40000000u && a < 0xE0000000u ? g_memory.Read<uint32_t>(a) : 0; }

    std::string_view NameAt(uint32_t object, uint32_t at)
    {
        const uint32_t text = W(object + at);
        if (text < 0x40000001u || text >= 0xE0000000u)
            return {};
        const char* s = static_cast<const char*>(g_memory.Translate(text - 1));
        return std::string_view(s, strnlen(s, 64));
    }

    uint32_t Member(uint32_t structure, std::string_view name)
    {
        const uint32_t members = W(structure + StructureMembers), items = W(members + ListItems);
        for (uint32_t i = 0, n = W(members + ListCount); i < n && i < 96; i++)
            if (const uint32_t m = W(items + 4 * i); NameOf(m) == name)
                return m;
        return 0;
    }

    uint32_t Item(uint32_t set, uint32_t index)
    {
        const uint32_t storage = W(set + SetStorage);
        return index < W(storage + ListCount) ? W(W(storage + ListItems) + 4 * index) : 0;
    }

    uint32_t Global::Get()
    {
        const uint32_t at = m_at.load();
        if (at != 0 && W(at) == m_vtable && NameOf(at) == m_name)
            return at;
        m_at = 0;
        if (!m_searching.exchange(true))
            std::thread([this] {
                while (true)
                {
                    uint32_t found = 0;
                    g_physicalHeap.ForEachAllocation([&](uint32_t b, uint32_t size) {
                        const uint32_t begin = 0xA0000000u | b;
                        for (uint32_t off = 0; found == 0 && off + 0x24 <= size; off += 4)
                            if (W(begin + off) == m_vtable && NameOf(begin + off) == m_name)
                                found = begin + off;
                    });
                    if (found != 0)
                    {
                        m_at = found;
                        m_searching = false;
                        return;
                    }
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                }
            }).detach();
        return 0;
    }
}
