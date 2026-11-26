// The floating-point rules an online session between two systems relies on (docs/runtime/host/netplay.md, "A Mac and a
// Windows PC"): the compiler keeps a*b+c as two roundings, and FFmpeg's start-up tables come out with the same bits on
// every computer. tools/ci/run.sh runs this on arm64 macOS and on x86-64 Linux and Windows: the fingerprint below is the
// same on all three. ./ArkeyanFloatRulesTest
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{
    // Out of line, with the operands known only at run time, so that the compiler sees a plain a*b+c (as in the
    // translated code) and neither folds it nor keeps it apart because of a volatile read.
    [[gnu::noinline]] double MultiplyAdd(double a, double b, double c) { return a * b + c; }
    [[gnu::noinline]] float MultiplyAdd(float a, float b, float c) { return a * b + c; }
}

// After the multiply-adds: its FP_CONTRACT OFF holds to the end of this file.
#include "../../tools/ffmpeg/arkeyan_trig.h"

namespace
{
    int g_failures = 0;
    void Check(bool condition, const char* what)
    {
        if (!condition)
        {
            fprintf(stderr, "FAIL %s\n", what);
            ++g_failures;
        }
    }

    // How far apart two floats are, in units in the last place.
    int64_t Ulps(float a, float b)
    {
        int32_t x, y;
        memcpy(&x, &a, sizeof x);
        memcpy(&y, &b, sizeof y);
        return x > y ? int64_t(x) - y : int64_t(y) - x;
    }

    uint64_t g_hash = 14695981039346656037ull;
    void Mix(float value)
    {
        uint32_t bits;
        memcpy(&bits, &value, sizeof bits);
        for (int i = 0; i < 4; ++i)
            g_hash = (g_hash ^ ((bits >> (8 * i)) & 0xFF)) * 1099511628211ull;
    }
}

int main()
{
    // (1 + 2^-27)(1 - 2^-27) = 1 - 2^-54, which rounds to 1: plus -1 that is 0, while one fused rounding keeps -2^-54.
    // An arm64 build without -ffp-contract=off gives -2^-54 here, an x86-64 one without FMA gives 0.
    volatile double a = 1.0 + 0x1p-27, b = 1.0 - 0x1p-27, c = -1.0;
    Check(MultiplyAdd(a, b, c) == 0.0, "a*b+c is rounded twice (-ffp-contract=off)");
    volatile float fa = 1.0f + 0x1p-13f, fb = 1.0f - 0x1p-13f, fc = -1.0f;
    Check(MultiplyAdd(fa, fb, fc) == 0.0f, "a*b+c in float is rounded twice");

    // The angles of FFmpeg's WMA Pro tables: the sine windows (libavcodec/sinewin_tablegen.h), the transforms' cosine
    // tables (libavutil/tx_template.c) and wmaprodec.c's sin64.
    int differFromLibrary = 0, values = 0;
    for (int n = 64; n <= 8192; n *= 2)
        for (int i = 0; i < n; ++i)
        {
            const float mine = sinf((i + 0.5) * (M_PI / (2.0 * n)));
            Mix(mine);
            differFromLibrary += Ulps(mine, (std::sin)(float((i + 0.5) * (M_PI / (2.0 * n))))) > 1;
            ++values;
        }
    for (int m = 16; m <= 8192; m *= 2)
    {
        const double freq = 2 * M_PI / m;
        for (int i = 0; i <= m / 4; ++i)
        {
            const float mine = float(cos(i * freq));
            Mix(mine);
            differFromLibrary += Ulps(mine, float((std::cos)(i * freq))) > 1;
            ++values;
        }
    }
    for (int i = 0; i < 33; ++i)
    {
        const float mine = float(sin(i * M_PI / 64.0));
        Mix(mine);
        differFromLibrary += Ulps(mine, float((std::sin)(i * M_PI / 64.0))) > 1;
        ++values;
    }
    printf("%d table values, fingerprint %016llx, %d more than a last bit from this C library\n", values,
        static_cast<unsigned long long>(g_hash), differFromLibrary);
    Check(g_hash == 0xeb0766d8a866ff80ull, "FFmpeg's tables have the same bits on every computer");
    // The tables stay those of an accurate library (whose sinf differs between arm64 and x86-64 macOS in about one value
    // in a hundred): never more than a last bit away.
    Check(differFromLibrary == 0, "the tables stay within a last bit of the C library");

    printf("%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
