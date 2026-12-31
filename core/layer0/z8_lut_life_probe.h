/* SPDX-License-Identifier: GPL-3.0-only
 * Cumulative LUT + NFSP lifecycle probe ('LKP1', 128 B).
 *
 * Lives in the boot-cleared DRAM gap at 0x0A1171D580..0x0A1171D5FF,
 * immediately after XGP1 (ends 0x0A1171D57F) and before CVT1 (starts
 * 0x0A1171D800). Plain aligned 32-bit loads/stores only; no LL/SC or RMW.
 */
#ifndef Z8_LUT_LIFE_PROBE_H
#define Z8_LUT_LIFE_PROBE_H

#include <stddef.h>
#include <stdint.h>

#define Z8_LUT_LIFE_PROBE_VA       UINT64_C(0x0A1171D580)
#define Z8_LUT_LIFE_PROBE_MAGIC    UINT32_C(0x31504B4C) /* 'LKP1' */
#define Z8_LUT_LIFE_PROBE_VERSION  1u

typedef struct {
    uint32_t magic;               /* +0x00: 'LKP1' */
    uint32_t version;             /* +0x04: 1 */
    uint32_t struct_bytes;        /* +0x08: 64 */
    uint32_t reserved0;           /* +0x0C */

    uint32_t pv_rebuild_ok;       /* +0x10: 4 MiB Layer0 preview rebuilds completed */
    uint32_t pv_rebuild_fail;     /* +0x14: build errors / final state mismatch */
    uint32_t pv_rebuild_abort;    /* +0x18: aborted by suspend/power/stop/IO gate */
    uint32_t pv_reader_timeout;   /* +0x1C: cache_readers did not drain in time */
    uint32_t pv_power_abort;      /* +0x20: shutdown subset of pv_rebuild_abort */
    uint32_t exact_release_ok;    /* +0x24: 64 MiB exact slabs actually released */
    uint32_t exact_release_deferred; /* +0x28: release refused (busy/quarantine) */
    uint32_t exact_reuse;         /* +0x2C: complete exact slab reused in place */
    uint32_t cube_defer_enq;      /* +0x30: old JpegCube queued for deferred free */
    uint32_t cube_defer_drain;    /* +0x34: deferred JpegCubes freed after drain */
    uint32_t nfsp_skip_no_slot;   /* +0x38: no slot could drain (quarantine/invalid) */
    uint32_t nfsp_skip_timeout;   /* +0x3C: bounded slot wait expired */
    uint32_t nfsp_skip_begin;     /* +0x40: slot claim rejected when slot stayed IDLE */
    uint32_t nfsp_retire_try;     /* +0x44: z8_nfsp_retire_encoded attempts */
    uint32_t nfsp_retire_ok;      /* +0x48: READY slot retired early for a new shot */
    uint32_t nfsp_retire_fail;    /* +0x4C: retire attempt rejected */
    uint32_t nfsp_last_begin_phases; /* +0x50: s0..s3 phases at resize */
    uint32_t nfsp_last_skip_phases;  /* +0x54: s0..s3 phases at final bypass */
    uint32_t nfsp_last_src_mask;  /* +0x58: snapshot source present mask */
    uint32_t nfsp_last_role_mask; /* +0x5C: role_plane mapped mask */
    uint32_t nfsp_last_count;     /* +0x60: private plane count */
    uint32_t nfsp_last_hif_flags; /* +0x64: hif_flags of retired/READY slot */
    uint32_t nfsp_retire_fail_mask; /* +0x68: precheck bitmask; bit11=completion/race */
    uint32_t nfsp_thumb_async;    /* +0x6C: thumbnail hooks returned before READY */
    uint32_t nfsp_engine_waits;   /* +0x70: engine hooks that waited for NFSP */
    uint32_t nfsp_engine_wait_us; /* +0x74: last engine wait duration */
    uint32_t nfsp_last_commit_seq;/* +0x78: last committed shot seq */
    uint32_t reserved[1];         /* +0x7C */
} Z8LutLifeProbe;

_Static_assert(sizeof(Z8LutLifeProbe) == 128u, "Z8LutLifeProbe must be 128 B");
_Static_assert((Z8_LUT_LIFE_PROBE_VA & 63u) == 0u, "LKP1 must be 64 B aligned");
_Static_assert(Z8_LUT_LIFE_PROBE_VA >= UINT64_C(0x0A1171D480) + 256u,
               "LKP1 overlaps XGP1");
_Static_assert(Z8_LUT_LIFE_PROBE_VA + sizeof(Z8LutLifeProbe) <= UINT64_C(0x0A1171D800),
               "LKP1 overlaps CVT1");

#if defined(FILMSIM_HOST_TEST) || defined(V71R7_HOST_TEST)
__attribute__((weak)) Z8LutLifeProbe g_z8_lut_life_probe_host;
static inline volatile Z8LutLifeProbe *z8_lut_life_probe_telem(void)
{
    return &g_z8_lut_life_probe_host;
}
#else
static inline volatile Z8LutLifeProbe *z8_lut_life_probe_telem(void)
{
    return (volatile Z8LutLifeProbe *)(uintptr_t)Z8_LUT_LIFE_PROBE_VA;
}
#endif

static inline void z8_lut_life_touch(volatile Z8LutLifeProbe *p)
{
    if (!p) {
        return;
    }
    if (__atomic_load_n(&p->magic, __ATOMIC_RELAXED) != Z8_LUT_LIFE_PROBE_MAGIC) {
        __atomic_store_n(&p->version, Z8_LUT_LIFE_PROBE_VERSION, __ATOMIC_RELAXED);
        __atomic_store_n(&p->struct_bytes, (uint32_t)sizeof(Z8LutLifeProbe), __ATOMIC_RELAXED);
        __atomic_store_n(&p->magic, Z8_LUT_LIFE_PROBE_MAGIC, __ATOMIC_RELEASE);
    }
}

static inline void z8_lut_life_inc(volatile uint32_t *field)
{
    uint32_t v = __atomic_load_n(field, __ATOMIC_RELAXED);
    __atomic_store_n(field, v + 1u, __ATOMIC_RELEASE);
}

static inline uint32_t z8_lut_life_load(const volatile uint32_t *field)
{
    return __atomic_load_n(field, __ATOMIC_ACQUIRE);
}

#endif /* Z8_LUT_LIFE_PROBE_H */
