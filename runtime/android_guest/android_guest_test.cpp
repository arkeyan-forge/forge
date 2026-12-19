// The Android host without a game: the invented library of tools/armrecomp as its image, and the system functions called
// as ARM code calls them. Run with the library's image.bin and an empty folder.
#include "arm_recomp_shared.h"
#include "files.h"
#include "guest.h"
#include "jni.h"
#include "ndk.h"
#include <algorithm>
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
ARM_FUNC(imp_qsort);
ARM_FUNC(imp_read);
ARM_FUNC(imp_snprintf);
ARM_FUNC(imp_sscanf);
ARM_FUNC(imp_write);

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
        const uint32_t number = AllocateZeroed(4), real = AllocateZeroed(4);
        CHECK(Invoke(imp_sscanf, { CopyString("12 3.5"), CopyString("%d %f"), number, real }) == 2);
        CHECK(*Host<int>(number) == 12 && *Host<float>(real) == 3.5f);
        CHECK(Invoke(imp___aeabi_idiv, { uint32_t(-7), 2 }) == uint32_t(-3));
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
        Invoke(imp_fclose, { file });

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
        const uint32_t unknown = CallJni(33, { type, CopyString("none"), CopyString("()I") });
        CHECK(CallJni(50, { activity, unknown, list }) == 0);
        const uint32_t chars = CallJni(169, { text, 0 }); // GetStringUTFChars
        CHECK(Text(chars) == "four");
        CHECK(CallJni(232, {}) == 0); // not implemented: logged, harmless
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
    }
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
    TestHeap();
    TestText();
    TestSort();
    TestFiles(folder);
    TestThreads();
    TestJava();
    TestLooper();
    printf("%s: %d failures\n", g_failures == 0 ? "OK" : "FAILED", g_failures);
    fflush(stdout);
    std::_Exit(g_failures != 0);
}
