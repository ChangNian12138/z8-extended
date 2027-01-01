/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 Feature-Zone Module (pose18): Portrait-AF v4 Shallow-DoF Pupil Strip Selector (R14b)
 * & Pure-Integer 3-Mode IMM Z-Axis Optical Focus Engine (reusing BirdAF lens-driver hooks).
 *
 * Strictly freestanding scalar C11 (-mgeneral-regs-only -mstrict-align -Oz):
 *   - ZERO FP, ZERO SIMD, ZERO .data, ZERO heap, ZERO fixed extension addresses
 *   - Strictly gated on z8_system_state() == Z8_SYSTEM_READY && Pose18 mode == On && subject == 2 (People)
 *   - 0-bit perturbation on SAFE.FLAG, No-Card, Pose18 Off, Birds (5), Animals (3), Vehicles (4)
 *   - Real-time (F_max / F_cur)^2 aperture-scaled lens SA focus-shift compensation
 *   - 2D silhouette-aware exterior half-ring + one-sided 320 um iris plateau (lashes/makeup/glasses/profile)
 *   - 3-mode integer IMM + 3-phase strip pool + step + blink cover + coherent 3-frame motion restart
 *   - Sub-step 1/256th motor rounding via z8_bird_lens_place & Nyquist 2-px optical green-box verdict.
 */
#include "z8_features.h"
#include "z8_pose18_abi.h"

/* Stock Nikon Z8 C 3.11 dense PDAF & lens-driver addresses (verified in 0x40E09058 & bird_lens.c) */
#define P18_STOCK_G_VA        UINT64_C(0x0A037D9440)
#define P18_STOCK_D0_VA       UINT64_C(0x0A037D9480)
#define P18_STOCK_CTX_VA      UINT64_C(0x0A037D96D8)
#define P18_LENS_STATES_VA    UINT64_C(0x0A037DBF50)
#define P18_DRAM_ROT_VA       UINT64_C(0x0A02EC2D7E)
#define P18_ROM_LENS_TABLE    UINT64_C(0x40DB2A1C)
#define P18_ROM_LENS_STEPS_OF UINT64_C(0x40DB76B0)
#define P18_ROM_CAMERA_LEADS  UINT64_C(0x40E0F660)
#define P18_ROM_CAMERA_TICKS  UINT64_C(0x40DB3F5C)
#define P18_INV_DIST          INT32_C(0x7fffffff)
#define P18_ZS_U              256
#define P18_ZS_LIM            (250000 * P18_ZS_U)

/* Stock camera struct offsets (verified in 0x40E09058 & bird_lens.c) */
#define P18_CAM_SWITCH_OFF    0x48u
#define P18_CAM_FNUM_OFF      0x4Eu
#define P18_CAM_FOCAL_OFF     0x58u
#define P18_CAM_LOWEST_OFF    0x70u
#define P18_CAM_HIGHEST_OFF   0x78u
#define P18_CAM_SWITCHED_OFF  0xC0u
#define P18_CAM_LIM_FAR_OFF   0xC4u
#define P18_CAM_LIM_NEAR_OFF  0xC8u
#define P18_CAM_FACTORS_OFF   0x19Cu
#define P18_CAM_PER_MM_OFF    0x1A4u
#define P18_CAM_SET_OFF       0x1188u
#define P18_CAM_TRIM_OFF      0x11F8u

typedef uint64_t (*p18_stock_fn_t)(
    uintptr_t, uintptr_t, uintptr_t, uintptr_t,
    uintptr_t, uintptr_t, uintptr_t, uintptr_t
);
#define P18_STOCK_CALL(at, a, b, c, d, e, f, g, h) \
    (((p18_stock_fn_t)(uintptr_t)(at))((uintptr_t)(a), (uintptr_t)(b), (uintptr_t)(c), (uintptr_t)(d), \
                                       (uintptr_t)(e), (uintptr_t)(f), (uintptr_t)(g), (uintptr_t)(h)))

typedef struct p18_eye_obs_slot {
    int32_t raw_cells[32];
    int32_t outer_ring[16];
    int32_t raw_n;
    int32_t ring_n;
    int32_t side;
    int32_t valid;
} p18_eye_obs_slot_t;

typedef struct p18_pupil_state {
    int32_t  ema_step_fw;
    int32_t  ema_conf;
    int32_t  prev_head_w;
    int32_t  prev_subj_id;
    int32_t  prev_hcx;
    int32_t  prev_hcy;
    uint32_t prev_valid;
    int32_t  behind_state;
    int32_t  sa_offset_fw;
    uint32_t spike_reject_cnt;
    uint32_t plateau_used_cnt;

    /* Per-tick captured observations for People Z-axis optical servo (0x40E09058 -> 0x40E11440) */
    uint32_t           zservo_tick_armed;
    int32_t            tick_subj_id;
    int32_t            tick_strip_ph;
    int32_t            tick_d_head_raw;
    int32_t            tick_picked_sel;
    uint8_t            tick_has_eye_box;
    uint8_t            tick_rot_mode;
    int16_t            tick_head_spx[4];
    p18_eye_obs_slot_t tick_eye[2];

    /* Persistent BirdAF-style lens kinematics + R14b 3-mode integer IMM Z-servo */
    z8_pose18_zservo_state_t zservo;
    int32_t                  lens_inited;
    int32_t                  lens_steps;
    int32_t                  lens_um_q8;
    int32_t                  lens_focal_q8;
    int32_t                  lens_range;
    int32_t                  last_me_ms;
    uint32_t                 seq_30hz;
    uint32_t                 leads;
    int32_t                  goal_steps;
    int32_t                  exact_steps_q8;
    int32_t                  last_cmd_q8;
    int32_t                  last_green;
} p18_pupil_state_t;

uint32_t z8_pose18_pupil_gate;
uint32_t z8_pose18_pupil_active;
static p18_pupil_state_t g_p18_pupil;

/* Prevent LLVM -mcmodel=large / IPSCCP from propagating & splitting 64-bit movz/movk across basic blocks */
static __attribute__((noinline)) p18_pupil_state_t *p18_pupil_ptr(void) {
    p18_pupil_state_t *p = &g_p18_pupil;
#if !defined(Z8_POSE18_HOST_TEST) && defined(__aarch64__)
    __asm__ volatile("" : "+r"(p));
#endif
    return p;
}
static __attribute__((noinline)) uint32_t *p18_pupil_gate_ptr(void) {
    uint32_t *p = &z8_pose18_pupil_gate;
#if !defined(Z8_POSE18_HOST_TEST) && defined(__aarch64__)
    __asm__ volatile("" : "+r"(p));
#endif
    return p;
}
static __attribute__((noinline)) uint32_t *p18_pupil_active_ptr(void) {
    uint32_t *p = &z8_pose18_pupil_active;
#if !defined(Z8_POSE18_HOST_TEST) && defined(__aarch64__)
    __asm__ volatile("" : "+r"(p));
#endif
    return p;
}

#ifdef Z8_POSE18_HOST_TEST
static uintptr_t g_p18_host_g_va;
static uintptr_t g_p18_host_ctx_va;

void z8_pose18_pupil_set_host_stock_ptrs(uintptr_t g_va, uintptr_t ctx_ptr_va) {
    g_p18_host_g_va   = g_va;
    g_p18_host_ctx_va = ctx_ptr_va;
}

static inline uintptr_t p18_stock_g_va(void)   { return g_p18_host_g_va; }
static inline uintptr_t p18_stock_d0_va(void)  { return g_p18_host_g_va ? (g_p18_host_g_va + 0x40u) : 0u; }
static inline uintptr_t p18_stock_ctx_va(void) { return g_p18_host_ctx_va; }
static inline int p18_in_stock_dram(uintptr_t at) {
    return at >= UINT64_C(0x10000);
}
#else
static inline uintptr_t p18_stock_g_va(void)   { return (uintptr_t)P18_STOCK_G_VA; }
static inline uintptr_t p18_stock_d0_va(void)  { return (uintptr_t)P18_STOCK_D0_VA; }
static inline uintptr_t p18_stock_ctx_va(void) { return (uintptr_t)P18_STOCK_CTX_VA; }
static inline int p18_in_stock_dram(uintptr_t at) {
    return (at >= UINT64_C(0x0A00000000) && at < UINT64_C(0x0A80000000)) ||
           (at >= UINT64_C(0x0E00000000) && at < UINT64_C(0x0E80000000));
}
#endif

static inline int64_t p18_abs64(int64_t v) { return (v < 0) ? -v : v; }
static inline int32_t p18_abs32(int32_t v) { return (v < 0) ? -v : v; }
static inline int32_t p18_p_min(int32_t a, int32_t b) { return (a < b) ? a : b; }
static inline int32_t p18_p_max(int32_t a, int32_t b) { return (a > b) ? a : b; }
static inline int32_t p18_clip64(int64_t x, int32_t lo, int32_t hi) {
    return (x < (int64_t)lo) ? lo : ((x > (int64_t)hi) ? hi : (int32_t)x);
}
static inline int32_t p18_clamp_fw(int64_t v) {
    if (v > INT64_C(0x3fffffff)) return INT32_C(0x3fffffff);
    if (v < -INT64_C(0x3fffffff)) return -INT32_C(0x3fffffff);
    return (int32_t)v;
}
static inline int p18_zs_valid(int32_t x) {
    return x >= -P18_ZS_LIM && x <= P18_ZS_LIM;
}
static inline int32_t p18_zs_sq(int32_t x) {
    return (int32_t)(((int64_t)x * (int64_t)x) / P18_ZS_U);
}
static inline int32_t p18_zs_root(int32_t n) {
    if (n <= 0) return 0;
    int32_t lo = 0, hi = 46341;
    while (hi - lo > 1) {
        int32_t a = (lo + hi) >> 1;
        if (a * a > n) hi = a;
        else lo = a;
    }
    return lo;
}
static void p18_sort_i32(int32_t *a, int32_t n) {
    for (int32_t i = 1; i < n; ++i) {
        int32_t v = a[i], j = i;
        while (j > 0 && a[j - 1] > v) {
            a[j] = a[j - 1];
            j--;
        }
        a[j] = v;
    }
}

static inline void p18_zero_words(void *dst, size_t nbytes) {
    volatile uint32_t *w = (volatile uint32_t *)dst;
    size_t nw = nbytes >> 2;
    for (size_t i = 0u; i < nw; ++i) {
        w[i] = 0u;
    }
}

static inline void p18_reset_ema_track(void) {
    p18_pupil_state_t *ps = p18_pupil_ptr();
    ps->ema_step_fw       = 0;
    ps->ema_conf          = 0;
    ps->prev_head_w       = 0;
    ps->prev_valid        = 0u;
    ps->zservo_tick_armed = 0u;
    ps->zservo.ready      = 0;
    ps->zservo.id         = 0;
    ps->lens_inited       = 0;
    ps->leads             = 0u;
}

void z8_pose18_pupil_set_gate(uint32_t enabled) {
    if (!enabled) {
        __atomic_store_n(p18_pupil_active_ptr(), 0u, __ATOMIC_RELEASE);
        p18_reset_ema_track();
    }
    __atomic_store_n(p18_pupil_gate_ptr(), enabled ? 1u : 0u, __ATOMIC_RELEASE);
}

int32_t z8_pose18_pupil_calc_sa_fw(int32_t focal_q8, uint32_t f_num_q8) {
    if (focal_q8 <= 0 || focal_q8 > (2000 << 8) || f_num_q8 < 200u || f_num_q8 > 4096u) {
        return 0;
    }
    int32_t focal_mm = (int32_t)(((int64_t)focal_q8 + 128) >> 8);
    int32_t base_fw  = 256;  /* 1.0 um * 256 */
    uint32_t f_ref   = 461u; /* f/1.8 * 256  */
    if (focal_mm < 68) {
        base_fw = 1920;      /* 7.5 um * 256 */
        f_ref   = 307u;      /* f/1.2 * 256  */
    } else if (focal_mm <= 110) {
        base_fw = 1408;      /* 5.5 um * 256 */
        f_ref   = 307u;      /* f/1.2 * 256  */
    }
    if (f_num_q8 <= f_ref) {
        return base_fw;
    }
    uint64_t num = (uint64_t)(uint32_t)base_fw * (uint64_t)f_ref * (uint64_t)f_ref;
    uint64_t den = (uint64_t)f_num_q8 * (uint64_t)f_num_q8;
    int32_t scaled = (int32_t)((num + (den >> 1)) / den);
    return (scaled > base_fw) ? base_fw : ((scaled < 0) ? 0 : scaled);
}

/* R14b 2D profile silhouette detector (r14b_geometry.h):
 *   Returns -1 (left outline), +1 (right outline), or 0 (enclosed interior eye). */
int z8_pose18_r14b_side(
    int32_t el,
    int32_t er,
    int32_t hl,
    int32_t hr,
    int32_t fh,
    int32_t fv,
    int32_t yaw_sin_q8
) {
    if (hr <= hl || er <= el || er <= hl || el >= hr) return 0;
    int32_t left   = el - hl;
    int32_t right  = hr - er;
    int32_t side   = (left < right) ? -1 : 1;
    int32_t margin = (left < right) ? left : right;
    if (100 * margin < 12 * (hr - hl) ||
        (fh > 0 && fv > 0 && 5 * fh <= 4 * fv) ||
        yaw_sin_q8 >= 181 || yaw_sin_q8 <= -181) {
        return side;
    }
    return 0;
}

static inline int p18_r14b_exterior(int32_t side, int32_t x0, int32_t x1, int32_t hl, int32_t hr) {
    return (side > 0 && x0 >= hr) || (side < 0 && x1 <= hl);
}

static int32_t p18_eval_behind_stock(uintptr_t rec_ptr) {
    uintptr_t g_va = p18_stock_g_va();
    if (!p18_in_stock_dram(g_va)) return 1;
    int32_t pred = *(const volatile int32_t *)(g_va + 0x21CULL);
    uintptr_t box_ptr = rec_ptr + 0x38u; /* body slot */
    uint16_t bw = *(const volatile uint16_t *)(box_ptr + 4u);
    if (bw == 0u) {
        box_ptr = rec_ptr + 0x24u;       /* head slot fallback */
        bw = *(const volatile uint16_t *)(box_ptr + 4u);
        if (bw == 0u) return 0;
    }
    if (pred == P18_INV_DIST) return 1;

    int32_t cell_w = (int32_t)*(const volatile int16_t *)(g_va + 0x1FCULL);
    int32_t cell_h = (int32_t)*(const volatile int16_t *)(g_va + 0x200ULL);
    if (cell_w <= 0) {
        int32_t sx = *(const volatile int32_t *)(g_va + 0x250ULL);
        cell_w = (sx >= 64 && sx <= 512) ? sx : 256;
    }
    if (cell_h <= 0) cell_h = 288;
    if (cell_w <= 0 || cell_h <= 0) return 1;

    int32_t gx0 = (int32_t)*(const volatile int16_t *)(g_va + 0x08ULL);
    int32_t gy0 = (int32_t)*(const volatile int16_t *)(g_va + 0x0AULL);
    int32_t bcx = (int32_t)*(const volatile int16_t *)(box_ptr + 0u) - gx0;
    int32_t bcy = (int32_t)*(const volatile int16_t *)(box_ptr + 2u) - gy0;
    int32_t bhw = (int32_t)(*(const volatile uint16_t *)(box_ptr + 4u)) >> 1;
    int32_t bhh = (int32_t)(*(const volatile uint16_t *)(box_ptr + 6u)) >> 1;

    int32_t c_lo = p18_p_max(0,  (bcx - bhw) / cell_w - 2);
    int32_t c_hi = p18_p_min(28, (bcx + bhw) / cell_w + 2);
    int32_t r_lo = p18_p_max(0,  (bcy - bhh) / cell_h - 2);
    int32_t r_hi = p18_p_min(16, (bcy + bhh) / cell_h + 2);

    uintptr_t dist_va = (uintptr_t)*(const volatile uint64_t *)(g_va + 0x2D0ULL);
    uintptr_t rank_va = (uintptr_t)*(const volatile uint64_t *)(g_va + 0x2D8ULL);
    if (!p18_in_stock_dram(dist_va) || !p18_in_stock_dram(rank_va)) return 1;

    const volatile int32_t *dists = (const volatile int32_t *)dist_va;
    const volatile uint8_t *ranks = (const volatile uint8_t *)rank_va;
    int64_t far_cut = (int64_t)pred + INT64_C(0x15E00); /* +350 um * 256 */
    int32_t hits = 0;

    for (int32_t r = r_lo; r <= r_hi; ++r) {
        int32_t row_off = r * 29;
        for (int32_t c = c_lo; c <= c_hi; ++c) {
            if (ranks[row_off + c] > 1u) continue;
            int32_t dv = dists[row_off + c];
            if (dv == P18_INV_DIST) continue;
            if ((int64_t)dv > far_cut) {
                if (++hits >= 3) return 2;
            }
        }
    }
    return 1;
}

static inline uint8_t p18_read_rot_mode_hw(void) {
#ifdef Z8_POSE18_HOST_TEST
    return 0u;
#else
    uint8_t r = *(const volatile uint8_t *)(uintptr_t)P18_DRAM_ROT_VA;
    return (r == 1u || r == 2u) ? r : 0u;
#endif
}

void z8_pose18_pupil_begin_c(uintptr_t camera, uintptr_t rec_ptr) {
#ifndef Z8_POSE18_HOST_TEST
    if (z8_system_state() != Z8_SYSTEM_READY) {
        __atomic_store_n(p18_pupil_active_ptr(), 0u, __ATOMIC_RELEASE);
        p18_reset_ema_track();
        return;
    }
#endif
    /* In AfService L4 (0x0A037D3D50), rec[+0x08] == 0 means valid non-vetoed subject and
     * rec[+0x0C] is z8_subject_type (0 = Human/People, 1 = Animal/Bird, 2 = Vehicle, 3 = None).
     * Also verify af_in[+0x148] subject-detect mode is Auto (1) or People (2). */
    if (!__atomic_load_n(p18_pupil_gate_ptr(), __ATOMIC_ACQUIRE) ||
        !p18_in_stock_dram(rec_ptr) ||
        *(const volatile uint8_t *)(rec_ptr + 0x08u) != 0u ||
        *(const volatile int32_t *)(rec_ptr + 0x0Cu) != 0) {
        __atomic_store_n(p18_pupil_active_ptr(), 0u, __ATOMIC_RELEASE);
        p18_reset_ema_track();
        return;
    }
    uintptr_t ctx_slot = p18_stock_ctx_va();
    uintptr_t af_in = p18_in_stock_dram(ctx_slot) ? (uintptr_t)*(const volatile uint64_t *)ctx_slot : 0u;
    if (p18_in_stock_dram(af_in)) {
        uint32_t subj_mode = *(const volatile uint32_t *)(af_in + 0x148u);
        if (subj_mode != 1u && subj_mode != 2u) {
            __atomic_store_n(p18_pupil_active_ptr(), 0u, __ATOMIC_RELEASE);
            p18_reset_ema_track();
            return;
        }
    }

    p18_pupil_state_t *ps = p18_pupil_ptr();
    int32_t subj_id = *(const volatile int32_t *)(rec_ptr + 0x04u);
    uintptr_t h_ptr = rec_ptr + 0x24u;
    int16_t hcx = *(const volatile int16_t *)(h_ptr + 0u);
    int16_t hcy = *(const volatile int16_t *)(h_ptr + 2u);
    int16_t hw  = *(const volatile int16_t *)(h_ptr + 4u);
    int16_t hh  = *(const volatile int16_t *)(h_ptr + 6u);
    if (hw <= 0 || hh <= 0) {
        hw = 0;
        hh = 0;
    }

    if (!ps->prev_valid || subj_id != ps->prev_subj_id ||
        (hw > 0 && (p18_abs64((int64_t)hcx - (int64_t)ps->prev_hcx) * 2 > (int64_t)hw ||
                    p18_abs64((int64_t)hcy - (int64_t)ps->prev_hcy) * 2 > (int64_t)hw))) {
        ps->ema_step_fw  = 0;
        ps->ema_conf     = 0;
        ps->prev_head_w  = 0;
        ps->zservo.ready = 0;
        ps->zservo.id    = 0;
        ps->zservo.frame = 0u;
    }
    ps->prev_subj_id = subj_id;
    ps->prev_hcx     = (int32_t)hcx;
    ps->prev_hcy     = (int32_t)hcy;
    ps->prev_valid   = 1u;

    /* At 0x40E09160, x19 (x0 of 0x40E09058) is a small wrapper struct whose +0x10 qword is `camera`
     * (0x40E02878: ldr x8, [x21, #16]). Dereference *(x19 + 0x10) FIRST so we never read past a
     * short wrapper, falling back to direct `camera` only when +0x10 is not a DRAM pointer (host mocks). */
    int32_t sa_fw = 0;
    if (p18_in_stock_dram(camera)) {
        uintptr_t cam_ptr = (uintptr_t)*(const volatile uint64_t *)(camera + 0x10u);
        if (!p18_in_stock_dram(cam_ptr)) {
            cam_ptr = camera;
        }
        uint16_t f_num_q8 = *(const volatile uint16_t *)(cam_ptr + P18_CAM_FNUM_OFF);
        int32_t  focal_q8 = *(const volatile int32_t  *)(cam_ptr + P18_CAM_FOCAL_OFF);
        sa_fw = z8_pose18_pupil_calc_sa_fw(focal_q8, (uint32_t)f_num_q8);
    }
    ps->sa_offset_fw     = sa_fw;
    ps->behind_state     = p18_eval_behind_stock(rec_ptr);
    ps->tick_subj_id     = subj_id;
    ps->tick_d_head_raw  = P18_INV_DIST;
    ps->tick_picked_sel  = *(const volatile int32_t *)(rec_ptr + 0x14u);
    ps->tick_rot_mode    = p18_read_rot_mode_hw();
    ps->tick_head_spx[0] = hcx;
    ps->tick_head_spx[1] = hcy;
    ps->tick_head_spx[2] = hw;
    ps->tick_head_spx[3] = hh;
    ps->tick_eye[0].valid = 0;
    ps->tick_eye[0].raw_n = 0;
    ps->tick_eye[1].valid = 0;
    ps->tick_eye[1].raw_n = 0;
    int16_t ew1 = *(const volatile int16_t *)(rec_ptr + 0x64u);
    int16_t eh1 = *(const volatile int16_t *)(rec_ptr + 0x66u);
    int16_t ew2 = *(const volatile int16_t *)(rec_ptr + 0x78u);
    int16_t eh2 = *(const volatile int16_t *)(rec_ptr + 0x7Au);
    ps->tick_has_eye_box = ((ew1 > 0 && eh1 > 0) || (ew2 > 0 && eh2 > 0)) ? 1u : 0u;
    __atomic_store_n(&ps->zservo_tick_armed, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(p18_pupil_active_ptr(), 1u, __ATOMIC_RELEASE);
}

/* Portrait-AF v4 R14b Silhouette-Aware One-Sided 320 um Iris Strip Selector:
 *   - When head_box_spx != NULL (live firmware & v4 callers):
 *       * Interior eye (side == 0): full outer ring 2/3 clutter veto + ONE | WIDE (320 um far cap,
 *         zero d_near front-pull -> rescues heavy false eyelashes & eyeglasses!)
 *       * Silhouette edge eye (side != 0): exterior-head half-ring veto (r_ext >= 2, >=50% or >=2)
 *         + r_ext < 2 [d_head - 48 um .. d_head + 48 um] wall protection!
 *   - When head_box_spx == NULL (legacy 15-arg host wrapper): preserves legacy D_fix [cap, near]. */
int32_t z8_pose18_pupil_eval_strip_v4_host(
    int32_t         is_eye,
    uint8_t         rot_mode,
    const int16_t   part_box_spx[4],
    const int16_t   head_box_spx[4],
    int32_t         yaw_sin_q8,
    int32_t         strip_ph,
    int32_t         pred,
    int32_t         d_head,
    int32_t         behind_state,
    int32_t         sa_offset_fw,
    int32_t         ema_conf,
    const int32_t  *dist_base,
    const uint16_t *rank_base,
    int32_t         col_lo,
    int32_t         col_hi,
    int32_t         row_lo,
    int32_t         row_hi,
    uint16_t       *cell_out,
    int32_t        *out_raw32,
    int32_t        *out_raw_n,
    int32_t        *out_ring16,
    int32_t        *out_ring_n,
    int32_t        *out_side
) {
    if (out_raw_n)  *out_raw_n  = 0;
    if (out_ring_n) *out_ring_n = 0;
    if (out_side)   *out_side   = 0;
    if (!dist_base || !rank_base || !cell_out || !part_box_spx) return P18_INV_DIST;
    p18_pupil_state_t *ps = p18_pupil_ptr();

    int32_t p_scx = (int32_t)part_box_spx[0];
    int32_t p_scy = (int32_t)part_box_spx[1];
    int32_t p_sw  = (int32_t)part_box_spx[2];
    int32_t p_sh  = (int32_t)part_box_spx[3];
    int32_t bx0 = p_scx - (p_sw >> 1), bx1 = bx0 + p_sw;
    int32_t by0 = p_scy - (p_sh >> 1), by1 = by0 + p_sh;
    const int32_t min_y_ov = 46;
    int32_t min_x_ov = (p_sw * 96) >> 8;
    if (min_x_ov > 136) min_x_ov = 136;
    if (min_x_ov < 64)  min_x_ov = 64;

    int32_t  raw_vals[32];
    uint16_t raw_cols[32];
    uint16_t raw_rows[32];
    int32_t  raw_n = 0;

    int32_t  best_ov_area = -1;
    uint16_t best_ov_c = 0u, best_ov_r = 0u;

    /* Live PDAF grid geometry at 0x0A037D9690..0x0A037D969C (g_va + 0x250..0x25C = [x24, #64..76]):
     *   - Full-Frame FX silicon: step_x=256, width_x=256, orig_x=424, orig_y=312
     *   - Fine-column DX/zoom (and legacy host defaults): step_x=128, width_x=256, orig_x=2208, orig_y=304 */
    int32_t g_step_x = 128, g_width_x = 256, g_orig_x = 2208, g_orig_y = 304;
    uintptr_t g_va_grid = p18_stock_g_va();
    if (p18_in_stock_dram(g_va_grid)) {
        int32_t sx = *(const volatile int32_t *)(g_va_grid + 0x250ULL);
        int32_t wx = *(const volatile int32_t *)(g_va_grid + 0x254ULL);
        int32_t ox = *(const volatile int32_t *)(g_va_grid + 0x258ULL);
        int32_t oy = *(const volatile int32_t *)(g_va_grid + 0x25CULL);
        if (sx >= 64 && sx <= 512 && wx >= 64 && wx <= 512 &&
            ox >= 0 && ox <= 6000 && oy >= 0 && oy <= 4000) {
            g_step_x  = sx;
            g_width_x = wx;
            g_orig_x  = ox;
            g_orig_y  = oy;
        }
    }

    for (int32_t r = row_lo; r < row_hi; ++r) {
        if (r < 0 || r >= 17) continue;
        int32_t ov_y = 96;
        if (is_eye) {
            int32_t ys0 = g_orig_y + 96 * (strip_ph & 3) + 288 * r;
            int32_t ys1 = ys0 + 96;
            ov_y = (by1 < ys1 ? by1 : ys1) - (by0 > ys0 ? by0 : ys0);
        }
        int32_t base_idx = r * 29;
        for (int32_t c = col_lo; c < col_hi; ++c) {
            if (c < 0 || c >= 29) continue;
            if (rank_base[base_idx + c] > 1u) continue;
            int32_t d = dist_base[base_idx + c];
            if (d == P18_INV_DIST) continue;
            if (is_eye) {
                int32_t xs0 = g_orig_x + g_step_x * c;
                int32_t xs1 = xs0 + g_width_x;
                int32_t ov_x = (bx1 < xs1 ? bx1 : xs1) - (bx0 > xs0 ? bx0 : xs0);
                int32_t area = (ov_y > 0 && ov_x > 0) ? (ov_y * ov_x) : 0;
                if (area > best_ov_area) {
                    best_ov_area = area;
                    best_ov_c    = (uint16_t)c;
                    best_ov_r    = (uint16_t)r;
                }
                if (ov_y < min_y_ov || ov_x < min_x_ov) {
                    ps->spike_reject_cnt++;
                    continue;
                }
            }
            if (raw_n < 32) {
                raw_vals[raw_n] = d;
                raw_cols[raw_n] = (uint16_t)c;
                raw_rows[raw_n] = (uint16_t)r;
                raw_n++;
            }
        }
    }

    if (out_raw32 && out_raw_n) {
        for (int32_t i = 0; i < raw_n; ++i) out_raw32[i] = raw_vals[i];
        *out_raw_n = raw_n;
    }

    /* Compute 2D silhouette side & exterior/full outer ring when head_box_spx is available */
    int     has_v4_geom = (is_eye && head_box_spx != NULL && head_box_spx[2] > 0 && head_box_spx[3] > 0) ? 1 : 0;
    int32_t side        = 0;
    int32_t ring_vals[16];
    int32_t ring_dist[16];
    int32_t ring_n = 0;

    if (has_v4_geom) {
        int is_vert = (rot_mode == 1u || rot_mode == 2u);
        int32_t hx0 = (int32_t)head_box_spx[0] - ((int32_t)head_box_spx[2] >> 1);
        int32_t hx1 = hx0 + (int32_t)head_box_spx[2];
        int32_t hy0 = (int32_t)head_box_spx[1] - ((int32_t)head_box_spx[3] >> 1);
        int32_t hy1 = hy0 + (int32_t)head_box_spx[3];
        int32_t el  = is_vert ? by0 : bx0;
        int32_t er  = is_vert ? by1 : bx1;
        int32_t hl  = is_vert ? hy0 : hx0;
        int32_t hr  = is_vert ? hy1 : hx1;
        int32_t fh  = is_vert ? (int32_t)head_box_spx[3] : (int32_t)head_box_spx[2];
        int32_t fv  = is_vert ? (int32_t)head_box_spx[2] : (int32_t)head_box_spx[3];
        side = z8_pose18_r14b_side(el, er, hl, hr, fh, fv, yaw_sin_q8);
        if (out_side) *out_side = side;

        int32_t half_wx = g_width_x >> 1;
        int32_t max_dx  = g_width_x + ((g_step_x > 128) ? g_step_x : 128);
        for (int32_t r = 0; r < 17; ++r) {
            int32_t ys0 = g_orig_y + 96 * (strip_ph & 3) + 288 * r;
            int32_t ys1 = ys0 + 96;
            int32_t ymid = ys0 + 48;
            int32_t dy = p18_abs32(p_scy - ymid) - (p_sh >> 1) - 48;
            if (dy > 288) continue;
            int32_t base_idx = r * 29;
            for (int32_t c = 0; c < 29; ++c) {
                int32_t xs0 = g_orig_x + g_step_x * c;
                int32_t xs1 = xs0 + g_width_x;
                int32_t xmid = xs0 + half_wx;
                int32_t dx = p18_abs32(p_scx - xmid) - (p_sw >> 1) - half_wx;
                if (dx > max_dx) continue;
                int32_t mxy = (dx > dy) ? dx : dy;
                if (mxy < 0) continue;
                if (rank_base[base_idx + c] > 1u) continue;
                int32_t rd = dist_base[base_idx + c];
                if (rd == P18_INV_DIST) continue;
                if (side != 0) {
                    int32_t c0 = is_vert ? ys0 : xs0;
                    int32_t c1 = is_vert ? ys1 : xs1;
                    if (!p18_r14b_exterior(side, c0, c1, hl, hr)) continue;
                }
                int32_t metric = (dx > 0 ? dx : 0) + (dy > 0 ? dy : 0);
                if (ring_n < 16) {
                    int32_t ins = ring_n++;
                    while (ins > 0 && ring_dist[ins - 1] > metric) {
                        ring_dist[ins] = ring_dist[ins - 1];
                        ring_vals[ins] = ring_vals[ins - 1];
                        ins--;
                    }
                    ring_dist[ins] = metric;
                    ring_vals[ins] = rd;
                } else if (metric < ring_dist[15]) {
                    int32_t ins = 15;
                    while (ins > 0 && ring_dist[ins - 1] > metric) {
                        ring_dist[ins] = ring_dist[ins - 1];
                        ring_vals[ins] = ring_vals[ins - 1];
                        ins--;
                    }
                    ring_dist[ins] = metric;
                    ring_vals[ins] = rd;
                }
            }
        }
        if (out_ring16 && out_ring_n) {
            for (int32_t i = 0; i < ring_n; ++i) out_ring16[i] = ring_vals[i];
            *out_ring_n = ring_n;
        }
    }

    int32_t  vals[32];
    uint16_t cols[32];
    uint16_t rows[32];
    int32_t  n = 0;

    if (has_v4_geom) {
        /* Filter raw eye cells against R14b exterior silhouette half-ring (or interior 2/3 ring) */
        for (int32_t i = 0; i < raw_n; ++i) {
            int64_t d_sa = (int64_t)raw_vals[i] + (int64_t)sa_offset_fw;
            if (side != 0 && ring_n < 2 && d_head != P18_INV_DIST &&
                d_sa < (int64_t)d_head - 48LL * 256) {
                ps->spike_reject_cnt++;
                continue;
            }
            if (ring_n >= (side != 0 ? 2 : 4) && d_head != P18_INV_DIST &&
                p18_abs64(d_sa - (int64_t)d_head) > 38LL * 256) {
                int32_t support = 0;
                for (int32_t j = 0; j < ring_n; ++j) {
                    int64_t r_sa = (int64_t)ring_vals[j] + (int64_t)sa_offset_fw;
                    if (p18_abs64(r_sa - d_sa) <= 20LL * 256) support++;
                }
                int drop = (side != 0) ? (support >= 2 || 2 * support >= ring_n)
                                       : (3 * support >= 2 * ring_n);
                if (drop) {
                    ps->spike_reject_cnt++;
                    continue;
                }
            }
            vals[n] = raw_vals[i];
            cols[n] = raw_cols[i];
            rows[n] = raw_rows[i];
            n++;
        }
    } else {
        for (int32_t i = 0; i < raw_n; ++i) {
            vals[i] = raw_vals[i];
            cols[i] = raw_cols[i];
            rows[i] = raw_rows[i];
        }
        n = raw_n;
    }

    /* D_fix [gap]: clean startup INV_DIST & d_head-anchored strip_phase gap bridge */
    if (n == 0) {
        if (is_eye && ema_conf == 0) return P18_INV_DIST;
        if (is_eye && d_head != P18_INV_DIST &&
            (pred == P18_INV_DIST ||
             (int64_t)pred > (int64_t)d_head + 24LL * 256 ||
             (int64_t)pred < (int64_t)d_head - 24LL * 256)) {
            cell_out[0] = best_ov_c;
            cell_out[1] = best_ov_r;
            return p18_clamp_fw((int64_t)d_head + (int64_t)sa_offset_fw);
        }
        if (is_eye && pred != P18_INV_DIST && best_ov_area > 0) {
            cell_out[0] = best_ov_c;
            cell_out[1] = best_ov_r;
            return pred;
        }
        return P18_INV_DIST;
    }

    for (int32_t i = 1; i < n; ++i) {
        int32_t  kv = vals[i];
        uint16_t kc = cols[i];
        uint16_t kr = rows[i];
        int32_t  j  = i - 1;
        while (j >= 0 && vals[j] > kv) {
            vals[j + 1] = vals[j];
            cols[j + 1] = cols[j];
            rows[j + 1] = rows[j];
            j--;
        }
        vals[j + 1] = kv;
        cols[j + 1] = kc;
        rows[j + 1] = kr;
    }

    int32_t lo_idx = 0;
    if (behind_state == 2 && pred != P18_INV_DIST) {
        int64_t fg_cut = (int64_t)pred - 260LL * 256;
        if ((int64_t)vals[n - 1] >= fg_cut) {
            while (lo_idx < n - 1 && (int64_t)vals[lo_idx] < fg_cut) {
                lo_idx++;
            }
        }
    }

    if (has_v4_geom) {
        /* R14b ONE | WIDE one-sided 320 um cap (with r_ext < 2 +48 um wall protection on silhouette edge) */
        int64_t far_raw = (int64_t)vals[lo_idx] + 320LL * 256;
        if (d_head != P18_INV_DIST) {
            int64_t d_head_un_sa = (int64_t)d_head - (int64_t)sa_offset_fw;
            int64_t hcap = d_head_un_sa + ((side != 0 && ring_n < 2) ? (48LL * 256) : (320LL * 256));
            if (hcap < far_raw) far_raw = hcap;
        }
        if ((int64_t)vals[lo_idx] > far_raw) return P18_INV_DIST;
        int32_t hi_idx = n - 1;
        while (hi_idx > lo_idx && (int64_t)vals[hi_idx] > far_raw) hi_idx--;
        int32_t m = hi_idx - lo_idx + 1;
        int32_t pidx = lo_idx + (((m - 1) * 172 + 128) >> 8);
        if (pidx > hi_idx) pidx = hi_idx;
        int32_t d_plat = vals[pidx];
        if ((int64_t)d_plat - (int64_t)vals[lo_idx] > 320LL * 256) return P18_INV_DIST;
        ps->plateau_used_cnt++;
        int64_t sum = 0;
        int32_t cnt = 0;
        for (int32_t i = lo_idx; i <= hi_idx; ++i) {
            if (p18_abs64((int64_t)vals[i] - (int64_t)d_plat) <= 20LL * 256) {
                sum += vals[i];
                cnt++;
            }
        }
        int32_t chosen_d = (cnt > 0) ? (int32_t)(sum / cnt) : d_plat;
        cell_out[0] = cols[pidx];
        cell_out[1] = rows[pidx];
        return p18_clamp_fw((int64_t)chosen_d + (int64_t)sa_offset_fw);
    }

    /* Legacy 15-arg D_fix [cap, near] path (head_box_spx == NULL or !is_eye) */
    const int64_t bg_guard = 260LL * 256;
    int64_t bg_cap = (int64_t)vals[lo_idx] + 310LL * 256;
    if (is_eye && d_head != P18_INV_DIST &&
        (int64_t)d_head > (int64_t)vals[lo_idx] - 120LL * 256 &&
        (int64_t)d_head < (int64_t)vals[lo_idx] + 380LL * 256) {
        int64_t hcap = (int64_t)d_head + bg_guard;
        if (hcap < bg_cap && hcap >= (int64_t)vals[lo_idx]) bg_cap = hcap;
    }
    if (is_eye && d_head != P18_INV_DIST && (int64_t)vals[lo_idx] >= (int64_t)d_head - 28LL * 256) {
        int64_t tight = (int64_t)d_head + 42LL * 256;
        if (tight < bg_cap) bg_cap = tight;
        if ((int64_t)vals[lo_idx] > bg_cap) return P18_INV_DIST;
    }
    int32_t hi_idx = n - 1;
    while (hi_idx > lo_idx && (int64_t)vals[hi_idx] > bg_cap) {
        hi_idx--;
    }

    int32_t m = hi_idx - lo_idx + 1;
    if (!is_eye) {
        int32_t mid = lo_idx + (m >> 1);
        cell_out[0] = cols[mid];
        cell_out[1] = rows[mid];
        return p18_clamp_fw((int64_t)vals[mid] + (int64_t)(sa_offset_fw >> 1));
    }

    const int32_t q8    = 172;
    const int64_t s_min = 10LL * 256;
    const int64_t s_max = 240LL * 256;
    int32_t pidx = lo_idx + (((m - 1) * q8 + 128) >> 8);
    if (pidx > hi_idx) pidx = hi_idx;

    int32_t d_near   = vals[lo_idx];
    int32_t d_plat   = vals[pidx];
    int64_t spread   = (int64_t)d_plat - (int64_t)d_near;
    int32_t chosen_d = d_plat;
    int32_t chosen_i = pidx;

    if (m >= 2 && spread >= s_min && spread <= s_max) {
        ps->spike_reject_cnt++;
        int64_t a_en = p18_abs64((int64_t)d_near - (int64_t)d_head);
        int64_t a_ep = p18_abs64((int64_t)d_plat - (int64_t)d_head);
        if (d_head != P18_INV_DIST && (int64_t)d_near >= (int64_t)d_head - s_min &&
            a_ep > a_en + 12LL * 256) {
            d_plat   = d_near;
            chosen_i = lo_idx;
        } else {
            ps->plateau_used_cnt++;
        }
        int64_t sum = 0;
        int32_t cnt = 0;
        const int64_t band = 20LL * 256;
        for (int32_t i = lo_idx; i <= hi_idx; ++i) {
            if (p18_abs64((int64_t)vals[i] - (int64_t)d_plat) <= band) {
                sum += vals[i];
                cnt++;
            }
        }
        chosen_d = (cnt > 0) ? (int32_t)(sum / cnt) : d_plat;
    } else if (m >= 2 && spread < s_min) {
        int64_t sum = 0;
        for (int32_t i = lo_idx; i <= hi_idx; ++i) sum += vals[i];
        chosen_d = (int32_t)(sum / m);
    } else if (m >= 2 && spread > s_max) {
        ps->spike_reject_cnt++;
        if (d_head != P18_INV_DIST) {
            int64_t e_near = p18_abs64((int64_t)d_near - (int64_t)d_head);
            int64_t e_plat = p18_abs64((int64_t)d_plat - (int64_t)d_head);
            if (e_near + 40LL * 256 < e_plat) {
                chosen_d = d_near;
                chosen_i = lo_idx;
            }
        }
    }

    cell_out[0] = cols[chosen_i];
    cell_out[1] = rows[chosen_i];
    return p18_clamp_fw((int64_t)chosen_d + (int64_t)sa_offset_fw);
}

int32_t z8_pose18_pupil_eval_strip_host(
    int32_t         is_eye,
    const int16_t   part_box_spx[4],
    int32_t         strip_ph,
    int32_t         pred,
    int32_t         d_head,
    int32_t         behind_state,
    int32_t         sa_offset_fw,
    int32_t         ema_conf,
    const int32_t  *dist_base,
    const uint16_t *rank_base,
    int32_t         col_lo,
    int32_t         col_hi,
    int32_t         row_lo,
    int32_t         row_hi,
    uint16_t       *cell_out
) {
    return z8_pose18_pupil_eval_strip_v4_host(
        is_eye, 0u, part_box_spx, NULL, 0, strip_ph, pred, d_head,
        behind_state, sa_offset_fw, ema_conf, dist_base, rank_base,
        col_lo, col_hi, row_lo, row_hi, cell_out,
        NULL, NULL, NULL, NULL, NULL
    );
}

int32_t z8_pose18_pupil_strip_core_c(
    uintptr_t       part_ptr,
    const int32_t  *dist_base,
    const uint16_t *rank_base,
    int32_t         col_lo,
    int32_t         col_hi,
    int32_t         row_lo,
    int32_t         row_hi,
    uint16_t       *cell_out
) {
    uintptr_t g_va     = p18_stock_g_va();
    uintptr_t d0_va    = p18_stock_d0_va();
    uintptr_t ctx_slot = p18_stock_ctx_va();
    if (!p18_in_stock_dram(g_va) || !p18_in_stock_dram(d0_va)) return P18_INV_DIST;
    uintptr_t rec_ptr  = (uintptr_t)*(const volatile uint64_t *)(g_va + 0x2B0ULL);
    int32_t   pred     = *(const volatile int32_t *)(g_va + 0x230ULL);
    int32_t   d_head   = *(const volatile int32_t *)(d0_va + 0x00ULL);
    uintptr_t ctx_ptr  = p18_in_stock_dram(ctx_slot) ? (uintptr_t)*(const volatile uint64_t *)ctx_slot : 0u;
    int32_t   strip_ph = p18_in_stock_dram(ctx_ptr) ? *(const volatile int32_t *)(ctx_ptr + 0x64u) : 1;

    uint64_t off    = (uint64_t)part_ptr - (uint64_t)rec_ptr;
    int32_t  is_eye = (off >= 0x5CULL && off <= 0x80ULL) ? 1 : 0;

    int16_t box[4] = { 0, 0, 0, 0 };
    if (p18_in_stock_dram(part_ptr)) {
        box[0] = *(const volatile int16_t *)(part_ptr + 0u);
        box[1] = *(const volatile int16_t *)(part_ptr + 2u);
        box[2] = *(const volatile int16_t *)(part_ptr + 4u);
        box[3] = *(const volatile int16_t *)(part_ptr + 6u);
    }

    p18_pupil_state_t *ps = p18_pupil_ptr();
    ps->tick_strip_ph = strip_ph & 3;
    p18_eye_obs_slot_t *eslot = NULL;
    if (is_eye) {
        uint32_t eidx = (off >= 0x70ULL) ? 1u : 0u;
        eslot = &ps->tick_eye[eidx];
        eslot->valid = 1;
    }

    const int16_t *hbox = (is_eye && ps->tick_head_spx[2] > 0) ? ps->tick_head_spx : NULL;
    int32_t res = z8_pose18_pupil_eval_strip_v4_host(
        is_eye, ps->tick_rot_mode, box, hbox, 0,
        strip_ph, pred, d_head,
        ps->behind_state, ps->sa_offset_fw, ps->ema_conf,
        dist_base, rank_base, col_lo, col_hi, row_lo, row_hi, cell_out,
        eslot ? eslot->raw_cells  : NULL,
        eslot ? &eslot->raw_n     : NULL,
        eslot ? eslot->outer_ring : NULL,
        eslot ? &eslot->ring_n    : NULL,
        eslot ? &eslot->side      : NULL
    );

    if (off == 0x24ULL && res != P18_INV_DIST) {
        ps->tick_d_head_raw = res;
    }
    return res;
}

/* Pure-integer People-mode Face->Iris EMA step guard:
 *   - conf > 0: tight 160 um innovation gate around expected = d_head + step
 *   - conf == 0: widened 320 um acquisition gate (allows teaching +230 um iris behind eyeglass rims!) */
int z8_pose18_pupil_eval_ema_host(
    int32_t        *io_step_fw,
    int32_t        *io_conf,
    int32_t        *io_prev_head_w,
    int32_t         d_head,
    int32_t         d_eye1,
    int32_t         d_eye2,
    int32_t         picked_sel,
    uint16_t        head_w_spx,
    const uint32_t  cells_packed[3],
    const uint8_t   flags_b[3],
    int32_t        *io_w2,
    uint32_t       *out_w8,
    uint32_t       *out_w9,
    uint32_t       *out_w1
) {
    if (d_head == P18_INV_DIST) return 0;

    int32_t which = (picked_sel == 2) ? 2 : 1;
    int32_t d_eye = (which == 1) ? d_eye1 : d_eye2;
    if (d_eye == P18_INV_DIST) {
        which ^= 3;
        d_eye = (which == 1) ? d_eye1 : d_eye2;
    }

    int32_t conf   = *io_conf;
    int32_t prev_w = *io_prev_head_w;
    int32_t cur_w  = (int32_t)head_w_spx;
    *io_prev_head_w = cur_w;
    if (prev_w <= 0 || p18_abs64((int64_t)cur_w - (int64_t)prev_w) * 5 > (int64_t)prev_w) {
        conf = 0;
    }

    int64_t step       = (conf > 0) ? (int64_t)(*io_step_fw) : 0;
    int64_t expected64 = (int64_t)d_head + step;
    int32_t expected   = p18_clamp_fw(expected64);
    const int64_t lim_fw       = 160LL * 256;
    const int64_t loose_fw     = 320LL * 256;
    const int64_t teach_near   = 115LL * 256;
    const int64_t teach_behind = 260LL * 256;
    int64_t gate = (conf > 0) ? lim_fw : loose_fw;

    int32_t out_d;
    int32_t slot_i;
    if (d_eye == P18_INV_DIST) {
        if (conf < 4) {
            *io_step_fw = 0;
            conf        = 0;
            out_d       = d_head;
        } else {
            out_d       = expected;
        }
        slot_i = 0;
    } else if (p18_abs64((int64_t)d_eye - expected64) > gate) {
        out_d  = expected;
        slot_i = 0;
    } else {
        int64_t err      = p18_abs64((int64_t)d_eye - expected64);
        int64_t teach_fw = ((int64_t)d_eye >= (int64_t)d_head) ? teach_behind : teach_near;
        if (conf > 0 || err <= teach_fw) {
            int64_t raw_step = (int64_t)d_eye - (int64_t)d_head;
            step = (conf > 0) ? (step + ((raw_step - step) * 102) / 256) : raw_step;
            *io_step_fw = p18_clamp_fw(step);
            conf += 4;
            if (conf > 13) conf = 13;
        }
        out_d  = d_eye;
        slot_i = which;
    }

    conf = (conf > 1) ? (conf - 1) : 0;
    *io_conf = conf;
    *io_w2   = out_d;
    if (out_w8) *out_w8 = cells_packed[slot_i];
    if (out_w9) *out_w9 = (uint32_t)flags_b[slot_i];
    if (out_w1) *out_w1 = cells_packed[slot_i] >> 16u;
    return 1;
}

void z8_pose18_pupil_ema_hook_c(uint64_t *regs, uint32_t update_w10_eq) {
    if (!__atomic_load_n(p18_pupil_active_ptr(), __ATOMIC_ACQUIRE)) {
        return;
    }
    const volatile int32_t  *d0  = (const volatile int32_t *)(uintptr_t)P18_STOCK_D0_VA;
    uintptr_t                rec = (uintptr_t)*(const volatile uint64_t *)(uintptr_t)(P18_STOCK_D0_VA + 0x270ULL);
    if (!p18_in_stock_dram(rec)) return;

    p18_pupil_state_t *ps = p18_pupil_ptr();
    int32_t  d_head = d0[0];
    int32_t  d_eye1 = d0[1];
    int32_t  d_eye2 = d0[2];
    int32_t  sel    = *(const volatile int32_t *)(rec + 0x14u);
    uint16_t hw     = *(const volatile uint16_t *)(rec + 0x28u);
    ps->tick_d_head_raw = d_head;
    ps->tick_picked_sel = sel;

    const volatile uint32_t *cp = (const volatile uint32_t *)(uintptr_t)(P18_STOCK_D0_VA + 0x48ULL);
    const volatile uint8_t  *fl = (const volatile uint8_t  *)(uintptr_t)(P18_STOCK_D0_VA + 0x58ULL);
    uint32_t cells[3] = { cp[0], cp[1], cp[2] };
    uint8_t  flags[3] = { fl[0], fl[1], fl[2] };

    int32_t  w2 = (int32_t)(uint32_t)regs[2];
    uint32_t w8 = (uint32_t)regs[8], w9 = (uint32_t)regs[9], w1 = (uint32_t)regs[1];
    if (z8_pose18_pupil_eval_ema_host(
            &ps->ema_step_fw, &ps->ema_conf, &ps->prev_head_w,
            d_head, d_eye1, d_eye2, sel, hw, cells, flags, &w2, &w8, &w9, &w1)) {
        regs[2] = (uint64_t)(uint32_t)w2;
        regs[8] = (uint64_t)w8;
        regs[9] = (uint64_t)w9;
        regs[1] = (uint64_t)w1;
        if (update_w10_eq) {
            regs[10] = (w2 == P18_INV_DIST) ? 1ULL : 0ULL;
        }
    }
}

/* ============================================================================
 * Portrait-AF v4 Pure-Integer 3-Mode IMM Z-Axis Optical Controller (R14b)
 * ============================================================================ */

static int32_t p18_zs_plateau(const z8_pose18_zservo_input_t *a, z8_pose18_zservo_output_t *o) {
    int32_t v[32], n = 0, ring[16], r = 0;
    int32_t h       = a->head;
    int     wide    = (a->flags & Z8_P18_ZS_WIDE) != 0;
    int     one     = (a->flags & Z8_P18_ZS_ONE) != 0;
    int     spatial = (a->flags & Z8_P18_ZS_GEOMETRY) != 0;
    int     edge    = (a->flags & Z8_P18_ZS_SIDE) != 0;

    int32_t ring_n = a->ring_n;
    if (ring_n < 0) ring_n = 0;
    if (ring_n > 16) ring_n = 16;
    int32_t cell_n = a->n;
    if (cell_n < 0) cell_n = 0;
    if (cell_n > 32) cell_n = 32;

    if ((a->flags & Z8_P18_ZS_RING) && (!spatial || edge)) {
        for (int32_t i = 0; i < ring_n; ++i) {
            if (p18_zs_valid(a->outer[i])) {
                ring[r++] = p18_clip64((int64_t)a->outer[i] + (int64_t)a->sa, -P18_ZS_LIM, P18_ZS_LIM);
            }
        }
    }
    for (int32_t i = 0; i < cell_n; ++i) {
        if (p18_zs_valid(a->cell[i])) {
            int32_t d = p18_clip64((int64_t)a->cell[i] + (int64_t)a->sa, -P18_ZS_LIM, P18_ZS_LIM);
            if (spatial && r < 2 && p18_zs_valid(h) && (a->flags & Z8_P18_ZS_NEAR_GUARD) &&
                (int64_t)d < (int64_t)h - 48LL * P18_ZS_U) {
                continue;
            }
            if (r >= (spatial ? 2 : 4) && p18_zs_valid(h) &&
                p18_abs64((int64_t)d - (int64_t)h) > 38LL * P18_ZS_U) {
                int32_t support = 0;
                for (int32_t j = 0; j < r; ++j) {
                    if (p18_abs64((int64_t)ring[j] - (int64_t)d) <= 20LL * P18_ZS_U) support++;
                }
                if (spatial ? (support >= 2 || 2 * support >= r) : (3 * support >= 2 * r)) {
                    o->ring_drop++;
                    continue;
                }
            }
            v[n++] = d;
        }
    }
    if (!n) return P18_INV_DIST;
    p18_sort_i32(v, n);

    int64_t far = (int64_t)v[0] + (int64_t)(wide ? 320 : 310) * P18_ZS_U;
    if (p18_zs_valid(h)) {
        int64_t cap = (int64_t)h + (int64_t)(wide ? 320 : 260) * P18_ZS_U;
        if (spatial && edge && r < 2) cap = (int64_t)h + 48LL * P18_ZS_U;
        if (!one && (int64_t)v[0] >= (int64_t)h - 28LL * P18_ZS_U) {
            cap = (int64_t)h + 42LL * P18_ZS_U;
        }
        if (cap < far) far = cap;
    }
    while (n > 0 && (int64_t)v[n - 1] > far) n--;
    if (!n) return P18_INV_DIST;

    int32_t d      = v[((n - 1) * 172 + 128) / 256];
    int64_t spread = (int64_t)d - (int64_t)v[0];
    if (spread > (int64_t)(wide ? 320 : 240) * P18_ZS_U) return P18_INV_DIST;
    if (!one && spread >= 10LL * P18_ZS_U && p18_zs_valid(h) &&
        (int64_t)v[0] >= (int64_t)h - 10LL * P18_ZS_U &&
        p18_abs64((int64_t)d - (int64_t)h) > p18_abs64((int64_t)v[0] - (int64_t)h) + 12LL * P18_ZS_U) {
        d = v[0];
        o->near_drop = 1;
    }
    int64_t sum = 0;
    int32_t count = 0;
    for (int32_t i = 0; i < n; ++i) {
        if (p18_abs64((int64_t)v[i] - (int64_t)d) <= 20LL * P18_ZS_U) {
            sum += v[i];
            count++;
        }
    }
    return count > 0 ? (int32_t)(sum / count) : d;
}

static void p18_zs_advance(z8_pose18_zservo_state_t *s, int32_t y, int32_t sd) {
    int32_t R = p18_zs_sq(sd);
    if (!s->ready) {
        if (y == P18_INV_DIST) return;
        for (int32_t i = 0; i < 3; ++i) {
            s->m[i] = (z8_pose18_zservo_mode_t){
                y, 0, R, 0, (i ? 400 : 4) * P18_ZS_U, i ? 1365 : 1366
            };
        }
        s->ready = 1;
        s->x     = y;
        s->v     = 0;
        return;
    }
    static const int32_t t[3][3] = { { 248, 6, 2 }, { 4, 248, 4 }, { 3, 13, 240 } };
    static const int32_t q[3]    = { 384, 7 * P18_ZS_U, 49 * P18_ZS_U };
    z8_pose18_zservo_mode_t next[3];
    int64_t mass[3], total = 0;

    for (int32_t j = 0; j < 3; ++j) {
        int64_t w[3], z = 0, X = 0, V = 0, A = 0, B = 0, C = 0;
        for (int32_t i = 0; i < 3; ++i) {
            w[i] = (int64_t)s->m[i].p * t[i][j];
            z   += w[i];
            X   += w[i] * s->m[i].x;
            V   += w[i] * s->m[i].v;
        }
        int32_t x = (int32_t)(X / z);
        int32_t v = (int32_t)(V / z);
        for (int32_t i = 0; i < 3; ++i) {
            z8_pose18_zservo_mode_t m = s->m[i];
            int32_t dx = p18_clip64((int64_t)m.x - (int64_t)x, -512 * P18_ZS_U, 512 * P18_ZS_U);
            int32_t dv = m.v - v;
            A += w[i] * (m.xx + p18_zs_sq(dx));
            B += w[i] * (m.xv + ((int64_t)dx * dv) / P18_ZS_U);
            C += w[i] * (m.vv + p18_zs_sq(dv));
        }
        int32_t xx = (int32_t)(A / z);
        int32_t xv = (int32_t)(B / z);
        int32_t vv = (int32_t)(C / z);
        if (j == 0) {
            v  /= 2;
            xv /= 2;
            vv /= 4;
        }
        x  = p18_clip64((int64_t)x + (int64_t)v, -P18_ZS_LIM, P18_ZS_LIM);
        xx = p18_clip64((int64_t)xx + 2 * (int64_t)xv + vv + q[j] / 3, 1, 8192 * P18_ZS_U);
        xv += vv + q[j] / 2;
        vv = p18_clip64((int64_t)vv + q[j], 1, 4096 * P18_ZS_U);
        int32_t bound = p18_zs_root(xx) * p18_zs_root(vv);
        xv = p18_clip64(xv, -bound, bound);
        mass[j] = z;

        if (y != P18_INV_DIST) {
            int32_t e = p18_clip64((int64_t)y - (int64_t)x, -32768 * P18_ZS_U, 32768 * P18_ZS_U);
            int32_t S = xx + R;
            int32_t u = p18_clip64(((int64_t)e * (int64_t)e) / S, 0, 64 * P18_ZS_U);
            int32_t l = (int32_t)((INT64_C(1) << 43) /
                        ((int64_t)(4 * P18_ZS_U + u) * (4 * P18_ZS_U + u) * (1 + p18_zs_root(S))));
            mass[j] *= (int64_t)l + 1;
            x  = p18_clip64((int64_t)x + ((int64_t)xx * e) / S, -P18_ZS_LIM, P18_ZS_LIM);
            v  = p18_clip64((int64_t)v + ((int64_t)xv * e) / S, -52 * P18_ZS_U, 52 * P18_ZS_U);
            vv = p18_clip64((int64_t)vv - ((int64_t)xv * xv) / S, 1, 4096 * P18_ZS_U);
            xv = (int32_t)(((int64_t)xv * R) / S);
            xx = p18_clip64(((int64_t)xx * R) / S, 1, 8192 * P18_ZS_U);
        }
        next[j] = (z8_pose18_zservo_mode_t){ x, v, xx, xv, vv, 0 };
        total  += mass[j];
    }

    int64_t x_sum = 0, v_sum = 0;
    int32_t p_acc = 0;
    for (int32_t j = 0; j < 3; ++j) {
        z8_pose18_zservo_mode_t m = next[j];
        m.p = (j < 2) ? (1 + (int32_t)((4093 * mass[j]) / total)) : (4096 - p_acc);
        p_acc += m.p;
        s->m[j] = m;
        x_sum  += (int64_t)m.p * m.x;
        v_sum  += (int64_t)m.p * m.v;
    }
    s->x = (int32_t)(x_sum / 4096);
    s->v = (int32_t)(v_sum / 4096);
}

static int32_t p18_zs_drive(const z8_pose18_zservo_input_t *a, int32_t goal) {
    int32_t delta = p18_clip64((int64_t)goal - (int64_t)a->lens, -a->slew, a->slew);
    return p18_clip64((int64_t)a->lens + (int64_t)delta, a->lo, a->hi);
}

static int p18_zs_sweep(
    z8_pose18_zservo_state_t       *s,
    const z8_pose18_zservo_input_t *a,
    z8_pose18_zservo_output_t      *o,
    int32_t                         y
) {
    int32_t f    = a->lens;
    int32_t step = p18_clip64(a->slew, 1, 480 * P18_ZS_U);
    int32_t cmd  = f;

    if (!s->scan) {
        s->origin  = f;
        s->best_at = f;
        s->best    = a->sharp;
        s->dir     = 1;
        s->turns   = 0;
        int32_t threshold = (a->flags >> Z8_P18_ZS_SNR_SHIFT) & 63;
        s->scan = ((a->flags & Z8_P18_ZS_BRACKET) &&
                   (!threshold || (a->sharp_sd > 0 && (int64_t)a->sharp > (int64_t)threshold * a->sharp_sd)))
                  ? 1 : 3;
    }
    if (a->sharp > s->best) {
        s->best    = a->sharp;
        s->best_at = f;
    }
    if (y == P18_INV_DIST) s->have_claim = 0;
    if (y != P18_INV_DIST) {
        if (s->have_claim && p18_abs64((int64_t)s->claim - (int64_t)y) <= 48LL * P18_ZS_U) {
            s->scan       = 0;
            s->have_claim = 0;
            return 0;
        }
        s->claim      = y;
        s->have_claim = 1;
        cmd           = f;
    } else if (s->scan == 1) {
        cmd     = p18_clip64((int64_t)s->origin - step / 2, a->lo, a->hi);
        s->scan = 2;
    } else if (s->scan == 2) {
        s->left = a->sharp;
        cmd     = p18_clip64((int64_t)s->origin + step / 2, a->lo, a->hi);
        s->scan = 4;
    } else {
        if (s->scan == 4) {
            s->dir = (a->sharp < s->left) ? -1 : 1;
            if (p18_abs64((int64_t)s->left - (int64_t)a->sharp) <= 2 * (int64_t)a->sharp_sd) {
                s->dir = 1;
            }
            s->scan = 3;
        }
        if ((s->dir > 0 && f == a->hi) || (s->dir < 0 && f == a->lo)) {
            s->dir = -s->dir;
            s->turns++;
        }
        cmd = (s->turns >= 2) ? s->best_at : p18_clip64((int64_t)f + (int64_t)s->dir * step, a->lo, a->hi);
    }
    o->command = p18_zs_drive(a, cmd);
    o->source  = 6;
    o->scan    = s->scan;
    o->dir     = s->dir;
    return 1;
}

int z8_pose18_zservo_tick(
    z8_pose18_zservo_state_t       *s,
    const z8_pose18_zservo_input_t *a,
    z8_pose18_zservo_output_t      *o
) {
    if (!s || !a || !o || !p18_zs_valid(a->lo) || !p18_zs_valid(a->hi) ||
        a->lens < a->lo || a->lens > a->hi ||
        a->phase < 0 || a->phase > 2 || a->n < -1 || a->n > 32 ||
        a->ring_n < 0 || a->ring_n > 16 ||
        a->f100 < 90 || a->f100 > 6400 || a->mag4096 < 0 || a->mag4096 > 8192 ||
        a->noise < P18_ZS_U || a->noise > 32 * P18_ZS_U ||
        a->sa < 0 || a->sa > 64 * P18_ZS_U ||
        a->slew < 1 || a->slew > 8000 * P18_ZS_U ||
        a->sharp < 0 || a->sharp > 1000000 || a->sharp_sd < 0 || a->sharp_sd > 1000000) {
        return 0;
    }
    p18_zero_words(o, sizeof(*o));
    o->command = a->lens;
    if (!a->id) return 0;
    if (s->id == a->id && a->frame == s->frame) return 0;
    if ((s->ready || s->scan) && s->id == a->id && a->frame - s->frame >= UINT32_C(0x80000000)) return 0;
    if (a->id != s->id || a->frame - s->frame != 1u) {
        p18_zero_words(s, sizeof(*s));
        s->id = a->id;
        for (int32_t i = 0; i < 3; ++i) s->strip[i].d = P18_INV_DIST;
    }
    s->frame = a->frame;

    int32_t tol = (int32_t)((INT64_C(8702) * a->f100 * (4096 + a->mag4096) * P18_ZS_U) / INT64_C(409600000));
    o->tol = tol;

    int32_t h     = p18_zs_valid(a->head) ? a->head : P18_INV_DIST;
    int     blink = (a->blink != 0) && ((a->flags & Z8_P18_ZS_COVER) != 0);

    int32_t rescue = 0, speed = 0;
    if (blink || h == P18_INV_DIST || a->search) {
        s->head_n = 0;
    } else {
        if ((a->flags & Z8_P18_ZS_RESTART) && s->head_n == 2 && s->ready && s->skip > 0) {
            int64_t prev = (int64_t)s->head1 - (int64_t)s->head2;
            int64_t cur  = (int64_t)h - (int64_t)s->head1;
            int64_t spd  = (prev + cur) / 2;
            if (p18_abs64(spd) >= 24LL * P18_ZS_U &&
                p18_abs64(spd) <= 80LL * P18_ZS_U &&
                p18_abs64(prev - cur) <= 16LL * P18_ZS_U) {
                speed  = (int32_t)spd;
                rescue = 1;
            }
        }
        s->head2 = s->head1;
        s->head1 = h;
        if (s->head_n < 2) s->head_n++;
    }

    int32_t eye  = blink ? P18_INV_DIST : p18_zs_plateau(a, o);
    int32_t sd   = a->noise;
    int32_t src  = 1;
    int32_t pred = p18_clip64((int64_t)s->x + (int64_t)s->v, -P18_ZS_LIM, P18_ZS_LIM);
    int32_t gate = p18_clip64(6 * (int64_t)sd + 2 * p18_abs64(s->v), 24 * P18_ZS_U, 144 * P18_ZS_U);

    if (a->flags & Z8_P18_ZS_STOCK) {
        eye = (a->n > 0 && p18_zs_valid(a->base)) ? a->base : P18_INV_DIST;
    }
    o->raw = eye;

    if (s->skip > 6 && !blink && a->search) {
        s->ready = 0;
        s->conf  = 0;
        s->skip  = 0;
        s->doubt = 0;
        s->v     = 0;
    }
    if (!s->ready && a->search && !blink && (s->scan || (eye == P18_INV_DIST && h == P18_INV_DIST))) {
        if (p18_zs_sweep(s, a, o, eye)) return 1;
    } else if (s->scan) {
        s->scan       = 0;
        s->have_claim = 0;
    }

    if (blink && s->ready && h != P18_INV_DIST && (int64_t)h < (int64_t)pred - gate) {
        h = P18_INV_DIST;
    }
    if (eye != P18_INV_DIST && h != P18_INV_DIST && !blink && (a->flags & Z8_P18_ZS_STEP)) {
        int64_t raw = (int64_t)eye - (int64_t)h;
        if (p18_abs64(raw) <= 320LL * P18_ZS_U &&
            (!s->conf || p18_abs64(raw - s->step) <= 80LL * P18_ZS_U) &&
            (!s->ready || p18_abs64((int64_t)eye - (int64_t)pred) <= gate)) {
            s->step = s->conf ? (int32_t)(s->step + ((raw - s->step) * 102) / 256) : (int32_t)raw;
            s->conf = p18_clip64((int64_t)s->conf + 4, 0, 13);
        }
    }

    int32_t corrected = (h == P18_INV_DIST) ? P18_INV_DIST
                      : p18_clip64((int64_t)h + (s->conf >= 4 ? (int64_t)s->step : 0), -P18_ZS_LIM, P18_ZS_LIM);
    if ((!blink || s->skip >= 6) && s->conf > 0) s->conf--;

    int32_t y = eye;
    if (eye != P18_INV_DIST && h != P18_INV_DIST && (a->flags & Z8_P18_ZS_BLEND) &&
        p18_abs64((int64_t)eye - (int64_t)h) < 14LL * P18_ZS_U) {
        y = (int32_t)((3 * (int64_t)eye + (int64_t)h) / 4);
    }
    if (eye == P18_INV_DIST) {
        y   = corrected;
        src = 2;
        if ((a->flags & Z8_P18_ZS_STOCK) && a->n < 0 && p18_zs_valid(a->base)) y = a->base;
        if (blink && s->ready && (y == P18_INV_DIST || p18_abs64((int64_t)y - (int64_t)pred) > gate)) {
            y   = P18_INV_DIST;
            src = 0;
        }
    }

    if ((a->flags & Z8_P18_ZS_POOL) && !blink) {
        int64_t sum = 0;
        int32_t pn  = 0;
        for (int32_t i = 0; i < 3; ++i) {
            z8_pose18_zservo_strip_t m = s->strip[i];
            uint32_t age = a->frame - m.frame;
            if (m.d == P18_INV_DIST || age > 2u || age == 0u || i == a->phase) continue;
            int32_t p = p18_clip64((int64_t)m.d + (int64_t)(int32_t)age * s->v, -P18_ZS_LIM, P18_ZS_LIM);
            if (p18_abs64((int64_t)p - (int64_t)pred) <= gate) {
                sum += p;
                pn++;
            }
        }
        o->pool_n = pn;
        if (pn > 0 && y != P18_INV_DIST && p18_abs64((int64_t)y - (sum / pn)) <= gate) {
            int32_t wt = (eye != P18_INV_DIST) ? 6 : 4;
            if ((a->flags & Z8_P18_ZS_FRESH) && eye != P18_INV_DIST && s->m[0].p < 1536) {
                o->pool_n = 0;
            } else {
                y = (int32_t)(((int64_t)wt * y + sum) / (wt + pn));
            }
        } else if (pn > 0 && eye == P18_INV_DIST && !blink) {
            y   = P18_INV_DIST;
            src = 0;
        }
        if (eye != P18_INV_DIST && (!s->ready || p18_abs64((int64_t)eye - (int64_t)pred) <= gate)) {
            s->strip[a->phase] = (z8_pose18_zservo_strip_t){ eye, a->frame };
        }
    }

    if (eye == P18_INV_DIST) sd = (sd * 9) / 8;

    rescue = rescue && eye != P18_INV_DIST &&
             p18_abs64((int64_t)eye - (int64_t)h) <= 16LL * P18_ZS_U &&
             p18_abs64((int64_t)h - (int64_t)pred) > gate &&
             (((int64_t)h > (int64_t)pred) == (speed > 0)) &&
             p18_abs64((int64_t)h - (int64_t)pred) <= (int64_t)(s->skip + 1) * 88 * P18_ZS_U;
    if (rescue) {
        y        = eye;
        s->ready = 0;
        s->doubt = 0;
        s->conf  = 0;
        s->step  = 0;
        for (int32_t i = 0; i < 3; ++i) s->strip[i].d = P18_INV_DIST;
    }

    if (y != P18_INV_DIST && s->ready && p18_abs64((int64_t)y - (int64_t)pred) > (int64_t)gate + 12 * P18_ZS_U) {
        if (!blink && s->doubt && p18_abs64((int64_t)y - (int64_t)s->other) < gate) {
            s->ready = 0;
            s->doubt = 0;
            s->conf  = 0;
            for (int32_t i = 0; i < 3; ++i) s->strip[i].d = P18_INV_DIST;
        } else {
            s->doubt = 1;
            s->other = y;
            y        = P18_INV_DIST;
            src      = 4;
        }
    } else {
        s->doubt = 0;
    }

    if (y != P18_INV_DIST) {
        sd      = p18_clip64(sd, P18_ZS_U, 48 * P18_ZS_U);
        s->skip = 0;
    } else {
        src     = s->doubt ? 4 : 0;
        s->skip = p18_clip64((int64_t)s->skip + 1, 0, 30);
    }

    p18_zs_advance(s, y, sd);
    o->source = src;
    o->used   = y;
    o->conf   = s->conf;
    o->step   = s->step;
    if (!s->ready) return 1;

    int32_t calm = s->m[0].p;
    if (rescue) {
        s->v = p18_clip64(speed, -52 * P18_ZS_U, 52 * P18_ZS_U);
        for (int32_t i = 0; i < 3; ++i) s->m[i].v = s->v;
        src       = 7;
        o->source = src;
    }
    int32_t cap  = (a->flags >> Z8_P18_ZS_GAIN_SHIFT) & 511;
    int32_t gain = ((cap ? cap : 240) * p18_clip64(4096 - calm, 0, 1024)) / 1024;
    int32_t goal = p18_clip64((int64_t)s->x + ((int64_t)gain * s->v) / 256, -P18_ZS_LIM, P18_ZS_LIM);
    o->x    = s->x;
    o->v    = s->v;
    o->calm = calm;
    if (s->skip <= 6) o->command = p18_zs_drive(a, goal);

    int32_t independent = (eye == P18_INV_DIST) ? corrected : eye;
    o->green = (!rescue && !a->blink && !s->scan && y != P18_INV_DIST && p18_zs_valid(independent) &&
                100 * p18_abs64((int64_t)s->x - (int64_t)a->lens) <= 85 * (int64_t)tol &&
                p18_abs64((int64_t)independent - (int64_t)a->lens) <= (int64_t)tol &&
                p18_abs64((int64_t)s->x + (int64_t)s->v - (int64_t)o->command) <= (int64_t)tol) ? 1 : 0;
    o->iris_green = (o->green && o->source == 1 && a->n > 0) ? 1 : 0;
    return 1;
}

/* ============================================================================
 * Live Firmware Bridge for z8_bird_lens (0x40E11440) & z8_bird_lens_place (0x40E0F8F4)
 * ============================================================================ */

int z8_pose18_zservo_lens_place(int32_t v, int32_t *out_placed) {
    p18_pupil_state_t *ps = p18_pupil_ptr();
    if (!out_placed || !__atomic_load_n(&ps->leads, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    int64_t adj = (int64_t)v - (int64_t)ps->goal_steps * 256 +
                  (int64_t)ps->exact_steps_q8 + 128;
    *out_placed = (int32_t)(adj >> 8);
    return 1;
}

int z8_pose18_zservo_lens_leads(void) {
    p18_pupil_state_t *ps = p18_pupil_ptr();
    return __atomic_load_n(&ps->leads, __ATOMIC_ACQUIRE) != 0u;
}

#ifndef Z8_POSE18_HOST_TEST
static inline int32_t p18_um_of_q8(int32_t per_mm, int32_t steps) {
    return p18_clip64(((int64_t)steps * INT64_C(65536000)) / (int64_t)per_mm, -P18_ZS_LIM, P18_ZS_LIM);
}

static int64_t p18_steps_of_q8(uintptr_t camera, int32_t per_mm, int32_t um_q8) {
    int32_t mm = um_q8 / 256000;
    int32_t poly_out = 0;
    if (mm != 0 &&
        (int)P18_STOCK_CALL(P18_ROM_LENS_STEPS_OF, camera + P18_CAM_FACTORS_OFF,
                            (uint32_t)mm, (uintptr_t)&poly_out, 0, 0, 0, 0, 0) == 1) {
        return ((int64_t)poly_out * (int64_t)um_q8) / ((int64_t)mm * 1000);
    }
    return ((int64_t)um_q8 * (int64_t)per_mm) / INT64_C(256000);
}
#endif

int z8_pose18_zservo_lens_hook(
    uintptr_t in,
    uintptr_t out,
    uintptr_t c,
    uintptr_t d,
    uintptr_t e,
    uintptr_t f,
    uintptr_t g,
    uintptr_t h,
    uint64_t *out_ret
) {
#ifdef Z8_POSE18_HOST_TEST
    (void)in; (void)out; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)out_ret;
    return 0;
#else
    if (!out_ret || z8_system_state() != Z8_SYSTEM_READY) return 0;
    p18_pupil_state_t *ps = p18_pupil_ptr();
    uint32_t armed = __atomic_exchange_n(&ps->zservo_tick_armed, 0u, __ATOMIC_ACQ_REL);
    if (!armed ||
        !__atomic_load_n(p18_pupil_gate_ptr(), __ATOMIC_ACQUIRE) ||
        !__atomic_load_n(p18_pupil_active_ptr(), __ATOMIC_ACQUIRE)) {
        return 0;
    }

    uintptr_t af_in = (uintptr_t)*(const volatile uint64_t *)(uintptr_t)P18_STOCK_CTX_VA;
    if (p18_in_stock_dram(af_in)) {
        uint32_t focus_mode = *(const volatile uint32_t *)(af_in + 0x10u);
        uint32_t subj_mode  = *(const volatile uint32_t *)(af_in + 0x148u);
        if ((subj_mode != 1u && subj_mode != 2u) || focus_mode < 2u) {
            return 0;
        }
    }

    if (!p18_in_stock_dram(in) || !p18_in_stock_dram(out)) return 0;
    uintptr_t camera = (uintptr_t)*(const volatile uint64_t *)(in + 0u);
    uintptr_t me     = (uintptr_t)*(const volatile uint64_t *)(in + 8u);
    if (!p18_in_stock_dram(camera) || !p18_in_stock_dram(me)) return 0;

    int32_t per_mm = *(const volatile int32_t *)(camera + P18_CAM_PER_MM_OFF);
    int32_t low    = *(const volatile int32_t *)(camera + P18_CAM_LOWEST_OFF);
    int32_t high   = *(const volatile int32_t *)(camera + P18_CAM_HIGHEST_OFF);
    if (per_mm < 1000 || low <= -900000000 || low >= high || high >= 900000000) return 0;

    /* Honor physical & menu focus limiters (bird_lens.c:limits_of) */
    uintptr_t set = camera + P18_CAM_SET_OFF;
    int32_t menu_lim = (int32_t)*(const volatile uint8_t *)(set + 0x128u);
    if (*(const volatile int32_t *)(set + 0x2Cu) == 1 &&
        (menu_lim != 0 || *(const volatile int16_t *)(camera + P18_CAM_SWITCH_OFF) != 0)) {
        int32_t lim_far = P18_INV_DIST, lim_near = P18_INV_DIST;
        if (*(const volatile int32_t *)(camera + P18_CAM_SWITCHED_OFF) == 1) {
            lim_far  = *(const volatile int32_t *)(camera + P18_CAM_LIM_FAR_OFF);
            lim_near = *(const volatile int32_t *)(camera + P18_CAM_LIM_NEAR_OFF);
        } else if (menu_lim != 0) {
            if (*(const volatile uint8_t *)(set + 0x135u)) lim_far  = *(const volatile int32_t *)(set + 0x130u);
            if (*(const volatile uint8_t *)(set + 0x134u)) lim_near = *(const volatile int32_t *)(set + 0x12Cu);
        }
        if (lim_far  != P18_INV_DIST && lim_far  > low)  low  = lim_far;
        if (lim_near != P18_INV_DIST && lim_near < high) high = lim_near;
        if (low >= high) return 0;
    }

    int32_t steps    = *(const volatile int32_t *)(me + 0x20u);
    int32_t ms       = *(const volatile int32_t *)(me + 0x24u);
    int32_t focal_q8 = *(const volatile int32_t *)(camera + P18_CAM_FOCAL_OFF);
    int32_t range    = *(const volatile int32_t *)(camera + P18_CAM_HIGHEST_OFF) -
                       *(const volatile int32_t *)(camera + P18_CAM_LOWEST_OFF);
    int zoomed = (!ps->lens_inited || focal_q8 != ps->lens_focal_q8 ||
                  (int64_t)p18_abs32(range - ps->lens_range) * 200 > (int64_t)ps->lens_range);
    if (zoomed) {
        ps->lens_um_q8    = -p18_um_of_q8(per_mm, steps);
        ps->lens_focal_q8 = focal_q8;
        ps->lens_range    = range;
        ps->lens_inited   = 1;
        ps->zservo.ready  = 0;
    } else {
        ps->lens_um_q8 = p18_clip64(
            (int64_t)ps->lens_um_q8 - (int64_t)p18_um_of_q8(per_mm, steps - ps->lens_steps),
            -P18_ZS_LIM, P18_ZS_LIM);
    }
    ps->lens_steps = steps;
    int32_t n_lens = ps->lens_um_q8;
    int32_t lo_q8  = p18_clip64((int64_t)n_lens - (int64_t)p18_um_of_q8(per_mm, high - steps), -P18_ZS_LIM, n_lens);
    int32_t hi_q8  = p18_clip64((int64_t)n_lens - (int64_t)p18_um_of_q8(per_mm, low  - steps), n_lens, P18_ZS_LIM);
    if (lo_q8 >= hi_q8) return 0;

    uint32_t gap_ms = (uint32_t)(ms - ps->last_me_ms);
    if (ps->seq_30hz != 0u && gap_ms == 0u) return 0;
    if (ps->seq_30hz == 0u || gap_ms > 200u) {
        ps->seq_30hz     = 1u;
        ps->zservo.ready = 0;
        ps->zservo.id    = 0;
        ps->zservo.frame = 0u;
    } else {
        ps->seq_30hz++;
    }
    ps->last_me_ms = ms;

    uintptr_t tbl = (uintptr_t)P18_STOCK_CALL(P18_ROM_LENS_TABLE, 0, 0, 0, 0, 0, 0, 0, 0);
    int32_t shift = p18_in_stock_dram(tbl)
                  ? (((int32_t)*(const volatile int16_t *)(tbl + 0x20u) * *(const volatile int32_t *)(me + 0x10u)) / 256)
                  : 0;
    int32_t zero_trim = p18_clip64((int64_t)n_lens + (int64_t)shift +
                                   (int64_t)*(const volatile int32_t *)(camera + P18_CAM_TRIM_OFF),
                                   -P18_ZS_LIM, P18_ZS_LIM);

    uint32_t which = (ps->tick_picked_sel == 2) ? 1u : 0u;
    const p18_eye_obs_slot_t *es = &ps->tick_eye[which];
    if ((!es->valid || es->raw_n == 0) && ps->tick_eye[which ^ 1u].valid &&
        ps->tick_eye[which ^ 1u].raw_n > 0) {
        which ^= 1u;
        es = &ps->tick_eye[which];
    }

    uint16_t fnum_q8 = *(const volatile uint16_t *)(camera + P18_CAM_FNUM_OFF);
    int32_t  f100    = p18_clip64(((int64_t)fnum_q8 * 100 + 128) >> 8, 95, 6400);
    int32_t  ext_q8  = p18_um_of_q8(per_mm, p18_p_max(steps - *(const volatile int32_t *)(camera + P18_CAM_LOWEST_OFF), 0));
    int32_t  mag4096 = (focal_q8 > 256)
                     ? p18_clip64(((int64_t)ext_q8 * 4096) / (INT64_C(1000) * focal_q8), 0, 4096)
                     : 0;

    z8_pose18_zservo_input_t a;
    p18_zero_words(&a, sizeof(a));
    a.flags   = Z8_P18_ZS_DEFAULT_FLAGS |
                ((es->valid && es->side != 0) ? (Z8_P18_ZS_GEOMETRY | Z8_P18_ZS_SIDE | Z8_P18_ZS_NEAR_GUARD) : 0);
    a.id      = ((ps->tick_subj_id & 0xFFFF) << 1) | 1;
    a.frame   = ps->seq_30hz;
    a.phase   = p18_clip64(ps->tick_strip_ph, 0, 2);
    a.lens    = n_lens;
    a.lo      = lo_q8;
    a.hi      = hi_q8;
    a.slew    = 1400 * P18_ZS_U;
    a.f100    = f100;
    a.mag4096 = mag4096;
    a.noise   = (f100 >= 400) ? (6 * P18_ZS_U) : (4 * P18_ZS_U);
    a.sa      = p18_clip64(ps->sa_offset_fw, 0, 64 * P18_ZS_U);
    a.head    = (ps->tick_d_head_raw != P18_INV_DIST)
              ? p18_clip64((int64_t)ps->tick_d_head_raw - (ps->sa_offset_fw >> 1) + zero_trim,
                           -P18_ZS_LIM, P18_ZS_LIM)
              : P18_INV_DIST;
    a.base    = P18_INV_DIST;
    a.blink   = (ps->ema_conf >= 4 && !ps->tick_has_eye_box && a.head != P18_INV_DIST) ? 1 : 0;

    if (es->valid && es->raw_n > 0) {
        a.n = p18_clip64(es->raw_n, 0, 32);
        for (int32_t i = 0; i < a.n; ++i) {
            a.cell[i] = p18_clip64((int64_t)es->raw_cells[i] + zero_trim, -P18_ZS_LIM, P18_ZS_LIM);
        }
        a.ring_n = p18_clip64(es->ring_n, 0, 16);
        for (int32_t i = 0; i < a.ring_n; ++i) {
            a.outer[i] = p18_clip64((int64_t)es->outer_ring[i] + zero_trim, -P18_ZS_LIM, P18_ZS_LIM);
        }
    }

    z8_pose18_zservo_output_t o;
    if (!z8_pose18_zservo_tick(&ps->zservo, &a, &o) || !ps->zservo.ready) {
        return 0;
    }

    uintptr_t state = (uintptr_t)(P18_LENS_STATES_VA + (uint64_t)(*(const volatile uint8_t *)(in + 0x18u)) * 0x19F0ULL);
    if (!p18_in_stock_dram(state)) return 0;
    int shifts = (*(const volatile uint8_t *)(in + 0x20u) == 1u);

    int32_t off_q8       = p18_clip64((int64_t)o.command - (int64_t)n_lens, -32768 * P18_ZS_U, 32768 * P18_ZS_U);
    int32_t step_half_q8 = p18_p_max(p18_abs32(p18_um_of_q8(per_mm, 1)) >> 1, 64);
    int32_t still_q8     = p18_p_max(o.tol / 5, step_half_q8);
    int     stands       = (o.green && p18_abs32(off_q8) <= still_q8 && p18_abs32(o.v) <= still_q8);

    int64_t way_q8      = -p18_steps_of_q8(camera, per_mm, off_q8);
    int32_t goal_steps  = p18_clip64((int64_t)steps + ((way_q8 >= 0) ? ((way_q8 + 128) >> 8) : -((-way_q8 + 128) >> 8)),
                                     low, high);
    int32_t exact_q8    = p18_clip64((int64_t)steps * 256 + way_q8, (int64_t)low * 256, (int64_t)high * 256);
    int32_t vel_q8_ms   = (o.v * 30) / 1000;
    int64_t spd_step_q8 = -p18_steps_of_q8(camera, per_mm, vel_q8_ms * 256);
    int32_t spd_steps   = (int32_t)(spd_step_q8 >> 8);

    ps->goal_steps     = goal_steps;
    ps->exact_steps_q8 = exact_q8;
    ps->last_cmd_q8    = o.command;
    ps->last_green     = o.green;

    uint64_t r;
    if (stands) {
        *(volatile int32_t *)(in + 0x2Cu) =
            (int32_t)P18_STOCK_CALL(P18_ROM_CAMERA_TICKS, 0, 0, 0, 0, 0, 0, 0, 0);
        r = P18_STOCK_CALL(P18_ROM_CAMERA_LEADS, in, out, c, d, e, f, g, h);
        *(volatile int32_t *)(out + 0x0Cu)    = 7;
        *(volatile int32_t *)(out + 0x10u)    = 7;
        *(volatile uint8_t *)(state + 0xB00u) = 0u;
        *(volatile int32_t *)(state + 0x1908u)= INT32_C(0x7FFFFFFF);
        *(volatile uint8_t *)(state + 0x1980u)= 0u;
    } else {
        int32_t was_known = *(const volatile int32_t *)(state + 0x1Cu);
        *(volatile uint8_t *)(in + 0x20u)     = 1u;
        *(volatile uint8_t *)(state + 0xB00u) = 1u;
        *(volatile int32_t *)(state + 0xB04u) = 0;
        *(volatile int32_t *)(state + 0xB08u) = (int32_t)spd_step_q8;
        *(volatile int32_t *)(state + 0x1900u)= 0;
        *(volatile int32_t *)(state + 0x1904u)= spd_steps;
        *(volatile int32_t *)(state + 0x1908u)= goal_steps;
        *(volatile int32_t *)(state + 0x190Cu)= ms;
        *(volatile int32_t *)(state + 0x1Cu)  = 0;
        __atomic_store_n(&ps->leads, 1u, __ATOMIC_RELEASE);
        r = P18_STOCK_CALL(P18_ROM_CAMERA_LEADS, in, out, c, d, e, f, g, h);
        __atomic_store_n(&ps->leads, 0u, __ATOMIC_RELEASE);
        *(volatile int32_t *)(state + 0x1Cu)  = was_known;
        *(volatile int32_t *)(state + 0xB04u) = (int32_t)(((int64_t)spd_steps * 65536) / per_mm);
    }

    if (!shifts) {
        if (!stands) *(volatile uint8_t *)(state + 0x1978u) = 100u;
        for (uint32_t i = 0u; i < 0x38u; i += 4u) {
            *(volatile int32_t *)(state + 0xB00u + 0x38u + i) = *(const volatile int32_t *)(state + 0xB00u + i);
        }
        for (uint32_t i = 0u; i < 0x3Cu; i += 4u) {
            *(volatile int32_t *)(state + 0x1900u + 0x3Cu + i) = *(const volatile int32_t *)(state + 0x1900u + i);
        }
    }

    int32_t drive_out = *(const volatile int32_t *)(out + 0x10u);
    if (stands || drive_out > 1) {
        int32_t verdict = o.green ? 1 : 2;
        uintptr_t vat = (uintptr_t)*(const volatile uint64_t *)(in + 0x10u);
        *(volatile int32_t *)(in + 0x38u) = verdict;
        if (p18_in_stock_dram(vat)) *(volatile int32_t *)vat = verdict;
        uint32_t roff = (*(const volatile uint8_t *)(in + 0x18u) != 0u) ? 0x70u : 0x78u;
        *(volatile uint8_t *)(in + roff) = 1u;
    }

    *out_ret = r;
    return 1;
#endif
}
