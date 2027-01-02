// Translates invented PowerPC synchronisation idioms with XenonRecomp, with the games' *_as_local options, into a
// header for xenonrecomp_ordering_test.cpp. No game code.
#include "recompiler.h"
#include <utility>
#include <vector>

namespace
{
    constexpr uint32_t Blr = 0x4E800020;
    constexpr uint32_t Isync = 0x4C00012C;
    constexpr uint32_t Sync = 0x7C0004AC;
    constexpr uint32_t Lwsync = 0x7C2004AC;

    constexpr uint32_t D(uint32_t op, uint32_t t, uint32_t a, int32_t displacement)
    {
        return (op << 26) | (t << 21) | (a << 16) | (uint32_t(displacement) & 0xFFFF);
    }
    constexpr uint32_t X(uint32_t xo, uint32_t t, uint32_t a, uint32_t b, uint32_t rc = 0)
    {
        return (31u << 26) | (t << 21) | (a << 16) | (b << 11) | (xo << 1) | rc;
    }
    constexpr uint32_t Lwz(uint32_t t, uint32_t a, int32_t d) { return D(32, t, a, d); }
    constexpr uint32_t Stw(uint32_t s, uint32_t a, int32_t d) { return D(36, s, a, d); }
    constexpr uint32_t Li(uint32_t t, int32_t v) { return D(14, t, 0, v); }
    constexpr uint32_t Addi(uint32_t t, uint32_t a, int32_t v) { return D(14, t, a, v); }
    constexpr uint32_t Cmpwi(uint32_t a, int32_t v) { return D(11, 0, a, v); } // cr0
    constexpr uint32_t Cmpw(uint32_t a, uint32_t b) { return X(0, 0, a, b); }  // cr0
    constexpr uint32_t Add(uint32_t t, uint32_t a, uint32_t b) { return X(266, t, a, b); }
    constexpr uint32_t Lwarx(uint32_t t, uint32_t a, uint32_t b) { return X(20, t, a, b); }
    constexpr uint32_t Stwcx(uint32_t s, uint32_t a, uint32_t b) { return X(150, s, a, b, 1); }
    constexpr uint32_t Bne(int32_t displacement) { return D(16, 4, 2, displacement); } // bc 4, cr0.eq
} // namespace

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        fprintf(stderr, "usage: ArkeyanXenonRecompOrderingGen <output header>\n");
        return 2;
    }
    // r3 points at the shared words, r4 is an argument, r5 and r6 (argument registers, so in the context) the results;
    // r11, a local, holds the reservation as the games' compilers have it.
    const std::pair<const char*, std::vector<uint32_t>> bodies[] = {
        // The console's spin lock: acquire lwarx/cmpwi/bne/stwcx./bne/isync, a plain counter at 4(r3) inside,
        // release lwsync; stw 0. The control has no lwsync: the counter's store may pass the release.
        { "ord_lock_add", { Lwarx(11, 0, 3), Cmpwi(11, 0), Bne(-8), Stwcx(4, 0, 3), Bne(-16), Isync, Lwz(6, 3, 4),
                              Addi(6, 6, 1), Stw(6, 3, 4), Lwsync, Li(11, 0), Stw(11, 3, 0), Blr } },
        { "ord_lock_add_plain", { Lwarx(11, 0, 3), Cmpwi(11, 0), Bne(-8), Stwcx(4, 0, 3), Bne(-16), Isync, Lwz(6, 3, 4),
                                    Addi(6, 6, 1), Stw(6, 3, 4), Li(11, 0), Stw(11, 3, 0), Blr } },
        // A wait that only reads the reservation until the word is 0: no store in the loop, r11 a local as in the games.
        { "ord_spin_wait", { Lwarx(11, 0, 3), Cmpwi(11, 0), Bne(-8), Blr } },
        // An atomic add of r4; the control is a plain load, add, store.
        { "ord_atomic_add", { Lwarx(5, 0, 3), Add(5, 5, 4), Stwcx(5, 0, 3), Bne(-12), Blr } },
        { "ord_plain_add", { Lwz(5, 3, 0), Add(5, 5, 4), Stw(5, 3, 0), Blr } },
        // Message passing: data at 128(r3) (another cache line), then the flag at 0(r3), both r4.
        { "ord_mp_write", { Stw(4, 3, 128), Lwsync, Stw(4, 3, 0), Blr } },
        { "ord_mp_write_plain", { Stw(4, 3, 128), Stw(4, 3, 0), Blr } },
        // The readers: the flag into r5, then the data into r6. The isync one is the compilers' acquire after a
        // plain load: a compare of the value with itself, a branch to the next instruction, isync.
        { "ord_mp_read_lwsync", { Lwz(5, 3, 0), Lwsync, Lwz(6, 3, 128), Blr } },
        { "ord_mp_read_isync", { Lwz(5, 3, 0), Cmpw(5, 5), Bne(4), Isync, Lwz(6, 3, 128), Blr } },
        { "ord_mp_read_plain", { Lwz(5, 3, 0), Lwz(6, 3, 128), Blr } },
        // Store buffering (Dekker): 1 into 0(r3), then read 0(r4) into r6.
        { "ord_sb_sync", { Li(5, 1), Stw(5, 3, 0), Sync, Lwz(6, 4, 0), Blr } },
        { "ord_sb_plain", { Li(5, 1), Stw(5, 3, 0), Lwz(6, 4, 0), Blr } },
    };

    Recompiler locals; // the games' options (games/*/*/config/*.toml)
    locals.config.ctrAsLocalVariable = locals.config.xerAsLocalVariable =
        locals.config.reservedRegisterAsLocalVariable = true;
    locals.config.crRegistersAsLocalVariables = locals.config.nonArgumentRegistersAsLocalVariables = true;
    locals.config.nonVolatileRegistersAsLocalVariables = true;
    locals.println("#define PPC_CONFIG_H_INCLUDED");
    locals.println("#include <ppc_context.h>\n");
    std::vector<std::vector<uint8_t>> code;
    size_t base = 0x82000000;
    for (const auto& [name, words] : bodies)
    {
        auto& bytes = code.emplace_back();
        for (uint32_t word : words)
            for (int i = 0; i < 4; i++)
                bytes.push_back(uint8_t(word >> (24 - 8 * i)));
        locals.image.Map(name, base, uint32_t(bytes.size()), SectionFlags_Code, bytes.data());
        locals.image.symbols.emplace(name, base, bytes.size(), Symbol_Function);
        if (!locals.Recompile(Function(base, bytes.size())))
        {
            fprintf(stderr, "%s: not translated\n", name);
            return 1;
        }
        base += 0x1000;
    }
    std::ofstream(argv[1], std::ios::binary) << locals.out;
    return 0;
}
