// Characters: the classes, and the wide ones (a wchar_t is 32 bits). The "C" locale, as bionic has it: multibyte text is
// UTF-8. The same answers on every host, whose own wide functions differ (16-bit wchar_t on Windows).
#include "guest.h"
#include <cstring>
#include <iterator>

using namespace android;

namespace
{
    constexpr uint32_t WideEof = 0xFFFFFFFF; // WEOF
    constexpr uint32_t Invalid = 0xFFFFFFFF, Incomplete = 0xFFFFFFFE; // (size_t)-1 and -2

    // bionic's wctype_t: these names, numbered from 1.
    constexpr const char* ClassNames[] = { "alnum", "alpha", "blank", "cntrl", "digit", "graph", "lower", "print",
        "punct", "space", "upper", "xdigit" };

    bool IsUpper(uint32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7); }
    bool IsLower(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 0xDF && c <= 0xFF && c != 0xF7); }
    // shortcut: past Latin-1, every printable character counts as a letter; enough for names and numbers.
    bool IsAlpha(uint32_t c) { return IsUpper(c) || IsLower(c) || (c > 0xFF && c != WideEof); }
    bool IsDigit(uint32_t c) { return c >= '0' && c <= '9'; }
    bool IsSpace(uint32_t c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
    bool IsControl(uint32_t c) { return c < 32 || (c >= 127 && c < 0xA0); }
    bool IsPrint(uint32_t c) { return !IsControl(c) && c != WideEof; }
    bool IsGraph(uint32_t c) { return IsPrint(c) && c != ' ' && c != 0xA0; }
    bool IsPunct(uint32_t c) { return IsGraph(c) && !IsAlpha(c) && !IsDigit(c); }
    bool IsHex(uint32_t c) { return IsDigit(c) || ((c | 32) >= 'a' && (c | 32) <= 'f'); }

    bool InClass(uint32_t c, uint32_t type)
    {
        switch (type)
        {
        case 1: return IsAlpha(c) || IsDigit(c);
        case 2: return IsAlpha(c);
        case 3: return c == ' ' || c == '\t';
        case 4: return IsControl(c);
        case 5: return IsDigit(c);
        case 6: return IsGraph(c);
        case 7: return IsLower(c);
        case 8: return IsPrint(c);
        case 9: return IsPunct(c);
        case 10: return IsSpace(c);
        case 11: return IsUpper(c);
        case 12: return IsHex(c);
        default: return false;
        }
    }
    uint32_t ToLower(uint32_t c) { return IsUpper(c) ? c + 32 : c; }
    uint32_t ToUpper(uint32_t c) { return IsLower(c) && c != 0xDF && c != 0xFF ? c - 32 : c; }
}

ANDROID_IMPORT(isalnum, [](int c) { return int(c >= 0 && c < 128 && InClass(uint32_t(c), 1)); })
ANDROID_IMPORT(isalpha, [](int c) { return int(c >= 0 && c < 128 && IsAlpha(uint32_t(c))); })
ANDROID_IMPORT(isspace, [](int c) { return int(c >= 0 && IsSpace(uint32_t(c))); })
ANDROID_IMPORT(isxdigit, [](int c) { return int(c >= 0 && IsHex(uint32_t(c))); })
ANDROID_IMPORT(tolower, [](int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; })

ANDROID_IMPORT(wctob, [](uint32_t c) { return c < 128 ? int(c) : -1; })
ANDROID_IMPORT(btowc, [](int c) { return c >= 0 && c < 128 ? uint32_t(c) : WideEof; })
ANDROID_IMPORT(wctype, [](const char* name) {
    for (uint32_t i = 0; i < std::size(ClassNames); i++)
        if (strcmp(name, ClassNames[i]) == 0)
            return i + 1;
    return 0u;
})
ANDROID_IMPORT(iswctype, [](uint32_t c, uint32_t type) { return int(InClass(c, type)); })
ANDROID_IMPORT(towlower, [](uint32_t c) { return ToLower(c); })
ANDROID_IMPORT(towupper, [](uint32_t c) { return ToUpper(c); })

ANDROID_IMPORT(wcslen, [](const uint32_t* text) {
    uint32_t count = 0;
    while (text[count] != 0)
        count++;
    return count;
})
ANDROID_IMPORT(wmemchr, [](const uint32_t* text, uint32_t c, uint32_t count) -> const uint32_t* {
    for (uint32_t i = 0; i < count; i++)
        if (text[i] == c)
            return text + i;
    return nullptr;
})
ANDROID_IMPORT(wmemcmp, [](const uint32_t* a, const uint32_t* b, uint32_t count) {
    for (uint32_t i = 0; i < count; i++)
        if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
    return 0;
})
ANDROID_IMPORT(wmemcpy, [](uint32_t* to, const uint32_t* from, uint32_t count) {
    memmove(to, from, size_t(count) * 4);
    return to;
})
ANDROID_IMPORT(wmemmove, [](uint32_t* to, const uint32_t* from, uint32_t count) {
    memmove(to, from, size_t(count) * 4);
    return to;
})
ANDROID_IMPORT(wmemset, [](uint32_t* to, uint32_t c, uint32_t count) {
    for (uint32_t i = 0; i < count; i++)
        to[i] = c;
    return to;
})

// shortcut: a sequence cut between two calls is not kept in the state; keep it there if a game feeds text in pieces.
ANDROID_IMPORT(mbrtowc, [](uint32_t* to, const uint8_t* from, uint32_t size, uint32_t) {
    if (from == nullptr)
        return 0u;
    if (size == 0)
        return Incomplete;
    const uint8_t first = from[0];
    const uint32_t length = first < 0x80 ? 1 : first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 0;
    if (length == 0 || first > 0xF4)
        return Invalid;
    if (size < length)
        return Incomplete;
    uint32_t c = length == 1 ? first : first & (0x7F >> length);
    for (uint32_t i = 1; i < length; i++)
    {
        if ((from[i] & 0xC0) != 0x80)
            return Invalid;
        c = c << 6 | (from[i] & 0x3F);
    }
    constexpr uint32_t Least[] = { 0, 0, 0x80, 0x800, 0x10000 };
    if (c < Least[length] || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        return Invalid;
    if (to != nullptr)
        *to = c;
    return c != 0 ? length : 0u;
})
ANDROID_IMPORT(wcrtomb, [](uint8_t* to, uint32_t c, uint32_t) {
    if (to == nullptr)
        return 1u;
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        return Invalid;
    const uint32_t length = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    constexpr uint8_t Lead[] = { 0, 0, 0xC0, 0xE0, 0xF0 };
    to[0] = length == 1 ? uint8_t(c) : uint8_t(Lead[length] | (c >> (6 * (length - 1))));
    for (uint32_t i = 1; i < length; i++)
        to[i] = uint8_t(0x80 | ((c >> (6 * (length - 1 - i))) & 0x3F));
    return length;
})
