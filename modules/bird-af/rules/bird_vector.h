/* SPDX-License-Identifier: GPL-3.0-only */

#ifndef BIRD_VECTOR_H
#define BIRD_VECTOR_H

/* The camera uses general registers only. Native NEON is a hosted test oracle. */
#if defined(Z8_BIRD_AF_NEON_REFERENCE)
#if !defined(Z8_BIRD_AF_HOST_TEST) || !defined(__aarch64__) || !defined(__ARM_NEON)
#error "The Bird AF NEON reference requires an AArch64 host test"
#endif
#include <arm_neon.h>

#define VECTOR(name, type, of, how) \
    static inline type name(const of *p) \
    { \
        type v; \
        __asm__("ld1 {%0." how "}, %1" : "=w"(v) : "Q"(*(const type *)(const void *)p)); \
        return v; \
    } \
    static inline void name##_to(of *p, type v) { __asm__("st1 {%1." how "}, %0" : "=Q"(*(type *)(void *)p) : "w"(v)); }

VECTOR(u8x16, uint8x16_t, uint8_t, "16b")
VECTOR(u8x8, uint8x8_t, uint8_t, "8b")
VECTOR(s8x16, int8x16_t, int8_t, "16b")
VECTOR(s8x8, int8x8_t, int8_t, "8b")
VECTOR(u16x8, uint16x8_t, uint16_t, "8h")
VECTOR(s16x8, int16x8_t, int16_t, "8h")
VECTOR(s16x4, int16x4_t, int16_t, "4h")
VECTOR(u32x4, uint32x4_t, uint32_t, "4s")
VECTOR(s32x4, int32x4_t, int32_t, "4s")
VECTOR(f32x4, float32x4_t, float, "4s")
VECTOR(f64x2, float64x2_t, double, "2d")

#else
#include "bird_scalar.h"
#endif

#endif
