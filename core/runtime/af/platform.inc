/* SPDX-License-Identifier: GPL-3.0-only */
/* Frame access, pool ownership and CPU1 task creation on the Z8. */
#define FP_FN(addr, type) ((type)(uintptr_t)UINT64_C(addr))

#define FP_ROM_HEAP_ALLOC   FP_FN(0x40D2C408, void *(*)(uint32_t, uint32_t))
#define FP_ROM_CRE_TSK      FP_FN(0x40185064, int32_t (*)(const void *))
#define FP_ROM_STA_TSK      FP_FN(0x401855E0, int32_t (*)(int32_t))
#define FP_ROM_CHG_PRI      FP_FN(0x401861B0, int32_t (*)(int32_t, int32_t))
#define FP_ROM_DLY_TSK      FP_FN(0x40187B00, int32_t (*)(uint32_t))
#define FP_ROM_TLOC_MTX     FP_FN(0x40D2C698, int (*)(uintptr_t, uint32_t))
#define FP_ROM_UNL_MTX      FP_FN(0x40D2C660, void (*)(uintptr_t))
#define FP_ROM_WS_TO_CPU    FP_FN(0x41186718, uintptr_t (*)(uintptr_t))
#define FP_ROM_WS_CACHEABLE FP_FN(0x41186810, uint32_t (*)(uintptr_t))
#define Z8_FP_POOL_CEIL_PRIO 15

#define FP_CACHED_DELTA     UINT64_C(0x0400000000)

static inline uintptr_t fp_to_cached_va(uintptr_t va) {
    if (va >= UINT64_C(0x0A00000000) && va < UINT64_C(0x0A40000000)) {
        uintptr_t cva = FP_ROM_WS_TO_CPU(va);
        if ((cva >= UINT64_C(0x0A00000000) && cva < UINT64_C(0x0A40000000)) ||
            (cva >= UINT64_C(0x0E00000000) && cva < UINT64_C(0x0E40000000))) {
            return cva;
        }
    }
    return va;
}

#define FP_STANDBY_QUIESCE_VA UINT64_C(0x0A1171B050)
#define FP_POOL0_VA           UINT64_C(0x0A03B6B538)
#define FP_POOL0_MAGIC        UINT64_C(0x410439AC)
#define FP_RAM_START          UINT64_C(0x0A00000000)
#define FP_RAM_END            UINT64_C(0x0A40000000)
#define FP_CACHED_RAM_START   UINT64_C(0x0E00000000)
#define FP_CACHED_RAM_END     UINT64_C(0x0E40000000)
#define FP_SOURCE_BLOCK_BYTES UINT32_C(0x001C2000)
#define FP_POOL_MAX_RECORDS   64u
#define FP_POOL_NODE_BYTES    0x18u

/* Verify uncached 0x0A... Pool 0 plane maps to cacheable 0x0E... (+0x400000000) alias */
static uintptr_t fp_resolve_cached_plane(uintptr_t raw, size_t bytes) {
    if (bytes == 0u || raw < (uintptr_t)FP_RAM_START ||
        bytes > (size_t)(FP_RAM_END - FP_RAM_START) ||
        raw > (uintptr_t)(FP_RAM_END - bytes)) {
        return 0u;
    }
    uintptr_t cpu = raw + (uintptr_t)FP_CACHED_DELTA;
    if (cpu < (uintptr_t)FP_CACHED_RAM_START ||
        cpu > (uintptr_t)(FP_CACHED_RAM_END - bytes)) {
        return 0u;
    }
    uintptr_t raw_last = raw + (bytes - 1u);
    uintptr_t cpu_last = cpu + (bytes - 1u);
    if (FP_ROM_WS_TO_CPU(raw) != cpu ||
        FP_ROM_WS_TO_CPU(raw_last) != cpu_last ||
        FP_ROM_WS_CACHEABLE(cpu) == 0u ||
        FP_ROM_WS_CACHEABLE(cpu_last) == 0u) {
        return 0u;
    }
    return cpu;
}

/* Batched non-barrier 64-byte D-cache line invalidate (caller issues single `dsb sy`) */
static inline void fp_dc_ivac_range_nb(uintptr_t addr, size_t bytes) {
    if (bytes == 0u) return;
    uintptr_t p = addr & ~(uintptr_t)63u;
    uintptr_t end_p = (addr + bytes + 63u) & ~(uintptr_t)63u;
    if (p < (uintptr_t)FP_CACHED_RAM_START || end_p > (uintptr_t)FP_CACHED_RAM_END || end_p <= p) {
        return;
    }
    for (; p < end_p; p += 64u) {
        __asm__ volatile("dc ivac, %0" :: "r"(p) : "memory");
    }
}

static inline uint32_t w_read_photo_video_mode(void) {
    return *(const volatile uint32_t *)(uintptr_t)Z8_DRAM_PHOTO_VIDEO_SW_VA;
}

/* NFP Open Gate 3:2 flag (0x0A03D5C02B == 1 in 3:2 N-RAW video; always 0 in stock/16:9).
 * When active, L0_TAP is full 3:2 (1024x682 / 1280x852) and IPU0 sees full 3:2,
 * while SS_FRAME_RECT stays 384x216 -> pass explicit_lv_crop_h = tap.height (no 53 px bar!). */
static inline int w_is_open_gate_3x2(void) {
    return (*(const volatile uint8_t *)(uintptr_t)UINT64_C(0x0A03D5C02B) == 1u) ? 1 : 0;
}

static inline int w_standby_quiesced(void) {
    return __atomic_load_n((const volatile uint32_t *)(uintptr_t)FP_STANDBY_QUIESCE_VA,
                           __ATOMIC_ACQUIRE) != 0u;
}
static inline volatile z8_faceprio_state_t *w_fp_state(void) {
    return (volatile z8_faceprio_state_t *)(uintptr_t)Z8_FACEPRIO_STATE_VA;
}
static inline const z8_subject_db_t *w_subject_db(void) {
    uintptr_t p = *(const volatile uintptr_t *)(uintptr_t)Z8_DRAM_SUBJECT_DB_PTR;
    if ((p & 7u) != 0u) {
        return (const z8_subject_db_t *)0;
    }
    /* Real Z8 allocates SubjectDb in the cacheable +0x400000000 alias (0x0E1A991A00);
     * accept both uncached 0x0A... and cacheable SMP-coherent 0x0E... DRAM aliases! */
    if (p >= (uintptr_t)FP_RAM_START &&
        p <  (uintptr_t)(FP_RAM_END - sizeof(z8_subject_db_t))) {
        return (const z8_subject_db_t *)p;
    }
    if (p >= (uintptr_t)FP_CACHED_RAM_START &&
        p <  (uintptr_t)(FP_CACHED_RAM_END - sizeof(z8_subject_db_t))) {
        return (const z8_subject_db_t *)p;
    }
    return (const z8_subject_db_t *)0;
}
static inline void w_get_cv_dims(int32_t *out_w, int32_t *out_h) {
    /* Primary: SubjectSelectService helper frame rect (+0x20/+0x22) */
    int16_t sw = *(const volatile int16_t *)(uintptr_t)(Z8_DRAM_SS_FRAME_RECT + 4u);
    int16_t sh = *(const volatile int16_t *)(uintptr_t)(Z8_DRAM_SS_FRAME_RECT + 6u);
    if (sw >= 64 && sw <= 4096 && sh >= 64 && sh <= 4096) {
        *out_w = (int32_t)sw;
        *out_h = (int32_t)sh;
        return;
    }
    /* Secondary: CvAlgorithmService coord context (+0x20/+0x22) */
    int16_t cw = *(const volatile int16_t *)(uintptr_t)(Z8_DRAM_CV_COORD_CTX + 0x20u);
    int16_t ch = *(const volatile int16_t *)(uintptr_t)(Z8_DRAM_CV_COORD_CTX + 0x22u);
    if (cw >= 64 && cw <= 4096 && ch >= 64 && ch <= 4096) {
        *out_w = (int32_t)cw;
        *out_h = (int32_t)ch;
        return;
    }
    *out_w = 0;
    *out_h = 0;
}
static inline void *w_heap_alloc(uint32_t bytes) {
    return FP_ROM_HEAP_ALLOC(bytes, 0u);
}
static inline int w_pool_lock_timed(uint32_t ms) {
    /* Verified in layer0_provider.c:518 & 2325: 0x40D2C698((uintptr_t)POOL_MUTEX, ms)
     * returns 1 on acquired, 0 on timeout/contention.
     * r129 (re_03): POOL_MUTEX is TA_INHERIT(2), not TA_CEILING, so uncontended prio-30
     * locks get preempted 2.2..3.3 ms by CPU1 prio 16..29 periodic tasks (PIPELV/AF_AREA/
     * LVSTCALC/FE_CALC/IMGCALC/GRAPHIC/AWB/AESVC). Temporarily elevate TSK_SELF to prio 15
     * (strictly above PIPELV=16, strictly below hard-RT prio 2..14 lens/capture) via ROM
     * chg_pri(0x401861B0) BEFORE tloc_mtx (tcb->p_lastmtx==NULL fast path), and restore
     * prio 30 immediately on failure or unlock! */
    int boosted = (FP_ROM_CHG_PRI(0, Z8_FP_POOL_CEIL_PRIO) == 0);
    if (FP_ROM_TLOC_MTX((uintptr_t)Z8_L0_POOL_MUTEX_VA, ms) == 1) {
        return 1;
    }
    if (boosted) {
        (void)FP_ROM_CHG_PRI(0, (int32_t)Z8_FP_WORKER_PRIORITY);
    }
    return 0;
}
static inline void w_pool_unlock(void) {
    FP_ROM_UNL_MTX((uintptr_t)Z8_L0_POOL_MUTEX_VA);
    (void)FP_ROM_CHG_PRI(0, (int32_t)Z8_FP_WORKER_PRIORITY);
}
static inline void w_dmb_ishst(void) { __asm__ volatile("dmb ishst" ::: "memory"); }
static inline void w_dmb_ishld(void) { __asm__ volatile("dmb ishld" ::: "memory"); }
static inline void w_dsb_sy(void)    { __asm__ volatile("dsb sy" ::: "memory"); }
static inline void w_dly_tsk(uint32_t ms) { (void)FP_ROM_DLY_TSK(ms); }

static uint64_t w_now_us(void) {
    uint64_t t = 0u, f = 0u;
    __asm__ volatile("isb; mrs %0, cntpct_el0; mrs %1, cntfrq_el0" : "=r"(t), "=r"(f) :: "memory");
    if (f == 0u) f = 24000000u;
    return (t / f) * UINT64_C(1000000) + ((t % f) * UINT64_C(1000000)) / f;
}

static inline int w_in_pool_ram(uintptr_t p, uint64_t bytes) {
    return !(p & 7u) && p >= (uintptr_t)FP_RAM_START &&
           bytes <= (FP_RAM_END - FP_RAM_START) && p <= (uintptr_t)(FP_RAM_END - bytes);
}

/* Exact read-only Pool 0 ownership verification (mirrors layer0_provider.c:l0_pool_owns_source).
 * MUST be called while holding POOL_MUTEX! */
static int w_pool_owns_source(uintptr_t y_raw) {
    if ((y_raw & 63u) != 0u || !w_in_pool_ram(y_raw, FP_SOURCE_BLOCK_BYTES)) {
        return 0;
    }
    if (*(const volatile uint32_t *)(uintptr_t)FP_POOL0_VA != 0u ||
        *(const volatile uint64_t *)(uintptr_t)(FP_POOL0_VA + 0x10u) != FP_POOL0_MAGIC) {
        return 0;
    }
    uint32_t a = *(const volatile uint32_t *)(uintptr_t)(FP_POOL0_VA + 0x30u);
    uint32_t b = *(const volatile uint32_t *)(uintptr_t)(FP_POOL0_VA + 0x70u);
    if (a > FP_POOL_MAX_RECORDS || b > (FP_POOL_MAX_RECORDS - a) || (a + b) == 0u) {
        return 0;
    }
    for (uint32_t qoff = 0x20u; qoff <= 0x60u; qoff += 0x40u) {
        uintptr_t q     = (uintptr_t)(FP_POOL0_VA + qoff);
        uintptr_t head  = (uintptr_t)*(const volatile uint64_t *)q;
        uintptr_t tail  = (uintptr_t)*(const volatile uint64_t *)(q + 8u);
        uint32_t  count = (qoff == 0x20u) ? a : b;
        if (count == 0u) {
            if (head || tail) return 0;
            continue;
        }
        uint32_t  cap     = *(const volatile uint32_t *)(q + 0x14u);
        uintptr_t backing = (uintptr_t)*(const volatile uint64_t *)(q + 0x18u);
        uint64_t  extent  = (uint64_t)cap * FP_POOL_NODE_BYTES;
        if (count > cap || !w_in_pool_ram(backing, extent)) {
            return 0;
        }
        uintptr_t node = head;
        uintptr_t prev = tail;
        for (uint32_t i = 0u; i < count; ++i) {
            if ((i != 0u && node == head) || node < backing || (node - backing) >= extent ||
                ((node - backing) % FP_POOL_NODE_BYTES) != 0u ||
                (uintptr_t)*(const volatile uint64_t *)node != prev) {
                return 0;
            }
            uintptr_t rec = (uintptr_t)*(const volatile uint64_t *)(node + 0x10u);
            if (!w_in_pool_ram(rec, 0x28u)) return 0;
            uintptr_t owner = (uintptr_t)*(const volatile uint64_t *)(rec + 8u);
            if (!w_in_pool_ram(owner, 0x10u)) return 0;
            if ((uintptr_t)*(const volatile uint64_t *)owner == y_raw) {
                if ((uintptr_t)*(const volatile uint64_t *)(rec + 0x20u) == y_raw &&
                    *(const volatile uint32_t *)(owner + 8u) >= FP_SOURCE_BLOCK_BYTES) {
                    return 1;
                }
                return 0;
            }
            prev = node;
            node = (uintptr_t)*(const volatile uint64_t *)(node + 8u);
        }
    }
    return 0;
}

static int32_t w_spawn_cpu1(z8_fp_worker_ctx_t *ctx, void (*entry)(void *)) {
    volatile z8_faceprio_state_t *st = w_fp_state();
    if (!ctx->stack_aligned) {
        void *sraw = w_heap_alloc(Z8_FP_WORKER_STACK_BYTES + 16u);
        if (!sraw) {
            st->reserved[Z8_FP_RES_TASK_ID] = 0xFFF00000u;
            return -1;
        }
        ctx->stack_raw     = sraw;
        ctx->stack_aligned = (void *)fp_to_cached_va(((uintptr_t)sraw + 15u) & ~(uintptr_t)15u);
    }

    z8_fp_rtos_task_rec_t rec;
    rec.attributes  = 0u;
    rec.reserved    = 0u;
    rec.context     = (uintptr_t)ctx;
    rec.entry       = (uintptr_t)entry;
    rec.priority    = Z8_FP_WORKER_PRIORITY;
    rec.reserved2   = 0u;
    rec.stack_bytes = Z8_FP_WORKER_STACK_BYTES;
    rec.stack       = (uintptr_t)ctx->stack_aligned;
    rec.processor   = Z8_FP_WORKER_CPU1_PROC;
    rec.affinity    = Z8_FP_WORKER_CPU1_AFFIN;

    int32_t tid = FP_ROM_CRE_TSK(&rec);
    if (tid < 1) {
        st->reserved[Z8_FP_RES_TASK_ID] = (((uint32_t)tid & 0xFFFFu) << 16);
        return -2;
    }
    ctx->task_id = tid;
    int32_t rc = FP_ROM_STA_TSK(tid);
    st->reserved[Z8_FP_RES_TASK_ID] = ((uint32_t)tid & 0xFFFFu) | (((uint32_t)rc & 0xFFFFu) << 16);
    return (rc == 0) ? tid : -3;
}
