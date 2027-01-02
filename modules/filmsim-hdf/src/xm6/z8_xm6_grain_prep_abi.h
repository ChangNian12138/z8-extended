/* SPDX-License-Identifier: GPL-3.0-only
 * V71.8 grain preparation cache ABI shared by the EL1 bridge and the host
 * reference kernel. The CEVA-XM6 kernel consumes the same layout from the
 * tail of ext_ws; older ELF0 images ignore reserved_5c/6c/7c and retain their
 * per-strip table setup.
 */
#ifndef Z8_XM6_GRAIN_PREP_ABI_H
#define Z8_XM6_GRAIN_PREP_ABI_H

#include <stddef.h>
#include <stdint.h>

#define XM6_ZF_PREP_CACHE_MAGIC       UINT32_C(0x47525031) /* "GRP1" */
#define XM6_ZF_PREP_CACHE_VERSION     2U
#define XM6_ZF_PREP_CACHE_POWERS      14U /* J^(b32 * 2^0..2^13), covers 8256 rows */
#define XM6_ZF_PREP_CACHE_HEADER_BYTES 128U
#define XM6_ZF_PREP_CACHE_IDX_BYTES   1504U
#define XM6_ZF_PREP_CACHE_TONE_BYTES  256U
#define XM6_ZF_PREP_CACHE_MAP_ELEMS   6896U /* 83*83 valid + 16B-aligned tail */
#define XM6_ZF_PREP_CACHE_MAP_BYTES   13792U
#define XM6_ZF_PREP_CACHE_BYTES       17472U
#define XM6_ZF_PREP_CACHE_JUMP_OFFSET 128U
#define XM6_ZF_PREP_CACHE_IDX_OFFSET  1920U
#define XM6_ZF_PREP_CACHE_TONE_OFFSET 3424U
#define XM6_ZF_PREP_CACHE_MAP_OFFSET  3680U

typedef struct {
    uint32_t magic;                 /* XM6_ZF_PREP_CACHE_MAGIC */
    uint32_t version;               /* XM6_ZF_PREP_CACHE_VERSION */
    uint64_t mapA_addr;             /* patched to DSP VA when staged in ext_ws */
    uint64_t mapB_addr;             /* 0 in current preset */
    uint32_t map_dim;
    uint32_t mapA_dim;
    uint32_t mapB_dim;
    uint32_t tile_period;
    uint32_t tile_step;
    uint32_t tone_knee_lo;
    uint32_t tone_knee_hi;
    uint32_t map_blend_weight;
    uint32_t is_10bit;
    uint32_t b32;                   /* ceil(src.width / 32) */
    int32_t  gm_small_127;
    int32_t  gm_small_511;
    int32_t  gm_small_16383;
    int32_t  std_tone_32_223;
    uint32_t map_sel;               /* 0=map0, 1=map1 */
    uint32_t map_crc;               /* ZFG1 header maps_crc */
    uint32_t pad[10];
} Xm6GrainPrepCacheHeader;

typedef struct {
    Xm6GrainPrepCacheHeader hdr;
    uint32_t jump_pow[XM6_ZF_PREP_CACHE_POWERS][32];
    uint8_t  idx_lut[XM6_ZF_PREP_CACHE_IDX_BYTES];
    uint8_t  tone_lut[XM6_ZF_PREP_CACHE_TONE_BYTES];
    int16_t  grain_map[XM6_ZF_PREP_CACHE_MAP_ELEMS];
} Xm6GrainPrepCache;

typedef char xm6_zf_chk_cache_hdr[
    (sizeof(Xm6GrainPrepCacheHeader) == XM6_ZF_PREP_CACHE_HEADER_BYTES) ? 1 : -1];
typedef char xm6_zf_chk_cache[
    (sizeof(Xm6GrainPrepCache) == XM6_ZF_PREP_CACHE_BYTES) ? 1 : -1];
typedef char xm6_zf_chk_cache_jump[
    (offsetof(Xm6GrainPrepCache, jump_pow) == XM6_ZF_PREP_CACHE_JUMP_OFFSET) ? 1 : -1];
typedef char xm6_zf_chk_cache_idx[
    (offsetof(Xm6GrainPrepCache, idx_lut) == XM6_ZF_PREP_CACHE_IDX_OFFSET) ? 1 : -1];
typedef char xm6_zf_chk_cache_tone[
    (offsetof(Xm6GrainPrepCache, tone_lut) == XM6_ZF_PREP_CACHE_TONE_OFFSET) ? 1 : -1];
typedef char xm6_zf_chk_cache_map[
    (offsetof(Xm6GrainPrepCache, grain_map) == XM6_ZF_PREP_CACHE_MAP_OFFSET) ? 1 : -1];

static inline uint32_t xm6_zf_gf2_mat_vec_inline(const uint32_t mat[32], uint32_t v)
{
    uint32_t out = 0U;
    for (uint32_t b = 0U; b < 32U; ++b) {
        if ((v >> b) & 1U) {
            out ^= mat[b];
        }
    }
    return out;
}

static inline uint32_t xm6_zf_seed_advance_powers(
    const uint32_t powers[XM6_ZF_PREP_CACHE_POWERS][32],
    uint32_t seed, uint32_t rows)
{
    for (uint32_t bit = 0U; rows != 0U && bit < XM6_ZF_PREP_CACHE_POWERS; ++bit, rows >>= 1) {
        if ((rows & 1U) != 0U) {
            seed = xm6_zf_gf2_mat_vec_inline(powers[bit], seed);
        }
    }
    return seed;
}

static inline int xm6_zf_prep_cache_hdr_matches_scalars(
    const Xm6GrainPrepCacheHeader *h,
    uint64_t mapA_addr, uint64_t mapB_addr,
    uint32_t map_dim, uint32_t mapA_dim, uint32_t mapB_dim,
    uint32_t tile_period, uint32_t tile_step,
    uint32_t tone_knee_lo, uint32_t tone_knee_hi,
    uint32_t map_blend_weight, uint32_t is_10bit, uint32_t b32)
{
    return h != 0 &&
           h->magic == XM6_ZF_PREP_CACHE_MAGIC &&
           h->version == XM6_ZF_PREP_CACHE_VERSION &&
           h->mapA_addr == mapA_addr &&
           h->mapB_addr == mapB_addr &&
           h->map_dim == map_dim &&
           h->mapA_dim == mapA_dim &&
           h->mapB_dim == mapB_dim &&
           h->tile_period == tile_period &&
           h->tile_step == tile_step &&
           h->tone_knee_lo == tone_knee_lo &&
           h->tone_knee_hi == tone_knee_hi &&
           h->map_blend_weight == map_blend_weight &&
           h->is_10bit == (uint32_t)(is_10bit != 0U) &&
           h->b32 == b32;
}

#endif /* Z8_XM6_GRAIN_PREP_ABI_H */
