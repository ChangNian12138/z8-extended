/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Integer implementations of the operations emitted by Clang's AAPCS64
 * soft-float PCS for Bird AF. Each argument is its IEEE encoding in a GPR.
 * Binary64/32, nearest ties to even, gradual underflow. No FPSR side effects.
 * No external runtime or cross-PCS calls. Keep this unit free of FP types.
 */
#include <stdint.h>

typedef uint64_t U;
typedef uint32_t W;
#define SIGN (UINT64_C(1) << 63)
#define INF  (UINT64_C(2047) << 52)
#define ONE  (UINT64_C(1) << 52)
#define QNAN (INF | (ONE >> 1))

static U mag(U a) { return a & ~SIGN; }
static U nan2(U a, U b)
{
    if (mag(a) > INF) return a | (ONE >> 1);
    if (mag(b) > INF) return b | (ONE >> 1);
    return QNAN;
}

/* Shift right, preserving any discarded one in the sticky bit. */
static U shr(U a, unsigned n)
{
    if (!n) return a;
    if (n >= 64) return a != 0;
    return (a >> n) | ((a << (64 - n)) != 0);
}

static U nearest(U m)
{
    /* Includes at most 56 significant bits plus a carry. */
    return (m + 3 + ((m >> 3) & 1)) >> 3;
}

/* Value = (-1)^s * m * 2^(e-55). Three low bits are guard/round/sticky.
 * Add the implicit leading bit to the exponent so a carry rounds normally. */
static U finish(U s, int e, U m)
{
    if (!m) return s;
    int n = __builtin_clzll(m) - 8;
    e -= n;
    m = n < 0 ? shr(m, -n) : (m << n);
    if (e > 1023) return s | INF;
    if (e < -1022) {
        m = shr(m, -1022 - e);
        e = -1022;
    }
    return s | (((U)(e + 1022) << 52) + nearest(m));
}

/* Nonzero finite magnitude, normalized to bit 52. */
static inline __attribute__((always_inline)) U unpack(U a, int *e)
{
    int field = a >> 52;
    *e = field - 1023;
    if (field) return ONE | (a & (ONE - 1));
    int n = __builtin_clzll(a) - 11;
    *e = -1022 - n;
    return a << n;
}

U __adddf3(U a, U b)
{
    if (mag(a) < mag(b)) { U t = a; a = b; b = t; }
    U x = mag(a), y = mag(b), opposite = (a ^ b) & SIGN;
    if (x >= INF)
        return (x > INF || (y == INF && opposite)) ? nan2(a,b) : a;
    if (opposite && x == y) return 0;
    if (!y) return a;
    /* Subnormal operands use the lowest normal exponent, without the
     * implicit leading bit. Alignment needs no separate normalization. */
    int ex = x >> 52, ey = y >> 52;
    if (ey) {
        /* Magnitudes are sorted, so both operands are normal here. */
        x = (x & (ONE-1)) | ONE;
        y = (y & (ONE-1)) | ONE;
    } else {
        ey = 1;
        if (ex) x = (x & (ONE-1)) | ONE;
        else ex = 1;
    }
    x <<= 3;
    y <<= 3;
    unsigned d = ex - ey;
    if (d >= 56) return a;
    /* With at most three places of alignment the guard bits suffice. */
    if (d <= 3) y >>= d;
    else y = (y >> d) | ((y << (64 - d)) != 0);
    U m = opposite ? x-y : x+y;
    if (m >= (ONE << 4)) {
        if (++ex == 2047) return (a & SIGN) | INF;
        m = (m >> 1) | (m & 1);
    } else if (m < (ONE << 3)) {
        /* Exact cancellation (including +0 + -0) was handled above. */
        int n = __builtin_clzll(m) - 8;
        if (n >= ex) n = ex-1;
        m <<= n;
        ex -= n;
    }
    return (a & SIGN) | (((U)(ex-1) << 52) + nearest(m));
}

U __subdf3(U a, U b) { return __adddf3(a, b ^ SIGN); }

/* Here m is in [2^55, 2^57) with sticky low bit. */
static U product(U s, int e, U m)
{
    if (m >= (ONE << 4)) {
        m = (m >> 1) | (m & 1);
        e++;
    }
    if ((unsigned)(e + 1022) <= 2045)
        return s | (((U)(e + 1022) << 52) + nearest(m));
    return finish(s, e, m);
}

U __muldf3(U a, U b)
{
    U x = mag(a), y = mag(b), s = (a ^ b) & SIGN;
    int ex = x >> 52, ey = y >> 52;
    if ((unsigned)(ex - 1) < 2046 && (unsigned)(ey - 1) < 2046) {
        /* Exact scaling by a power of two within the normal range. */
        if (!(y & (ONE-1)) && (unsigned)(ex + ey - 1024) < 2046)
            return s | (x + ((U)(ey-1023) << 52));
        x = (x & (ONE-1)) | ONE;
        y = (y & (ONE-1)) | ONE;
        ex -= 1023;
        ey -= 1023;
    } else {
        if (x >= INF || y >= INF)
            return x > INF || y > INF || !x || !y ? nan2(a,b) : s | INF;
        if (!x || !y) return s;
        x = unpack(x, &ex);
        y = unpack(y, &ey);
    }
    __uint128_t p = (__uint128_t)x * y;
    U m = (U)(p >> 49) | (((U)p << 15) != 0);
    int e = ex + ey;
    return product(s, e, m);
}

U __divdf3(U a, U b)
{
    U x = mag(a), y = mag(b), s = (a ^ b) & SIGN;
    if (x > INF || y > INF || (x == y && (!x || x == INF))) return nan2(a,b);
    if (x == INF || !y) return s | INF;
    if (!x || y == INF) return s;
    int ex, ey;
    x = unpack(x, &ex);
    y = unpack(y, &ey);
    if (y == ONE && (unsigned)(ex - ey + 1022) <= 2045)
        return s | (((U)(ex - ey + 1022) << 52) + x);
    /* Produce 56 fraction bits with two 64-bit divisions. Using the
     * upper 32 divisor bits overestimates each 28-bit digit by at most
     * one: (x/y) * 2^28 < 2^29 and (y>>21) >= 2^31. The true signed
     * remainder fits in 54 bits, so its sign survives modulo 2^64. */
    U q = 0;
    for (int i = 0; i < 2; i++) {
        U digit = (x << 7) / (y >> 21);
        x = (x << 28) - digit*y;
        if (x & SIGN) {
            digit--;
            x += y;
        }
        q = (q << 28) + digit;
    }
    return product(s, ex - ey - 1, q | (x != 0));
}

U sqrt(U a)
{
    if (!mag(a) || a == INF) return a;
    if (a & SIGN || a > INF) return nan2(a,0);
    int e;
    U m = unpack(a, &e);
    m <<= 10 + (e & 1);
    e -= e & 1;
    /* m in [2^62, 2^64). Five integer Newton steps from 2^32 give
     * floor(sqrt(m)) or one more. The real iteration starts with
     * relative error <= 1 and updates d to d^2/(2+2d), so its error
     * is below 2^-45 after five steps. Truncating still gives at
     * least floor(sqrt(m)) by AM-GM. Correct the last unit exactly. */
    U x = UINT64_C(1) << 32;
    for (int i = 0; i < 5; i++) x = (x + m / x) >> 1;
    if (x == (UINT64_C(1) << 32) || x*x > m) x--;

    /* Refine to 53 bits using one more division. With R=m-x^2 <= 2x,
     * (R*2^21)/(2x) overestimates (sqrt(m)-x)*2^21 by <2^-11.
     * Keep the remainder to correct the floor and round to nearest.
     * Exact halfway cannot occur because (q+1/2)^2 is nonintegral. */
    U r = (m-x*x) << 21, t = r / (2*x);
    U q = (x << 21) + t;
    U rest = (r - 2*x*t) << 21;
    if (rest < t*t) {
        rest += 2*q-1;
        q--;
    }
    q += (rest - t*t > q);
    return ((U)(e/2 + 1022) << 52) + q;
}

U __extendsfdf2(W a)
{
    U sign = (U)(a >> 31) << 63;
    W field = (a >> 23) & 255, frac = a & 0x7fffff;
    if (field == 255) return sign | (frac ? QNAN | ((U)frac << 29) : INF);
    return finish(sign, field ? (int)field - 127 : -126,
                  (U)(frac | (field ? (1u << 23) : 0)) << 32);
}

W __truncdfsf2(U a)
{
    W s = (W)(a >> 63) << 31;
    U x = mag(a);
    if (!x) return s;
    if (x > INF) return s | 0x7fc00000u | (W)((x & (ONE - 1)) >> 29);
    if (x >= (UINT64_C(1151) << 52)) return s | 0x7f800000u;
    int e;
    U m = unpack(x, &e);
    m = shr(m, 26 + (e < -126 ? -126-e : 0));
    return s | ((e < -126 ? 0u : (W)(e + 126) << 23) + (W)nearest(m));
}

/* Binary32 inputs have at most 24 significant bits. The widened product
 * is exact, and the guard bits also suffice for an ordinary sum or ratio. */
W __addsf3(W a, W b)
{
    return __truncdfsf2(__adddf3(__extendsfdf2(a), __extendsfdf2(b)));
}

W __mulsf3(W a, W b)
{
    return __truncdfsf2(__muldf3(__extendsfdf2(a), __extendsfdf2(b)));
}

W __divsf3(W a, W b)
{
    return __truncdfsf2(__divdf3(__extendsfdf2(a), __extendsfdf2(b)));
}

#ifndef Z8_BIRD_SOFT_HOST_TEST
W bird_soft_sqrtf(W) __asm__("sqrtf");
W bird_soft_fmaf(W, W, W) __asm__("fmaf");
#endif

W bird_soft_sqrtf(W a)
{
    return __truncdfsf2(sqrt(__extendsfdf2(a)));
}

W bird_soft_fmaf(W a, W b, W c)
{
    U x = __muldf3(__extendsfdf2(a), __extendsfdf2(b)), y = __extendsfdf2(c);
    if (mag(x) < mag(y)) { U t = x; x = y; y = t; }
    U sum = __adddf3(x, y);
    /* FastTwoSum recovers the exact residual when the binary64 sum lands
     * on a possible binary32 midpoint. Round toward the exact side of the
     * midpoint before narrowing. The exponent range of binary64 contains
     * even the product of two smallest nonzero binary32 subnormals. */
    if (mag(sum) < INF && !(sum & ((UINT64_C(1) << 28) - 1))) {
        U error = __subdf3(y, __subdf3(sum, x));
        if (mag(error)) sum += (sum ^ error) & SIGN ? UINT64_MAX : 1;
    }
    return __truncdfsf2(sum);
}

W __subsf3(W a, W b)
{
    return __truncdfsf2(__subdf3(__extendsfdf2(a), __extendsfdf2(b)));
}

U __floatundidf(U a)
{
    if (!a) return 0;
    /* The top bit is bit 63-n. Bias by 1023 minus the implicit bit. */
    int n = __builtin_clzll(a);
    a <<= n;
    return ((U)(1085-n) << 52) + nearest((a >> 8) | ((a & 255) != 0));
}
static inline __attribute__((always_inline)) U widen32(W a)
{
    if (!a) return 0;
    /* The 32-bit source is exact and needs no rounding. */
    int n = __builtin_clz(a);
    return ((U)(1053-n) << 52) + ((U)a << (21+n));
}
U __floatunsidf(W a) { return widen32(a); }
U __floatdidf(int64_t a)
{
    return ((U)a & SIGN) | __floatundidf(a < 0 ? 0-(U)a : (U)a);
}
U __floatsidf(int32_t a)
{
    return ((U)a & SIGN) | widen32(a < 0 ? 0-(W)a : (W)a);
}

W __floatunsisf(W a) { return __truncdfsf2(widen32(a)); }
W __floatsisf(int32_t a) { return __truncdfsf2(__floatsidf(a)); }

/* Round a 64-bit integer directly to binary32. Going through binary64
 * would lose the distinction between a tie and its immediate neighbours. */
W __floatundisf(U a)
{
    if (!a) return 0;
    int n = __builtin_clzll(a);
    return ((W)(189 - n) << 23) + (W)nearest(shr(a << n, 37));
}

W __floatdisf(int64_t a)
{
    return (W)(((U)a & SIGN) >> 32) | __floatundisf(a < 0 ? 0-(U)a : (U)a);
}

int64_t __fixdfdi(U a)
{
    U x = mag(a);
    if (x > INF || x < (UINT64_C(1023) << 52)) return 0;
    int e;
    U m = unpack(x, &e);
    if (e >= 63) return a & SIGN ? INT64_MIN : INT64_MAX;
    int64_t n = (int64_t)(e >= 52 ? m << (e-52) : m >> (52-e));
    return a & SIGN ? -n : n;
}

int32_t __fixdfsi(U a)
{
    int64_t n = __fixdfdi(a);
    return n < INT32_MIN ? INT32_MIN : n > INT32_MAX ? INT32_MAX : (int32_t)n;
}

W __fixunsdfsi(U a)
{
    int64_t n = __fixdfdi(a);
    return n <= 0 ? 0 : n > UINT32_MAX ? UINT32_MAX : (W)n;
}

int32_t __fixsfsi(W a) { return __fixdfsi(__extendsfdf2(a)); }
int __unordsf2(W a, W b)
{
    return (a & 0x7fffffffu) > 0x7f800000u || (b & 0x7fffffffu) > 0x7f800000u;
}

/* The clipped phase-grid span handles unordered coordinates explicitly. */
int __unorddf2(U a, U b) { return mag(a) > INF || mag(b) > INF; }

static int compare(U a, U b, int unordered)
{
    if (__unorddf2(a, b)) return unordered;
    /* A signed key merges both zeroes and reverses negative magnitudes. */
    int64_t x = (int64_t)mag(a), y = (int64_t)mag(b);
    if (a & SIGN) x = -x;
    if (b & SIGN) y = -y;
    return (x > y) - (x < y);
}

int __ledf2(U a,U b) { return compare(a,b,1); }
int __gedf2(U a,U b) { return compare(a,b,-1); }
int __ltsf2(W a,W b) { return __ledf2(__extendsfdf2(a),__extendsfdf2(b)); }
int __gtsf2(W a,W b) { return __gedf2(__extendsfdf2(a),__extendsfdf2(b)); }
#ifndef Z8_BIRD_SOFT_HOST_TEST
int __eqsf2(W,W) __attribute__((alias("__ltsf2")));
int __nesf2(W,W) __attribute__((alias("__ltsf2")));
int __lesf2(W,W) __attribute__((alias("__ltsf2")));
int __gesf2(W,W) __attribute__((alias("__gtsf2")));
int __eqdf2(U,U) __attribute__((alias("__ledf2")));
int __nedf2(U,U) __attribute__((alias("__ledf2")));
int __ltdf2(U,U) __attribute__((alias("__ledf2")));
int __gtdf2(U,U) __attribute__((alias("__gedf2")));
#endif
