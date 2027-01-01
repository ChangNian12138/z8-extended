/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef BIRD_SCALAR_H
#define BIRD_SCALAR_H

/*
 * Portable lane operations for Bird AF. These are compiler value types, not
 * machine intrinsics. The camera compiler splits them into general registers
 * under AAPCS64 soft float. No lane type crosses a public API boundary.
 * Memory operations accept the alignment of one element, even on the edges
 * of the patch and the phase-cell grid.
 */
#include <stdint.h>

#define BIRD_LANES(type, scalar, n) typedef scalar type __attribute__((vector_size(sizeof(scalar)*(n))))
BIRD_LANES(uint8x8_t, uint8_t, 8);
BIRD_LANES(uint8x16_t, uint8_t, 16);
BIRD_LANES(int8x8_t, int8_t, 8);
BIRD_LANES(int8x16_t, int8_t, 16);
BIRD_LANES(uint16x4_t, uint16_t, 4);
BIRD_LANES(uint16x8_t, uint16_t, 8);
BIRD_LANES(int16x4_t, int16_t, 4);
BIRD_LANES(int16x8_t, int16_t, 8);
BIRD_LANES(uint32x2_t, uint32_t, 2);
BIRD_LANES(uint32x4_t, uint32_t, 4);
BIRD_LANES(int32x2_t, int32_t, 2);
BIRD_LANES(int32x4_t, int32_t, 4);
BIRD_LANES(uint64x1_t, uint64_t, 1);
BIRD_LANES(uint64x2_t, uint64_t, 2);
BIRD_LANES(int64x2_t, int64_t, 2);
BIRD_LANES(float32x2_t, float, 2);
BIRD_LANES(float32x4_t, float, 4);
BIRD_LANES(float64x2_t, double, 2);
#undef BIRD_LANES

#define BIRD_TUPLE(type, n) typedef struct { type##_t val[n]; } type##x##n##_t
BIRD_TUPLE(uint8x8,2);
BIRD_TUPLE(uint8x8,3);
BIRD_TUPLE(uint8x16,4);
BIRD_TUPLE(int16x8,2);
BIRD_TUPLE(int16x8,3);
BIRD_TUPLE(uint16x8,4);
BIRD_TUPLE(uint64x2,2);
BIRD_TUPLE(float32x4,2);
BIRD_TUPLE(float64x2,2);
#undef BIRD_TUPLE

#define BIRD_LOAD_STORE(name, type, scalar) \
    static inline type name(const scalar *p) \
    { type r; __builtin_memcpy(&r, p, sizeof r); return r; } \
    static inline void name##_to(scalar *p, type v) { __builtin_memcpy(p, &v, sizeof v); }
BIRD_LOAD_STORE(u8x16, uint8x16_t, uint8_t)
BIRD_LOAD_STORE(u8x8, uint8x8_t, uint8_t)
BIRD_LOAD_STORE(s8x16, int8x16_t, int8_t)
BIRD_LOAD_STORE(s8x8, int8x8_t, int8_t)
BIRD_LOAD_STORE(u16x8, uint16x8_t, uint16_t)
BIRD_LOAD_STORE(s16x8, int16x8_t, int16_t)
BIRD_LOAD_STORE(s16x4, int16x4_t, int16_t)
BIRD_LOAD_STORE(u32x4, uint32x4_t, uint32_t)
BIRD_LOAD_STORE(s32x4, int32x4_t, int32_t)
BIRD_LOAD_STORE(f32x4, float32x4_t, float)
BIRD_LOAD_STORE(f64x2, float64x2_t, double)
BIRD_LOAD_STORE(vld1_u8_x3, uint8x8x3_t, uint8_t)
BIRD_LOAD_STORE(vld1q_u8_x4, uint8x16x4_t, uint8_t)
BIRD_LOAD_STORE(vld1q_s16_x2, int16x8x2_t, int16_t)
BIRD_LOAD_STORE(vld1q_s16_x3, int16x8x3_t, int16_t)
BIRD_LOAD_STORE(vld1q_f64_x2, float64x2x2_t, double)
BIRD_LOAD_STORE(bird_u16x8x4, uint16x8x4_t, uint16_t)
BIRD_LOAD_STORE(bird_u64x2x2, uint64x2x2_t, uint64_t)
#undef BIRD_LOAD_STORE
#define vld1q_u8 u8x16
#define vst1q_u8 u8x16_to
#define vst1q_s16_x2 vld1q_s16_x2_to
#define vst1q_u16_x4 bird_u16x8x4_to
#define vst1q_u64_x2 bird_u64x2x2_to

#define BIRD_INTERLEAVE(name, type, scalar, n, stride) \
    static inline type name(const scalar *p) { \
        type r; \
        for (int i = 0; i < (n); i++) for (int j = 0; j < (stride); j++) \
            r.val[j][i] = p[(stride) * i + j]; \
        return r; \
    }
BIRD_INTERLEAVE(vld2_u8, uint8x8x2_t, uint8_t, 8, 2)
BIRD_INTERLEAVE(vld3_u8, uint8x8x3_t, uint8_t, 8, 3)
BIRD_INTERLEAVE(vld2q_s16, int16x8x2_t, int16_t, 8, 2)
BIRD_INTERLEAVE(vld2q_f32, float32x4x2_t, float, 4, 2)
#undef BIRD_INTERLEAVE
static inline void vst2q_f32(float *p, float32x4x2_t v)
{
    for (int i = 0; i < 4; i++) {
        p[2*i] = v.val[0][i];
        p[2*i+1] = v.val[1][i];
    }
}

#define BIRD_BROADCAST(name, type, scalar, n) \
    static inline type name(scalar x) { type r; for (int i = 0; i < n; i++) r[i] = x; return r; }
BIRD_BROADCAST(vdup_n_u8, uint8x8_t, uint8_t, 8)
BIRD_BROADCAST(vdupq_n_u8, uint8x16_t, uint8_t, 16)
BIRD_BROADCAST(vdupq_n_s8, int8x16_t, int8_t, 16)
BIRD_BROADCAST(vdupq_n_s16, int16x8_t, int16_t, 8)
BIRD_BROADCAST(vdupq_n_s32, int32x4_t, int32_t, 4)
BIRD_BROADCAST(vdupq_n_u16, uint16x8_t, uint16_t, 8)
BIRD_BROADCAST(vdupq_n_u32, uint32x4_t, uint32_t, 4)
BIRD_BROADCAST(vdupq_n_u64, uint64x2_t, uint64_t, 2)
BIRD_BROADCAST(vdupq_n_f32, float32x4_t, float, 4)
BIRD_BROADCAST(vdupq_n_f64, float64x2_t, double, 2)
#undef BIRD_BROADCAST

#define vdupq_laneq_u32(a,i) vdupq_n_u32((a)[i])
#define vdupq_laneq_u64(a,i) vdupq_n_u64((a)[i])
#define vget_lane_u64(a,i) ((a)[i])
#define vgetq_lane_u16(a,i) ((a)[i])
/* The second vector is never selected. Evaluate the source only once. */
#define BIRD_SLICE(a, ...) __builtin_shufflevector((a),(__typeof__(a)){0},__VA_ARGS__)
#define vget_low_u8(a) BIRD_SLICE(a,0,1,2,3,4,5,6,7)
#define vget_low_s8 vget_low_u8
#define vget_low_u16(a) BIRD_SLICE(a,0,1,2,3)
#define vget_low_s16 vget_low_u16
#define vget_low_u32(a) BIRD_SLICE(a,0,1)
#define vget_low_s32 vget_low_u32
#define vget_low_f32 vget_low_u32
#define vget_high_s32(a) BIRD_SLICE(a,2,3)
#define vcombine_f32(a,b) __builtin_shufflevector((a),(b),0,1,2,3)
#define vcombine_u16(a,b) __builtin_shufflevector((a),(b),0,1,2,3,4,5,6,7)
#define vcombine_u8(a,b) __builtin_shufflevector((a),(b),0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15)
#define vzip1q_f64(a,b) __builtin_shufflevector((a),(b),0,2)
#define vzip2q_f64(a,b) __builtin_shufflevector((a),(b),1,3)
#define vzip1q_u8(a,b) __builtin_shufflevector((a),(b),0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23)
#define vzip2q_u8(a,b) __builtin_shufflevector((a),(b),8,24,9,25,10,26,11,27,12,28,13,29,14,30,15,31)
#define vuzp1q_u8(a,b) __builtin_shufflevector((a),(b),0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30)
#define vuzp1q_u16(a,b) __builtin_shufflevector((a),(b),0,2,4,6,8,10,12,14)
#define vuzp2q_u16(a,b) __builtin_shufflevector((a),(b),1,3,5,7,9,11,13,15)
#define vextq_u64(a,b,i) __builtin_shufflevector((a),(b),i,i+1)
#define vextq_u32(a,b,i) __builtin_shufflevector((a),(b),i,i+1,i+2,i+3)
#define vextq_s32 vextq_u32
#define vextq_s8(a,b,i) __builtin_shufflevector((a),(b),i,i+1,i+2,i+3,i+4,i+5,i+6,i+7,i+8,i+9,i+10,i+11,i+12,i+13,i+14,i+15)

#define vreinterpret_s16_u16(a) ((int16x4_t)(a))
#define vreinterpret_u64_u8(a) ((uint64x1_t)(a))
#define vreinterpretq_s16_u16(a) ((int16x8_t)(a))
#define vreinterpretq_s32_u32(a) ((int32x4_t)(a))
#define vreinterpretq_s8_u8(a) ((int8x16_t)(a))
#define vreinterpretq_u16_s16(a) ((uint16x8_t)(a))
#define vreinterpretq_u16_u32(a) ((uint16x8_t)(a))
#define vreinterpretq_u32_s32(a) ((uint32x4_t)(a))
#define vreinterpretq_u8_u16(a) ((uint8x16_t)(a))
#define vmovl_u8(a) __builtin_convertvector((a),uint16x8_t)
#define vmovl_s8(a) __builtin_convertvector((a),int16x8_t)
#define vmovl_s16(a) __builtin_convertvector((a),int32x4_t)
#define vmovl_s32(a) __builtin_convertvector((a),int64x2_t)
#define vmovl_high_s8(a) vmovl_s8(BIRD_SLICE(a,8,9,10,11,12,13,14,15))
#define vmovl_high_s16(a) vmovl_s16(BIRD_SLICE(a,4,5,6,7))
#define vmovn_u16(a) __builtin_convertvector((a),uint8x8_t)
#define vcvt_f32_f64(a) __builtin_convertvector((a),float32x2_t)
#define vcvt_f64_f32(a) __builtin_convertvector((a),float64x2_t)
#define vcvt_high_f64_f32(a) vcvt_f64_f32(vget_high_s32(a))
#define vcvtq_f32_s32(a) __builtin_convertvector((a),float32x4_t)
#define vcvtq_f64_s64(a) __builtin_convertvector((a),float64x2_t)

/* Width-preserving integer operations wrap at their lane width. */
#define vaddq_u16(a,b) ((a)+(b))
#define vaddq_u32 vaddq_u16
#define vaddq_u64 vaddq_u16
#define vaddq_f32 vaddq_u16
#define vaddq_f64 vaddq_u16
#define vaddq_s32(a,b) ((int32x4_t)((uint32x4_t)(a)+(uint32x4_t)(b)))
#define vsubq_u8(a,b) ((a)-(b))
#define vsubq_u32 vsubq_u8
#define vandq_u16(a,b) ((a)&(b))
#define vbicq_u16(a,b) ((a)&~(b))
#define vorrq_u32(a,b) ((a)|(b))
#define veorq_u8(a,b) ((a)^(b))
#define veorq_s8 veorq_u8
#define vtstq_u16(a,b) ((uint16x8_t)(((a)&(b))!=0))
#define vcgeq_s32(a,b) ((uint32x4_t)((a)>=(b)))
#define vceqq_s32(a,b) ((uint32x4_t)((a)==(b)))
#define vcgtq_f32(a,b) ((uint32x4_t)((a)>(b)))
#define vcltq_f64(a,b) ((uint64x2_t)((a)<(b)))
#define vnegq_f32(a) (-(a))
#define vnegq_s16(a) ((int16x8_t)(-(uint16x8_t)(a)))
#define vmulq_f32(a,b) ((a)*(b))
#define vmulq_f64 vmulq_f32
#define vdivq_f32(a,b) ((a)/(b))
#define vmulq_n_f32(a,b) ((a)*(float)(b))
#define vmulq_n_u32(a,b) ((a)*(uint32_t)(b))
#define vmulq_n_s16(a,b) ((int16x8_t)((uint16x8_t)(a)*(uint16_t)(b)))
#define vmulq_n_s32(a,b) ((int32x4_t)((uint32x4_t)(a)*(uint32_t)(b)))
#define vmulq_s16(a,b) ((int16x8_t)((uint16x8_t)(a)*(uint16x8_t)(b)))
#define vmlaq_n_u32(a,b,c) ((a)+vmulq_n_u32(b,c))
#define vmlaq_n_s16(a,b,c) ((int16x8_t)((uint16x8_t)(a)+(uint16x8_t)(b)*(uint16_t)(c)))
#define vmlsq_n_s16(a,b,c) ((int16x8_t)((uint16x8_t)(a)-(uint16x8_t)(b)*(uint16_t)(c)))
#define vmlsq_n_s32(a,b,c) ((int32x4_t)((uint32x4_t)(a)-(uint32x4_t)(b)*(uint32_t)(c)))
#define vmlaq_s32(a,b,c) ((int32x4_t)((uint32x4_t)(a)+(uint32x4_t)(b)*(uint32x4_t)(c)))
#define vmlsq_s32(a,b,c) ((int32x4_t)((uint32x4_t)(a)-(uint32x4_t)(b)*(uint32x4_t)(c)))

static inline float32x4_t vbslq_f32(uint32x4_t mask, float32x4_t a, float32x4_t b)
{
    return (float32x4_t)((mask & (uint32x4_t)a) | (~mask & (uint32x4_t)b));
}
static inline float64x2_t vbslq_f64(uint64x2_t mask, float64x2_t a, float64x2_t b)
{
    return (float64x2_t)((mask & (uint64x2_t)a) | (~mask & (uint64x2_t)b));
}

#define BIRD_EXTEND(src, dst, narrow, wide) \
    static inline wide bird_extend_##src(narrow a) { return __builtin_convertvector(a, wide); } \
    static inline wide vmull_##src(narrow a, narrow b) \
    { return bird_extend_##src(a) * bird_extend_##src(b); } \
    static inline wide vaddw_##src(wide a, narrow b) \
    { return (wide)((dst)a + (dst)bird_extend_##src(b)); } \
    static inline wide vsubw_##src(wide a, narrow b) \
    { return (wide)((dst)a - (dst)bird_extend_##src(b)); } \
    static inline wide vmlal_##src(wide a, narrow b, narrow c) \
    { return (wide)((dst)a + (dst)vmull_##src(b,c)); }
BIRD_EXTEND(u8, uint16x8_t, uint8x8_t, uint16x8_t)
BIRD_EXTEND(s8, uint16x8_t, int8x8_t, int16x8_t)
BIRD_EXTEND(u16, uint32x4_t, uint16x4_t, uint32x4_t)
BIRD_EXTEND(s16, uint32x4_t, int16x4_t, int32x4_t)
BIRD_EXTEND(u32, uint64x2_t, uint32x2_t, uint64x2_t)
#undef BIRD_EXTEND
#define BIRD_HIGH8(a) BIRD_SLICE(a,8,9,10,11,12,13,14,15)
#define BIRD_HIGH16(a) BIRD_SLICE(a,4,5,6,7)
#define vaddw_high_s16(a,b) vaddw_s16(a,BIRD_HIGH16(b))
#define vaddw_high_u16(a,b) vaddw_u16(a,BIRD_HIGH16(b))
#define vaddw_high_u32(a,b) vaddw_u32(a,vget_high_s32(b))
#define vaddw_high_u8(a,b) vaddw_u8(a,BIRD_HIGH8(b))
#define vsubw_high_s16(a,b) vsubw_s16(a,BIRD_HIGH16(b))
#define vsubl_u8(a,b) (vmovl_u8(a)-vmovl_u8(b))
#define vmlal_high_s16(a,b,c) vmlal_s16(a,BIRD_HIGH16(b),BIRD_HIGH16(c))
#define vmlal_high_s8(a,b,c) vmlal_s8(a,BIRD_HIGH8(b),BIRD_HIGH8(c))
#define vmlal_high_u16(a,b,c) vmlal_u16(a,BIRD_HIGH16(b),BIRD_HIGH16(c))
#define vmull_high_u16(a,b) vmull_u16(BIRD_HIGH16(a),BIRD_HIGH16(b))
#define vmull_n_u16(a,b) (bird_extend_u16(a)*(uint32_t)(uint16_t)(b))
#define vmull_high_n_u16(a,b) vmull_n_u16(BIRD_HIGH16(a),b)

#define BIRD_PAIR(name, in_type, out_type, n) \
    static inline out_type vpadalq_##name(out_type a, in_type b) { \
        for (int i=0; i<n; i++) a[i] += (b[2*i]+b[2*i+1]); \
        return a; \
    }
BIRD_PAIR(u8,uint8x16_t,uint16x8_t,8)
BIRD_PAIR(u16,uint16x8_t,uint32x4_t,4)
#undef BIRD_PAIR
static inline int16x8_t vpadalq_s8(int16x8_t a, int8x16_t b)
{
    for (int i=0; i<8; i++) a[i]=(int16_t)(a[i]+b[2*i]+b[2*i+1]);
    return a;
}
static inline int32x4_t vpadalq_s16(int32x4_t a, int16x8_t b)
{
    for (int i=0; i<4; i++) a[i]=(int32_t)((uint32_t)a[i]+(uint32_t)(b[2*i]+b[2*i+1]));
    return a;
}
static inline uint16x8_t vpaddlq_u8(uint8x16_t a) { return vpadalq_u8(vdupq_n_u16(0),a); }
static inline uint16x8_t vpaddq_u16(uint16x8_t a, uint16x8_t b)
{
    return vuzp1q_u16(a,b)+vuzp2q_u16(a,b);
}
static inline int32x4_t vpaddq_s32(int32x4_t a, int32x4_t b)
{
    return vaddq_s32(__builtin_shufflevector(a,b,0,2,4,6),__builtin_shufflevector(a,b,1,3,5,7));
}

#define BIRD_SUM(name, result, accum, type, n) \
    static inline result name(type a) { accum r=0; for (int i=0; i<n; i++) r+=(accum)a[i]; return (result)r; }
BIRD_SUM(vaddvq_f64, double,double,float64x2_t,2)
BIRD_SUM(vaddvq_s32, int32_t,uint32_t,int32x4_t,4)
BIRD_SUM(vaddvq_u32, uint32_t,uint32_t,uint32x4_t,4)
BIRD_SUM(vaddvq_u16, uint16_t,uint32_t,uint16x8_t,8)
BIRD_SUM(vaddlvq_s16, int32_t,int32_t,int16x8_t,8)
BIRD_SUM(vaddlvq_s32, int64_t,int64_t,int32x4_t,4)
BIRD_SUM(vaddlvq_u16, uint32_t,uint32_t,uint16x8_t,8)
BIRD_SUM(vaddlvq_u32, uint64_t,uint64_t,uint32x4_t,4)
#undef BIRD_SUM
#define BIRD_LIMIT(name, type, op, n) \
    static inline type name(type a,type b) { for (int i=0; i<n; i++) if (b[i] op a[i]) a[i]=b[i]; return a; }
BIRD_LIMIT(vmaxq_s8,int8x16_t,>,16)
BIRD_LIMIT(vmaxq_s16,int16x8_t,>,8)
BIRD_LIMIT(vminq_s16,int16x8_t,<,8)
BIRD_LIMIT(vmaxq_s32,int32x4_t,>,4)
BIRD_LIMIT(vmaxq_f32,float32x4_t,>,4)
BIRD_LIMIT(vminq_f32,float32x4_t,<,4)
#undef BIRD_LIMIT
#define BIRD_REDUCE(name, result, type, op, n) \
    static inline result name(type a) { result x=a[0]; for (int i=1; i<n; i++) if (a[i] op x) x=a[i]; return x; }
BIRD_REDUCE(vminvq_f32,float,float32x4_t,<,4)
BIRD_REDUCE(vmaxvq_f32,float,float32x4_t,>,4)
BIRD_REDUCE(vmaxvq_s16,int16_t,int16x8_t,>,8)
BIRD_REDUCE(vminvq_u32,uint32_t,uint32x4_t,<,4)
#undef BIRD_REDUCE


#define vshrq_n_u32(a,n) ((a)>>(n))
#define vshrq_n_s16(a,n) ((a)>>(n))
#define vshlq_n_s32(a,n) ((int32x4_t)((uint32x4_t)(a)<<(n)))
#define vshll_n_u8(a,n) (vmovl_u8(a)<<(n))
#define vshll_high_n_u8(a,n) vshll_n_u8(BIRD_HIGH8(a),n)
#define vshrn_n_u32(a,n) __builtin_convertvector((a)>>(n), uint16x4_t)
#define vshrn_high_n_u32(a,b,n) vcombine_u16(a,vshrn_n_u32(b,n))
static inline uint8x8_t vrshrn_n_u16(uint16x8_t a, int n)
{
    uint8x8_t r;
    for (int i=0; i<8; i++) r[i]=(uint8_t)((a[i]+(1<<(n-1)))>>n);
    return r;
}
static inline int16x8_t vrsraq_n_s16(int16x8_t a, int16x8_t b, int n)
{
    for (int i=0; i<8; i++) a[i]=(int16_t)(a[i]+((b[i]+(1<<(n-1)))>>n));
    return a;
}
static inline uint32x4_t vrshlq_u32(uint32x4_t a, int32x4_t b)
{
    for (int i=0; i<4; i++) {
        int n=(int8_t)b[i];
        if (n < -32 || n>=32) a[i]=0;
        else if (n<0) a[i]=(uint32_t)(((uint64_t)a[i]+(1u<<(-n-1)))>>-n);
        else a[i]<<=n;
    }
    return a;
}
static inline uint8x16_t vqtbl4q_u8(uint8x16x4_t table, uint8x16_t index)
{
    for (int i=0; i<16; i++) {
        unsigned k=index[i];
        index[i]=k<64 ? table.val[k>>4][k&15] : 0;
    }
    return index;
}
static inline uint8x16_t vqaddq_u8(uint8x16_t a,uint8x16_t b)
{
    for (int i=0; i<16; i++) a[i]=(uint8_t)(a[i]+b[i]>255 ? 255 : a[i]+b[i]);
    return a;
}
static inline uint8x16_t vqsubq_u8(uint8x16_t a,uint8x16_t b)
{
    for (int i=0; i<16; i++) a[i]=(uint8_t)(a[i]>b[i] ? a[i]-b[i] : 0);
    return a;
}
static inline uint8x16_t vabdq_u8(uint8x16_t a,uint8x16_t b)
{
    for (int i=0; i<16; i++) a[i]=(uint8_t)(a[i]>b[i] ? a[i]-b[i] : b[i]-a[i]);
    return a;
}
static inline uint16x4_t vqmovn_u32(uint32x4_t x)
{
    uint16x4_t r;
    for (int i=0; i<4; i++) r[i]=(uint16_t)(x[i]>65535 ? 65535 : x[i]);
    return r;
}
static inline int16x4_t vqmovn_s32(int32x4_t x)
{
    int16x4_t r;
    for (int i=0; i<4; i++) r[i]=(int16_t)(x[i]>32767 ? 32767 : x[i]<-32768 ? -32768 : x[i]);
    return r;
}
static inline uint8x8_t vqmovun_s16(int16x8_t x)
{
    uint8x8_t r;
    for (int i=0; i<8; i++) r[i]=(uint8_t)(x[i]>255 ? 255 : x[i]<0 ? 0 : x[i]);
    return r;
}
#define vqmovun_high_s16(a,b) vcombine_u8(a,vqmovun_s16(b))
static inline int32x4_t vcvtnq_s32_f32(float32x4_t a)
{
    int32x4_t r;
    for (int i=0; i<4; i++) {
        const float x=a[i], round=x<0 ? -0x1p23f : 0x1p23f;
        if (__builtin_isnan(x)) r[i]=0;
        else if (x>=0x1p31f) r[i]=INT32_MAX;
        else if (x<=-0x1p31f) r[i]=INT32_MIN;
        else r[i]=(int32_t)(__builtin_fabsf(x)<0x1p23f ? (x+round)-round : x);
    }
    return r;
}
static inline float32x4_t vsqrtq_f32(float32x4_t a)
{
    for (int i=0; i<4; i++) a[i]=__builtin_sqrtf(a[i]);
    return a;
}
static inline float64x2_t vsqrtq_f64(float64x2_t a)
{
    for (int i=0; i<2; i++) a[i]=__builtin_sqrt(a[i]);
    return a;
}
static inline float32x4_t vfmsq_f32(float32x4_t a,float32x4_t b,float32x4_t c)
{
    for (int i=0; i<4; i++) a[i]=__builtin_fmaf(-b[i],c[i],a[i]);
    return a;
}
#endif
