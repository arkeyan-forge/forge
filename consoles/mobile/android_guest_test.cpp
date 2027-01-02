// The Android host without a game: the invented library of tools/recompilers/armrecomp as its image, and the system functions called
// as ARM code calls them. Run with the library's image.bin and an empty folder.
#include "arm_context.h"
#include "host/art/etc1.h"
#include "files.h"
#include "fmod_java.h"
#include "guest.h"
#include "guest_stdio.h"
#include "input.h"
#include "jni.h"
#include "ndk.h"
#include "opensl.h"
#include "window.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace android;

// The host's functions the test calls
ARM_FUNC(imp_AAssetManager_open);
ARM_FUNC(imp_AAsset_close);
ARM_FUNC(imp_AAsset_getLength);
ARM_FUNC(imp_AAsset_read);
ARM_FUNC(imp_AAsset_seek);
ARM_FUNC(imp_AInputEvent_getType);
ARM_FUNC(imp_AInputQueue_attachLooper);
ARM_FUNC(imp_AInputQueue_finishEvent);
ARM_FUNC(imp_AInputQueue_getEvent);
ARM_FUNC(imp_ALooper_addFd);
ARM_FUNC(imp_ALooper_pollAll);
ARM_FUNC(imp_AMotionEvent_getPointerId);
ARM_FUNC(imp_AMotionEvent_getX);
ARM_FUNC(imp___aeabi_idiv);
ARM_FUNC(imp_dlopen);
ARM_FUNC(imp_dlsym);
ARM_FUNC(imp_fclose);
ARM_FUNC(imp_fopen);
ARM_FUNC(imp_fread);
ARM_FUNC(imp_fwrite);
ARM_FUNC(imp_pipe);
ARM_FUNC(imp_pthread_cond_init);
ARM_FUNC(imp_pthread_cond_signal);
ARM_FUNC(imp_pthread_cond_wait);
ARM_FUNC(imp_pthread_create);
ARM_FUNC(imp_pthread_join);
ARM_FUNC(imp_pthread_mutex_init);
ARM_FUNC(imp_pthread_mutex_lock);
ARM_FUNC(imp_pthread_mutex_unlock);
ARM_FUNC(imp_pthread_kill);
ARM_FUNC(imp_pthread_self);
ARM_FUNC(imp_sem_init);
ARM_FUNC(imp_sem_post);
ARM_FUNC(imp_sem_wait);
ARM_FUNC(imp_sigaction);
ARM_FUNC(imp_sigprocmask);
ARM_FUNC(imp_sigsuspend);
ARM_FUNC(imp_tkill);
ARM_FUNC(imp_qsort);
ARM_FUNC(imp_bsearch);
ARM_FUNC(imp_strlcpy);
ARM_FUNC(imp_read);
ARM_FUNC(imp_snprintf);
ARM_FUNC(imp_asprintf);
ARM_FUNC(imp_strftime);
ARM_FUNC(imp_strtoul);
ARM_FUNC(imp_gmtime_r);
ARM_FUNC(imp_div);
ARM_FUNC(imp_crc32);
ARM_FUNC(imp_deflate);
ARM_FUNC(imp_deflateEnd);
ARM_FUNC(imp_deflateInit2_);
ARM_FUNC(imp_inflate);
ARM_FUNC(imp_inflateEnd);
ARM_FUNC(imp_inflateInit2_);
ARM_FUNC(imp_inflateReset);
ARM_FUNC(imp_sscanf);
ARM_FUNC(imp_write);
ARM_FUNC(imp_btowc);
ARM_FUNC(imp_access);
ARM_FUNC(imp_fgets);
ARM_FUNC(imp_fstat);
ARM_FUNC(imp_getc);
ARM_FUNC(imp_getenv);
ARM_FUNC(imp_mmap);
ARM_FUNC(imp_mremap);
ARM_FUNC(imp_munmap);
ARM_FUNC(imp_open);
ARM_FUNC(imp_pthread_attr_getstack);
ARM_FUNC(imp_pthread_getattr_np);
ARM_FUNC(imp_setenv);
ARM_FUNC(imp_ungetc);
ARM_FUNC(imp___pthread_cleanup_pop);
ARM_FUNC(imp___pthread_cleanup_push);
ARM_FUNC(imp_iswctype);
ARM_FUNC(imp_mbrtowc);
ARM_FUNC(imp_towupper);
ARM_FUNC(imp_wcrtomb);
ARM_FUNC(imp_wcslen);
ARM_FUNC(imp_wctob);
ARM_FUNC(imp_wctype);

namespace
{
    int g_failures;
#define CHECK(condition)                                                                                               \
    ((condition) ? void() : (void)(g_failures++, printf("%s:%d: %s\n", __FILE__, __LINE__, #condition)))

    // Calls a host function as translated code does: four words in registers, the others on the stack.
    uint32_t Invoke(ArmFunc* function, std::vector<uint32_t> words)
    {
        ArmContext& ctx = Current().ctx;
        const uint32_t stack = ctx.r[13];
        words.resize(std::max<size_t>(words.size(), 4));
        ctx.r[13] = (stack - uint32_t(words.size()) * 4) & ~7u;
        for (size_t i = 0; i < words.size(); i++)
            if (i < 4)
                ctx.r[i] = words[i];
            else
                arm::Store<uint32_t>(g_base, ctx.r[13] + uint32_t(i - 4) * 4, words[i]);
        function(ctx, g_base);
        ctx.r[13] = stack;
        return ctx.r[0];
    }
    std::pair<uint32_t, uint32_t> Words(double value)
    {
        const uint64_t bits = std::bit_cast<uint64_t>(value);
        return { uint32_t(bits), uint32_t(bits >> 32) };
    }
    std::string Text(uint32_t address) { return Host<char>(address); }

    uint32_t g_seenR4, g_seenR12;
    ARM_FUNC(SeeR4)
    {
        g_seenR4 = ctx.r[4];
        g_seenR12 = ctx.r[12];
    }

    void TestLibrary()
    {
        auto exported = [](std::string_view name) {
            for (const ArmExport* e = g_armExports; e->name != nullptr; e++)
                if (name == e->name)
                    return e->guest;
            return 0u;
        };
        CHECK(Call(exported("apply"), { 1, 10 }) == 55); // through a table of the image
        CHECK(Call(exported("jumps"), { 100 }) == 142); // setjmp and longjmp
        const uint32_t buffer = AllocateZeroed(256);
        Current().ctx.r[7] = 0x77;
        ArmSetjmpBuffer(Current().ctx, buffer);
        CHECK(Host<uint32_t>(buffer)[7] == 0x77); // where a collector finds the registers

        // The translated libraries are found by name, as an engine's loader opens the others.
        const uint32_t second = Invoke(imp_dlopen, { CopyString("/data/app/lib/arm/sample_2.so"), 0 });
        const uint32_t first = Invoke(imp_dlopen, { CopyString("sample.so"), 0 });
        CHECK(second != 0 && first != 0 && first != second);
        CHECK(Invoke(imp_dlopen, { CopyString("sample_2.so"), 0 }) == second);
        auto symbol = [](uint32_t library, const char* name) {
            return Invoke(imp_dlsym, { library, CopyString(name) });
        };
        CHECK(symbol(second, "across") == exported("across") && exported("across") != 0);
        CHECK(symbol(first, "apply") == exported("apply"));
        CHECK(symbol(first, "across") == 0); // only the library asked for
        CHECK(symbol(second, "nothing") == 0);
        CHECK(Export("sample_2.so", "across") == exported("across") && Export("sample.so", "across") == 0);

        // A library the host makes: found under each spelling of its name, its symbols from the host.
        AddHostLibrary("libhosted.so", [](const char* name) { return strcmp(name, "made") == 0 ? 0x1234u : 0u; });
        const uint32_t hosted = Invoke(imp_dlopen, { CopyString("hosted"), 0 });
        CHECK(hosted != 0 && hosted != first && hosted != second);
        CHECK(Invoke(imp_dlopen, { CopyString("/data/app/lib/arm/libhosted.so"), 0 }) == hosted);
        CHECK(Invoke(imp_dlopen, { CopyString("hosted.so"), 0 }) == hosted);
        CHECK(symbol(hosted, "made") == 0x1234 && symbol(hosted, "across") == 0);

        // A library as an ahead-of-time compiler writes it: functions as bytes, and its data found by name too.
        const uint32_t third = Invoke(imp_dlopen, { CopyString("sample_3.so"), 0 });
        CHECK(Call(symbol(third, "from_bytes"), {}) == 7 && Call(symbol(third, "trapped"), { 0 }) == 0);
        CHECK(Call(symbol(third, "from_bytes") + 8, {}) == 5); // a static function, by its address
        CHECK(Call(symbol(third, "with_argument"), { 0, symbol(third, "from_bytes") }) == 7);
        CHECK(Call(symbol(third, "stub_before_argument"), { 0, symbol(third, "from_bytes") }) == 7);
        CHECK(Call(symbol(third, "split_frame"), { 42 }) == 42);
        CHECK(Call(symbol(third, "float_through_vfp"), { std::bit_cast<uint32_t>(1.5f) }) ==
              std::bit_cast<uint32_t>(3.0f));
        {
            // Scale by 2, 3, 4, then move by 10, 20, 30; two points 16 bytes apart, their extra word at +12.
            const float matrix[16] = { 2, 0, 0, 0, 0, 3, 0, 0, 0, 0, 4, 0, 10, 20, 30, 1 };
            const float points[8] = { 1, 1, 1, 0, 2, 0, -1, 0 };
            const uint32_t from = AllocateZeroed(32), table = AllocateZeroed(64), to = AllocateZeroed(40);
            std::copy(points, points + 8, Host<float>(from));
            std::copy(matrix, matrix + 16, Host<float>(table));
            Host<uint32_t>(from)[3] = 0x11, Host<uint32_t>(from)[7] = 0x22;
            Call(symbol(third, "transform_points"), { from, from + 32, from + 12, table, to, 16 });
            const float* out = Host<float>(to);
            CHECK(out[0] == 12 && out[1] == 23 && out[2] == 34 && Host<uint32_t>(to)[3] == 0x11);
            CHECK(out[4] == 14 && out[5] == 20 && out[6] == 26 && Host<uint32_t>(to)[7] == 0x22);
        }
        CHECK(Call(symbol(third, "with_finally"), { 41 }) == 42);
        const uint32_t frame = AllocateZeroed(8);
        *Host<uint32_t>(frame) = 5;
        CHECK(Call(symbol(third, "call_handler"), { frame, symbol(third, "with_filter") + 24 }) == 105);
        CHECK(Call(symbol(third, "with_catch"), { symbol(third, "with_catch") + 36 }) == 42);
        CHECK(Call(symbol(third, "pooled_stub"), { 0, symbol(third, "from_bytes") }) == 7);
        const auto greater = [&](double a, double b) {
            const uint64_t x = std::bit_cast<uint64_t>(a), y = std::bit_cast<uint64_t>(b);
            return Call(symbol(third, "greater"), { uint32_t(x), uint32_t(x >> 32), uint32_t(y), uint32_t(y >> 32) });
        };
        CHECK(greater(2.0, 1.0) == 1 && greater(1.0, 2.0) == 0 && greater(1.0, 1.0) == 0);
        CHECK(Call(symbol(third, "pop_jump"), { 0, symbol(third, "from_bytes") }) == 7);
        for (uint32_t i = 0; i < 3; i++)
            Host<uint32_t>(symbol(third, "switch_table"))[i] =
                symbol(third, "got_switch") + (i < 2 ? 0x3C + i * 8 : 0x48);
        CHECK(Call(symbol(third, "got_switch"), { 1 }) == 11 && Call(symbol(third, "got_switch"), { 2 }) == 18 &&
              Call(symbol(third, "got_switch"), { 3 }) == 100);
        Current().ctx.r[5] = 0x55;
        CHECK(Call(symbol(third, "keeps_registers"), { 0x1234, AddFunction(SeeR4) }) == 0x1234);
        CHECK(g_seenR4 == 0x1234 && g_seenR12 == 0x1235 && Current().ctx.r[5] == 0x55);
        const uint32_t offsets = symbol(third, "offsets"), pointer = symbol(third, "table_pointer");
        CHECK(offsets != 0 && *Host<uint32_t>(offsets) == 0x87CD4 && *Host<uint32_t>(pointer) == offsets);
        CHECK(symbol(third, "inside") == symbol(third, "trapped") + 4);
        CHECK(Call(*Host<uint32_t>(symbol(third, "unsized_pointer")), {}) == 9);
    }

    void TestHeap()
    {
        const uint32_t a = Allocate(100), b = Allocate(100), large = Allocate(3 << 20);
        CHECK(a != 0 && b != 0 && large != 0 && a % 8 == 0 && large % 8 == 0);
        CHECK(AllocationSize(a) >= 100);
        memset(Host<uint8_t>(a), 0xAA, 100);
        memset(Host<uint8_t>(b), 0xBB, 100);
        memset(Host<uint8_t>(large), 0xCC, 3 << 20);
        CHECK(*Host<uint8_t>(a + 99) == 0xAA && *Host<uint8_t>(b + 99) == 0xBB);
        const uint32_t moved = Reallocate(a, 5 << 20);
        CHECK(moved != 0 && *Host<uint8_t>(moved + 99) == 0xAA);
        CHECK(Allocate(0xFFFFFFF0u) == 0); // more than there is
        Free(moved);
        Free(b);
        Free(large);
        Free(0);
        const uint32_t zeroed = AllocateZeroed(100);
        CHECK(*Host<uint32_t>(zeroed) == 0 && *Host<uint32_t>(zeroed + 96) == 0);

        for (const uint32_t alignment : { 4u, 16u, 64u, 4096u })
        {
            const uint32_t aligned = AllocateAligned(alignment, 44);
            CHECK(aligned != 0 && aligned % alignment == 0 && AllocationSize(aligned) >= 44);
            memset(Host<uint8_t>(aligned), 0xDD, 44);
            const uint32_t grown = Reallocate(aligned, 2000);
            CHECK(grown != 0 && *Host<uint8_t>(grown + 43) == 0xDD);
            Free(grown);
        }
        const uint32_t page = AllocateAligned(4096, 3 << 20); // a large block
        CHECK(page % 4096 == 0);
        Free(page);
        CHECK(AllocateAligned(24, 8) == 0); // not a power of two
    }

    void TestText()
    {
        const uint32_t to = Allocate(256), name = CopyString("figure");
        const auto [low, high] = Words(2.5);
        // The double starts on an even word: r2 is the format, r3 the string, then the stack.
        CHECK(Invoke(imp_snprintf, { to, 256, CopyString("%s %d %.2f %08X|%-4c|%lld"), name, uint32_t(-7), 0, low, high,
                                       0xBEEF, 'x', 0xFFFFFFFF, 0xFFFFFFFF }) != 0);
        CHECK(Text(to) == "figure -7 2.50 0000BEEF|x   |-1");
        CHECK(Invoke(imp_snprintf, { to, 4, CopyString("%s"), name }) == 6);
        CHECK(Text(to) == "fig"); // cut, with its length as if it were not
        const uint32_t made = AllocateZeroed(4);
        CHECK(Invoke(imp_asprintf, { made, CopyString("%s-%d"), name, 7 }) == 8 &&
              Text(*Host<uint32_t>(made)) == "figure-7");
        Free(*Host<uint32_t>(made)); // a block of the heap
        const uint32_t number = AllocateZeroed(4), real = AllocateZeroed(4);
        CHECK(Invoke(imp_sscanf, { CopyString("12 3.5"), CopyString("%d %f"), number, real }) == 2);
        CHECK(*Host<int>(number) == 12 && *Host<float>(real) == 3.5f);
        CHECK(Invoke(imp_strtoul, { CopyString("4000000000"), 0, 10 }) == 4000000000u);
        CHECK(Invoke(imp_strtoul, { CopyString("-2"), 0, 10 }) == 0xFFFFFFFEu);
        CHECK(Invoke(imp_strtoul, { CopyString("99999999999"), 0, 10 }) == 0xFFFFFFFFu);
        const uint32_t stop = AllocateZeroed(4), hex = CopyString("ff;");
        CHECK(Invoke(imp_strtoul, { hex, stop, 16 }) == 255 && *Host<uint32_t>(stop) == hex + 2);
        const uint32_t quotient = AllocateZeroed(8);
        Invoke(imp_div, { quotient, uint32_t(-7), 2 });
        CHECK(Host<int32_t>(quotient)[0] == -3 && Host<int32_t>(quotient)[1] == -1);
        // gmtime_r writes the caller's struct tm: 2013-07-05 04:53:20, a Friday, day 185 of the year.
        const uint32_t when = AllocateZeroed(4), parts = AllocateZeroed(44);
        *Host<int32_t>(when) = 1373000000;
        CHECK(Invoke(imp_gmtime_r, { when, parts }) == parts);
        const int32_t* field = Host<int32_t>(parts);
        CHECK(field[0] == 20 && field[1] == 53 && field[2] == 4 && field[3] == 5 && field[4] == 6 && field[5] == 113 &&
              field[6] == 5 && field[7] == 185);
        // bionic's struct tm: 2013-07-04 09:05:03, a Thursday, then a zone the host never reads.
        const uint32_t date = AllocateZeroed(44);
        const int32_t fields[9] = { 3, 5, 9, 4, 6, 113, 4, 184, 0 };
        memcpy(Host<void>(date), fields, sizeof(fields));
        CHECK(Invoke(imp_strftime, { to, 256, CopyString("%Y-%m-%d %H:%M:%S %a %b %j %% %Q"), date }) == 36);
        CHECK(Text(to) == "2013-07-04 09:05:03 Thu Jul 185 % %Q"); // what the host does not know is left as it is
        CHECK(Invoke(imp_strftime, { to, 5, CopyString("%Y-%m"), date }) == 0); // too long: 0, as C says
        CHECK(Invoke(imp___aeabi_idiv, { uint32_t(-7), 2 }) == uint32_t(-3));
    }

    // Linux's helpers at the top of the address space, which older code calls for its atomic operations.
    void TestKernelHelpers()
    {
        const uint32_t word = AllocateZeroed(16);
        *Host<uint32_t>(word) = 5;
        CHECK(Call(0xFFFF0FC0, { 5, 9, word }) == 0 && *Host<uint32_t>(word) == 9); // cmpxchg
        CHECK(Call(0xFFFF0FC0, { 5, 7, word }) != 0 && *Host<uint32_t>(word) == 9);
        const uint32_t pair = word + 8, old = AllocateZeroed(8), next = AllocateZeroed(8);
        *Host<uint64_t>(pair) = 0x100000002ull;
        *Host<uint64_t>(old) = 0x100000002ull;
        *Host<uint64_t>(next) = 0x300000004ull;
        CHECK(Call(0xFFFF0F60, { old, next, pair }) == 0 && *Host<uint64_t>(pair) == 0x300000004ull); // cmpxchg64
        CHECK(Call(0xFFFF0F60, { old, next, pair }) != 0);
        Call(0xFFFF0FA0, {}); // the barrier
        CHECK(Call(0xFFFF0FE0, {}) == Current().ctx.tls && Current().ctx.tls != 0); // get_tls
    }

    uint32_t g_counted;
    ARM_FUNC(CountCall) { g_counted += ctx.r[0]; }

    // The memory maps a runtime takes for its own heap, and what it asks of the process.
    void TestProcess()
    {
        constexpr uint32_t Anonymous = 0x22, Fixed = 0x10; // MAP_PRIVATE | MAP_ANONYMOUS
        const uint32_t map = Invoke(imp_mmap, { 0, 3 << 20, 3, Anonymous, uint32_t(-1), 0 });
        CHECK(map != uint32_t(-1) && map % 4096 == 0 && *Host<uint32_t>(map + (3 << 20) - 4) == 0);
        memset(Host<uint8_t>(map), 0x11, 8192);
        CHECK(Invoke(imp_mmap, { map + 4096, 4096, 3, Anonymous | Fixed, uint32_t(-1), 0 }) == map + 4096);
        CHECK(*Host<uint8_t>(map) == 0x11 && *Host<uint8_t>(map + 4096) == 0); // given again, zeroed
        CHECK(Invoke(imp_mmap, { 0x1000, 4096, 3, Anonymous | Fixed, uint32_t(-1), 0 }) == uint32_t(-1)); // not ours
        CHECK(Invoke(imp_mmap, { 0, 0, 3, Anonymous, uint32_t(-1), 0 }) == uint32_t(-1));
        const uint32_t moved = Invoke(imp_mremap, { map, 3 << 20, 5 << 20, 1 });
        CHECK(moved % 4096 == 0 && *Host<uint8_t>(moved) == 0x11 && *Host<uint8_t>(moved + (5 << 20) - 1) == 0);
        CHECK(Invoke(imp_munmap, { moved, 5 << 20 }) == 0 && Invoke(imp_munmap, { 0x1000, 4096 }) == uint32_t(-1));

        // The C library's objects: the page size getpagesize reads, an empty environment.
        const uint32_t pageSize = AllocateZeroed(4), environment = AllocateZeroed(4);
        FillLibraryData("__page_size", pageSize);
        FillLibraryData("environ", environment);
        CHECK(*Host<uint32_t>(pageSize) == 4096 && *Host<uint32_t>(environment) != 0 &&
              *Host<uint32_t>(*Host<uint32_t>(environment)) == 0);

        const uint32_t name = CopyString("MONO_PATH");
        CHECK(Invoke(imp_getenv, { name }) == 0);
        CHECK(Invoke(imp_setenv, { name, CopyString("/a"), 1 }) == 0 && Text(Invoke(imp_getenv, { name })) == "/a");
        CHECK(Invoke(imp_setenv, { name, CopyString("/b"), 0 }) == 0 && Text(Invoke(imp_getenv, { name })) == "/a");

        // The thread's stack, as a garbage collector finds it to scan it.
        const uint32_t attributes = AllocateZeroed(24), base = AllocateZeroed(4), size = AllocateZeroed(4);
        CHECK(Invoke(imp_pthread_getattr_np, { Current().id, attributes }) == 0);
        CHECK(Invoke(imp_pthread_attr_getstack, { attributes, base, size }) == 0);
        const uint32_t sp = Current().ctx.r[13];
        CHECK(*Host<uint32_t>(size) == DefaultStack && sp > *Host<uint32_t>(base) &&
              sp <= *Host<uint32_t>(base) + DefaultStack);

        const uint32_t cleanup = AllocateZeroed(12);
        Invoke(imp___pthread_cleanup_push, { cleanup, AddFunction(CountCall), 5 });
        Invoke(imp___pthread_cleanup_pop, { cleanup, 0 });
        CHECK(g_counted == 0);
        Invoke(imp___pthread_cleanup_pop, { cleanup, 1 });
        CHECK(g_counted == 5);

        // A host function where the translation has none: a Thumb address.
        CHECK(ReplaceFunction(g_armLayout.codeBase + 0x101, CountCall) == nullptr);
        Call(g_armLayout.codeBase + 0x101, { 3 });
        CHECK(g_counted == 8);
        // Replaced again: the earlier function comes back, for the new one to call.
        CHECK(ReplaceFunction(g_armLayout.codeBase + 0x101, CountCall) == CountCall);
    }

    // The system's zlib: raw deflate and back, as an engine reads a package's entries, a few bytes at a time.
    void TestZlib()
    {
        std::string text;
        for (int i = 0; i < 200; i++)
            text += "cloud " + std::to_string(i % 7) + " ";
        const uint32_t source = CopyString(text), packed = AllocateZeroed(4096), unpacked = AllocateZeroed(4096);
        const uint32_t stream = AllocateZeroed(56);
        auto field = [&](int i) -> uint32_t& { return Host<uint32_t>(stream)[i]; }; // next_in, avail_in, total_in...
        CHECK(Invoke(imp_deflateInit2_, { stream, 6, 8, uint32_t(-15), 8, 0 }) == 0);
        field(0) = source, field(1) = uint32_t(text.size()), field(3) = packed, field(4) = 4096;
        CHECK(Invoke(imp_deflate, { stream, 4 }) == 1); // Z_FINISH: Z_STREAM_END
        const uint32_t size = field(5);
        CHECK(size > 0 && size < text.size() / 4 && field(2) == text.size());
        CHECK(Invoke(imp_deflateEnd, { stream }) == 0 && field(7) == 0);

        CHECK(Invoke(imp_inflateInit2_, { stream, uint32_t(-15) }) == 0 && field(7) != 0);
        for (int round = 0; round < 2; round++)
        {
            field(0) = packed, field(1) = 0, field(3) = unpacked, field(4) = 4096;
            uint32_t result = 0;
            for (uint32_t given = 0; given < size && result == 0; given += 7)
            {
                field(1) += std::min(7u, size - given);
                result = Invoke(imp_inflate, { stream, 0 });
            }
            CHECK(result == 1 && field(5) == text.size() && Text(unpacked) == text);
            CHECK(Invoke(imp_inflateReset, { stream }) == 0 && field(5) == 0); // then the same again
        }
        CHECK(Invoke(imp_inflateEnd, { stream }) == 0 && Invoke(imp_inflate, { stream, 0 }) == uint32_t(-2));
        CHECK(Invoke(imp_crc32, { 0, CopyString("123456789"), 9 }) == 0xCBF43926);
    }

    void TestWide()
    {
        CHECK(Invoke(imp_wctob, { 'a' }) == 'a' && Invoke(imp_wctob, { 0xE9 }) == uint32_t(-1));
        CHECK(Invoke(imp_btowc, { 'z' }) == 'z' && Invoke(imp_btowc, { 200 }) == 0xFFFFFFFF);
        const uint32_t digit = Invoke(imp_wctype, { CopyString("digit") });
        const uint32_t upper = Invoke(imp_wctype, { CopyString("upper") });
        CHECK(digit != 0 && upper != 0 && digit != upper && Invoke(imp_wctype, { CopyString("none") }) == 0);
        CHECK(Invoke(imp_iswctype, { '7', digit }) == 1 && Invoke(imp_iswctype, { 'x', digit }) == 0);
        CHECK(Invoke(imp_iswctype, { 0xC9, upper }) == 1); // E acute
        CHECK(Invoke(imp_towupper, { 0xE9 }) == 0xC9 && Invoke(imp_towupper, { 'q' }) == 'Q');

        const uint32_t text = CopyString("a\xC3\xA9\xE2\x82\xAC"), wide = AllocateZeroed(4);
        CHECK(Invoke(imp_mbrtowc, { wide, text, 8, 0 }) == 1 && *Host<uint32_t>(wide) == 'a');
        CHECK(Invoke(imp_mbrtowc, { wide, text + 1, 8, 0 }) == 2 && *Host<uint32_t>(wide) == 0xE9);
        CHECK(Invoke(imp_mbrtowc, { wide, text + 3, 3, 0 }) == 3 && *Host<uint32_t>(wide) == 0x20AC);
        CHECK(Invoke(imp_mbrtowc, { wide, text + 3, 2, 0 }) == uint32_t(-2)); // cut
        CHECK(Invoke(imp_mbrtowc, { wide, text + 2, 8, 0 }) == uint32_t(-1)); // a continuation byte first
        const uint32_t bytes = AllocateZeroed(8);
        CHECK(Invoke(imp_wcrtomb, { bytes, 0x20AC, 0 }) == 3 && Text(bytes) == "\xE2\x82\xAC");
        CHECK(Invoke(imp_wcrtomb, { bytes, 0xD800, 0 }) == uint32_t(-1));
        const uint32_t string = AllocateZeroed(16);
        Host<uint32_t>(string)[0] = 'h', Host<uint32_t>(string)[1] = 0x20AC;
        CHECK(Invoke(imp_wcslen, { string }) == 2);
    }

    ARM_FUNC(CompareWords)
    {
        const int32_t a = arm::Load<int32_t>(base, ctx.r[0]), b = arm::Load<int32_t>(base, ctx.r[1]);
        ctx.r[0] = uint32_t(a < b ? -1 : a > b);
    }
    void TestSort()
    {
        const uint32_t words = Allocate(16);
        const int32_t values[] = { 5, -3, 9, 0 };
        memcpy(Host<void>(words), values, sizeof(values));
        Invoke(imp_qsort, { words, 4, 4, AddFunction(CompareWords) });
        const int32_t* sorted = Host<int32_t>(words);
        CHECK(sorted[0] == -3 && sorted[1] == 0 && sorted[2] == 5 && sorted[3] == 9);
        const uint32_t key = AllocateZeroed(4), compare = AddFunction(CompareWords);
        for (const int32_t value : values)
        {
            *Host<int32_t>(key) = value;
            CHECK(*Host<int32_t>(Invoke(imp_bsearch, { key, words, 4, 4, compare })) == value);
        }
        *Host<int32_t>(key) = 4;
        CHECK(Invoke(imp_bsearch, { key, words, 4, 4, compare }) == 0);

        const uint32_t to = AllocateZeroed(8);
        CHECK(Invoke(imp_strlcpy, { to, CopyString("portal master"), 8 }) == 13 && Text(to) == "portal ");
    }

    void TestFiles(const fs::path& folder)
    {
        const std::string inside = folder.lexically_normal().generic_string();
        CHECK(HostPath("/../../outside").lexically_normal().generic_string().starts_with(inside));
        CHECK(InsidePath("C:/outside").is_relative());
        CHECK(HostPath("a/../../../outside").lexically_normal().generic_string().starts_with(inside));
        const uint32_t path = CopyString("/save.txt"), read = CopyString("rb"), write = CopyString("wb");
        uint32_t file = Invoke(imp_fopen, { path, read });
        CHECK(file == 0);
        file = Invoke(imp_fopen, { path, write });
        CHECK(file != 0 && Invoke(imp_fwrite, { CopyString("hello"), 1, 5, file }) == 5);
        Invoke(imp_fclose, { file });
        file = Invoke(imp_fopen, { path, read });
        const uint32_t to = AllocateZeroed(16);
        CHECK(Invoke(imp_fread, { to, 1, 16, file }) == 5 && Text(to) == "hello");
        // bionic's fileno is a macro that reads the stream's _file: Mono maps a file it opened with fopen so.
        const int16_t number = *Host<int16_t>(file + 14);
        const uint32_t view = Invoke(imp_mmap, { 0, 5, 1, 2, uint32_t(number), 0 });
        CHECK(number > 2 && view != 0xFFFFFFFFu && memcmp(Host<char>(view), "hello", 5) == 0);
        Invoke(imp_fclose, { file });

        // Lines, a character put back, and a map of the file's bytes.
        const uint32_t lines = CopyString("/lines.txt");
        file = Invoke(imp_fopen, { lines, write });
        Invoke(imp_fwrite, { CopyString("one\ntwo"), 1, 7, file });
        Invoke(imp_fclose, { file });
        CHECK(Invoke(imp_access, { lines, 0 }) == 0 && Invoke(imp_access, { CopyString("/none"), 0 }) == uint32_t(-1));
        file = Invoke(imp_fopen, { lines, read });
        CHECK(Invoke(imp_fgets, { to, 16, file }) == to && Text(to) == "one\n");
        const uint32_t t = Invoke(imp_getc, { file });
        CHECK(t == 't' && Invoke(imp_ungetc, { t, file }) == 't');
        CHECK(Invoke(imp_fgets, { to, 3, file }) == to && Text(to) == "tw"); // cut to the room
        CHECK(Invoke(imp_fgets, { to, 16, file }) == to && Text(to) == "o");
        CHECK(Invoke(imp_fgets, { to, 16, file }) == 0); // the end
        Invoke(imp_fclose, { file });
        const uint32_t descriptor = Invoke(imp_open, { lines, 0 });
        const uint32_t status = AllocateZeroed(104);
        CHECK(Invoke(imp_fstat, { descriptor, status }) == 0 && *Host<int64_t>(status + 48) == 7);
        const uint32_t mapped = Invoke(imp_mmap, { 0, 7, 1, 2, descriptor, 4 }); // PROT_READ, MAP_PRIVATE
        CHECK(mapped % 4096 == 0 && memcmp(Host<char>(mapped), "two\0", 4) == 0);
        CHECK(Invoke(imp_munmap, { mapped, 4096 }) == 0);

        // An asset stays inside the assets' folder, a neighbour with the same start included.
        fs::create_directories(folder / "assets");
        fs::create_directories(folder / "assets-private");
        std::ofstream(folder / "assets/in.txt") << "asset";
        std::ofstream(folder / "assets-private/out.txt") << "secret";
        SetAssets(folder / "assets");
        const uint32_t asset = Invoke(imp_AAssetManager_open, { 0, CopyString("in.txt"), 0 });
        CHECK(asset != 0 && Invoke(imp_AAsset_getLength, { asset }) == 5);
        CHECK(Invoke(imp_AAsset_seek, { asset, uint32_t(-2), 2 }) == 3);
        CHECK(Invoke(imp_AAsset_read, { asset, to, 16 }) == 2 && memcmp(Host<char>(to), "et", 2) == 0);
        Invoke(imp_AAsset_close, { asset });
        CHECK(Invoke(imp_AAssetManager_open, { 0, CopyString("../assets-private/out.txt"), 0 }) == 0);
    }

    uint32_t g_mutex, g_condition, g_flag;
    ARM_FUNC(ThreadBody)
    {
        for (int i = 0; i < 1000; i++)
        {
            Invoke(imp_pthread_mutex_lock, { g_mutex });
            ++*Host<uint32_t>(g_flag);
            Invoke(imp_pthread_mutex_unlock, { g_mutex });
        }
        Invoke(imp_pthread_mutex_lock, { g_mutex });
        ++*Host<uint32_t>(g_flag + 4);
        Invoke(imp_pthread_cond_signal, { g_condition });
        Invoke(imp_pthread_mutex_unlock, { g_mutex });
        ctx.r[0] = 42;
    }
    void TestThreads()
    {
        g_mutex = AllocateZeroed(4);
        g_condition = AllocateZeroed(4);
        g_flag = AllocateZeroed(8);
        Invoke(imp_pthread_mutex_init, { g_mutex, 0 });
        Invoke(imp_pthread_cond_init, { g_condition, 0 });
        const uint32_t body = AddFunction(ThreadBody), id = AllocateZeroed(8), result = AllocateZeroed(4);
        CHECK(Invoke(imp_pthread_create, { id, 0, body, 0 }) == 0);
        CHECK(Invoke(imp_pthread_create, { id + 4, 0, body, 0 }) == 0);
        Invoke(imp_pthread_mutex_lock, { g_mutex });
        while (*Host<uint32_t>(g_flag + 4) != 2)
            Invoke(imp_pthread_cond_wait, { g_condition, g_mutex });
        Invoke(imp_pthread_mutex_unlock, { g_mutex });
        CHECK(Invoke(imp_pthread_join, { *Host<uint32_t>(id), result }) == 0 && *Host<uint32_t>(result) == 42);
        CHECK(Invoke(imp_pthread_join, { *Host<uint32_t>(id + 4), 0 }) == 0);
        CHECK(*Host<uint32_t>(g_flag) == 2000);
    }

    // A collector's stop: the thread's handler answers, then waits in sigsuspend for the signal that lets it go on.
    uint32_t g_answer, g_wake;
    std::atomic<uint32_t> g_stoppedBy, g_stoppedSp, g_savedSp, g_restarts, g_handled;
    ARM_FUNC(OnRestart) { g_restarts++; }
    ARM_FUNC(OnStop)
    {
        g_savedSp = *Host<uint32_t>(ctx.r[2] + 32 + 13 * 4); // the ucontext's sp: where the thread stopped
        g_stoppedSp = ctx.r[13];
        g_stoppedBy = Invoke(imp_pthread_self, {});
        const uint32_t mask = AllocateZeroed(4);
        *Host<uint32_t>(mask) = ~(1u << 23); // all but SIGXCPU
        Invoke(imp_sem_post, { g_answer });
        Invoke(imp_sigsuspend, { mask });
    }
    ARM_FUNC(Sleeper)
    {
        Invoke(imp_sem_wait, { g_wake });
        ctx.r[0] = 0;
    }
    ARM_FUNC(OnCount) { g_handled++; }
    uint32_t Action(ArmFunc* handler, uint32_t flags)
    {
        const uint32_t action = AllocateZeroed(16);
        Host<uint32_t>(action)[0] = AddFunction(handler);
        Host<uint32_t>(action)[2] = flags;
        return action;
    }
    template <typename Done>
    bool Within(Done done)
    {
        for (const auto start = std::chrono::steady_clock::now();
            std::chrono::steady_clock::now() - start < std::chrono::seconds(5);)
            if (done())
                return true;
            else
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return false;
    }
    void TestSignals()
    {
        constexpr uint32_t Stop = 30, Restart = 24, User = 10; // SIGPWR, SIGXCPU, SIGUSR1
        g_answer = AllocateZeroed(16);
        g_wake = AllocateZeroed(16);
        Invoke(imp_sem_init, { g_answer, 0, 0 });
        Invoke(imp_sem_init, { g_wake, 0, 0 });
        CHECK(Invoke(imp_sigaction, { Stop, Action(OnStop, 4), 0 }) == 0); // SA_SIGINFO
        CHECK(Invoke(imp_sigaction, { Restart, Action(OnRestart, 0), 0 }) == 0);

        // A thread waiting in a semaphore: its handler runs on its own stack, below where it stopped.
        const uint32_t id = AllocateZeroed(4);
        CHECK(Invoke(imp_pthread_create, { id, 0, AddFunction(Sleeper), 0 }) == 0);
        const uint32_t thread = *Host<uint32_t>(id);
        CHECK(Invoke(imp_pthread_kill, { thread, Stop }) == 0);
        Invoke(imp_sem_wait, { g_answer });
        const Thread* stopped = FindThread(thread);
        CHECK(g_stoppedBy == thread && stopped != nullptr);
        CHECK(g_stoppedSp < g_savedSp);
        CHECK(g_stoppedSp >= stopped->stack && g_savedSp < stopped->stack + DefaultStack);
        CHECK(g_restarts == 0);
        CHECK(Invoke(imp_tkill, { thread, Restart }) == 0);
        CHECK(Within([] { return g_restarts == 1; }));
        Invoke(imp_sem_post, { g_wake });
        CHECK(Invoke(imp_pthread_join, { thread, 0 }) == 0);

        // A running thread takes its signal as the import returns, once its mask lets it.
        CHECK(Invoke(imp_sigaction, { User, Action(OnCount, 0), 0 }) == 0);
        const uint32_t set = AllocateZeroed(4), self = Invoke(imp_pthread_self, {});
        *Host<uint32_t>(set) = 1u << (User - 1);
        Invoke(imp_sigprocmask, { 0, set, 0 }); // SIG_BLOCK
        CHECK(Invoke(imp_pthread_kill, { self, User }) == 0 && g_handled == 0);
        Invoke(imp_sigprocmask, { 1, set, 0 }); // SIG_UNBLOCK
        CHECK(g_handled == 1);
        CHECK(Invoke(imp_pthread_kill, { self, User }) == 0 && g_handled == 2);
        CHECK(Invoke(imp_pthread_kill, { self, 65 }) == 22 && Invoke(imp_pthread_kill, { 9999, 0 }) == 3);
    }

    uint32_t CallJni(uint32_t entry, std::vector<uint32_t> words)
    {
        const uint32_t environment = jni::Environment();
        words.insert(words.begin(), environment);
        ArmContext& ctx = Current().ctx;
        for (size_t i = 0; i < 4; i++)
            ctx.r[i] = i < words.size() ? words[i] : 0;
        for (size_t i = 4; i < words.size(); i++)
            arm::Store<uint32_t>(g_base, ctx.r[13] + uint32_t(i - 4) * 4, words[i]);
        arm::Target(ctx, *Host<uint32_t>(*Host<uint32_t>(environment) + entry * 4))(ctx, g_base);
        return ctx.r[0];
    }
    void TestJava()
    {
        jni::Answer("game/Activity.add(ILjava/lang/String;J)I", [](uint32_t, VarArgs& arguments) -> uint64_t {
            const uint32_t number = arguments.Word();
            const std::string text = jni::StringOf(arguments.Word());
            return number + text.size() + arguments.Pair();
        });
        const uint32_t activity = jni::NewObject("game/Activity");
        const uint32_t type = CallJni(31, { activity }); // GetObjectClass
        CHECK(type == CallJni(6, { CopyString("game/Activity") })); // FindClass
        const uint32_t method = CallJni(33, { type, CopyString("add"), CopyString("(ILjava/lang/String;J)I") });
        const uint32_t text = CallJni(167, { CopyString("four") }); // NewStringUTF
        const uint32_t list = AllocateZeroed(24); // CallIntMethodV: the 64-bit argument is on 8 bytes
        const uint32_t words[] = { 1, text, 10, 0 };
        memcpy(Host<void>(list), words, sizeof(words));
        CHECK(CallJni(50, { activity, method, list }) == 15);
        CHECK(CallJni(49, { activity, method, 1, text, 0, 10, 0 }) == 15); // CallIntMethod
        const uint32_t values = AllocateZeroed(24); // jvalue, 8 bytes each
        *Host<uint32_t>(values) = 1;
        *Host<uint32_t>(values + 8) = text;
        *Host<uint64_t>(values + 16) = 10;
        CHECK(CallJni(51, { activity, method, values }) == 15); // CallIntMethodA
        // A method found by reflection: a java.lang.reflect.Method that names it.
        const uint32_t reflected = jni::NewString("game/Activity.add(ILjava/lang/String;J)I");
        CHECK(CallJni(7, { reflected }) == method); // FromReflectedMethod
        CHECK(jni::ClassOf(activity) == type);
        const uint32_t unknown = CallJni(33, { type, CopyString("none"), CopyString("()I") });
        CHECK(CallJni(50, { activity, unknown, list }) == 0);
        const uint32_t chars = CallJni(169, { text, 0 }); // GetStringUTFChars
        CHECK(Text(chars) == "four");
        CHECK(CallJni(232, {}) == 0); // not implemented: logged, harmless

        // Fields: answered like methods, by "class.name".
        jni::Answer("game/Activity.MODE", [](uint32_t, VarArgs&) -> uint64_t { return 7; });
        jni::Answer("game/Activity.current", [activity](uint32_t, VarArgs&) -> uint64_t { return activity; });
        const uint32_t mode = CallJni(144, { type, CopyString("MODE"), CopyString("I") }); // GetStaticFieldID
        CHECK(CallJni(150, { type, mode }) == 7); // GetStaticIntField
        const uint32_t current = CallJni(144, { type, CopyString("current"), CopyString("Lgame/Activity;") });
        CHECK(CallJni(145, { type, current }) == activity); // GetStaticObjectField
        const uint32_t field = CallJni(94, { type, CopyString("MODE"), CopyString("I") }); // GetFieldID
        CHECK(CallJni(100, { activity, field }) == 7); // GetIntField
        CHECK(CallJni(32, { activity, type }) == 1); // IsInstanceOf

        // Native methods the game registers, which the host then calls as Java would.
        const uint32_t player = CallJni(6, { CopyString("game/Player") });
        const uint32_t natives = AllocateZeroed(24);
        const uint32_t entries[] = { CopyString("nativeRender"), CopyString("()Z"), 0x1234, CopyString("nativeResize"),
            CopyString("(II)V"), 0x5678 };
        memcpy(Host<void>(natives), entries, sizeof(entries));
        CHECK(CallJni(215, { player, natives, 2 }) == 0); // RegisterNatives
        CHECK(jni::Native("game/Player.nativeRender()Z") == 0x1234);
        CHECK(jni::Native("game/Player.nativeResize(II)V") == 0x5678);
        CHECK(jni::Native("game/Player.nativeDone()V") == 0);

        // SharedPreferences, kept in a file and read again.
        jni::AnswerPreferences("/data/data/game/shared_prefs");
        auto find = [](const char* type, const char* name, const char* signature) {
            return CallJni(33, { CallJni(6, { CopyString(type) }), CopyString(name), CopyString(signature) });
        };
        auto string = [](const char* text) { return CallJni(167, { CopyString(text) }); };
        const char *preferences = "android/content/SharedPreferences",
                   *editing = "android/content/SharedPreferences$Editor";
        const char* returned = "Landroid/content/SharedPreferences$Editor;";
        const uint32_t kept = CallJni(34, { activity,
                                              find("game/Activity", "getSharedPreferences",
                                                  "(Ljava/lang/String;I)Landroid/content/SharedPreferences;"),
                                              string("game.prefs"), 0 }); // CallObjectMethod
        const uint32_t editor =
            CallJni(34, { kept, find(preferences, "edit", (std::string("()") + returned).c_str()) });
        CallJni(34, { editor, find(editing, "putInt", (std::string("(Ljava/lang/String;I)") + returned).c_str()),
                        string("level"), uint32_t(-7) });
        CallJni(34,
            { editor,
                find(editing, "putString", (std::string("(Ljava/lang/String;Ljava/lang/String;)") + returned).c_str()),
                string("name\tkey"), string("a\tb\nc\\") });
        CHECK(CallJni(37, { editor, find(editing, "commit", "()Z") }) == 1); // CallBooleanMethod
        jni::ForgetPreferences();
        const uint32_t getInt = find(preferences, "getInt", "(Ljava/lang/String;I)I");
        CHECK(CallJni(49, { kept, getInt, string("level"), 3 }) == uint32_t(-7));
        CHECK(CallJni(49, { kept, getInt, string("none"), 3 }) == 3);
        const uint32_t name = CallJni(
            34, { kept, find(preferences, "getString", "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;"),
                    string("name\tkey"), 0 });
        CHECK(jni::StringOf(name) == "a\tb\nc\\");
        CHECK(CallJni(37, { kept, find(preferences, "contains", "(Ljava/lang/String;)Z"), string("level") }) == 1);
    }

    void TestLooper()
    {
        const uint32_t ends = AllocateZeroed(8), data = AllocateZeroed(4), event = AllocateZeroed(4);
        CHECK(Invoke(imp_ALooper_pollAll, { 0, 0, 0, data }) == uint32_t(-3)); // nothing: timed out
        CHECK(Invoke(imp_pipe, { ends }) == 0);
        Invoke(imp_ALooper_addFd, { 0, *Host<uint32_t>(ends), 1, 1, 0, 0x1234 });
        Invoke(imp_AInputQueue_attachLooper, { 0, 0, 2, 0, 0x5678 });
        std::thread writer([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            Invoke(imp_write, { *Host<uint32_t>(ends + 4), CopyString("c"), 1 });
        });
        CHECK(Invoke(imp_ALooper_pollAll, { uint32_t(-1), 0, 0, data }) == 1 && *Host<uint32_t>(data) == 0x1234);
        writer.join();
        CHECK(Invoke(imp_read, { *Host<uint32_t>(ends), event, 1 }) == 1);

        InputEvent touch;
        touch.pointerCount = 1;
        touch.pointers[0] = { 3, 12.5f, 40 };
        PushInput(touch);
        CHECK(Invoke(imp_ALooper_pollAll, { uint32_t(-1), 0, 0, data }) == 2 && *Host<uint32_t>(data) == 0x5678);
        CHECK(Invoke(imp_AInputQueue_getEvent, { 0, event }) == 0);
        const uint32_t given = *Host<uint32_t>(event);
        CHECK(Invoke(imp_AInputEvent_getType, { given }) == 2);
        CHECK(Invoke(imp_AMotionEvent_getPointerId, { given, 0 }) == 3);
        CHECK(std::bit_cast<float>(Invoke(imp_AMotionEvent_getX, { given, 0 })) == 12.5f);
        Invoke(imp_AInputQueue_finishEvent, { 0, given, 1 });
        CHECK(int32_t(Invoke(imp_AInputQueue_getEvent, { 0, event })) < 0);

        // A game without the NDK's queue takes the events itself, in order.
        InputEvent taken;
        CHECK(!TakeInput(taken));
        touch.action = 1;
        PushInput(touch);
        touch.action = 2;
        PushInput(touch);
        CHECK(TakeInput(taken) && taken.action == 1 && taken.pointers[0].id == 3);
        CHECK(TakeInput(taken) && taken.action == 2 && !TakeInput(taken));
    }

    void TestPinch()
    {
        auto apart = [](const InputEvent& event) { return event.pointers[1].x - event.pointers[0].x; };
        CHECK(Pinch(640, 360, 0, 1280, 720).empty());
        for (const float clicks : { 1.0f, -1.0f, 50.0f, -50.0f })
        {
            const auto events = Pinch(640, 360, clicks, 1280, 720);
            CHECK(events.size() > 5);
            // One finger down, the second, both moving, the second up, the first up (AMOTION_EVENT_ACTION_*).
            CHECK(events[0].action == 0 && events[0].pointerCount == 1);
            CHECK(events[1].action == (5 | 1 << 8) && events[1].pointerCount == 2);
            CHECK(events[2].action == 2 && events[2].pointerCount == 2);
            CHECK(events[events.size() - 2].action == (6 | 1 << 8) && events[events.size() - 2].pointerCount == 2);
            CHECK(events.back().action == 1 && events.back().pointerCount == 1);
            CHECK(events[1].pointers[0].id == 0 && events[1].pointers[1].id == 1);
            CHECK((apart(events[events.size() - 2]) > apart(events[1])) == (clicks > 0));
            for (const InputEvent& event : events)
                for (uint32_t i = 0; i < event.pointerCount; i++)
                    CHECK(event.pointers[i].x >= 0 && event.pointers[i].x < 1280 && event.pointers[i].y == 360);
        }
        for (const InputEvent& event : Pinch(0, 719, 3, 1280, 720)) // at the edge: both fingers stay on the surface
            for (uint32_t i = 0; i < event.pointerCount; i++)
                CHECK(event.pointers[i].x >= 0 && event.pointers[i].x < 1280);
    }

    void TestKeyboard()
    {
        keyboard::Type("lost");
        CHECK(!keyboard::IsOpen() && keyboard::Text().empty());
        keyboard::Open();
        keyboard::Type("12");
        keyboard::Type("\xC3\xA9"); // one character, two bytes
        CHECK(keyboard::IsOpen() && keyboard::Text() == "12\xC3\xA9");
        keyboard::Erase();
        CHECK(keyboard::Text() == "12");
        keyboard::Close();
        CHECK(!keyboard::IsOpen() && keyboard::Text() == "12"); // the game reads it after
        keyboard::Clear();
        keyboard::Erase();
        CHECK(keyboard::Text().empty());
    }

    // Expected colours worked out by hand from the format's description.
    void TestEtc1()
    {
        auto is = [](const std::vector<uint8_t>& image, size_t pixel, std::array<uint8_t, 4> color) {
            return image.size() >= pixel * 4 + 4 && std::equal(color.begin(), color.end(), image.begin() + pixel * 4);
        };
        // Two 4-bit colours side by side, tables 0 and 7; the pixel at (0, 1) takes -large, the others +small.
        const uint8_t sides[8] = { 0xF0, 0x0F, 0x88, 0x1C, 0, 2, 0, 2 };
        const auto four = art::DecodeEtc1(sides, 8, 4, 4);
        CHECK(four.size() == 64);
        CHECK(is(four, 0, { 255, 2, 138, 255 }) && is(four, 1, { 255, 2, 138, 255 }));
        CHECK(is(four, 2, { 47, 255, 183, 255 }) && is(four, 15, { 47, 255, 183, 255 }));
        CHECK(is(four, 4, { 247, 0, 128, 255 }));
        // A 5-bit colour above the same less one, in an image narrower and lower than its block.
        const uint8_t stacked[8] = { 0x87, 0x87, 0x87, 3, 0, 0, 0, 0 };
        const auto small = art::DecodeEtc1(stacked, 8, 2, 3);
        CHECK(small.size() == 24);
        CHECK(is(small, 3, { 134, 134, 134, 255 }) && is(small, 4, { 125, 125, 125, 255 }));
        CHECK(art::DecodeEtc1(sides, 8, 5, 4).empty()); // two blocks wanted
        CHECK(art::DecodeEtc2(sides, 8, 4, 4, false) == four); // ETC1 reads the same in ETC2
    }

    // ETC2's modes ETC1 lacks, and EAC's alpha; expected colours worked out by hand from the format's description.
    void TestEtc2()
    {
        auto is = [](const std::vector<uint8_t>& image, size_t pixel, std::array<uint8_t, 4> color) {
            return image.size() >= pixel * 4 + 4 && std::equal(color.begin(), color.end(), image.begin() + pixel * 4);
        };
        // T: red 31 + 1 leaves 0-31. Colours 13 and 8 of red, distance 6; (0, 0) takes paint 1, the others paint 0.
        const uint8_t t[8] = { 0xF9, 0x00, 0x80, 0x03, 0, 0, 0, 1 };
        const auto tees = art::DecodeEtc2(t, 8, 4, 4, false);
        CHECK(is(tees, 0, { 142, 6, 6, 255 }) && is(tees, 1, { 221, 0, 0, 255 }) && is(tees, 15, { 221, 0, 0, 255 }));
        // H: green 0 - 4. Black and red 15, distance 23; (0, 0) paint 2, (0, 1) paint 3, the others paint 0.
        const uint8_t h[8] = { 0x00, 0x04, 0x78, 0x06, 0, 3, 0, 2 };
        const auto aitches = art::DecodeEtc2(h, 8, 4, 4, false);
        CHECK(is(aitches, 0, { 255, 23, 23, 255 }) && is(aitches, 4, { 232, 0, 0, 255 }));
        CHECK(is(aitches, 1, { 23, 23, 23, 255 }));
        // Planar: blue 0 - 4. Black at the origin, full red across, black down.
        const uint8_t planar[8] = { 0x00, 0x00, 0x04, 0x7F, 0, 0, 0, 0 };
        const auto plane = art::DecodeEtc2(planar, 8, 4, 4, false);
        CHECK(is(plane, 0, { 0, 0, 0, 255 }) && is(plane, 1, { 64, 0, 0, 255 }) && is(plane, 3, { 191, 0, 0, 255 }));
        CHECK(is(plane, 12, { 0, 0, 0, 255 }));
        // EAC: base 128, multiplier 1, table 13; (0, 0) index 0, every other 7. Then the T block's colours.
        uint8_t eac[16] = { 128, 0x1D, 0x1F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
        std::copy(t, t + 8, eac + 8);
        const auto both = art::DecodeEtc2(eac, 16, 4, 4, true);
        CHECK(is(both, 0, { 142, 6, 6, 127 }) && is(both, 1, { 221, 0, 0, 137 }) && is(both, 15, { 221, 0, 0, 137 }));
        CHECK(art::DecodeEtc2(eac, 8, 4, 4, true).empty()); // a whole block wanted
    }

    // A player opened as FMOD opens it: two buffers queued, then one more from each callback.
    uint32_t g_soundQueue, g_soundData, g_soundCalls;
    int g_soundRate;
    size_t (*g_soundTake)(uint8_t*, size_t);
    uint32_t CallInterface(uint32_t interface, uint32_t entry, std::vector<uint32_t> words)
    {
        words.insert(words.begin(), interface);
        return Invoke(arm::Target(Current().ctx, *Host<uint32_t>(*Host<uint32_t>(interface) + entry * 4)), words);
    }
    ARM_FUNC(SoundCallback)
    {
        const uint32_t context = ctx.r[1];
        *Host<uint32_t>(context) += 1;
        CallInterface(ctx.r[0], 0, { g_soundData + 8, 8 });
    }
    // FMOD's Java output: four samples a block, each byte its count since the start.
    uint32_t g_fmodBytes;
    uint32_t FmodInitialise(uint32_t, uint32_t) { return 1; }
    uint32_t FmodInfo(uint32_t, uint32_t, uint32_t question) { return question == 0 ? 22050 : question == 1 ? 4 : 2; }
    uint32_t FmodProcess(uint32_t, uint32_t, uint32_t buffer)
    {
        // GetDirectBufferAddress, called as FMOD does: r2 still holds the buffer, which is no pointer.
        const uint32_t address = CallJni(230, { buffer, buffer });
        for (uint32_t i = 0; i < 16; i++)
            Host<uint8_t>(address)[i] = uint8_t(g_fmodBytes++);
        return 0;
    }
    void TestFmodJava()
    {
        const uint32_t type = CallJni(6, { CopyString("org/fmod/FMODAudioDevice") });
        const uint32_t natives = AllocateZeroed(36);
        const uint32_t entries[] = { CopyString("fmodInitJni"), CopyString("()I"), AddFunction(Entry<FmodInitialise>),
            CopyString("fmodGetInfo"), CopyString("(I)I"), AddFunction(Entry<FmodInfo>), CopyString("fmodProcess"),
            CopyString("(Ljava/nio/ByteBuffer;)I"), AddFunction(Entry<FmodProcess>) };
        memcpy(Host<void>(natives), entries, sizeof(entries));
        CHECK(CallJni(215, { type, natives, 3 }) == 0); // RegisterNatives
        fmodjava::Start();
        std::vector<uint8_t> played;
        for (int wait = 0; wait < 200 && played.size() < 100; wait++)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            uint8_t part[64];
            played.insert(played.end(), part, part + fmodjava::Take(part, sizeof(part)));
        }
        CHECK(g_soundRate == 22050 && g_soundTake == fmodjava::Take);
        bool inOrder = played.size() >= 100;
        for (size_t i = 0; i < played.size(); i++)
            inOrder = inOrder && played[i] == uint8_t(i);
        CHECK(inOrder);
    }

    void TestSound()
    {
        const uint32_t library = Invoke(imp_dlopen, { CopyString("libOpenSLES.so"), 1 });
        CHECK(library != 0);
        CHECK(Invoke(imp_dlopen, { CopyString("libother.so"), 1 }) == 0);
        auto symbol = [&](const char* name) { return Invoke(imp_dlsym, { library, CopyString(name) }); };
        auto id = [&](const char* name) { return *Host<uint32_t>(symbol(name)); };
        const uint32_t out = AllocateZeroed(4);
        auto created = [&] { return *Host<uint32_t>(out); };
        CHECK(symbol("slNothing") == 0);

        CHECK(Invoke(arm::Target(Current().ctx, symbol("slCreateEngine")), { out, 0, 0, 0, 0, 0 }) == 0);
        const uint32_t engineObject = created();
        CHECK(CallInterface(engineObject, 0, { 0 }) == 0); // Realize
        CHECK(CallInterface(engineObject, 3, { id("SL_IID_PLAY"), out }) != 0 && created() == 0);
        CHECK(CallInterface(engineObject, 3, { id("SL_IID_ENGINE"), out }) == 0);
        const uint32_t engine = created();
        CHECK(CallInterface(engine, 7, { out, 0, 0, 0 }) == 0 && created() != 0); // CreateOutputMix

        const uint32_t source = AllocateZeroed(8), locator = AllocateZeroed(8), format = AllocateZeroed(28);
        *Host<uint32_t>(source) = locator;
        *Host<uint32_t>(source + 4) = format;
        *Host<uint32_t>(locator + 4) = 2; // buffers
        const uint32_t pcm[] = { 2, 2, 24000000, 16, 16, 3, 2 };
        memcpy(Host<uint32_t>(format), pcm, sizeof(pcm));
        *Host<uint32_t>(format + 12) = 8;
        CHECK(CallInterface(engine, 2, { out, source, 0, 0, 0, 0 }) != 0); // 8-bit samples
        *Host<uint32_t>(format + 12) = 16;
        CHECK(CallInterface(engine, 2, { out, source, 0, 0, 0, 0 }) == 0);
        CHECK(g_soundRate == 24000);
        const uint32_t player = created();
        CHECK(CallInterface(player, 3, { id("SL_IID_PLAY"), out }) == 0);
        const uint32_t play = created();
        CHECK(CallInterface(player, 3, { id("SL_IID_ANDROIDSIMPLEBUFFERQUEUE"), out }) == 0);
        g_soundQueue = created();

        g_soundData = AllocateZeroed(16);
        memcpy(Host<char>(g_soundData), "firstbufsecond!!", 16);
        g_soundCalls = AllocateZeroed(4);
        CHECK(CallInterface(g_soundQueue, 3, { AddFunction(SoundCallback), g_soundCalls }) == 0);
        CHECK(CallInterface(g_soundQueue, 0, { g_soundData, 8 }) == 0);
        CHECK(CallInterface(g_soundQueue, 0, { g_soundData + 8, 8 }) == 0);
        CHECK(CallInterface(g_soundQueue, 0, { g_soundData, 8 }) == 7); // full

        std::array<uint8_t, 64> heard{};
        CHECK(opensl::Take(heard.data(), 8) == 0); // not started
        CHECK(CallInterface(play, 0, { 3 }) == 0);
        CHECK(opensl::Take(heard.data(), 6) == 6);
        CHECK(opensl::Take(heard.data() + 6, 4) == 4); // across two buffers
        CHECK(memcmp(heard.data(), "firstbufse", 10) == 0);
        // The callback runs on its own thread and queues the next buffer.
        const uint32_t state = AllocateZeroed(8);
        auto queued = [&] {
            CallInterface(g_soundQueue, 2, { state });
            return *Host<uint32_t>(state);
        };
        for (int i = 0; i < 2000 && queued() != 2; i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        CHECK(queued() == 2 && *Host<uint32_t>(state + 4) == 1 && *Host<uint32_t>(g_soundCalls) == 1);

        CHECK(CallInterface(play, 0, { 2 }) == 0); // paused
        CHECK(opensl::Take(heard.data(), 8) == 0);
        CallInterface(player, 6, {}); // Destroy
        CHECK(opensl::Take(heard.data(), 8) == 0 && queued() == 0);
        CHECK(CallInterface(engine, 2, { out, source, 0, 0, 0, 0 }) == 0); // another one can be opened
    }

    // The picture in a window of other proportions: whole, centred, never stretched.
    void TestNextFrame()
    {
        CHECK(NextFrame(100, 103, 16) == 116); // early: waits for its time, which does not drift
        CHECK(NextFrame(100, 116, 16) == 116);
        CHECK(NextFrame(100, 150, 16) == 150); // late: at once, and the next ones are not rushed
        CHECK(NextFrame(0, 5000, 16) == 5000); // the first
    }

    void TestFit()
    {
        auto is = [](const Area& area, int x, int y, int width, int height) {
            return area.x == x && area.y == y && area.width == width && area.height == height;
        };
        CHECK(is(Fit(1280, 720, 2560, 1440), 0, 0, 2560, 1440));
        CHECK(is(Fit(1280, 720, 3440, 1440), 440, 0, 2560, 1440)); // bars at the sides
        CHECK(is(Fit(1280, 720, 1280, 1024), 0, 152, 1280, 720)); // above and below
        CHECK(is(Fit(1280, 720, 0, 0), 0, 0, 0, 0)); // a minimised window
    }
}

void opensl::StartSound(int rate, int, size_t (*take)(uint8_t*, size_t))
{
    g_soundRate = rate;
    g_soundTake = take;
}

ARM_FUNC(imp_host_add) { ctx.r[0] += ctx.r[1]; }

int main(int argc, char** argv)
{
    if (argc != 3)
        return 2;
    const fs::path folder = argv[2];
    std::error_code error;
    fs::remove_all(folder, error);
    fs::create_directories(folder);
    SetRoot(folder);
    StartProcess(argv[1]);

    TestLibrary();
    TestWide();
    TestProcess();
    TestZlib();
    TestKernelHelpers();
    TestHeap();
    TestText();
    TestSort();
    TestFiles(folder);
    TestThreads();
    TestSignals();
    TestJava();
    TestLooper();
    TestPinch();
    TestKeyboard();
    TestEtc1();
    TestEtc2();
    TestSound();
    TestFmodJava();
    TestNextFrame();
    TestFit();
    printf("%s: %d failures\n", g_failures == 0 ? "OK" : "FAILED", g_failures);
    fflush(stdout);
    std::_Exit(g_failures != 0);
}
