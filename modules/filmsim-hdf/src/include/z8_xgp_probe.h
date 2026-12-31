/* SPDX-License-Identifier: GPL-3.0-only
 * Per-shot/background XM6 HDF + Zf Grain breakdown probe ('XGP1', 256 B).
 *
 * Lives at 0x0A1171D480..0x0A1171D57F in the boot-cleared DRAM gap between
 * LPP1 (ends 0x0A1171D47F) and CVT1 (starts 0x0A1171D800).
 *
 * Plain aligned 32-bit loads/stores only; no LL/SC, CAS or RMW on uncached DRAM.
 */
#ifndef Z8_XGP_PROBE_H
#define Z8_XGP_PROBE_H

#include <stddef.h>
#include <stdint.h>

#include "../../../../core/include/z8_af_photo_layout.h"

#define Z8_XGP_PROBE_VA       Z8_NF_XGP_PROBE_VA
#define Z8_XGP_PROBE_MAGIC    UINT32_C(0x31504758) /* 'XGP1' */
#define Z8_XGP_PROBE_VERSION  1u

#define Z8_XGP_XM6_HDF      (1u << 0)
#define Z8_XGP_XM6_GRAIN    (1u << 1)
#define Z8_XGP_XM6_FUSED    (1u << 2)
#define Z8_XGP_XM6_PIPE     (1u << 3)
#define Z8_XGP_XM6_10BIT    (1u << 4)
#define Z8_XGP_XM6_SINGLE   (1u << 5)
#define Z8_XGP_XM6_HUNG     (1u << 6)
#define Z8_XGP_XM6_OK       (1u << 7)

#define Z8_XGP_EVT_NONE          0u
#define Z8_XGP_EVT_PLAY_ENTER    1u
#define Z8_XGP_EVT_PLAY_EXIT     2u
#define Z8_XGP_EVT_POWER_SUSPEND 3u
#define Z8_XGP_EVT_CLEANUP_WAIT  4u

typedef struct {
    uint32_t magic;                 /* +0x00: 'XGP1' */
    uint32_t version;               /* +0x04: 1 */
    uint32_t struct_bytes;          /* +0x08: 256 */
    uint32_t nfsp_seq;              /* +0x0C: last NFSP shot sequence */

    uint32_t nfsp_flags;            /* +0x10: Z8_FPT_FLAG_MAIN_* */
    uint32_t nfsp_hdf_us;           /* +0x14: last NFSP HDF (fused includes grain) */
    uint32_t nfsp_grain_us;         /* +0x18: last NFSP standalone grain */
    uint32_t nfsp_xm6_us;           /* +0x1C: last NFSP total XM6 time */
    uint32_t nfsp_lut_us;           /* +0x20: last NFSP LUT time */
    uint32_t nfsp_arm_us;           /* +0x24: last NFSP total ARM time */
    uint32_t nfsp_arm_fb_us;        /* +0x28: last NFSP ARM fallback time */
    uint32_t nfsp_pipe_saved_us;    /* +0x2C: LUT hidden under banded XM6 grain */
    uint32_t nfsp_total_us;         /* +0x30: last NFSP worker total */
    uint32_t nfsp_copy_us;          /* +0x34: last NFSP copy_rows time */
    uint32_t nfsp_clean_us;         /* +0x38: last NFSP clean time */
    uint32_t nfsp_pub_us;           /* +0x3C: last NFSP publication clean time */

    uint32_t xm6_kind;              /* +0x40: Z8_XGP_XM6_* */
    uint32_t xm6_result;            /* +0x44: Z8_XM6_STILL_* result */
    uint32_t xm6_total_us;          /* +0x48: summed DSP step time */
    uint32_t xm6_phase12_us;        /* +0x4C: fused HDF Stage 1/2 time */
    uint32_t xm6_phase3_us;         /* +0x50: fused HDF Stage 3 / standalone grain DSP time */
    uint32_t xm6_overhead_us;       /* +0x54: wall - summed DSP step time */
    uint32_t xm6_wall_us;           /* +0x58: wall time around XM6 call */
    uint32_t xm6_strip_count;       /* +0x5C: Stage 3 / grain strip count */
    uint32_t xm6_max_strip_us;      /* +0x60: largest single strip step_us */
    uint32_t xm6_hung;              /* +0x64: 1 if hung DMA observed */
    uint32_t xm6_single_shot;       /* +0x68: 1 if single-shot path used */
    uint32_t xm6_reserved;          /* +0x6C */

    uint32_t hda_seq;               /* +0x70: last HDA1 graded shot sequence */
    uint32_t hda_flags;             /* +0x74: HDA1 main flags */
    uint32_t hda_hdf_us;            /* +0x78: last HDA1 HDF (fused includes grain) */
    uint32_t hda_grain_us;          /* +0x7C: last HDA1 standalone grain */
    uint32_t hda_grade_us;          /* +0x80: HDA1 last_grade_us */
    uint32_t hda_commit_us;         /* +0x84: HDA1 last_commit_us */
    uint32_t hda_max_hook_us;       /* +0x88: HDA1 max_hook_us */
    uint32_t hda_pool_peak;         /* +0x8C: HDA1 pool_slots_peak */
    uint32_t hda_queue_peak;        /* +0x90: HDA1 queue_depth_peak */
    uint32_t hda_deferred_peak;     /* +0x94: HDA1 deferred_peak */
    uint32_t hda_xm6_quarantine;    /* +0x98: HDA1 xm6_hung_quarantines */
    uint32_t hda_copy_us;           /* +0x9C: HDA1 hook snapshot copy time */
    uint32_t hda_clean_us;          /* +0xA0: HDA1 hook D-cache clean time */
    uint32_t hda_last_error;        /* +0xA4: HDA1 last_error */
    uint32_t hda_review_prio;       /* +0xA8: HDA1 review_prio_hits */
    uint32_t hda_review_swaps;      /* +0xAC: HDA1 review_swaps_ok */
    uint32_t hda_committed_seq;     /* +0xB0: HDA1 last_committed_seq */
    uint32_t hda_stages;            /* +0xB4: last HDA1 stages_applied (Z8_FS_STAGE_*) */
    uint32_t hda_lut_mode;          /* +0xB8: 0=off,3=3D exact table/cache */
    uint32_t fix_cleanup;           /* +0xBC: cleanup bypassed thumbnail wait (would hang) */
    uint32_t fix_cleanup_cancel;    /* +0xC0: cleanup 5 s watchdog cancellations */
    uint32_t fix_claim_abort;       /* +0xC4: invalidated CLAIM registrations */
    uint32_t fix_route_cancel;      /* +0xC8: dormant config cancelled NFSP claim */
    uint32_t fix_dirty;             /* +0xCC: DSP DIRTY fallbacks stopped without re-grade */
    uint32_t fix_smpq;              /* +0xD0: HDA observed undrained SMP quarantine */
    uint32_t fix_dcf_requeue;       /* +0xD4: requeue released consumed DCF event */
    uint32_t fix_lut_cache;         /* +0xD8: LUT swaps invalidated Layer0 cache */
    uint32_t evt_info;              /* +0xDC: event seq[23:0] | kind<<24 */
    uint32_t play_wait_us;          /* +0xE0: last Playback enter drain wait */
    uint32_t play_wait_flags;       /* +0xE4: p0..p3 phases + state/timeout/defer + tries */
    uint32_t play_counts;           /* +0xE8: enter_count | exit_defer_count<<16 */
    uint32_t power_total_us;        /* +0xEC: last pool/power suspend total */
    uint32_t power_hda_us;          /* +0xF0: last HDA hard-suspend wait */
    uint32_t power_drain_us;        /* +0xF4: last NFSP/arena drain wait */
    uint32_t power_info;            /* +0xF8: rc/b0/b1/b2/b3/arena/extws/hda/power/tries */
    uint32_t cleanup_wait_us;       /* +0xFC: last stock cleanup hook wait */
} Z8XgpProbe;

_Static_assert(sizeof(Z8XgpProbe) == 256u, "Z8XgpProbe must be 256 B");
_Static_assert((Z8_XGP_PROBE_VA & 63u) == 0u, "XGP1 must be 64 B aligned");
_Static_assert(Z8_XGP_PROBE_VA >= Z8_NF_LUT_PAGE_PROBE_VA + 128u,
               "XGP1 overlaps LPP1");
_Static_assert(Z8_XGP_PROBE_VA + sizeof(Z8XgpProbe) <= UINT64_C(0x0A1171D800),
               "XGP1 overlaps CVT1");

#if defined(FILMSIM_HOST_TEST) || defined(V71R7_HOST_TEST)
__attribute__((weak)) Z8XgpProbe g_z8_xgp_probe_host;
static inline volatile Z8XgpProbe *z8_xgp_probe_telem(void)
{
    return &g_z8_xgp_probe_host;
}
#else
static inline volatile Z8XgpProbe *z8_xgp_probe_telem(void)
{
    return (volatile Z8XgpProbe *)(uintptr_t)Z8_XGP_PROBE_VA;
}
#endif

static inline void z8_xgp_event(volatile Z8XgpProbe *p, uint32_t kind)
{
    if (!p) {
        return;
    }
    uint32_t old = __atomic_load_n(&p->evt_info, __ATOMIC_RELAXED);
    uint32_t seq = (old + 1u) & 0x00FFFFFFu;
    __atomic_store_n(&p->evt_info, seq | ((kind & 0xFFu) << 24), __ATOMIC_RELEASE);
}

static inline void z8_xgp_count_play(volatile Z8XgpProbe *p, int deferred_exit)
{
    if (!p) {
        return;
    }
    uint32_t old = __atomic_load_n(&p->play_counts, __ATOMIC_RELAXED);
    uint32_t enter = old & 0xFFFFu;
    uint32_t defer = old >> 16;
    if (deferred_exit) {
        if (defer < 0xFFFFu) {
            ++defer;
        }
    } else if (enter < 0xFFFFu) {
        ++enter;
    }
    __atomic_store_n(&p->play_counts, enter | (defer << 16), __ATOMIC_RELEASE);
}

#endif /* Z8_XGP_PROBE_H */
