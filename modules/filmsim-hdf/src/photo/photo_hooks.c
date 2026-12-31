/* SPDX-License-Identifier: GPL-3.0-only
 * Unified Photo Hook Callbacks for Nikon Z8 C 4.71 (NFSP-primary; HDA1 optional).
 *
 * Deterministic zero-conflict, zero-double-grading dispatch across 25 stock callsites:
 *   - 8-bit JPEG only (any raw_apply)           -> NFSP primary; busy waits (firmware) / HDA overflow (test)
 *   - 8-bit RAW + JPEG, raw_apply == OFF        -> NFSP primary; busy waits (firmware) / HDA overflow (test)
 *   - RAW only, raw_apply == OFF (& LUT off)    -> Both skip (0 B alloc, 0 overhead)
 *   - RAW only, raw_apply != OFF (or LUT on)    -> NFSP (.NEF Job 2 preview + err 85 single-retry)
 *   - 8-bit RAW + JPEG, raw_apply != OFF        -> NFSP (single-pass Job 1 .JPG + Job 2 .NEF)
 *   - 10-bit HEIF/HIF (metadata+0x2fc == 1)     -> NFSP HIF10 directly at resize entry
 *     (both HIF-only and RAW+HIF)
 *   - Auto Image Review (2 scaler hooks)        -> Bounded wait for a graded image, preempted by PLAY
 *
 * Freestanding C11, scalar-only (-mgeneral-regs-only), zero .data/.bss.
 */
#include "z8_native_filmsim_photo.h"
#include "z8_hdf_async.h"
#include "filmsim_runtime.h"
#include "z8_photo_perf_telem.h"
#include "z8_xgp_probe.h"
#include "z8_lut_life_probe.h"
#include "z8_play_diag.h"
#include <string.h>

#ifndef FILMSIM_PHOTO_TIMEOUT_US
#define FILMSIM_PHOTO_TIMEOUT_US UINT64_C(4000000)
#endif

#if FILMSIM_HDA_ENABLED
#define Z8_NP_SLOT_WAIT_MS 1500u
#define Z8_NP_SLOT_WAIT_US UINT64_C(1500000)
#else
/* Firmware is NFSP-only. Wait for a slot to drain instead of dropping effects;
 * the stock capture pipeline is throttled to the real processing rate. */
#define Z8_NP_SLOT_WAIT_MS 8000u
#define Z8_NP_SLOT_WAIT_US UINT64_C(8000000)
#endif

#define FN(a, t) ((t)(uintptr_t)UINT64_C(a))

#ifdef FILMSIM_HOST_TEST
extern uint64_t filmsim_host_jpeg_engine(uint64_t engine, void *params);
#define Z8_NP_CALL_JPEG_ENGINE(eng, p) filmsim_host_jpeg_engine((eng), (p))
__attribute__((weak)) struct z8_hdf_async_engine *filmsim_runtime_async_hdf(void) { return 0; }
__attribute__((weak)) int filmsim_runtime_still_lut_active(void) { return 0; }
__attribute__((weak)) uint64_t z8_nfsp_lut_waiter(struct z8_native_filmsim_photo *p, uint64_t withdraw)
{ (void)p; (void)withdraw; return 0; }
__attribute__((weak)) int z8_nfsp_begin_waiting(struct z8_native_filmsim_photo *p, uint64_t ctx,
                                                const Z8FilmSimConfig *cfg, uint32_t seq, uint64_t ticket)
{ (void)ticket; return z8_nfsp_begin(p, ctx, cfg, seq); }
__attribute__((weak)) int filmsim_runtime_query_grain_exif(uint8_t *intensity_out, uint8_t *size_out)
{ (void)intensity_out; (void)size_out; return 0; }
__attribute__((weak)) uint64_t filmsim_host_wait64(uint64_t o, uint32_t ev, uint64_t out, uint32_t to)
{ (void)o; (void)ev; (void)out; (void)to; return 1u; }
__attribute__((weak)) uint64_t filmsim_host_wait54(uint64_t o, uint32_t ev, uint64_t out, uint32_t to)
{ (void)o; (void)ev; (void)out; (void)to; return 1u; }
__attribute__((weak)) uint64_t filmsim_host_thumb_resize(uint64_t params)
{ (void)params; return 1u; }
__attribute__((weak)) uint64_t filmsim_host_review_scaler(void *params)
{ (void)params; return 1u; }
__attribute__((weak)) void filmsim_host_hevc_start(void *params, uint64_t cb)
{ (void)params; (void)cb; }
__attribute__((weak)) void filmsim_host_hevc_finish(void *params)
{ (void)params; }
__attribute__((weak)) uint64_t filmsim_host_hevc_sync(void *params)
{ (void)params; return 1u; }
__attribute__((weak)) void z8_hdf_async_diag_route(
    Z8HdfAsyncEngine *eng, const struct z8_native_filmsim_photo *s0,
    const struct z8_native_filmsim_photo *s1, uint32_t shot_seq,
    uint32_t flags, uint32_t wait_us)
{
    (void)eng; (void)s0; (void)s1; (void)shot_seq; (void)flags; (void)wait_us;
}
static inline void z8_np_sleep_1ms(struct z8_native_filmsim_photo *p)
{
    if (p && p->ops.yield) {
        p->ops.yield(p->ops.context);
    }
}
#define Z8_NP_CALL_WAIT64(o, ev, out, to) filmsim_host_wait64((o), (ev), (out), (to))
#define Z8_NP_CALL_WAIT54(o, ev, out, to) filmsim_host_wait54((o), (ev), (out), (to))
#define Z8_NP_CALL_THUMB_RESIZE(params)   filmsim_host_thumb_resize((params))
#define Z8_NP_CALL_REVIEW_SCALER(params)  filmsim_host_review_scaler((params))
#define Z8_NP_CALL_HEVC_START(p, cb)      filmsim_host_hevc_start((p), (cb))
#define Z8_NP_CALL_HEVC_FINISH(p)         filmsim_host_hevc_finish((p))
#define Z8_NP_CALL_HEVC_SYNC(p)           filmsim_host_hevc_sync((p))
#define Z8_NP_SLEEP_1MS(p)                z8_np_sleep_1ms((p))
#else
#define Z8_NP_CALL_JPEG_ENGINE(eng, p) \
    FN(0x40e82090, uint64_t (*)(uint64_t, void *))((eng), (p))
#define Z8_NP_CALL_WAIT64(o, ev, out, to) \
    FN(0x40d2bd64, uint64_t (*)(uint64_t, uint32_t, uint64_t, uint32_t))((o), (ev), (out), (to))
#define Z8_NP_CALL_WAIT54(o, ev, out, to) \
    FN(0x40d2be54, uint64_t (*)(uint64_t, uint32_t, uint64_t, uint32_t))((o), (ev), (out), (to))
#define Z8_NP_CALL_THUMB_RESIZE(params) \
    FN(0x40e85c54, uint64_t (*)(uint64_t))((params))
#define Z8_NP_CALL_REVIEW_SCALER(params) \
    FN(0x40e85c54, uint64_t (*)(void *))((params))
#define Z8_NP_CALL_HEVC_START(p, cb) \
    FN(0x40e81dcc, void (*)(void *, uint64_t))((p), (cb))
#define Z8_NP_CALL_HEVC_FINISH(p) \
    FN(0x40e81d78, void (*)(void *))((p))
#define Z8_NP_CALL_HEVC_SYNC(p) \
    FN(0x40e81b60, uint64_t (*)(void *))((p))
#define Z8_NP_SLEEP_1MS(p) \
    ((void)(p), (void)FN(0x40187b00, int (*)(uint32_t))(1))
#endif

#if defined(__aarch64__) && defined(__ELF__) && !defined(FILMSIM_HOST_TEST) && !defined(V71R7_HOST_TEST)
#define Z8_NP_COLD_SECT __attribute__((section(".r463_ext")))
#define Z8_NP_LOG_SECT  __attribute__((section(".face_ux_font.photo_log"), noinline, minsize))
#else
#define Z8_NP_COLD_SECT
#define Z8_NP_LOG_SECT
#endif

extern uint64_t z8_np_original_resize(uint64_t);
extern uint64_t z8_np_original_thumbnail(uint64_t);
extern uint64_t z8_np_original_cleanup(uint64_t);
extern uint64_t z8_np_original_review_func(uint64_t);
extern void live_exposure_confirm_notify(void);

Z8_NP_COLD_SECT
static int z8_np_probe_meta(const struct z8_native_filmsim_photo *s0,
                            const Z8HdfAsyncEngine *eng,
                            uint64_t ctx, uint32_t *quality_out,
                            uint32_t *container_out)
{
    z8_photo_read_fn rd = 0;
    void *rd_ctx = 0;
    if (eng && eng->ops.read_ram) {
        rd = eng->ops.read_ram;
        rd_ctx = eng->ops.ctx;
    } else if (s0 && s0->ops.read) {
        rd = s0->ops.read;
        rd_ctx = s0->ops.context;
    }
    if (!rd || !ctx || !quality_out || !container_out) {
        return 0;
    }
    uint64_t outer = 0u, metadata = 0u;
    uint32_t q = 0u, cont = 0u;
    if (!rd(rd_ctx, ctx + 0x18u, &outer, 8u) || !outer ||
        !rd(rd_ctx, outer + 0x790u, &metadata, 8u) || !metadata ||
        !rd(rd_ctx, metadata + 0x294u, &q, 4u) ||
        !rd(rd_ctx, metadata + 0x2fcu, &cont, 4u)) {
        return 0;
    }
    *quality_out = q;
    *container_out = cont;
    return 1;
}

Z8_NP_COLD_SECT
static int z8_np_slot_self_draining(const struct z8_native_filmsim_photo *p)
{
    if (!p) {
        return 0;
    }
    uint32_t ph = __atomic_load_n(&p->phase, __ATOMIC_ACQUIRE);
    /* Firmware is NFSP-only and must not drop burst frames just because both
     * slots are still in flight. CLAIM/COLLECT/PREPARE advance on the capture
     * or thumbnail task; waiting throttles C20 instead of bypassing the LUT.
     * QUARANTINE is never waitable; IDLE is handled by z8_np_available(). */
    return ph == Z8_NFSP_CLAIM || ph == Z8_NFSP_COLLECT || ph == Z8_NFSP_PREPARE ||
           ph == Z8_NFSP_PENDING || ph == Z8_NFSP_COPY ||
           ph == Z8_NFSP_PROCESS || ph == Z8_NFSP_READY ||
           ph == Z8_NFSP_BYPASS  || ph == Z8_NFSP_RETIRING || ph == Z8_NFSP_HANDOFF;
}

static inline int z8_np_available(const struct z8_native_filmsim_photo *p, uint64_t ticket)
{
    if (!p) return 0;
    uint32_t ph = __atomic_load_n(&p->phase, __ATOMIC_ACQUIRE);
    return ph == Z8_NFSP_IDLE || (ticket && ph == Z8_NFSP_HANDOFF &&
        __atomic_load_n(&p->generation, __ATOMIC_ACQUIRE) == ticket);
}

static inline int z8_np_slot_processing(const struct z8_native_filmsim_photo *p,
                                        uint64_t outer)
{
    if (!p) return 0;
    uint32_t ph = __atomic_load_n(&p->phase, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&p->outer, __ATOMIC_ACQUIRE) == outer &&
           (ph == Z8_NFSP_PENDING || ph == Z8_NFSP_COPY || ph == Z8_NFSP_PROCESS);
}

static inline void z8_np_load_slots(struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT])
{
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        slots[i] = filmsim_runtime_photo_slot(i);
    }
}

#if defined(__aarch64__) && defined(__ELF__) && !defined(FILMSIM_HOST_TEST)
__attribute__((section(".reserve_slot_a.lut_wait"),noinline,minsize))
#endif
static int z8_np_begin_nfsp(struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT],
                            uint64_t ctx, const Z8FilmSimConfig *cfg, uint32_t seq,
                            int allow_hda_overflow, int no_wait_when_busy,
                            int allow_lut_handoff, int combo)
{
    struct z8_native_filmsim_photo *chosen = 0;
    int begun = 0;
    int any_tried = 0;
    uint64_t waiting[Z8_NFSP_SLOT_COUNT] = {0};
    uint64_t t0 = filmsim_runtime_time_us();
    volatile Z8LutLifeProbe *lp = z8_lut_life_probe_telem();
    uint32_t phases = 0u;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        uint32_t q = slots[i]
                         ? __atomic_load_n(&slots[i]->phase, __ATOMIC_ACQUIRE)
                         : 0xFFu;
        phases |= (q & 0xFFu) << (i * 8u);
    }
    if (Z8_NFSP_SLOT_COUNT < 4u) {
        phases |= 0xFFu << (Z8_NFSP_SLOT_COUNT * 8u);
    }
    uint32_t skip_why = 0u; /* 1=no waitable slot, 2=timeout, 3=claim rejected */
    __atomic_store_n(&lp->nfsp_last_begin_phases, phases, __ATOMIC_RELAXED);
    z8_play_diag_slot_begin((struct z8_native_filmsim_photo **)slots,
                            seq, phases,
                            (allow_lut_handoff ? 1u : 0u) | (combo ? 2u : 0u));
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *route_eng = filmsim_runtime_async_hdf();
    uint32_t route_flags =
        (allow_hda_overflow ? Z8_HDA_ROUTE_F_HDA_OK : 0u) |
        (allow_lut_handoff ? Z8_HDA_ROUTE_F_PURE_LUT : 0u) |
        (combo ? Z8_HDA_ROUTE_F_COMBO : 0u);
#endif
    /* Bounded wait for an NFSP slot. Firmware waits long enough to process every
     * burst frame (C20 throttles); test/HDA builds keep 1.5s. Any in-flight slot
     * is waitable; QUARANTINE is the only state that never drains. */
    for (unsigned wait_i = 0u; wait_i <= Z8_NP_SLOT_WAIT_MS; ++wait_i) {
        for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
            if (z8_np_available(slots[i], waiting[i])) {
                begun = z8_nfsp_begin_waiting(slots[i], ctx, cfg, seq, waiting[i]);
                if (begun) {
                    chosen = slots[i];
                    break;
                }
                /* A failed claim on a slot that is still IDLE/HANDOFF is persistent
                 * (invalid config/ops); a phase change is a normal multi-thread race
                 * and must keep waiting instead of dropping the frame. */
                if (z8_np_available(slots[i], waiting[i])) {
                    any_tried = 1;
                }
            }
        }
        if (chosen) {
            break;
        }
        if (any_tried) {
            skip_why = 3u;
            break;
        }
        /* PLAY can delay cleanup after all seven JPEG calls have
         * returned. Only the older, fully acknowledged slot may go. */
        if (!(wait_i & 15u)) {
            int retired = 0;
            for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
                if (z8_nfsp_retire_encoded(slots[i], seq)) {
                    retired = 1;
                    break;
                }
            }
            if (retired) {
                continue;
            }
        }
        /* JPEG/RAW+JPEG overflow must not park the capture hook for 1.5 s.
         * With HDA removed this frame simply falls back to the stock write. */
        if (allow_hda_overflow || no_wait_when_busy) {
            skip_why = 1u;
            break;
        }
        if (wait_i >= Z8_NP_SLOT_WAIT_MS) {
            skip_why = 2u;
            break;
        }
        int any_waitable = 0;
        for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
            if (z8_np_slot_self_draining(slots[i])) {
                any_waitable = 1;
                break;
            }
        }
        if (!any_waitable) {
            skip_why = 1u;
            break;
        }
        Z8FilmSimConfig check;
        if (!filmsim_runtime_photo_config(&check, 0)) {
            skip_why = 3u;
            break;
        }
        uint64_t now = filmsim_runtime_time_us();
        if (t0 && now >= t0 && (now - t0) >= Z8_NP_SLOT_WAIT_US) {
            skip_why = 2u;
            break;
        }
        if (allow_lut_handoff) {
            for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
                if (!waiting[i]) {
                    waiting[i] = z8_nfsp_lut_waiter(slots[i], 0);
                }
            }
        }
        Z8_NP_SLEEP_1MS(slots[0]);
    }
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (waiting[i] && chosen != slots[i]) {
            (void)z8_nfsp_lut_waiter(slots[i], waiting[i]);
        }
    }
    uint64_t t_end = filmsim_runtime_time_us();
    uint32_t wait_us = 0u;
    if (t0 && t_end >= t0) {
        volatile Z8PhotoPerfTelem *fpt = z8_photo_perf_telem();
        wait_us = z8_fpt_clamp_us(t_end - t0);
        z8_fpt_set(&fpt->nfsp_last_wait_begin_us, wait_us);
        z8_fpt_max(&fpt->nfsp_max_wait_begin_us, wait_us);
    }
    z8_play_diag_slot_end((struct z8_native_filmsim_photo **)slots,
                          chosen, wait_us, skip_why);
    if (begun && chosen) {
        Z8FilmSimConfig check;
        if (!filmsim_runtime_photo_config(&check, 0)) {
            z8_nfsp_cancel(chosen);
            z8_fpt_inc(&z8_xgp_probe_telem()->fix_route_cancel);
#if FILMSIM_HDA_ENABLED
            z8_hdf_async_diag_route(route_eng, slots[0], slots[1], seq,
                                    route_flags | Z8_HDA_ROUTE_F_CANCEL,
                                    wait_us);
#endif
            return -1;
        }
#if FILMSIM_HDA_ENABLED
        z8_hdf_async_diag_route(route_eng, slots[0], slots[1], seq,
                                route_flags | Z8_HDA_ROUTE_F_NFSP,
                                wait_us);
#endif
        return 1;
    }
    if (!allow_hda_overflow) {
        if (!any_tried && slots[0]) {
            __atomic_fetch_add(&slots[0]->photos_bypassed, 1u, __ATOMIC_RELAXED);
        }
        if (skip_why == 2u) {
            z8_lut_life_inc(&lp->nfsp_skip_timeout);
        } else if (skip_why == 3u) {
            z8_lut_life_inc(&lp->nfsp_skip_begin);
        } else {
            z8_lut_life_inc(&lp->nfsp_skip_no_slot);
        }
        uint32_t skip_phases = 0u;
        for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
            uint32_t q = slots[i] ? __atomic_load_n(&slots[i]->phase, __ATOMIC_ACQUIRE) : 0xFFu;
            skip_phases |= (q & 0xFFu) << (i * 8u);
        }
        if (Z8_NFSP_SLOT_COUNT < 4u) {
            skip_phases |= 0xFFu << (Z8_NFSP_SLOT_COUNT * 8u);
        }
        __atomic_store_n(&lp->nfsp_last_skip_phases, skip_phases, __ATOMIC_RELAXED);
    }
#if FILMSIM_HDA_ENABLED
    z8_hdf_async_diag_route(route_eng, slots[0], slots[1], seq, route_flags, wait_us);
#endif
    return 0;
}

Z8_NP_COLD_SECT
static void z8_np_wait_nfsp(struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT],
                            struct z8_native_filmsim_photo *p,
                            uint64_t g, uint64_t start_us)
{
    uint32_t diag_seq = p ? __atomic_load_n(&p->shot_seq, __ATOMIC_ACQUIRE) : 0u;
    uint32_t diag_phase = p ? __atomic_load_n(&p->phase, __ATOMIC_ACQUIRE) : 0xFFu;
    z8_play_diag_photo(Z8_PDG_PHOTO_THUMB_WAIT_ENTER, diag_seq, diag_phase,
                       z8_play_diag_phases8((struct z8_native_filmsim_photo **)slots));
    while (!z8_nfsp_poll_generation(p, g)) {
        uint64_t elapsed = filmsim_runtime_time_us() - start_us;
        if (__atomic_load_n(&p->phase, __ATOMIC_ACQUIRE) == Z8_NFSP_PENDING) {
            int blocked = 0;
            if (elapsed >= UINT64_C(1200000)) {
                for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
                    if (slots[i] && slots[i] != p &&
                        __atomic_load_n(&slots[i]->phase, __ATOMIC_ACQUIRE) == Z8_NFSP_READY) {
                        blocked = 1;
                        break;
                    }
                }
            }
            uint32_t play = filmsim_play_sequence();
            if (blocked && z8_nfsp_yield_pending_hdf(p, g, play, blocked)) {
                break;
            }
        }
        if (elapsed >= FILMSIM_PHOTO_TIMEOUT_US) {
            z8_nfsp_timeout_generation(p, g);
        }
        Z8_NP_SLEEP_1MS(p);
    }
    uint64_t t_end = filmsim_runtime_time_us();
    if (start_us && t_end >= start_us) {
        volatile Z8PhotoPerfTelem *fpt = z8_photo_perf_telem();
        uint32_t wait_us = z8_fpt_clamp_us(t_end - start_us);
        z8_fpt_set(&fpt->nfsp_last_thumb_wait_us, wait_us);
        z8_fpt_max(&fpt->nfsp_max_thumb_wait_us, wait_us);
        z8_fpt_touch(fpt);
        z8_fpt_log_arm(fpt, (uint32_t)t_end, 150000u);
    }
    uint32_t diag_wait_us = (start_us && t_end >= start_us)
                                ? z8_fpt_clamp_us(t_end - start_us)
                                : 0u;
    z8_play_diag_photo(Z8_PDG_PHOTO_THUMB_WAIT_EXIT, diag_seq, diag_wait_us,
                       z8_play_diag_phases8((struct z8_native_filmsim_photo **)slots));
}

uint64_t z8_np_hook_resize(uint64_t ctx)
{
    live_exposure_confirm_notify();
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
#else
    Z8HdfAsyncEngine *eng = 0;
#endif
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
    struct z8_native_filmsim_photo *s0 = slots[0];
    Z8FilmSimConfig cfg = {0};
    uint32_t seq = 0u;
    int active = filmsim_runtime_photo_config(&cfg, &seq);
    int want_lut = filmsim_runtime_still_lut_active();
    int want_hdf = active && z8_filmsim_cfg_needs_hdf(&cfg);
    int want_grain = active && z8_filmsim_cfg_needs_grain(&cfg);

    uint32_t quality = 3u, container = 0u;
    int m_ok = z8_np_probe_meta(s0, eng, ctx, &quality, &container);
    uint32_t resize_flags = (active ? 1u : 0u) |
                            (want_lut ? 2u : 0u) |
                            (want_hdf ? 4u : 0u) |
                            (want_grain ? 8u : 0u) |
                            (m_ok ? 16u : 0u) |
                            ((quality & 3u) << 20) |
                            ((container & 3u) << 24);
    volatile Z8PlayDiag *resize_diag = z8_play_diag_telem();
    if (resize_diag) {
        (void)z8_play_diag_inc(&resize_diag->photo_resize);
    }
    z8_play_diag_photo(Z8_PDG_PHOTO_RESIZE_ENTER, seq, resize_flags,
                       z8_play_diag_state4((struct z8_native_filmsim_photo **)slots));

    if (!active && !want_lut) {
#if FILMSIM_HDA_ENABLED
        if (eng) {
            if (m_ok && (container == 1u || quality == 1u)) {
                z8_hdf_async_release_if_dormant(eng);
            } else {
                z8_hdf_async_on_resize(eng, ctx, 0, seq, 0, 0, 0);
            }
        } else if (s0) {
            __atomic_fetch_add(&s0->photos_bypassed, 1u, __ATOMIC_RELAXED);
        }
#else
        if (s0) {
            __atomic_fetch_add(&s0->photos_bypassed, 1u, __ATOMIC_RELAXED);
        }
#endif
        uint64_t result = z8_np_original_resize(ctx);
        z8_play_diag_photo(Z8_PDG_PHOTO_RESIZE_EXIT, seq, 1u,
                           z8_play_diag_state4((struct z8_native_filmsim_photo **)slots));
        return result;
    }
    filmsim_runtime_note_photo_activity();

    /* NFSP-Primary + HDA1-Overflow routing:
     *   - container == 1 (HIF10) or quality == 1 (RAW-only) or (quality == 0 && raw_apply != OFF)
     *       -> NFSP only (HDA1 cannot grade HIF10 or .NEF previews).
     *   - 8-bit JPEG-only (quality == 3) or RAW+JPEG (quality == 0 && raw_apply == OFF)
     *       -> NFSP primary (one-pass stock HW JPEG to Slot A+B; a pure LUT can also
     *          supply the NEF preview without modifying the RAW mosaic),
     *          overflowing cleanly to async HDA1 ONLY if NFSP cannot acquire a slot! */
    int meta_nfsp_only = m_ok && (container == 1u || quality == 1u ||
                                  (quality == 0u && cfg.raw_apply != Z8_RAW_APPLY_OFF));
    int nfsp_only = (!eng) || meta_nfsp_only;
    int can_hda_overflow = (!nfsp_only && eng != 0);
#if FILMSIM_HDA_ENABLED
    int no_wait_when_busy = 0;
#else
    int no_wait_when_busy = 0;
#endif
    volatile Z8PhotoPerfTelem *fpt = z8_photo_perf_telem();

#if FILMSIM_HDA_ENABLED
    if (eng) {
        /* Free dormant HDA1 slabs whenever NFSP is primary so Playback retains full headroom. */
        z8_hdf_async_release_if_dormant(eng);
    }
#endif
    if (m_ok && quality == 1u && container != 1u && !want_lut) {
        int raw_hdf = (cfg.raw_apply >= Z8_RAW_APPLY_HDF_ONLY) && want_hdf;
        int raw_grain = (cfg.raw_apply == Z8_RAW_APPLY_HDF_GRAIN) && want_grain;
        if (!raw_hdf && !raw_grain) {
            /* RAW-only with raw_apply OFF (or HDF-only when only Grain active): 0 B alloc! */
            if (s0) {
                __atomic_fetch_add(&s0->photos_bypassed, 1u, __ATOMIC_RELAXED);
            }
            uint64_t result = z8_np_original_resize(ctx);
            filmsim_runtime_note_photo_activity();
            z8_play_diag_photo(Z8_PDG_PHOTO_RESIZE_EXIT, seq, 2u,
                               z8_play_diag_state4((struct z8_native_filmsim_photo **)slots));
            return result;
        }
    }

    int pure_lut = m_ok && active && want_lut && !want_hdf && !want_grain &&
                   container == 0u && (quality == 0u || quality == 3u) &&
                   cfg.raw_apply == Z8_RAW_APPLY_OFF;
    int combo = m_ok && quality == 0u && container == 0u && want_lut &&
                want_hdf && want_grain && cfg.raw_apply == Z8_RAW_APPLY_OFF;
#if FILMSIM_HDA_ENABLED
    int hda_busy = can_hda_overflow && eng && z8_hdf_async_worker_active(eng) &&
                   __atomic_load_n(&eng->defer_count, __ATOMIC_ACQUIRE) != 0u;
#else
    int hda_busy = 0;
#endif
    int begun = (!hda_busy && slots[0])
                    ? z8_np_begin_nfsp(slots, ctx, &cfg, seq,
                                       can_hda_overflow, no_wait_when_busy,
                                       pure_lut, combo)
                    : 0;
    if (begun > 0) {
        if (!nfsp_only && m_ok && quality == 0u) {
            z8_fpt_inc(&fpt->route_nfsp_rawjpg_off);
        } else if (!nfsp_only) {
            z8_fpt_inc(&fpt->route_nfsp_jpg_only);
        } else {
            z8_fpt_inc(&fpt->route_nfsp_other);
        }
        z8_fpt_touch(fpt);
    }
#if FILMSIM_HDA_ENABLED
    else if (!begun && can_hda_overflow) {
        z8_fpt_inc(&fpt->route_hda_overflow);
        z8_fpt_touch(fpt);
        z8_hdf_async_on_resize_deferred(eng, ctx, &cfg, seq, want_lut, want_hdf, want_grain);
    }
#endif
    uint64_t result = z8_np_original_resize(ctx);
    uint32_t route = (begun > 0 ? 3u : (begun < 0 ? 5u : 4u)) |
                     (pure_lut ? (1u << 8) : 0u) |
                     (combo ? (1u << 9) : 0u) |
                     (can_hda_overflow ? (1u << 10) : 0u) |
                     (hda_busy ? (1u << 11) : 0u);
    z8_play_diag_photo(Z8_PDG_PHOTO_RESIZE_EXIT, seq, route,
                       z8_play_diag_state4((struct z8_native_filmsim_photo **)slots));
    filmsim_runtime_note_photo_activity();
    return result;
}

uint64_t z8_np_hook_thumbnail(uint64_t ctx)
{
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
    struct z8_native_filmsim_photo *p = 0;
    uint64_t g = 0u;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (slots[i]) {
            g = z8_nfsp_context_generation(slots[i], ctx);
            if (g) {
                p = slots[i];
                break;
            }
        }
    }
    if (p && g) {
        filmsim_runtime_note_photo_activity();
    }
    uint64_t result = z8_np_original_thumbnail(ctx);
    if (result) {
        if (p && g) {
            filmsim_runtime_note_photo_activity();
        }
        return result;
    }
    if (p && g) {
        uint64_t start_us = filmsim_runtime_time_us();
        if (z8_nfsp_prepare_generation(p, ctx, g, start_us, FILMSIM_PHOTO_TIMEOUT_US)) {
            z8_np_wait_nfsp(slots, p, g, start_us);
        }
        filmsim_runtime_note_photo_activity();
        return result;
    }
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
    if (eng) {
        /* Strictly non-blocking NV16 snapshot enqueue for 8-bit JPEG / RAW+JPEG (raw_apply==0). */
        (void)z8_hdf_async_on_thumbnail(eng, ctx);
    }
#endif
    return result;
}

uint64_t z8_np_hook_cleanup(uint64_t outer)
{
    filmsim_runtime_note_photo_activity();
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
    uint32_t outer32 = (uint32_t)outer;
    z8_play_diag_photo(Z8_PDG_PHOTO_CLEANUP_ENTER, outer32,
                       z8_play_diag_state4((struct z8_native_filmsim_photo **)slots),
                       0xFFu);
    struct z8_native_filmsim_photo *p = 0;
    uint64_t g = 0u;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (slots[i] && slots[i]->outer == outer) {
            g = z8_nfsp_cleanup_begin(slots[i], outer);
            if (g) {
                p = slots[i];
                break;
            }
        }
    }
    if (!g) {
        for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
            g = z8_nfsp_cleanup_begin(slots[i], outer);
            if (g) {
                p = slots[i];
                break;
            }
        }
    }
    uint64_t cleanup_t0 = filmsim_runtime_time_us();
    int cleanup_cancelled = 0;
    while (p && !z8_nfsp_cleanup_poll(p, g)) {
        uint64_t now = filmsim_runtime_time_us();
        if (cleanup_t0 && now >= cleanup_t0 && now - cleanup_t0 >= UINT64_C(5000000) &&
            __atomic_load_n(&p->generation, __ATOMIC_ACQUIRE) == g) {
            z8_nfsp_cancel(p);
            cleanup_cancelled = 1;
            z8_fpt_inc(&z8_xgp_probe_telem()->fix_cleanup_cancel);
        }
        Z8_NP_SLEEP_1MS(p);
    }
    uint64_t cleanup_t1 = filmsim_runtime_time_us();
    uint32_t cleanup_us = z8_fpt_clamp_us(cleanup_t1 >= cleanup_t0 ? cleanup_t1 - cleanup_t0 : 0u);
    volatile Z8XgpProbe *xgp_cleanup = z8_xgp_probe_telem();
    __atomic_store_n(&xgp_cleanup->cleanup_wait_us, cleanup_us, __ATOMIC_RELAXED);
    if (cleanup_us >= 2000u) {
        z8_xgp_event(xgp_cleanup, Z8_XGP_EVT_CLEANUP_WAIT);
        z8_fpt_log_arm(z8_photo_perf_telem(), (uint32_t)cleanup_t1, 0u);
    }
    unsigned matched_idx = 0xFFu;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (slots[i] == p) {
            matched_idx = i;
            break;
        }
    }
    volatile Z8PlayDiag *pd = z8_play_diag_telem();
    if (pd) {
        (void)z8_play_diag_inc(&pd->photo_cleanup);
    }
    z8_play_diag_photo(Z8_PDG_PHOTO_CLEANUP_EXIT, outer32,
                       cleanup_us | (cleanup_cancelled ? (1u << 31) : 0u),
                       (matched_idx & 0xFFu) |
                           ((z8_play_diag_state4((struct z8_native_filmsim_photo **)slots) &
                             0xFFFFFFu) << 8));
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
    if (eng) {
        /* Strictly non-blocking HDA1 cleanup notification (no-op if shot belonged to NFSP). */
        z8_hdf_async_on_cleanup(eng, outer);
    }
#endif
    uint64_t result = z8_np_original_cleanup(outer);
    if (p) {
        z8_nfsp_cleanup_end(p, g);
    }
    filmsim_runtime_note_photo_activity();
    return result;
}

uint64_t z8_np_hook_wait64(uint64_t event_obj, uint32_t event, uint64_t output,
                           uint32_t timeout, uint64_t outer)
{
    uint64_t result = Z8_NP_CALL_WAIT64(event_obj, event, output, timeout);
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        z8_nfsp_wait_return(filmsim_runtime_photo_slot(i), outer, event, result);
    }
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
    if (eng) {
        z8_hdf_async_on_wait(eng, outer, event, result);
    }
#endif
    return result;
}

uint64_t z8_np_hook_wait54(uint64_t event_obj, uint32_t event, uint64_t output,
                           uint32_t timeout, uint64_t outer)
{
    uint64_t result = Z8_NP_CALL_WAIT54(event_obj, event, output, timeout);
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        z8_nfsp_wait_return(filmsim_runtime_photo_slot(i), outer, event, result);
    }
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
    if (eng) {
        z8_hdf_async_on_wait(eng, outer, event, result);
    }
#endif
    return result;
}

uint64_t z8_np_hook_thumbnail_resize(uint64_t params, uint64_t outer)
{
    uint64_t result = Z8_NP_CALL_THUMB_RESIZE(params);
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        z8_nfsp_thumbnail_return(filmsim_runtime_photo_slot(i), outer, result);
    }
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
    if (eng) {
        z8_hdf_async_on_thumbnail_resize(eng, outer, result);
    }
#endif
    return result;
}

uint64_t z8_np_hook_engine_ex(uint64_t engine, void *params, uint64_t outer,
                              uint32_t engine_slot)
{
    filmsim_runtime_note_photo_activity();
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
    struct z8_native_filmsim_photo *owner = 0;
    _Alignas(16) uint8_t local[0x50], descriptor[0x28];
    int swapped = 0;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (slots[i] &&
            z8_nfsp_engine_begin_ex(slots[i], outer, params, local, descriptor, engine_slot)) {
            swapped = 1;
            owner = slots[i];
            break;
        }
    }
    if (!swapped) {
        struct z8_native_filmsim_photo *waitp = 0;
        for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
            if (z8_np_slot_processing(slots[i], outer)) {
                waitp = slots[i];
                break;
            }
        }
        if (waitp) {
            uint64_t t0 = filmsim_runtime_time_us();
            uint64_t t_probe = t0;
            for (;;) {
                uint32_t ph = __atomic_load_n(&waitp->phase, __ATOMIC_ACQUIRE);
                if (ph != Z8_NFSP_PENDING && ph != Z8_NFSP_COPY &&
                    ph != Z8_NFSP_PROCESS) {
                    break;
                }
                if (__atomic_load_n(&waitp->cancel, __ATOMIC_ACQUIRE) ||
                    __atomic_load_n(&waitp->retire, __ATOMIC_ACQUIRE)) {
                    break;
                }
                uint64_t now = filmsim_runtime_time_us();
                if (t0 && now >= t0 && now - t0 >= UINT64_C(1500000)) {
                    break;
                }
                Z8_NP_SLEEP_1MS(waitp);
            }
            if (t_probe) {
                uint64_t t1 = filmsim_runtime_time_us();
                if (t1 >= t_probe) {
                    volatile Z8LutLifeProbe *lp = z8_lut_life_probe_telem();
                    z8_lut_life_inc(&lp->nfsp_engine_waits);
                    __atomic_store_n(&lp->nfsp_engine_wait_us,
                                     z8_fpt_clamp_us(t1 - t_probe), __ATOMIC_RELAXED);
                }
            }
            for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
                if (slots[i] &&
                    z8_nfsp_engine_begin_ex(slots[i], outer, params, local, descriptor, engine_slot)) {
                    swapped = 1;
                    owner = slots[i];
                    break;
                }
            }
        }
    }

#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = (!swapped) ? filmsim_runtime_async_hdf() : 0;
    _Alignas(16) uint8_t pre_params[0x50];
    int want_hda_cap = (eng != 0 && params != 0 && engine_slot != Z8_NFSP_SLOT_NEF_PREVIEW);
    if (want_hda_cap) {
        memcpy(pre_params, params, sizeof(pre_params));
    }
#endif

    int job2_retry_guard = (swapped && owner && engine_slot == Z8_NFSP_SLOT_NEF_PREVIEW);
    uint8_t *out_desc = 0;
    void *rc_ptr = 0;
    void *res_ptr = 0;
    uint8_t saved_res[0x60];
    uint8_t saved_rc[0x20];
    uint32_t saved_out_sz = 0u;
    if (job2_retry_guard) {
        memcpy(&out_desc, (const uint8_t *)params + 0x10u, sizeof(out_desc));
        memcpy(&rc_ptr,   (const uint8_t *)params + 0x40u, sizeof(rc_ptr));
        memcpy(&res_ptr,  (const uint8_t *)params + 0x48u, sizeof(res_ptr));
        if (res_ptr) {
            memcpy(saved_res, res_ptr, sizeof(saved_res));
        }
        if (rc_ptr) {
            memcpy(saved_rc, rc_ptr, sizeof(saved_rc));
        }
        if (out_desc) {
            memcpy(&saved_out_sz, out_desc + 0x10u, sizeof(saved_out_sz));
        }
    }
    uint64_t result = Z8_NP_CALL_JPEG_ENGINE(engine, swapped ? local : params);
    if (swapped && owner) {
        if (result != 1u && job2_retry_guard) {
            /* EXPEED 7 engine 15e2 Job 2 (fixed 7.04 MiB Basic NEF preview) hit err 85
             * output overflow on a worst-case grained scene: restore caller buffers and
             * retry once with the pristine stock un-grained source params (0% shot fail). */
            if (res_ptr) {
                memcpy(res_ptr, saved_res, sizeof(saved_res));
            }
            if (rc_ptr) {
                memcpy(rc_ptr, saved_rc, sizeof(saved_rc));
            }
            if (out_desc) {
                memcpy(out_desc + 0x10u, &saved_out_sz, sizeof(saved_out_sz));
            }
            result = Z8_NP_CALL_JPEG_ENGINE(engine, params);
            __atomic_fetch_add(&owner->job2_grain_bypasses, 1u, __ATOMIC_RELAXED);
        } else {
            memcpy((uint8_t *)params + 0x20u, local + 0x20u, 0x28u);
        }
        if (engine_slot == Z8_NFSP_SLOT_NEF_PREVIEW) {
            /* Job 2 has returned (or was retried with stock params); the
             * private plane is no longer referenced by the NEF preview. */
            __atomic_fetch_or(&owner->job2_grain_bypasses, Z8_NFSP_JOB2_DONE_BIT,
                              __ATOMIC_RELEASE);
        }
        z8_nfsp_engine_end(owner, result);
    }
    filmsim_runtime_note_photo_activity();
#if FILMSIM_HDA_ENABLED
    else if (want_hda_cap && result == 1u) {
        /* Strictly non-blocking capture of stock HW JPEG params + coding-stream digest
         * (no-op if outer is not tracked by HDA1, preventing any double-grading). */
        z8_hdf_async_on_engine_capture(eng, outer, (uint32_t)engine, pre_params, engine_slot);
    }
#endif
    return result;
}

uint64_t z8_np_hook_engine(uint64_t engine, void *params, uint64_t outer)
{
    return z8_np_hook_engine_ex(engine, params, outer, Z8_NFSP_SLOT_DEFAULT);
}

Z8_NP_COLD_SECT
static __attribute__((noinline))
void z8_np_review_wait(struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT],
                       Z8HdfAsyncEngine *eng, uint64_t outer)
{
    (void)eng;
    volatile Z8PhotoPerfTelem *fpt = z8_photo_perf_telem();
    z8_fpt_set(&fpt->review_last_flags, 0u);
    z8_fpt_set(&fpt->review_last_wait_us, 0u);
    z8_fpt_set(&fpt->review_last_scaler_us, 0u);
    z8_fpt_set(&fpt->review_last_post_us, 0u);
    z8_fpt_set(&fpt->review_last_render_us, 0u);
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (slots[i]) {
            z8_nfsp_review_mark_priority(slots[i], outer);
        }
    }
#if FILMSIM_HDA_ENABLED
    if (eng) {
        (void)z8_hdf_async_review_request(eng, outer);
    }
#endif
    int need_wait = 0;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (slots[i] && z8_nfsp_review_should_wait(slots[i], outer)) {
            need_wait = 1;
            break;
        }
    }
#if FILMSIM_HDA_ENABLED
    int nh = eng ? z8_hdf_async_review_should_wait(eng, outer) : 0;
#else
    int nh = 0;
#endif
    if (!need_wait && !nh) {
        return;
    }
    uint64_t t0 = filmsim_runtime_time_us();
    z8_fpt_flag_or(&fpt->review_last_flags, Z8_FPT_RV_FLAG_WAIT);
    z8_fpt_inc(&fpt->review_wait_count);
    for (unsigned w = 0u; w < 3000u; ++w) {
        struct z8_native_filmsim_photo *wait_slot = 0;
        for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
            if (slots[i] && z8_nfsp_review_should_wait(slots[i], outer)) {
                wait_slot = slots[i];
                break;
            }
        }
#if FILMSIM_HDA_ENABLED
        int wh = eng ? z8_hdf_async_review_should_wait(eng, outer) : 0;
#else
        int wh = 0;
#endif
        if (!wait_slot && !wh) {
            break;
        }
        if (filmsim_play_sequence() != 0u) {
            break;
        }
        uint64_t now = filmsim_runtime_time_us();
        if (t0 && now >= t0 && (now - t0) >= UINT64_C(3000000)) {
            break;
        }
        if (wait_slot) {
            Z8_NP_SLEEP_1MS(wait_slot);
        } else if (eng && eng->ops.sleep_ms) {
            eng->ops.sleep_ms(eng->ops.ctx, 1u);
        } else {
            Z8_NP_SLEEP_1MS(slots[0]);
        }
    }
    uint64_t t_end = filmsim_runtime_time_us();
    if (t0 && t_end >= t0) {
        uint32_t w_us = z8_fpt_clamp_us(t_end - t0);
        z8_fpt_set(&fpt->review_last_wait_us, w_us);
    }
    z8_fpt_touch(fpt);
}

uint64_t z8_np_hook_review_scaler(void *params, uint64_t outer)
{
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
#else
    Z8HdfAsyncEngine *eng = 0;
#endif
    uint64_t t_hook0 = filmsim_runtime_time_us();
    volatile Z8PhotoPerfTelem *fpt = z8_photo_perf_telem();
    /* Bounded deadlock-free wait (<= 3000 ms) ONLY while CPU2 photo_worker owns this
     * exact shot in NFSP (PENDING/COPY/PROCESS) or HDA1 (RAM slot grading), prioritizing
     * the reviewed shot ahead of all queued burst work! */
    z8_np_review_wait(slots, eng, outer);
    z8_fpt_flag_or(&fpt->review_last_flags, Z8_FPT_RV_FLAG_SCALER);
    struct z8_native_filmsim_photo *owner = 0;
#if FILMSIM_HDA_ENABLED
    uint32_t hda_jidx = UINT32_C(0xFFFFFFFF);
    int hda_swapped = 0;
#endif
    _Alignas(16) uint8_t local[Z8_NFSP_REVIEW_PARAMS_BYTES];
    int swapped = 0;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (slots[i] && z8_nfsp_review_begin(slots[i], outer, params, local)) {
            swapped = 1;
            owner = slots[i];
            break;
        }
    }
#if FILMSIM_HDA_ENABLED
    if (!swapped && eng) {
        hda_swapped = z8_hdf_async_review_begin(eng, outer, params, local, &hda_jidx);
        swapped = hda_swapped;
    }
    if (swapped && eng) {
        z8_hdf_async_review_note_scaler_swap(eng);
    }
#endif
    if (owner) {
        z8_fpt_flag_or(&fpt->review_last_flags, Z8_FPT_RV_FLAG_SWAP_NFSP);
    }
#if FILMSIM_HDA_ENABLED
    else if (hda_swapped) {
        z8_fpt_flag_or(&fpt->review_last_flags, Z8_FPT_RV_FLAG_SWAP_HDA);
    }
#endif
    uint64_t result = Z8_NP_CALL_REVIEW_SCALER(swapped ? local : params);
    if (owner) {
        z8_nfsp_review_end(owner);
    }
#if FILMSIM_HDA_ENABLED
    else if (hda_swapped && eng) {
        z8_hdf_async_review_end(eng, hda_jidx);
    }
#endif
    uint64_t t_hook1 = filmsim_runtime_time_us();
    if (t_hook0 && t_hook1 >= t_hook0) {
        z8_fpt_set(&fpt->review_last_scaler_us, z8_fpt_clamp_us(t_hook1 - t_hook0));
        z8_fpt_touch(fpt);
        z8_fpt_log_arm(fpt, (uint32_t)t_hook1, 120000u);
    }
    return result;
}

/* Wraps FUN_40eade18 (Auto Image Review producer): when stock takes the [x22+0x28]==0
 * RAW quick-develop branch (bypassing 0x40eae0e4 scaler2) or scaler2 fell back ungraded,
 * grades the ~1.5 MP review output descriptor *(ctx + 0x6560) on CPU2/XM6 (~15 ms) before
 * display, skipping whenever 0x40eae0e4 already swapped (zero double-grading!). */
static Z8_NP_LOG_SECT uint64_t z8_np_review_func_body(uint64_t ctx)
{
#if FILMSIM_HDA_ENABLED
    Z8HdfAsyncEngine *eng = filmsim_runtime_async_hdf();
    uint32_t sw_before = eng ? z8_hdf_async_review_swap_seq(eng) : 0u;
    uint64_t result = z8_np_original_review_func(ctx);
    if (result != 0u || !eng || filmsim_play_sequence() != 0u) {
        return result;
    }
    /* Resolve the effective stages before checking the swap sequence: if the
     * scaler already swapped in an NFSP/HDA graded plane, record that output
     * so a later post-grade fallback cannot LUT/HDF/Grain it a second time. */
    Z8FilmSimConfig cfg = {0};
    int cfg_ok = filmsim_runtime_photo_config(&cfg, 0);
    int want_hdf = 0, want_grain = 0, want_lut = 0;
    if (cfg_ok) {
        want_hdf = z8_filmsim_cfg_needs_hdf(&cfg);
        want_grain = z8_filmsim_cfg_needs_grain(&cfg);
        want_lut = filmsim_runtime_still_lut_active();
        struct z8_native_filmsim_photo *s0 = filmsim_runtime_photo_slot(0u);
        uint32_t quality = 3u, container = 0u;
        if (z8_np_probe_meta(s0, eng, ctx, &quality, &container) &&
            quality == 1u && container != 1u) {
            want_hdf   = want_hdf && (cfg.raw_apply >= Z8_RAW_APPLY_HDF_ONLY);
            want_grain = want_grain && (cfg.raw_apply == Z8_RAW_APPLY_HDF_GRAIN);
        }
    }
    if (z8_hdf_async_review_swap_seq(eng) != sw_before) {
        if (cfg_ok) {
            z8_hdf_async_review_note_output(eng, ctx, &cfg, want_hdf, want_grain);
        }
        return result;
    }
    if (!cfg_ok || (!want_hdf && !want_grain && !want_lut)) {
        return result;
    }
    uint64_t tp0 = filmsim_runtime_time_us();
    int post_ok = z8_hdf_async_review_post_grade(eng, ctx, &cfg, want_hdf, want_grain);
    uint64_t tp1 = filmsim_runtime_time_us();
    volatile Z8PhotoPerfTelem *fpt = z8_photo_perf_telem();
    z8_fpt_flag_or(&fpt->review_last_flags, Z8_FPT_RV_FLAG_POST_RAN);
    if (post_ok) {
        z8_fpt_flag_or(&fpt->review_last_flags, Z8_FPT_RV_FLAG_POST_OK);
        z8_fpt_inc(&fpt->review_fast_ok);
    } else {
        z8_fpt_inc(&fpt->review_fast_fail);
    }
    if (tp0 && tp1 >= tp0) {
        uint32_t post_us = z8_fpt_clamp_us(tp1 - tp0);
        z8_fpt_set(&fpt->review_last_post_us, post_us);
        z8_fpt_max(&fpt->review_fast_max_us, post_us);
        z8_fpt_touch(fpt);
    }
    return result;
#else
    (void)ctx;
    return z8_np_original_review_func(ctx);
#endif
}

uint64_t z8_np_hook_review_func(uint64_t ctx)
{
    uint64_t t0 = filmsim_runtime_time_us();
    volatile Z8PhotoPerfTelem *fpt = z8_photo_perf_telem();
    z8_fpt_set(&fpt->review_last_flags, 0u);
    z8_fpt_set(&fpt->review_last_func_us, 0u);
    z8_fpt_set(&fpt->review_last_post_us, 0u);
    z8_fpt_set(&fpt->review_last_render_us, 0u);
    uint64_t result = z8_np_review_func_body(ctx);
    uint64_t t1 = filmsim_runtime_time_us();
    z8_fpt_flag_or(&fpt->review_last_flags, Z8_FPT_RV_FLAG_FUNC);
    if (t0 && t1 >= t0) {
        z8_fpt_set(&fpt->review_last_func_us, z8_fpt_clamp_us(t1 - t0));
        z8_fpt_touch(fpt);
        z8_fpt_log_arm(fpt, (uint32_t)t1, 120000u);
    }
    return result;
}

/* Issue #3 HIF 10-bit 4:2:0 HEVC Still Encoder Hooks:
 * FUN_40e81c08 copies 40 B descriptor from *(uint64_t *)params synchronously and
 * retains params+0x10 (caller stack pointer), so we temporarily swap *(uint64_t *)params
 * to the permanent planes[j].descriptor address inside p and immediately restore it. */
Z8_NP_COLD_SECT
void z8_np_hook_hevc_start(void *params, uint64_t cb, uint64_t outer)
{
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
    /* Without a completion byte, leave the stock HEVC descriptor untouched. */
    uint64_t completion = 0;
    if (params) {
        memcpy(&completion, (const uint8_t *)params + 0x40u, 8u);
    }
    if (!completion) {
        Z8_NP_CALL_HEVC_START(params, cb);
        return;
    }
    const void *priv_desc = 0;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        priv_desc = z8_nfsp_hevc_begin(slots[i], outer, params, 1);
        if (priv_desc) {
            break;
        }
    }
    uint64_t orig_desc = 0u;
    if (priv_desc && params) {
        uint64_t new_desc = (uint64_t)(uintptr_t)priv_desc;
        memcpy(&orig_desc, params, 8u);
        memcpy(params, &new_desc, 8u);
    }
    Z8_NP_CALL_HEVC_START(params, cb);
    if (priv_desc && params) {
        memcpy(params, &orig_desc, 8u);
    }
}

Z8_NP_COLD_SECT
void z8_np_hook_hevc_finish(void *params, uint64_t outer)
{
    Z8_NP_CALL_HEVC_FINISH(params);
    /* 0x40e81d78 writes (hw_err == 0) to *(uint8_t *)(*(void **)(params + 0x40)) if non-NULL. */
    uint64_t st_ptr = 0u;
    if (params) {
        memcpy(&st_ptr, (const uint8_t *)params + 0x40u, 8u);
    }
    uint64_t ok = (st_ptr && *(const uint8_t *)(uintptr_t)st_ptr == 1u) ? 1u : 0u;
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        if (z8_nfsp_hevc_end(slots[i], outer, ok)) {
            break;
        }
    }
}

Z8_NP_COLD_SECT
uint64_t z8_np_hook_hevc_sync(void *params, uint64_t outer)
{
    struct z8_native_filmsim_photo *slots[Z8_NFSP_SLOT_COUNT];
    z8_np_load_slots(slots);
    struct z8_native_filmsim_photo *owner = 0;
    const void *priv_desc = 0;
    for (unsigned i = 0u; i < Z8_NFSP_SLOT_COUNT; ++i) {
        priv_desc = z8_nfsp_hevc_begin(slots[i], outer, params, 0);
        if (priv_desc) {
            owner = slots[i];
            break;
        }
    }
    uint64_t orig_desc = 0u;
    if (priv_desc && params) {
        uint64_t new_desc = (uint64_t)(uintptr_t)priv_desc;
        memcpy(&orig_desc, params, 8u);
        memcpy(params, &new_desc, 8u);
    }
    uint64_t res = Z8_NP_CALL_HEVC_SYNC(params);
    if (priv_desc && params) {
        memcpy(params, &orig_desc, 8u);
    }
    if (priv_desc && owner) {
        z8_nfsp_engine_end(owner, (res & 1u) ? 1u : 0u);
    }
    return res;
}

/* ============================================================================
 * Nikon MakerNote Tag 0x006B (Film Grain Metadata for Nikon NX Studio)
 *
 * Z8 C 3.11's unified little-endian TIFF IFD emitter (0x40d26464) populates
 * emitter->active[0..cnt-1] (capacity 100, offset +0x30) in Pass 1 and emits
 * entries + payloads in Pass 2. Hooking 0x40d2653c (between Pass 1 and Pass 2)
 * injects a single sorted .rodata Z8TiffTagDesc for Tag 0x006B (TIFF UNDEFINED,
 * 16 bytes: "0100" + intensity(1..6) + size(1=S,2=M,3=L) + 10 zero bytes) into
 * MakerNote IFDs (writer_ctx+0x34 == 5, emitter+0x18 == 0x440CD0B0) whenever
 * Nikon Zf Film Grain is active, and passes through untouched (0 bytes changed)
 * when Grain is Off, dormant, or SAFE.FLAG is active.
 * ============================================================================ */
#define Z8_MN_IFD_KIND_MAKERNOTE   5u
#define Z8_MN_DESC_TABLE_VA        UINT64_C(0x440CD0B0)
#define Z8_MN_EMITTER_DESC_OFF     0x18u
#define Z8_MN_EMITTER_ACTIVE_OFF   0x30u
#define Z8_MN_EMITTER_CNT_OFF      0x350u
#define Z8_MN_EMITTER_MAX_TAGS     100u
#define Z8_MN_WRITER_BASE_OFF      0x10u
#define Z8_MN_WRITER_CUR_OFF       0x20u
#define Z8_MN_WRITER_KIND_OFF      0x34u
#define Z8_MN_TAG_FILM_GRAIN       0x006Bu
#define Z8_MN_TYPE_UNDEFINED       7u
#define Z8_MN_FILM_GRAIN_BYTES     16u

typedef struct {
    uint16_t tag;       /* +0x00: 0x006B */
    uint16_t type;      /* +0x02: 7 (TIFF UNDEFINED) */
    uint32_t count;     /* +0x04: 16 */
    uint32_t value_off; /* +0x08: filled by write_fn with rel_off */
    uint32_t pad;       /* +0x0C: 0 */
    void (*write_fn)(uint8_t *ifd_entry, const void *meta_src, void *writer_ctx); /* +0x10 */
} Z8TiffTagDesc;

_Static_assert(sizeof(Z8TiffTagDesc) == 24u, "Z8TiffTagDesc must be 24 bytes");
_Static_assert(offsetof(Z8TiffTagDesc, write_fn) == 0x10u, "Z8TiffTagDesc.write_fn offset");

Z8_NP_COLD_SECT
void z8_mn_write_film_grain_entry(uint8_t *ifd_entry, void *writer_ctx,
                                  uint8_t intensity, uint8_t size)
{
    if (!ifd_entry || !writer_ctx) {
        return;
    }
    uint64_t tiff_base = 0u;
    uint64_t cur_ptr = 0u;
    memcpy(&tiff_base, (const uint8_t *)writer_ctx + Z8_MN_WRITER_BASE_OFF, sizeof(tiff_base));
    memcpy(&cur_ptr, (const uint8_t *)writer_ctx + Z8_MN_WRITER_CUR_OFF, sizeof(cur_ptr));
    if (!cur_ptr || cur_ptr < tiff_base) {
        return;
    }
    uint32_t rel_off = (uint32_t)(cur_ptr - tiff_base);

    /* Byte-wise writes into ifd_entry (2-byte aligned in TIFF IFD, SCTLR_EL1.A safe). */
    ifd_entry[4]  = (uint8_t)(Z8_MN_FILM_GRAIN_BYTES & 0xFFu);
    ifd_entry[5]  = 0u;
    ifd_entry[6]  = 0u;
    ifd_entry[7]  = 0u;
    ifd_entry[8]  = (uint8_t)(rel_off & 0xFFu);
    ifd_entry[9]  = (uint8_t)((rel_off >> 8) & 0xFFu);
    ifd_entry[10] = (uint8_t)((rel_off >> 16) & 0xFFu);
    ifd_entry[11] = (uint8_t)((rel_off >> 24) & 0xFFu);

    uint8_t payload[Z8_MN_FILM_GRAIN_BYTES];
    memset(payload, 0, sizeof(payload));
    payload[0] = (uint8_t)'0';
    payload[1] = (uint8_t)'1';
    payload[2] = (uint8_t)'0';
    payload[3] = (uint8_t)'0';
    if (intensity >= 1u && intensity <= Z8_ZF_INTENSITY_MAX) {
        payload[4] = intensity;
        payload[5] = (size >= Z8_ZF_SIZE_MIN && size <= Z8_ZF_SIZE_MAX)
                         ? size
                         : (uint8_t)Z8_ZF_SIZE_DEFAULT;
    }

    uint8_t *dst = (uint8_t *)(uintptr_t)cur_ptr;
    for (uint32_t i = 0u; i < Z8_MN_FILM_GRAIN_BYTES; ++i) {
        dst[i] = payload[i];
    }

    uint64_t next_ptr = cur_ptr + (uint64_t)Z8_MN_FILM_GRAIN_BYTES;
    memcpy((uint8_t *)writer_ctx + Z8_MN_WRITER_CUR_OFF, &next_ptr, sizeof(next_ptr));
}

Z8_NP_COLD_SECT
static void z8_np_write_mn_film_grain(uint8_t *ifd_entry, const void *meta_src, void *writer_ctx)
{
    (void)meta_src;
    uint8_t intensity = 0u;
    uint8_t size = 0u;
    if (!filmsim_runtime_query_grain_exif(&intensity, &size)) {
        intensity = 0u;
        size = 0u;
    }
    z8_mn_write_film_grain_entry(ifd_entry, writer_ctx, intensity, size);
}

static const Z8TiffTagDesc k_z8_mn_film_grain_desc = {
    Z8_MN_TAG_FILM_GRAIN,
    Z8_MN_TYPE_UNDEFINED,
    Z8_MN_FILM_GRAIN_BYTES,
    0u,
    0u,
    z8_np_write_mn_film_grain
};

Z8_NP_COLD_SECT
uint32_t z8_mn_inject_film_grain_tag(void *emitter, const void *writer_ctx,
                                     uint32_t active_cnt, uint64_t expected_desc_table,
                                     int grain_on, const void *desc_ptr)
{
    if (!grain_on || !emitter || !writer_ctx || !desc_ptr) {
        return active_cnt;
    }
    if (active_cnt == 0u || active_cnt >= Z8_MN_EMITTER_MAX_TAGS) {
        return active_cnt;
    }
    uint32_t ifd_kind = 0u;
    uint64_t desc_table = 0u;
    uint16_t stored_cnt = 0u;
    memcpy(&ifd_kind, (const uint8_t *)writer_ctx + Z8_MN_WRITER_KIND_OFF, sizeof(ifd_kind));
    memcpy(&desc_table, (const uint8_t *)emitter + Z8_MN_EMITTER_DESC_OFF, sizeof(desc_table));
    memcpy(&stored_cnt, (const uint8_t *)emitter + Z8_MN_EMITTER_CNT_OFF, sizeof(stored_cnt));
    if (ifd_kind != Z8_MN_IFD_KIND_MAKERNOTE ||
        desc_table != expected_desc_table ||
        (uint32_t)stored_cnt != active_cnt) {
        return active_cnt;
    }

    uint8_t *active_base = (uint8_t *)emitter + Z8_MN_EMITTER_ACTIVE_OFF;
    uint32_t insert_pos = active_cnt;
    for (uint32_t i = 0u; i < active_cnt; ++i) {
        uintptr_t entry_va = 0u;
        memcpy(&entry_va, active_base + (size_t)i * sizeof(uintptr_t), sizeof(entry_va));
        if (!entry_va) {
            return active_cnt;
        }
        uint16_t tag = 0u;
        memcpy(&tag, (const void *)entry_va, sizeof(tag));
        if (tag == Z8_MN_TAG_FILM_GRAIN) {
            return active_cnt;
        }
        if (insert_pos == active_cnt && tag > Z8_MN_TAG_FILM_GRAIN) {
            insert_pos = i;
        }
    }

    for (uint32_t j = active_cnt; j > insert_pos; --j) {
        uintptr_t prev_va = 0u;
        memcpy(&prev_va, active_base + (size_t)(j - 1u) * sizeof(uintptr_t), sizeof(prev_va));
        memcpy(active_base + (size_t)j * sizeof(uintptr_t), &prev_va, sizeof(prev_va));
    }
    uintptr_t new_va = (uintptr_t)desc_ptr;
    memcpy(active_base + (size_t)insert_pos * sizeof(uintptr_t), &new_va, sizeof(new_va));

    uint16_t next_cnt = (uint16_t)(active_cnt + 1u);
    memcpy((uint8_t *)emitter + Z8_MN_EMITTER_CNT_OFF, &next_cnt, sizeof(next_cnt));
    return (uint32_t)next_cnt;
}

Z8_NP_COLD_SECT
uint32_t z8_np_hook_mn_inject(void *emitter, const void *meta_src,
                              void *writer_ctx, uint32_t active_cnt)
{
    (void)meta_src;
    if (!emitter || !writer_ctx || active_cnt == 0u || active_cnt >= Z8_MN_EMITTER_MAX_TAGS) {
        return active_cnt;
    }
    uint32_t ifd_kind = 0u;
    uint64_t desc_table = 0u;
    memcpy(&ifd_kind, (const uint8_t *)writer_ctx + Z8_MN_WRITER_KIND_OFF, sizeof(ifd_kind));
    memcpy(&desc_table, (const uint8_t *)emitter + Z8_MN_EMITTER_DESC_OFF, sizeof(desc_table));
    if (ifd_kind != Z8_MN_IFD_KIND_MAKERNOTE || desc_table != Z8_MN_DESC_TABLE_VA) {
        return active_cnt;
    }
    if (!filmsim_runtime_query_grain_exif(0, 0)) {
        return active_cnt;
    }
    return z8_mn_inject_film_grain_tag(emitter, writer_ctx, active_cnt,
                                       Z8_MN_DESC_TABLE_VA, 1, &k_z8_mn_film_grain_desc);
}
