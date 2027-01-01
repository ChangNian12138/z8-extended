/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 Feature-Zone Module: Causal Torso-to-Head AF Anchor & Union-ROI Coordinator.
 *
 * Placed automatically in .feature_zone / .feature_state by core/pipeline/zone.py:
 *   - ZERO initialized writable globals (.data == 0)
 *   - ZERO fixed ROM/DRAM addresses
 *   - ZERO FP / SIMD / Split LL-SC / heap / libc
 */
#include "z8_features.h"
#include "z8_pose18_abi.h"

/* ============================================================================
 * 1. Pure-Integer Helpers & Exact Integer Square Root
 * ============================================================================ */

static inline int32_t p18_abs32(int32_t v) { return (v < 0) ? -v : v; }
static inline int32_t p18_min32(int32_t a, int32_t b) { return (a < b) ? a : b; }
static inline int32_t p18_max32(int32_t a, int32_t b) { return (a > b) ? a : b; }
static inline int32_t p18_clamp32(int32_t v, int32_t lo, int32_t hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}
static inline int64_t p18_sq64(int32_t v) { return (int64_t)v * (int64_t)v; }

static void p18_zero(void *dst, size_t n) {
    volatile uint8_t *p = (volatile uint8_t *)dst;
    for (size_t i = 0u; i < n; ++i) p[i] = 0u;
}

static void p18_copy(void *dst, const void *src, size_t n) {
    volatile uint8_t *d = (volatile uint8_t *)dst;
    const uint8_t    *s = (const uint8_t *)src;
    for (size_t i = 0u; i < n; ++i) d[i] = s[i];
}

static uint32_t p18_isqrt64(uint64_t x) {
    if (x == 0u) return 0u;
    uint64_t op = x;
    uint64_t res = 0u;
    uint64_t one = UINT64_C(1) << 62;
    while (one > op) one >>= 2;
    while (one != 0u) {
        if (op >= res + one) {
            op -= res + one;
            res = (res >> 1) + one;
        } else {
            res >>= 1;
        }
        one >>= 2;
    }
    return (uint32_t)res;
}

static inline int32_t p18_hypot32(int32_t dx, int32_t dy) {
    uint64_t ux = (uint64_t)(int64_t)p18_abs32(dx);
    uint64_t uy = (uint64_t)(int64_t)p18_abs32(dy);
    return (int32_t)p18_isqrt64(ux * ux + uy * uy);
}

static uint64_t p18_now_us(void) {
#if defined(__aarch64__) && defined(__ELF__) && !defined(Z8_POSE18_HOST_TEST)
    uint64_t cnt = 0u, frq = 0u;
    __asm__ volatile("isb\n\tmrs %0, cntvct_el0\n\tmrs %1, cntfrq_el0" : "=r"(cnt), "=r"(frq));
    uint32_t f = (uint32_t)frq;
    if (f == 0u) f = 24000000u;
    return (cnt / (uint64_t)f) * UINT64_C(1000000) +
           ((cnt % (uint64_t)f) * UINT64_C(1000000)) / (uint64_t)f;
#else
    return 0u;
#endif
}

/* ============================================================================
 * 2. Module State in .feature_state (.bss only, zeroed at boot)
 * ============================================================================ */

typedef struct z8_pose18_mbox {
    uint32_t seq;           /* even = consistent, odd = being published */
    uint32_t frame_id;      /* measured frame, including during a hold */
    int32_t  gid;
    uint32_t generation;    /* zero means no anchor */
    int16_t  hcx_q6;        /* 384x256 CV Q6 [0..24575] */
    int16_t  hcy_q6;        /* 384x256 CV Q6 [0..16383] */
    int16_t  hw_q6;
    int16_t  hh_q6;
    uint16_t conf_permille; /* 200..999 */
    uint8_t  from_hold;     /* 0 = direct measured skeleton, 1 = <=2f causal hold */
    uint8_t  _pad;
} z8_pose18_mbox_t;

typedef struct z8_pose18_hist {
    int32_t  gid;
    uint32_t last_seen_fid;
    uint32_t seen_streak;
    uint32_t has_obs;
    uint32_t obs_fid;
    int32_t  rel_dx_q12;
    int32_t  rel_dy_q12;
    int32_t  rel_w_q12;
    int32_t  rel_h_q12;
    uint16_t obs_conf_permille;
    uint16_t _pad;
} z8_pose18_hist_t;

typedef struct {
    _Alignas(64) z8_pose18_work_t work_buf[Z8_POSE18_MAX_DETS];
    z8_pose18_person_t det_buf[Z8_POSE18_MAX_DETS];
} p18_private_t;

typedef struct z8_pose18_state {
    uint32_t           control;      /* GUI generation, suspended and enabled flags */
    uint32_t           pose_runs;
    uint32_t           measured_hits;
    uint32_t           hold_hits;
    uint32_t           b1_applies;
    uint32_t           eye_vetoes;
    uint32_t           last_crop_us;
    uint32_t           last_c2_us;
    uint32_t           last_dec_us;
    uint32_t           last_n_dets;
    z8_pose18_hist_t   hist;
    z8_pose18_mbox_t   mbox;
    /* Per-boot timing, including crop, DSP, cache synchronization and decode.
     * Only the People worker writes this record. USB readers retry if odd. */
    uint32_t           stamp;
    uint32_t           last_us;
    uint32_t           min_us;
    uint32_t           max_us;
    uint32_t           late;
    uint32_t           mapped;
    uint32_t           failed;
    uint64_t           sum_us;
    uint64_t           first_start_us;
    uint64_t           last_end_us;
    uint32_t           max_core_us;
    uint32_t           max_dec_us;
    uint32_t           max_crop_us;
    uint32_t           max_other_us;
    uint32_t           peak_dets;
    uint32_t           last_fid;
    p18_private_t      local;
    z8_pose18_serial_t serial;
    uint32_t           history_generation; /* People worker only */
} z8_pose18_state_t;
_Static_assert(offsetof(z8_pose18_state_t, stamp) == 108u, "telemetry prefix");
_Static_assert(offsetof(z8_pose18_state_t, local) == 192u, "workspace alignment");
_Static_assert(sizeof(p18_private_t) % 64u == 0u, "whole lines");

_Static_assert(sizeof(p18_private_t) == Z8_P18_DECODE_BYTES, "decoder room");
_Static_assert(offsetof(z8_pose18_state_t, serial) == 4928u, "serial counters");
static z8_pose18_state_t g_pose18;

/* Extended A7R6 / BirdAF / Overlay state in .feature_state (.bss only, 0 B impact on g_pose18 offsets!) */
enum {
    P18_MAX_SUBJ_SLOTS = 6,
    P18_UNIT_POSE_RING = 20,
    P18_UNIT_POSE_RAYS = 5
};

typedef struct p18_unit_slot {
    int32_t  gid;
    uint32_t last_fid;
    uint8_t  in_use;
    uint8_t  count;
    uint8_t  head_idx;     /* index of latest sample in ring [0..19] */
    uint8_t  cross_freeze; /* 1 = frozen during 2-person HH/HB/BH/BB crossing */
    int16_t  dx_q6[P18_UNIT_POSE_RING][P18_UNIT_POSE_RAYS];
    int16_t  dy_q6[P18_UNIT_POSE_RING][P18_UNIT_POSE_RAYS];
    uint8_t  mask[P18_UNIT_POSE_RING];
} p18_unit_slot_t;

typedef struct p18_crop_lag_mbox {
    uint32_t seq;
    uint32_t frame_id;
    int32_t  gid;
    uint32_t generation;
    int16_t  torso_cx_q6;
    int16_t  torso_cy_q6;
    uint8_t  valid;
    uint8_t  _pad[3];
} p18_crop_lag_mbox_t;

typedef struct p18_rc1_hint_mbox {
    uint32_t seq;
    uint32_t frame_id;
    int32_t  gid;
    uint32_t generation;
    int16_t  cv_cx;
    int16_t  cv_cy;
} p18_rc1_hint_mbox_t;

typedef struct p18_ovl_mbox {
    uint32_t                 seq;
    uint32_t                 generation;
    z8_pose18_overlay_snap_t snap;
} p18_ovl_mbox_t;

typedef struct p18_ext_state {
    uint32_t            overlay_mode;        /* GUI/menu setting: 0=Off, 1=Dual-path, 2=Skeleton+HUD */
    uint32_t            worker_gen;          /* People worker generation mirror */
    p18_unit_slot_t     unit_slots[P18_MAX_SUBJ_SLOTS];
    p18_crop_lag_mbox_t crop_lag;
    p18_rc1_hint_mbox_t rc1_hint;
    p18_ovl_mbox_t      ovl;
    /* Lock-free atomic word written by B1 / SubjectPolicy threads:
     * hi 32 bits = frame_id, lo 32 bits = (gid+1)<<8 | active_path */
    uint64_t            sub_path_pair;
    uint32_t            certain_gid_plus1;   /* 0 = none, else active_gid + 1 */
    uint32_t            certain_good_streak; /* consecutive clean face/eye frames */
    uint32_t            certain_latched;     /* 1 = BirdAF-style portrait certain_lock active */
    uint32_t            last_human_fid;
    uint64_t            last_human_us;
    uint32_t            human_seen_active;
    uint32_t            joint_ticks;         /* worker ticks since the joints on the screen were measured */
    uint32_t            show_wide;           /* skeleton display: 1 = give the network a wider part of the picture */
    int32_t             act_y0_q6;           /* 0 = full 0..256*64, or host sim letterbox y0_q6 */
    int32_t             act_y1_q6;           /* 0 = full 0..256*64, or host sim letterbox y1_q6 */
    int32_t             last_eye_temporal_dir; /* -1, 0, +1 profile temple direction from pupil_roi */
    z8_pose18_joint_ws_t joint_ws;           /* People-worker scratch for K=2 bilateral joint decoder */
} p18_ext_state_t;

static p18_ext_state_t g_pose18_ext;

static __attribute__((noinline)) z8_pose18_joint_ws_t *p18_joint_ws_ptr(void) {
    return &g_pose18_ext.joint_ws;
}

void z8_pose18_set_active_y_q6(int32_t act_y0_q6, int32_t act_y1_q6) {
    __atomic_store_n(&g_pose18_ext.act_y0_q6, act_y0_q6, __ATOMIC_RELAXED);
    __atomic_store_n(&g_pose18_ext.act_y1_q6, act_y1_q6, __ATOMIC_RELEASE);
}

/* GUI owns control. Only the People worker touches history or writes the
 * mailbox. A worker that finishes after Off/On cannot supply a new anchor. */
enum { P18_ENABLED = 1u, P18_SUSPENDED = 256u, P18_NEXT_GENERATION = 512u };

static uint32_t p18_active_generation(void) {
#ifndef Z8_POSE18_HOST_TEST
    if (z8_system_state() != Z8_SYSTEM_READY) return 0u;
#endif
    uint32_t ctl = __atomic_load_n(&g_pose18.control, __ATOMIC_ACQUIRE);
    return (ctl & (P18_ENABLED | P18_SUSPENDED)) == P18_ENABLED ? ctl : 0u;
}

/* Kept out of line: inlined, its address halves are spilled to the stack, which the build's alias scan cannot follow. */
static __attribute__((noinline)) void p18_mbox_clear(void) {
    __atomic_store_n(&g_pose18.mbox.generation, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_pose18_ext.crop_lag.valid, 0u, __ATOMIC_RELEASE);
}

static void p18_crop_lag_publish(
    uint32_t fid,
    int32_t  gid,
    uint32_t gen,
    int32_t  torso_cx_q6,
    int32_t  torso_cy_q6,
    uint8_t  valid
) {
    p18_crop_lag_mbox_t *c = &g_pose18_ext.crop_lag;
    uint32_t s0 = (__atomic_load_n(&c->seq, __ATOMIC_RELAXED) + 1u) | 1u;
    __atomic_store_n(&c->seq, s0, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&c->frame_id, fid, __ATOMIC_RELAXED);
    __atomic_store_n(&c->gid, gid, __ATOMIC_RELAXED);
    __atomic_store_n(&c->generation, gen, __ATOMIC_RELAXED);
    __atomic_store_n(&c->torso_cx_q6, (int16_t)torso_cx_q6, __ATOMIC_RELAXED);
    __atomic_store_n(&c->torso_cy_q6, (int16_t)torso_cy_q6, __ATOMIC_RELAXED);
    __atomic_store_n(&c->valid, valid, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&c->seq, s0 + 1u, __ATOMIC_RELEASE);
}

static int p18_crop_lag_read(uint32_t fid, int32_t gid, uint32_t gen, int32_t *out_tx_q6, int32_t *out_ty_q6) {
    const p18_crop_lag_mbox_t *c = &g_pose18_ext.crop_lag;
    for (uint32_t t = 0u; t < 2u; ++t) {
        uint32_t s1 = __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1u) != 0u || s1 == 0u) return 0;
        uint32_t cfid = __atomic_load_n(&c->frame_id, __ATOMIC_RELAXED);
        int32_t  cgid = __atomic_load_n(&c->gid, __ATOMIC_RELAXED);
        uint32_t cgen = __atomic_load_n(&c->generation, __ATOMIC_RELAXED);
        int16_t  ctx  = __atomic_load_n(&c->torso_cx_q6, __ATOMIC_RELAXED);
        int16_t  cty  = __atomic_load_n(&c->torso_cy_q6, __ATOMIC_RELAXED);
        uint8_t  vld  = __atomic_load_n(&c->valid, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s1 == __atomic_load_n(&c->seq, __ATOMIC_ACQUIRE)) {
            if (!vld || cfid != fid || cgid != gid || cgen != gen) return 0;
            *out_tx_q6 = (int32_t)ctx;
            *out_ty_q6 = (int32_t)cty;
            return 1;
        }
    }
    return 0;
}

static void p18_rc1_hint_publish(uint32_t fid, int32_t gid, uint32_t gen, int32_t hcx_q6, int32_t hcy_q6) {
    p18_rc1_hint_mbox_t *h = &g_pose18_ext.rc1_hint;
    uint32_t s0 = (__atomic_load_n(&h->seq, __ATOMIC_RELAXED) + 1u) | 1u;
    __atomic_store_n(&h->seq, s0, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&h->frame_id, fid, __ATOMIC_RELAXED);
    __atomic_store_n(&h->gid, gid, __ATOMIC_RELAXED);
    __atomic_store_n(&h->generation, gen, __ATOMIC_RELAXED);
    __atomic_store_n(&h->cv_cx, (int16_t)p18_clamp32((hcx_q6 + 32) >> 6, 0, 383), __ATOMIC_RELAXED);
    __atomic_store_n(&h->cv_cy, (int16_t)p18_clamp32((hcy_q6 + 32) >> 6, 0, 255), __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&h->seq, s0 + 1u, __ATOMIC_RELEASE);
}

static void p18_ovl_publish(uint32_t gen, const z8_pose18_overlay_snap_t *in) {
    p18_ovl_mbox_t *o = &g_pose18_ext.ovl;
    uint32_t s0 = (__atomic_load_n(&o->seq, __ATOMIC_RELAXED) + 1u) | 1u;
    __atomic_store_n(&o->seq, s0, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&o->generation, gen, __ATOMIC_RELAXED);
    __atomic_store_n(&o->snap.frame_id, in->frame_id, __ATOMIC_RELAXED);
    __atomic_store_n(&o->snap.gid, in->gid, __ATOMIC_RELAXED);
    __atomic_store_n(&o->snap.overlay_mode, in->overlay_mode, __ATOMIC_RELAXED);
    __atomic_store_n(&o->snap.active_path, in->active_path, __ATOMIC_RELAXED);
    __atomic_store_n(&o->snap.n_vis_kpts, in->n_vis_kpts, __ATOMIC_RELAXED);
    __atomic_store_n(&o->snap.kpt_head_mask, in->kpt_head_mask, __ATOMIC_RELAXED);
    for (uint32_t i = 0u; i < 4u; ++i) {
        __atomic_store_n(&o->snap.head_box_q6[i], in->head_box_q6[i], __ATOMIC_RELAXED);
        __atomic_store_n(&o->snap.torso_box_q6[i], in->torso_box_q6[i], __ATOMIC_RELAXED);
    }
    for (uint32_t k = 0u; k < 10u; ++k) {
        __atomic_store_n(&o->snap.kpts_xy_q6[k][0], in->kpts_xy_q6[k][0], __ATOMIC_RELAXED);
        __atomic_store_n(&o->snap.kpts_xy_q6[k][1], in->kpts_xy_q6[k][1], __ATOMIC_RELAXED);
    }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&o->seq, s0 + 1u, __ATOMIC_RELEASE);
}

static void p18_mbox_publish(
    uint32_t fid,
    int32_t  gid,
    int32_t  hcx_q6,
    int32_t  hcy_q6,
    int32_t  hw_q6,
    int32_t  hh_q6,
    uint16_t conf_permille,
    uint8_t  from_hold
) {
    /* Clear crop_lag by default so direct unit-test calls to p18_mbox_publish have 0 torso delta */
    __atomic_store_n(&g_pose18_ext.crop_lag.valid, 0u, __ATOMIC_RELEASE);
    uint32_t s0 = (__atomic_load_n(&g_pose18.mbox.seq, __ATOMIC_RELAXED) + 1u) | 1u;
    __atomic_store_n(&g_pose18.mbox.seq, s0, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    z8_pose18_mbox_t *m = &g_pose18.mbox;
    __atomic_store_n(&m->frame_id, fid, __ATOMIC_RELAXED);
    __atomic_store_n(&m->gid, gid, __ATOMIC_RELAXED);
    __atomic_store_n(&m->generation, g_pose18.history_generation, __ATOMIC_RELAXED);
    __atomic_store_n(&m->hcx_q6, (int16_t)p18_clamp32(hcx_q6, 0, 384 * 64 - 1), __ATOMIC_RELAXED);
    __atomic_store_n(&m->hcy_q6, (int16_t)p18_clamp32(hcy_q6, 0, 256 * 64 - 1), __ATOMIC_RELAXED);
    __atomic_store_n(&m->hw_q6, (int16_t)p18_clamp32(hw_q6, 4 * 64, 384 * 64), __ATOMIC_RELAXED);
    __atomic_store_n(&m->hh_q6, (int16_t)p18_clamp32(hh_q6, 4 * 64, 256 * 64), __ATOMIC_RELAXED);
    __atomic_store_n(&m->conf_permille, conf_permille, __ATOMIC_RELAXED);
    __atomic_store_n(&m->from_hold, from_hold, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_pose18.mbox.seq, s0 + 1u, __ATOMIC_RELEASE);
    p18_rc1_hint_publish(fid, gid, g_pose18.history_generation, hcx_q6, hcy_q6);
}

static int p18_mbox_read(z8_pose18_mbox_t *out) {
    for (uint32_t t = 0u; t < 2u; ++t) {
        uint32_t s1 = __atomic_load_n(&g_pose18.mbox.seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1u) != 0u || s1 == 0u) return 0;
        const z8_pose18_mbox_t *m = &g_pose18.mbox;
        out->frame_id = __atomic_load_n(&m->frame_id, __ATOMIC_RELAXED);
        out->gid = __atomic_load_n(&m->gid, __ATOMIC_RELAXED);
        out->generation = __atomic_load_n(&m->generation, __ATOMIC_ACQUIRE);
        out->hcx_q6 = __atomic_load_n(&m->hcx_q6, __ATOMIC_RELAXED);
        out->hcy_q6 = __atomic_load_n(&m->hcy_q6, __ATOMIC_RELAXED);
        out->hw_q6 = __atomic_load_n(&m->hw_q6, __ATOMIC_RELAXED);
        out->hh_q6 = __atomic_load_n(&m->hh_q6, __ATOMIC_RELAXED);
        out->conf_permille = __atomic_load_n(&m->conf_permille, __ATOMIC_RELAXED);
        out->from_hold = __atomic_load_n(&m->from_hold, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s1 == __atomic_load_n(&g_pose18.mbox.seq, __ATOMIC_ACQUIRE)) {
            return out->generation != 0u;
        }
    }
    return 0;
}

/* ============================================================================
 * 3. Feature-Zone Settings, Events & Read-Only Menu Status
 * ============================================================================ */

extern void z8_pose18_pupil_set_gate(uint32_t enabled);
extern void z8_pose18_stick_set_mode(uint32_t generation, uint8_t overlay_mode);
extern uint64_t z8_pose18_stick_capture_ticket(uint32_t generation, int32_t gid, uint32_t frame_id);
extern void z8_pose18_stick_worker_clear(uint32_t generation, uint32_t frame_id);
extern void z8_pose18_stick_ingest_person_ex(
    uint64_t                  capture_ticket,
    uint32_t                  generation,
    int32_t                   gid,
    uint32_t                  frame_id,
    int32_t                   head_cx_q6,
    int32_t                   head_cy_q6,
    int32_t                   head_h_q6,
    int32_t                   torso_cx_q6,
    int32_t                   torso_cy_q6,
    uint8_t                   has_torso_ref,
    uint8_t                   has_measured_head,
    const z8_pose18_person_t *p_full_q6
);

z8_pose18_serial_t *z8_pose18_serial(void) {
    return p18_active_generation() ? &g_pose18.serial : (z8_pose18_serial_t *)0;
}

/* Feature state is zeroed at boot. A cancelled shutdown can arrive while
 * a worker is still finishing the previous frame. Do not zero its storage. */
void z8_pose18_on_start(void) {
    uint32_t ctl = __atomic_load_n(&g_pose18.control, __ATOMIC_RELAXED);
    ctl = (ctl + P18_NEXT_GENERATION) & ~P18_SUSPENDED;
    __atomic_store_n(&g_pose18.control, ctl, __ATOMIC_RELEASE);
    z8_pose18_pupil_set_gate((ctl & P18_ENABLED) != 0u);
    z8_pose18_stick_set_mode((ctl & P18_ENABLED) ? ctl : 0u,
                             (uint8_t)__atomic_load_n(&g_pose18_ext.overlay_mode, __ATOMIC_ACQUIRE));
}

void z8_pose18_on_shutdown(void) {
    uint32_t ctl = __atomic_load_n(&g_pose18.control, __ATOMIC_RELAXED);
    ctl = (ctl + P18_NEXT_GENERATION) | P18_SUSPENDED;
    __atomic_store_n(&g_pose18.control, ctl, __ATOMIC_RELEASE);
    z8_pose18_pupil_set_gate(0u);
    z8_pose18_stick_set_mode(0u, 0u);
}

void z8_pose18_apply_ex(uint8_t mode, uint8_t overlay) {
    uint32_t enabled = mode ? P18_ENABLED : 0u;
    uint32_t ovl = (overlay <= 2u) ? (uint32_t)overlay : 0u;
    __atomic_store_n(&g_pose18_ext.overlay_mode, ovl, __ATOMIC_RELEASE);
    uint32_t ctl = __atomic_load_n(&g_pose18.control, __ATOMIC_RELAXED);
    if ((ctl & P18_ENABLED) != enabled) {
        ctl = ((ctl + P18_NEXT_GENERATION) & ~P18_ENABLED) | enabled;
        __atomic_store_n(&g_pose18.control, ctl, __ATOMIC_RELEASE);
    }
    uint32_t active_gen = ((ctl & (P18_ENABLED | P18_SUSPENDED)) == P18_ENABLED) ? ctl : 0u;
    z8_pose18_pupil_set_gate(active_gen != 0u);
    z8_pose18_stick_set_mode(active_gen, (uint8_t)ovl);
}

void z8_pose18_apply(const uint8_t *values) {
    if (!values) {
        z8_pose18_apply_ex(0u, 0u);
        return;
    }
#ifdef Z8_POSE18_HOST_TEST
    /* Legacy host tests pass &uint8_t (1 byte on stack): NEVER dereference values[1] here! */
    uint32_t enabled = values[0] ? P18_ENABLED : 0u;
    uint32_t ctl = __atomic_load_n(&g_pose18.control, __ATOMIC_RELAXED);
    if ((ctl & P18_ENABLED) != enabled) {
        ctl = ((ctl + P18_NEXT_GENERATION) & ~P18_ENABLED) | enabled;
        __atomic_store_n(&g_pose18.control, ctl, __ATOMIC_RELEASE);
    }
    uint32_t active_gen = ((ctl & (P18_ENABLED | P18_SUSPENDED)) == P18_ENABLED) ? ctl : 0u;
    z8_pose18_pupil_set_gate(active_gen != 0u);
    z8_pose18_stick_set_mode(active_gen,
                             (uint8_t)__atomic_load_n(&g_pose18_ext.overlay_mode, __ATOMIC_ACQUIRE));
#else
    /* Firmware core/runtime/features/z8_features.c always passes uint8_t value[16]. */
    z8_pose18_apply_ex(values[0], values[1]);
#endif
}

static uint32_t p18_append_str(char *out, uint32_t pos, uint32_t cap, const char *s) {
    while (*s && pos + 1u < cap) out[pos++] = *s++;
    return pos;
}

static uint32_t p18_append_u32(char *out, uint32_t pos, uint32_t cap, uint32_t v) {
    char tmp[12];
    uint32_t n = 0u;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v > 0u && n < sizeof(tmp)) {
            tmp[n++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    while (n > 0u && pos + 1u < cap) {
        out[pos++] = tmp[--n];
    }
    return pos;
}

void z8_pose18_show_status(const uint8_t *values, char out[Z8_FEATURE_TEXT]) {
    (void)values;
    if (!out) return;
    z8_pose18_overlay_snap_t snap;
    const char *tag = "M1 ";
    if (z8_pose18_get_overlay_snapshot(&snap)) {
        if (snap.active_path == Z8_POSE18_PATH_POSE_HEAD || snap.active_path == Z8_POSE18_PATH_COAST) {
            tag = "P18 ";
        } else if (snap.active_path == Z8_POSE18_PATH_SUB_C2) {
            tag = "C2 ";
        }
    }
    uint32_t p = 0u;
    p = p18_append_str(out, p, Z8_FEATURE_TEXT, tag);
    p = p18_append_str(out, p, Z8_FEATURE_TEXT, "R:");
    p = p18_append_u32(out, p, Z8_FEATURE_TEXT, __atomic_load_n(&g_pose18.pose_runs, __ATOMIC_RELAXED));
    p = p18_append_str(out, p, Z8_FEATURE_TEXT, " H:");
    p = p18_append_u32(out, p, Z8_FEATURE_TEXT, __atomic_load_n(&g_pose18.b1_applies, __ATOMIC_RELAXED));
    p = p18_append_str(out, p, Z8_FEATURE_TEXT, " ");
    p = p18_append_u32(out, p, Z8_FEATURE_TEXT, (__atomic_load_n(&g_pose18.last_c2_us, __ATOMIC_RELAXED) + 500u) / 1000u);
    p = p18_append_str(out, p, Z8_FEATURE_TEXT, "ms");
    out[p] = '\0';
}

/* ============================================================================
 * 4. A7R6 Pre-Anchor Hygiene & 5-Tier Integer Torso-to-Head Geometry
 * ============================================================================ */

static int p18_kpt_measured(const z8_pose18_person_t *p, uint32_t idx, int32_t *out_x_q6, int32_t *out_y_q6) {
    if (((p->measured >> idx) & 1u) == 0u) return 0;
    if (p->conf[idx] < 6554u) return 0; /* 0.20 * 32768 = 6553.6 -> 6554 */
    *out_x_q6 = (int32_t)p->xy[idx][0];
    *out_y_q6 = (int32_t)p->xy[idx][1];
    return 1;
}

static void p18_clear_kpt(z8_pose18_person_t *p, uint32_t idx) {
    uint32_t bit = (1u << idx);
    p->measured &= ~bit;
    p->fallback &= ~bit;
    p->conf[idx] = 0u;
}

/* A7R6 Pre-Anchor Hygiene:
 *   - 25x squared 5-limb outlier filter (0xb090e88) around Neck(17) across
 *     {Nose(0)/EarMid(3,4), LSho(5), RSho(6), LHip(11), RHip(12)}
 *   - Ear-midpoint head reference (0xb0916b6) when Nose(0) is unmeasured and
 *     LEar(3)+REar(4) are peak-measured, NEVER setting eye bits 1 or 2!
 * Returns: 1 = Nose(0) head ref, 2 = EarMid(3,4) head ref, 0 = no head ref. */
int z8_pose18_hygiene_person_q6(
    z8_pose18_person_t *p,
    int32_t            *out_head_ref_x_q6,
    int32_t            *out_head_ref_y_q6
) {
    if (out_head_ref_x_q6) *out_head_ref_x_q6 = 0;
    if (out_head_ref_y_q6) *out_head_ref_y_q6 = 0;
    if (!p) return 0;

    int32_t nx = 0, ny = 0;
    int has_neck = p18_kpt_measured(p, 17u, &nx, &ny);

    int32_t hrx = 0, hry = 0;
    int head_kind = 0;
    if (p18_kpt_measured(p, 0u, &hrx, &hry)) {
        head_kind = 1;
    } else {
        int32_t e3x = 0, e3y = 0, e4x = 0, e4y = 0;
        if (p18_kpt_measured(p, 3u, &e3x, &e3y) && p18_kpt_measured(p, 4u, &e4x, &e4y)) {
            hrx = (e3x + e4x) / 2;
            hry = (e3y + e4y) / 2;
            head_kind = 2;
        }
    }

    if (has_neck) {
        int64_t ray_d2[5] = { -1, -1, -1, -1, -1 };
        int32_t rx = 0, ry = 0, n_rays = 0;
        if (head_kind != 0) {
            ray_d2[0] = p18_sq64(hrx - nx) + p18_sq64(hry - ny);
            n_rays++;
        }
        static const uint8_t k_limb_j[4] = { 5u, 6u, 11u, 12u };
        for (uint32_t r = 0u; r < 4u; ++r) {
            if (p18_kpt_measured(p, k_limb_j[r], &rx, &ry)) {
                ray_d2[r + 1u] = p18_sq64(rx - nx) + p18_sq64(ry - ny);
                n_rays++;
            }
        }
        if (n_rays >= 2) {
            int64_t max1 = -1, max2 = -1;
            for (uint32_t i = 0u; i < 5u; ++i) {
                if (ray_d2[i] < 0) continue;
                if (ray_d2[i] >= max1) {
                    max2 = max1;
                    max1 = ray_d2[i];
                } else if (ray_d2[i] > max2) {
                    max2 = ray_d2[i];
                }
            }
            if (max2 > 0) {
                for (uint32_t i = 0u; i < 5u; ++i) {
                    if (ray_d2[i] > 25 * max2) {
                        if (i == 0u) {
                            if (head_kind == 1) {
                                p18_clear_kpt(p, 0u);
                            } else if (head_kind == 2) {
                                p18_clear_kpt(p, 3u);
                                p18_clear_kpt(p, 4u);
                            }
                            head_kind = 0;
                        } else {
                            p18_clear_kpt(p, k_limb_j[i - 1u]);
                        }
                    }
                }
            }
        }
    }

    /* Re-check ear-midpoint if Nose(0) was rejected as an outlier while ears remain valid */
    if (head_kind == 0) {
        int32_t e3x = 0, e3y = 0, e4x = 0, e4y = 0;
        if (p18_kpt_measured(p, 3u, &e3x, &e3y) && p18_kpt_measured(p, 4u, &e4x, &e4y)) {
            hrx = (e3x + e4x) / 2;
            hry = (e3y + e4y) / 2;
            head_kind = 2;
        }
    }
    if (head_kind != 0) {
        if (out_head_ref_x_q6) *out_head_ref_x_q6 = hrx;
        if (out_head_ref_y_q6) *out_head_ref_y_q6 = hry;
    }
    return head_kind;
}

int z8_pose18_torso_geometry_q6(
    int32_t                   torso_cx_q6,
    int32_t                   torso_cy_q6,
    int32_t                   torso_w_q6,
    int32_t                   torso_h_q6,
    const z8_pose18_person_t *p,
    int32_t                  *out_hcx_q6,
    int32_t                  *out_hcy_q6,
    int32_t                  *out_hw_q6,
    int32_t                  *out_hh_q6,
    uint16_t                 *out_conf_permille
) {
    if (!p || torso_w_q6 <= 0 || torso_h_q6 <= 0) return 0;

    int32_t nx = 0, ny = 0, lx = 0, ly = 0, rx = 0, ry = 0;
    /* Strictly require peak-measured neck (17), lsho (5), and rsho (6)! */
    if (!p18_kpt_measured(p, 17u, &nx, &ny) ||
        !p18_kpt_measured(p,  5u, &lx, &ly) ||
        !p18_kpt_measured(p,  6u, &rx, &ry)) {
        return 0;
    }

    int32_t ux = (lx + rx) / 2;
    int32_t uy = (ly + ry) / 2;
    int32_t span = p18_hypot32(lx - rx, ly - ry);
    int32_t min_span = p18_max32(96, (17 * torso_w_q6 + 50) / 100); /* max(1.5px, 0.17*w) */
    int32_t max_span = (160 * torso_w_q6) / 100;                    /* 1.60*w */
    if (span < min_span || span > max_span || span <= 0) return 0;

    int32_t nu_dist = p18_hypot32(nx - ux, ny - uy);
    if (nu_dist > (34 * torso_h_q6) / 100) return 0;                /* |n - u| <= 0.34*h */

    int32_t neck_x = (ux + nx) / 2;
    int32_t neck_y = (uy + ny) / 2;
    if (p18_abs32(neck_x - torso_cx_q6) > (70 * torso_w_q6) / 100 ||
        p18_abs32(neck_y - torso_cy_q6) > (96 * torso_h_q6) / 100) {
        return 0;
    }

    /* Shoulder normal in Q14 (16384 = 1.0) */
    int32_t ax_q14 = (int32_t)(((int64_t)(ly - ry) * 16384) / (int64_t)span);
    int32_t ay_q14 = (int32_t)(((int64_t)(rx - lx) * 16384) / (int64_t)span);

    /* Hip / trunk direction vector: mean of measured hips (11, 12), else torso center */
    int32_t h11x = 0, h11y = 0, h12x = 0, h12y = 0;
    int m11 = p18_kpt_measured(p, 11u, &h11x, &h11y);
    int m12 = p18_kpt_measured(p, 12u, &h12x, &h12y);
    int32_t ref_x = torso_cx_q6;
    int32_t ref_y = torso_cy_q6;
    if (m11 && m12) {
        ref_x = (h11x + h12x) / 2;
        ref_y = (h11y + h12y) / 2;
    } else if (m11) {
        ref_x = h11x;
        ref_y = h11y;
    } else if (m12) {
        ref_x = h12x;
        ref_y = h12y;
    }

    int32_t bx = neck_x - ref_x;
    int32_t by = neck_y - ref_y;
    int64_t dot = (int64_t)ax_q14 * (int64_t)bx + (int64_t)ay_q14 * (int64_t)by;
    if (dot < 0) {
        ax_q14 = -ax_q14;
        ay_q14 = -ay_q14;
    }
    int32_t blen = p18_hypot32(bx, by);
    /* Require axis[1] <= 0.18 (2949 in Q14) and |body| >= 0.12*h */
    if (ay_q14 > 2949 || blen < (12 * torso_h_q6 + 50) / 100 || blen <= 0) {
        return 0;
    }

    int32_t bx_q14 = (int32_t)(((int64_t)bx * 16384) / (int64_t)blen);
    int32_t by_q14 = (int32_t)(((int64_t)by * 16384) / (int64_t)blen);
    int32_t vx_raw = 65 * ax_q14 + 35 * bx_q14;
    int32_t vy_raw = 65 * ay_q14 + 35 * by_q14;
    int32_t vlen   = p18_hypot32(vx_raw, vy_raw);
    if (vlen <= 0) return 0;

    int32_t vx_q14 = (int32_t)(((int64_t)vx_raw * 16384) / (int64_t)vlen);
    int32_t vy_q14 = (int32_t)(((int64_t)vy_raw * 16384) / (int64_t)vlen);

    int32_t side_q6 = p18_clamp32(
        (64 * span + 50) / 100,
        (32 * torso_h_q6 + 50) / 100,
        (53 * torso_h_q6 + 50) / 100
    );
    int32_t step_q6 = (86 * side_q6 + 50) / 100;
    int32_t hcx_q6  = neck_x + (int32_t)(((int64_t)step_q6 * (int64_t)vx_q14) / 16384);
    int32_t hcy_q6  = neck_y + (int32_t)(((int64_t)step_q6 * (int64_t)vy_q14) / 16384);

    if (hcx_q6 < 0 || hcx_q6 >= 384 * 64 || hcy_q6 < 0 || hcy_q6 >= 256 * 64) {
        return 0;
    }

    int32_t hw_q6 = side_q6;
    int32_t hh_q6 = (112 * side_q6 + 50) / 100;
    uint32_t avg_q15 = ((uint32_t)p->conf[17] + (uint32_t)p->conf[5] + (uint32_t)p->conf[6]) / 3u;
    uint32_t permille = (avg_q15 * 1000u + 16384u) >> 15;
    if (permille < 200u) permille = 200u;
    if (permille > 999u) permille = 999u;

    if (out_hcx_q6)        *out_hcx_q6        = hcx_q6;
    if (out_hcy_q6)        *out_hcy_q6        = hcy_q6;
    if (out_hw_q6)         *out_hw_q6         = hw_q6;
    if (out_hh_q6)         *out_hh_q6         = hh_q6;
    if (out_conf_permille) *out_conf_permille = (uint16_t)permille;
    return 1;
}

/* A7R6 5-Tier Multi-Tier Anchor (wrapping z8_pose18_torso_geometry_q6):
 *   Tier 1: >=2 peak-measured cranial points {0..4} tethered within 0.85 * torso_h of neck/torso-top
 *           (fused with Tier 2 when neck + both shoulders are also measured)
 *   Tier 2: Peak-measured Neck(17) + LSho(5) + RSho(6)
 *   Tier 3: !Neck(17) + peak-measured LSho(5) + RSho(6) (Neck* = (LSho+RSho)/2, conf * 7/8)
 *   Tier 4: Peak-measured Neck(17) + 1 near shoulder {5 or 6} (90-deg side-profile G6 fix, conf * 3/4) */
int z8_pose18_multi_tier_anchor_q6(
    int32_t                   torso_cx_q6,
    int32_t                   torso_cy_q6,
    int32_t                   torso_w_q6,
    int32_t                   torso_h_q6,
    const z8_pose18_person_t *p_full_q6,
    int32_t                  *out_hcx_q6,
    int32_t                  *out_hcy_q6,
    int32_t                  *out_hw_q6,
    int32_t                  *out_hh_q6,
    uint16_t                 *out_conf_permille,
    uint8_t                  *out_tier
) {
    if (out_tier) *out_tier = 0u;
    if (!p_full_q6 || torso_w_q6 <= 0 || torso_h_q6 <= 0) return 0;

    z8_pose18_person_t clean;
    p18_copy(&clean, p_full_q6, sizeof(clean));
    int32_t head_ref_x = 0, head_ref_y = 0;
    int head_kind = z8_pose18_hygiene_person_q6(&clean, &head_ref_x, &head_ref_y);

    int32_t nx = 0, ny = 0;
    int has_neck = p18_kpt_measured(&clean, 17u, &nx, &ny);
    int32_t teth_x = has_neck ? nx : torso_cx_q6;
    int32_t teth_y = has_neck ? ny : (torso_cy_q6 - torso_h_q6 / 2);
    int32_t max_teth = (85 * torso_h_q6 + 50) / 100;

    /* Evaluate Tier 2 (Neck + LSho + RSho) */
    int32_t t2_x = 0, t2_y = 0, t2_w = 0, t2_h = 0;
    uint16_t t2_conf = 0u;
    int t2_ok = z8_pose18_torso_geometry_q6(
        torso_cx_q6, torso_cy_q6, torso_w_q6, torso_h_q6, &clean,
        &t2_x, &t2_y, &t2_w, &t2_h, &t2_conf
    );

    /* Evaluate Tier 1 (>=2 tethered peak-measured cranial points {0..4}) */
    int32_t c_sum_x = 0, c_sum_y = 0;
    int32_t c_min_x = 384 * 64, c_max_x = 0, c_min_y = 256 * 64, c_max_y = 0;
    uint32_t c_sum_conf = 0u, n_cran = 0u;
    int32_t single_cx = 0, single_cy = 0;
    int has_single_cran = 0;
    for (uint32_t j = 0u; j < 5u; ++j) {
        int32_t kx = 0, ky = 0;
        if (!p18_kpt_measured(&clean, j, &kx, &ky)) continue;
        if (p18_hypot32(kx - teth_x, ky - teth_y) > max_teth) continue;
        if (p18_abs32(kx - torso_cx_q6) > torso_w_q6 + (25 * torso_h_q6) / 100) continue;
        c_sum_x += kx;
        c_sum_y += ky;
        if (kx < c_min_x) c_min_x = kx;
        if (kx > c_max_x) c_max_x = kx;
        if (ky < c_min_y) c_min_y = ky;
        if (ky > c_max_y) c_max_y = ky;
        c_sum_conf += (uint32_t)clean.conf[j];
        if (!has_single_cran) {
            single_cx = kx;
            single_cy = ky;
            has_single_cran = 1;
        }
        n_cran++;
    }
    if (n_cran >= 2u) {
        int32_t cx_c = c_sum_x / (int32_t)n_cran;
        int32_t cy_c = c_sum_y / (int32_t)n_cran;
        uint32_t avg_q15 = c_sum_conf / n_cran;
        uint32_t pm = (avg_q15 * 1000u + 16384u) >> 15;
        pm = (uint32_t)p18_clamp32((int32_t)pm, 200, 999);
        int32_t hcx = cx_c, hcy = cy_c, hw = 0, hh = 0;
        if (t2_ok) {
            hcx = (65 * cx_c + 35 * t2_x + 50) / 100;
            hcy = (65 * cy_c + 35 * t2_y + 50) / 100;
            hw  = t2_w;
            hh  = t2_h;
            if (t2_conf > pm) pm = t2_conf;
        } else {
            int32_t c_span = p18_max32(c_max_x - c_min_x, c_max_y - c_min_y);
            int32_t side = p18_clamp32(
                p18_max32(c_span * 2, (38 * torso_h_q6 + 50) / 100),
                (32 * torso_h_q6 + 50) / 100,
                (53 * torso_h_q6 + 50) / 100
            );
            hw = side;
            hh = (112 * side + 50) / 100;
        }
        if (hcx >= 0 && hcx < 384 * 64 && hcy >= 0 && hcy < 256 * 64) {
            if (out_hcx_q6)        *out_hcx_q6        = hcx;
            if (out_hcy_q6)        *out_hcy_q6        = hcy;
            if (out_hw_q6)         *out_hw_q6         = hw;
            if (out_hh_q6)         *out_hh_q6         = hh;
            if (out_conf_permille) *out_conf_permille = (uint16_t)pm;
            if (out_tier)          *out_tier          = 1u;
            return 1;
        }
    }

    if (t2_ok) {
        if (out_hcx_q6)        *out_hcx_q6        = t2_x;
        if (out_hcy_q6)        *out_hcy_q6        = t2_y;
        if (out_hw_q6)         *out_hw_q6         = t2_w;
        if (out_hh_q6)         *out_hh_q6         = t2_h;
        if (out_conf_permille) *out_conf_permille = t2_conf;
        if (out_tier)          *out_tier          = 2u;
        return 1;
    }

    /* Tier 3 (0xb331c64): !Neck(17) + peak-measured LSho(5) + RSho(6) -> Neck* = (LSho+RSho)/2, conf * 7/8 */
    int32_t lx = 0, ly = 0, rx = 0, ry = 0;
    int m5 = p18_kpt_measured(&clean, 5u, &lx, &ly);
    int m6 = p18_kpt_measured(&clean, 6u, &rx, &ry);
    if (!has_neck && m5 && m6) {
        z8_pose18_person_t syn;
        p18_copy(&syn, &clean, sizeof(syn));
        syn.xy[17][0] = (int16_t)((lx + rx) / 2);
        syn.xy[17][1] = (int16_t)((ly + ry) / 2);
        syn.conf[17]  = (uint16_t)(((uint32_t)clean.conf[5] + (uint32_t)clean.conf[6]) / 2u);
        syn.measured |= (1u << 17);
        int32_t t3_x = 0, t3_y = 0, t3_w = 0, t3_h = 0;
        uint16_t t3_conf = 0u;
        if (z8_pose18_torso_geometry_q6(torso_cx_q6, torso_cy_q6, torso_w_q6, torso_h_q6, &syn,
                                        &t3_x, &t3_y, &t3_w, &t3_h, &t3_conf)) {
            uint32_t pm = ((uint32_t)t3_conf * 7u + 4u) / 8u;
            pm = (uint32_t)p18_clamp32((int32_t)pm, 200, 999);
            if (out_hcx_q6)        *out_hcx_q6        = t3_x;
            if (out_hcy_q6)        *out_hcy_q6        = t3_y;
            if (out_hw_q6)         *out_hw_q6         = t3_w;
            if (out_hh_q6)         *out_hh_q6         = t3_h;
            if (out_conf_permille) *out_conf_permille = (uint16_t)pm;
            if (out_tier)          *out_tier          = 3u;
            return 1;
        }
    }

    /* Tier 4 (0xb331bca): Peak-measured Neck(17) + 1 near shoulder {5 or 6} (90-deg side-profile G6 fix!) */
    if (has_neck && (m5 || m6)) {
        uint32_t s_idx = 0u;
        int32_t sx = 0, sy = 0;
        int have_sho = 0;
        int32_t d_lo = (10 * torso_w_q6 + 50) / 100;
        int32_t d_hi = (95 * torso_w_q6 + 50) / 100;
        if (m5) {
            int32_t d5 = p18_hypot32(lx - nx, ly - ny);
            if (d5 >= d_lo && d5 <= d_hi) {
                s_idx = 5u; sx = lx; sy = ly; have_sho = 1;
            }
        }
        if (m6) {
            int32_t d6 = p18_hypot32(rx - nx, ry - ny);
            if (d6 >= d_lo && d6 <= d_hi && (!have_sho || clean.conf[6] > clean.conf[5])) {
                s_idx = 6u; sx = rx; sy = ry; have_sho = 1;
            }
        }
        (void)sx; (void)sy;
        if (have_sho &&
            p18_abs32(nx - torso_cx_q6) <= (75 * torso_w_q6) / 100 &&
            p18_abs32(ny - torso_cy_q6) <= (96 * torso_h_q6) / 100) {
            int32_t h11x = 0, h11y = 0, h12x = 0, h12y = 0;
            int m11 = p18_kpt_measured(&clean, 11u, &h11x, &h11y);
            int m12 = p18_kpt_measured(&clean, 12u, &h12x, &h12y);
            int32_t ref_x = torso_cx_q6;
            int32_t ref_y = torso_cy_q6;
            if (m11 && m12) { ref_x = (h11x + h12x) / 2; ref_y = (h11y + h12y) / 2; }
            else if (m11)   { ref_x = h11x; ref_y = h11y; }
            else if (m12)   { ref_x = h12x; ref_y = h12y; }

            int32_t bx = nx - ref_x;
            int32_t by = ny - ref_y;
            int32_t blen = p18_hypot32(bx, by);
            if (blen >= (12 * torso_h_q6 + 50) / 100 && blen > 0) {
                int32_t bx_q14 = (int32_t)(((int64_t)bx * 16384) / (int64_t)blen);
                int32_t by_q14 = (int32_t)(((int64_t)by * 16384) / (int64_t)blen);
                if (by_q14 <= 2949) {
                    int32_t side_q6 = p18_clamp32(
                        (40 * torso_h_q6 + 50) / 100,
                        (32 * torso_h_q6 + 50) / 100,
                        (52 * torso_h_q6 + 50) / 100
                    );
                    int32_t step_q6 = (105 * side_q6 + 50) / 100;
                    int32_t hcx = nx + (int32_t)(((int64_t)step_q6 * (int64_t)bx_q14) / 16384);
                    int32_t hcy = ny + (int32_t)(((int64_t)step_q6 * (int64_t)by_q14) / 16384);
                    if (head_kind != 0 && p18_hypot32(head_ref_x - nx, head_ref_y - ny) <= max_teth) {
                        hcx = (60 * head_ref_x + 40 * hcx + 50) / 100;
                        hcy = (60 * head_ref_y + 40 * hcy + 50) / 100;
                    } else if (has_single_cran) {
                        hcx = (55 * single_cx + 45 * hcx + 50) / 100;
                        hcy = (55 * single_cy + 45 * hcy + 50) / 100;
                    }
                    if (hcx >= 0 && hcx < 384 * 64 && hcy >= 0 && hcy < 256 * 64) {
                        uint32_t avg_q15 = ((uint32_t)clean.conf[17] + (uint32_t)clean.conf[s_idx]) / 2u;
                        uint32_t pm = (((avg_q15 * 1000u + 16384u) >> 15) * 3u + 2u) / 4u;
                        pm = (uint32_t)p18_clamp32((int32_t)pm, 200, 999);
                        if (out_hcx_q6)        *out_hcx_q6        = hcx;
                        if (out_hcy_q6)        *out_hcy_q6        = hcy;
                        if (out_hw_q6)         *out_hw_q6         = side_q6;
                        if (out_hh_q6)         *out_hh_q6         = (112 * side_q6 + 50) / 100;
                        if (out_conf_permille) *out_conf_permille = (uint16_t)pm;
                        if (out_tier)          *out_tier          = 4u;
                        return 1;
                    }
                }
            }
        }
    }

    return 0;
}

/* ============================================================================
 * 5. Union ROI, A7R6 6-Slot x 20-Sample UnitPose Matcher & Crossing Guard
 * ============================================================================ */

typedef struct p18_box {
    int32_t x0, y0, x1, y1; /* Q6 pixel coords in 384x256 CV space */
} p18_box_t;

static p18_box_t p18_make_box_q6(int16_t cx, int16_t cy, int16_t w, int16_t h) {
    p18_box_t b;
    int32_t x = (int32_t)cx * 64;
    int32_t y = (int32_t)cy * 64;
    int32_t bw = p18_max32(0, (int32_t)w * 64);
    int32_t bh = p18_max32(0, (int32_t)h * 64);
    b.x0 = p18_clamp32(x - bw / 2, 0, 384 * 64);
    b.y0 = p18_clamp32(y - bh / 2, 0, 256 * 64);
    b.x1 = p18_clamp32(x + bw / 2, b.x0, 384 * 64);
    b.y1 = p18_clamp32(y + bh / 2, b.y0, 256 * 64);
    return b;
}

static p18_box_t p18_subj_head_proxy_q6(const z8_pose18_subj_t *s) {
    if (s->has_face && s->face_w > 0 && s->face_h > 0) {
        return p18_make_box_q6(s->face_cx, s->face_cy, s->face_w, s->face_h);
    }
    if (s->has_head && s->head_w > 0 && s->head_h > 0) {
        return p18_make_box_q6(s->head_cx, s->head_cy, s->head_w, s->head_h);
    }
    if (s->has_body && s->body_w > 0 && s->body_h > 0) {
        int16_t hcy = (int16_t)p18_clamp32((int32_t)s->body_cy - ((int32_t)s->body_h * 32) / 100, 0, 255);
        int16_t hw  = (int16_t)p18_max32(8, ((int32_t)s->body_w * 55) / 100);
        int16_t hh  = (int16_t)p18_max32(8, ((int32_t)s->body_h * 50) / 100);
        return p18_make_box_q6(s->body_cx, hcy, hw, hh);
    }
    p18_box_t z = { 0, 0, 0, 0 };
    return z;
}

static p18_box_t p18_subj_envelope_q6(const z8_pose18_subj_t *s, int mask_head_face) {
    p18_box_t b = { 0, 0, 0, 0 };
    int have = 0;
    if (s->has_body && s->body_w > 0 && s->body_h > 0) {
        int32_t cx = (int32_t)s->body_cx * 64;
        int32_t cy = (int32_t)s->body_cy * 64;
        int32_t w  = (int32_t)s->body_w  * 64;
        int32_t h  = (int32_t)s->body_h  * 64;
        /* Full-person envelope from chest/torso: (x, y + 0.25*h, 1.40*w, 2.42*h) */
        int32_t ecx = cx;
        int32_t ecy = cy + (h / 4);
        int32_t ew  = (w * 140) / 100;
        int32_t eh  = (h * 242) / 100;
        b.x0 = p18_min32(cx - w / 2, ecx - ew / 2);
        b.y0 = p18_min32(cy - h / 2, ecy - eh / 2);
        b.x1 = p18_max32(cx + w / 2, ecx + ew / 2);
        b.y1 = p18_max32(cy + h / 2, ecy + eh / 2);
        have = 1;
    }
    if (!mask_head_face && s->has_head && s->head_w > 0 && s->head_h > 0) {
        int32_t hx0 = ((int32_t)s->head_cx * 64) - ((int32_t)s->head_w * 32);
        int32_t hy0 = ((int32_t)s->head_cy * 64) - ((int32_t)s->head_h * 32);
        int32_t hx1 = hx0 + (int32_t)s->head_w * 64;
        int32_t hy1 = hy0 + (int32_t)s->head_h * 64;
        if (!have) { b.x0 = hx0; b.y0 = hy0; b.x1 = hx1; b.y1 = hy1; have = 1; }
        else {
            b.x0 = p18_min32(b.x0, hx0); b.y0 = p18_min32(b.y0, hy0);
            b.x1 = p18_max32(b.x1, hx1); b.y1 = p18_max32(b.y1, hy1);
        }
    }
    if (!mask_head_face && s->has_face && s->face_w > 0 && s->face_h > 0) {
        int32_t fx0 = ((int32_t)s->face_cx * 64) - ((int32_t)s->face_w * 32);
        int32_t fy0 = ((int32_t)s->face_cy * 64) - ((int32_t)s->face_h * 32);
        int32_t fx1 = fx0 + (int32_t)s->face_w * 64;
        int32_t fy1 = fy0 + (int32_t)s->face_h * 64;
        if (!have) { b.x0 = fx0; b.y0 = fy0; b.x1 = fx1; b.y1 = fy1; have = 1; }
        else {
            b.x0 = p18_min32(b.x0, fx0); b.y0 = p18_min32(b.y0, fy0);
            b.x1 = p18_max32(b.x1, fx1); b.y1 = p18_max32(b.y1, fy1);
        }
    }
    b.x0 = p18_clamp32(b.x0, 0, 384 * 64);
    b.y0 = p18_clamp32(b.y0, 0, 256 * 64);
    b.x1 = p18_clamp32(b.x1, b.x0, 384 * 64);
    b.y1 = p18_clamp32(b.y1, b.y0, 256 * 64);
    return b;
}

static int64_t p18_box_area(p18_box_t b) {
    int32_t w = p18_max32(0, b.x1 - b.x0);
    int32_t h = p18_max32(0, b.y1 - b.y0);
    return (int64_t)w * (int64_t)h;
}

static int64_t p18_box_inter(p18_box_t a, p18_box_t b) {
    int32_t ix0 = p18_max32(a.x0, b.x0);
    int32_t iy0 = p18_max32(a.y0, b.y0);
    int32_t ix1 = p18_min32(a.x1, b.x1);
    int32_t iy1 = p18_min32(a.y1, b.y1);
    if (ix1 <= ix0 || iy1 <= iy0) return 0;
    return (int64_t)(ix1 - ix0) * (int64_t)(iy1 - iy0);
}

static int p18_boxes_overlap_pct(p18_box_t a, p18_box_t b, int32_t min_pct) {
    int64_t aa = p18_box_area(a);
    int64_t ab = p18_box_area(b);
    int64_t mn = (aa < ab) ? aa : ab;
    if (mn <= 0) return 0;
    int64_t inter = p18_box_inter(a, b);
    return (inter * 100 >= mn * (int64_t)min_pct) ? 1 : 0;
}

/* Detect A7R6 HH / HB / BH / BB 2-person crossing & contested primary head/face */
static void p18_eval_crossing(
    const z8_pose18_subj_t *subjs,
    uint32_t                n_subjs,
    int32_t                 pri_idx,
    int                    *out_crossing,
    int                    *out_head_contested,
    int                    *out_face_contested
) {
    *out_crossing       = 0;
    *out_head_contested = 0;
    *out_face_contested = 0;
    if (!subjs || pri_idx < 0 || (uint32_t)pri_idx >= n_subjs || n_subjs < 2u) return;

    const z8_pose18_subj_t *pri = &subjs[pri_idx];
    p18_box_t ph = p18_subj_head_proxy_q6(pri);
    p18_box_t pb = (pri->has_body && pri->body_w > 0 && pri->body_h > 0)
                 ? p18_make_box_q6(pri->body_cx, pri->body_cy, pri->body_w, pri->body_h)
                 : p18_subj_envelope_q6(pri, 1);

    for (uint32_t i = 0u; i < n_subjs; ++i) {
        if ((int32_t)i == pri_idx) continue;
        const z8_pose18_subj_t *oth = &subjs[i];
        p18_box_t oh = p18_subj_head_proxy_q6(oth);
        p18_box_t ob = (oth->has_body && oth->body_w > 0 && oth->body_h > 0)
                     ? p18_make_box_q6(oth->body_cx, oth->body_cy, oth->body_w, oth->body_h)
                     : p18_subj_envelope_q6(oth, 1);

        int hh = p18_boxes_overlap_pct(ph, oh, 12);
        if (!hh && p18_box_area(ph) > 0 && p18_box_area(oh) > 0) {
            int32_t pcx = (ph.x0 + ph.x1) / 2, pcy = (ph.y0 + ph.y1) / 2;
            int32_t ocx = (oh.x0 + oh.x1) / 2, ocy = (oh.y0 + oh.y1) / 2;
            int32_t span_w = (ph.x1 - ph.x0) + (oh.x1 - oh.x0);
            int32_t span_h = (ph.y1 - ph.y0) + (oh.y1 - oh.y0);
            if (p18_abs32(pcx - ocx) * 100 <= 58 * span_w &&
                p18_abs32(pcy - ocy) * 100 <= 58 * span_h) {
                hh = 1;
            }
        }
        int hb = p18_boxes_overlap_pct(ph, ob, 15);
        int bh = p18_boxes_overlap_pct(pb, oh, 15);
        int bb = p18_boxes_overlap_pct(pb, ob, 15);
        if (hh || hb || bh || bb) {
            *out_crossing = 1;
            if (pri->has_head && !pri->has_eye && (hh || hb)) {
                *out_head_contested = 1;
            }
            if (pri->has_face && !pri->has_eye && (hh || hb) &&
                pri->face_rank > 0u && pri->face_rank < 720u) {
                *out_face_contested = 1;
            }
        }
    }
}

/* Extract A7R6 5-vector rays from Neck -> [Head, RSho(6), LSho(5), RHip(12), LHip(11)] */
static uint8_t p18_extract_5rays_q6(
    const z8_pose18_person_t *raw_p,
    int16_t                   out_dx[P18_UNIT_POSE_RAYS],
    int16_t                   out_dy[P18_UNIT_POSE_RAYS]
) {
    for (uint32_t r = 0u; r < P18_UNIT_POSE_RAYS; ++r) {
        out_dx[r] = 0;
        out_dy[r] = 0;
    }
    z8_pose18_person_t clean;
    p18_copy(&clean, raw_p, sizeof(clean));
    int32_t hrx = 0, hry = 0;
    int head_kind = z8_pose18_hygiene_person_q6(&clean, &hrx, &hry);

    int32_t nx = 0, ny = 0;
    if (!p18_kpt_measured(&clean, 17u, &nx, &ny)) {
        int32_t lx = 0, ly = 0, rx = 0, ry = 0;
        if (!p18_kpt_measured(&clean, 5u, &lx, &ly) ||
            !p18_kpt_measured(&clean, 6u, &rx, &ry)) {
            return 0u;
        }
        nx = (lx + rx) / 2;
        ny = (ly + ry) / 2;
    }

    uint8_t mask = 0u;
    if (head_kind != 0) {
        out_dx[0] = (int16_t)p18_clamp32(hrx - nx, -32000, 32000);
        out_dy[0] = (int16_t)p18_clamp32(hry - ny, -32000, 32000);
        mask |= (1u << 0);
    }
    static const uint8_t k_ray_kpt[4] = { 6u, 5u, 12u, 11u };
    for (uint32_t i = 0u; i < 4u; ++i) {
        int32_t kx = 0, ky = 0;
        if (p18_kpt_measured(&clean, k_ray_kpt[i], &kx, &ky)) {
            out_dx[i + 1u] = (int16_t)p18_clamp32(kx - nx, -32000, 32000);
            out_dy[i + 1u] = (int16_t)p18_clamp32(ky - ny, -32000, 32000);
            mask |= (uint8_t)(1u << (i + 1u));
        }
    }
    return mask;
}

static p18_unit_slot_t *p18_find_or_alloc_unit_slot(int32_t gid, uint32_t fid, int alloc_if_missing) {
    if (gid < 0) return (p18_unit_slot_t *)0;
    int32_t free_i = -1;
    uint32_t oldest_age = 0u;
    int32_t oldest_i = 0;
    for (uint32_t i = 0u; i < P18_MAX_SUBJ_SLOTS; ++i) {
        p18_unit_slot_t *sl = &g_pose18_ext.unit_slots[i];
        if (sl->in_use && sl->gid == gid) {
            if ((uint32_t)(fid - sl->last_fid) > 24u) {
                p18_zero(sl, sizeof(*sl));
                sl->in_use   = 1u;
                sl->gid      = gid;
                sl->last_fid = fid;
            }
            return sl;
        }
        if (!sl->in_use && free_i < 0) {
            free_i = (int32_t)i;
        } else if (sl->in_use) {
            uint32_t age = fid - sl->last_fid;
            if (age >= oldest_age) {
                oldest_age = age;
                oldest_i   = (int32_t)i;
            }
        }
    }
    if (!alloc_if_missing) return (p18_unit_slot_t *)0;
    int32_t pick = (free_i >= 0) ? free_i : oldest_i;
    p18_unit_slot_t *sl = &g_pose18_ext.unit_slots[pick];
    p18_zero(sl, sizeof(*sl));
    sl->in_use   = 1u;
    sl->gid      = gid;
    sl->last_fid = fid;
    return sl;
}

/* A7R6 UnitPose 5-vector score in Q15 [0..32768], k = [2/3, 1, 1, 2/3, 2/3],
 * double-weighted latest sample, never wiped on 2D sign flip! Returns -1 if no history yet. */
static int32_t p18_unit_pose_score_q15(
    const p18_unit_slot_t    *slot,
    const z8_pose18_person_t *cand,
    int32_t                   scale_q6
) {
    if (!slot || !slot->in_use || slot->count == 0u) return -1;
    int16_t cdx[P18_UNIT_POSE_RAYS], cdy[P18_UNIT_POSE_RAYS];
    uint8_t cmask = p18_extract_5rays_q6(cand, cdx, cdy);
    if (cmask == 0u) return 16384;

    static const int32_t k_ray_w[P18_UNIT_POSE_RAYS] = { 2, 3, 3, 2, 2 }; /* [2/3, 1, 1, 2/3, 2/3] * 3 */
    int32_t norm_q6 = p18_max32(scale_q6, 16 * 64);
    int64_t sum_sc = 0;
    int32_t sum_w = 0, shared_rays = 0;

    for (uint32_t r = 0u; r < P18_UNIT_POSE_RAYS; ++r) {
        if (((cmask >> r) & 1u) == 0u) continue;
        int64_t r_dx_acc = 0, r_dy_acc = 0;
        int32_t r_w_acc = 0;
        for (uint32_t k = 0u; k < (uint32_t)slot->count; ++k) {
            uint32_t idx = ((uint32_t)slot->head_idx + P18_UNIT_POSE_RING - k) % P18_UNIT_POSE_RING;
            if (((slot->mask[idx] >> r) & 1u) == 0u) continue;
            int32_t sw = (k == 0u) ? 2 : 1; /* double-weight latest sample! */
            r_dx_acc += (int64_t)slot->dx_q6[idx][r] * (int64_t)sw;
            r_dy_acc += (int64_t)slot->dy_q6[idx][r] * (int64_t)sw;
            r_w_acc  += sw;
        }
        if (r_w_acc <= 0) continue;
        int32_t ref_dx = (int32_t)(r_dx_acc / (int64_t)r_w_acc);
        int32_t ref_dy = (int32_t)(r_dy_acc / (int64_t)r_w_acc);
        int32_t err    = p18_hypot32((int32_t)cdx[r] - ref_dx, (int32_t)cdy[r] - ref_dy);
        int32_t pen    = p18_clamp32((int32_t)(((int64_t)err * 32768) / (int64_t)norm_q6), 0, 32768);
        int32_t r_sc   = 32768 - pen;
        sum_sc += (int64_t)r_sc * (int64_t)k_ray_w[r];
        sum_w  += k_ray_w[r];
        shared_rays++;
    }
    if (shared_rays < 2 || sum_w <= 0) return 16384;
    return (int32_t)(sum_sc / (int64_t)sum_w);
}

static void p18_unit_pose_push(
    p18_unit_slot_t          *slot,
    uint32_t                  fid,
    const z8_pose18_person_t *matched,
    int                       cross_freeze
) {
    if (!slot) return;
    slot->last_fid     = fid;
    slot->cross_freeze = (uint8_t)(cross_freeze ? 1u : 0u);
    if (cross_freeze) return; /* Freeze UnitPose 20-sample ring update during 2-person crossing! */

    int16_t dx[P18_UNIT_POSE_RAYS], dy[P18_UNIT_POSE_RAYS];
    uint8_t mask = p18_extract_5rays_q6(matched, dx, dy);
    if (mask == 0u) return;

    uint8_t nxt = (slot->count == 0u) ? 0u : (uint8_t)(((uint32_t)slot->head_idx + 1u) % P18_UNIT_POSE_RING);
    for (uint32_t r = 0u; r < P18_UNIT_POSE_RAYS; ++r) {
        slot->dx_q6[nxt][r] = dx[r];
        slot->dy_q6[nxt][r] = dy[r];
    }
    slot->mask[nxt] = mask;
    slot->head_idx  = nxt;
    if (slot->count < P18_UNIT_POSE_RING) slot->count++;
}

/* Q15 matching score with head and face regions excluded (32768 = 1.0). */
static int32_t p18_compat_q15(p18_box_t subj_env, const z8_pose18_person_t *p_full) {
    if (p_full->score < 6554u) return 0; /* THRESHOLD = 0.20 */
    p18_box_t pb = {
        p18_clamp32(p_full->box[0], 0, 384 * 64),
        p18_clamp32(p_full->box[1], 0, 256 * 64),
        p18_clamp32(p_full->box[2], 0, 384 * 64),
        p18_clamp32(p_full->box[3], 0, 256 * 64)
    };
    int64_t A = p18_box_area(subj_env);
    int64_t B = p18_box_area(pb);
    int64_t mn = (A < B) ? A : B;
    int64_t mx = (A > B) ? A : B;
    if (mn <= 0 || mn * 5 < mx) return 0; /* min(A,B) < 0.20 * max(A,B) */

    int32_t diag = p18_hypot32(subj_env.x1 - subj_env.x0, subj_env.y1 - subj_env.y0);
    int32_t mcx_a = (subj_env.x0 + subj_env.x1) / 2, mcy_a = (subj_env.y0 + subj_env.y1) / 2;
    int32_t mcx_b = (pb.x0 + pb.x1) / 2,             mcy_b = (pb.y0 + pb.y1) / 2;
    if (p18_hypot32(mcx_a - mcx_b, mcy_a - mcy_b) * 2 > diag) return 0;

    int64_t inter = p18_box_inter(subj_env, pb);
    int64_t uni   = A + B - inter;
    if (uni <= 0 || inter * 5 < uni) return 0; /* IoU < 0.20 */

    int32_t iou_q15 = (int32_t)((inter * 32768) / uni);
    int32_t cov_q15 = (int32_t)((inter * 32768) / mn);
    int32_t sc_q15  = (p_full->score > 32768u) ? 32768 : (int32_t)p_full->score;
    return (65 * iou_q15 + 15 * cov_q15 + 10 * sc_q15 + 50) / 100;
}

static void p18_unmap_person_q6(
    z8_pose18_person_t *p,
    int32_t cv_x0, int32_t cv_y0, int32_t cv_w, int32_t cv_h
) {
    int32_t ox = cv_x0 * 64;
    int32_t oy = cv_y0 * 64;
    p->box[0] = (int16_t)p18_clamp32(ox + (((int32_t)p->box[0] * cv_w + 192) / 384), 0, 384 * 64);
    p->box[1] = (int16_t)p18_clamp32(oy + (((int32_t)p->box[1] * cv_h + 128) / 256), 0, 256 * 64);
    p->box[2] = (int16_t)p18_clamp32(ox + (((int32_t)p->box[2] * cv_w + 192) / 384), 0, 384 * 64);
    p->box[3] = (int16_t)p18_clamp32(oy + (((int32_t)p->box[3] * cv_h + 128) / 256), 0, 256 * 64);
    for (uint32_t j = 0u; j < Z8_POSE18_NUM_KPTS; ++j) {
        if (((p->measured | p->fallback) & (1u << j)) == 0u) continue;
        p->xy[j][0] = (int16_t)p18_clamp32(ox + (((int32_t)p->xy[j][0] * cv_w + 192) / 384), 0, 384 * 64);
        p->xy[j][1] = (int16_t)p18_clamp32(oy + (((int32_t)p->xy[j][1] * cv_h + 128) / 256), 0, 256 * 64);
    }
    if (p->face_peak[4] > 0) {
        p->face_peak[0] = p18_clamp32(ox + ((p->face_peak[0] * cv_w + 192) / 384), 0, 384 * 64);
        p->face_peak[1] = p18_clamp32(oy + ((p->face_peak[1] * cv_h + 128) / 256), 0, 256 * 64);
        p->face_peak[2] = (p->face_peak[2] * cv_w + 192) / 384;
        p->face_peak[3] = (p->face_peak[3] * cv_h + 128) / 256;
    }
    /* Unmap Type-C body-center-to-face vector (already decoded as crop-space Q6 in decode.c);
     * invalidate out-of-crop regressions BEFORE clamping so border clamps never fake valid faces! */
    if (p->face_vec[2] > 0) {
        if (p->face_vec[0] < 0 || p->face_vec[0] > 384 * 64 ||
            p->face_vec[1] < 0 || p->face_vec[1] > 256 * 64) {
            p->face_vec[0] = 0;
            p->face_vec[1] = 0;
            p->face_vec[2] = 0;
        } else {
            p->face_vec[0] = p18_clamp32(ox + (int32_t)(((int64_t)p->face_vec[0] * cv_w + 192) / 384), 0, 384 * 64);
            p->face_vec[1] = p18_clamp32(oy + (int32_t)(((int64_t)p->face_vec[1] * cv_h + 128) / 256), 0, 256 * 64);
        }
    }
}

static void p18_fill_overlay_kpts(
    const z8_pose18_person_t *p,
    z8_pose18_overlay_snap_t *ovl
) {
    ovl->n_vis_kpts    = 0u;
    ovl->kpt_head_mask = 0u;
    if (!p) return;
    static const uint8_t k_vis_order[10] = { 0u, 3u, 4u, 17u, 5u, 6u, 7u, 8u, 11u, 12u };
    for (uint32_t i = 0u; i < 10u; ++i) {
        uint32_t j = (uint32_t)k_vis_order[i];
        int32_t kx = 0, ky = 0;
        if (!p18_kpt_measured(p, j, &kx, &ky)) continue;
        uint32_t idx = ovl->n_vis_kpts++;
        ovl->kpts_xy_q6[idx][0] = (int16_t)kx;
        ovl->kpts_xy_q6[idx][1] = (int16_t)ky;
        if (j <= 4u || j == 17u) {
            ovl->kpt_head_mask |= (uint8_t)(1u << idx);
        }
    }
}

/* The network runs on every second tick, or every fourth while the eye pass is busy. Measured joints
 * are handed on through the ticks between, so the skeleton does not blink at any CV frame rate. */
#define P18_JOINT_TICKS 4u

/* Nikon follows this person by itself, so nothing here may steer the focus: tell the overlay only.
 * Same thread as p18_ovl_publish, so the box can be read directly. */
static void p18_ovl_native(uint32_t gen, int32_t gid, uint32_t frame_id) {
    const p18_ovl_mbox_t *o = &g_pose18_ext.ovl;
    z8_pose18_overlay_snap_t ovl;
    p18_zero(&ovl, sizeof(ovl));
    if (o->generation == gen && o->snap.gid == gid && o->snap.n_vis_kpts > 0u &&
        o->snap.active_path == Z8_POSE18_PATH_MAIN_IPU0 && ++g_pose18_ext.joint_ticks < P18_JOINT_TICKS)
        p18_copy(&ovl, &o->snap, sizeof(ovl));
    ovl.frame_id     = frame_id;
    ovl.gid          = gid;
    ovl.overlay_mode = (uint8_t)__atomic_load_n(&g_pose18_ext.overlay_mode, __ATOMIC_ACQUIRE);
    ovl.active_path  = Z8_POSE18_PATH_MAIN_IPU0;
    p18_ovl_publish(gen, &ovl);
}

/* ============================================================================
 * 6. Runtime Step & Hook B1 Causal Head Anchor Application
 * ============================================================================ */

static void p18_update_track_continuity(int32_t pri_gid, uint32_t frame_id) {
    if (pri_gid < 0) {
        p18_zero(&g_pose18.hist, sizeof(g_pose18.hist));
        g_pose18.hist.gid = -1;
        return;
    }
    if (g_pose18.hist.gid != pri_gid) {
        p18_zero(&g_pose18.hist, sizeof(g_pose18.hist));
        g_pose18.hist.gid           = pri_gid;
        g_pose18.hist.last_seen_fid = frame_id;
        g_pose18.hist.seen_streak   = 1u;
        return;
    }
    uint32_t gap = frame_id - g_pose18.hist.last_seen_fid;
    /* 30 Hz worker vs 60/120 Hz CV frame_id can advance by 1..4 per worker tick; >6 = track gap */
    if (gap > 6u) {
        p18_zero(&g_pose18.hist, sizeof(g_pose18.hist));
        g_pose18.hist.gid           = pri_gid;
        g_pose18.hist.last_seen_fid = frame_id;
        g_pose18.hist.seen_streak   = 1u;
        return;
    }
    if (gap > 0u) {
        g_pose18.hist.last_seen_fid = frame_id;
        g_pose18.hist.seen_streak++;
    }
}

static int p18_try_publish_causal_hold(
    const z8_pose18_subj_t *pri,
    uint32_t                frame_id,
    uint32_t                generation
) {
    if (!pri || !pri->has_body || pri->body_w <= 0 || pri->body_h <= 0) return 0;
    if (!g_pose18.hist.has_obs || g_pose18.hist.gid != pri->gid || g_pose18.hist.seen_streak < 2u) {
        return 0;
    }
    /* Strict <= 2 consecutive worker frames (~2..4 CV frame_ids at 60 Hz, or 1..2 ticks at 30 Hz) */
    uint32_t age = frame_id - g_pose18.hist.obs_fid;
    if (age == 0u || age > 4u) return 0;

    int32_t tx = (int32_t)pri->body_cx * 64;
    int32_t ty = (int32_t)pri->body_cy * 64;
    int32_t tw = (int32_t)pri->body_w  * 64;
    int32_t th = (int32_t)pri->body_h  * 64;
    int32_t hcx_q6 = tx + (int32_t)(((int64_t)g_pose18.hist.rel_dx_q12 * (int64_t)tw) / 4096);
    int32_t hcy_q6 = ty + (int32_t)(((int64_t)g_pose18.hist.rel_dy_q12 * (int64_t)th) / 4096);
    int32_t hw_q6  = (int32_t)(((int64_t)g_pose18.hist.rel_w_q12 * (int64_t)tw) / 4096);
    int32_t hh_q6  = (int32_t)(((int64_t)g_pose18.hist.rel_h_q12 * (int64_t)th) / 4096);
    if (hcx_q6 < 0 || hcx_q6 >= 384 * 64 || hcy_q6 < 0 || hcy_q6 >= 256 * 64) return 0;
    if (hw_q6 < 4 * 64 || hh_q6 < 4 * 64) return 0;

    /* Causal rule: NEVER feed restored hold prediction back into hist.obs_fid,
     * and stamp mbox with the original measured obs_fid so B1 also enforces hard expiry! */
    p18_mbox_publish(g_pose18.hist.obs_fid, pri->gid, hcx_q6, hcy_q6, hw_q6, hh_q6,
                     g_pose18.hist.obs_conf_permille, 1u);
    g_pose18.hold_hits++;

    z8_pose18_overlay_snap_t ovl;
    p18_zero(&ovl, sizeof(ovl));
    ovl.frame_id        = frame_id;
    ovl.gid             = pri->gid;
    ovl.overlay_mode    = (uint8_t)__atomic_load_n(&g_pose18_ext.overlay_mode, __ATOMIC_ACQUIRE);
    ovl.active_path     = Z8_POSE18_PATH_COAST;
    ovl.head_box_q6[0]  = (int16_t)hcx_q6;
    ovl.head_box_q6[1]  = (int16_t)hcy_q6;
    ovl.head_box_q6[2]  = (int16_t)hw_q6;
    ovl.head_box_q6[3]  = (int16_t)hh_q6;
    ovl.torso_box_q6[0] = (int16_t)tx;
    ovl.torso_box_q6[1] = (int16_t)ty;
    ovl.torso_box_q6[2] = (int16_t)tw;
    ovl.torso_box_q6[3] = (int16_t)th;
    p18_ovl_publish(generation, &ovl);
    return 1;
}

int z8_pose18_people_step(
    const z8_pose18_subj_t *subjs,
    uint32_t                n_subjs,
    int32_t                 pri_gid,
    uint32_t                frame_id,
    uint32_t                ewma_tick_us,
    uint32_t                eye_slot36_ran,
    uint32_t                fc2z_rc1_miss_streak,
    uint32_t                serial_ticks,
    z8_pose18_exec_crop_fn  exec_fn,
    void                   *exec_user,
    void                 *(*map_private)(void *, size_t),
    uint32_t               *out_crop_us,
    uint32_t               *out_c2_us,
    uint32_t               *out_dec_us
) {
    if (out_crop_us) *out_crop_us = 0u;
    if (out_c2_us)   *out_c2_us   = 0u;
    if (out_dec_us)  *out_dec_us  = 0u;

    uint32_t generation = p18_active_generation();
    if (!generation || !exec_fn) return 0;
    if (generation != g_pose18.history_generation) {
        g_pose18.history_generation = generation;
        g_pose18_ext.worker_gen     = generation;
        p18_zero(&g_pose18.hist, sizeof(g_pose18.hist));
        g_pose18.hist.gid = -1;
        p18_zero(g_pose18_ext.unit_slots, sizeof(g_pose18_ext.unit_slots));
        p18_mbox_clear();
        __atomic_store_n(&g_pose18_ext.ovl.generation, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_pose18_ext.rc1_hint.generation, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_pose18_ext.sub_path_pair, 0ULL, __ATOMIC_RELEASE);
    }

    /* Locate primary human subject (G3 Fix: ZERO global bystander any_eye_guard!) */
    int32_t pri_idx = -1;
    if (subjs && n_subjs > 0u) {
        if (n_subjs > 6u) n_subjs = 6u;
        for (uint32_t i = 0u; i < n_subjs; ++i) {
            const z8_pose18_subj_t *s = &subjs[i];
            if (pri_gid >= 0 && s->gid == pri_gid) {
                pri_idx = (int32_t)i;
            } else if (pri_idx < 0 && s->is_vip) {
                pri_idx = (int32_t)i;
            }
        }
        if (pri_idx < 0 && pri_gid < 0) pri_idx = 0;
    }

    const z8_pose18_subj_t *pri = (pri_idx >= 0) ? &subjs[pri_idx] : (const z8_pose18_subj_t *)0;
    p18_update_track_continuity(pri ? pri->gid : -1, frame_id);
    if (!pri) {
        /* Strictly single-writer: clear worker's own stick mailbox without touching Hook B1's mailbox! */
        z8_pose18_stick_worker_clear(generation, frame_id);
    }

    if (pri && pri->has_body) {
        uint64_t ts = p18_now_us();
        __atomic_store_n(&g_pose18_ext.last_human_fid, frame_id, __ATOMIC_RELAXED);
        if (ts != 0u) __atomic_store_n(&g_pose18_ext.last_human_us, ts, __ATOMIC_RELAXED);
        __atomic_store_n(&g_pose18_ext.human_seen_active, 1u, __ATOMIC_RELEASE);
    }

    int crossing_active = 0, pri_head_contested = 0, pri_face_contested = 0;
    p18_eval_crossing(subjs, n_subjs, pri_idx,
                      &crossing_active, &pri_head_contested, &pri_face_contested);

    /* G3 Fix: Only yield when primary ITSELF has Eye, uncontested Face, or fresh uncontested HeadInd! */
    int pri_native_yield = 0;
    if (pri) {
        if (pri->has_eye) pri_native_yield = 1;
        else if (pri->has_face && !pri_face_contested) pri_native_yield = 1;
        else if (pri->has_head && !pri->head_stale && !pri_head_contested) pri_native_yield = 1;
    }
    int show_only = 0;   /* run the network for the skeleton on the screen, not for the focus */
    if (!pri || !pri->has_body || pri_native_yield) {
        if (pri && (pri->has_face || pri->has_eye)) g_pose18.eye_vetoes++;
        p18_mbox_clear();
        if (!pri || !pri_native_yield) return 0;
        show_only = __atomic_load_n(&g_pose18_ext.overlay_mode, __ATOMIC_ACQUIRE) == Z8_POSE18_OVL_SKEL_HUD &&
                    pri->has_body && eye_slot36_ran == 0u && ewma_tick_us <= 31500u && (serial_ticks & 1u) == 0u;
        if (!show_only) {
            p18_ovl_native(generation, pri->gid, frame_id);
            return 0;
        }
    }
    if (eye_slot36_ran != 0u) {
        /* FC2Z ran this tick: if it missed face/eye again (rc1_miss_streak >= 1), bridge with <=2f causal hold;
         * if it rescued a genuine face/eye (rc1_miss_streak == 0), yield immediately! */
        if (fc2z_rc1_miss_streak == 0u) {
            g_pose18.eye_vetoes++;
            p18_mbox_clear();
            return 0;
        }
        if (!p18_try_publish_causal_hold(pri, frame_id, generation)) {
            p18_mbox_clear();
        }
        return 0;
    }
    if (ewma_tick_us > 31500u) {
        if (!p18_try_publish_causal_hold(pri, frame_id, generation)) {
            p18_mbox_clear();
        }
        return 0;
    }

    /* Compute 3:2 isotropic Union-ROI in 384x256 CV space (G5 Fix: clamp close-ups to full-frame 384x256!) */
    int32_t cv_x0 = 48, cv_y0 = 32, cv_w = 288, cv_h = 192;
    p18_box_t envs[6];
    if (pri && subjs && n_subjs > 0u) {
        for (uint32_t i = 0u; i < n_subjs; ++i) {
            envs[i] = p18_subj_envelope_q6(&subjs[i], 1);
        }
        p18_box_t ubox = envs[pri_idx];
        int32_t pcx = (ubox.x0 + ubox.x1) / 2, pcy = (ubox.y0 + ubox.y1) / 2;
        int32_t pw  = ubox.x1 - ubox.x0,       ph  = ubox.y1 - ubox.y0;
        int64_t pA  = p18_box_area(ubox);
        for (uint32_t i = 0u; i < n_subjs; ++i) {
            if ((int32_t)i == pri_idx) continue;
            p18_box_t ob = envs[i];
            int32_t ocx = (ob.x0 + ob.x1) / 2, ocy = (ob.y0 + ob.y1) / 2;
            int32_t ow  = ob.x1 - ob.x0,       oh  = ob.y1 - ob.y0;
            int64_t inter = p18_box_inter(ubox, ob);
            int64_t uni   = pA + p18_box_area(ob) - inter;
            int close_iou = (uni > 0 && inter * 100 >= 6 * uni);
            int close_xy  = (100 * p18_abs32(pcx - ocx) <= 60 * p18_max32(pw + ow, 64) &&
                             100 * p18_abs32(pcy - ocy) <= 39 * p18_max32(ph + oh, 64));
            if (close_iou || close_xy) {
                ubox.x0 = p18_min32(ubox.x0, ob.x0);
                ubox.y0 = p18_min32(ubox.y0, ob.y0);
                ubox.x1 = p18_max32(ubox.x1, ob.x1);
                ubox.y1 = p18_max32(ubox.y1, ob.y1);
            }
        }
        /* 12% padding per edge (min 4 CV384 px = 256 Q6), quantized to 3:2 (cw=3*k, ch=2*k).
         * G5 Fix: k clamps up to 128 -> (0, 0, 384, 256) so close-up half-body portraits NEVER abort! */
        int32_t uw = ubox.x1 - ubox.x0;
        int32_t uh = ubox.y1 - ubox.y0;
        int32_t pad_x = p18_max32((12 * uw + 50) / 100, 4 * 64);
        int32_t pad_y = p18_max32((12 * uh + 50) / 100, 4 * 64);
        int32_t req_w = (uw + 2 * pad_x + 63) / 64;
        int32_t req_h = (uh + 2 * pad_y + 63) / 64;
        if (req_w >= 384 && req_h >= 256) {
            cv_x0 = 0;
            cv_y0 = 0;
            cv_w  = 384;
            cv_h  = 256;
        } else {
            int32_t k = p18_max32((req_w + 2) / 3, (req_h + 1) / 2);
            k = p18_clamp32(k, 32, 128); /* 96x64 .. 384x256 (exact 3:2!) */
            cv_w = 3 * k;
            cv_h = 2 * k;
            int32_t ucx = (ubox.x0 + ubox.x1) / 128;
            int32_t ucy = (ubox.y0 + ubox.y1) / 128;
            cv_x0 = p18_clamp32(ucx - cv_w / 2, 0, 384 - cv_w);
            cv_y0 = p18_clamp32(ucy - cv_h / 2, 0, 256 - cv_h);
        }
    }

    if (show_only && g_pose18_ext.show_wide != 0u) {
        /* The region above ends at the thighs. A person who is visible down to the feet is recognized far better
         * whole, one with covered legs better close up: see where show_wide is changed. */
        int32_t k  = p18_clamp32((cv_w / 3) * 17 / 10, 32, 128);
        int32_t mx = cv_x0 + cv_w / 2, my = cv_y0 + cv_h / 2;
        cv_w  = 3 * k;
        cv_h  = 2 * k;
        cv_x0 = p18_clamp32(mx - cv_w / 2, 0, 384 - cv_w);
        cv_y0 = p18_clamp32(my - cv_h / 2, 0, 256 - cv_h);
    }

    int32_t crop_tx_q6 = (int32_t)pri->body_cx * 64;
    int32_t crop_ty_q6 = (int32_t)pri->body_cy * 64;
    uint64_t stick_ticket = z8_pose18_stick_capture_ticket(generation, pri->gid, frame_id);

    const int16_t *pose_i16 = (const int16_t *)0;
    uint32_t scale_q24 = 0u, crop_us = 0u, c2_us = 0u;
    uint64_t start = p18_now_us();
    int rc = exec_fn(exec_user, cv_x0, cv_y0, cv_w, cv_h, &pose_i16, &scale_q24, &crop_us, &c2_us);
    if (rc <= 0 || !pose_i16) {
        uint64_t end = p18_now_us();
        uint32_t wait = end >= start && end - start < UINT32_MAX ? (uint32_t)(end - start) : UINT32_MAX;
        if (wait > g_pose18.serial.peak_failed_us) g_pose18.serial.peak_failed_us = wait;
        if (wait >= 33333u) g_pose18.serial.late_skips++;
        if (rc != -10) g_pose18.failed++;
        if (show_only) p18_ovl_native(generation, pri->gid, frame_id);
        else if (pri && rc != -10) (void)p18_try_publish_causal_hold(pri, frame_id, generation);
        return 0;
    }
    if (p18_active_generation() != generation) {
        return 0;
    }

    uint64_t td0 = p18_now_us();
    const z8_pose18_cfg_t *cfg = z8_pose18_default_cfg();
    z8_pose18_cfg_t scaled_cfg;
    if (scale_q24 != 0u && scale_q24 <= 32768u && (int32_t)scale_q24 != cfg->q24) {
        p18_copy(&scaled_cfg, cfg, sizeof(scaled_cfg));
        scaled_cfg.q24 = (int32_t)scale_q24;
        for (uint32_t ci = 0u; ci < 7u; ++ci) {
            scaled_cfg.cut[ci] = (int32_t)(((int64_t)cfg->cut[ci] * (int64_t)cfg->q24) / (int64_t)scale_q24);
        }
        cfg = &scaled_cfg;
    }

    /* The decoder initializes every field it consumes on every invocation.
     * Never read this ephemeral workspace through the other alias. */
    p18_private_t *ws = map_private ? map_private(&g_pose18.local, sizeof(g_pose18.local)) : (p18_private_t *)0;
    uint32_t mapped = ws != (p18_private_t *)0;
    if (!ws) ws = &g_pose18.local;
    int n_det = z8_pose18_decode_fixed(pose_i16, cfg, ws->det_buf, ws->work_buf);
    if (n_det < 0) n_det = 0;

    int matched_head = 0, shown = 0;
    if (pri && n_det > 0 && subjs && n_subjs > 0u) {
        uint32_t ovl_now = __atomic_load_n(&g_pose18_ext.overlay_mode, __ATOMIC_ACQUIRE);
        if (ovl_now == Z8_POSE18_OVL_SKEL_HUD) {
            z8_pose18_joint_ws_t *jws = p18_joint_ws_ptr();
            for (int d = 0; d < n_det; ++d) {
                p18_copy(&jws->crop_dets[d], &ws->det_buf[d], sizeof(z8_pose18_person_t));
            }
        }
        for (int d = 0; d < n_det; ++d) {
            p18_unmap_person_q6(&ws->det_buf[d], cv_x0, cv_y0, cv_w, cv_h);
        }

        /* Build fused score matrix: 70% p18_compat_q15 + 30% p18_unit_pose_score_q15 */
        int32_t score_mat[6][Z8_POSE18_MAX_DETS];
        p18_unit_slot_t *slots[6];
        int any_unit_hist = 0;
        for (uint32_t si = 0u; si < n_subjs; ++si) {
            slots[si] = p18_find_or_alloc_unit_slot(subjs[si].gid, frame_id, 0);
            if (slots[si] && slots[si]->count > 0u) any_unit_hist = 1;
        }
        for (uint32_t si = 0u; si < n_subjs; ++si) {
            int32_t sc_q6 = p18_max32((int32_t)subjs[si].body_w * 64, (int32_t)subjs[si].body_h * 64);
            for (int d = 0; d < n_det; ++d) {
                int32_t c_q15 = p18_compat_q15(envs[si], &ws->det_buf[d]);
                if (c_q15 <= 0) {
                    score_mat[si][d] = 0;
                } else {
                    int32_t u_q15 = p18_unit_pose_score_q15(slots[si], &ws->det_buf[d], sc_q6);
                    if (u_q15 < 0) {
                        score_mat[si][d] = any_unit_hist ? ((70 * c_q15 + 30 * 16384 + 50) / 100) : c_q15;
                    } else {
                        score_mat[si][d] = (70 * c_q15 + 30 * u_q15 + 50) / 100;
                    }
                }
            }
        }

        /* 1-to-1 greedy exclusive assignment across subjs[0..n_subjs-1] x det_buf[0..n_det-1] */
        int32_t assigned_det[6];
        uint8_t subj_used[6];
        uint8_t det_used[Z8_POSE18_MAX_DETS];
        for (uint32_t si = 0u; si < 6u; ++si) { assigned_det[si] = -1; subj_used[si] = 0u; }
        for (int d = 0; d < n_det; ++d) det_used[d] = 0u;

        for (uint32_t pass = 0u; pass < n_subjs; ++pass) {
            int32_t best_si = -1, best_di = -1, best_val = 8192; /* strictly > REJECT (0.25) */
            for (uint32_t si = 0u; si < n_subjs; ++si) {
                if (subj_used[si]) continue;
                for (int d = 0; d < n_det; ++d) {
                    if (det_used[d]) continue;
                    if (score_mat[si][d] > best_val) {
                        best_val = score_mat[si][d];
                        best_si  = (int32_t)si;
                        best_di  = d;
                    }
                }
            }
            if (best_si < 0) break;
            assigned_det[best_si] = best_di;
            subj_used[best_si]    = 1u;
            det_used[best_di]     = 1u;
        }

        /* Update UnitPose ring ONLY after verifying row & col bidirectional ambiguity margin >= 0.10 (3277 Q15)!
         * Also allow clean show_only frontal frames to pre-warm UnitPose (without touching AF hist.has_obs)! */
        for (uint32_t si = 0u; si < n_subjs; ++si) {
            int32_t di = assigned_det[si];
            if (di < 0) continue;
            int32_t s_own = score_mat[si][di];
            int32_t s_peer = 0;
            for (int d = 0; d < n_det; ++d) {
                if (d != di && score_mat[si][d] > s_peer) s_peer = score_mat[si][d];
            }
            for (uint32_t sj = 0u; sj < n_subjs; ++sj) {
                if (sj != si && score_mat[sj][di] > s_peer) s_peer = score_mat[sj][di];
            }
            if (s_own - s_peer < 3277) continue;
            p18_unit_slot_t *sl = p18_find_or_alloc_unit_slot(subjs[si].gid, frame_id, 1);
            p18_unit_pose_push(sl, frame_id, &ws->det_buf[di], crossing_active);
        }

        int32_t best_d = assigned_det[pri_idx];
        if (best_d >= 0) {
            int32_t best_s = score_mat[pri_idx][best_d];
            int32_t peer = 0;
            for (int d = 0; d < n_det; ++d) {
                if (d == best_d) continue;
                if (score_mat[pri_idx][d] > peer) peer = score_mat[pri_idx][d];
            }
            for (uint32_t si = 0u; si < n_subjs; ++si) {
                if ((int32_t)si == pri_idx) continue;
                if (score_mat[si][best_d] > peer) peer = score_mat[si][best_d];
            }
            int32_t req_margin = crossing_active ? 3277 : 1311;
            if (best_s - peer >= req_margin) {
                int32_t tx = (int32_t)pri->body_cx * 64;
                int32_t ty = (int32_t)pri->body_cy * 64;
                int32_t tw = (int32_t)pri->body_w  * 64;
                int32_t th = (int32_t)pri->body_h  * 64;
                int32_t hcx_q6 = 0, hcy_q6 = 0, hw_q6 = 0, hh_q6 = 0;
                uint16_t conf_pm = 0u;
                uint8_t tier = 0u;
                int32_t crop_y0_q6 = 0, crop_y1_q6 = 256 * 64;
                {
                    int32_t ay1 = __atomic_load_n(&g_pose18_ext.act_y1_q6, __ATOMIC_ACQUIRE);
                    int32_t ay0 = __atomic_load_n(&g_pose18_ext.act_y0_q6, __ATOMIC_RELAXED);
                    if (ay1 > ay0 && ay0 >= 0 && ay1 <= 256 * 64 && cv_h > 0) {
                        crop_y0_q6 = p18_clamp32(((ay0 - cv_y0 * 64) * 256 + (cv_h >> 1)) / cv_h, 0, 256 * 64);
                        crop_y1_q6 = p18_clamp32(((ay1 - cv_y0 * 64) * 256 + (cv_h >> 1)) / cv_h, 0, 256 * 64);
                        if (crop_y1_q6 - crop_y0_q6 < 32 * 64) {
                            crop_y0_q6 = 0;
                            crop_y1_q6 = 256 * 64;
                        }
                    }
                }
                if (show_only) {
                    z8_pose18_overlay_snap_t ovl;
                    p18_zero(&ovl, sizeof(ovl));
                    ovl.frame_id        = frame_id;
                    ovl.gid             = pri->gid;
                    ovl.overlay_mode    = Z8_POSE18_OVL_SKEL_HUD;
                    ovl.active_path     = Z8_POSE18_PATH_MAIN_IPU0;
                    ovl.torso_box_q6[0] = (int16_t)tx;
                    ovl.torso_box_q6[1] = (int16_t)ty;
                    ovl.torso_box_q6[2] = (int16_t)tw;
                    ovl.torso_box_q6[3] = (int16_t)th;
                    p18_fill_overlay_kpts(&ws->det_buf[best_d], &ovl);
                    if (ovl.n_vis_kpts > 0u) {
                        g_pose18_ext.joint_ticks = 0u;
                        p18_ovl_publish(generation, &ovl);
                        shown = (int)ovl.n_vis_kpts;
                    }
                    {
                        z8_pose18_person_t disp_best;
                        p18_copy(&disp_best, &ws->det_buf[best_d], sizeof(disp_best));
                        if (ovl_now == Z8_POSE18_OVL_SKEL_HUD) {
                            z8_pose18_joint_ws_t *jws = p18_joint_ws_ptr();
                            if (z8_pose18_decode_joint_k2_ws(pose_i16, cfg, crop_y0_q6, crop_y1_q6,
                                                             jws->crop_dets, n_det, jws,
                                                             (int16_t *)0, (int32_t *)0) > 0) {
                                p18_copy(&disp_best, &jws->crop_dets[best_d], sizeof(disp_best));
                                p18_unmap_person_q6(&disp_best, cv_x0, cv_y0, cv_w, cv_h);
                            }
                        }
                        p18_box_t hb = p18_subj_head_proxy_q6(pri);
                        int32_t sh_cx = (hb.x0 + hb.x1) / 2;
                        int32_t sh_cy = (hb.y0 + hb.y1) / 2;
                        int32_t sh_h  = p18_max32(10 * 64, hb.y1 - hb.y0);
                        uint8_t has_mh = (pri->has_face || pri->has_eye || (pri->has_head && !pri->head_stale)) ? 1u : 0u;
                        z8_pose18_stick_ingest_person_ex(stick_ticket, generation, pri->gid, frame_id,
                                                         sh_cx, sh_cy, sh_h, tx, ty, pri->has_body ? 1u : 0u,
                                                         has_mh, &disp_best);
                    }
                } else if (z8_pose18_multi_tier_anchor_q6(tx, ty, tw, th, &ws->det_buf[best_d],
                                                   &hcx_q6, &hcy_q6, &hw_q6, &hh_q6, &conf_pm, &tier)) {
                    g_pose18.hist.has_obs           = 1u;
                    g_pose18.hist.obs_fid           = frame_id;
                    g_pose18.hist.rel_dx_q12        = (int32_t)(((int64_t)(hcx_q6 - tx) * 4096) / (int64_t)tw);
                    g_pose18.hist.rel_dy_q12        = (int32_t)(((int64_t)(hcy_q6 - ty) * 4096) / (int64_t)th);
                    g_pose18.hist.rel_w_q12         = (int32_t)(((int64_t)hw_q6 * 4096) / (int64_t)tw);
                    g_pose18.hist.rel_h_q12         = (int32_t)(((int64_t)hh_q6 * 4096) / (int64_t)th);
                    g_pose18.hist.obs_conf_permille = conf_pm;
                    p18_mbox_publish(frame_id, pri->gid, hcx_q6, hcy_q6, hw_q6, hh_q6, conf_pm, 0u);
                    p18_crop_lag_publish(frame_id, pri->gid, generation, crop_tx_q6, crop_ty_q6, 1u);
                    g_pose18.measured_hits++;
                    matched_head = 1;

                    z8_pose18_overlay_snap_t ovl;
                    p18_zero(&ovl, sizeof(ovl));
                    ovl.frame_id        = frame_id;
                    ovl.gid             = pri->gid;
                    ovl.overlay_mode    = (uint8_t)ovl_now;
                    ovl.active_path     = Z8_POSE18_PATH_POSE_HEAD;
                    ovl.head_box_q6[0]  = (int16_t)hcx_q6;
                    ovl.head_box_q6[1]  = (int16_t)hcy_q6;
                    ovl.head_box_q6[2]  = (int16_t)hw_q6;
                    ovl.head_box_q6[3]  = (int16_t)hh_q6;
                    ovl.torso_box_q6[0] = (int16_t)tx;
                    ovl.torso_box_q6[1] = (int16_t)ty;
                    ovl.torso_box_q6[2] = (int16_t)tw;
                    ovl.torso_box_q6[3] = (int16_t)th;
                    p18_fill_overlay_kpts(&ws->det_buf[best_d], &ovl);
                    p18_ovl_publish(generation, &ovl);
                    if (ovl_now == Z8_POSE18_OVL_SKEL_HUD) {
                        z8_pose18_person_t disp_best;
                        p18_copy(&disp_best, &ws->det_buf[best_d], sizeof(disp_best));
                        z8_pose18_joint_ws_t *jws = p18_joint_ws_ptr();
                        if (z8_pose18_decode_joint_k2_ws(pose_i16, cfg, crop_y0_q6, crop_y1_q6,
                                                         jws->crop_dets, n_det, jws,
                                                         (int16_t *)0, (int32_t *)0) > 0) {
                            p18_copy(&disp_best, &jws->crop_dets[best_d], sizeof(disp_best));
                            p18_unmap_person_q6(&disp_best, cv_x0, cv_y0, cv_w, cv_h);
                        }
                        z8_pose18_stick_ingest_person_ex(stick_ticket, generation, pri->gid, frame_id,
                                                         hcx_q6, hcy_q6, hh_q6, tx, ty, pri->has_body ? 1u : 0u,
                                                         (uint8_t)(tier == 1u ? 1u : 0u),
                                                         &disp_best);
                    }
                }
            }
        }
    }
    if (show_only) {
        if (!shown) p18_ovl_native(generation, pri->gid, frame_id);
        if (shown < 6) g_pose18_ext.show_wide ^= 1u;   /* poor result: try the other region next time, else stay */
    } else if (!matched_head && pri) {
        if (!p18_try_publish_causal_hold(pri, frame_id, generation)) {
            p18_mbox_clear();
        }
    }

    uint64_t td1 = p18_now_us();
    uint32_t dec_us = (td1 >= td0) ? (uint32_t)(td1 - td0) : 0u;

    uint32_t elapsed = td1 >= start && td1 - start < UINT32_MAX ? (uint32_t)(td1 - start) : UINT32_MAX;
    uint64_t parts = (uint64_t)crop_us + c2_us + dec_us;
    uint32_t other = elapsed > parts ? elapsed - (uint32_t)parts : 0u;
    uint32_t stamp = (__atomic_load_n(&g_pose18.stamp, __ATOMIC_RELAXED) + 1u) | 1u;
    __atomic_store_n(&g_pose18.stamp, stamp, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    uint32_t runs = __atomic_load_n(&g_pose18.pose_runs, __ATOMIC_RELAXED);
    if (!runs) g_pose18.first_start_us = start;
    if (!runs || elapsed < g_pose18.min_us) g_pose18.min_us = elapsed;
    if (elapsed > g_pose18.max_us) g_pose18.max_us = elapsed;
    if (c2_us > g_pose18.max_core_us) g_pose18.max_core_us = c2_us;
    if (dec_us > g_pose18.max_dec_us) g_pose18.max_dec_us = dec_us;
    if (crop_us > g_pose18.max_crop_us) g_pose18.max_crop_us = crop_us;
    if (other > g_pose18.max_other_us) g_pose18.max_other_us = other;
    if ((uint32_t)n_det > g_pose18.peak_dets) g_pose18.peak_dets = (uint32_t)n_det;
    g_pose18.last_us = elapsed;
    g_pose18.last_fid = frame_id;
    g_pose18.sum_us += elapsed;
    g_pose18.last_end_us = td1;
    g_pose18.late += elapsed >= 33333u;
    g_pose18.mapped += mapped;
    __atomic_store_n(&g_pose18.pose_runs, runs + 1u, __ATOMIC_RELAXED);
    g_pose18.last_crop_us = crop_us;
    __atomic_store_n(&g_pose18.last_c2_us, c2_us, __ATOMIC_RELAXED);
    g_pose18.last_dec_us  = dec_us;
    g_pose18.last_n_dets  = (uint32_t)n_det;
    __atomic_store_n(&g_pose18.stamp, stamp + 1u, __ATOMIC_RELEASE);

    if (out_crop_us) *out_crop_us = crop_us;
    if (out_c2_us)   *out_c2_us   = c2_us;
    if (out_dec_us)  *out_dec_us  = dec_us;
    return 1;
}

int z8_pose18_b1_apply_head(
    int32_t  e0_gid,
    uint32_t is_human_e0,
    uint32_t db_has_native_head,
    int32_t *io_final_slot,
    int32_t  fw,
    int32_t  fh,
    uint32_t ref_fid,
    int32_t  pan_now,
    int16_t  torso_cx,
    int16_t  torso_cy,
    int16_t  torso_w,
    int16_t  torso_h,
    int16_t *out_head_cx,
    int16_t *out_head_cy,
    int16_t *out_head_w,
    int16_t *out_head_h,
    int32_t *out_head_conf
) {
    uint32_t generation = p18_active_generation();
    if (!generation) return 0;
    if (!io_final_slot || !out_head_cx || !out_head_cy || !out_head_w || !out_head_h || !out_head_conf) {
        return 0;
    }
    if (!is_human_e0 || db_has_native_head != 0u || e0_gid < 0 || fw <= 0 || fh <= 0) {
        return 0;
    }
    /* Only act on body-only human entries (native ROM slot 1 = BodyInd, or synthetic B1 slot 5 = BodyInd).
     * NEVER act on Eye (2/3), Face (0), or Unknown (4). */
    int32_t cur_slot = *io_final_slot;
    if (cur_slot != 1 && cur_slot != 5) return 0;
    if (torso_w <= 0 || torso_h <= 0) return 0;

    z8_pose18_mbox_t snap;
    if (!p18_mbox_read(&snap)) return 0;
    if (snap.gid != e0_gid || snap.generation != generation) return 0;

    /* G7 Fix: relax fresh (!from_hold) max_age under pan_now from 2 -> 3 CV frames,
     * while keeping from_hold strictly at max_age = 2! */
    int32_t max_age = snap.from_hold ? 2 : (pan_now != 0 ? 3 : 4);
    int32_t age = (int32_t)(ref_fid - snap.frame_id);
    if (age < -1 || age > max_age) return 0;

    int32_t hcx = ((int32_t)snap.hcx_q6 * fw + 12288) / (384 * 64);
    int32_t hcy = ((int32_t)snap.hcy_q6 * fh +  8192) / (256 * 64);
    int32_t hw  = ((int32_t)snap.hw_q6  * fw + 12288) / (384 * 64);
    int32_t hh  = ((int32_t)snap.hh_q6  * fh +  8192) / (256 * 64);

    /* G7 Fix: Torso-delta forward lag compensation when fresh (!snap.from_hold) */
    if (!snap.from_hold) {
        int32_t crop_tx_q6 = 0, crop_ty_q6 = 0;
        if (p18_crop_lag_read(snap.frame_id, snap.gid, snap.generation, &crop_tx_q6, &crop_ty_q6)) {
            int32_t crop_tx = (crop_tx_q6 * fw + 12288) / (384 * 64);
            int32_t crop_ty = (crop_ty_q6 * fh +  8192) / (256 * 64);
            int32_t dx = p18_clamp32((int32_t)torso_cx - crop_tx, -(int32_t)torso_w, (int32_t)torso_w);
            int32_t dy = p18_clamp32((int32_t)torso_cy - crop_ty, -(int32_t)torso_h, (int32_t)torso_h);
            hcx += dx;
            hcy += dy;
        }
    }

    int32_t min_w = p18_max32(12, (14 * fw + 192) / 384);
    int32_t min_h = p18_max32(12, (14 * fh + 128) / 256);
    if (hw < min_w) hw = min_w;
    if (hh < min_h) hh = min_h;
    hw = p18_clamp32(hw, 12, fw);
    hh = p18_clamp32(hh, 12, fh);

    /* Ensure estimated head remains spatially anchored to the live packet torso */
    if (p18_abs32(hcx - (int32_t)torso_cx) > ((int32_t)torso_w * 5) / 4 + 8 ||
        p18_abs32(hcy - (int32_t)torso_cy) > ((int32_t)torso_h * 3) / 2 + 12) {
        return 0;
    }

    hcx = p18_clamp32(hcx, hw / 2, fw - (hw / 2));
    hcy = p18_clamp32(hcy, hh / 2, fh - (hh / 2));

    if (generation != p18_active_generation()) return 0;
    *out_head_cx   = (int16_t)hcx;
    *out_head_cy   = (int16_t)hcy;
    *out_head_w    = (int16_t)hw;
    *out_head_h    = (int16_t)hh;
    *out_head_conf = (int32_t)snap.conf_permille;
    *io_final_slot = 1;
    uint32_t used = __atomic_load_n(&g_pose18.b1_applies, __ATOMIC_RELAXED);
    __atomic_store_n(&g_pose18.b1_applies, used + 1u, __ATOMIC_RELAXED);
    z8_pose18_note_sub_path(e0_gid, ref_fid,
                            snap.from_hold ? Z8_POSE18_PATH_COAST : Z8_POSE18_PATH_POSE_HEAD);
    return 1;
}

/* ============================================================================
 * 7. SubjectLinker RC1 Crop Feedback, Portrait AF Policy & LiveView Overlay
 * ============================================================================ */

int z8_pose18_get_rc1_crop_hint(
    int32_t  target_gid,
    uint32_t ref_fid,
    int16_t *out_cv_cx,
    int16_t *out_cv_cy
) {
    if (!out_cv_cx || !out_cv_cy || target_gid < 0) return 0;
    uint32_t generation = p18_active_generation();
    if (!generation) return 0;

    z8_pose18_mbox_t snap;
    if (p18_mbox_read(&snap) && snap.gid == target_gid && snap.generation == generation) {
        int32_t age = (ref_fid != 0u) ? (int32_t)(ref_fid - snap.frame_id) : 0;
        if (age >= -2 && age <= 8) {
            *out_cv_cx = (int16_t)p18_clamp32(((int32_t)snap.hcx_q6 + 32) >> 6, 0, 383);
            *out_cv_cy = (int16_t)p18_clamp32(((int32_t)snap.hcy_q6 + 32) >> 6, 0, 255);
            return 1;
        }
    }

    const p18_rc1_hint_mbox_t *h = &g_pose18_ext.rc1_hint;
    for (uint32_t t = 0u; t < 2u; ++t) {
        uint32_t s1 = __atomic_load_n(&h->seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1u) != 0u || s1 == 0u) break;
        uint32_t hfid = __atomic_load_n(&h->frame_id, __ATOMIC_RELAXED);
        int32_t  hgid = __atomic_load_n(&h->gid, __ATOMIC_RELAXED);
        uint32_t hgen = __atomic_load_n(&h->generation, __ATOMIC_RELAXED);
        int16_t  hcx  = __atomic_load_n(&h->cv_cx, __ATOMIC_RELAXED);
        int16_t  hcy  = __atomic_load_n(&h->cv_cy, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s1 == __atomic_load_n(&h->seq, __ATOMIC_ACQUIRE)) {
            int32_t age = (ref_fid != 0u) ? (int32_t)(ref_fid - hfid) : 0;
            if (hgen == generation && hgid == target_gid && age >= -2 && age <= 8) {
                *out_cv_cx = hcx;
                *out_cv_cy = hcy;
                return 1;
            }
            break;
        }
    }
    return 0;
}

/* Anatomical Asymmetric pupil_roi (Curing Eyelash Front-Focus on Human Eye-AF):
 *   - Orientation-aware u_down: rot=0 -> +Y; rot=1 (CW90) -> +X; rot=2 (CCW90) -> -X
 *   - Trims upper eyelash curl & brow (top -34%, bottom -14% -> downward palpebral shift
 *     clamp(10% * h_raw, 1..3 CV px), floored at >=10 CV px via inferior extension)
 *   - Temporal 3/4-yaw shift away from nasal bridge when >=20 deg yaw is detected. */
int z8_pose18_b1_pupil_roi(
    uint8_t  rot_mode,
    int32_t  fw,
    int32_t  fh,
    int32_t  has_face,
    int16_t  face_cx,
    int16_t  face_cy,
    int16_t  face_w,
    int16_t  face_h,
    int16_t  yaw_deg_signed,
    int16_t *io_eye_cx,
    int16_t *io_eye_cy,
    int16_t *io_eye_w,
    int16_t *io_eye_h
) {
    if (!p18_active_generation()) return 0;
    if (!io_eye_cx || !io_eye_cy || !io_eye_w || !io_eye_h || fw <= 0 || fh <= 0) return 0;

    int32_t ecx = (int32_t)*io_eye_cx;
    int32_t ecy = (int32_t)*io_eye_cy;
    int32_t ew  = (int32_t)*io_eye_w;
    int32_t eh  = (int32_t)*io_eye_h;
    if (ew <= 0 || eh <= 0) return 0;

    int is_vert = (rot_mode == 1u || rot_mode == 2u);
    int32_t down_sign = (rot_mode == 2u) ? -1 : 1;
    int32_t span_ref  = is_vert ? fw : fh;
    int32_t ref_base  = is_vert ? 384 : 256;
    int32_t h_raw     = is_vert ? ew : eh;

    /* Safe CV palpebral floor (~216 sensor px > 0xC0 = 192 px) */
    int32_t min_cv_h = p18_max32(10, (10 * span_ref + (ref_base >> 1)) / ref_base);
    int32_t max_shf  = p18_max32(3, (3 * span_ref + (ref_base >> 1)) / ref_base);
    int32_t min_shf  = p18_max32(1, (1 * span_ref + (ref_base >> 1)) / ref_base);

    /* Top -34%, Bottom -14% -> 52% palpebral core + downward shift = clamp(10% * h_raw, 1..3 CV px);
     * on close-up large eyes (h_raw >= 24, heavy upward false-eyelash curl), trim to 48% and scale
     * downward shift up to clamp(14% * h_raw, 3..7 CV px) onto the lower iris-limbus! */
    int32_t d_down = 0;
    int32_t h_new  = h_raw;
    int32_t trimmed;
    if (h_raw >= 24) {
        int32_t lash_max = p18_max32(7, (7 * span_ref + (ref_base >> 1)) / ref_base);
        d_down  = p18_clamp32((h_raw * 14 + 50) / 100, p18_max32(3, min_shf), lash_max);
        trimmed = (h_raw * 48 + 50) / 100;
    } else {
        if (h_raw >= 5) {
            d_down = p18_clamp32((h_raw * 10 + 50) / 100, min_shf, max_shf);
        }
        trimmed = (h_raw * 52 + 50) / 100;
    }
    if (trimmed >= min_cv_h) {
        h_new = trimmed;
    } else if (h_raw >= min_cv_h) {
        h_new = min_cv_h;
    } else {
        /* Tiny distant eye (< 10 CV px): extend ONLY the INFERIOR edge so superior edge never rises! */
        int32_t grow = min_cv_h - h_raw;
        h_new   = min_cv_h;
        d_down += (grow + 1) / 2;
    }

    if (is_vert) {
        ecx += down_sign * d_down;
        ew   = h_new;
    } else {
        ecy += d_down;
        eh   = h_new;
    }

    /* Temporal 3/4-yaw shift away from foreshortened nasal bridge when >= 20 deg yaw */
    int32_t yaw_abs = p18_abs32((int32_t)yaw_deg_signed);
    int32_t temporal_dir = 0;
    if (yaw_abs >= 20) {
        temporal_dir = (yaw_deg_signed > 0) ? 1 : -1;
    } else if (has_face && face_w >= 12 && face_h >= 12) {
        int32_t f_horiz = is_vert ? (int32_t)face_h : (int32_t)face_w;
        int32_t f_vert  = is_vert ? (int32_t)face_w : (int32_t)face_h;
        int32_t e_horiz = is_vert ? ecy : ecx;
        int32_t c_horiz = is_vert ? (int32_t)face_cy : (int32_t)face_cx;
        /* Profile foreshortening: horizontal face width <= 78% of vertical face height */
        if (f_horiz * 100 <= 78 * f_vert && p18_abs32(e_horiz - c_horiz) * 100 >= 16 * f_horiz) {
            temporal_dir = (e_horiz < c_horiz) ? 1 : -1;
            yaw_abs = 28;
        }
    }
    if (temporal_dir != 0) {
        int32_t y_step = (yaw_abs >= 35) ? 2 : 1;
        if (is_vert) {
            int32_t w_prof = ((eh * 88 + 50) / 100);
            if (w_prof >= min_cv_h && w_prof < eh) eh = w_prof;
            ecy += temporal_dir * y_step;
        } else {
            int32_t w_prof = ((ew * 88 + 50) / 100);
            if (w_prof >= min_cv_h && w_prof < ew) ew = w_prof;
            ecx += temporal_dir * y_step;
        }
    }
    __atomic_store_n(&g_pose18_ext.last_eye_temporal_dir, temporal_dir, __ATOMIC_RELEASE);

    /* Clamp strictly inside parent Face box (with 1 px margin) when Face is valid */
    if (has_face && face_w >= 12 && face_h >= 12) {
        int32_t fx0 = (int32_t)face_cx - ((int32_t)face_w >> 1);
        int32_t fx1 = fx0 + (int32_t)face_w;
        int32_t fy0 = (int32_t)face_cy - ((int32_t)face_h >> 1);
        int32_t fy1 = fy0 + (int32_t)face_h;
        if (ew < (int32_t)face_w) ecx = p18_clamp32(ecx, fx0 + (ew >> 1), fx1 - (ew >> 1));
        if (eh < (int32_t)face_h) ecy = p18_clamp32(ecy, fy0 + (eh >> 1), fy1 - (eh >> 1));
    }

    ecx = p18_clamp32(ecx, ew >> 1, fw - (ew >> 1));
    ecy = p18_clamp32(ecy, eh >> 1, fh - (eh >> 1));

    int changed = (ecx != (int32_t)*io_eye_cx || ecy != (int32_t)*io_eye_cy ||
                   ew  != (int32_t)*io_eye_w  || eh  != (int32_t)*io_eye_h);
    *io_eye_cx = (int16_t)ecx;
    *io_eye_cy = (int16_t)ecy;
    *io_eye_w  = (int16_t)ew;
    *io_eye_h  = (int16_t)eh;
    return changed;
}

/* L4 Sensor-Space Inferior-Only Eye Floor (>= 204 sensor px > 0xC0 = 192 px):
 *   Extends ONLY the inferior (lower-lid) edge along orientation-aware u_down so the
 *   superior (eyelash/eyebrow) edge NEVER moves upward in landscape or vertical portraits! */
int z8_pose18_l4_inferior_eye_floor(
    uint8_t  rot_mode,
    int32_t  sensor_max_w,
    int32_t  sensor_max_h,
    int32_t *io_scx,
    int32_t *io_scy,
    int32_t *io_sw,
    int32_t *io_sh
) {
    if (!p18_active_generation()) return 0;
    if (!io_scx || !io_scy || !io_sw || !io_sh) return 0;
    const int32_t MIN_SENS = 204; /* > 0xC0 (192) & < 288 dual-strip threshold */
    int32_t scx = *io_scx, scy = *io_scy, sw = *io_sw, sh = *io_sh;
    int32_t tdir = __atomic_load_n(&g_pose18_ext.last_eye_temporal_dir, __ATOMIC_ACQUIRE);
    int changed = 0;

    if (rot_mode == 1u) {
        /* Vertical CW90: u_down = +X (keep superior -X edge scx - sw/2 fixed!) */
        if (sw < MIN_SENS) {
            int32_t sup_x0 = scx - (sw >> 1);
            sw  = MIN_SENS;
            scx = sup_x0 + (sw >> 1);
            changed = 1;
        }
        if (sh < MIN_SENS) {
            if (tdir > 0) {
                int32_t ant_y0 = scy - (sh >> 1);
                sh  = MIN_SENS;
                scy = ant_y0 + (sh >> 1);
            } else if (tdir < 0) {
                int32_t ant_y1 = scy + (sh >> 1);
                sh  = MIN_SENS;
                scy = ant_y1 - (sh >> 1);
            } else {
                sh = MIN_SENS;
            }
            changed = 1;
        }
    } else if (rot_mode == 2u) {
        /* Vertical CCW90: u_down = -X (keep superior +X edge scx + sw/2 fixed!) */
        if (sw < MIN_SENS) {
            int32_t sup_x1 = scx + (sw >> 1);
            sw  = MIN_SENS;
            scx = sup_x1 - (sw >> 1);
            changed = 1;
        }
        if (sh < MIN_SENS) {
            if (tdir > 0) {
                int32_t ant_y0 = scy - (sh >> 1);
                sh  = MIN_SENS;
                scy = ant_y0 + (sh >> 1);
            } else if (tdir < 0) {
                int32_t ant_y1 = scy + (sh >> 1);
                sh  = MIN_SENS;
                scy = ant_y1 - (sh >> 1);
            } else {
                sh = MIN_SENS;
            }
            changed = 1;
        }
    } else {
        /* Landscape (rot_mode == 0): u_down = +Y (keep superior -Y edge scy - sh/2 fixed!) */
        if (sh < MIN_SENS) {
            int32_t sup_y0 = scy - (sh >> 1);
            sh  = MIN_SENS;
            scy = sup_y0 + (sh >> 1);
            changed = 1;
        }
        if (sw < MIN_SENS) {
            if (tdir > 0) {
                int32_t ant_x0 = scx - (sw >> 1);
                sw  = MIN_SENS;
                scx = ant_x0 + (sw >> 1);
            } else if (tdir < 0) {
                int32_t ant_x1 = scx + (sw >> 1);
                sw  = MIN_SENS;
                scx = ant_x1 - (sw >> 1);
            } else {
                sw = MIN_SENS;
            }
            changed = 1;
        }
    }

    if (sensor_max_w > MIN_SENS) scx = p18_clamp32(scx, sw >> 1, sensor_max_w - (sw >> 1));
    if (sensor_max_h > MIN_SENS) scy = p18_clamp32(scy, sh >> 1, sensor_max_h - (sh >> 1));
    *io_scx = scx;
    *io_scy = scy;
    *io_sw  = sw;
    *io_sh  = sh;
    return changed;
}

static void p18_grid_span_1d(
    int32_t center, int32_t dim, int32_t origin, int32_t cell,
    int32_t frame_span, int32_t max_cells, int is_q12,
    int32_t *out_lo, int32_t *out_hi
) {
    if (cell <= 0 || frame_span <= 0) { *out_lo = 0; *out_hi = 0; return; }
    int32_t x0 = center - (dim >> 1);
    int32_t x1 = x0 + dim;
    if (is_q12) {
        x0 = (x0 * 4096) / frame_span;
        x1 = (x1 * 4096) / frame_span;
    }
    int32_t c0 = (x0 - origin) / cell;
    int32_t c1 = (x1 - origin) / cell;
    *out_lo = p18_clamp32(c0, 0, max_cells - 1);
    *out_hi = p18_clamp32(c1, *out_lo, max_cells - 1);
}

/* BirdAF behind neck-depth clamp on Pose18 synthetic Head boxes (37x25 PDAF grid):
 *   - Samples torso_bin from parent torso box
 *   - Isolates clean [torso_bin-2, torso_bin+2] 2D lobe when bimodal contamination exists
 *   - Falls back downward toward neck/collar if valid head phase cells in [torso_bin-2..+2] < 2. */
int z8_pose18_head_neck_depth_clamp(
    const uint8_t *depth_bin_25x37,
    const uint8_t *invalid_25x37,
    int32_t        grid_ox,
    int32_t        grid_oy,
    int32_t        grid_cw,
    int32_t        grid_ch,
    int32_t        fw,
    int32_t        fh,
    int16_t        torso_cx,
    int16_t        torso_cy,
    int16_t        torso_w,
    int16_t        torso_h,
    int16_t       *io_head_cx,
    int16_t       *io_head_cy,
    int16_t       *io_head_w,
    int16_t       *io_head_h
) {
    if (!p18_active_generation()) return 0;
    if (!depth_bin_25x37 || !invalid_25x37 || !io_head_cx || !io_head_cy || !io_head_w || !io_head_h) {
        return 0;
    }
    if (grid_cw <= 0 || grid_ch <= 0 || fw <= 0 || fh <= 0 || torso_w <= 0 || torso_h <= 0) {
        return 0;
    }
    int is_q12 = ((grid_ox + 37 * grid_cw) > fw * 2) ? 1 : 0;

    int32_t tc0 = 0, tc1 = 0, tr0 = 0, tr1 = 0;
    p18_grid_span_1d(torso_cx, torso_w, grid_ox, grid_cw, fw, 37, is_q12, &tc0, &tc1);
    p18_grid_span_1d(torso_cy, torso_h, grid_oy, grid_ch, fh, 25, is_q12, &tr0, &tr1);

    uint16_t hist[30];
    p18_zero(hist, sizeof(hist));
    uint32_t t_valid = 0u;
    for (int32_t r = tr0; r <= tr1; ++r) {
        for (int32_t c = tc0; c <= tc1; ++c) {
            uint32_t idx = (uint32_t)r * 37u + (uint32_t)c;
            if (invalid_25x37[idx] != 0u) continue;
            uint8_t b = depth_bin_25x37[idx];
            if (b >= 30u) continue;
            hist[b]++;
            t_valid++;
        }
    }
    if (t_valid < 2u) return 0;

    /* Find dominant 3-bin torso depth mode */
    int32_t torso_bin = -1;
    uint32_t best_mass = 0u;
    for (int32_t b = 0; b < 30; ++b) {
        uint32_t m = (uint32_t)hist[b];
        if (b > 0)  m += (uint32_t)hist[b - 1];
        if (b < 29) m += (uint32_t)hist[b + 1];
        if (m > best_mass) {
            best_mass = m;
            torso_bin = b;
        }
    }
    if (torso_bin < 0) return 0;

    int32_t lo_b = p18_max32(0, torso_bin - 2);
    int32_t hi_b = p18_min32(29, torso_bin + 2);
    int32_t hcx = (int32_t)*io_head_cx;
    int32_t hcy = (int32_t)*io_head_cy;
    int32_t hw  = (int32_t)*io_head_w;
    int32_t hh  = (int32_t)*io_head_h;

    int32_t hc0 = 0, hc1 = 0, hr0 = 0, hr1 = 0;
    p18_grid_span_1d(hcx, hw, grid_ox, grid_cw, fw, 37, is_q12, &hc0, &hc1);
    p18_grid_span_1d(hcy, hh, grid_oy, grid_ch, fh, 25, is_q12, &hr0, &hr1);

    uint32_t in_band = 0u, out_band = 0u;
    int32_t fc0 = 37, fc1 = -1, fr0 = 25, fr1 = -1;
    for (int32_t r = hr0; r <= hr1; ++r) {
        for (int32_t c = hc0; c <= hc1; ++c) {
            uint32_t idx = (uint32_t)r * 37u + (uint32_t)c;
            if (invalid_25x37[idx] != 0u) continue;
            int32_t b = (int32_t)depth_bin_25x37[idx];
            if (b >= 30) continue;
            if (b >= lo_b && b <= hi_b) {
                in_band++;
                if (c < fc0) fc0 = c;
                if (c > fc1) fc1 = c;
                if (r < fr0) fr0 = r;
                if (r > fr1) fr1 = r;
            } else {
                out_band++;
            }
        }
    }

    if (in_band >= 2u && out_band > 0u && fc0 <= fc1 && fr0 <= fr1) {
        /* Bimodal head box (background wall or closer occluder): isolate clean 2D torso-depth lobe */
        int32_t gx0 = grid_ox + fc0 * grid_cw;
        int32_t gx1 = grid_ox + (fc1 + 1) * grid_cw;
        int32_t gy0 = grid_oy + fr0 * grid_ch;
        int32_t gy1 = grid_oy + (fr1 + 1) * grid_ch;
        if (is_q12) {
            gx0 = (gx0 * fw + 2048) / 4096;
            gx1 = (gx1 * fw + 2048) / 4096;
            gy0 = (gy0 * fh + 2048) / 4096;
            gy1 = (gy1 * fh + 2048) / 4096;
        }
        int32_t ix0 = p18_max32(hcx - (hw >> 1), gx0);
        int32_t ix1 = p18_min32(hcx + (hw >> 1), gx1);
        int32_t iy0 = p18_max32(hcy - (hh >> 1), gy0);
        int32_t iy1 = p18_min32(hcy + (hh >> 1), gy1);
        if (ix1 > ix0 && iy1 > iy0) {
            int32_t nw = p18_clamp32(p18_max32(12, ix1 - ix0), 12, hw);
            int32_t nh = p18_clamp32(p18_max32(12, iy1 - iy0), 12, hh);
            int32_t ncx = p18_clamp32((ix0 + ix1) / 2, nw >> 1, fw - (nw >> 1));
            int32_t ncy = p18_clamp32((iy0 + iy1) / 2, nh >> 1, fh - (nh >> 1));
            *io_head_cx = (int16_t)ncx;
            *io_head_cy = (int16_t)ncy;
            *io_head_w  = (int16_t)nw;
            *io_head_h  = (int16_t)nh;
            return 1;
        }
    } else if (in_band < 2u) {
        /* Hair/sky phase void: pull head center downward toward neck/collar junction! */
        int32_t neck_cx = (int32_t)torso_cx;
        int32_t neck_cy = p18_clamp32((int32_t)torso_cy - ((int32_t)torso_h / 4), hh >> 1, fh - (hh >> 1));
        static const int32_t k_pull_pct[3] = { 45, 70, 90 };
        int32_t best_cx = (hcx * 35 + neck_cx * 65 + 50) / 100;
        int32_t best_cy = (hcy * 35 + neck_cy * 65 + 50) / 100;
        for (uint32_t s = 0u; s < 3u; ++s) {
            int32_t w_n = k_pull_pct[s], w_h = 100 - w_n;
            int32_t scx = (hcx * w_h + neck_cx * w_n + 50) / 100;
            int32_t scy = (hcy * w_h + neck_cy * w_n + 50) / 100;
            int32_t sc0 = 0, sc1 = 0, sr0 = 0, sr1 = 0;
            p18_grid_span_1d(scx, hw, grid_ox, grid_cw, fw, 37, is_q12, &sc0, &sc1);
            p18_grid_span_1d(scy, hh, grid_oy, grid_ch, fh, 25, is_q12, &sr0, &sr1);
            uint32_t cnt = 0u;
            for (int32_t r = sr0; r <= sr1; ++r) {
                for (int32_t c = sc0; c <= sc1; ++c) {
                    uint32_t idx = (uint32_t)r * 37u + (uint32_t)c;
                    if (invalid_25x37[idx] == 0u &&
                        depth_bin_25x37[idx] >= (uint8_t)lo_b &&
                        depth_bin_25x37[idx] <= (uint8_t)hi_b) {
                        cnt++;
                    }
                }
            }
            if (cnt >= 2u) {
                best_cx = scx;
                best_cy = scy;
                break;
            }
        }
        *io_head_cx = (int16_t)p18_clamp32(best_cx, hw >> 1, fw - (hw >> 1));
        *io_head_cy = (int16_t)p18_clamp32(best_cy, hh >> 1, fh - (hh >> 1));
        return 1;
    }
    return 0;
}

/* Portrait CVT1 R1 Turn-Bridge:
 *   560/680/650 fresh, 450/640/600 continuity ONLY when:
 *     - Pose18 is enabled
 *     - mode_row == 0 (People row) AND subj_mode is People (2) or Auto (1) (NEVER Birds == 5!)
 *     - (afon_active || portrait_certain_lock)
 *     - active human seen within 1.5 s
 *   Idle (!afon_active && !portrait_certain_lock) stays 100% stock! */
int z8_pose18_cvt_turn_bridge(
    uint32_t is_s2,
    uint32_t mode_row,
    uint32_t subj_mode,
    uint32_t idx,
    uint32_t part_type,
    uint32_t is_track,
    uint32_t afon_active,
    int32_t  stock_th,
    int32_t *out_th
) {
    if (!out_th || !p18_active_generation()) return 0;
    /* People row 0 only; in Nikon SettingDB: 1=Auto, 2=People, 5=Birds */
    if (mode_row != 0u) return 0;
    if (subj_mode != 2u && subj_mode != 1u) return 0;

    uint32_t cert = __atomic_load_n(&g_pose18_ext.certain_latched, __ATOMIC_ACQUIRE);
    if (afon_active == 0u && cert == 0u) {
        return 0; /* Idle stays 100% stock (900/800/800)! */
    }
    uint32_t seen_act = __atomic_load_n(&g_pose18_ext.human_seen_active, __ATOMIC_ACQUIRE);
    int cold_afon_people = 0;
    if (seen_act == 0u) {
        if (subj_mode == 2u && afon_active != 0u) {
            /* Dedicated People mode + active AF-ON press: break cold-start 800-threshold deadlock
             * on heavy makeup / single-eye profile subjects while keeping torso conservative (680)! */
            cold_afon_people = 1;
        } else {
            return 0;
        }
    } else {
        uint64_t now_us = p18_now_us();
        uint64_t last_us = __atomic_load_n(&g_pose18_ext.last_human_us, __ATOMIC_RELAXED);
        if (now_us != 0u && last_us != 0u && now_us > last_us + UINT64_C(1500000)) {
            if (subj_mode == 2u && afon_active != 0u) cold_afon_people = 1;
            else return 0;
        }
    }

    int32_t target = -1;
    if (idx == 0u) {
        target = cold_afon_people ? 680 : (is_track ? 450 : 560); /* People torso */
    } else if (idx == 1u || idx == 2u) {
        target = is_track ? 640 : 680; /* People head / face */
    } else if (part_type == 4u || part_type == 5u || idx == 48u || idx == 49u) {
        target = is_track ? 600 : 650; /* People eye */
    } else {
        return 0;
    }

    if (is_s2 != 0u && target > 0) {
        target -= 1; /* Stage 2 uses strict `score > th` */
    }
    if (target >= stock_th) return 0;
    *out_th = target;
    return 1;
}

/* BirdAF-style Portrait certain_lock Crowd Anti-Steal Hysteresis:
 *   Latches certain_lock once a People primary accumulates >= 6 high-conf Face/Eye frames,
 *   maintains the active human 1.5 s sight lease, and blocks frontal bystanders from stealing
 *   focus while the locked portrait subject turns their back! */
int z8_pose18_policy_certain_lock(
    int32_t   active_gid,
    uint32_t  active_family,
    uint32_t  active_seen_frames,
    uint8_t   cur_best_tier,
    int32_t   cur_conf_norm,
    uint32_t  chl_family,
    uint32_t  frame_id,
    uint64_t  now_us,
    int32_t   is_back_turned,
    int32_t   reframe_or_preempt,
    uint32_t *io_req_margin,
    uint32_t *io_req_confirm,
    int32_t  *io_bonus_score
) {
    if (!p18_active_generation()) return 0;

    /* Z8_POL_FAM_PEOPLE == 0u (in z8_subject_policy_abi.h: 0=PEOPLE, 1=ANIMAL, 2=VEHICLE, 3=OTHER) */
    if (active_gid < 0 || active_family != 0u) {
        uint64_t last_us  = __atomic_load_n(&g_pose18_ext.last_human_us, __ATOMIC_RELAXED);
        uint32_t last_fid = __atomic_load_n(&g_pose18_ext.last_human_fid, __ATOMIC_RELAXED);
        int expired = 0;
        if (now_us != 0u && last_us != 0u && now_us > last_us + UINT64_C(1500000)) expired = 1;
        if (frame_id != 0u && last_fid != 0u && (uint32_t)(frame_id - last_fid) > 90u) expired = 1;
        if (expired) {
            __atomic_store_n(&g_pose18_ext.certain_latched, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&g_pose18_ext.certain_gid_plus1, 0u, __ATOMIC_RELAXED);
            __atomic_store_n(&g_pose18_ext.certain_good_streak, 0u, __ATOMIC_RELAXED);
            __atomic_store_n(&g_pose18_ext.human_seen_active, 0u, __ATOMIC_RELEASE);
        }
        return 0;
    }

    uint32_t want_gp1 = (uint32_t)(active_gid + 1);
    uint32_t prev_gp1 = __atomic_load_n(&g_pose18_ext.certain_gid_plus1, __ATOMIC_RELAXED);
    uint32_t streak   = __atomic_load_n(&g_pose18_ext.certain_good_streak, __ATOMIC_RELAXED);
    uint32_t latched  = __atomic_load_n(&g_pose18_ext.certain_latched, __ATOMIC_RELAXED);

    if (prev_gp1 != want_gp1) {
        uint32_t prev_fid = __atomic_load_n(&g_pose18_ext.last_human_fid, __ATOMIC_RELAXED);
        int fast_relatch = (latched != 0u && frame_id != 0u && prev_fid != 0u &&
                            (uint32_t)(frame_id - prev_fid) <= 8u) ? 1 : 0;
        prev_gp1 = want_gp1;
        streak   = fast_relatch ? 4u : 0u;
        latched  = 0u;
    }
    if (cur_best_tier >= 2u && cur_conf_norm >= 650) {
        if (streak < 255u) streak++;
    }
    if (streak >= 6u || (active_seen_frames >= 10u && cur_best_tier >= 2u && cur_conf_norm >= 620)) {
        latched = 1u;
    }

    __atomic_store_n(&g_pose18_ext.certain_gid_plus1, prev_gp1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_pose18_ext.certain_good_streak, streak, __ATOMIC_RELAXED);
    __atomic_store_n(&g_pose18_ext.certain_latched, latched, __ATOMIC_RELEASE);
    __atomic_store_n(&g_pose18_ext.last_human_fid, frame_id, __ATOMIC_RELAXED);
    if (now_us != 0u) __atomic_store_n(&g_pose18_ext.last_human_us, now_us, __ATOMIC_RELAXED);
    __atomic_store_n(&g_pose18_ext.human_seen_active, 1u, __ATOMIC_RELEASE);

    if (!io_req_margin && !io_req_confirm && !io_bonus_score) {
        return 0;
    }
    if (!latched || reframe_or_preempt != 0 || chl_family != 0u) {
        return 0;
    }
    if (is_back_turned != 0 || cur_best_tier <= 1u) {
        if (io_req_margin && *io_req_margin < 55u)   *io_req_margin  = 55u;
        if (io_req_confirm && *io_req_confirm < 36u) *io_req_confirm = 36u;
        if (io_bonus_score && *io_bonus_score < 520) *io_bonus_score = 520;
        return 1;
    }
    return 0;
}

void z8_pose18_note_sub_path(int32_t gid, uint32_t frame_id, uint8_t active_path) {
    if (gid < 0 || !p18_active_generation()) return;
    uint32_t packed = ((uint32_t)(gid + 1) << 8) | ((uint32_t)active_path & 0xFFu);
    uint64_t pair = ((uint64_t)frame_id << 32) | (uint64_t)packed;
    __atomic_store_n(&g_pose18_ext.sub_path_pair, pair, __ATOMIC_RELEASE);
}

int z8_pose18_get_overlay_snapshot(z8_pose18_overlay_snap_t *out) {
    if (!out) return 0;
    p18_zero(out, sizeof(*out));
    uint32_t generation = p18_active_generation();
    if (!generation) return 0;
    uint8_t ovl_mode = (uint8_t)__atomic_load_n(&g_pose18_ext.overlay_mode, __ATOMIC_ACQUIRE);

    const p18_ovl_mbox_t *o = &g_pose18_ext.ovl;
    int have_ovl = 0;
    for (uint32_t t = 0u; t < 2u; ++t) {
        uint32_t s1 = __atomic_load_n(&o->seq, __ATOMIC_ACQUIRE);
        if (s1 == 0u) break;
        if ((s1 & 1u) != 0u) continue;
        uint32_t ogen = __atomic_load_n(&o->generation, __ATOMIC_RELAXED);
        z8_pose18_overlay_snap_t loc;
        loc.frame_id      = __atomic_load_n(&o->snap.frame_id, __ATOMIC_RELAXED);
        loc.gid           = __atomic_load_n(&o->snap.gid, __ATOMIC_RELAXED);
        loc.overlay_mode  = ovl_mode;
        loc.active_path   = __atomic_load_n(&o->snap.active_path, __ATOMIC_RELAXED);
        loc.n_vis_kpts    = __atomic_load_n(&o->snap.n_vis_kpts, __ATOMIC_RELAXED);
        loc.kpt_head_mask = __atomic_load_n(&o->snap.kpt_head_mask, __ATOMIC_RELAXED);
        for (uint32_t i = 0u; i < 4u; ++i) {
            loc.head_box_q6[i]  = __atomic_load_n(&o->snap.head_box_q6[i], __ATOMIC_RELAXED);
            loc.torso_box_q6[i] = __atomic_load_n(&o->snap.torso_box_q6[i], __ATOMIC_RELAXED);
        }
        for (uint32_t k = 0u; k < 10u; ++k) {
            loc.kpts_xy_q6[k][0] = __atomic_load_n(&o->snap.kpts_xy_q6[k][0], __ATOMIC_RELAXED);
            loc.kpts_xy_q6[k][1] = __atomic_load_n(&o->snap.kpts_xy_q6[k][1], __ATOMIC_RELAXED);
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s1 == __atomic_load_n(&o->seq, __ATOMIC_ACQUIRE)) {
            if (ogen == generation) {
                p18_copy(out, &loc, sizeof(*out));
                have_ovl = 1;
            }
            break;
        }
    }

    uint64_t sp_pair   = __atomic_load_n(&g_pose18_ext.sub_path_pair, __ATOMIC_ACQUIRE);
    uint32_t sp_packed = (uint32_t)(sp_pair & 0xFFFFFFFFULL);
    uint32_t sp_fid    = (uint32_t)(sp_pair >> 32);
    if (sp_packed != 0u) {
        int32_t sp_gid  = (int32_t)(sp_packed >> 8) - 1;
        uint8_t sp_path = (uint8_t)(sp_packed & 0xFFu);
        if (!have_ovl || (int32_t)(sp_fid - out->frame_id) >= 0) {
            /* The eye was refined on this frame: joints of the same person stay (six frames, as in the drawing). */
            int keep = have_ovl && out->gid == sp_gid && out->active_path == Z8_POSE18_PATH_MAIN_IPU0 &&
                       sp_fid - out->frame_id <= 6u;
            out->frame_id     = sp_fid;
            out->gid          = sp_gid;
            out->overlay_mode = ovl_mode;
            out->active_path  = sp_path;
            if (sp_path == Z8_POSE18_PATH_SUB_C2 && !keep) {
                out->n_vis_kpts = 0u;
                out->torso_box_q6[2] = 0;
            }
            have_ovl = 1;
        }
    }

    out->overlay_mode = ovl_mode;
    return have_ovl ? 1 : (ovl_mode != 0u ? 1 : 0);
}
