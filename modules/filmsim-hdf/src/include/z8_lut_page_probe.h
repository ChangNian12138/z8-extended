/* SPDX-License-Identifier: GPL-3.0-only
 * Per-shot exact LUT page-cache probe ('LPP1', 128 B).
 *
 * Lives in the boot-cleared DRAM gap at 0x0A1171D400..0x0A1171D47F, strictly
 * between CPR1 (ends 0x0A1171D3FF) and CVT1 (starts 0x0A1171D800).
 *
 * Hardware safety: written by the single NFSP worker at shot end with plain
 * aligned 32-bit loads/stores only (zero LL/SC, zero CAS, zero RMW on
 * uncached DRAM). Counters are accumulated in cached JpegPageCache memory
 * during the shot and published as deltas here.
 */
#ifndef Z8_LUT_PAGE_PROBE_H
#define Z8_LUT_PAGE_PROBE_H

#include <stddef.h>
#include <stdint.h>

#include "../../../../core/include/z8_af_photo_layout.h"
#include "z8_photo_perf_telem.h"

#define Z8_LUT_PAGE_PROBE_VA       Z8_NF_LUT_PAGE_PROBE_VA
#define Z8_LUT_PAGE_PROBE_MAGIC    UINT32_C(0x3150504c) /* 'LPP1' */
#define Z8_LUT_PAGE_PROBE_VERSION  1u

typedef struct {
    uint32_t magic;            /* +0x00: 'LPP1' */
    uint32_t version;          /* +0x04: 1 */
    uint32_t struct_bytes;     /* +0x08: 128 */
    uint32_t shot_seq;         /* +0x0C: NFSP shot sequence */

    uint32_t page_mib;         /* +0x10: V71R7_LUT_PAGE_MIB (0 = 64 MiB full table) */
    uint32_t page_count;       /* +0x14: configured page slots */
    uint32_t flags;            /* +0x18: Z8_FPT_FLAG_MAIN_LUT_PAGE* for this shot */
    uint32_t page_calls;       /* +0x1C: page row kernel calls (delta) */

    uint32_t bands_built;      /* +0x20: 32-luma bands built (delta) */
    uint32_t slow_blocks;      /* +0x24: NEON blocks that fell back to scalar (delta) */
    uint32_t overflows;        /* +0x28: page lookup failures/overflow (delta) */
    uint32_t evicted;          /* +0x2C: pages evicted by prepare (delta) */

    uint32_t prepare_calls;    /* +0x30: prepare sampling passes (delta) */
    uint32_t prepare_missing;  /* +0x34: sampled chroma pairs not resident (delta) */
    uint32_t free_used;        /* +0x38: slots allocated from free list (delta) */
    uint32_t allocations;      /* +0x3C: slots allocated from bump cursor (delta) */

    uint32_t used_slots;       /* +0x40: next_slot snapshot at publish */
    uint32_t free_slots;       /* +0x44: free_top snapshot at publish */
    uint32_t row_cycles;       /* +0x48: cntvct_el0 delta spent in page-row kernels */
    uint32_t row_calls;        /* +0x4C: timed page-row kernel calls */

    uint32_t reserved[12];     /* +0x50..0x7F */
} Z8LutPageProbe;

_Static_assert(sizeof(Z8LutPageProbe) == 128u, "Z8LutPageProbe must be 128 B");
_Static_assert((Z8_LUT_PAGE_PROBE_VA & 63u) == 0u, "LPP1 must be 64 B aligned");
_Static_assert(Z8_LUT_PAGE_PROBE_VA >= Z8_NF_COPROC_PROBE_VA + 128u,
               "LPP1 overlaps CPR1");
_Static_assert(Z8_LUT_PAGE_PROBE_VA + sizeof(Z8LutPageProbe) <= UINT64_C(0x0A1171D800),
               "LPP1 overlaps CVT1");

#if defined(FILMSIM_HOST_TEST) || defined(V71R7_HOST_TEST)
__attribute__((weak)) Z8LutPageProbe g_z8_lut_page_probe_host;
static inline volatile Z8LutPageProbe *z8_lut_page_probe_telem(void)
{
    return &g_z8_lut_page_probe_host;
}
#else
static inline volatile Z8LutPageProbe *z8_lut_page_probe_telem(void)
{
    return (volatile Z8LutPageProbe *)(uintptr_t)Z8_LUT_PAGE_PROBE_VA;
}
#endif

#endif /* Z8_LUT_PAGE_PROBE_H */
