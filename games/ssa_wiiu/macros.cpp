// The hook of the macros, and their arguments. The disc's classes have no table of fields to read the places from: they
// are the executable's own.
#include "macros.h"
#include "alchemy/wiiu/engine.h"
#include "host/cheats.h"

namespace
{
    // igNamedObject's name; a macro's list of arguments; ValueInfo's number (whole or not, by its type) and
    // ScriptReference's object.
    constexpr uint32_t Name = 8, MacroArguments = 0x30, NumberType = 0x1C, Number = 0x20, Object = 0x1C;
    // ScriptStructure's members and definition; a definition's first operation, script and length; the name (a plain text)
    // and the place an operation declares.
    constexpr uint32_t StructureMembers = 0x18, StructureType = 0x1C, DefinitionStart = 0x28, DefinitionScript = 0x2C,
                       DefinitionLength = 0x1A, DeclaredName = 0x1C, DeclaredPlace = 0x28;

    bool IsFloat(uint32_t argument)
    {
        return g_memory.Read<uint32_t>(argument + NumberType) ==
               alchemy::Global("_Meta__Q2_9tfbScript16FloatMeasurement");
    }
}

std::string_view macros::NameOf(uint32_t object)
{
    return object != 0 ? alchemy::Text(g_memory.Read<uint32_t>(object + Name)) : std::string_view();
}

uint32_t macros::Argument(uint32_t macro, std::string_view name)
{
    const uint32_t list = g_memory.Read<uint32_t>(macro + MacroArguments);
    const uint32_t count = list != 0 ? g_memory.Read<uint32_t>(list + ListCount) : 0;
    for (uint32_t i = 0; i < count; i++)
        if (const uint32_t argument = g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(list + ListData) + i * 4);
            NameOf(argument) == name)
            return argument;
    return 0;
}

double macros::Value(uint32_t argument)
{
    if (argument == 0)
        return 0;
    return IsFloat(argument) ? g_memory.Read<float>(argument + Number) : g_memory.Read<int32_t>(argument + Number);
}
void macros::SetValue(uint32_t argument, double value)
{
    if (argument == 0)
        return;
    if (IsFloat(argument))
        g_memory.Write<float>(argument + Number, float(value));
    else
        g_memory.Write<int32_t>(argument + Number, int32_t(value));
}
uint32_t macros::Referred(uint32_t argument) { return argument != 0 ? g_memory.Read<uint32_t>(argument + Object) : 0; }

uint32_t macros::Member(uint32_t structure, std::string_view name)
{
    const uint32_t definition = structure != 0 ? g_memory.Read<uint32_t>(structure + StructureType) : 0;
    const uint32_t members = structure != 0 ? g_memory.Read<uint32_t>(structure + StructureMembers) : 0;
    if (definition == 0 || members == 0)
        return 0;
    const uint32_t script = g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(definition + DefinitionScript) + ListData);
    const uint32_t operations = g_memory.Read<uint32_t>(script + ListData);
    const uint32_t first = g_memory.Read<uint32_t>(definition + DefinitionStart);
    for (uint32_t i = first, end = first + g_memory.Read<uint16_t>(definition + DefinitionLength); i < end; i++)
    {
        const uint32_t declared = g_memory.Read<uint32_t>(operations + i * 4);
        const uint32_t place = g_memory.Read<uint32_t>(declared + DeclaredPlace);
        if (place < g_memory.Read<uint32_t>(members + ListCount) &&
            alchemy::GuestString(g_memory.Read<uint32_t>(declared + DeclaredName)) == name)
            return g_memory.Read<uint32_t>(g_memory.Read<uint32_t>(members + ListData) + place * 4);
    }
    return 0;
}

// (macro): every call of one, its arguments bound.
WIIU_ORIGINAL(execute__Q2_9tfbScript13OpDefineMacroCFv);
WIIU_HOOK(execute__Q2_9tfbScript13OpDefineMacroCFv)
{
    const uint32_t macro = ctx.r3.u32;
    const std::string_view name = macros::NameOf(macro);
    if (cheats::Active() != 0 || cheats::ActiveMultiplier() > 1)
        macros::CheatsCalled(macro, name);
    macros::AwardsCalled(macro, name);
    WIIU_CALL_ORIGINAL(execute__Q2_9tfbScript13OpDefineMacroCFv);
}
