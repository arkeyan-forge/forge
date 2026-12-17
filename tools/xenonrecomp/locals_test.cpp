// Registers as locals against every register in the context (locals_sample_gen.cpp): each sample runs both ways from
// the same registers and memory and must leave what its caller can see the same.
#include <csetjmp>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct PPCContext;
typedef void PPCFunc(PPCContext& __restrict__ ctx, uint8_t* base);
static PPCFunc* IndirectTarget(uint32_t address);
#define PPC_CALL_INDIRECT_FUNC(x) IndirectTarget(x)(ctx, base)
#include <xenonrecomp_locals_sample.h>

static bool g_local = false; // which translation an indirect call goes to
static PPCFunc* IndirectTarget(uint32_t address)
{
    for (const auto& target : g_localsTargets)
        if (target.address == address)
            return g_local ? target.local : target.full;
    fprintf(stderr, "no function at 0x%X\n", address);
    std::abort();
}

static jmp_buf g_jmpBuffer; // the samples use one guest jmp_buf
extern "C" jmp_buf* ppc_setjmp_buf(uint32_t) { return &g_jmpBuffer; }
extern "C" jmp_buf* ppc_longjmp_buf(uint32_t) { return &g_jmpBuffer; }

namespace
{
    constexpr uint32_t MemorySize = 0x10000, StackTop = 0x8000, StackBottom = 0x7000; // r1 and its frames' floor
    alignas(0x10) uint8_t g_memory[2][MemorySize];

    uint64_t g_seed = 0x9E3779B97F4A7C15ull;
    uint64_t Next()
    {
        g_seed ^= g_seed << 13;
        g_seed ^= g_seed >> 7;
        g_seed ^= g_seed << 17;
        return g_seed;
    }

    // The GPRs are r3 first, then r0-r2, r4-r31 (ppc_context.h); the FPRs and VRs are in order.
    template <typename Context>
    auto& Gpr(Context& ctx, int index)
    {
        return (&ctx.r3)[index == 3 ? 0 : index < 3 ? index + 1 : index];
    }

    void Seed(PPCContext& ctx)
    {
        ctx = {};
        for (int i = 0; i < 32; ++i)
            Gpr(ctx, i).u64 = Next() & 0xFFFF; // small: the samples add them
        for (auto* f = &ctx.f0; f <= &ctx.f31; ++f)
            f->f64 = double(Next() % 1000) / 8;
        for (auto* v = &ctx.v0; v <= &ctx.v127; ++v)
            v->u64[0] = Next(), v->u64[1] = Next();
        for (auto* cr = &ctx.cr0; cr <= &ctx.cr7; ++cr)
            cr->lt = Next() & 1, cr->gt = Next() & 1, cr->eq = Next() & 1, cr->so = 0;
        ctx.ctr.u64 = Next();
        ctx.lr = 0x82000000 | (Next() & 0xFFFC);
        ctx.r1.u64 = StackTop;
    }

    // What the caller sees: the results, r1, r13, and every register the ABI keeps across a call; guest memory but
    // the stack below r1, where the full translation saves registers the other one keeps in host registers.
    int Differences(const PPCContext& a, const PPCContext& b, const uint8_t* memoryA, const uint8_t* memoryB)
    {
        int differences = 0;
        auto check = [&](bool same, const char* what, int index) {
            if (!same)
            {
                fprintf(stderr, "  %s%d differs\n", what, index);
                ++differences;
            }
        };
        for (int i = 1; i < 32; i = i == 1 ? 3 : i == 4 ? 13 : i + 1)
            check(Gpr(a, i).u64 == Gpr(b, i).u64, "r", i);
        const PPCRegister* fa = &a.f0;
        const PPCRegister* fb = &b.f0;
        check(fa[1].u64 == fb[1].u64, "f", 1);
        for (int i = 14; i < 32; ++i)
            check(fa[i].u64 == fb[i].u64, "f", i);
        const PPCVRegister* va = &a.v0;
        const PPCVRegister* vb = &b.v0;
        for (int i = 2; i < 128; i = i == 2 ? 14 : i == 31 ? 64 : i + 1)
            check(memcmp(&va[i], &vb[i], sizeof(PPCVRegister)) == 0, "v", i);
        for (int i = 2; i <= 4; ++i)
        {
            const PPCCRRegister& ca = (&a.cr0)[i];
            const PPCCRRegister& cb = (&b.cr0)[i];
            check(ca.lt == cb.lt && ca.gt == cb.gt && ca.eq == cb.eq && ca.so == cb.so, "cr", i);
        }
        check(memcmp(memoryA, memoryB, StackBottom) == 0, "memory below the stack ", 0);
        check(memcmp(memoryA + StackTop, memoryB + StackTop, MemorySize - StackTop) == 0, "memory above r1 ", 0);
        return differences;
    }
} // namespace

int main()
{
    static PPCContext contexts[2];
    int checks = 0, failures = 0;
    for (const auto& sample : g_localsSamples)
    {
        for (int round = 0; round < 4; ++round) // other registers and memory each time
        {
            const uint64_t seed = g_seed;
            for (int local = 0; local < 2; ++local)
            {
                g_seed = seed;
                Seed(contexts[local]);
                for (uint32_t i = 0; i < MemorySize; ++i)
                    g_memory[local][i] = uint8_t(Next());
                g_local = local != 0;
                (local ? sample.local : sample.full)(contexts[local], g_memory[local]);
            }
            ++checks;
            if (Differences(contexts[0], contexts[1], g_memory[0], g_memory[1]) != 0)
            {
                ++failures;
                fprintf(stderr, "FAIL %s (round %d): r3 0x%llX full, 0x%llX local\n", sample.name, round,
                    (unsigned long long)contexts[0].r3.u64, (unsigned long long)contexts[1].r3.u64);
            }
        }
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
