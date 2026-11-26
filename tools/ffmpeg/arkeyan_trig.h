/*
 * Sine and cosine for FFmpeg's start-up tables in Arkeyan's builds: tools/ffmpeg/build.sh includes this header first in
 * the files that compute them. The C library's sin and cos differ in the last bit between macOS, glibc and Windows, and
 * those tables shape the samples a game mixes into its own state, so two computers in an online session must compute
 * the same ones. Only additions, multiplications and floor are used, in an order the compiler keeps (FP_CONTRACT OFF):
 * every computer gets the same bits. Accurate to about one unit in the last place of a double, for the angles of these
 * tables (a few turns at most).
 */
#ifndef ARKEYAN_TRIG_H
#define ARKEYAN_TRIG_H

#include <math.h>

#pragma STDC FP_CONTRACT OFF

static inline double arkeyan_trig(double x, int cosine)
{
    /* x = k pi/2 + r, |r| <= pi/4. pi/2 = P1 + P2 with P1 on 33 bits: k P1 is exact for any k these tables reach. */
    const double k = floor(x * 0x1.45f306dc9c883p-1 + 0.5);
    const double r = (x - k * 0x1.921fb54400000p+0) - k * 0x1.0b4611a626331p-34;
    const double r2 = r * r;
    /* Taylor series to r^19 and r^18, by Horner's rule: the next terms are below 2^-60 of the result when |r| <= pi/4.
     * The coefficients are (-1)^n / (2n+1)! and (-1)^n / (2n)!, rounded to the nearest double. */
    static const double sinTerms[10] = { 1.0, -0x1.5555555555555p-3, 0x1.1111111111111p-7, -0x1.a01a01a01a01ap-13,
        0x1.71de3a556c734p-19, -0x1.ae64567f544e4p-26, 0x1.6124613a86d09p-33, -0x1.ae7f3e733b81fp-41,
        0x1.952c77030ad4ap-49, -0x1.2f49b46814157p-57 };
    static const double cosTerms[10] = { 1.0, -0x1.0000000000000p-1, 0x1.5555555555555p-5, -0x1.6c16c16c16c17p-10,
        0x1.a01a01a01a01ap-16, -0x1.27e4fb7789f5cp-22, 0x1.1eed8eff8d898p-29, -0x1.93974a8c07c9dp-37,
        0x1.ae7f3e733b81fp-45, -0x1.6827863b97d97p-53 };
    double s = sinTerms[9], c = cosTerms[9];
    for (int n = 8; n >= 0; --n)
    {
        s = sinTerms[n] + r2 * s;
        c = cosTerms[n] + r2 * c;
    }
    s *= r;
    /* The quarter turn k picks the function and its sign; cos(x) = sin(x + pi/2). */
    const int quarter = (int)((long long)k & 3) + (cosine ? 1 : 0);
    switch (quarter & 3)
    {
    case 0: return s;
    case 1: return c;
    case 2: return -s;
    default: return -c;
    }
}

#undef sin
#undef cos
#undef sinf
#undef cosf
#define sin(x) arkeyan_trig((double)(x), 0)
#define cos(x) arkeyan_trig((double)(x), 1)
#define sinf(x) ((float)arkeyan_trig((double)(float)(x), 0))
#define cosf(x) ((float)arkeyan_trig((double)(float)(x), 1))

#endif
