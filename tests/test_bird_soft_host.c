/* SPDX-License-Identifier: GPL-3.0-only */
/* Compare the integer PCS helpers to native IEEE hardware on a hard-float host. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>

#define Z8_BIRD_SOFT_HOST_TEST
#define sqrt bird_soft_sqrt
#include "../modules/bird-af/bird_soft.c"
#undef sqrt

static U bits(double x) { union { U u; double d; } v = {.d=x}; return v.u; }
static double fp(U x) { union { U u; double d; } v = {.u=x}; return v.d; }
static W bitsf(float x) { union { W u; float f; } v = {.f=x}; return v.u; }
static float fpf(W x) { union { W u; float f; } v = {.u=x}; return v.f; }
static U rng = UINT64_C(0xfedcba987654321);
static U sample(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static void check(U a, U b)
{
    double x = fp(a), y = fp(b);
    float s = fpf((W)a), t = fpf((W)b);
    /* NaN payloads are implementation-defined. All other outcomes are
     * compared bit-for-bit, including signed zero and subnormals. */
#define CHECK64(call, ref) do { \
    U got = (call), want = bits(ref); \
    if (got != want && !(mag(want) > INF && mag(got) > INF)) { \
        fprintf(stderr, "%s: %llx %llx => %llx, expected %llx\n", \
                #call, (unsigned long long)a, (unsigned long long)b, \
                (unsigned long long)got, (unsigned long long)want); \
        abort(); \
    } \
} while (0)
#define CHECK32(call, ref) do { \
    W got = (call), want = bitsf(ref); \
    assert(got == want || (isnan(fpf(want)) && isnan(fpf(got)))); \
} while (0)
    CHECK64(__adddf3(a,b), x+y);
    CHECK64(__subdf3(a,b), x-y);
    CHECK64(__muldf3(a,b), x*y);
    CHECK64(__divdf3(a,b), x/y);
    CHECK64(bird_soft_sqrt(a), sqrt(x));
    CHECK64(__extendsfdf2((W)a), (double)s);
    CHECK32(__truncdfsf2(a), (float)x);
    CHECK32(__subsf3((W)a,(W)b), s-t);
    CHECK64(__floatdidf((int64_t)a), (double)(int64_t)a);
    CHECK64(__floatundidf(a), (double)a);
    CHECK64(__floatsidf((int32_t)a), (double)(int32_t)a);
    CHECK64(__floatunsidf((W)a), (double)(W)a);
    assert(__fixdfdi(a) == (isnan(x) ? 0 : x >= 0x1p63 ? INT64_MAX :
                             x <= -0x1p63 ? INT64_MIN : (int64_t)x));
    assert(__fixdfsi(a) == (isnan(x) ? 0 : x >= 0x1p31 ? INT32_MAX :
                             x <= -0x1p31 ? INT32_MIN : (int32_t)x));
    assert((__unorddf2(a,b) != 0) == (isnan(x) || isnan(y)));
    assert((__ledf2(a,b) <= 0) == (x <= y));
    assert((__ledf2(a,b) == 0) == (x == y));
    assert((__gedf2(a,b) >= 0) == (x >= y));
    assert((__gtsf2((W)a,(W)b) > 0) == (s > t));
    assert((__ltsf2((W)a,(W)b) < 0) == (s < t));
}

int main(void)
{
    U edge[] = {
        0, 1, 2, 3, ONE - 1, ONE, ONE + 1, INF - 1, INF, INF + 1, QNAN,
        bits(0.5), bits(1.0), bits(2.0), bits(3.0), bits(1.5), bits(1.0)-1,
        bits(1.0)+1, bits(0x1p-53), bits(0x1p-54), bits(0x1p-149), bits(0x1p-150),
        bits(0x1.000001p0), bits(0x1.000003p0), bits(0x1p31), bits(0x1p63),
        0x007fffff, 0x00800000, 0x7f7fffff, 0x7f800000, 0x7fc00001, 0x80000000
    };
    for (unsigned i=0; i<sizeof(edge)/sizeof(edge[0]); ++i)
        for (unsigned j=0; j<sizeof(edge)/sizeof(edge[0]); ++j)
            for (unsigned k=0; k<4; ++k)
                check(edge[i] ^ ((U)(k&1)<<63), edge[j] ^ ((U)(k>>1)<<63));
    /* Both parities of every exponent, and the boundaries at which
     * sqrt, quotient-digit corrections and final rounding can change. */
    for (U e=0; e<2047; ++e) {
        U lo = e << 52, hi = lo + ONE - 1;
        check(lo, bits(1.0) + 1);
        check(lo + 1, bits(1.0) - 1);
        check(hi, bits(1.0) + ((1u << 21) - 1));
        check(hi - 1, bits(2.0));
        check(lo + (ONE >> 1), lo + (ONE >> 1) - 1);
        check(hi, hi - 1);
    }
    /* Cancellation at the smallest normal and ordinary binade edges. */
    for (U d=0; d<=64; ++d) {
        U a = bits(1.0), b = a - (d << 52);
        check(a, b | SIGN);
        check(a, (b + ONE - 1) | SIGN);
        check(ONE + d, (ONE - 1) | SIGN);
        check(ONE - 1, (ONE - d - 1) | SIGN);
    }
    for (unsigned i=0; i<200000; ++i) {
        U a = sample(), b = sample();
        check(a,b);
        /* Nearby exponents exercise cancellation and exact halfway rounding. */
        check(a,(b & ~INF) | (a & INF));
        check(a & (ONE-1), b);
    }
    puts("PASS: binary64 and binary32 helper differential checks");
    return 0;
}
