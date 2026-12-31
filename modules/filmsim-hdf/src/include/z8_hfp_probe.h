/* SPDX-License-Identifier: GPL-3.0-only
 * Per-shot fine-stage HDF + XM6 grain pipeline probe ('HFP1', 256 B).
 *
 * Lives at 0x0A1171D080..0x0A1171D17F in the boot-cleared DRAM gap
 * after FPST (ends 0x0A1171D07F) and before RG45 (starts 0x0A1171D200).
 * Plain aligned 32-bit loads/stores only; no LL/SC or RMW.
 */
#ifndef Z8_HFP_PROBE_H
#define Z8_HFP_PROBE_H

#include <stddef.h>
#include <stdint.h>

#include "../../../../core/include/z8_af_photo_layout.h"

#define Z8_HFP_PROBE_VA       Z8_NF_HFP_PROBE_VA
#define Z8_HFP_PROBE_MAGIC    UINT32_C(0x31504648) /* 'HFP1' */
#define Z8_HFP_PROBE_VERSION  1u

#define Z8_HFP_FLAG_PIPE_USED   (1u << 0)
#define Z8_HFP_FLAG_XM6_OK      (1u << 1)
#define Z8_HFP_FLAG_XM6_FALLBACK (1u << 2)
#define Z8_HFP_FLAG_ARM_HDF     (1u << 3)

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t struct_bytes;
    uint32_t seq;
    uint32_t flags;
    uint32_t total_us;
    uint32_t hdf_prep_us;
    uint32_t hdf_comp_pre_us;
    uint32_t hdf_comp_ovl_us;
    uint32_t hdf_clean_us;
    uint32_t hdf_comp_pre_calls;
    uint32_t hdf_comp_ovl_calls;
    uint32_t hdf_total_us;
    uint32_t xm6_wall_us;
    uint32_t xm6_step_sum_us;
    uint32_t xm6_wait_wall_us;
    uint32_t xm6_acquire_us;
    uint32_t xm6_acquire_max_us;
    uint32_t xm6_map_us;
    uint32_t xm6_cache_us;
    uint32_t xm6_submit_us;
    uint32_t xm6_release_us;
    uint32_t xm6_lead_prep_us;
    uint32_t xm6_ahead_prep_us;
    uint32_t xm6_gap_us;
    uint32_t xm6_strips;
    uint32_t xm6_max_strip_us;
    uint32_t xm6_min_strip_us;
    uint32_t xm6_last_strip_us;
    uint32_t xm6_yields;
    uint32_t xm6_lock_fail;
    uint32_t xm6_waiters_seen;
    uint32_t xm6_rc;
    uint32_t hdf_prep_rc;
    uint32_t t_ms;
    uint32_t reserved[29];
} Z8HfpProbe;

_Static_assert(sizeof(Z8HfpProbe) == 256u, "Z8HfpProbe must be 256 B");
_Static_assert((Z8_HFP_PROBE_VA & 63u) == 0u, "HFP1 must be 64 B aligned");
_Static_assert(Z8_HFP_PROBE_VA >= UINT64_C(0x0A1171D080), "HFP1 overlaps FPST");
_Static_assert(Z8_HFP_PROBE_VA + sizeof(Z8HfpProbe) <= UINT64_C(0x0A1171D200),
               "HFP1 overlaps RG45");

#if defined(FILMSIM_HOST_TEST) || defined(V71R7_HOST_TEST)
__attribute__((weak)) Z8HfpProbe g_z8_hfp_probe_host;
static inline volatile Z8HfpProbe *z8_hfp_probe_telem(void)
{
    return &g_z8_hfp_probe_host;
}
#else
static inline volatile Z8HfpProbe *z8_hfp_probe_telem(void)
{
    return (volatile Z8HfpProbe *)(uintptr_t)Z8_HFP_PROBE_VA;
}
#endif

static inline uint32_t z8_hfp_get(const volatile uint32_t *field)
{
    return __atomic_load_n(field, __ATOMIC_RELAXED);
}

static inline void z8_hfp_set(volatile uint32_t *field, uint32_t val)
{
    __atomic_store_n(field, val, __ATOMIC_RELAXED);
}

static inline uint32_t z8_hfp_clamp(uint64_t val)
{
    return val > UINT32_MAX ? UINT32_MAX : (uint32_t)val;
}

static inline void z8_hfp_begin(volatile Z8HfpProbe *p, uint32_t seq)
{
    volatile uint32_t *w = (volatile uint32_t *)(uintptr_t)p;
    for (uint32_t i = 0u; i < (uint32_t)(sizeof(Z8HfpProbe) / sizeof(uint32_t)); ++i) {
        __atomic_store_n(&w[i], 0u, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&p->version, Z8_HFP_PROBE_VERSION, __ATOMIC_RELAXED);
    __atomic_store_n(&p->struct_bytes, (uint32_t)sizeof(Z8HfpProbe), __ATOMIC_RELAXED);
    __atomic_store_n(&p->seq, seq, __ATOMIC_RELAXED);
    __atomic_store_n(&p->magic, Z8_HFP_PROBE_MAGIC, __ATOMIC_RELEASE);
}

#endif /* Z8_HFP_PROBE_H */
