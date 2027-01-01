/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef Z8_PHOTO_COPY_EMBEDDED
#include "z8_zf_grain.h"
#include "z8_zf_grain_kernels.h"

#if ZF_GRAIN_NEON
#include <arm_neon.h>
#endif

#if defined(__clang__)
#define ZF_NO_VEC_TAIL _Pragma("clang loop vectorize(disable) interleave(disable)")
#define ZF_NO_UNROLL   _Pragma("clang loop unroll(disable)")
#else
#define ZF_NO_VEC_TAIL
#define ZF_NO_UNROLL
#endif

#if ZF_GRAIN_NEON
static inline uint8x16_t zf_ld1_u8_inc(const uint8_t **p)
{
    uint8x16_t v;
    __asm__("ld1 {%0.16b}, [%1], #16" : "=w"(v), "+r"(*p) : : "memory");
    return v;
}

static inline void zf_st1_u8_inc(uint8_t **p, uint8x16_t v)
{
    __asm__ volatile("st1 {%1.16b}, [%0], #16" : "+r"(*p) : "w"(v) : "memory");
}

#endif
#endif

void zf_grain_copy_u8_fast(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    uint32_t i = 0U;
#if ZF_GRAIN_NEON
    const uint8_t *ps = src;
    uint8_t *pd = dst;
    ZF_NO_UNROLL
    for (; i + 64U <= n; i += 64U) {
        __asm__ volatile(
            "prfm pldl1strm, [%0, #256]\n\t"
            "ld1 {v0.16b, v1.16b, v2.16b, v3.16b}, [%0], #64\n\t"
            "st1 {v0.16b, v1.16b, v2.16b, v3.16b}, [%1], #64"
            : "+r"(ps), "+r"(pd)
            :
            : "v0", "v1", "v2", "v3", "memory");
    }
    ZF_NO_UNROLL
    for (; i + 16U <= n; i += 16U) {
        zf_st1_u8_inc(&pd, zf_ld1_u8_inc(&ps));
    }
    ZF_NO_VEC_TAIL
#endif
    for (; i < n; ++i) {
        dst[i] = src[i];
    }
}

void zf_grain_copy_u8_nontemporal(uint8_t *dst, const uint8_t *src, uint32_t n)
{
#if ZF_GRAIN_NEON
    if ((((uintptr_t)dst) & 15U) != 0U) {
        zf_grain_copy_u8_fast(dst, src, n);
        return;
    }
    const uint8_t *ps = src;
    uint8_t *pd = dst;
    uint32_t i = 0U;
    ZF_NO_UNROLL
    for (; i + 64U <= n; i += 64U) {
        __asm__ volatile(
            "prfm pldl1strm, [%0, #256]\n\t"
            "ld1 {v0.16b, v1.16b, v2.16b, v3.16b}, [%0], #64\n\t"
            "stnp q0, q1, [%1]\n\t"
            "stnp q2, q3, [%1, #32]\n\t"
            "add %1, %1, #64"
            : "+r"(ps), "+r"(pd)
            :
            : "v0", "v1", "v2", "v3", "memory");
    }
    if (i < n) {
        zf_grain_copy_u8_fast(pd, ps, n - i);
    }
#else
    zf_grain_copy_u8_fast(dst, src, n);
#endif
}
