#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

// The global level script's objects as Trap Team keeps them in memory (games/trap-team/trapteam/docs/complete_save.md):
// a structure's members are a list at +0x18 (count +8, items +0x14), a name points one character into its text (+8), a
// number's value is at +0x20, a reference's target at +0x1C.
namespace trapteam::script
{
    constexpr uint32_t ListCount = 8, ListItems = 0x14, ListDefinition = 0x18;
    constexpr uint32_t StructureVtable = 0x8210B5F0, StructureDefinitionVtable = 0x8210B510, NumberVtable = 0x82109360;
    constexpr uint32_t MacroVtable = 0x8210AEF8, ReferenceVtable = 0x821095A8;
    constexpr uint32_t StructureMembers = 0x18, NumberValue = 0x20, ReferenceTarget = 0x1C, SetStorage = 0x18;

    // A guest word, 0 outside the heap and the image.
    uint32_t W(uint32_t a);
    // The name a script object points to at `at` (one character into its text), empty if none.
    std::string_view NameAt(uint32_t object, uint32_t at);
    // A script object's name (+8), empty if none.
    inline std::string_view NameOf(uint32_t object) { return NameAt(object, 8); }
    // A structure's member by name, 0 if none.
    uint32_t Member(uint32_t structure, std::string_view name);
    inline uint32_t Target(uint32_t reference) { return W(reference + ReferenceTarget); }
    inline uint32_t Value(uint32_t number) { return W(number + NumberValue); }
    // A set's item `index` (0 past its end).
    uint32_t Item(uint32_t set, uint32_t index);

    // A structure (or another object, by its vtable) of the global script, by name: found by a heap scan on a thread of
    // its own, started by the first Get; Get gives 0 until then, and checks the name each time (the search starts again
    // if it moved).
    class Global
    {
    public:
        explicit constexpr Global(std::string_view name, uint32_t vtable = StructureVtable)
            : m_name(name), m_vtable(vtable)
        {}
        uint32_t Get();

    private:
        std::string_view m_name;
        uint32_t m_vtable;
        std::atomic<uint32_t> m_at{ 0 };
        std::atomic<bool> m_searching{ false };
    };
}
