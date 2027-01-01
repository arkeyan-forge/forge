#pragma once

// The translated function a host symbol names, for the crash report (platform_posix.cpp).
#include <cstddef>
#include <cstdint>
#include <cstring>

// The guest address in sub_XXXXXXXX, __imp__sub_XXXXXXXX or the C++ mangling of one (7 digits on the Wii U, whose
// names have no leading zero), 0 for any other symbol. Runs in the fault handler: no allocation.
inline uint32_t GuestAddressOfSymbol(const char* symbol)
{
    const char* name = symbol;
    size_t mangledLength = 0;
    if (symbol[0] == '_' && symbol[1] == 'Z')
        for (name += 2; *name >= '0' && *name <= '9'; name++)
            mangledLength = mangledLength * 10 + size_t(*name - '0');

    const char* digits = strstr(name, "sub_");
    if (digits == nullptr || (digits != name && (digits != name + 7 || strstr(name, "__imp__") != name)))
        return 0;
    digits += 4;
    const size_t count = strspn(digits, "0123456789ABCDEF");
    if (count != 7 && count != 8)
        return 0;
    // The name stops there; the compiler adds .cold, .part.0 and the like to the pieces of a function it splits.
    const char* end = digits + count;
    if (name != symbol ? size_t(end - name) != mangledLength : *end != '\0' && *end != '.')
        return 0;

    uint32_t address = 0;
    for (; digits != end; digits++)
        address = address * 16 + uint32_t(*digits <= '9' ? *digits - '0' : *digits - 'A' + 10);
    return address;
}
