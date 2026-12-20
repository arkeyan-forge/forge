// The ARM translator, run on invented code: each sample of arm_samples.inc must end in the state an ARM processor ends
// in, and a small library (sample_library.s) must load, translate, compile and run.
#include "arm_samples.h"
#include "arm_translate.h"
#include "arm_writer.h"
#include "arm_recomp_shared.h"
#include "elf_image.h"
#include "sample_state.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

ArmFunc** g_armFuncTable;
uint32_t g_armCodeBase, g_armCodeSize;

namespace
{
    struct Sample
    {
        const char* name;
        std::vector<uint32_t> words;
        uint64_t checksum;
    };
    const Sample g_samples[] = {
#include "arm_samples.inc"
    };
    const uint8_t g_library[] = {
#include "sample_library.inc"
    };
    int g_failures = 0;
    jmp_buf g_trap, g_jump;
    ArmContext g_jumpContext;
    std::string g_lastImport;

    void Expect(bool condition, const std::string& what)
    {
        if (condition)
            return;
        printf("FAIL %s\n", what.c_str());
        g_failures++;
    }

    void TestSamples()
    {
        using namespace armsample;
        std::vector<uint8_t> guest(Memory + MemorySize);
        for (size_t i = 0; i < std::size(g_samples); i++)
        {
            const Sample& sample = g_samples[i];
            uint64_t sum = ChecksumStart;
            for (int start = 0; start < States; start++)
            {
                State state;
                Start(start, sample.words.data(), int(sample.words.size()), state, guest.data() + Memory);
                ArmContext ctx{};
                memcpy(ctx.r, state.r, sizeof state.r);
                memcpy(ctx.vfp.w, state.vfp, sizeof state.vfp);
                ctx.r[13] = state.flags; // sample_gen.cpp: the flags go in and out through r13
                g_sampleFunctions[i](ctx, guest.data());
                memcpy(state.r, ctx.r, sizeof state.r);
                memcpy(state.vfp, ctx.vfp.w, sizeof state.vfp);
                state.flags = ctx.r[13] << 28;
                sum = Checksum(sum, state, guest.data() + Memory);
            }
            Expect(sum == sample.checksum, sample.name);
        }
        printf("%zu samples\n", std::size(g_samples));
    }

    // swp: no sample, the processors that have NEON refuse it.
    void TestSwap()
    {
        alignas(4) uint8_t memory[] = { 1, 2, 3, 4 };
        Expect(arm::Swap<uint32_t>(memory, 0, 0xA0B0C0D0) == 0x04030201 && memory[3] == 0xA0, "swp");
        Expect(arm::Swap<uint8_t>(memory, 1, 0x155) == 0xC0 && memory[1] == 0x55 && memory[2] == 0xB0, "swpb");
        Expect(armrecomp::Writer::Known(0xE1010093) && !armrecomp::Writer::Known(0xE1110093), "swp's encoding");
    }

    void TestLibrary()
    {
        const armrecomp::Image image = armrecomp::LoadElf(g_library, g_armLayout.imageBase);
        Expect(image.codeBase == g_armLayout.codeBase && image.end == g_armLayout.imageEnd,
            "the translated library is this one");
        std::vector<uint8_t> guest(g_armLayout.imageEnd + 0x10000);
        memcpy(guest.data() + g_armLayout.imageBase, image.bytes.data(), image.bytes.size());

        g_armCodeBase = g_armLayout.codeBase;
        g_armCodeSize = g_armLayout.codeSize;
        std::vector<ArmFunc*> table(g_armLayout.codeSize / 4, ArmBadCall);
        g_armFuncTable = table.data();
        for (const ArmFuncMapping* f = g_armFunctions; f->host != nullptr; f++)
            table[(f->guest - g_armLayout.codeBase) / 4] = f->host;
        bool value = false;
        for (const ArmImport* i = g_armImports; i->name != nullptr; i++)
            if (i->data && strcmp(i->name, "host_value") == 0)
            {
                arm::Store<uint32_t>(guest.data(), i->guest, 500);
                value = true;
            }
        Expect(value, "the imported object is known");

        auto call = [&](const char* name, uint32_t a, uint32_t b = 0) {
            ArmContext ctx{};
            ctx.r[0] = a;
            ctx.r[1] = b;
            const uint32_t stack = uint32_t(guest.size()) - 16;
            ctx.r[13] = stack;
            if (setjmp(g_trap) != 0)
                return 0xDEADu;
            arm::Target(ctx, image.exports.at(name))(ctx, guest.data());
            return ctx.r[0];
        };
        Expect(call("is_ready", 0) == 0, "nothing ran yet");
        for (const uint32_t* function = g_armInitializers; *function != 0; function++)
        {
            ArmContext ctx{};
            arm::Target(ctx, *function)(ctx, guest.data());
        }
        Expect(call("is_ready", 0) == 5, "the initializers");
        Expect(call("sum_to", 100) == 5050, "a loop");
        Expect(call("pick", 0) == 10 && call("pick", 1) == 20 && call("pick", 2) == 30 && call("pick", 3) == 10 &&
                   call("pick", 4) == 0xFFFFFFFF,
            "a switch");
        Expect(call("fibonacci", 20) == 6765, "recursion");
        Expect(call("tail", 1) == 2002, "a tail call and a literal");
        Expect(call("apply", 0, 21) == 42 && call("apply", 1, 10) == 55 && call("apply", 2, 0xF) == 0xF0,
            "a table of functions");
        Expect(call("local_pointer", 5) == 12, "a local function's address made from the GOT's");
        Expect(call("imported", 3, 4) == 507, "imports");
        Expect(call("floats", std::bit_cast<uint32_t>(1.25f)) == std::bit_cast<uint32_t>(2.5f), "d8 across a call");
        Expect(call("jumps", 100) == 142, "setjmp and longjmp");
        Expect(call("checked", 1) == 1 && call("checked", 0) == 0xDEAD, "a call that never returns");
        Expect(call("checked_unknown", 1) == 1 && call("checked_unknown", 0) == 0xDEAD && g_lastImport == "host_fail",
            "an unknown call that never returns");

        ArmContext ctx{};
        const bool trapped = setjmp(g_trap) != 0;
        if (!trapped)
            arm::Target(ctx, image.exports.at("sum_to") + 2)(ctx, guest.data());
        Expect(trapped, "a call to no function");
    }

    // A constant may be a place in the code by chance, seen from the GOT: what is there must read as code.
    void TestGuessedFunctions()
    {
        constexpr uint32_t words[] = {
            0xE59F3004, // 1000: ldr r3, 100C
            0xE59F2004, // 1004: ldr r2, 1010
            0xE12FFF1E, // 1008: bx lr
            0x00001014, // 100C: not a function's address
            0x0000101C, // 1010: one
            0x00000000,
            0xFFFEFFFF, // 1014: constants, the second no instruction
            0xE3A00001, // 101C: mov r0, #1
            0xE12FFF1E, // 1020: bx lr
        };
        armrecomp::Image image;
        image.base = 0x1000;
        image.bytes.resize(sizeof words);
        memcpy(image.bytes.data(), words, sizeof words);
        image.code = { { 0x1000, 0x1000 + sizeof words } };
        image.functions = { { 0x1000, "" } };
        armrecomp::Translator translator(image);
        translator.Analyze();
        for (const auto& [address, function] : translator.Functions())
            translator.Translate(function);
        Expect(translator.Functions().contains(0x101C), "a function only a constant leads to");
        Expect(!translator.Functions().contains(0x1014) && translator.Problems().empty(), "constants are not code");
    }

    uint32_t Word(const std::vector<uint8_t>& bytes, size_t at)
    {
        uint32_t value;
        memcpy(&value, bytes.data() + at, 4);
        return value;
    }

    // A library may hold some Thumb code (a texture encoder, say) and constants in its code that loading changes.
    void TestMixedLibrary()
    {
        const uint32_t base = g_armLayout.imageBase;
        std::vector<uint8_t> bytes(std::begin(g_library), std::end(g_library));
        const armrecomp::Image plain = armrecomp::LoadElf(bytes, base);
        const uint32_t pick = plain.exports.at("pick"), isReady = plain.exports.at("is_ready");
        int symbols = 0, relocations = 0;
        for (size_t at = 0; at + 12 <= bytes.size(); at += 4)
            if (Word(bytes, at) == pick - base && bytes[at + 8] == 0x12) // the symbol's value, size and kind
                bytes[at] |= 1, symbols++;
            else if (relocations == 0 && Word(bytes, at) > isReady - base && Word(bytes, at) < bytes.size() * 2 &&
                     Word(bytes, at + 4) == 23) // R_ARM_RELATIVE
            {
                const uint32_t where = isReady + 16 - base; // the constant after its code
                memcpy(bytes.data() + at, &where, 4);
                relocations++;
            }
        Expect(symbols == 1 && relocations == 1, "the library is changed");
        const armrecomp::Image image = armrecomp::LoadElf(bytes, base);
        Expect(plain.IsCode(pick) && !image.IsCode(pick) && !image.functions.contains(pick), "Thumb code is left out");
        Expect(image.IsCode(isReady), "the code around it is not");
        Expect(image.Word(isReady + 16) == plain.Word(isReady + 16) + base, "a constant in the code is relocated");
    }

    void TestBadLibraries()
    {
        auto refused = [](std::vector<uint8_t> bytes, uint32_t base = g_armLayout.imageBase) {
            try
            {
                armrecomp::LoadElf(bytes, base);
            }
            catch (const std::runtime_error&)
            {
                return true;
            }
            return false;
        };
        const std::vector<uint8_t> whole(std::begin(g_library), std::end(g_library));
        Expect(!refused(whole), "the whole library");
        Expect(refused({}) && refused(whole, g_armLayout.imageBase + 4), "an empty file, an unaligned base");
        std::vector<uint8_t> x86 = whole;
        x86[18] = 3;
        Expect(refused(x86), "another processor's library");
        std::vector<uint8_t> hardFloat = whole;
        hardFloat[37] |= 4;
        Expect(refused(hardFloat), "a hard-float library");
        // Cut anywhere or with any byte changed: refused or loaded, never read out of bounds (the sanitizers watch).
        for (size_t size = 0; size < whole.size(); size += 7)
            Expect(refused({ whole.begin(), whole.begin() + ptrdiff_t(size) }), "a cut library");
        for (size_t at = 0; at < whole.size(); at++)
        {
            std::vector<uint8_t> changed = whole;
            changed[at] ^= 0x41;
            refused(changed);
        }
    }
}

extern "C" void ArmBadCall(ArmContext& __restrict, uint8_t*) { longjmp(g_trap, 1); }
extern "C" void ArmTrap(ArmContext&, uint32_t) { longjmp(g_trap, 1); }
extern "C" void ArmMissingImport(ArmContext&, const char* name) { g_lastImport = name; }
extern "C" jmp_buf* ArmSetjmpBuffer(ArmContext& ctx, uint32_t)
{
    g_jumpContext = ctx;
    return &g_jump;
}
ARM_FUNC(imp_longjmp)
{
    const uint32_t value = ctx.r[1];
    ctx = g_jumpContext;
    longjmp(g_jump, int(value));
}
ARM_FUNC(imp_host_add) { ctx.r[0] += ctx.r[1]; }

int main()
{
    TestSamples();
    TestSwap();
    TestLibrary();
    TestGuessedFunctions();
    TestMixedLibrary();
    TestBadLibraries();
    printf(g_failures == 0 ? "OK\n" : "%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
