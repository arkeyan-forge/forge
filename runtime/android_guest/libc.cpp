// Android's C library (bionic), as far as games import it: strings, numbers, memory, time, and GCC's helpers. The
// files are in files.cpp, the threads in threads.cpp.
#include "guest.h"
#include "host/pause.h"
#include "opensl.h"
#include "guest_stdio.h"
#include "host/log_problem.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cxxabi.h>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

// The game's own format strings, taken apart and checked before each use.
#pragma clang diagnostic ignored "-Wformat-nonliteral"

using namespace android;

// ---- Memory
ANDROID_IMPORT(malloc, [](uint32_t size) { return Allocate(size); })
ANDROID_IMPORT(calloc, [](uint32_t count, uint32_t size) {
    const uint64_t bytes = uint64_t(count) * size;
    return bytes <= UINT32_MAX ? AllocateZeroed(uint32_t(bytes)) : 0;
})
ANDROID_IMPORT(realloc, [](uint32_t address, uint32_t size) { return Reallocate(address, size); })
ANDROID_IMPORT(free, [](uint32_t address) { Free(address); })
ANDROID_IMPORT(memalign, [](uint32_t alignment, uint32_t size) { return AllocateAligned(alignment, size); })
ANDROID_IMPORT(dlmalloc_usable_size, [](uint32_t address) { return AllocationSize(address); })
ANDROID_IMPORT(_Znwj, [](uint32_t size) { return Allocate(size); })
ANDROID_IMPORT(_Znaj, [](uint32_t size) { return Allocate(size); })
ANDROID_IMPORT(_ZdlPv, [](uint32_t address) { Free(address); })
ANDROID_IMPORT(_ZdaPv, [](uint32_t address) { Free(address); })

ANDROID_IMPORT(memcpy, [](uint8_t* to, const uint8_t* from, uint32_t size) {
    memmove(to, from, size); // some games overlap them, which bionic's copy forgives
    return to;
})
ANDROID_IMPORT(memmove, [](uint8_t* to, const uint8_t* from, uint32_t size) {
    memmove(to, from, size);
    return to;
})
ANDROID_IMPORT(memset, [](uint8_t* to, int value, uint32_t size) {
    memset(to, value, size);
    return to;
})
ANDROID_IMPORT(memcmp, [](const uint8_t* a, const uint8_t* b, uint32_t size) { return memcmp(a, b, size); })
ANDROID_IMPORT(memchr, [](const uint8_t* text, int value, uint32_t size) {
    return static_cast<const uint8_t*>(memchr(text, value, size));
})
ANDROID_IMPORT(memmem, [](const uint8_t* text, uint32_t size, const uint8_t* what, uint32_t length) {
    const uint8_t* found = std::search(text, text + size, what, what + length);
    return found != text + size || length == 0 ? found : nullptr;
})

// ---- Strings
namespace
{
    int CompareWithoutCase(const char* a, const char* b, uint32_t count)
    {
        auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + 32 : int(uint8_t(c)); };
        for (uint32_t i = 0; i < count; i++)
        {
            const int difference = lower(a[i]) - lower(b[i]);
            if (difference != 0 || a[i] == 0)
                return difference;
        }
        return 0;
    }
}
ANDROID_IMPORT(strlen, [](const char* text) { return uint32_t(strlen(text)); })
ANDROID_IMPORT(strcmp, [](const char* a, const char* b) { return strcmp(a, b); })
ANDROID_IMPORT(strncmp, [](const char* a, const char* b, uint32_t count) { return strncmp(a, b, count); })
ANDROID_IMPORT(strcasecmp, [](const char* a, const char* b) { return CompareWithoutCase(a, b, UINT32_MAX); })
ANDROID_IMPORT(strncasecmp, [](const char* a, const char* b, uint32_t n) { return CompareWithoutCase(a, b, n); })
ANDROID_IMPORT(strcpy, [](char* to, const char* from) { return strcpy(to, from); })
ANDROID_IMPORT(strncpy, [](char* to, const char* from, uint32_t count) { return strncpy(to, from, count); })
ANDROID_IMPORT(strlcpy, [](char* to, const char* from, uint32_t size) {
    const size_t length = strlen(from);
    if (size != 0)
    {
        const size_t count = std::min<size_t>(length, size - 1);
        memcpy(to, from, count);
        to[count] = 0;
    }
    return uint32_t(length);
})
ANDROID_IMPORT(strcat, [](char* to, const char* from) { return strcat(to, from); })
ANDROID_IMPORT(strncat, [](char* to, const char* from, uint32_t count) { return strncat(to, from, count); })
ANDROID_IMPORT(strchr, [](const char* text, int c) { return static_cast<const char*>(strchr(text, c)); })
ANDROID_IMPORT(strrchr, [](const char* text, int c) { return static_cast<const char*>(strrchr(text, c)); })
ANDROID_IMPORT(strstr, [](const char* text, const char* what) { return static_cast<const char*>(strstr(text, what)); })
ANDROID_IMPORT(strpbrk, [](const char* text, const char* set) { return static_cast<const char*>(strpbrk(text, set)); })
ANDROID_IMPORT(strspn, [](const char* text, const char* set) { return uint32_t(strspn(text, set)); })
ANDROID_IMPORT(strcspn, [](const char* text, const char* set) { return uint32_t(strcspn(text, set)); })
ANDROID_IMPORT(strdup, [](const char* text) { return CopyString(text); })
ANDROID_IMPORT(strtok, [](char* text, const char* separators) -> char* {
    thread_local char* next;
    char* token = text != nullptr ? text : next;
    if (token == nullptr)
        return nullptr;
    token += strspn(token, separators);
    char* end = token + strcspn(token, separators);
    next = *end != 0 ? end + 1 : nullptr;
    *end = 0;
    return end != token ? token : nullptr;
})
ANDROID_IMPORT(strerror, [](int error) {
    static const uint32_t text = Allocate(64);
    snprintf(Host<char>(text), 64, "error %d", error);
    return text;
})
ANDROID_IMPORT(strerror_r, [](int error, char* buffer, uint32_t size) {
    snprintf(buffer, size, "error %d", error);
    return 0;
})
ANDROID_IMPORT(atoi, [](const char* text) { return int32_t(strtol(text, nullptr, 10)); })
ANDROID_IMPORT(atol, [](const char* text) { return int32_t(strtol(text, nullptr, 10)); })
// div_t comes back in memory: AAPCS returns a composite of more than 4 bytes through r0.
ANDROID_IMPORT(div, [](int32_t* to, int32_t a, int32_t b) {
    to[0] = a / b;
    to[1] = a % b;
})
ANDROID_IMPORT(strtol, [](const char* text, uint32_t* end, int radix) {
    char* stop;
    const long long value = strtoll(text, &stop, radix); // a long is 32 bits here, and saturates
    if (end != nullptr)
        *end = Guest(stop);
    return int32_t(std::clamp<long long>(value, INT32_MIN, INT32_MAX));
})
ANDROID_IMPORT(strtoul, [](const char* text, uint32_t* end, int radix) {
    char* stop;
    const unsigned long long value = strtoull(text, &stop, radix);
    if (end != nullptr)
        *end = Guest(stop);
    // A minus sign wraps, as C says; past 32 bits saturates.
    const bool negative = value >= 0xFFFFFFFF00000000ull;
    return value > UINT32_MAX && !negative ? UINT32_MAX : uint32_t(value);
})
ANDROID_IMPORT(strtod, [](const char* text, uint32_t* end) {
    char* stop;
    const double value = strtod(text, &stop);
    if (end != nullptr)
        *end = Guest(stop);
    return value;
})
ANDROID_IMPORT(setlocale, [](int, const char*) {
    static const uint32_t name = CopyString("C");
    return name;
})
// A wchar_t is 32 bits.
ANDROID_IMPORT(wcscmp, [](const uint32_t* a, const uint32_t* b) {
    while (*a != 0 && *a == *b)
        a++, b++;
    return *a < *b ? -1 : *a > *b;
})
ANDROID_IMPORT(wcstombs, [](char* to, const uint32_t* from, uint32_t size) {
    uint32_t count = 0;
    for (; from[count] != 0 && (to == nullptr || count < size); count++)
        if (to != nullptr)
            to[count] = char(from[count]);
    if (to != nullptr && count < size)
        to[count] = 0;
    return count;
})

// ---- Mathematics
#define ANDROID_MATH1(name)                                                                                            \
    ANDROID_IMPORT(name, [](double x) { return std::name(x); })                                                        \
    ANDROID_IMPORT(name##f, [](float x) { return std::name(x); })
#define ANDROID_MATH2(name)                                                                                            \
    ANDROID_IMPORT(name, [](double x, double y) { return std::name(x, y); })                                           \
    ANDROID_IMPORT(name##f, [](float x, float y) { return std::name(x, y); })
ANDROID_MATH1(acos)
ANDROID_MATH1(asin)
ANDROID_MATH1(atan)
ANDROID_MATH1(cos)
ANDROID_MATH1(exp)
ANDROID_MATH1(sqrt)
ANDROID_MATH1(log)
ANDROID_MATH1(sin)
ANDROID_MATH1(tan)
ANDROID_MATH1(floor)
ANDROID_MATH1(ceil)
ANDROID_MATH1(log10)
ANDROID_MATH1(trunc)
ANDROID_MATH1(round)
ANDROID_MATH1(cosh)
ANDROID_MATH1(sinh)
ANDROID_MATH1(tanh)
ANDROID_MATH2(atan2)
ANDROID_MATH2(fmod)
ANDROID_MATH2(pow)
ANDROID_IMPORT(rint, [](double x) { return std::nearbyint(x); })
ANDROID_IMPORT(ldexp, [](double x, int power) { return std::ldexp(x, power); })
ANDROID_IMPORT(ldexpf, [](float x, int power) { return std::ldexp(x, power); })
namespace
{
    int32_t Classify(double x) // bionic's FP_INFINITE, FP_NAN, FP_NORMAL, FP_SUBNORMAL, FP_ZERO
    {
        switch (std::fpclassify(x))
        {
        case FP_INFINITE: return 0x01;
        case FP_NAN: return 0x02;
        case FP_SUBNORMAL: return 0x08;
        case FP_ZERO: return 0x10;
        default: return 0x04;
        }
    }
}
ANDROID_IMPORT(__fpclassifyd, [](double x) { return Classify(x); })
ANDROID_IMPORT(__fpclassifyf, [](float x) { return Classify(x); })
ANDROID_IMPORT(modff, [](float x, float* whole) { return std::modf(x, whole); })

// ---- The compiler's helpers (IHI 0043). A conversion out of range saturates, as VFP's does.
namespace
{
    template <typename Q>
    struct Quotient
    {
        Q quotient, remainder;
    };
    // Division by zero: GCC's helper gives 0 here, and the dividend as the remainder.
    template <typename T>
    Quotient<T> Divide(T a, T b)
    {
        if (b == 0)
            return { 0, a };
        if constexpr (std::is_signed_v<T>)
            if (b == -1)
                return { T(-std::make_unsigned_t<T>(a)), 0 };
        return { T(a / b), T(a % b) };
    }
    void DivideLong(ArmContext& ctx, auto a, decltype(a) b)
    {
        const auto result = Divide(a, b);
        ctx.r[0] = uint32_t(uint64_t(result.quotient));
        ctx.r[1] = uint32_t(uint64_t(result.quotient) >> 32);
        ctx.r[2] = uint32_t(uint64_t(result.remainder));
        ctx.r[3] = uint32_t(uint64_t(result.remainder) >> 32);
    }
}
ANDROID_IMPORT(__aeabi_idiv, [](int32_t a, int32_t b) { return Divide(a, b).quotient; })
ANDROID_IMPORT(__aeabi_uidiv, [](uint32_t a, uint32_t b) { return Divide(a, b).quotient; })
// r0 the quotient, r1 the remainder.
ANDROID_IMPORT(__aeabi_idivmod, [](int32_t a, int32_t b) {
    const auto result = Divide(a, b);
    return uint64_t(uint32_t(result.quotient)) | uint64_t(uint32_t(result.remainder)) << 32;
})
ANDROID_IMPORT(__aeabi_uidivmod, [](uint32_t a, uint32_t b) {
    const auto result = Divide(a, b);
    return result.quotient | uint64_t(result.remainder) << 32;
})
ARM_FUNC(imp___aeabi_ldivmod)
{
    (void)base;
    DivideLong(ctx, int64_t(ctx.r[0] | uint64_t(ctx.r[1]) << 32), int64_t(ctx.r[2] | uint64_t(ctx.r[3]) << 32));
}
ARM_FUNC(imp___aeabi_uldivmod)
{
    (void)base;
    DivideLong(ctx, ctx.r[0] | uint64_t(ctx.r[1]) << 32, ctx.r[2] | uint64_t(ctx.r[3]) << 32);
}
ANDROID_IMPORT(__aeabi_dadd, [](double a, double b) { return a + b; })
ANDROID_IMPORT(__aeabi_dsub, [](double a, double b) { return a - b; })
ANDROID_IMPORT(__aeabi_dmul, [](double a, double b) { return a * b; })
ANDROID_IMPORT(__aeabi_fadd, [](float a, float b) { return a + b; })
ANDROID_IMPORT(__aeabi_fsub, [](float a, float b) { return a - b; })
ANDROID_IMPORT(__aeabi_fmul, [](float a, float b) { return a * b; })
ANDROID_IMPORT(__aeabi_fdiv, [](float a, float b) { return a / b; })
ANDROID_IMPORT(__aeabi_dcmplt, [](double a, double b) { return int(a < b); })
ANDROID_IMPORT(__aeabi_dcmpgt, [](double a, double b) { return int(a > b); })
ANDROID_IMPORT(__aeabi_fcmplt, [](float a, float b) { return int(a < b); })
ANDROID_IMPORT(__aeabi_fcmple, [](float a, float b) { return int(a <= b); })
ANDROID_IMPORT(__aeabi_fcmpgt, [](float a, float b) { return int(a > b); })
ANDROID_IMPORT(__aeabi_fcmpge, [](float a, float b) { return int(a >= b); })
ANDROID_IMPORT(__aeabi_fcmpeq, [](float a, float b) { return int(a == b); })
ANDROID_IMPORT(__aeabi_i2d, [](int32_t a) { return double(a); })
ANDROID_IMPORT(__aeabi_ui2d, [](uint32_t a) { return double(a); })
ANDROID_IMPORT(__aeabi_i2f, [](int32_t a) { return float(a); })
ANDROID_IMPORT(__aeabi_ui2f, [](uint32_t a) { return float(a); })
ANDROID_IMPORT(__aeabi_l2f, [](int64_t a) { return float(a); })
ANDROID_IMPORT(__aeabi_ul2f, [](uint64_t a) { return float(a); })
ANDROID_IMPORT(__aeabi_f2d, [](float a) { return double(a); })
ANDROID_IMPORT(__aeabi_d2f, [](double a) { return float(a); })
ANDROID_IMPORT(__aeabi_d2iz, [](double a) { return arm::ToInt<int32_t>(a); })
ANDROID_IMPORT(__aeabi_d2uiz, [](double a) { return arm::ToInt<uint32_t>(a); })
ANDROID_IMPORT(__aeabi_f2uiz, [](float a) { return arm::ToInt<uint32_t>(a); })

// ---- The C++ library
ANDROID_IMPORT(__aeabi_unwind_cpp_pr0, []() { return 9; }) // _URC_FAILURE: nothing unwinds the guest's stack
ANDROID_IMPORT(__aeabi_unwind_cpp_pr1, []() { return 9; })
ANDROID_IMPORT(_Unwind_Backtrace, []() { return 5; }) // _URC_END_OF_STACK
ANDROID_IMPORT(_Unwind_VRS_Get, []() { return 1; })
// The process ends without running the destructors.
ANDROID_IMPORT(__aeabi_atexit, []() { return 0; })
ANDROID_IMPORT(__cxa_atexit, []() { return 0; })
ANDROID_IMPORT(__cxa_finalize, []() {})
ARM_FUNC(imp___cxa_pure_virtual)
{
    (void)base;
    Log("a pure virtual function was called");
    ArmTrap(ctx, ctx.r[14]);
}
ANDROID_IMPORT(__cxa_demangle, [](const char* name, uint32_t buffer, uint32_t* length, int32_t* status) {
    int result = 0;
    char* text = abi::__cxa_demangle(name, nullptr, nullptr, &result);
    uint32_t guest = 0;
    if (text != nullptr)
    {
        guest = Reallocate(buffer, uint32_t(strlen(text)) + 1);
        strcpy(Host<char>(guest), text);
        if (length != nullptr)
            *length = uint32_t(strlen(text)) + 1;
        free(text);
    }
    if (status != nullptr)
        *status = result;
    return guest;
})

// ---- Time, and the system
namespace
{
    // bionic's struct tm: the nine fields, then the zone's offset and name.
    struct GuestTm
    {
        int32_t fields[9];
        int32_t offset;
        uint32_t zone;
    };
    uint32_t StoreTime(const tm& t, uint32_t address = 0)
    {
        static const uint32_t shared = AllocateZeroed(sizeof(GuestTm));
        static const uint32_t zone = CopyString("UTC");
        address = address != 0 ? address : shared;
        *Host<GuestTm>(address) = {
            { t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday, t.tm_mon, t.tm_year, t.tm_wday, t.tm_yday, t.tm_isdst }, 0, zone
        };
        return address;
    }
    std::mutex g_timeMutex; // localtime and gmtime fill one static struct
    void SplitTime(std::chrono::nanoseconds since, int32_t* to, int32_t unit)
    {
        to[0] = int32_t(since.count() / 1000000000);
        to[1] = int32_t(since.count() % 1000000000 / unit);
    }
    std::chrono::nanoseconds Now() { return std::chrono::system_clock::now().time_since_epoch(); }
}
ANDROID_IMPORT(time, [](int32_t* to) {
    const int32_t now = int32_t(Now() / std::chrono::seconds(1));
    if (to != nullptr)
        *to = now;
    return now;
})
ANDROID_IMPORT(gettimeofday, [](int32_t* to, uint32_t) {
    if (to != nullptr)
        SplitTime(Now(), to, 1000);
    return 0;
})
ANDROID_IMPORT(clock_getres, [](int, int32_t* to) {
    if (to != nullptr)
        to[0] = 0, to[1] = 1; // a nanosecond
    return 0;
})
ANDROID_IMPORT(clock_gettime, [](int clock, int32_t* to) {
    // 0 is CLOCK_REALTIME; the others count from some start, here the system's, and stand still with the paused game.
    SplitTime(clock == 0 ? Now()
                         : std::chrono::nanoseconds(hostpause::Steady(uint64_t(
                               std::chrono::nanoseconds(std::chrono::steady_clock::now().time_since_epoch()).count()))),
        to, 1);
    return 0;
})
ANDROID_IMPORT(localtime, [](const int32_t* time) {
    const time_t value = *time;
    const tm* t = localtime(&value); // NOLINT(concurrency-mt-unsafe)
    return t != nullptr ? StoreTime(*t) : 0;
})
ANDROID_IMPORT(gmtime, [](const int32_t* time) {
    const time_t value = *time;
    const tm* t = gmtime(&value); // NOLINT(concurrency-mt-unsafe)
    return t != nullptr ? StoreTime(*t) : 0;
})
// The reentrant ones: the host's own copy is read at once, under one lock, then written to the caller's.
ANDROID_IMPORT(localtime_r, [](const int32_t* time, GuestTm* to) {
    std::lock_guard lock(g_timeMutex);
    const time_t value = *time;
    const tm* t = localtime(&value); // NOLINT(concurrency-mt-unsafe)
    return t != nullptr ? StoreTime(*t, Guest(to)) : 0;
})
ANDROID_IMPORT(gmtime_r, [](const int32_t* time, GuestTm* to) {
    std::lock_guard lock(g_timeMutex);
    const time_t value = *time;
    const tm* t = gmtime(&value); // NOLINT(concurrency-mt-unsafe)
    return t != nullptr ? StoreTime(*t, Guest(to)) : 0;
})
ANDROID_IMPORT(difftime, [](int32_t end, int32_t start) { return double(end) - double(start); })
ANDROID_IMPORT(mktime, [](GuestTm* time) {
    tm t{};
    t.tm_sec = time->fields[0], t.tm_min = time->fields[1], t.tm_hour = time->fields[2], t.tm_mday = time->fields[3];
    t.tm_mon = time->fields[4], t.tm_year = time->fields[5], t.tm_isdst = time->fields[8];
    return int32_t(mktime(&t));
})
// One conversion at a time, and only those every host knows: Windows' C library stops the process on one it does not.
ANDROID_IMPORT(strftime, [](char* to, uint32_t size, const char* format, const GuestTm* time) {
    tm t{};
    t.tm_sec = time->fields[0], t.tm_min = time->fields[1], t.tm_hour = time->fields[2], t.tm_mday = time->fields[3];
    t.tm_mon = time->fields[4], t.tm_year = time->fields[5], t.tm_wday = time->fields[6], t.tm_yday = time->fields[7];
    t.tm_isdst = time->fields[8];
    std::string text;
    for (const char* c = format; *c != 0; c++)
    {
        if (*c != '%' || c[1] == 0 || std::string_view("aAbBdeHIjmMpSyY%").find(c[1]) == std::string_view::npos)
        {
            text += *c;
            continue;
        }
        char one[64];
        const char conversion[3] = { '%', *++c, 0 };
        text.append(one, strftime(one, sizeof(one), conversion, &t));
    }
    if (text.size() >= size)
        return 0u;
    memcpy(to, text.c_str(), text.size() + 1);
    return uint32_t(text.size());
})
ANDROID_IMPORT(__errno, []() { return Current().errorNumber; })
ANDROID_IMPORT(bsd_signal, []() { return 0; })
ANDROID_IMPORT(sysconf, [](int name) {
    switch (name)
    {
    case 0x27:
    case 0x28: return 0x1000; // the page size
    case 0x60:
    case 0x61: return 4; // the processors: what the phones of the time had
    case 0x62:
    case 0x63: return 0x40000; // the pages of memory, all free: 1 GB
    default: Log("sysconf(%X)", unsigned(name)); return -1;
    }
})
namespace
{
    // POSIX's 48-bit generator, so that a seed gives the game the same numbers as on a phone.
    std::mutex g_randomMutex;
    uint64_t g_random = 0x1234ABCD330E;
}
ANDROID_IMPORT(srand48, [](int32_t seed) {
    std::lock_guard lock(g_randomMutex);
    g_random = uint64_t(uint32_t(seed)) << 16 | 0x330E;
})
ANDROID_IMPORT(lrand48, []() {
    std::lock_guard lock(g_randomMutex);
    g_random = (g_random * 0x5DEECE66D + 0xB) & 0xFFFFFFFFFFFF;
    return uint32_t(g_random >> 17);
})
ARM_FUNC(imp_abort)
{
    (void)base;
    Log("the game called abort");
    ArmTrap(ctx, ctx.r[14]);
}
ARM_FUNC(imp___stack_chk_fail)
{
    (void)base;
    Log("the game found its stack damaged");
    ArmTrap(ctx, ctx.r[14]);
}
ANDROID_IMPORT(exit, [](int code) {
    Log("the game exits (%d)", code);
    LogExit(code);
})
ANDROID_IMPORT(_exit, [](int code) {
    Log("the game exits (%d)", code);
    LogExit(code);
})
namespace
{
    constexpr uint32_t SoundLibrary = 1;

    // A translated library's handle is this plus its order among the exports' libraries.
    constexpr uint32_t FirstLibrary = 2;
    const char* TranslatedLibrary(uint32_t handle)
    {
        const char* library = nullptr;
        uint32_t next = FirstLibrary;
        for (const ArmExport* e = g_armExports; e->name != nullptr; e++)
            if (library == nullptr || strcmp(library, e->library) != 0) // each library's exports come together
            {
                library = e->library;
                if (next++ == handle)
                    return library;
            }
        return nullptr;
    }
    uint32_t TranslatedSymbol(uint32_t handle, const char* name)
    {
        const char* library = TranslatedLibrary(handle);
        return library != nullptr ? android::Export(library, name) : 0;
    }

    // The host's own libraries: handles from here down, below any translated library's.
    constexpr uint32_t HostLibraries = 0x7FFF0000;
    struct HostLibrary
    {
        std::string name;
        uint32_t (*symbol)(const char*);
    };
    std::vector<HostLibrary>& HostLibraryList()
    {
        static std::vector<HostLibrary> libraries;
        return libraries;
    }
    // "dir/libname.so", "name.so" and "name" all name "name".
    std::string_view LibraryStem(std::string_view file)
    {
        if (const size_t slash = file.rfind('/'); slash != std::string_view::npos)
            file.remove_prefix(slash + 1);
        if (file.starts_with("lib"))
            file.remove_prefix(3);
        if (file.ends_with(".so"))
            file.remove_suffix(3);
        return file;
    }
}
void android::AddHostLibrary(const char* name, uint32_t (*symbol)(const char*))
{
    HostLibraryList().push_back({ std::string(LibraryStem(name)), symbol });
}
uint32_t android::Export(const char* library, const char* name)
{
    for (const ArmExport* e = g_armExports; e->name != nullptr; e++)
        if (strcmp(e->library, library) == 0 && strcmp(e->name, name) == 0)
            return e->guest;
    return 0;
}
ANDROID_IMPORT(dlopen, [](const char* name, int) {
    if (name != nullptr && strcmp(name, opensl::Library) == 0)
        return SoundLibrary;
    if (name != nullptr)
    {
        const char* slash = strrchr(name, '/');
        const char* file = slash != nullptr ? slash + 1 : name;
        for (uint32_t handle = FirstLibrary; const char* library = TranslatedLibrary(handle); handle++)
            if (strcmp(library, file) == 0)
                return handle;
        const std::vector<HostLibrary>& hosted = HostLibraryList();
        for (size_t i = 0; i < hosted.size(); i++)
            if (hosted[i].name == LibraryStem(name))
                return HostLibraries + uint32_t(i);
    }
    Log("dlopen(%s)", name != nullptr ? name : "itself");
    return 0u;
})
ANDROID_IMPORT(dlsym, [](uint32_t library, const char* name) {
    const std::vector<HostLibrary>& hosted = HostLibraryList();
    const uint32_t symbol = library == SoundLibrary                   ? opensl::Symbol(name)
                            : library - HostLibraries < hosted.size() ? hosted[library - HostLibraries].symbol(name)
                                                                      : TranslatedSymbol(library, name);
    if (symbol == 0)
        Log("dlsym(%s)", name);
    return symbol;
})
ANDROID_IMPORT(dlclose, [](uint32_t) { return 0; })
ANDROID_IMPORT(dladdr, []() { return 0; })
ANDROID_IMPORT(dlerror, []() {
    static const uint32_t text = CopyString("no such library");
    return text;
})

// ---- The network: there is none
namespace
{
    constexpr int NetworkDown = 100;
    int32_t Offline()
    {
        SetErrno(NetworkDown);
        return -1;
    }
}
ANDROID_IMPORT(socket, []() { return Offline(); })
ANDROID_IMPORT(connect, []() { return Offline(); })
ANDROID_IMPORT(setsockopt, []() { return Offline(); })
ANDROID_IMPORT(bind, []() { return Offline(); })
ANDROID_IMPORT(listen, []() { return Offline(); })
ANDROID_IMPORT(accept, []() { return Offline(); })
ANDROID_IMPORT(getsockname, []() { return Offline(); })
ANDROID_IMPORT(send, []() { return Offline(); })
ANDROID_IMPORT(recv, []() { return Offline(); })
ANDROID_IMPORT(gethostname, [](char* name, uint32_t size) {
    snprintf(name, size, "localhost");
    return 0;
})
ANDROID_IMPORT(gethostbyname, []() { return 0; })
ANDROID_IMPORT(gethostbyaddr, []() { return 0; })
ANDROID_IMPORT(inet_addr, []() { return -1; })
ANDROID_IMPORT(inet_pton, []() { return 0; }) // not an address: the caller asks getaddrinfo, which fails
ANDROID_IMPORT(getaddrinfo, []() { return 4; }) // EAI_FAIL
ANDROID_IMPORT(freeaddrinfo, []() {})

// ---- printf and scanf
namespace android
{
    std::string Format(const char* format, VarArgs& arguments)
    {
        std::string out;
        char piece[512];
        for (const char* p = format; *p != 0;)
        {
            if (*p != '%')
            {
                out += *p++;
                continue;
            }
            std::string spec = "%";
            p++;
            while (*p != 0 && strchr("-+ #0", *p) != nullptr)
                spec += *p++;
            int precision = -1;
            auto number = [&] {
                int value = 0;
                if (*p == '*')
                {
                    p++;
                    value = int(arguments.Word());
                    spec += std::to_string(value);
                    return value;
                }
                while (*p >= '0' && *p <= '9')
                {
                    value = value * 10 + (*p - '0');
                    spec += *p++;
                }
                return value;
            };
            const int width = number();
            if (*p == '.')
            {
                spec += *p++;
                precision = number();
            }
            int longs = 0, shorts = 0;
            for (; *p != 0 && strchr("hljztqL", *p) != nullptr; p++)
                if (*p == 'l')
                    longs++;
                else if (*p == 'h')
                    shorts++;
                else if (*p == 'j' || *p == 'q')
                    longs = 2;
            const char conversion = *p;
            if (conversion == 0)
                break;
            p++;
            // The piece, whatever its width.
            auto add = [&](auto value) {
                const int length = snprintf(piece, sizeof piece, spec.c_str(), value);
                if (length < int(sizeof piece))
                {
                    out.append(piece, size_t(std::max(length, 0)));
                    return;
                }
                std::string large(size_t(length) + 1, 0);
                snprintf(large.data(), large.size(), spec.c_str(), value);
                out.append(large, 0, size_t(length));
            };
            switch (conversion)
            {
            case '%': out += '%'; break;
            case 'd':
            case 'i':
            {
                long long value = longs == 2 ? (long long)(arguments.Pair()) : int32_t(arguments.Word());
                if (shorts != 0)
                    value = shorts == 1 ? int16_t(value) : int8_t(value);
                spec += "lld";
                add(value);
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o':
            {
                unsigned long long value = longs == 2 ? arguments.Pair() : arguments.Word();
                if (shorts != 0)
                    value = shorts == 1 ? uint16_t(value) : uint8_t(value);
                spec += "ll";
                spec += conversion;
                add(value);
                break;
            }
            case 'c':
                spec += 'c';
                add(int(arguments.Word()));
                break;
            case 'p':
                spec = "0x%x";
                add(arguments.Word());
                break;
            case 'e':
            case 'E':
            case 'f':
            case 'F':
            case 'g':
            case 'G':
                spec += conversion;
                add(std::bit_cast<double>(arguments.Pair()));
                break;
            case 'n': *Host<int32_t>(arguments.Word()) = int32_t(out.size()); break;
            case 's':
            {
                const uint32_t address = arguments.Word();
                std::string text;
                if (address == 0)
                    text = "(null)";
                else if (longs != 0)
                    for (const uint32_t* c = Host<uint32_t>(address); *c != 0; c++)
                        text += char(*c);
                else if (precision >= 0)
                    text.assign(Host<char>(address), strnlen(Host<char>(address), size_t(precision)));
                else
                    text = Host<char>(address);
                if (precision >= 0)
                    text.resize(std::min(text.size(), size_t(precision)));
                const size_t wide = size_t(std::abs(width));
                const size_t padding = wide > text.size() ? wide - text.size() : 0;
                const bool left = spec.find('-') != std::string::npos;
                out += left ? text + std::string(padding, ' ') : std::string(padding, ' ') + text;
                break;
            }
            default: out += conversion; break;
            }
        }
        return out;
    }

    int Scan(const char* text, const char* format, VarArgs& arguments)
    {
        const char* at = text;
        int stored = 0;
        auto skipSpaces = [&] { at += strspn(at, " \t\n\r\v\f"); };
        for (const char* p = format; *p != 0;)
        {
            if (strchr(" \t\n\r\v\f", *p) != nullptr)
            {
                skipSpaces();
                p++;
                continue;
            }
            if (*p != '%' || p[1] == '%')
            {
                p += *p == '%';
                if (*at != *p)
                    return stored;
                at++, p++;
                continue;
            }
            p++;
            const bool ignored = *p == '*';
            p += ignored;
            std::string spec = "%";
            while (*p >= '0' && *p <= '9')
                spec += *p++;
            int size = 4; // of the integer to store
            bool isLong = false;
            for (; *p != 0 && strchr("hljztqL", *p) != nullptr; p++)
                if (*p == 'h')
                    size /= 2;
                else if (*p == 'l' && !isLong)
                    isLong = true;
                else if (*p == 'l' || *p == 'j' || *p == 'q')
                    size = 8;
            const char conversion = *p;
            if (conversion == 0)
                break;
            p++;
            if (conversion == 'n')
            {
                *Host<int32_t>(arguments.Word()) = int32_t(at - text);
                continue;
            }
            if (*at == 0 && conversion != 'c')
                return stored != 0 ? stored : -1;
            int used = 0;
            if (strchr("diuxXo", conversion) != nullptr || conversion == 'p')
            {
                unsigned long long value = 0;
                spec += "ll";
                spec += conversion == 'p' ? 'x' : conversion;
                if (sscanf(at, (spec + "%n").c_str(), &value, &used) != 1)
                    return stored;
                if (!ignored)
                    memcpy(Host<uint8_t>(arguments.Word()), &value, size_t(size));
            }
            else if (strchr("eEfFgGa", conversion) != nullptr)
            {
                double value = 0;
                if (sscanf(at, (spec + "lf%n").c_str(), &value, &used) != 1)
                    return stored;
                if (!ignored)
                {
                    const uint32_t to = arguments.Word();
                    if (isLong)
                        *Host<double>(to) = value;
                    else
                        *Host<float>(to) = float(value);
                }
            }
            else // s, c and [set]: straight to the guest's buffer
            {
                spec += conversion;
                if (conversion == '[')
                {
                    if (*p == '^')
                        spec += *p++;
                    if (*p == ']')
                        spec += *p++;
                    while (*p != 0 && *p != ']')
                        spec += *p++;
                    spec += ']';
                    p += *p == ']';
                }
                std::vector<char> ignoredText(ignored ? strlen(at) + 1 : 0);
                char* to = ignored ? ignoredText.data() : Host<char>(arguments.Word());
                if (sscanf(at, (spec + "%n").c_str(), to, &used) != 1)
                    return stored;
            }
            at += used;
            stored += !ignored;
        }
        return stored;
    }

    int FormatInto(char* to, uint32_t size, const char* format, VarArgs& arguments)
    {
        const std::string text = Format(format, arguments);
        if (size != 0)
        {
            const size_t count = std::min(text.size(), size_t(size) - 1);
            memcpy(to, text.data(), count);
            to[count] = 0;
        }
        return int(text.size());
    }
}
ANDROID_IMPORT(sprintf,
    [](char* to, const char* format, VarArgs arguments) { return FormatInto(to, UINT32_MAX, format, arguments); })
ANDROID_IMPORT(snprintf, [](char* to, uint32_t size, const char* format, VarArgs arguments) {
    return FormatInto(to, size, format, arguments);
})
ANDROID_IMPORT(vsnprintf, [](char* to, uint32_t size, const char* format, uint32_t list) {
    VarArgs arguments(Arguments(Current().ctx), list);
    return FormatInto(to, size, format, arguments);
})
// The text in a new block the game frees.
namespace
{
    int32_t NewText(uint32_t* to, const std::string& text)
    {
        *to = CopyString(text);
        return *to != 0 ? int32_t(text.size()) : -1;
    }
}
ANDROID_IMPORT(vasprintf, [](uint32_t* to, const char* format, uint32_t list) {
    VarArgs arguments(Arguments(Current().ctx), list);
    return NewText(to, Format(format, arguments));
})
ANDROID_IMPORT(asprintf,
    [](uint32_t* to, const char* format, VarArgs arguments) { return NewText(to, Format(format, arguments)); })
ANDROID_IMPORT(
    sscanf, [](const char* text, const char* format, VarArgs arguments) { return Scan(text, format, arguments); })

// qsort calls the game's comparison on the elements where they are: they are sorted through their order.
ANDROID_IMPORT(qsort, [](uint32_t array, uint32_t count, uint32_t size, uint32_t compare) {
    if (count < 2 || size == 0)
        return;
    std::vector<uint32_t> order(count);
    for (uint32_t i = 0; i < count; i++)
        order[i] = array + i * size;
    std::stable_sort(
        order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return int32_t(Call(compare, { a, b })) < 0; });
    std::vector<uint8_t> sorted(size_t(count) * size);
    for (uint32_t i = 0; i < count; i++)
        memcpy(sorted.data() + size_t(i) * size, g_base + order[i], size);
    memcpy(g_base + array, sorted.data(), sorted.size());
})
ANDROID_IMPORT(bsearch, [](uint32_t key, uint32_t array, uint32_t count, uint32_t size, uint32_t compare) {
    uint32_t low = 0, high = count;
    while (low < high)
    {
        const uint32_t middle = low + (high - low) / 2, element = array + middle * size;
        const int32_t order = int32_t(Call(compare, { key, element }));
        if (order == 0)
            return element;
        if (order < 0)
            high = middle;
        else
            low = middle + 1;
    }
    return 0u;
})

namespace android
{
    void FillLibraryData(const char* name, uint32_t address)
    {
        const std::string_view what = name;
        if (what == "__stack_chk_guard")
            *Host<uint32_t>(address) = 0x5AFE0DD5;
        else if (what == "__page_size") // what getpagesize reads
            *Host<uint32_t>(address) = 0x1000;
        else if (what == "environ") // none: the game's variables are getenv's
            *Host<uint32_t>(address) = AllocateZeroed(4);
        else if (what == "_ctype_" || what == "_tolower_tab_" || what == "_toupper_tab_")
        {
            // Each is a pointer to a table of 257 entries, the first one for EOF.
            const uint32_t table = AllocateZeroed(257 * 2);
            *Host<uint32_t>(address) = table;
            for (int c = 0; c < 256; c++)
                if (what == "_ctype_")
                {
                    uint8_t bits = 0;
                    if (c < 128)
                        bits = uint8_t((c >= 'A' && c <= 'Z' ? 1 : 0) | (c >= 'a' && c <= 'z' ? 2 : 0) |
                                       (c >= '0' && c <= '9' ? 4 : 0) | (c == ' ' || (c >= 9 && c <= 13) ? 8 : 0) |
                                       (ispunct(c) != 0 ? 0x10 : 0) | (c < 32 || c == 127 ? 0x20 : 0) |
                                       ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f') ? 0x40 : 0) |
                                       (c == ' ' ? 0x80 : 0));
                    Host<uint8_t>(table)[c + 1] = bits;
                }
                else
                    Host<int16_t>(table)[c + 1] =
                        int16_t(what == "_tolower_tab_" ? (c >= 'A' && c <= 'Z' ? c + 32 : c)
                                                        : (c >= 'a' && c <= 'z' ? c - 32 : c));
            if (what != "_ctype_")
                Host<int16_t>(table)[0] = -1;
        }
    }
}
