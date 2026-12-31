/* SPDX-License-Identifier: GPL-3.0-only
 * Read-only DRAM Per-Stage / Per-Slot Photo Performance Telemetry ('FPT1', 256 B).
 *
 * Lives at 0xA1171FF00..0xA1171FFFF inside boot-cleared DRAM tail gap
 * (strictly disjoint from FPF2 @ 0xA1171FD00 and HIL1 @ 0xA11724400).
 *
 * Hardware safety:
 *   - Accessed EXCLUSIVELY via plain aligned 32-bit loads/stores (ZERO LL/SC,
 *     ZERO CAS, ZERO fetch_add on uncached 0x0A... DRAM).
 *   - Zero ABI impact on filmsim_runtime_context (9544 B) or Z8HdfAsyncTelem ('HDA1', 256 B).
 */
#ifndef Z8_PHOTO_PERF_TELEM_H
#define Z8_PHOTO_PERF_TELEM_H

#include <stddef.h>
#include <stdint.h>

#include "../../../../core/include/z8_af_photo_layout.h"
#define Z8_PHOTO_PERF_VA Z8_NF_PHOTO_TELEM_VA
#define Z8_PHOTO_PERF_MAGIC     UINT32_C(0x31545046) /* 'FPT1' */
#define Z8_PHOTO_PERF_VERSION   1u

/* Bitmask values for nfsp_last_main_flags / hda_last_main_flags */
#define Z8_FPT_FLAG_MAIN_HDF_XM6    (1u << 0)
#define Z8_FPT_FLAG_MAIN_GRAIN_XM6  (1u << 1)
#define Z8_FPT_FLAG_MAIN_FUSED      (1u << 2)
#define Z8_FPT_FLAG_MAIN_ARM_FB     (1u << 3)
#define Z8_FPT_FLAG_MAIN_COPY_RETRY (1u << 4)
#define Z8_FPT_FLAG_SLOT_Y_STRADDLE (1u << 5)
#define Z8_FPT_FLAG_MAIN_LUT_DIRECT (1u << 6) /* native NV16 -> graded shadow, no copy_rows */
#define Z8_FPT_FLAG_MAIN_LUT_EXACT  (1u << 7) /* complete 24-bit 3D table used */
#define Z8_FPT_FLAG_MAIN_HDF_ARM    (1u << 8) /* main HDF ran on ARM in banded pipeline with XM6 grain */
#define Z8_FPT_FLAG_MAIN_LUT_SPARSE (1u << 9) /* demand-filled 24-bit table during a burst */
#define Z8_FPT_FLAG_MAIN_PIPE       (1u << 10) /* banded LUT overlapped with XM6 grain */
#define Z8_FPT_FLAG_MAIN_LUT_PAGE          (1u << 11) /* exact page-directory cache used */
#define Z8_FPT_FLAG_MAIN_LUT_PAGE_PARTIAL  (1u << 12) /* slow block fell back to band/scalar path */
#define Z8_FPT_FLAG_MAIN_LUT_PAGE_EVICT    (1u << 13) /* prepare evicted cold pages */
#define Z8_FPT_FLAG_MAIN_LUT_PAGE_OVERFLOW (1u << 14) /* page lookup overflowed/busy during shot */
#define Z8_FPT_FLAG_MAIN_AUX_ARM           (1u << 15) /* aux planes finished on CPU0 ARM helper during main XM6 */
#define Z8_FPT_FLAG_MAIN_PRELUT_HIT        (1u << 16) /* this shot consumed a pre-LUT from the previous shot */
#define Z8_FPT_FLAG_MAIN_PRELUT_NEXT       (1u << 17) /* this shot's XM6 window completed next-shot pre-LUT */

/* Bitmask values for review_last_flags */
#define Z8_FPT_RV_FLAG_WAIT       (1u << 0) /* bounded Auto Review NFSP/HDA wait entered */
#define Z8_FPT_RV_FLAG_SWAP_NFSP  (1u << 1) /* review scaler consumed a private NFSP plane */
#define Z8_FPT_RV_FLAG_SWAP_HDA   (1u << 2) /* review scaler consumed an HDA1 graded plane */
#define Z8_FPT_RV_FLAG_FUNC       (1u << 3) /* Auto Review producer wrapper ran */
#define Z8_FPT_RV_FLAG_POST_RAN   (1u << 4) /* post-develop review grading was invoked */
#define Z8_FPT_RV_FLAG_POST_OK    (1u << 5) /* post-develop review grading succeeded */
#define Z8_FPT_RV_FLAG_POST_LUT   (1u << 6) /* private B3 path rendered LUT (+HDF/Grain) */
#define Z8_FPT_RV_FLAG_POST_XM6   (1u << 7) /* native B3 HDF/Grain path used XM6 */
#define Z8_FPT_RV_FLAG_SCALER     (1u << 8) /* Auto Review scaler wrapper ran */
#define Z8_FPT_RV_FLAG_POST_GEN   (1u << 9) /* review generation resolved to active LUT */
#define Z8_FPT_RV_FLAG_POST_SCR   (1u << 10) /* private B3 review scratch acquired */
#define Z8_FPT_RV_FLAG_POST_OWN   (1u << 11) /* private B3 owner/descriptor verified */
#define Z8_FPT_RV_FLAG_POST_DUP   (1u << 12) /* same already-graded review image skipped */

#define Z8_FPT_LOG_PENDING        (1u << 0) /* deferred card log arm flag */

typedef struct {
    uint32_t magic;                  /* +0x00: 'FPT1' */
    uint32_t version;                /* +0x04: 1 */
    uint32_t struct_bytes;           /* +0x08: 256 */
    uint32_t seq;                    /* +0x0C: monotonic update counter */

    /* Routing counters (photo_hooks.c) */
    uint32_t route_nfsp_jpg_only;    /* +0x10: Single-JPG routed to NFSP */
    uint32_t route_nfsp_rawjpg_off;  /* +0x14: RAW+JPG (raw_apply==OFF) routed to NFSP */
    uint32_t route_nfsp_other;       /* +0x18: RAW+JPG (raw_apply!=OFF), RAW-only, HIF10 -> NFSP */
    uint32_t route_hda_overflow;     /* +0x1C: NFSP busy/failed -> overflowed cleanly to HDA1 */

    /* WYSIWYG / XM6 arbitration (z8_xm6_bridge.c) */
    uint32_t wysiwyg_burst_skips;    /* +0x20: Preview XM6 fast-skipped (0ms) while still_in_flight */
    uint32_t fused_med_large_ok;     /* +0x24: Fused HDF+Grain blur>=5 XM6 completions */
    uint32_t nfsp_oob_direct_copy;   /* +0x28: NFSP source outside Core0 IOMMU -> direct shadow copy */
    uint32_t nfsp_xm6_main_ok;       /* +0x2C: NFSP main plane graded via XM6 */

    /* NFSP per-shot stage timings & main breakdown */
    uint32_t nfsp_xm6_main_fused;    /* +0x30: NFSP main plane used fused HDF+Grain */
    uint32_t nfsp_arm_main_fb;       /* +0x34: NFSP main plane fell back to ARM */
    uint32_t nfsp_last_main_flags;   /* +0x38: Z8_FPT_FLAG_* */
    uint32_t nfsp_last_xm6_err;      /* +0x3C: last XM6 err if main fell back */
    uint32_t nfsp_last_copy_us;      /* +0x40: last NFSP source->shadow copy_rows us */
    uint32_t nfsp_last_clean_us;     /* +0x44: final NFSP D-cache clean us */
    uint32_t nfsp_last_xm6_us;       /* +0x48: last NFSP total XM6 us */
    uint32_t nfsp_last_arm_us;       /* +0x4C: ARM work incl. per-stripe LUT publication */
    uint32_t nfsp_last_total_us;     /* +0x50: last NFSP worker total us */
    uint32_t nfsp_max_total_us;      /* +0x54: peak NFSP worker total us */
    uint32_t nfsp_last_hdf_us;       /* +0x58: last NFSP HDF call time (fused includes grain) */
    uint32_t hda_last_hdf_us;        /* +0x5C: last HDA1 HDF call time (fused includes grain) */

    /* HDA1 P1 slot/IOMMU/main-vs-thumb/stage breakdown */
    uint32_t hda_spacer_retries;     /* +0x60: 512 MiB boundary spacer-retry successes */
    uint32_t hda_non_straddle_picks; /* +0x64: FREE-slot picks avoiding 512 MiB Y-straddle */
    uint32_t hda_main_xm6_ok;        /* +0x68: HDA1 main plane graded via XM6 */
    uint32_t hda_main_xm6_fused;     /* +0x6C: HDA1 main plane used fused HDF+Grain */
    uint32_t hda_main_arm_fb;        /* +0x70: HDA1 main plane fell back to ARM (not masked by thumb) */
    uint32_t hda_thumb_xm6_ok;       /* +0x74: HDA1 thumb plane graded via XM6 */
    uint32_t hda_last_slot_idx;      /* +0x78: last HDA1 slot index used */
    uint32_t hda_last_main_flags;    /* +0x7C: Z8_FPT_FLAG_* */
    uint32_t hda_last_copy_us;       /* +0x80: last HDA1 hook snapshot copy us */
    uint32_t hda_last_clean_us;      /* +0x84: last HDA1 hook D-cache clean us */
    uint32_t hda_last_hash_us;       /* +0x88: last HDA1 stock coding-stream capture hash us */
    uint32_t hda_last_match_us;      /* +0x8C: last HDA1 match_stock file verify us */
    uint32_t hda_last_encode_us;     /* +0x90: last HDA1 HW JPEG encode us */
    uint32_t hda_last_io_us;         /* +0x94: last HDA1 file write+verify+swap us */
    uint32_t hda_pb_match_aborts;    /* +0x98: HDA1 match_stock/encode early aborts on Playback */
    uint32_t review_wait_count;      /* +0x9C: Auto Review bounded waits entered */
    uint32_t review_last_wait_us;    /* +0xA0: last Auto Review wait duration us */
    uint32_t nfsp_last_grain_us;     /* +0xA4: last NFSP standalone grain time (fused uses hdf) */
    uint32_t nfsp_last_wait_begin_us;/* +0xA8: last z8_np_begin_nfsp slot-acquire wait us */
    uint32_t nfsp_max_wait_begin_us; /* +0xAC: peak z8_np_begin_nfsp slot-acquire wait us */

    /* V71.8-r1 diagnostic breakdown (bounds preserved; all fields are plain 32-bit). */
    uint32_t nfsp_last_thumb_wait_us; /* +0xB0: prepare+queue+worker wait on capture thread */
    uint32_t nfsp_last_queue_us;      /* +0xB4: stage_start -> worker_start (prep + scheduling) */
    uint32_t nfsp_last_work_us;       /* +0xB8: worker_start -> finish_us */
    uint32_t nfsp_last_setup_us;      /* +0xBC: worker_start -> arena/plan/assets ready */
    uint32_t nfsp_last_lut_us;        /* +0xC0: LUT portion of ARM time (direct + 1D) */
    uint32_t nfsp_last_arm_fb_us;     /* +0xC4: HDF/Grain ARM fallback (arm - lut) */
    uint32_t nfsp_last_pub_us;        /* +0xC8: final publication D-cache clean us */
    uint32_t review_last_scaler_us;   /* +0xCC: Auto Review scaler wrapper total us */
    uint32_t review_last_func_us;     /* +0xD0: Auto Review producer wrapper total us */
    uint32_t review_last_post_us;     /* +0xD4: post-develop B3 grading call total us */
    uint32_t review_last_render_us;   /* +0xD8: 1620x1080 B3 LUT+HDF+Grain render us */
    uint32_t review_fast_ok;          /* +0xDC: successful post-develop review grades */
    uint32_t review_fast_fail;        /* +0xE0: requested post-develop grades not applied */
    uint32_t review_last_flags;       /* +0xE4: Z8_FPT_RV_FLAG_* */
    uint32_t nfsp_max_thumb_wait_us;  /* +0xE8: peak nfsp_last_thumb_wait_us */
    uint32_t review_fast_max_us;      /* +0xEC: peak review_last_post_us */
    uint32_t perf_log_seq;            /* +0xF0: last successfully logged shot_seq */
    uint32_t perf_log_due_us;         /* +0xF4: low32 monotonic deadline for deferred log */
    uint32_t perf_log_state;          /* +0xF8: Z8_FPT_LOG_PENDING | retry count << 8 */
    uint32_t nfsp_last_pipe_saved_us; /* +0xFC: LUT time hidden under banded XM6 grain */
} Z8PhotoPerfTelem;

_Static_assert(sizeof(Z8PhotoPerfTelem) == 256u, "Z8PhotoPerfTelem must be 256 B");

_Static_assert(Z8_PHOTO_PERF_VA + sizeof(Z8PhotoPerfTelem) <= Z8_NF_BHAF_STATE_VA,
               "FPT1 overlaps BHAF");

#if defined(FILMSIM_HOST_TEST) || defined(V71R7_HOST_TEST)
__attribute__((weak)) Z8PhotoPerfTelem g_z8_photo_perf_host;
static inline volatile Z8PhotoPerfTelem *z8_photo_perf_telem(void)
{
    return &g_z8_photo_perf_host;
}
#else
static inline volatile Z8PhotoPerfTelem *z8_photo_perf_telem(void)
{
    return (volatile Z8PhotoPerfTelem *)(uintptr_t)Z8_PHOTO_PERF_VA;
}
#endif

static inline void z8_fpt_touch(volatile Z8PhotoPerfTelem *t)
{
    if (__atomic_load_n(&t->magic, __ATOMIC_RELAXED) != Z8_PHOTO_PERF_MAGIC) {
        __atomic_store_n(&t->version, Z8_PHOTO_PERF_VERSION, __ATOMIC_RELAXED);
        __atomic_store_n(&t->struct_bytes, (uint32_t)sizeof(Z8PhotoPerfTelem), __ATOMIC_RELAXED);
        __atomic_store_n(&t->magic, Z8_PHOTO_PERF_MAGIC, __ATOMIC_RELEASE);
    }
    uint32_t s = __atomic_load_n(&t->seq, __ATOMIC_RELAXED) + 1u;
    __atomic_store_n(&t->seq, s, __ATOMIC_RELEASE);
}

static inline void z8_fpt_inc(volatile uint32_t *field)
{
    uint32_t v = __atomic_load_n(field, __ATOMIC_RELAXED) + 1u;
    __atomic_store_n(field, v, __ATOMIC_RELAXED);
}

static inline void z8_fpt_set(volatile uint32_t *field, uint32_t val)
{
    __atomic_store_n(field, val, __ATOMIC_RELAXED);
}

static inline void z8_fpt_max(volatile uint32_t *field, uint32_t val)
{
    if (val > __atomic_load_n(field, __ATOMIC_RELAXED)) {
        __atomic_store_n(field, val, __ATOMIC_RELAXED);
    }
}

static inline uint32_t z8_fpt_clamp_us(uint64_t dt_us)
{
    return (dt_us > UINT32_MAX) ? UINT32_MAX : (uint32_t)dt_us;
}

static inline void z8_fpt_flag_or(volatile uint32_t *field, uint32_t bits)
{
    uint32_t v = __atomic_load_n(field, __ATOMIC_RELAXED);
    __atomic_store_n(field, v | bits, __ATOMIC_RELAXED);
}

static inline void z8_fpt_log_arm(volatile Z8PhotoPerfTelem *t,
                                  uint32_t now_us, uint32_t delay_us)
{
    if (!t) {
        return;
    }
    z8_fpt_set(&t->perf_log_due_us, now_us + delay_us);
    z8_fpt_set(&t->perf_log_state, Z8_FPT_LOG_PENDING);
}

#endif /* Z8_PHOTO_PERF_TELEM_H */
