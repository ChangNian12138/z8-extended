/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared state, seqlock snapshots and bounded NV12 strip copies.
 * Each build uses one worker context and one lifetime for the shared pool.
 * Face Priority adds its private buffers when it is a consumer. */
static void fp_zero_bytes(void *dst, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    for (size_t i = 0u; i < n; ++i) {
        p[i] = 0u;
    }
}

static void fp_ensure_state_init(volatile z8_faceprio_state_t *st) {
    if (st->magic == Z8_FACEPRIO_STATE_MAGIC && st->version == Z8_FACEPRIO_STATE_VERSION) {
        return;
    }
    st->version = Z8_FACEPRIO_STATE_VERSION;
    if (st->flags == 0u) {
        st->flags = Z8_FP_FLAG_DEFAULT_MASK;
    }
    if (st->confirm_frames == 0u) {
        st->confirm_frames = Z8_FP_DEFAULT_CONFIRM_FRAMES;
    }
    if (st->hold_frames == 0u) {
        st->hold_frames = Z8_FP_DEFAULT_HOLD_FRAMES;
    }
    if (st->max_stale_frames == 0u) {
        st->max_stale_frames = Z8_FP_DEFAULT_MAX_STALE_FRAMES;
    }
    if (st->sim_thresh_q15 == 0) {
        st->sim_thresh_q15 = Z8_FP_DEFAULT_SIM_THRESH_Q15;
    }
    if (st->margin_q15 == 0 && st->reid_out.seq == 0u) {
        st->margin_q15 = Z8_FP_DEFAULT_MARGIN_Q15;
    }
    st->hyst_pending_gid      = -1;
    st->hyst_active_gid       = -1;
    st->last_orig_primary_gid = -1;
    st->last_chosen_gid       = -1;
    if (st->reid_out.seq == 0u) {
        st->reid_out.matched_gid    = -1;
        st->reid_out.matched_person = -1;
    }
    w_dmb_ishst();
    st->magic = Z8_FACEPRIO_STATE_MAGIC;
}

static FP_463_ENRU z8_fp_worker_ctx_t *fp_worker_ctx_get_ex(int create, z8_ai_ctx_part_t part) {
    volatile z8_faceprio_state_t *st = w_fp_state();
    if (!st) return (z8_fp_worker_ctx_t *)0;

    /* Fast lock-free path (torn-64b-safe: LO is always published strictly before HI on 64-bit,
     * so observing hi32 != 0 guarantees both LO and HI are finalized even when lo32 == 0!) */
    uint32_t hi32 = __atomic_load_n(&st->reserved[Z8_FP_RES_CTX_PTR_HI], __ATOMIC_SEQ_CST);
    if (hi32 != 0u) {
        uint32_t lo32 = __atomic_load_n(&st->reserved[Z8_FP_RES_CTX_PTR_LO], __ATOMIC_SEQ_CST);
        uintptr_t p = (uintptr_t)(((uint64_t)hi32 << 32) | (uint64_t)lo32);
        z8_fp_worker_ctx_t *ctx = (z8_fp_worker_ctx_t *)fp_to_cached_va(p);
        return (__atomic_load_n(&ctx->magic, __ATOMIC_ACQUIRE) == Z8_FP_WORKER_CTX_MAGIC)
             ? ctx : (z8_fp_worker_ctx_t *)0;
    }
    if (!create) {
        return (z8_fp_worker_ctx_t *)0;
    }

    /* Slow path: Zero-LL/SC Bakery serialization prevents double-alloc & torn publication */
    volatile Z8AiResGuardState *rg = z8_ai_rg_state();
    if (!z8_ai_rg_ctx_lock(rg, part)) {
        return (z8_fp_worker_ctx_t *)0;
    }
    Z8_CONC_INJECT(Z8_CONC_PT_CTX_INIT_BEFORE_ALLOC, (uint32_t)part, 0u);

    hi32 = __atomic_load_n(&st->reserved[Z8_FP_RES_CTX_PTR_HI], __ATOMIC_SEQ_CST);
    uint32_t lo32 = __atomic_load_n(&st->reserved[Z8_FP_RES_CTX_PTR_LO], __ATOMIC_SEQ_CST);
    uintptr_t p = (uintptr_t)(((uint64_t)hi32 << 32) | (uint64_t)lo32);
    if (p > 1u) {
        z8_fp_worker_ctx_t *existing = (z8_fp_worker_ctx_t *)fp_to_cached_va(p);
        z8_ai_rg_ctx_unlock(rg, part);
        return (__atomic_load_n(&existing->magic, __ATOMIC_ACQUIRE) == Z8_FP_WORKER_CTX_MAGIC)
             ? existing : (z8_fp_worker_ctx_t *)0;
    }
    if (!create) {
        z8_ai_rg_ctx_unlock(rg, part);
        return (z8_fp_worker_ctx_t *)0;
    }

    void *raw = w_heap_alloc((uint32_t)(sizeof(z8_fp_worker_ctx_t) + 64u));
    if (!raw) {
        z8_ai_rg_ctx_unlock(rg, part);
        return (z8_fp_worker_ctx_t *)0;
    }
    uintptr_t aligned = fp_to_cached_va(((uintptr_t)raw + 63u) & ~(uintptr_t)63u);
    z8_fp_worker_ctx_t *ctx = (z8_fp_worker_ctx_t *)aligned;
    fp_zero_bytes(ctx, sizeof(*ctx));
    ctx->self_raw            = raw;
#ifndef Z8_NO_FACE_PRIORITY
    ctx->last_matched_gid    = -1;
    ctx->learn_streak_gid    = -1;
    ctx->learn_streak_person = -1;
    ctx->dv_active_reject_gid   = -1;
    ctx->dv_pending_person      = -1;
    ctx->enroll_lock_gid        = -1;
    ctx->enroll_lock_matched_ss = -1;
    ctx->active_person_gid      = -1;
    ctx->active_person_id       = -1;
    ctx->active_person_sim_q15  = 0;
    ctx->active_person_ts_us    = 0ULL;
    ctx->af_focus_ok_us         = 0ULL;
    ctx->af_focus_gid           = -1;
    ctx->af_focus_miss_streak   = 0u;
    ctx->t463.active_gid_rej_gid = -1;
    p0_reid_fsm_init(&ctx->p0_reid, (const p0_reid_cfg_t *)0);
    ctx->p0_boost_gids[0]        = -1;
    ctx->p0_boost_gids[1]        = -1;
    ctx->p0_cfg_gen_seen         = 0u;
    ctx->p0_clear_gen_seen       = 0u;
#endif
    w_dmb_ishst();
    __atomic_store_n(&ctx->magic, Z8_FP_WORKER_CTX_MAGIC, __ATOMIC_RELEASE);

    uint64_t addr = (uint64_t)(uintptr_t)ctx;
    __atomic_store_n(&st->reserved[Z8_FP_RES_CTX_PTR_LO], (uint32_t)(addr & 0xFFFFFFFFu), __ATOMIC_SEQ_CST);
    w_dmb_ishst();
    __atomic_store_n(&st->reserved[Z8_FP_RES_CTX_PTR_HI], (uint32_t)(addr >> 32), __ATOMIC_SEQ_CST);
    z8_ai_rg_ctx_unlock(rg, part);
    return ctx;
}

static z8_fp_worker_ctx_t *fp_worker_ctx_get(int create) {
    return fp_worker_ctx_get_ex(create, Z8_AI_CTX_PART_INIT);
}

/* Lock-free bounded seqlock snapshot of Layer 0 NV12 tap (max 4 retries, NEVER spins) */
static int fp_snapshot_l0_tap(
    volatile const z8_l0_tap_slot_t *src,
    z8_l0_tap_slot_t *dst
) {
    for (uint32_t attempt = 0u; attempt < 4u; ++attempt) {
        uint32_t s1 = src->seq;
        if (s1 == 0u || (s1 & 1u) != 0u) {
            continue;
        }
        w_dmb_ishld();
        dst->seq       = s1;
        dst->completed_ms = src->completed_ms;
        dst->y_raw     = src->y_raw;
        dst->uv_raw    = src->uv_raw;
        dst->width     = src->width;
        dst->height    = src->height;
        dst->y_stride  = src->y_stride;
        dst->uv_stride = src->uv_stride;
        w_dmb_ishld();
        if (src->seq == s1) {
            return 1;
        }
    }
    return 0;
}

static inline int32_t fp_clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

typedef uint64_t __attribute__((may_alias)) fp_u64_a;
typedef uint32_t __attribute__((may_alias)) fp_u32_a;
typedef uint16_t __attribute__((may_alias)) fp_u16_a;

/*
 * Pure-scalar wide 64-bit aligned-load row copy (SCTLR_EL1.A == 1 strict-align safe,
 * ZERO FP, ZERO SIMD, ZERO memcpy call). Handles arbitrary src/dst byte alignments.
 */
static void fp_copy_row_wide(uint8_t *dst, const uint8_t *src, uint32_t len) {
#if !defined(__BYTE_ORDER__) || __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    while (len > 0u && (((uintptr_t)src & 7u) != 0u)) {
        *dst++ = *src++;
        len--;
    }
    if (((uintptr_t)dst & 7u) == 0u) {
        while (len >= 8u) {
            *(fp_u64_a *)(void *)dst = *(const fp_u64_a *)(const void *)src;
            dst += 8u;
            src += 8u;
            len -= 8u;
        }
    } else if (((uintptr_t)dst & 3u) == 0u) {
        while (len >= 8u) {
            uint64_t v = *(const fp_u64_a *)(const void *)src;
            *(fp_u32_a *)(void *)(dst + 0u) = (uint32_t)v;
            *(fp_u32_a *)(void *)(dst + 4u) = (uint32_t)(v >> 32);
            dst += 8u;
            src += 8u;
            len -= 8u;
        }
    } else if (((uintptr_t)dst & 1u) == 0u) {
        while (len >= 8u) {
            uint64_t v = *(const fp_u64_a *)(const void *)src;
            *(fp_u16_a *)(void *)(dst + 0u) = (uint16_t)(v);
            *(fp_u16_a *)(void *)(dst + 2u) = (uint16_t)(v >> 16);
            *(fp_u16_a *)(void *)(dst + 4u) = (uint16_t)(v >> 32);
            *(fp_u16_a *)(void *)(dst + 6u) = (uint16_t)(v >> 48);
            dst += 8u;
            src += 8u;
            len -= 8u;
        }
    } else {
        while (len >= 8u) {
            uint64_t v = *(const fp_u64_a *)(const void *)src;
            dst[0] = (uint8_t)(v);
            dst[1] = (uint8_t)(v >> 8);
            dst[2] = (uint8_t)(v >> 16);
            dst[3] = (uint8_t)(v >> 24);
            dst[4] = (uint8_t)(v >> 32);
            dst[5] = (uint8_t)(v >> 40);
            dst[6] = (uint8_t)(v >> 48);
            dst[7] = (uint8_t)(v >> 56);
            dst += 8u;
            src += 8u;
            len -= 8u;
        }
    }
#endif
    while (len > 0u) {
        *dst++ = *src++;
        len--;
    }
}

static void fp_record_lock_hold(
    volatile z8_faceprio_state_t *st,
    z8_fp_worker_ctx_t           *ctx,
    uint64_t                      lock_t0,
    uint64_t                      lock_t1,
    int                           budget_aborted
) {
    uint32_t held_us = (lock_t1 >= lock_t0) ? (uint32_t)(lock_t1 - lock_t0) : 0u;
    if (held_us > st->reserved[Z8_FP_RES_LOCK_HOLD_MAX_US]) {
        st->reserved[Z8_FP_RES_LOCK_HOLD_MAX_US] = held_us;
    }
    ctx->lock_hold_sum_us += (uint64_t)held_us;
    ctx->lock_hold_count++;
    st->reserved[Z8_FP_RES_LOCK_HOLD_AVG_US] =
        (uint32_t)(ctx->lock_hold_sum_us / ctx->lock_hold_count);
    if (budget_aborted) {
        st->reserved[Z8_FP_RES_LOCK_BUDGET_ABORTS]++;
    }
}

#if defined(__aarch64__) && defined(__ELF__) && !defined(Z8_FACEPRIO_HOST_TEST)
__attribute__((noinline, section(".face_vault")))
#endif
static uint32_t fp_read_l0_source_cv_fid(uint32_t tap_seq, uint32_t fallback_fid) {
#if defined(__aarch64__) && !defined(Z8_FACEPRIO_HOST_TEST)
    const volatile z8_l0_tap_sync_t *sync = (const volatile z8_l0_tap_sync_t *)(uintptr_t)Z8_L0_TAP_SYNC_VA;
    if (sync->magic == Z8_L0_SYNC_MAGIC && __atomic_load_n(&sync->seq, __ATOMIC_ACQUIRE) == tap_seq) {
        const uint32_t cv_frame = sync->cv_frame_id;
        w_dmb_ishld();
        if (cv_frame != 0u && __atomic_load_n(&sync->seq, __ATOMIC_ACQUIRE) == tap_seq) return cv_frame;
    }
#else
    (void)tap_seq;
#endif
    return fallback_fid;
}

/* Split-strip Layer 0 HD copy helpers for Core 2 HD Birds / People / Auto (placed in .core2_hd).
 * In 16:9 Video (pv != 0 && !OpenGate3:2), L0_TAP is 1024x682 / 1280x852 with symmetric top/bottom
 * black letterbox bars (52 px / 66 px); expose the active 16:9 height and offset src_y0 by bar_y so
 * both FACE_C2 (Slot 36) and BODYNP crop exact active pixels without vertical shift! */
static inline void fp_l0_active_vert_geom(
    uint32_t tap_w, uint32_t tap_h,
    uint32_t *out_active_h, int32_t *out_bar_y
) {
    uint32_t ah = tap_h;
    int32_t  by = 0;
    if (w_read_photo_video_mode() != 0u && !w_is_open_gate_3x2()) {
        uint32_t h16 = ((tap_w * 9u) / 16u) & ~1u;
        if (tap_h > h16 + 8u && h16 >= 256u) {
            ah = h16;
            by = (int32_t)(((tap_h - h16) / 2u) & ~1u);
        }
    }
    if (out_active_h) *out_active_h = ah;
    if (out_bar_y)    *out_bar_y    = by;
}

__attribute__((section(".core2_hd"), noinline))
int z8_fp_bird_snapshot_l0(
    uint32_t *out_seq, uint32_t *out_w, uint32_t *out_h,
    uint32_t *out_cv_fid, int32_t *out_cv_w, int32_t *out_cv_h
) {
    volatile z8_faceprio_state_t *st = w_fp_state();
    if (!st || st->magic != Z8_FACEPRIO_STATE_MAGIC) return 0;
    z8_l0_tap_slot_t tap;
    if (!fp_snapshot_l0_tap(&st->l0_tap, &tap)) return 0;
    if (tap.width < 384u || tap.height < 256u ||
        tap.y_stride < tap.width || tap.uv_stride < tap.width ||
        tap.y_raw == 0u || tap.uv_raw == 0u) return 0;
    uint32_t active_h = tap.height;
    fp_l0_active_vert_geom(tap.width, tap.height, &active_h, (int32_t *)0);
    const z8_subject_db_t *db = w_subject_db();
    int32_t cw = 0, ch = 0;
    w_get_cv_dims(&cw, &ch);
    if (cw <= 0 || ch <= 0) { cw = 384; ch = 256; }
    uint32_t fb_fid = db ? db->frame_id : 0u;
    uint32_t sfid = fp_read_l0_source_cv_fid(tap.seq, fb_fid);
    if (out_seq) *out_seq = tap.seq;
    if (out_w) *out_w = tap.width;
    if (out_h) *out_h = active_h;
    if (out_cv_fid) *out_cv_fid = sfid;
    if (out_cv_w) *out_cv_w = cw;
    if (out_cv_h) *out_cv_h = ch;
    return 1;
}

#ifdef Z8_WITH_POSE18
#ifndef Z8_FACEPRIO_HOST_TEST
/* Only the serial People worker may use these mappings. The DMA tensor is
 * read-only on ARM. Its cache lines have no adjacent owners. The decoder's
 * private workspace is never shared with the DSP or the menu. */
__attribute__((section(".core2_hd"), noinline))
void *z8_fp_pose_private_map(void *base, size_t len) {
    if (!base || !len || (((uintptr_t)base | len) & 63u)) return (void *)0;
    return (void *)fp_resolve_cached_plane((uintptr_t)base, len);
}

__attribute__((section(".core2_hd"), noinline))
const int16_t *z8_fp_pose_read_output(const int16_t *raw, size_t len) {
    if (len != 120u * 48u * 32u * 2u) return (const int16_t *)0;
    uintptr_t cpu = (uintptr_t)z8_fp_pose_private_map((void *)(uintptr_t)raw, len);
    if (!cpu) return (const int16_t *)0;
    fp_dc_ivac_range_nb(cpu, len);
#if defined(__aarch64__) && !defined(Z8_FACEPRIO_HOST_TEST)
    __asm__ volatile("dsb sy" ::: "memory");
#endif
    return (const int16_t *)cpu;
}

__attribute__((section(".core2_hd"), noinline))
uint8_t *z8_fp_pose_room(int acquire) {
    z8_fp_worker_ctx_t *ctx = fp_worker_ctx_get_ex(acquire, Z8_AI_CTX_PART_BIRD);
    if (!ctx) return (uint8_t *)0;
    if (acquire && !ctx->pose_attempted) {
        /* Once per worker lifetime, outside any Pool 0 lock. Fall back to the
         * original strip and decoder buffers when the heap has no room. */
        ctx->pose_attempted = 1u;
        size_t bytes = Z8_P18_CROP_BYTES + Z8_P18_DECODE_BYTES;
        uintptr_t raw = (uintptr_t)w_heap_alloc((uint32_t)bytes + 63u);
        if (!raw || raw > UINTPTR_MAX - 63u) return (uint8_t *)0;
        raw = (raw + 63u) & ~(uintptr_t)63u;
        if (raw >= FP_CACHED_RAM_START && raw < FP_CACHED_RAM_END) raw -= FP_CACHED_DELTA;
        /* Unlike DMA, the private heap may already have a cacheable
         * identity mapping. Check every page as well as the last byte.
         * Reject a change of mapping even if both aliases are cacheable. */
        if (raw < FP_RAM_START || raw > FP_RAM_END - bytes) return (uint8_t *)0;
        uintptr_t cpu = fp_resolve_cached_plane(raw, bytes);
        if (!cpu) cpu = raw;
        uintptr_t last = raw + bytes - 1u;
        for (uintptr_t p = raw; ; ) {
            uintptr_t q = cpu + (p - raw);
            if (FP_ROM_WS_TO_CPU(p) != q || !FP_ROM_WS_CACHEABLE(q)) return (uint8_t *)0;
            if (p == last) break;
            p = (p | (uintptr_t)4095u) + 1u;
            if (p > last) p = last;
        }
        ctx->pose_room = (uint8_t *)cpu;
    }
    return ctx->pose_room;
}

__attribute__((section(".core2_hd"), noinline))
void *z8_fp_pose_workspace(void *fallback, size_t len) {
    if (!fallback || len != Z8_P18_DECODE_BYTES) return (void *)0;
    uint8_t *base = z8_fp_pose_room(0);
    return base ? base + Z8_P18_CROP_BYTES : (void *)0;
}

__attribute__((section(".core2_hd"), noinline))
void z8_fp_pose_yield(void *user, uint32_t attempt, int odd) {
    (void)odd;
    /* Retry only after releasing the pool. Both retry slots need a
     * scheduling point if the producer is still updating the frame. */
    if (user && attempt < 2u) {
        ++((z8_pose18_serial_t *)user)->yields;
        /* Try a short yield first. Back off only if a second snapshot
         * collides. Never block while owning the image pool. */
        w_dly_tsk(attempt ? 3u : 1u);
    }
}

#endif

#endif
__attribute__((section(".core2_hd"), noinline))
uint8_t *z8_fp_bird_get_strip_scratch(void) {
    z8_fp_worker_ctx_t *ctx = fp_worker_ctx_get_ex(1, Z8_AI_CTX_PART_BIRD);
    return ctx ? (uint8_t *)ctx->a1a_ws : (uint8_t *)0;
}

/* out_uv: the chroma of the strip, or 0 for the luma alone.  Then no line of the chroma plane is brought in
 * and no chroma is written, which leaves less to do under the pool lock. */
__attribute__((section(".core2_hd"), noinline))
#ifdef Z8_WITH_POSE18
int z8_fp_copy_strip_traced(
    uint32_t  expect_tap_seq,
    int32_t   src_x0, int32_t src_y0, int32_t src_w, int32_t src_h,
    uint32_t  dst_w,  uint32_t dst_h,
    int32_t   strip_y0, int32_t strip_h,
    uint8_t  *out_y, uint8_t *out_uv,
    uint32_t *out_hold_us,
    z8_pose18_serial_t *diag
#else
int z8_fp_bird_copy_strip_nv12_hd(
    uint32_t  expect_tap_seq,
    int32_t   src_x0, int32_t src_y0, int32_t src_w, int32_t src_h,
    uint32_t  dst_w,  uint32_t dst_h,
    int32_t   strip_y0, int32_t strip_h,
    uint8_t  *out_y, uint8_t *out_uv,
    uint32_t *out_hold_us
#endif
) {
    if (out_hold_us) *out_hold_us = 0u;
    if (!out_y || src_w <= 0 || src_h <= 0 ||
        dst_w < 32u || dst_w > 640u || (dst_w & 1u) != 0u ||
        dst_h < 32u || dst_h > 480u || (dst_h & 1u) != 0u ||
        strip_h <= 0 || strip_h > 64 || (strip_h & 1) != 0 ||
        (dst_w * (uint32_t)strip_h) > 32768u) {
        return 0;
    }
    volatile z8_faceprio_state_t *st = w_fp_state();
    if (!st || st->magic != Z8_FACEPRIO_STATE_MAGIC) return 0;
    z8_l0_tap_slot_t tap;
#ifdef Z8_WITH_POSE18
    if (!fp_snapshot_l0_tap(&st->l0_tap, &tap) || tap.seq != expect_tap_seq) {
        if (diag) diag->seq_misses++;
        return 0;
    }
    if (!w_pool_lock_timed(Z8_FP_POOL_LOCK_WAIT_MS)) {
        if (diag) diag->lock_skips++;
#else
    if (!fp_snapshot_l0_tap(&st->l0_tap, &tap) || tap.seq != expect_tap_seq) return 0;
    if (!w_pool_lock_timed(Z8_FP_POOL_LOCK_WAIT_MS)) {
#endif
        st->reserved[Z8_FP_RES_LOCK_SKIPS]++;
        return 0;
    }
    uint64_t lock_t0 = w_now_us();
    int ok = 0;
    int32_t fw = (int32_t)tap.width, fh = (int32_t)tap.height;
    uint32_t y_stride = tap.y_stride, uv_stride = tap.uv_stride;
#ifdef Z8_WITH_POSE18
    int owned = w_pool_owns_source((uintptr_t)tap.y_raw);
    if (owned && st->l0_tap.seq == expect_tap_seq) {
#else
    if (w_pool_owns_source((uintptr_t)tap.y_raw) && st->l0_tap.seq == expect_tap_seq) {
#endif
        uintptr_t y_cpu  = fp_resolve_cached_plane((uintptr_t)tap.y_raw,  (size_t)fh * (size_t)y_stride);
        uintptr_t uv_cpu = out_uv ? fp_resolve_cached_plane((uintptr_t)tap.uv_raw, (size_t)(fh >> 1) * (size_t)uv_stride) : 0u;
        const uint8_t *ys = (const uint8_t *)(y_cpu ? y_cpu : (uintptr_t)tap.y_raw);
        const uint8_t *us = (const uint8_t *)(uv_cpu ? uv_cpu : (uintptr_t)tap.uv_raw);
        int32_t bar_y = 0;
        fp_l0_active_vert_geom(tap.width, tap.height, (uint32_t *)0, &bar_y);
        int32_t eff_y0 = src_y0 + bar_y;
        int32_t sx0 = fp_clamp_i32(src_x0, 0, fw - 2);
        int32_t sw  = fp_clamp_i32(src_w, 2, fw - sx0);
        int32_t dh_i = (int32_t)dst_h;
        if (y_cpu && (!out_uv || uv_cpu)) {
            int32_t prev_sy = -1, prev_suy = -1;
            for (int32_t y = 0; y < strip_h; ++y) {
                int32_t sy = fp_clamp_i32(eff_y0 + ((strip_y0 + y) * src_h) / dh_i, 0, fh - 1);
                if (sy != prev_sy) {
                    fp_dc_ivac_range_nb(y_cpu + (size_t)sy * (size_t)y_stride + (size_t)sx0, (size_t)sw);
                    prev_sy = sy;
                }
                if (out_uv && (y & 1) == 0) {
                    int32_t suy = sy >> 1;
                    if (suy != prev_suy) {
                        fp_dc_ivac_range_nb(uv_cpu + (size_t)suy * (size_t)uv_stride + (size_t)(sx0 & ~1),
                                            (size_t)((sw + 1) & ~1));
                        prev_suy = suy;
                    }
                }
            }
            w_dsb_sy();
        }
        uint32_t step_x_q16 = (((uint32_t)sw) << 16) / dst_w;
        uint32_t ustep = step_x_q16 * 2u;
        int32_t prev_sy = -1;
        for (int32_t y = 0; y < strip_h; ++y) {
            int32_t sy = fp_clamp_i32(eff_y0 + ((strip_y0 + y) * src_h) / dh_i, 0, fh - 1);
            uint8_t *drow = out_y + (size_t)y * (size_t)dst_w;
            if (y > 0 && sy == prev_sy) {
                fp_copy_row_wide(drow, out_y + (size_t)(y - 1) * (size_t)dst_w, dst_w);
            } else if (step_x_q16 == 0x10000u) {
                fp_copy_row_wide(drow, ys + (size_t)sy * (size_t)y_stride + (size_t)sx0, dst_w);
            } else {
                const uint8_t *srow = ys + (size_t)sy * (size_t)y_stride + (size_t)sx0;
                uint32_t acc = 0u, x = 0u;
                for (; x + 4u <= dst_w; x += 4u) {
                    drow[x]      = srow[acc >> 16]; acc += step_x_q16;
                    drow[x + 1u] = srow[acc >> 16]; acc += step_x_q16;
                    drow[x + 2u] = srow[acc >> 16]; acc += step_x_q16;
                    drow[x + 3u] = srow[acc >> 16]; acc += step_x_q16;
                }
                for (; x < dst_w; ++x, acc += step_x_q16) {
                    drow[x] = srow[acc >> 16];
                }
            }
            prev_sy = sy;
            if (out_uv && (y & 1) == 0) {
                const uint8_t *urow = us + (size_t)(sy >> 1) * (size_t)uv_stride;
                uint8_t *du = out_uv + (size_t)(y >> 1) * (size_t)dst_w;
                uint32_t uacc = 0u;
                for (uint32_t x = 0u; x < dst_w; x += 2u, uacc += ustep) {
                    int32_t ux = (sx0 + (int32_t)(uacc >> 16)) & ~1;
                    if (ux >= fw - 1) ux = (fw - 2) & ~1;
                    du[x]      = urow[ux];
                    du[x + 1u] = urow[ux + 1];
                }
            }
        }
        ok = (st->l0_tap.seq == expect_tap_seq) ? 1 : 0;
    }
    w_pool_unlock();
    uint64_t lock_t1 = w_now_us();
    uint32_t hold_us = (lock_t1 >= lock_t0) ? (uint32_t)(lock_t1 - lock_t0) : 0u;
    if (out_hold_us) *out_hold_us = hold_us;
    z8_fp_worker_ctx_t *ctx = fp_worker_ctx_get_ex(0, Z8_AI_CTX_PART_BIRD);
    if (ctx) fp_record_lock_hold(st, ctx, lock_t0, lock_t1, 0);
#ifdef Z8_WITH_POSE18
    if (diag && !ok) {
        if (!owned) diag->pool_misses++;
        else diag->changed++;
    }
    return ok;
}

__attribute__((section(".core2_hd"), noinline))
int z8_fp_bird_copy_strip_nv12_hd(
    uint32_t  expect_tap_seq,
    int32_t   src_x0, int32_t src_y0, int32_t src_w, int32_t src_h,
    uint32_t  dst_w,  uint32_t dst_h,
    int32_t   strip_y0, int32_t strip_h,
    uint8_t  *out_y, uint8_t *out_uv,
    uint32_t *out_hold_us
) {
    return z8_fp_copy_strip_traced(expect_tap_seq,
        src_x0, src_y0, src_w, src_h, dst_w, dst_h, strip_y0, strip_h,
        out_y, out_uv, out_hold_us, (z8_pose18_serial_t *)0);
#else
    return ok;
#endif
}
