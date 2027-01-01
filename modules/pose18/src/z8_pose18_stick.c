/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 Feature-Zone Module (pose18): Sony A7R / Type-C White Stick-Figure LiveView Renderer (e5-R12).
 *
 * Pure freestanding scalar C11 (-mgeneral-regs-only):
 *   - ZERO FP, ZERO SIMD, ZERO .data, ZERO fixed extension addresses, ZERO capture contamination
 *   - Strictly single-writer 3-channel C11-atomic architecture (ZERO multi-writer variables, ZERO LL/SC):
 *       1. g_p18_stick_ctl  : SOLE WRITER = Menu/Feature lifecycle (z8_pose18_stick_set_mode)
 *       2. g_p18_stick_b1   : SOLE WRITER = 60/120 Hz Hook B1 (z8_pose18_note_protagonist_box[_ex])
 *       3. g_p18_stick_pose : SOLE WRITER = People worker (z8_pose18_stick_ingest_* / worker_clear)
 *   - True anatomical Left/Right preservation (5->7->9, 6->8->10, 11->13->15, 12->14->16) with
 *     empirical P99 parent-child bone-length caps, parent cascade, cross-frame anti-steal jump gate,
 *     and 2D Euclidean <= 0.12*H overlap hiding at draw time
 *   - Graded Sony Type-C partial-skeleton admission (full neck/shoulders, 90-deg single-shoulder,
 *     high-vis core offset fallback, or lower-hip partial) for dark/occluded frames
 *   - Per-joint real frame-age TTL (torso 250 ms, mid-limb 150 ms, wrist/ankle 100 ms), 3-zone
 *     torso/parent/velocity motion compensation, and zero-lag measurement tracking.
 */
#include "z8_features.h"
#include "z8_pose18_abi.h"

/* Stock Nikon DRAM addresses (read-only) for live CV frame rect & orientation */
#define P18_STOCK_SS_RECT_VA     UINT64_C(0x0A048446F8)
#define P18_STOCK_CAM_POSE_VA    UINT64_C(0x0A032B7B40)
#define P18_STOCK_VIDEO_SW_VA    UINT64_C(0x0A03BD062C)
#define P18_STOCK_OG_FLAG_VA     UINT64_C(0x0A03D5C02B)

/* Scene image header matching core/display FxSceneImage (24 B) */
typedef struct p18_scene_img_hdr {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;   /* 1 = FX_SCENE_RGBA8 */
    uint32_t pixels;   /* 24 = sizeof(FxSceneImage) */
    uint32_t reserved;
} p18_scene_img_hdr_t;

_Static_assert(sizeof(p18_scene_img_hdr_t) == 24u, "FxSceneImage 24B ABI");

enum {
    P18_STICK_JOINTS       = 19,  /* 0..17 COCO18 + 18 synthetic mid_hip */
    P18_STICK_TTL_CORE_MS  = 250, /* Neck(17), L/RSho(5,6), L/RHip(11,12), MidHip(18) */
    P18_STICK_TTL_MID_MS   = 150, /* L/RElb(7,8), L/RKne(13,14) */
    P18_STICK_TTL_TIP_MS   = 100, /* L/RWri(9,10), L/RAnk(15,16) */
    P18_STICK_TTL_BOX_MS   = 300, /* max B1 box age without fresh pose */
    P18_STICK_MAX_W        = 320,
    P18_STICK_MAX_H        = 480
};

typedef struct p18_stick_state {
    uint32_t generation;        /* eff_gen matching g_p18_stick_ctl */
    uint32_t b1_cont_seq;       /* B1 continuity epoch observed at ingest (0 = B1 not yet active) */
    uint32_t render_token;      /* monotonic non-zero dirty token for overlay.inc */
    int32_t  gid;
    uint32_t last_pose_fid;     /* monotonic capture frame_id of latest accepted pose */
    uint32_t pos_fid;           /* frame_id to which joint_xy_q6/head_cx_q6 are already aligned */
    int32_t  head_cx_q6;        /* protagonist head center in 384x256 Q6 */
    int32_t  head_cy_q6;
    int32_t  head_h_q6;         /* smoothed head height H in 384x256 Q6 */
    int32_t  torso_cx_q6;       /* protagonist torso center in 384x256 Q6 */
    int32_t  torso_cy_q6;
    uint8_t  has_head_box;
    uint8_t  has_torso_ref;
    uint8_t  has_measured_head; /* 1 = real face/head/cranial -> draw crosshair; 0 = neck/sho only */
    uint8_t  has_any_joint;
    uint8_t  joint_valid[P18_STICK_JOINTS];
    uint8_t  _pad0;
    uint16_t joint_conf[P18_STICK_JOINTS];
    uint16_t _pad1;
    uint32_t joint_meas_mask;                 /* bit j = 1 iff latest accepted point at j was peak-measured */
    uint32_t joint_fid[P18_STICK_JOINTS];     /* real measured frame_id per joint */
    int16_t  joint_xy_q6[P18_STICK_JOINTS][2];
    int16_t  joint_rel_v_q6[P18_STICK_JOINTS][2]; /* relative velocity per frame in Q6 */
} p18_stick_state_t;

_Static_assert(sizeof(p18_stick_state_t) % 4u == 0u, "word-atomic stick snapshot");

typedef struct p18_stick_pose_mbox {
    uint32_t seq; /* SOLE WRITER: People worker */
    uint32_t words[sizeof(p18_stick_state_t) / 4u];
} p18_stick_pose_mbox_t;

typedef struct p18_stick_b1_snap {
    uint32_t generation;        /* eff_gen */
    uint32_t cont_seq;          /* increments on release, gid switch (A->B->A), or >1.35*H jump */
    uint32_t epoch_first_fid;   /* first valid frame_id observed in (generation, cont_seq) */
    uint32_t release_fid;       /* latest frame_id of release / gid switch / jump */
    int32_t  gid;
    uint32_t frame_id;
    int32_t  head_cx_q6;
    int32_t  head_cy_q6;
    int32_t  head_h_q6;
    int32_t  torso_cx_q6;
    int32_t  torso_cy_q6;
    uint32_t flags;             /* bit0..1: has_measured_head (0,1,2), bit8: has_torso */
    uint32_t token;
} p18_stick_b1_snap_t;

_Static_assert(sizeof(p18_stick_b1_snap_t) % 4u == 0u, "word-atomic B1 snapshot");

typedef struct p18_stick_b1_mbox {
    uint32_t seq; /* SOLE WRITER: Hook B1 */
    uint32_t words[sizeof(p18_stick_b1_snap_t) / 4u];
} p18_stick_b1_mbox_t;

/* Hook B1 private continuity state (SOLE WRITER: Hook B1) */
typedef struct p18_b1_priv {
    uint64_t hz_win_us;
    uint32_t hz_win_fid;
    uint32_t eff_gen;
    uint32_t cont_seq;
    uint32_t epoch_first_fid;
    uint32_t release_fid;
    uint32_t last_fid;
    uint32_t token;
    int32_t  gid;
    int32_t  head_cx_q6;
    int32_t  head_cy_q6;
    int32_t  head_h_q6;
} p18_b1_priv_t;

/* Channel 1 (Menu/lifecycle only): */
static uint64_t              g_p18_stick_ctl;
static uint32_t              g_p18_stick_mode_epoch;
static uint32_t              g_p18_stick_mode_floor_fid;
static uint32_t              g_p18_stick_mode_floor_gen;
static uint32_t              g_p18_stick_fid_hz;    /* explicit host/caller override (0 = auto) */

/* Channel 2 (Hook B1 only): */
static p18_b1_priv_t         g_p18_b1_priv;
static p18_stick_b1_mbox_t   g_p18_stick_b1;
static uint64_t              g_p18_b1_last_gen_fid;
static uint32_t              g_p18_stick_hw_fid_hz; /* live cntvct_el0-measured SubjectDb frame_id Hz */

/* Channel 3 (People worker only): */
static p18_stick_state_t     g_p18_stick_work;
static p18_stick_pose_mbox_t g_p18_stick_pose;
static uint64_t              g_p18_pose_last_gen_fid;
static uint32_t              g_p18_worker_floor_gen;
static uint32_t              g_p18_worker_floor_fid;

/* 648-byte .bss 9x9 Y-luma patch bank for inter-inference pure-integer SAD tracking of 8 moving limb joints:
 * slots 0..7 map to joints {7, 8, 9, 10, 13, 14, 15, 16} (SOLE WRITER: People worker / host tracker). */
typedef struct p18_limb_sad_bank {
    uint32_t generation;
    uint32_t b1_cont_seq;
    uint32_t last_track_fid;
    int32_t  gid;
    uint32_t seed_fid[8];
    int16_t  seed_xy_q6[8][2];
    int16_t  seed_len_q6[8];
    uint8_t  valid[8];
    uint8_t  patch[8][81]; /* 8 * 81 = 648 B */
} p18_limb_sad_bank_t;

static p18_limb_sad_bank_t   g_p18_limb_sad;

#if defined(__GNUC__) || defined(__clang__)
#define P18_NOINLINE __attribute__((noinline))
#else
#define P18_NOINLINE
#endif

/* Opaque base-pointer accessors prevent AArch64 LLVM from hoisting MOVZ across basic blocks
 * before finishing MOVK #0x0a, lsl #32 (keeping physical-alias instruction sequences contiguous). */
static P18_NOINLINE p18_b1_priv_t       *st_b1_priv_ptr(void) { return &g_p18_b1_priv; }
static P18_NOINLINE p18_stick_state_t   *st_work_ptr(void)    { return &g_p18_stick_work; }
static P18_NOINLINE p18_limb_sad_bank_t *st_sad_ptr(void)     { return &g_p18_limb_sad; }

/* ============================================================================
 * Pure-Integer Overflow-Safe Helpers (ZERO signed-32 overflow on extreme fuzz)
 * ============================================================================ */

static inline int64_t st_abs64(int64_t v) {
    if (v == INT64_MIN) return INT64_MAX;
    return (v < 0) ? -v : v;
}
static inline int32_t st_min(int32_t a, int32_t b) { return (a < b) ? a : b; }
static inline int32_t st_max(int32_t a, int32_t b) { return (a > b) ? a : b; }
static inline int32_t st_clamp(int32_t v, int32_t lo, int32_t hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}
static inline int16_t st_sat_i16(int64_t v) {
    if (v < -32000) return -32000;
    if (v >  32000) return  32000;
    return (int16_t)v;
}

/* Symmetric signed percentage scaling toward nearest integer: round(v * pct / 100) */
static inline int32_t st_scale_pct(int32_t v, int32_t pct) {
    int64_t prod = (int64_t)v * (int64_t)pct;
    if (prod >= 0) return (int32_t)((prod + 50) / 100);
    return (int32_t)(-(((-prod) + 50) / 100));
}

static uint32_t st_isqrt64(uint64_t x) {
    if (x == 0u) return 0u;
    uint64_t op = x, res = 0u, one = UINT64_C(1) << 62;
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

static inline int32_t st_hypot(int32_t dx, int32_t dy) {
    uint64_t ux = (uint64_t)st_abs64((int64_t)dx);
    uint64_t uy = (uint64_t)st_abs64((int64_t)dy);
    if (ux > UINT64_C(0x7FFFFFFF)) ux = UINT64_C(0x7FFFFFFF);
    if (uy > UINT64_C(0x7FFFFFFF)) uy = UINT64_C(0x7FFFFFFF);
    return (int32_t)st_isqrt64(ux * ux + uy * uy);
}

static uint64_t st_hw_now_us(void) {
#if defined(__aarch64__) && defined(__ELF__) && !defined(Z8_POSE18_HOST_TEST) && !defined(V71R7_HOST_TEST)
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

static inline uint32_t st_get_fid_hz(void) {
    uint32_t hz = __atomic_load_n(&g_p18_stick_fid_hz, __ATOMIC_RELAXED);
    if (hz >= 5u && hz <= 240u) return hz;
    uint32_t hw = __atomic_load_n(&g_p18_stick_hw_fid_hz, __ATOMIC_RELAXED);
    if (hw >= 10u && hw <= 240u) return hw;
    return 60u;
}

void z8_pose18_stick_set_fid_hz(uint32_t fid_hz) {
    if (fid_hz == 0u || (fid_hz >= 5u && fid_hz <= 240u)) {
        __atomic_store_n(&g_p18_stick_fid_hz, fid_hz, __ATOMIC_RELEASE);
    }
}

static inline uint32_t st_eff_gen_from_ctl(uint64_t ctl) {
    uint32_t gen = (uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF));
    if ((ctl & 0xFFu) != Z8_POSE18_OVL_SKEL_HUD || gen == 0u) return 0u;
    uint32_t ep = (uint32_t)(ctl >> 40u);
    uint32_t eff = gen ^ (ep * UINT32_C(2654435761));
    return (eff != 0u) ? eff : 1u;
}

static inline uint32_t st_joint_ttl_ms(uint32_t j) {
    if (j == 9u || j == 10u || j == 15u || j == 16u) return P18_STICK_TTL_TIP_MS;
    if (j == 7u || j == 8u  || j == 13u || j == 14u) return P18_STICK_TTL_MID_MS;
    return P18_STICK_TTL_CORE_MS;
}

/* Exact modular uint32 frame-age expiry check (handles UINT32_MAX wrap-around cleanly). */
static inline int st_fid_expired_ms(uint32_t now_fid, uint32_t meas_fid, uint32_t ttl_ms, uint32_t hz) {
    if (now_fid == 0u || meas_fid == 0u) return 1;
    uint32_t df = now_fid - meas_fid;
    if (df >= UINT32_C(0x80000000)) return 1;
    return ((uint64_t)df * UINT64_C(1000) > (uint64_t)ttl_ms * (uint64_t)hz) ? 1 : 0;
}

static inline int st_joint_expired(uint32_t now_fid, uint32_t meas_fid, uint32_t j, uint32_t hz) {
    return st_fid_expired_ms(now_fid, meas_fid, st_joint_ttl_ms(j), hz);
}

/* Return older of two valid joint timestamps across modular uint32 wrap-around */
static inline uint32_t st_older_fid(uint32_t now_fid, uint32_t f_a, uint32_t f_b) {
    if (f_a == 0u || f_b == 0u) return 0u;
    uint32_t da = now_fid - f_a;
    uint32_t db = now_fid - f_b;
    return (da >= db) ? f_a : f_b;
}

static void st_words_from_bytes(uint32_t *dst_w, const void *src, size_t nbytes) {
    const uint8_t *b = (const uint8_t *)src;
    for (size_t i = 0u; i < nbytes / 4u; ++i) {
        uint32_t w = (uint32_t)b[i * 4u + 0u]
                   | ((uint32_t)b[i * 4u + 1u] << 8u)
                   | ((uint32_t)b[i * 4u + 2u] << 16u)
                   | ((uint32_t)b[i * 4u + 3u] << 24u);
        __atomic_store_n(&dst_w[i], w, __ATOMIC_RELAXED);
    }
}

static void st_bytes_from_words(void *dst, const uint32_t *src_w, size_t nbytes) {
    uint8_t *b = (uint8_t *)dst;
    for (size_t i = 0u; i < nbytes / 4u; ++i) {
        uint32_t w = __atomic_load_n(&src_w[i], __ATOMIC_RELAXED);
        b[i * 4u + 0u] = (uint8_t)(w & 0xFFu);
        b[i * 4u + 1u] = (uint8_t)((w >> 8u) & 0xFFu);
        b[i * 4u + 2u] = (uint8_t)((w >> 16u) & 0xFFu);
        b[i * 4u + 3u] = (uint8_t)((w >> 24u) & 0xFFu);
    }
}

static void st_clear_work(p18_stick_state_t *s) {
    s->b1_cont_seq       = 0u;
    s->gid               = -1;
    s->last_pose_fid     = 0u;
    s->pos_fid           = 0u;
    s->has_head_box      = 0u;
    s->has_torso_ref     = 0u;
    s->has_measured_head = 0u;
    s->has_any_joint     = 0u;
    s->joint_meas_mask   = 0u;
    for (uint32_t i = 0u; i < P18_STICK_JOINTS; ++i) {
        s->joint_valid[i]        = 0u;
        s->joint_conf[i]         = 0u;
        s->joint_fid[i]          = 0u;
        s->joint_xy_q6[i][0]     = 0;
        s->joint_xy_q6[i][1]     = 0;
        s->joint_rel_v_q6[i][0]  = 0;
        s->joint_rel_v_q6[i][1]  = 0;
    }
    p18_limb_sad_bank_t *sad = st_sad_ptr();
    sad->generation     = 0u;
    sad->b1_cont_seq    = 0u;
    sad->last_track_fid = 0u;
    for (uint32_t i = 0u; i < 8u; ++i) {
        sad->valid[i]    = 0u;
        sad->seed_fid[i] = 0u;
    }
}

/* Monotonic Channel-3 watermark update (never regresses on out-of-order completions). */
static void st_worker_note_watermark(uint32_t generation, uint32_t frame_id) {
    if (generation == 0u || frame_id == 0u) return;
    uint64_t prev = __atomic_load_n(&g_p18_pose_last_gen_fid, __ATOMIC_RELAXED);
    uint32_t pgen = (uint32_t)(prev >> 32u);
    uint32_t pfid = (uint32_t)(prev & UINT64_C(0xFFFFFFFF));
    if (pgen == generation && pfid != 0u && (uint32_t)(pfid - frame_id) <= 4096u && pfid != frame_id) {
        return;
    }
    __atomic_store_n(&g_p18_pose_last_gen_fid,
                     ((uint64_t)generation << 32u) | (uint64_t)frame_id,
                     __ATOMIC_RELEASE);
}

static inline int64_t st_cross64(
    int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t cx, int32_t cy
) {
    return (int64_t)(bx - ax) * (int64_t)(cy - ay) - (int64_t)(by - ay) * (int64_t)(cx - ax);
}

static int st_segments_intersect_q6(
    int32_t ax, int32_t ay, int32_t bx, int32_t by,
    int32_t cx, int32_t cy, int32_t dx, int32_t dy
) {
    int64_t d1 = st_cross64(ax, ay, bx, by, cx, cy);
    int64_t d2 = st_cross64(ax, ay, bx, by, dx, dy);
    int64_t d3 = st_cross64(cx, cy, dx, dy, ax, ay);
    int64_t d4 = st_cross64(cx, cy, dx, dy, bx, by);
    return (((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
            ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0))) ? 1 : 0;
}

static void st_publish_pose_locked(const p18_stick_state_t *s) {
    uint32_t s0 = (__atomic_load_n(&g_p18_stick_pose.seq, __ATOMIC_RELAXED) + 1u) | 1u;
    __atomic_store_n(&g_p18_stick_pose.seq, s0, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    st_words_from_bytes(g_p18_stick_pose.words, s, sizeof(*s));
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_p18_stick_pose.seq, s0 + 1u, __ATOMIC_RELEASE);
}

/* Read consistent B1 snapshot without mutating B1 state.
 * Returns: 1 = valid snapshot in *out, 0 = B1 never published yet, -1 = concurrent odd write in flight. */
static int st_try_read_b1(p18_stick_b1_snap_t *out) {
    uint32_t bs_seen = 0u;
    for (uint32_t attempt = 0u; attempt < 3u; ++attempt) {
        uint32_t bs1 = __atomic_load_n(&g_p18_stick_b1.seq, __ATOMIC_ACQUIRE);
        bs_seen = bs1;
        if (bs1 == 0u) return 0;
        if ((bs1 & 1u) != 0u) continue;
        st_bytes_from_words(out, g_p18_stick_b1.words, sizeof(*out));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (bs1 == __atomic_load_n(&g_p18_stick_b1.seq, __ATOMIC_ACQUIRE)) {
            return 1;
        }
    }
    return (bs_seen != 0u) ? -1 : 0;
}

/* ============================================================================
 * Channel 1: Menu / Feature Lifecycle Control (SOLE WRITER)
 * ============================================================================ */

void z8_pose18_stick_set_mode(uint32_t generation, uint8_t overlay_mode) {
    uint64_t prev_ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_RELAXED);
    uint32_t prev_gen = (uint32_t)((prev_ctl >> 8u) & UINT64_C(0xFFFFFFFF));
    uint8_t  prev_ovl = (uint8_t)(prev_ctl & 0xFFu);

    if (!generation || overlay_mode != Z8_POSE18_OVL_SKEL_HUD) {
        /* Leaving SKEL_HUD: snapshot highest observed fid WITHIN this generation across B1 & worker
         * as floor watermark, and increment mode_epoch so eff_gen changes immediately upon next On! */
        uint32_t target_gen = (prev_gen != 0u) ? prev_gen : generation;
        uint64_t b_pack = __atomic_load_n(&g_p18_b1_last_gen_fid, __ATOMIC_ACQUIRE);
        uint64_t p_pack = __atomic_load_n(&g_p18_pose_last_gen_fid, __ATOMIC_ACQUIRE);
        uint32_t bf = (target_gen != 0u && (uint32_t)(b_pack >> 32u) == target_gen)
                    ? (uint32_t)(b_pack & UINT64_C(0xFFFFFFFF))
                    : 0u;
        uint32_t pf = (target_gen != 0u && (uint32_t)(p_pack >> 32u) == target_gen)
                    ? (uint32_t)(p_pack & UINT64_C(0xFFFFFFFF))
                    : 0u;
        uint32_t lf = bf;
        if (pf != 0u && (lf == 0u || (uint32_t)(pf - lf) < UINT32_C(0x80000000))) {
            lf = pf;
        }
        if (lf != 0u && target_gen != 0u) {
            __atomic_store_n(&g_p18_stick_mode_floor_gen, target_gen, __ATOMIC_RELAXED);
            __atomic_store_n(&g_p18_stick_mode_floor_fid, lf, __ATOMIC_RELEASE);
        }
        uint32_t ep = (__atomic_load_n(&g_p18_stick_mode_epoch, __ATOMIC_RELAXED) + 1u) & 0xFFFFFFu;
        if (ep == 0u) ep = 1u;
        __atomic_store_n(&g_p18_stick_mode_epoch, ep, __ATOMIC_RELEASE);
        __atomic_store_n(&g_p18_stick_ctl, (uint64_t)overlay_mode, __ATOMIC_RELEASE);
        return;
    }

    uint32_t ep = __atomic_load_n(&g_p18_stick_mode_epoch, __ATOMIC_RELAXED) & 0xFFFFFFu;
    uint32_t fl_gen = __atomic_load_n(&g_p18_stick_mode_floor_gen, __ATOMIC_RELAXED);
    if ((prev_gen != 0u && prev_gen != generation) || (fl_gen != 0u && fl_gen != generation)) {
        /* Generation rollover clears old generation's fid floor and advances epoch */
        __atomic_store_n(&g_p18_stick_mode_floor_gen, generation, __ATOMIC_RELAXED);
        __atomic_store_n(&g_p18_stick_mode_floor_fid, 0u, __ATOMIC_RELEASE);
        ep = (ep + 1u) & 0xFFFFFFu;
        if (ep == 0u) ep = 1u;
        __atomic_store_n(&g_p18_stick_mode_epoch, ep, __ATOMIC_RELEASE);
    } else if (prev_ovl == Z8_POSE18_OVL_SKEL_HUD && prev_gen == generation) {
        return; /* Idempotent set_mode(gen, SKEL_HUD): keep active skeleton & epoch intact! */
    }
    __atomic_store_n(&g_p18_stick_mode_floor_gen, generation, __ATOMIC_RELAXED);

    uint64_t ctl = ((uint64_t)ep << 40u) | ((uint64_t)generation << 8u) | (uint64_t)overlay_mode;
    __atomic_store_n(&g_p18_stick_ctl, ctl, __ATOMIC_RELEASE);
}

/* Capture ticket taken by People worker BEFORE submitting crop/DSP job on Core 2:
 * encodes current eff_gen (low 32 bits) and current B1 cont_seq (high 32 bits). */
uint64_t z8_pose18_stick_capture_ticket(uint32_t generation, int32_t gid, uint32_t frame_id) {
    (void)gid;
    if (!generation || frame_id == 0u) return 0u;
    uint64_t ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    if (((uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF))) != generation) return 0u;
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl);
    if (eff_gen == 0u) return 0u;
    p18_stick_b1_snap_t b1;
    uint32_t cseq = 0u;
    if (st_try_read_b1(&b1) == 1 && b1.generation == eff_gen) {
        cseq = b1.cont_seq;
    }
    return ((uint64_t)cseq << 32u) | (uint64_t)eff_gen;
}

/* ============================================================================
 * Channel 2: 60/120 Hz Hook B1 Protagonist Tracker (SOLE WRITER)
 * ============================================================================ */

void z8_pose18_note_protagonist_box_ex(
    int32_t  gid,
    uint32_t frame_id,
    int32_t  fw,
    int32_t  fh,
    int16_t  head_cx,
    int16_t  head_cy,
    int16_t  head_h,
    uint8_t  has_measured_head,
    int16_t  torso_cx,
    int16_t  torso_cy,
    uint8_t  has_torso
) {
#ifndef Z8_POSE18_HOST_TEST
    if (z8_system_state() != Z8_SYSTEM_READY) return;
#endif
    uint64_t ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    uint32_t raw_gen = (uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF));
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl);
    if (eff_gen == 0u) {
        return;
    }

    p18_b1_priv_t *bp = st_b1_priv_ptr();
    int is_rel = (gid < 0 || fw <= 0 || fh <= 0 || head_h <= 0 || frame_id == 0u);
    if (bp->eff_gen == eff_gen && bp->last_fid != 0u && frame_id != 0u && frame_id != bp->last_fid) {
        uint32_t b1_back = bp->last_fid - frame_id;
        if (b1_back <= 4096u) {
            if (!is_rel) {
                return; /* Out-of-order older B1 box within same epoch: never resurrect expired skeleton! */
            }
            /* Release with older timestamp: honor release without regressing last_fid watermark */
            frame_id = bp->last_fid;
        }
    }

    if (frame_id != 0u && raw_gen != 0u) {
        __atomic_store_n(&g_p18_b1_last_gen_fid,
                         ((uint64_t)raw_gen << 32u) | (uint64_t)frame_id,
                         __ATOMIC_RELEASE);
        uint64_t now_us = st_hw_now_us();
        if (now_us != 0u) {
            uint32_t dfid = frame_id - bp->hz_win_fid;
            uint64_t dt_us = (now_us > bp->hz_win_us) ? (now_us - bp->hz_win_us) : 0u;
            if (bp->hz_win_fid == 0u || bp->hz_win_us == 0u ||
                dfid > 180u || dt_us == 0u || dt_us > UINT64_C(2500000)) {
                bp->hz_win_fid = frame_id;
                bp->hz_win_us  = now_us;
            } else if (dfid >= 12u && dt_us >= UINT64_C(100000)) {
                uint32_t mhz = (uint32_t)(((uint64_t)dfid * UINT64_C(1000000) + (dt_us >> 1u)) / dt_us);
                if (mhz >= 10u && mhz <= 240u) {
                    __atomic_store_n(&g_p18_stick_hw_fid_hz, mhz, __ATOMIC_RELAXED);
                }
                bp->hz_win_fid = frame_id;
                bp->hz_win_us  = now_us;
            }
        }
    }

    if (bp->eff_gen != eff_gen) {
        bp->eff_gen         = eff_gen;
        bp->cont_seq        = (bp->cont_seq + 1u != 0u) ? (bp->cont_seq + 1u) : 1u;
        bp->epoch_first_fid = frame_id;
        bp->release_fid     = 0u;
        bp->last_fid        = frame_id;
        bp->gid             = -1;
        bp->head_cx_q6      = 0;
        bp->head_cy_q6      = 0;
        bp->head_h_q6       = 0;
    } else if (bp->epoch_first_fid == 0u && frame_id != 0u) {
        bp->epoch_first_fid = frame_id;
    }

    bp->token++;
    if (bp->token == 0u) bp->token = 1u;

    p18_stick_b1_snap_t b1;
    b1.generation = eff_gen;

    if (is_rel) {
        bp->cont_seq = (bp->cont_seq + 1u != 0u) ? (bp->cont_seq + 1u) : 1u;
        if (frame_id != 0u) {
            bp->release_fid     = frame_id;
            bp->epoch_first_fid = 0u;
            bp->last_fid        = frame_id;
        }
        bp->gid             = -1;
        b1.cont_seq         = bp->cont_seq;
        b1.epoch_first_fid  = 0u;
        b1.release_fid      = bp->release_fid;
        b1.gid              = -1;
        b1.frame_id         = frame_id;
        b1.head_cx_q6       = 0;
        b1.head_cy_q6       = 0;
        b1.head_h_q6        = 0;
        b1.torso_cx_q6      = 0;
        b1.torso_cy_q6      = 0;
        b1.flags            = 0u;
        b1.token            = bp->token;
    } else {
        int32_t hcx_q6 = st_clamp((int32_t)(((int64_t)head_cx * 384 * 64 + (fw >> 1)) / (int64_t)fw), -512 * 64, 896 * 64);
        int32_t hcy_q6 = st_clamp((int32_t)(((int64_t)head_cy * 256 * 64 + (fh >> 1)) / (int64_t)fh), -512 * 64, 768 * 64);
        int32_t hh_q6  = st_clamp((int32_t)(((int64_t)head_h * 256 * 64 + (fh >> 1)) / (int64_t)fh), 8 * 64, 512 * 64);
        int32_t tcx_q6 = has_torso ? st_clamp((int32_t)(((int64_t)torso_cx * 384 * 64 + (fw >> 1)) / (int64_t)fw), -512 * 64, 896 * 64) : 0;
        int32_t tcy_q6 = has_torso ? st_clamp((int32_t)(((int64_t)torso_cy * 256 * 64 + (fh >> 1)) / (int64_t)fh), -512 * 64, 768 * 64) : 0;

        /* Detect subject switch (A -> B -> A) OR >1.35*H spatial discontinuity -> permanently advance cont_seq! */
        if (bp->gid < 0) {
            bp->gid = gid;
            if (bp->epoch_first_fid == 0u) bp->epoch_first_fid = frame_id;
            bp->head_cx_q6 = hcx_q6;
            bp->head_cy_q6 = hcy_q6;
            bp->head_h_q6  = hh_q6;
        } else if (bp->gid != gid) {
            bp->cont_seq        = (bp->cont_seq + 1u != 0u) ? (bp->cont_seq + 1u) : 1u;
            bp->release_fid     = (bp->last_fid != 0u) ? bp->last_fid : frame_id;
            bp->epoch_first_fid = frame_id;
            bp->gid             = gid;
            bp->head_cx_q6      = hcx_q6;
            bp->head_cy_q6      = hcy_q6;
            bp->head_h_q6       = hh_q6;
        } else {
            int32_t ref_H = (72 * bp->head_h_q6 + 28 * hh_q6 + 50) / 100;
            if (st_hypot(hcx_q6 - bp->head_cx_q6, hcy_q6 - bp->head_cy_q6) > (135 * ref_H) / 100) {
                bp->cont_seq        = (bp->cont_seq + 1u != 0u) ? (bp->cont_seq + 1u) : 1u;
                bp->release_fid     = (bp->last_fid != 0u) ? bp->last_fid : frame_id;
                bp->epoch_first_fid = frame_id;
                bp->head_h_q6       = hh_q6;
            } else {
                bp->head_h_q6 = ref_H;
            }
            bp->head_cx_q6 = hcx_q6;
            bp->head_cy_q6 = hcy_q6;
        }
        bp->last_fid = frame_id;

        b1.cont_seq        = bp->cont_seq;
        b1.epoch_first_fid = bp->epoch_first_fid;
        b1.release_fid     = bp->release_fid;
        b1.gid             = gid;
        b1.frame_id        = frame_id;
        b1.head_cx_q6      = hcx_q6;
        b1.head_cy_q6      = hcy_q6;
        b1.head_h_q6       = bp->head_h_q6;
        b1.torso_cx_q6     = tcx_q6;
        b1.torso_cy_q6     = tcy_q6;
        b1.flags           = ((uint32_t)has_measured_head & 3u) | (has_torso ? 0x100u : 0u);
        b1.token           = bp->token;
    }

    uint32_t s0 = (__atomic_load_n(&g_p18_stick_b1.seq, __ATOMIC_RELAXED) + 1u) | 1u;
    __atomic_store_n(&g_p18_stick_b1.seq, s0, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    st_words_from_bytes(g_p18_stick_b1.words, &b1, sizeof(b1));
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_p18_stick_b1.seq, s0 + 1u, __ATOMIC_RELEASE);
}

void z8_pose18_note_protagonist_box(
    int32_t  gid,
    uint32_t frame_id,
    int32_t  fw,
    int32_t  fh,
    int16_t  head_cx,
    int16_t  head_cy,
    int16_t  head_h,
    uint8_t  has_measured_head
) {
    z8_pose18_note_protagonist_box_ex(gid, frame_id, fw, fh, head_cx, head_cy, head_h,
                                      has_measured_head, 0, 0, 0u);
}

/* ============================================================================
 * Channel 3: People Worker Anatomical Skeleton Assembly & 3-Zone Compensation
 * ============================================================================ */

/* Called ONLY by People worker when primary subject disappears (!pri): never touches g_p18_stick_b1! */
void z8_pose18_stick_worker_clear(uint32_t generation, uint32_t frame_id) {
    uint64_t ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    if (!generation || ((uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF))) != generation) {
        return;
    }
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl);
    p18_stick_state_t *s = st_work_ptr();
    /* Ignore out-of-order late clear(808) arriving after newer Pose(810) in the same eff_gen */
    if (frame_id != 0u && eff_gen != 0u && s->has_head_box &&
        s->generation == eff_gen && s->last_pose_fid != 0u) {
        uint32_t back = s->last_pose_fid - frame_id;
        if (back > 0u && back <= 4096u) {
            return;
        }
    }
    if (frame_id != 0u) {
        st_worker_note_watermark(generation, frame_id);
        if (eff_gen != 0u) {
            if (g_p18_worker_floor_gen != eff_gen || g_p18_worker_floor_fid == 0u ||
                (uint32_t)(frame_id - g_p18_worker_floor_fid) < UINT32_C(0x80000000)) {
                g_p18_worker_floor_gen = eff_gen;
                g_p18_worker_floor_fid = frame_id;
            }
        }
    }
    if (s->has_head_box || s->gid >= 0) {
        st_clear_work(s);
        s->generation = eff_gen;
        st_publish_pose_locked(s);
    }
}

/* Apply zero-lag torso/parent biomechanical translation across `dt_frames` (> 0).
 * Uses 100% live torso delta when available on both endpoints, else 100% head delta (eliminating
 * the 60%/45% translation under-steer and anti-phase velocity overshoot observed at 10 Hz). */
static void st_propagate_3zone(
    p18_stick_state_t *s,
    int32_t            hdx_q6,
    int32_t            hdy_q6,
    int32_t            tdx_q6,
    int32_t            tdy_q6,
    int                use_torso_delta,
    int32_t            H_q6,
    uint32_t           dt_frames
) {
    if (dt_frames == 0u) return;
    int32_t body_dx = use_torso_delta ? tdx_q6 : hdx_q6;
    int32_t body_dy = use_torso_delta ? tdy_q6 : hdy_q6;
    if (body_dx == 0 && body_dy == 0) return;

    int32_t old_xy[P18_STICK_JOINTS][2];
    for (uint32_t i = 5u; i < P18_STICK_JOINTS; ++i) {
        old_xy[i][0] = (int32_t)s->joint_xy_q6[i][0];
        old_xy[i][1] = (int32_t)s->joint_xy_q6[i][1];
    }

    /* Zone 1: Torso core (5, 6, 17 upper torso; 11, 12, 18 lower torso) */
    static const uint8_t k_core[6] = { 5u, 6u, 17u, 11u, 12u, 18u };
    for (uint32_t k = 0u; k < 6u; ++k) {
        uint32_t j = k_core[k];
        if (!s->joint_valid[j]) continue;
        s->joint_xy_q6[j][0] = (int16_t)st_clamp(old_xy[j][0] + body_dx, -64 * 64, 448 * 64);
        s->joint_xy_q6[j][1] = (int16_t)st_clamp(old_xy[j][1] + body_dy, -64 * 64, 320 * 64);
    }

    /* Zone 2: Mid-limbs (7->5, 8->6, 13->11, 14->12): exact parent displacement + bone-length cap */
    static const uint8_t k_mid[4][2] = { {7u, 5u}, {8u, 6u}, {13u, 11u}, {14u, 12u} };
    static const int32_t k_mid_cap_pct[4] = { 220, 220, 270, 270 };
    for (uint32_t k = 0u; k < 4u; ++k) {
        uint32_t j = k_mid[k][0], p = k_mid[k][1];
        if (!s->joint_valid[j]) continue;
        int32_t pdx = s->joint_valid[p] ? ((int32_t)s->joint_xy_q6[p][0] - old_xy[p][0]) : body_dx;
        int32_t pdy = s->joint_valid[p] ? ((int32_t)s->joint_xy_q6[p][1] - old_xy[p][1]) : body_dy;
        int32_t nx = st_clamp(old_xy[j][0] + pdx, -64 * 64, 448 * 64);
        int32_t ny = st_clamp(old_xy[j][1] + pdy, -64 * 64, 320 * 64);
        if (s->joint_valid[p]) {
            int32_t px = (int32_t)s->joint_xy_q6[p][0], py = (int32_t)s->joint_xy_q6[p][1];
            int32_t d = st_hypot(nx - px, ny - py);
            int32_t max_len = st_scale_pct(H_q6, k_mid_cap_pct[k]);
            if (d > max_len && d > 0) {
                nx = px + (int32_t)(((int64_t)(nx - px) * max_len) / d);
                ny = py + (int32_t)(((int64_t)(ny - py) * max_len) / d);
            }
        }
        s->joint_xy_q6[j][0] = (int16_t)nx;
        s->joint_xy_q6[j][1] = (int16_t)ny;
    }

    /* Zone 3: Distal tips (9->7, 10->8, 15->13, 16->14): exact parent displacement + bone-length cap */
    static const uint8_t k_tip[4][2] = { {9u, 7u}, {10u, 8u}, {15u, 13u}, {16u, 14u} };
    static const int32_t k_tip_cap_pct[4] = { 200, 200, 280, 280 };
    for (uint32_t k = 0u; k < 4u; ++k) {
        uint32_t j = k_tip[k][0], p = k_tip[k][1];
        if (!s->joint_valid[j]) continue;
        if (!s->joint_valid[p]) {
            s->joint_valid[j] = 0u; /* Parent cascade: never float disconnected wrist/ankle! */
            continue;
        }
        int32_t pdx = (int32_t)s->joint_xy_q6[p][0] - old_xy[p][0];
        int32_t pdy = (int32_t)s->joint_xy_q6[p][1] - old_xy[p][1];
        int32_t nx = st_clamp(old_xy[j][0] + pdx, -64 * 64, 448 * 64);
        int32_t ny = st_clamp(old_xy[j][1] + pdy, -64 * 64, 320 * 64);
        int32_t px = (int32_t)s->joint_xy_q6[p][0], py = (int32_t)s->joint_xy_q6[p][1];
        int32_t d = st_hypot(nx - px, ny - py);
        int32_t max_len = st_scale_pct(H_q6, k_tip_cap_pct[k]);
        if (d > max_len && d > 0) {
            nx = px + (int32_t)(((int64_t)(nx - px) * max_len) / d);
            ny = py + (int32_t)(((int64_t)(ny - py) * max_len) / d);
        }
        s->joint_xy_q6[j][0] = (int16_t)nx;
        s->joint_xy_q6[j][1] = (int16_t)ny;
    }
}

void z8_pose18_stick_ingest_person_ex(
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
) {
    uint64_t ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl);
    if (!generation || !p_full_q6 || gid < 0 || frame_id == 0u || head_h_q6 <= 0 ||
        ((uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF))) != generation || eff_gen == 0u) {
        return;
    }
    if (capture_ticket != 0u && (uint32_t)(capture_ticket & UINT64_C(0xFFFFFFFF)) != eff_gen) {
        return; /* Stale in-flight DSP job submitted before Off->On toggle! */
    }

    /* Check mode-toggle floor watermark (blocks pre-toggle fids within this generation even before B1 runs) */
    uint32_t mode_floor = __atomic_load_n(&g_p18_stick_mode_floor_fid, __ATOMIC_ACQUIRE);
    uint32_t floor_gen  = __atomic_load_n(&g_p18_stick_mode_floor_gen, __ATOMIC_ACQUIRE);
    if (mode_floor != 0u && floor_gen == generation) {
        uint32_t behind = mode_floor - frame_id;
        if (behind <= 4096u) {
            return; /* frame_id <= mode_floor -> stale completion from before Off->On! */
        }
    }

    /* Cross-check current B1 continuity state if B1 is active */
    p18_stick_b1_snap_t b1;
    int b1_rc = st_try_read_b1(&b1);
    uint32_t cur_b1_cont = 0u;
    if (b1_rc < 0) {
        return; /* B1 mid-publish: fail closed on this tick */
    }
    if (b1_rc == 1 && b1.generation == eff_gen) {
        cur_b1_cont = b1.cont_seq;
        if (capture_ticket != 0u) {
            uint32_t submit_cont = (uint32_t)(capture_ticket >> 32u);
            if (submit_cont != 0u && submit_cont != b1.cont_seq) {
                return; /* Continuity broke (release / gid switch / jump) while DSP was running! */
            }
        }
        if (b1.gid >= 0 && b1.gid != gid) {
            return;
        }
        if (b1.release_fid != 0u && (uint32_t)(b1.release_fid - frame_id) <= 4096u) {
            return; /* frame_id <= b1.release_fid -> pre-release/pre-switch completion! */
        }
        if (b1.epoch_first_fid != 0u && frame_id != b1.epoch_first_fid &&
            (uint32_t)(b1.epoch_first_fid - frame_id) <= 4096u) {
            return; /* frame_id < b1.epoch_first_fid -> predates current epoch! */
        }
    }

    /* Check worker_clear floor within current eff_gen (blocks late pre-clear jobs even if B1 paused) */
    if (g_p18_worker_floor_gen == eff_gen && g_p18_worker_floor_fid != 0u) {
        if ((uint32_t)(g_p18_worker_floor_fid - frame_id) <= 4096u) {
            return; /* frame_id <= worker_floor_fid -> stale job submitted before worker_clear! */
        }
    }

    uint32_t hz = st_get_fid_hz();
    p18_stick_state_t *s = st_work_ptr();

    /* Reject duplicate or out-of-order older completions BEFORE updating g_p18_pose_last_gen_fid! */
    int same_track = (s->has_head_box && s->generation == eff_gen && s->gid == gid &&
                      (cur_b1_cont == 0u || s->b1_cont_seq == 0u || s->b1_cont_seq == cur_b1_cont));
    if (same_track && s->last_pose_fid != 0u) {
        uint32_t back = s->last_pose_fid - frame_id;
        if (back <= 4096u) {
            return; /* Duplicate (back==0) or out-of-order older frame_id: preserve newer skeleton & watermark! */
        }
    }
    st_worker_note_watermark(generation, frame_id);

    /* Graded Sony Type-C Partial-Skeleton Admission:
     *   - Measured peak threshold: 0.22 (7209 Q15) for torso {5,6,11,12,17}, 0.26 (8520 Q15) for limbs
     *   - Bilateral kinematic DP-validated center-offset fallback admitted for body/limb joints {5..16}
     *     at vis >= 0.60 (19661 Q15) with a strict 100 ms lease and zero SAD patch seeding. */
    const uint16_t CONF_CORE_Q15 = 7209u;
    const uint16_t CONF_LIMB_Q15 = 8520u;
    const uint16_t VIS_FB_Q15    = 19661u;

    int32_t H = st_max(8 * 64, head_h_q6);
    if (same_track) {
        H = (72 * s->head_h_q6 + 28 * H + 50) / 100;
    }

    uint8_t  m_ok[18], fb_ok[18];
    int16_t  in_xy[18][2];
    uint16_t in_conf[18], in_vis[18];
    for (uint32_t j = 0u; j < 18u; ++j) {
        uint16_t thr = (j == 5u || j == 6u || j == 11u || j == 12u || j == 17u) ? CONF_CORE_Q15 : CONF_LIMB_Q15;
        m_ok[j]      = (((p_full_q6->measured >> j) & 1u) != 0u && p_full_q6->conf[j] >= thr) ? 1u : 0u;
        fb_ok[j]     = (!m_ok[j] && j >= 5u && j <= 16u &&
                        ((p_full_q6->fallback >> j) & 1u) != 0u &&
                        p_full_q6->vis[j] >= VIS_FB_Q15) ? 1u : 0u;
        in_xy[j][0]  = p_full_q6->xy[j][0];
        in_xy[j][1]  = p_full_q6->xy[j][1];
        in_conf[j]   = p_full_q6->conf[j];
        in_vis[j]    = p_full_q6->vis[j];
    }

    int has_17 = (m_ok[17] != 0u);
    int has_5  = (m_ok[5]  != 0u);
    int has_6  = (m_ok[6]  != 0u);
    int has_11 = (m_ok[11] != 0u);
    int has_12 = (m_ok[12] != 0u);
    int has_cran = (m_ok[0] || m_ok[1] || m_ok[2] || m_ok[3] || m_ok[4] || has_measured_head);

    int32_t nx = 0, ny = 0;
    int neck_mode = 0; /* 1 = measured 17, 2 = synth from 5+6, 3 = synth from single sho + head, 4 = hip-only partial */

    if (has_17) {
        int32_t cand_nx = (int32_t)p_full_q6->xy[17][0];
        int32_t cand_ny = (int32_t)p_full_q6->xy[17][1];
        if (st_hypot(cand_nx - head_cx_q6, cand_ny - head_cy_q6) <= st_scale_pct(H, 195)) {
            nx = cand_nx;
            ny = cand_ny;
            neck_mode = 1;
        }
    }
    if (neck_mode == 0 && has_5 && has_6) {
        int32_t s5x = (int32_t)p_full_q6->xy[5][0], s5y = (int32_t)p_full_q6->xy[5][1];
        int32_t s6x = (int32_t)p_full_q6->xy[6][0], s6y = (int32_t)p_full_q6->xy[6][1];
        if (st_hypot(s5x - s6x, s5y - s6y) <= st_scale_pct(H, 195)) {
            int32_t mx = (s5x + s6x) / 2, my = (s5y + s6y) / 2;
            if (st_hypot(mx - head_cx_q6, my - head_cy_q6) <= st_scale_pct(H, 195)) {
                nx = mx;
                ny = my;
                neck_mode = 2;
            }
        }
    }
    /* Tier 2 partial: single measured shoulder + (head/cranial OR elbow OR hip OR high-vis fallback neck) */
    if (neck_mode == 0 && (has_5 || has_6)) {
        uint32_t si = has_5 ? 5u : 6u;
        int32_t sx = (int32_t)p_full_q6->xy[si][0], sy = (int32_t)p_full_q6->xy[si][1];
        int corroborated = has_cran || has_11 || has_12 || fb_ok[17] ||
                           (si == 5u && m_ok[7]) || (si == 6u && m_ok[8]);
        if (corroborated &&
            st_hypot(sx - head_cx_q6, sy - head_cy_q6) <= st_scale_pct(H, 210) &&
            sy >= head_cy_q6 - st_scale_pct(H, 15)) {
            if (fb_ok[17] && st_hypot((int32_t)p_full_q6->xy[17][0] - head_cx_q6,
                                      (int32_t)p_full_q6->xy[17][1] - head_cy_q6) <= st_scale_pct(H, 180)) {
                nx = (int32_t)p_full_q6->xy[17][0];
                ny = (int32_t)p_full_q6->xy[17][1];
            } else {
                nx = (35 * head_cx_q6 + 65 * sx + 50) / 100;
                ny = (35 * (head_cy_q6 + st_scale_pct(H, 58)) + 65 * sy + 50) / 100;
            }
            neck_mode = 3;
        }
    }
    /* Tier 3 partial: lower-torso hips visible when neck & shoulders are occluded */
    if (neck_mode == 0 && has_11 && has_12) {
        int32_t h11x = (int32_t)p_full_q6->xy[11][0], h11y = (int32_t)p_full_q6->xy[11][1];
        int32_t h12x = (int32_t)p_full_q6->xy[12][0], h12y = (int32_t)p_full_q6->xy[12][1];
        int32_t mhx = (h11x + h12x) / 2, mhy = (h11y + h12y) / 2;
        if (st_hypot(h11x - h12x, h11y - h12y) <= st_scale_pct(H, 155) &&
            mhy >= head_cy_q6 + st_scale_pct(H, 80) &&
            mhy <= head_cy_q6 + st_scale_pct(H, 380) &&
            st_abs64((int64_t)mhx - (int64_t)head_cx_q6) <= st_scale_pct(H, 140)) {
            neck_mode = 4;
        }
    }
    if (neck_mode == 0) {
        return;
    }

    uint32_t dt_pose = 0u;
    if (!same_track) {
        st_clear_work(s);
        s->generation    = eff_gen;
        s->b1_cont_seq   = cur_b1_cont;
        s->gid           = gid;
        s->head_cx_q6    = head_cx_q6;
        s->head_cy_q6    = head_cy_q6;
        s->head_h_q6     = H;
        s->torso_cx_q6   = torso_cx_q6;
        s->torso_cy_q6   = torso_cy_q6;
        s->has_torso_ref = has_torso_ref ? 1u : 0u;
        s->has_head_box  = 1u;
    } else {
        dt_pose = (s->pos_fid != 0u) ? (frame_id - s->pos_fid)
                : ((s->last_pose_fid != 0u) ? (frame_id - s->last_pose_fid) : 0u);
        int32_t hdx = head_cx_q6 - s->head_cx_q6;
        int32_t hdy = head_cy_q6 - s->head_cy_q6;
        int use_td = (has_torso_ref && s->has_torso_ref) ? 1 : 0;
        int32_t tdx = use_td ? (torso_cx_q6 - s->torso_cx_q6) : 0;
        int32_t tdy = use_td ? (torso_cy_q6 - s->torso_cy_q6) : 0;
        s->head_h_q6 = H;

        if (st_hypot(hdx, hdy) > st_scale_pct(H, 135)) {
            s->joint_meas_mask = 0u;
            for (uint32_t i = 0u; i < P18_STICK_JOINTS; ++i) {
                s->joint_valid[i]       = 0u;
                s->joint_fid[i]         = 0u;
                s->joint_rel_v_q6[i][0] = 0;
                s->joint_rel_v_q6[i][1] = 0;
            }
            dt_pose = 0u;
        } else {
            /* Step 1: Strictly expire joints exceeding their real frame-age TTL BEFORE propagation! */
            for (uint32_t i = 5u; i < P18_STICK_JOINTS; ++i) {
                if (!s->joint_valid[i]) continue;
                if (st_joint_expired(frame_id, s->joint_fid[i], i, hz)) {
                    s->joint_valid[i]       = 0u;
                    s->joint_fid[i]         = 0u;
                    s->joint_rel_v_q6[i][0] = 0;
                    s->joint_rel_v_q6[i][1] = 0;
                    s->joint_meas_mask     &= ~(1u << i);
                }
            }
            /* Step 2: Propagate surviving joints with 3-zone motion compensation */
            if (dt_pose > 0u) {
                st_propagate_3zone(s, hdx, hdy, tdx, tdy, use_td, H, dt_pose);
            }
        }
        s->head_cx_q6    = head_cx_q6;
        s->head_cy_q6    = head_cy_q6;
        s->torso_cx_q6   = torso_cx_q6;
        s->torso_cy_q6   = torso_cy_q6;
        s->has_torso_ref = has_torso_ref ? 1u : 0u;
        if (cur_b1_cont != 0u) s->b1_cont_seq = cur_b1_cont;
    }

    s->generation        = eff_gen;
    s->last_pose_fid     = frame_id;
    s->pos_fid           = frame_id;
    s->has_measured_head = has_measured_head ? 1u : 0u;

    /* Whole-Chain Coherent Side-Flip Resolver (e5-R12 stick_flow.py):
     * Preserve anatomical L/R channels by default (so a crossed wrist NEVER flips on its own),
     * and swap an upper (5..10) or lower (11..16) bilateral chain ONLY when >=3 bilaterally
     * present links (including a root shoulder/hip) collectively match flipped history by >0.22*H/link! */
    static const uint8_t k_roots[2] = { 5u, 11u };
    for (uint32_t ri = 0u; ri < 2u; ++ri) {
        uint32_t root = k_roots[ri];
        if (!(((m_ok[root] || fb_ok[root]) == (m_ok[root + 1u] || fb_ok[root + 1u])) &&
              ((m_ok[root + 2u] || fb_ok[root + 2u]) == (m_ok[root + 3u] || fb_ok[root + 3u])) &&
              ((m_ok[root + 4u] || fb_ok[root + 4u]) == (m_ok[root + 5u] || fb_ok[root + 5u])))) {
            continue;
        }
        uint32_t n_links = 0u;
        int has_root_link = 0;
        int64_t keep_err = 0, flip_err = 0;
        for (uint32_t k = root; k < root + 6u; ++k) {
            uint32_t pair_base = ((k & 1u) != 0u) ? k : (k - 1u);
            uint32_t opp = 2u * pair_base + 1u - k;
            if (!s->joint_valid[k] ||
                !(m_ok[pair_base] || fb_ok[pair_base]) ||
                !(m_ok[pair_base + 1u] || fb_ok[pair_base + 1u])) {
                continue;
            }
            if (k <= root + 1u) has_root_link = 1;
            n_links++;
            keep_err += (int64_t)st_hypot((int32_t)in_xy[k][0]   - (int32_t)s->joint_xy_q6[k][0],
                                          (int32_t)in_xy[k][1]   - (int32_t)s->joint_xy_q6[k][1]);
            flip_err += (int64_t)st_hypot((int32_t)in_xy[opp][0] - (int32_t)s->joint_xy_q6[k][0],
                                          (int32_t)in_xy[opp][1] - (int32_t)s->joint_xy_q6[k][1]);
        }
        if (n_links >= 3u && has_root_link &&
            flip_err * 100 + (int64_t)n_links * (int64_t)H * 22 < keep_err * 100) {
            for (uint32_t k = root; k < root + 6u; k += 2u) {
                if (!(m_ok[k] || fb_ok[k]) || !(m_ok[k + 1u] || fb_ok[k + 1u])) continue;
                int16_t tx = in_xy[k][0], ty = in_xy[k][1];
                in_xy[k][0] = in_xy[k + 1u][0]; in_xy[k][1] = in_xy[k + 1u][1];
                in_xy[k + 1u][0] = tx;          in_xy[k + 1u][1] = ty;
                uint16_t tc = in_conf[k];
                in_conf[k] = in_conf[k + 1u];
                in_conf[k + 1u] = tc;
                uint16_t tv = in_vis[k];
                in_vis[k] = in_vis[k + 1u];
                in_vis[k + 1u] = tv;
                uint8_t tm = m_ok[k];
                m_ok[k] = m_ok[k + 1u];
                m_ok[k + 1u] = tm;
                uint8_t tfb = fb_ok[k];
                fb_ok[k] = fb_ok[k + 1u];
                fb_ok[k + 1u] = tfb;
            }
        }
    }

    /* Lower-Limb Physically-Impossible Double-X Uncrosser:
     * Only uncrosses knees (13<->14) when BOTH thighs (11->13 x 12->14) AND shins (13->15 x 14->16)
     * simultaneously intersect (single-pair knee channel swap while hips & ankles kept true sides).
     * Never alters single cross-steps or crossed arms! */
    if ((m_ok[11] || fb_ok[11]) && (m_ok[12] || fb_ok[12]) &&
        (m_ok[13] || fb_ok[13]) && (m_ok[14] || fb_ok[14]) &&
        (m_ok[15] || fb_ok[15]) && (m_ok[16] || fb_ok[16]) &&
        st_hypot((int32_t)in_xy[11][0] - (int32_t)in_xy[12][0],
                 (int32_t)in_xy[11][1] - (int32_t)in_xy[12][1]) >= st_scale_pct(H, 18) &&
        st_hypot((int32_t)in_xy[13][0] - (int32_t)in_xy[14][0],
                 (int32_t)in_xy[13][1] - (int32_t)in_xy[14][1]) >= st_scale_pct(H, 18) &&
        st_hypot((int32_t)in_xy[15][0] - (int32_t)in_xy[16][0],
                 (int32_t)in_xy[15][1] - (int32_t)in_xy[16][1]) >= st_scale_pct(H, 18)) {
        int thigh_x = st_segments_intersect_q6(
            (int32_t)in_xy[11][0], (int32_t)in_xy[11][1], (int32_t)in_xy[13][0], (int32_t)in_xy[13][1],
            (int32_t)in_xy[12][0], (int32_t)in_xy[12][1], (int32_t)in_xy[14][0], (int32_t)in_xy[14][1]);
        int shin_x = st_segments_intersect_q6(
            (int32_t)in_xy[13][0], (int32_t)in_xy[13][1], (int32_t)in_xy[15][0], (int32_t)in_xy[15][1],
            (int32_t)in_xy[14][0], (int32_t)in_xy[14][1], (int32_t)in_xy[16][0], (int32_t)in_xy[16][1]);
        if (thigh_x && shin_x) {
            int16_t tx = in_xy[13][0], ty = in_xy[13][1];
            in_xy[13][0] = in_xy[14][0]; in_xy[13][1] = in_xy[14][1];
            in_xy[14][0] = tx;           in_xy[14][1] = ty;
            uint16_t tc = in_conf[13]; in_conf[13] = in_conf[14]; in_conf[14] = tc;
            uint16_t tv = in_vis[13];  in_vis[13]  = in_vis[14];  in_vis[14]  = tv;
            uint8_t tm  = m_ok[13];    m_ok[13]    = m_ok[14];    m_ok[14]    = tm;
            uint8_t tfb = fb_ok[13];   fb_ok[13]   = fb_ok[14];   fb_ok[14]   = tfb;
        }
    }

    /* Extract true anatomical Left/Right joints (ZERO screen-X sorting!) + P99 bone-length & cascade validation */
    uint8_t  q_has[P18_STICK_JOINTS];
    uint8_t  q_is_meas[P18_STICK_JOINTS];
    uint16_t q_conf[P18_STICK_JOINTS];
    int32_t  q_xy[P18_STICK_JOINTS][2];
    for (uint32_t i = 0u; i < P18_STICK_JOINTS; ++i) {
        q_has[i] = 0u; q_is_meas[i] = 0u; q_conf[i] = 0u; q_xy[i][0] = 0; q_xy[i][1] = 0;
    }

    if (neck_mode >= 1 && neck_mode <= 3) {
        q_has[17]     = 1u;
        q_is_meas[17] = (neck_mode == 1) ? 1u : 0u;
        q_conf[17]    = (neck_mode == 1) ? in_conf[17]
                      : (neck_mode == 2) ? (uint16_t)(((uint32_t)in_conf[5] + (uint32_t)in_conf[6]) / 2u)
                      : (has_5 ? in_conf[5] : in_conf[6]);
        q_xy[17][0]   = nx;
        q_xy[17][1]   = ny;
    }

    /* Validate shoulders (5=LSho, 6=RSho): Neck->Sho <= 1.25*H, Sho-Sho <= 1.95*H, step <= 1.10*H */
    for (uint32_t j = 5u; j <= 6u; ++j) {
        if (!m_ok[j] && !fb_ok[j]) continue;
        int32_t sx = (int32_t)in_xy[j][0], sy = (int32_t)in_xy[j][1];
        int ok = q_has[17]
               ? (st_hypot(sx - q_xy[17][0], sy - q_xy[17][1]) <= st_scale_pct(H, 125))
               : (st_hypot(sx - head_cx_q6, sy - head_cy_q6) <= st_scale_pct(H, 210));
        if (ok && s->joint_valid[j] && dt_pose > 0u &&
            st_hypot(sx - (int32_t)s->joint_xy_q6[j][0], sy - (int32_t)s->joint_xy_q6[j][1]) > st_scale_pct(H, 110)) {
            ok = 0;
        }
        if (ok) {
            q_has[j]     = 1u;
            q_is_meas[j] = m_ok[j];
            q_conf[j]    = m_ok[j] ? in_conf[j] : (uint16_t)(in_vis[j] >> 1u);
            q_xy[j][0]   = sx;
            q_xy[j][1]   = sy;
        }
    }
    if (q_has[5] && q_has[6] && st_hypot(q_xy[5][0] - q_xy[6][0], q_xy[5][1] - q_xy[6][1]) > st_scale_pct(H, 195)) {
        uint32_t drop = (q_conf[5] >= q_conf[6]) ? 6u : 5u;
        q_has[drop] = 0u;
    }
    /* Keep reliable measured Neck(17); only replace with shoulder midpoint if Neck(17) was unmeasured or outlier */
    if (q_has[5] && q_has[6] && (!q_is_meas[17] ||
        st_hypot(q_xy[17][0] - (q_xy[5][0] + q_xy[6][0]) / 2,
                 q_xy[17][1] - (q_xy[5][1] + q_xy[6][1]) / 2) > st_scale_pct(H, 60))) {
        q_has[17]   = 1u;
        q_xy[17][0] = (q_xy[5][0] + q_xy[6][0]) / 2;
        q_xy[17][1] = (q_xy[5][1] + q_xy[6][1]) / 2;
    }

    /* Validate hips (11=LHip, 12=RHip): Neck->Hip <= 3.25*H, Hip-Hip <= 1.55*H, step <= 1.10*H */
    for (uint32_t j = 11u; j <= 12u; ++j) {
        if (!m_ok[j] && !fb_ok[j]) continue;
        int32_t hx = (int32_t)in_xy[j][0], hy = (int32_t)in_xy[j][1];
        int ok = q_has[17]
               ? (st_hypot(hx - q_xy[17][0], hy - q_xy[17][1]) <= st_scale_pct(H, 325) &&
                  hy >= q_xy[17][1] - st_scale_pct(H, 15))
               : (st_hypot(hx - head_cx_q6, hy - head_cy_q6) <= st_scale_pct(H, 410) &&
                  hy >= head_cy_q6 + st_scale_pct(H, 50));
        if (ok && s->joint_valid[j] && dt_pose > 0u &&
            st_hypot(hx - (int32_t)s->joint_xy_q6[j][0], hy - (int32_t)s->joint_xy_q6[j][1]) > st_scale_pct(H, 110)) {
            ok = 0;
        }
        if (ok) {
            q_has[j]     = 1u;
            q_is_meas[j] = m_ok[j];
            q_conf[j]    = m_ok[j] ? in_conf[j] : (uint16_t)(in_vis[j] >> 1u);
            q_xy[j][0]   = hx;
            q_xy[j][1]   = hy;
        }
    }
    if (q_has[11] && q_has[12] && st_hypot(q_xy[11][0] - q_xy[12][0], q_xy[11][1] - q_xy[12][1]) > st_scale_pct(H, 155)) {
        uint32_t drop = (q_conf[11] >= q_conf[12]) ? 12u : 11u;
        q_has[drop] = 0u;
    }

    /* Validate limb chains in topological parent->child order:
     *   Left arm: 5 -> 7 (<=2.20*H) -> 9 (<=2.00*H)
     *   Right arm: 6 -> 8 (<=2.20*H) -> 10 (<=2.00*H)
     *   Left leg: 11 -> 13 (<=2.70*H) -> 15 (<=2.80*H)
     *   Right leg: 12 -> 14 (<=2.70*H) -> 16 (<=2.80*H)
     * Includes cross-frame anti-steal jump filter (>1.35*H single-step jump with conf < 0.55 rejected). */
    static const uint8_t k_chain[8][2] = {
        {7u, 5u}, {8u, 6u}, {9u, 7u}, {10u, 8u},
        {13u, 11u}, {14u, 12u}, {15u, 13u}, {16u, 14u}
    };
    static const int32_t k_chain_cap_pct[8] = {
        220, 220, 200, 200, 270, 270, 280, 280
    };
    for (uint32_t ci = 0u; ci < 8u; ++ci) {
        uint32_t j = k_chain[ci][0], p = k_chain[ci][1];
        if (!m_ok[j] && !fb_ok[j]) continue;
        int p_live = q_has[p] || s->joint_valid[p];
        if (!p_live) continue; /* Parent cascade: block floating child! */
        int32_t px = q_has[p] ? q_xy[p][0] : (int32_t)s->joint_xy_q6[p][0];
        int32_t py = q_has[p] ? q_xy[p][1] : (int32_t)s->joint_xy_q6[p][1];
        int32_t jx = (int32_t)in_xy[j][0], jy = (int32_t)in_xy[j][1];
        if (st_hypot(jx - px, jy - py) > st_scale_pct(H, k_chain_cap_pct[ci])) {
            continue;
        }
        /* Unconditional cross-frame anti-steal jump gate (>1.80*H moving limb jump rejected, matching Stick.step) */
        if (s->joint_valid[j] && dt_pose > 0u) {
            int32_t jump = st_hypot(jx - (int32_t)s->joint_xy_q6[j][0],
                                    jy - (int32_t)s->joint_xy_q6[j][1]);
            if (jump > st_scale_pct(H, 180)) {
                continue;
            }
        }
        q_has[j]     = 1u;
        q_is_meas[j] = m_ok[j];
        q_conf[j]    = m_ok[j] ? in_conf[j] : (uint16_t)(in_vis[j] >> 1u);
        q_xy[j][0]   = jx;
        q_xy[j][1]   = jy;
    }

    /* Suppress phantom same-leg double-peak knees (e.g. 51295/leader f120 where 13 & 14 both fire on
     * the same right thigh |dx|<=0.12*H while ankles 15 & 16 span both legs and either shins cross OR
     * one thigh intersects the opposite shin 11->13 x 14->16 / 12->14 x 13->15): */
    if (q_has[13] && q_has[14] &&
        st_abs64((int64_t)q_xy[13][0] - (int64_t)q_xy[14][0]) <= st_scale_pct(H, 12) &&
        st_abs64((int64_t)q_xy[13][1] - (int64_t)q_xy[14][1]) <= st_scale_pct(H, 95)) {
        int same_leg_cross = (q_has[15] && q_has[16] &&
                              st_hypot(q_xy[15][0] - q_xy[16][0], q_xy[15][1] - q_xy[16][1]) >= st_scale_pct(H, 55) &&
                              (st_segments_intersect_q6(q_xy[13][0], q_xy[13][1], q_xy[15][0], q_xy[15][1],
                                                        q_xy[14][0], q_xy[14][1], q_xy[16][0], q_xy[16][1]) ||
                               (q_has[11] && st_segments_intersect_q6(q_xy[11][0], q_xy[11][1], q_xy[13][0], q_xy[13][1],
                                                                      q_xy[14][0], q_xy[14][1], q_xy[16][0], q_xy[16][1])) ||
                               (q_has[12] && st_segments_intersect_q6(q_xy[12][0], q_xy[12][1], q_xy[14][0], q_xy[14][1],
                                                                      q_xy[13][0], q_xy[13][1], q_xy[15][0], q_xy[15][1]))));
        if (same_leg_cross) {
            uint32_t drop;
            if (s->joint_valid[13] && s->joint_valid[14]) {
                int32_t d13 = st_hypot(q_xy[13][0] - (int32_t)s->joint_xy_q6[13][0],
                                       q_xy[13][1] - (int32_t)s->joint_xy_q6[13][1]);
                int32_t d14 = st_hypot(q_xy[14][0] - (int32_t)s->joint_xy_q6[14][0],
                                       q_xy[14][1] - (int32_t)s->joint_xy_q6[14][1]);
                if (d14 > d13 + st_scale_pct(H, 25)) {
                    drop = 14u;
                } else if (d13 > d14 + st_scale_pct(H, 25)) {
                    drop = 13u;
                } else {
                    drop = (q_conf[13] >= q_conf[14]) ? 14u : 13u;
                }
            } else {
                drop = (q_conf[13] >= q_conf[14]) ? 14u : 13u;
            }
            uint32_t keep_k   = (drop == 13u) ? 14u : 13u;
            uint32_t keep_ank = keep_k + 2u;
            uint32_t drop_ank = drop + 2u;
            q_has[drop] = 0u;
            /* Keep opposite ankle measurement if tracked knee on that side is valid & uncrossed! */
            int keep_opp_ank = 0;
            if (s->joint_valid[drop] && q_has[drop_ank]) {
                int32_t pkx = (int32_t)s->joint_xy_q6[drop][0];
                int32_t pky = (int32_t)s->joint_xy_q6[drop][1];
                if (st_hypot(q_xy[drop_ank][0] - pkx, q_xy[drop_ank][1] - pky) <= st_scale_pct(H, 280) &&
                    (!q_has[keep_ank] ||
                     !st_segments_intersect_q6(q_xy[keep_k][0], q_xy[keep_k][1], q_xy[keep_ank][0], q_xy[keep_ank][1],
                                               pkx, pky, q_xy[drop_ank][0], q_xy[drop_ank][1]))) {
                    keep_opp_ank = 1;
                }
            }
            if (!keep_opp_ank) {
                q_has[drop_ank] = 0u;
            }
        }
    }

    /* Snapshot pre-commit propagated hip/knee state so post-commit lower-limb uncrosser can distinguish
     * a single-pair hip channel flip (11<->12) above uncrossed parallel shins from a real cross-step! */
    uint8_t prev_leg_valid[4];
    int16_t prev_leg_xy[4][2];
    for (uint32_t li = 0u; li < 4u; ++li) {
        uint32_t lj = 11u + li;
        prev_leg_valid[li] = s->joint_valid[lj];
        prev_leg_xy[li][0] = s->joint_xy_q6[lj][0];
        prev_leg_xy[li][1] = s->joint_xy_q6[lj][1];
    }

    /* Commit validated joints with 100% zero-lag fresh measurement pass-through */
    int32_t vel_cap = st_max(32, st_scale_pct(H, 35));
    static const int8_t k_parent_of[P18_STICK_JOINTS] = {
        -1, -1, -1, -1, -1,
        17, 17,  5,  6,  7,  8,
        17, 17, 11, 12, 13, 14,
        -1, -1
    };

    for (uint32_t i = 5u; i <= 17u; ++i) {
        if (!q_has[i]) continue;
        int32_t nx_i = q_xy[i][0], ny_i = q_xy[i][1];
        if (s->joint_valid[i] && dt_pose > 0u && q_is_meas[i]) {
            int32_t ox_i = (int32_t)s->joint_xy_q6[i][0];
            int32_t oy_i = (int32_t)s->joint_xy_q6[i][1];
            int32_t vx = (nx_i - ox_i) / (int32_t)st_min((int32_t)dt_pose, 8);
            int32_t vy = (ny_i - oy_i) / (int32_t)st_min((int32_t)dt_pose, 8);
            s->joint_rel_v_q6[i][0] = st_sat_i16(st_clamp(vx, -vel_cap, vel_cap));
            s->joint_rel_v_q6[i][1] = st_sat_i16(st_clamp(vy, -vel_cap, vel_cap));
        } else {
            s->joint_rel_v_q6[i][0] = 0;
            s->joint_rel_v_q6[i][1] = 0;
        }
        s->joint_xy_q6[i][0] = (int16_t)st_clamp(nx_i, -64 * 64, 448 * 64);
        s->joint_xy_q6[i][1] = (int16_t)st_clamp(ny_i, -64 * 64, 320 * 64);
        s->joint_conf[i]     = q_conf[i];
        s->joint_valid[i]    = 1u;

        /* Genuine measured peaks refresh joint_fid to full frame_id and enable SAD patch seeding.
         * DP-validated fallback points get a bounded 100 ms remaining TTL lease (never regressing a
         * fresher measured joint_fid) and clear joint_meas_mask so SAD never seeds on regression! */
        if (q_is_meas[i]) {
            s->joint_fid[i] = frame_id;
            s->joint_meas_mask |= (1u << i);
        } else if (i == 17u && ((q_has[5] && q_is_meas[5]) || (q_has[6] && q_is_meas[6]))) {
            s->joint_fid[17] = frame_id;
            s->joint_meas_mask &= ~(1u << 17u);
        } else {
            uint32_t ttl_i = st_joint_ttl_ms(i);
            uint32_t back = (ttl_i > (uint32_t)P18_STICK_TTL_TIP_MS)
                          ? (uint32_t)(((uint64_t)(ttl_i - (uint32_t)P18_STICK_TTL_TIP_MS) * (uint64_t)hz) / 1000u)
                          : 0u;
            uint32_t fb_fid = (frame_id > back + 1u) ? (frame_id - back) : 1u;
            if (s->joint_fid[i] == 0u ||
                (uint32_t)(fb_fid - s->joint_fid[i]) < UINT32_C(0x80000000)) {
                s->joint_fid[i] = fb_fid;
            }
            s->joint_meas_mask &= ~(1u << i);
        }
    }

    /* Prune 2D <= 0.12*H bilateral collapses in state (preferring fresher joint_fid, then higher conf)
     * BEFORE parent->child cascade so collapsed duplicate joints never propagate or leave orphan tips! */
    {
        static const uint8_t k_ovl_pairs[6] = { 5u, 7u, 9u, 11u, 13u, 15u };
        int32_t ovl_q6 = st_scale_pct(H, 12);
        for (uint32_t pi = 0u; pi < 6u; ++pi) {
            uint32_t a = k_ovl_pairs[pi], b = a + 1u;
            if (!s->joint_valid[a] || !s->joint_valid[b]) continue;
            if (st_hypot((int32_t)s->joint_xy_q6[a][0] - (int32_t)s->joint_xy_q6[b][0],
                         (int32_t)s->joint_xy_q6[a][1] - (int32_t)s->joint_xy_q6[b][1]) <= ovl_q6) {
                uint32_t age_a = frame_id - s->joint_fid[a];
                uint32_t age_b = frame_id - s->joint_fid[b];
                uint32_t drop;
                if (age_a != age_b) {
                    drop = (age_a > age_b) ? a : b; /* Always drop older held joint vs fresher measurement! */
                } else {
                    drop = (s->joint_conf[a] >= s->joint_conf[b]) ? b : a;
                }
                s->joint_valid[drop]       = 0u;
                s->joint_fid[drop]         = 0u;
                s->joint_rel_v_q6[drop][0] = 0;
                s->joint_rel_v_q6[drop][1] = 0;
                s->joint_meas_mask        &= ~(1u << drop);
                /* Enforce immediate child cascade if dropped joint is shoulder/elbow/hip/knee */
                if (pi == 0u || pi == 1u || pi == 3u || pi == 4u) {
                    uint32_t ch1 = drop + 2u;
                    s->joint_valid[ch1] = 0u;
                    s->joint_fid[ch1]   = 0u;
                    s->joint_meas_mask &= ~(1u << ch1);
                    if (pi == 0u || pi == 3u) {
                        uint32_t ch2 = drop + 4u;
                        s->joint_valid[ch2] = 0u;
                        s->joint_fid[ch2]   = 0u;
                        s->joint_meas_mask &= ~(1u << ch2);
                    }
                }
            }
        }
    }

    /* Enforce parent cascade after update so expired parents clear dependent children */
    for (uint32_t pass = 0u; pass < 2u; ++pass) {
        for (uint32_t i = 7u; i <= 16u; ++i) {
            int8_t par = k_parent_of[i];
            if (par >= 0 && s->joint_valid[i] && !s->joint_valid[(uint32_t)par]) {
                s->joint_valid[i]       = 0u;
                s->joint_fid[i]         = 0u;
                s->joint_rel_v_q6[i][0] = 0;
                s->joint_rel_v_q6[i][1] = 0;
                s->joint_meas_mask     &= ~(1u << i);
            }
        }
    }

    /* State-level Lower-Limb Single-Pair Uncrosser (handles mixed held+measured 6-point leg geometry):
     *   1) Double-X (both thighs & shins intersect): uncross knees 13<->14.
     *   2) Hip-only channel flip (shins 13->15 & 14->16 uncrossed on tracked sides while thighs cross):
     *      uncross hips 11<->12 ONLY when tracked knees kept their sides, hips flipped relative to
     *      tracked hip history, and swapping 11<->12 leaves ZERO lower-limb segment intersections! */
    if (s->joint_valid[11] && s->joint_valid[12] &&
        s->joint_valid[13] && s->joint_valid[14] &&
        s->joint_valid[15] && s->joint_valid[16] &&
        st_hypot((int32_t)s->joint_xy_q6[11][0] - (int32_t)s->joint_xy_q6[12][0],
                 (int32_t)s->joint_xy_q6[11][1] - (int32_t)s->joint_xy_q6[12][1]) >= st_scale_pct(H, 15) &&
        st_hypot((int32_t)s->joint_xy_q6[13][0] - (int32_t)s->joint_xy_q6[14][0],
                 (int32_t)s->joint_xy_q6[13][1] - (int32_t)s->joint_xy_q6[14][1]) >= st_scale_pct(H, 18) &&
        st_hypot((int32_t)s->joint_xy_q6[15][0] - (int32_t)s->joint_xy_q6[16][0],
                 (int32_t)s->joint_xy_q6[15][1] - (int32_t)s->joint_xy_q6[16][1]) >= st_scale_pct(H, 18)) {
        int32_t x11 = (int32_t)s->joint_xy_q6[11][0], y11 = (int32_t)s->joint_xy_q6[11][1];
        int32_t x12 = (int32_t)s->joint_xy_q6[12][0], y12 = (int32_t)s->joint_xy_q6[12][1];
        int32_t x13 = (int32_t)s->joint_xy_q6[13][0], y13 = (int32_t)s->joint_xy_q6[13][1];
        int32_t x14 = (int32_t)s->joint_xy_q6[14][0], y14 = (int32_t)s->joint_xy_q6[14][1];
        int32_t x15 = (int32_t)s->joint_xy_q6[15][0], y15 = (int32_t)s->joint_xy_q6[15][1];
        int32_t x16 = (int32_t)s->joint_xy_q6[16][0], y16 = (int32_t)s->joint_xy_q6[16][1];
        int thigh_x = st_segments_intersect_q6(x11, y11, x13, y13, x12, y12, x14, y14);
        int shin_x  = st_segments_intersect_q6(x13, y13, x15, y15, x14, y14, x16, y16);
        int mix_x   = st_segments_intersect_q6(x11, y11, x13, y13, x14, y14, x16, y16) ||
                      st_segments_intersect_q6(x12, y12, x14, y14, x13, y13, x15, y15);
        if (thigh_x && shin_x) {
            if (st_hypot(x11 - x14, y11 - y14) <= st_scale_pct(H, 275) &&
                st_hypot(x12 - x13, y12 - y13) <= st_scale_pct(H, 275) &&
                st_hypot(x14 - x15, y14 - y15) <= st_scale_pct(H, 285) &&
                st_hypot(x13 - x16, y13 - y16) <= st_scale_pct(H, 285)) {
                int16_t tx = s->joint_xy_q6[13][0], ty = s->joint_xy_q6[13][1];
                s->joint_xy_q6[13][0] = s->joint_xy_q6[14][0]; s->joint_xy_q6[13][1] = s->joint_xy_q6[14][1];
                s->joint_xy_q6[14][0] = tx;                    s->joint_xy_q6[14][1] = ty;
                uint16_t tc = s->joint_conf[13]; s->joint_conf[13] = s->joint_conf[14]; s->joint_conf[14] = tc;
                uint32_t tf = s->joint_fid[13];  s->joint_fid[13]  = s->joint_fid[14];  s->joint_fid[14]  = tf;
                int16_t vx = s->joint_rel_v_q6[13][0], vy = s->joint_rel_v_q6[13][1];
                s->joint_rel_v_q6[13][0] = s->joint_rel_v_q6[14][0]; s->joint_rel_v_q6[13][1] = s->joint_rel_v_q6[14][1];
                s->joint_rel_v_q6[14][0] = vx;                       s->joint_rel_v_q6[14][1] = vy;
                uint32_t m13 = (s->joint_meas_mask >> 13u) & 1u, m14 = (s->joint_meas_mask >> 14u) & 1u;
                s->joint_meas_mask = (s->joint_meas_mask & ~((1u << 13u) | (1u << 14u))) | (m14 << 13u) | (m13 << 14u);
            }
        } else if ((thigh_x || mix_x) && !shin_x &&
                   prev_leg_valid[0] && prev_leg_valid[1] &&
                   prev_leg_valid[2] && prev_leg_valid[3]) {
            int32_t keep_k_err = st_hypot(x13 - (int32_t)prev_leg_xy[2][0], y13 - (int32_t)prev_leg_xy[2][1]) +
                                 st_hypot(x14 - (int32_t)prev_leg_xy[3][0], y14 - (int32_t)prev_leg_xy[3][1]);
            int32_t swap_k_err = st_hypot(x14 - (int32_t)prev_leg_xy[2][0], y14 - (int32_t)prev_leg_xy[2][1]) +
                                 st_hypot(x13 - (int32_t)prev_leg_xy[3][0], y13 - (int32_t)prev_leg_xy[3][1]);
            int32_t keep_h_err = st_hypot(x11 - (int32_t)prev_leg_xy[0][0], y11 - (int32_t)prev_leg_xy[0][1]) +
                                 st_hypot(x12 - (int32_t)prev_leg_xy[1][0], y12 - (int32_t)prev_leg_xy[1][1]);
            int32_t swap_h_err = st_hypot(x12 - (int32_t)prev_leg_xy[0][0], y12 - (int32_t)prev_leg_xy[0][1]) +
                                 st_hypot(x11 - (int32_t)prev_leg_xy[1][0], y11 - (int32_t)prev_leg_xy[1][1]);
            int64_t prev_hdx = (int64_t)prev_leg_xy[0][0] - (int64_t)prev_leg_xy[1][0];
            int64_t cur_hdx  = (int64_t)x11 - (int64_t)x12;
            int hips_flipped = (swap_h_err < keep_h_err) || (prev_hdx * cur_hdx < 0);
            int knees_steady = (keep_k_err + st_scale_pct(H, 35) < swap_k_err);
            int clean_after  = !st_segments_intersect_q6(x12, y12, x13, y13, x11, y11, x14, y14) &&
                               !st_segments_intersect_q6(x12, y12, x13, y13, x14, y14, x16, y16) &&
                               !st_segments_intersect_q6(x11, y11, x14, y14, x13, y13, x15, y15) &&
                               st_hypot(x12 - x13, y12 - y13) <= st_scale_pct(H, 275) &&
                               st_hypot(x11 - x14, y11 - y14) <= st_scale_pct(H, 275);
            if (hips_flipped && knees_steady && clean_after) {
                int16_t tx = s->joint_xy_q6[11][0], ty = s->joint_xy_q6[11][1];
                s->joint_xy_q6[11][0] = s->joint_xy_q6[12][0]; s->joint_xy_q6[11][1] = s->joint_xy_q6[12][1];
                s->joint_xy_q6[12][0] = tx;                    s->joint_xy_q6[12][1] = ty;
                uint16_t tc = s->joint_conf[11]; s->joint_conf[11] = s->joint_conf[12]; s->joint_conf[12] = tc;
                uint32_t tf = s->joint_fid[11];  s->joint_fid[11]  = s->joint_fid[12];  s->joint_fid[12]  = tf;
                uint32_t m11 = (s->joint_meas_mask >> 11u) & 1u, m12 = (s->joint_meas_mask >> 12u) & 1u;
                s->joint_meas_mask = (s->joint_meas_mask & ~((1u << 11u) | (1u << 12u))) | (m12 << 11u) | (m11 << 12u);
                if (dt_pose > 0u) {
                    int32_t dt_div = st_min((int32_t)dt_pose, 8);
                    for (uint32_t hi = 0u; hi < 2u; ++hi) {
                        uint32_t hj = 11u + hi;
                        if (s->joint_fid[hj] == frame_id) {
                            int32_t vx = ((int32_t)s->joint_xy_q6[hj][0] - (int32_t)prev_leg_xy[hi][0]) / dt_div;
                            int32_t vy = ((int32_t)s->joint_xy_q6[hj][1] - (int32_t)prev_leg_xy[hi][1]) / dt_div;
                            s->joint_rel_v_q6[hj][0] = st_sat_i16(st_clamp(vx, -vel_cap, vel_cap));
                            s->joint_rel_v_q6[hj][1] = st_sat_i16(st_clamp(vy, -vel_cap, vel_cap));
                        } else {
                            s->joint_rel_v_q6[hj][0] = 0;
                            s->joint_rel_v_q6[hj][1] = 0;
                        }
                    }
                } else {
                    s->joint_rel_v_q6[11][0] = 0; s->joint_rel_v_q6[11][1] = 0;
                    s->joint_rel_v_q6[12][0] = 0; s->joint_rel_v_q6[12][1] = 0;
                }
            }
        }
    }

    /* Recompute synthetic mid_hip (18) from live hips (11, 12) inheriting OLDER parent fid */
    if (s->joint_valid[11] && s->joint_valid[12]) {
        s->joint_valid[18]    = 1u;
        s->joint_xy_q6[18][0] = (int16_t)(((int32_t)s->joint_xy_q6[11][0] + (int32_t)s->joint_xy_q6[12][0]) / 2);
        s->joint_xy_q6[18][1] = (int16_t)(((int32_t)s->joint_xy_q6[11][1] + (int32_t)s->joint_xy_q6[12][1]) / 2);
        s->joint_conf[18]     = (uint16_t)(((uint32_t)s->joint_conf[11] + (uint32_t)s->joint_conf[12]) / 2u);
        s->joint_fid[18]      = st_older_fid(frame_id, s->joint_fid[11], s->joint_fid[12]);
    } else {
        s->joint_valid[18] = 0u;
        s->joint_fid[18]   = 0u;
    }

    uint8_t any_j = 0u;
    for (uint32_t i = 5u; i < P18_STICK_JOINTS; ++i) {
        if (s->joint_valid[i]) { any_j = 1u; break; }
    }
    s->has_any_joint = any_j;
    if (!any_j) {
        st_clear_work(s);
        s->generation = eff_gen;
        st_publish_pose_locked(s);
        return;
    }

    s->render_token++;
    if (s->render_token == 0u) s->render_token = 1u;
    st_publish_pose_locked(s);
}

/* Legacy ABI wrapper used by show.c / edges.c / host unit tests */
void z8_pose18_stick_ingest_person(
    uint32_t                  generation,
    int32_t                   gid,
    uint32_t                  frame_id,
    int32_t                   head_cx_q6,
    int32_t                   head_cy_q6,
    int32_t                   head_h_q6,
    uint8_t                   has_measured_head,
    const z8_pose18_person_t *p_full_q6
) {
    z8_pose18_stick_ingest_person_ex(0u, generation, gid, frame_id, head_cx_q6, head_cy_q6, head_h_q6,
                                     0, 0, 0u, has_measured_head, p_full_q6);
}

/* ============================================================================
 * 648-Byte Pure-Integer 9x9 Y-Luma SAD Inter-Inference Limb Patch Tracker
 * ============================================================================ */

static const uint8_t k_sad_joints[8]  = { 7u, 8u, 9u, 10u, 13u, 14u, 15u, 16u };
static const uint8_t k_sad_parents[8] = { 5u, 6u, 7u,  8u, 11u, 12u, 13u, 14u };
static const int16_t k_sad_maxlen[8]  = { 218, 218, 215, 215, 265, 265, 258, 258 };

void z8_pose18_stick_seed_luma_y8(
    uint32_t       generation,
    int32_t        gid,
    uint32_t       frame_id,
    const uint8_t *y_384x256,
    uint32_t       y_stride
) {
    if (!y_384x256 || y_stride < 384u || !generation || gid < 0 || frame_id == 0u) return;
    uint64_t ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    if (((uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF))) != generation) return;
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl);
    p18_stick_state_t *s = st_work_ptr();
    p18_limb_sad_bank_t *sad = st_sad_ptr();
    if (eff_gen == 0u || s->generation != eff_gen || s->gid != gid || !s->has_head_box ||
        s->last_pose_fid != frame_id) {
        return;
    }

    p18_stick_b1_snap_t b1;
    int b1_rc = st_try_read_b1(&b1);
    if (b1_rc < 0) return;
    if (b1_rc == 1 && b1.generation == eff_gen) {
        if (b1.gid < 0 || b1.gid != gid || (s->b1_cont_seq != 0u && b1.cont_seq != s->b1_cont_seq)) {
            return;
        }
    }

    sad->generation     = eff_gen;
    sad->b1_cont_seq    = (b1_rc == 1 && b1.generation == eff_gen) ? b1.cont_seq : s->b1_cont_seq;
    sad->last_track_fid = frame_id;
    sad->gid            = gid;
    for (uint32_t slot = 0u; slot < 8u; ++slot) {
        sad->valid[slot]    = 0u;
        sad->seed_fid[slot] = 0u;
        uint32_t j = k_sad_joints[slot];
        uint32_t p = k_sad_parents[slot];
        if (!s->joint_valid[j] || s->joint_fid[j] != frame_id || ((s->joint_meas_mask >> j) & 1u) == 0u) continue;
        int32_t cx = ((int32_t)s->joint_xy_q6[j][0] + 32) >> 6;
        int32_t cy = ((int32_t)s->joint_xy_q6[j][1] + 32) >> 6;
        if (cx < 4 || cy < 4 || cx >= 380 || cy >= 252) {
            continue;
        }
        uint8_t pmin = 255u, pmax = 0u;
        uint8_t *dst = sad->patch[slot];
        uint32_t idx = 0u;
        for (int32_t dy = -4; dy <= 4; ++dy) {
            const uint8_t *row = y_384x256 + (uint32_t)(cy + dy) * y_stride + (uint32_t)(cx - 4);
            for (uint32_t dx = 0u; dx < 9u; ++dx) {
                uint8_t v = row[dx];
                if (v < pmin) pmin = v;
                if (v > pmax) pmax = v;
                dst[idx++] = v;
            }
        }
        if ((uint32_t)(pmax - pmin) < 16u) {
            continue;
        }
        sad->seed_fid[slot]      = frame_id;
        sad->seed_xy_q6[slot][0] = s->joint_xy_q6[j][0];
        sad->seed_xy_q6[slot][1] = s->joint_xy_q6[j][1];
        sad->seed_len_q6[slot]   = s->joint_valid[p]
            ? st_sat_i16(st_hypot((int32_t)s->joint_xy_q6[j][0] - (int32_t)s->joint_xy_q6[p][0],
                                  (int32_t)s->joint_xy_q6[j][1] - (int32_t)s->joint_xy_q6[p][1]))
            : 0;
        sad->valid[slot] = 1u;
    }
}

/* Pure-integer 9x9 SAD inter-inference limb update (NEVER refreshes joint_fid TTL!).
 * Returns number of moving limb joints refined via local image motion (0..8). */
int z8_pose18_stick_track_luma_y8(
    uint32_t       generation,
    int32_t        gid,
    uint32_t       frame_id,
    const uint8_t *y_384x256,
    uint32_t       y_stride
) {
    if (!y_384x256 || y_stride < 384u || !generation || gid < 0 || frame_id == 0u) return 0;
    uint64_t ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    if (((uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF))) != generation) return 0;
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl);
    p18_stick_state_t *s = st_work_ptr();
    p18_limb_sad_bank_t *sad = st_sad_ptr();
    if (eff_gen == 0u || s->generation != eff_gen || s->gid != gid || !s->has_head_box) return 0;
    if (sad->generation != eff_gen || sad->gid != gid) return 0;
    if (g_p18_worker_floor_gen == eff_gen && g_p18_worker_floor_fid != 0u &&
        (uint32_t)(g_p18_worker_floor_fid - frame_id) <= 4096u) {
        return 0;
    }
    if (s->last_pose_fid == 0u || (uint32_t)(frame_id - s->last_pose_fid) == 0u ||
        (uint32_t)(frame_id - s->last_pose_fid) >= 64u) {
        return 0;
    }
    uint32_t ref_track_fid = (sad->last_track_fid != 0u)
                           ? sad->last_track_fid
                           : s->last_pose_fid;
    uint32_t dt_track = frame_id - ref_track_fid;
    if (dt_track == 0u || dt_track >= 64u) {
        return 0; /* Reject duplicate or out-of-order frame_id! */
    }

    uint32_t hz = st_get_fid_hz();
    int32_t H = st_max(8 * 64, s->head_h_q6);
    int32_t r = st_clamp((H * 40 + 3200) / 6400, 3, 7);

    /* Hard continuity verification & alignment against latest B1 box before searching limb patches */
    p18_stick_b1_snap_t b1;
    int b1_rc = st_try_read_b1(&b1);
    if (b1_rc < 0) return 0;
    int aligned_to_b1 = 0;
    if (b1_rc == 1 && b1.generation == eff_gen) {
        if (b1.gid < 0 || b1.gid != gid ||
            (s->b1_cont_seq != 0u && b1.cont_seq != s->b1_cont_seq) ||
            (sad->b1_cont_seq != 0u && b1.cont_seq != sad->b1_cont_seq) ||
            (b1.release_fid != 0u && (uint32_t)(b1.release_fid - s->last_pose_fid) <= 4096u)) {
            sad->generation = 0u;
            return 0;
        }
        int32_t hdx = b1.head_cx_q6 - s->head_cx_q6;
        int32_t hdy = b1.head_cy_q6 - s->head_cy_q6;
        if (st_hypot(hdx, hdy) > st_scale_pct(H, 135)) {
            sad->generation = 0u;
            return 0;
        }
        int has_bt = ((b1.flags & 0x100u) != 0u);
        int use_td = (has_bt && s->has_torso_ref) ? 1 : 0;
        int32_t tdx = use_td ? (b1.torso_cx_q6 - s->torso_cx_q6) : 0;
        int32_t tdy = use_td ? (b1.torso_cy_q6 - s->torso_cy_q6) : 0;
        if (hdx != 0 || hdy != 0 || tdx != 0 || tdy != 0) {
            st_propagate_3zone(s, hdx, hdy, tdx, tdy, use_td, H, 1u);
        }
        s->head_cx_q6 = b1.head_cx_q6;
        s->head_cy_q6 = b1.head_cy_q6;
        if (has_bt) {
            s->torso_cx_q6   = b1.torso_cx_q6;
            s->torso_cy_q6   = b1.torso_cy_q6;
            s->has_torso_ref = 1u;
        }
        s->b1_cont_seq = b1.cont_seq;
        sad->b1_cont_seq = b1.cont_seq;
        aligned_to_b1 = 1;
    }

    sad->last_track_fid = frame_id;
    st_worker_note_watermark(generation, frame_id);

    int refined = 0;
    for (uint32_t slot = 0u; slot < 8u; ++slot) {
        uint32_t j = k_sad_joints[slot];
        uint32_t p = k_sad_parents[slot];
        if (!sad->valid[slot] || sad->seed_fid[slot] == 0u ||
            !s->joint_valid[j] || !s->joint_valid[p]) {
            continue;
        }
        if (st_joint_expired(frame_id, s->joint_fid[j], j, hz) ||
            st_joint_expired(frame_id, sad->seed_fid[slot], j, hz)) {
            s->joint_valid[j] = 0u;
            sad->valid[slot] = 0u;
            continue;
        }
        int32_t src_x_q6 = (int32_t)sad->seed_xy_q6[slot][0];
        int32_t src_y_q6 = (int32_t)sad->seed_xy_q6[slot][1];
        int32_t sx = (src_x_q6 + 32) >> 6;
        int32_t sy = (src_y_q6 + 32) >> 6;
        int32_t gx = ((int32_t)s->joint_xy_q6[j][0] + 32) >> 6;
        int32_t gy = ((int32_t)s->joint_xy_q6[j][1] + 32) >> 6;
        int32_t x0 = st_max(4, gx - r), x1 = st_min(379, gx + r);
        int32_t y0 = st_max(4, gy - r), y1 = st_min(251, gy + r);
        if (x1 < x0 || y1 < y0) continue;

        int32_t px_q6 = (int32_t)s->joint_xy_q6[p][0];
        int32_t py_q6 = (int32_t)s->joint_xy_q6[p][1];
        int32_t hi_max = st_scale_pct(H, k_sad_maxlen[slot]);
        int32_t prev_l = (sad->seed_len_q6[slot] > 0)
                       ? ((int32_t)sad->seed_len_q6[slot] + st_scale_pct(H, 55))
                       : hi_max;
        int32_t hi_q6  = st_min(hi_max, prev_l);
        int64_t hi2    = (int64_t)hi_q6 * (int64_t)hi_q6;

        const uint8_t *patch = sad->patch[slot];
        int32_t best_cost = 10000000, best_sad = 10000000;
        int32_t best_xq6 = 0, best_yq6 = 0;
        for (int32_t wy = y0; wy <= y1; ++wy) {
            int32_t cand_yq6 = src_y_q6 + (wy - sy) * 64;
            int64_t dy_p = (int64_t)cand_yq6 - (int64_t)py_q6;
            int64_t dy2  = dy_p * dy_p;
            if (dy2 > hi2) continue;
            int32_t pen_y = 32 * (int32_t)st_abs64((int64_t)wy - (int64_t)gy);
            for (int32_t wx = x0; wx <= x1; ++wx) {
                int32_t cand_xq6 = src_x_q6 + (wx - sx) * 64;
                int64_t dx_p = (int64_t)cand_xq6 - (int64_t)px_q6;
                if (dx_p * dx_p + dy2 > hi2) continue;
                int32_t pen = pen_y + 32 * (int32_t)st_abs64((int64_t)wx - (int64_t)gx);
                if (pen >= best_cost) continue;
                int32_t sad = 0;
                uint32_t pidx = 0u;
                for (int32_t ky = -4; ky <= 4; ++ky) {
                    const uint8_t *row = y_384x256 + (uint32_t)(wy + ky) * y_stride + (uint32_t)(wx - 4);
                    for (uint32_t kx = 0u; kx < 9u; ++kx) {
                        int32_t d = (int32_t)row[kx] - (int32_t)patch[pidx++];
                        sad += (d < 0) ? -d : d;
                    }
                    if (sad + pen >= best_cost) break;
                }
                int32_t cost = sad + pen;
                if (cost < best_cost) {
                    best_cost = cost;
                    best_sad  = sad;
                    best_xq6  = cand_xq6;
                    best_yq6  = cand_yq6;
                }
            }
        }
        if (best_sad <= 81 * 24) {
            int32_t old_xq6 = (int32_t)s->joint_xy_q6[j][0];
            int32_t old_yq6 = (int32_t)s->joint_xy_q6[j][1];
            s->joint_xy_q6[j][0] = (int16_t)st_clamp(best_xq6, -64 * 64, 448 * 64);
            s->joint_xy_q6[j][1] = (int16_t)st_clamp(best_yq6, -64 * 64, 320 * 64);
            /* Propagate elbow/knee SAD shift onto dependent wrist/ankle before wrist/ankle searches! */
            if (slot < 2u || (slot >= 4u && slot < 6u)) {
                uint32_t child = j + 2u;
                if (s->joint_valid[child]) {
                    s->joint_xy_q6[child][0] = (int16_t)st_clamp((int32_t)s->joint_xy_q6[child][0] + (best_xq6 - old_xq6), -64 * 64, 448 * 64);
                    s->joint_xy_q6[child][1] = (int16_t)st_clamp((int32_t)s->joint_xy_q6[child][1] + (best_yq6 - old_yq6), -64 * 64, 320 * 64);
                }
            }
            /* Refresh patch template from matched window so subpixel offset carries smoothly */
            int32_t mx = (best_xq6 + 32) >> 6;
            int32_t my = (best_yq6 + 32) >> 6;
            if (mx >= 4 && my >= 4 && mx < 380 && my < 252) {
                uint8_t *dst = sad->patch[slot];
                uint32_t idx = 0u;
                for (int32_t dy = -4; dy <= 4; ++dy) {
                    const uint8_t *row = y_384x256 + (uint32_t)(my + dy) * y_stride + (uint32_t)(mx - 4);
                    for (uint32_t dx = 0u; dx < 9u; ++dx) dst[idx++] = row[dx];
                }
                sad->seed_xy_q6[slot][0] = (int16_t)best_xq6;
                sad->seed_xy_q6[slot][1] = (int16_t)best_yq6;
            }
            refined++;
        }
    }

    if (refined > 0 || aligned_to_b1) {
        static const uint8_t k_ovl_pairs[6] = { 5u, 7u, 9u, 11u, 13u, 15u };
        int32_t ovl_q6 = st_scale_pct(H, 12);
        for (uint32_t pi = 0u; pi < 6u; ++pi) {
            uint32_t a = k_ovl_pairs[pi], b = a + 1u;
            if (!s->joint_valid[a] || !s->joint_valid[b]) continue;
            if (st_hypot((int32_t)s->joint_xy_q6[a][0] - (int32_t)s->joint_xy_q6[b][0],
                         (int32_t)s->joint_xy_q6[a][1] - (int32_t)s->joint_xy_q6[b][1]) <= ovl_q6) {
                uint32_t age_a = frame_id - s->joint_fid[a];
                uint32_t age_b = frame_id - s->joint_fid[b];
                uint32_t drop = (age_a != age_b) ? ((age_a > age_b) ? a : b)
                              : ((s->joint_conf[a] >= s->joint_conf[b]) ? b : a);
                s->joint_valid[drop] = 0u;
                if (pi == 0u || pi == 1u || pi == 3u || pi == 4u) {
                    s->joint_valid[drop + 2u] = 0u;
                    if (pi == 0u || pi == 3u) s->joint_valid[drop + 4u] = 0u;
                }
            }
        }
        if (!s->joint_valid[11] || !s->joint_valid[12]) s->joint_valid[18] = 0u;
        s->pos_fid = aligned_to_b1 ? b1.frame_id : frame_id;
        s->render_token++;
        if (s->render_token == 0u) s->render_token = 1u;
        st_publish_pose_locked(s);
    }
    return refined;
}

/* Single-owner serial People worker hook: copies full-frame 384x256 Y8 luma in 4x64 strips
 * (0 chroma lines read, 0 extra .bss) ONLY when SKEL_HUD is active and worker budget allows. */
int z8_pose18_stick_worker_luma_step(
    int32_t                  pri_gid,
    uint32_t                 frame_id,
    uint32_t                 ewma_tick_us,
    int                      did_pose,
    z8_pose18_room_fn        room_fn,
    z8_pose18_l0_snap_fn     snap_fn,
    z8_pose18_copy_strip_fn  copy_strip_fn
) {
    if (pri_gid < 0 || frame_id == 0u || ewma_tick_us > 29000u ||
        !room_fn || !snap_fn || !copy_strip_fn) {
        return 0;
    }
    uint64_t ctl = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    uint32_t raw_gen = (uint32_t)((ctl >> 8u) & UINT64_C(0xFFFFFFFF));
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl);
    if (raw_gen == 0u || eff_gen == 0u) return 0;

    p18_stick_state_t *s = st_work_ptr();
    p18_limb_sad_bank_t *sad = st_sad_ptr();
    if (!s->has_head_box || s->generation != eff_gen || s->gid != pri_gid) return 0;
    if (did_pose) {
        if (s->last_pose_fid != frame_id) return 0;
    } else {
        if (sad->generation != eff_gen || sad->gid != pri_gid) return 0;
        uint32_t ref_fid = (sad->last_track_fid != 0u) ? sad->last_track_fid : s->last_pose_fid;
        if (ref_fid == 0u || frame_id == ref_fid || (uint32_t)(frame_id - ref_fid) >= 64u) return 0;
    }

    uint8_t *y_buf = room_fn(1);
    if (!y_buf) return 0;

    uint32_t tap_seq = 0u, lw = 0u, lh = 0u, cfid = 0u;
    int32_t cw = 384, ch = 256;
    if (!snap_fn(&tap_seq, &lw, &lh, &cfid, &cw, &ch) || lw < 384u || lh < 256u) {
        return 0;
    }
    for (int32_t sy = 0; sy < 256; sy += 64) {
        uint32_t shold = 0u;
        if (!copy_strip_fn(tap_seq, 0, 0, (int32_t)lw, (int32_t)lh, 384u, 256u,
                           sy, 64, y_buf + (uint32_t)sy * 384u, (uint8_t *)0, &shold)) {
            return 0;
        }
    }
    if (did_pose) {
        z8_pose18_stick_seed_luma_y8(raw_gen, pri_gid, frame_id, y_buf, 384u);
        return 1;
    }
    return z8_pose18_stick_track_luma_y8(raw_gen, pri_gid, frame_id, y_buf, 384u);
}

/* ============================================================================
 * Lock-Free Snapshot Reader (Verifies ctl -> pose -> b1 -> ctl + per-joint TTL)
 * ============================================================================ */

static int st_read_snapshot(p18_stick_state_t *out) {
#ifndef Z8_POSE18_HOST_TEST
    if (z8_system_state() != Z8_SYSTEM_READY) return 0;
#endif
    uint64_t ctl1 = __atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE);
    uint32_t eff_gen = st_eff_gen_from_ctl(ctl1);
    if (eff_gen == 0u) {
        return 0;
    }

    int pose_ok = 0;
    for (uint32_t attempt = 0u; attempt < 3u; ++attempt) {
        uint32_t s1 = __atomic_load_n(&g_p18_stick_pose.seq, __ATOMIC_ACQUIRE);
        if (s1 == 0u || (s1 & 1u) != 0u) return 0;
        st_bytes_from_words(out, g_p18_stick_pose.words, sizeof(*out));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (s1 == __atomic_load_n(&g_p18_stick_pose.seq, __ATOMIC_ACQUIRE)) {
            pose_ok = (out->generation == eff_gen && out->gid >= 0 &&
                       out->has_head_box && out->has_any_joint && out->last_pose_fid != 0u) ? 1 : 0;
            break;
        }
    }
    if (!pose_ok) return 0;

    p18_stick_b1_snap_t b1;
    int b1_rc = st_try_read_b1(&b1);
    if (b1_rc < 0) {
        return 0; /* Fail closed if B1 is mid-publish */
    }
    uint32_t hz = st_get_fid_hz();

    if (b1_rc == 1 && b1.generation == eff_gen) {
        /* Enforce permanent continuity epoch: release, A->B->A switch, or >1.35*H jump never resurrects! */
        if (b1.gid < 0 || b1.gid != out->gid) {
            return 0;
        }
        if (out->b1_cont_seq != 0u && b1.cont_seq != out->b1_cont_seq) {
            return 0;
        }
        if (b1.release_fid != 0u && (uint32_t)(b1.release_fid - out->last_pose_fid) <= 4096u) {
            return 0;
        }
        if (out->b1_cont_seq != 0u && b1.epoch_first_fid != 0u &&
            out->last_pose_fid != b1.epoch_first_fid &&
            (uint32_t)(b1.epoch_first_fid - out->last_pose_fid) <= 4096u) {
            return 0;
        }

        uint32_t df_pose = b1.frame_id - out->last_pose_fid;
        if (df_pose < UINT32_C(0x80000000)) {
            if (st_fid_expired_ms(b1.frame_id, out->last_pose_fid, P18_STICK_TTL_BOX_MS, hz)) {
                return 0;
            }
            /* Expire individual joints by their real measured frame_id against b1.frame_id! */
            for (uint32_t i = 5u; i < P18_STICK_JOINTS; ++i) {
                if (!out->joint_valid[i]) continue;
                if (st_joint_expired(b1.frame_id, out->joint_fid[i], i, hz)) {
                    out->joint_valid[i] = 0u;
                }
            }
            /* Cascade parent expiry */
            static const uint8_t k_casc[8][2] = {
                {7u, 5u}, {8u, 6u}, {9u, 7u}, {10u, 8u},
                {13u, 11u}, {14u, 12u}, {15u, 13u}, {16u, 14u}
            };
            for (uint32_t k = 0u; k < 8u; ++k) {
                if (out->joint_valid[k_casc[k][0]] && !out->joint_valid[k_casc[k][1]]) {
                    out->joint_valid[k_casc[k][0]] = 0u;
                }
            }
            if (!out->joint_valid[11] || !out->joint_valid[12]) {
                out->joint_valid[18] = 0u;
            }

            uint8_t still_any = 0u;
            for (uint32_t i = 5u; i < P18_STICK_JOINTS; ++i) {
                if (out->joint_valid[i]) { still_any = 1u; break; }
            }
            if (!still_any) return 0;

            int32_t H = (72 * out->head_h_q6 + 28 * b1.head_h_q6 + 50) / 100;
            int32_t hdx = b1.head_cx_q6 - out->head_cx_q6;
            int32_t hdy = b1.head_cy_q6 - out->head_cy_q6;
            if (st_hypot(hdx, hdy) > st_scale_pct(H, 135)) {
                return 0;
            }
            int has_b1_torso = ((b1.flags & 0x100u) != 0u);
            int use_td = (has_b1_torso && out->has_torso_ref) ? 1 : 0;
            int32_t tdx = use_td ? (b1.torso_cx_q6 - out->torso_cx_q6) : 0;
            int32_t tdy = use_td ? (b1.torso_cy_q6 - out->torso_cy_q6) : 0;

            uint32_t pos_ref = (out->pos_fid != 0u) ? out->pos_fid : out->last_pose_fid;
            uint32_t df_pos  = b1.frame_id - pos_ref;
            if ((df_pos > 0u && df_pos < UINT32_C(0x80000000)) || hdx != 0 || hdy != 0 || tdx != 0 || tdy != 0) {
                st_propagate_3zone(out, hdx, hdy, tdx, tdy, use_td, H,
                                   (df_pos > 0u && df_pos < UINT32_C(0x80000000)) ? df_pos : 1u);
            }
            out->head_cx_q6 = b1.head_cx_q6;
            out->head_cy_q6 = b1.head_cy_q6;
            out->head_h_q6  = H;
            out->pos_fid    = b1.frame_id;
            uint32_t mh = b1.flags & 3u;
            if (mh <= 1u) {
                out->has_measured_head = (uint8_t)mh;
            }
            out->render_token = ((out->render_token * 4099u) ^ b1.token) & 0x00FFFFFFu;
            if (out->render_token == 0u) out->render_token = 1u;
        } else if ((out->last_pose_fid - b1.frame_id) > 16u) {
            return 0; /* Reject severely stale B1 snapshot lagging >16 frames behind Pose */
        }
    }

    /* Final control re-verification so an Off toggle mid-read never leaks 1 frame */
    if (__atomic_load_n(&g_p18_stick_ctl, __ATOMIC_ACQUIRE) != ctl1) {
        return 0;
    }
    return 1;
}

uint32_t z8_pose18_stick_status(void) {
    p18_stick_state_t snap;
    if (!st_read_snapshot(&snap)) return 0u;
    uint32_t tok = snap.render_token & 0x00FFFFFFu;
    if (tok == 0u) tok = 1u;
    return UINT32_C(0x20000000) | tok;
}

/* ============================================================================
 * Pure-Integer Anti-Aliased RGBA8888 Stick-Figure Rasterizer (DISPLAY.md)
 * ============================================================================ */

static inline void st_blend_px(
    uint8_t *rgba, int32_t cw, int32_t ch, int32_t x, int32_t y,
    uint8_t r, uint8_t g, uint8_t b, uint32_t a
) {
    if (x < 0 || y < 0 || x >= cw || y >= ch || a == 0u) return;
    uint8_t *p = rgba + ((uint32_t)y * (uint32_t)cw + (uint32_t)x) * 4u;
    uint32_t da = p[3];
    if (da == 0u || a >= 255u) {
        p[0] = r; p[1] = g; p[2] = b; p[3] = (uint8_t)st_min(255, (int32_t)a);
        return;
    }
    uint32_t inv = 255u - a;
    uint32_t out_a = a + (da * inv + 127u) / 255u;
    if (out_a == 0u) return;
    p[0] = (uint8_t)(((uint32_t)r * a * 255u + (uint32_t)p[0] * da * inv) / (out_a * 255u));
    p[1] = (uint8_t)(((uint32_t)g * a * 255u + (uint32_t)p[1] * da * inv) / (out_a * 255u));
    p[2] = (uint8_t)(((uint32_t)b * a * 255u + (uint32_t)p[2] * da * inv) / (out_a * 255u));
    p[3] = (uint8_t)st_min(255, (int32_t)out_a);
}

static void st_draw_seg_q4(
    uint8_t *rgba, int32_t cw, int32_t ch,
    int32_t x0_q4, int32_t y0_q4, int32_t x1_q4, int32_t y1_q4,
    int32_t half_w_q4, uint8_t r, uint8_t g, uint8_t b, uint8_t a
) {
    int32_t pad = ((half_w_q4 + 24) >> 4) + 1;
    int32_t px0 = st_max(0, (st_min(x0_q4, x1_q4) >> 4) - pad);
    int32_t py0 = st_max(0, (st_min(y0_q4, y1_q4) >> 4) - pad);
    int32_t px1 = st_min(cw - 1, (st_max(x0_q4, x1_q4) >> 4) + pad);
    int32_t py1 = st_min(ch - 1, (st_max(y0_q4, y1_q4) >> 4) + pad);

    int32_t vx = x1_q4 - x0_q4, vy = y1_q4 - y0_q4;
    int64_t len2 = (int64_t)vx * (int64_t)vx + (int64_t)vy * (int64_t)vy;
    int32_t outer_q4 = half_w_q4 + 16;

    for (int32_t py = py0; py <= py1; ++py) {
        int32_t cy_q4 = (py << 4) + 8;
        for (int32_t px = px0; px <= px1; ++px) {
            int32_t cx_q4 = (px << 4) + 8;
            int32_t wx = cx_q4 - x0_q4, wy = cy_q4 - y0_q4;
            int32_t nx_q4 = x0_q4, ny_q4 = y0_q4;
            if (len2 > 0) {
                int64_t dot = (int64_t)wx * (int64_t)vx + (int64_t)wy * (int64_t)vy;
                if (dot >= len2) {
                    nx_q4 = x1_q4; ny_q4 = y1_q4;
                } else if (dot > 0) {
                    nx_q4 = x0_q4 + (int32_t)((dot * (int64_t)vx) / len2);
                    ny_q4 = y0_q4 + (int32_t)((dot * (int64_t)vy) / len2);
                }
            }
            int32_t d_q4 = st_hypot(cx_q4 - nx_q4, cy_q4 - ny_q4);
            if (d_q4 >= outer_q4) continue;
            uint32_t eff_a = (d_q4 <= half_w_q4)
                           ? (uint32_t)a
                           : (((uint32_t)a * (uint32_t)(outer_q4 - d_q4)) >> 4u);
            st_blend_px(rgba, cw, ch, px, py, r, g, b, eff_a);
        }
    }
}

static void st_draw_oval_q4(
    uint8_t *rgba, int32_t cw, int32_t ch,
    int32_t cx_q4, int32_t cy_q4, int32_t rx_q4, int32_t ry_q4,
    int32_t half_w_q4, uint8_t r, uint8_t g, uint8_t b, uint8_t a
) {
    if (rx_q4 < 16 || ry_q4 < 16) return;
    int32_t pad = ((half_w_q4 + 24) >> 4) + 2;
    int32_t px0 = st_max(0, ((cx_q4 - rx_q4) >> 4) - pad);
    int32_t py0 = st_max(0, ((cy_q4 - ry_q4) >> 4) - pad);
    int32_t px1 = st_min(cw - 1, ((cx_q4 + rx_q4) >> 4) + pad);
    int32_t py1 = st_min(ch - 1, ((cy_q4 + ry_q4) >> 4) + pad);
    int32_t outer_q4 = half_w_q4 + 16;
    int32_t mean_r_q4 = (rx_q4 + ry_q4) >> 1;

    for (int32_t py = py0; py <= py1; ++py) {
        int32_t dy_q4 = ((py << 4) + 8) - cy_q4;
        int32_t ny_q10 = (int32_t)(((int64_t)dy_q4 * 1024) / ry_q4);
        for (int32_t px = px0; px <= px1; ++px) {
            int32_t dx_q4 = ((px << 4) + 8) - cx_q4;
            int32_t nx_q10 = (int32_t)(((int64_t)dx_q4 * 1024) / rx_q4);
            int32_t rad_q10 = st_hypot(nx_q10, ny_q10);
            int32_t d_q4 = (int32_t)(((int64_t)st_abs64((int64_t)rad_q10 - 1024) * mean_r_q4) >> 10);
            if (d_q4 >= outer_q4) continue;
            uint32_t eff_a = (d_q4 <= half_w_q4)
                           ? (uint32_t)a
                           : (((uint32_t)a * (uint32_t)(outer_q4 - d_q4)) >> 4u);
            st_blend_px(rgba, cw, ch, px, py, r, g, b, eff_a);
        }
    }
}

typedef struct st_view_map {
    int32_t  vw, vh;
    int32_t  off_x, off_y, act_w, act_h;
    uint8_t  transpose_mode; /* 0 = landscape, 1 = CCW90 (pose=1), 2 = CW90 (pose=2) */
} st_view_map_t;

static void st_build_view_map(uint32_t vw, uint32_t vh, uint8_t cam_pose, int og_3x2, st_view_map_t *m) {
    m->vw = (int32_t)vw;
    m->vh = (int32_t)vh;
    if (vw < vh) {
        m->transpose_mode = (cam_pose == 1u) ? 1u : 2u;
        int64_t lhs = (int64_t)vw * 384;
        int64_t rhs = (int64_t)vh * 256;
        m->act_w = (int32_t)vw;
        m->act_h = (int32_t)vh;
        m->off_x = 0;
        m->off_y = 0;
        if (st_abs64(lhs - rhs) * 50 > lhs) {
            if (lhs < rhs) {
                m->act_h = st_max(1, (int32_t)((lhs + 128) / 256));
                m->off_y = ((int32_t)vh - m->act_h) >> 1;
            } else {
                m->act_w = st_max(1, (int32_t)((rhs + 192) / 384));
                m->off_x = ((int32_t)vw - m->act_w) >> 1;
            }
        }
    } else {
        m->transpose_mode = 0u;
        int64_t lhs = (int64_t)vw * 256;
        int64_t rhs = (int64_t)vh * 384;
        m->act_w = (int32_t)vw;
        m->act_h = (int32_t)vh;
        m->off_x = 0;
        m->off_y = 0;
        if (!(og_3x2 && lhs < rhs) && st_abs64(lhs - rhs) * 50 > lhs) {
            if (lhs < rhs) {
                m->act_h = st_max(1, (int32_t)((lhs + 192) / 384));
                m->off_y = ((int32_t)vh - m->act_h) >> 1;
            } else {
                m->act_w = st_max(1, (int32_t)((rhs + 128) / 256));
                m->off_x = ((int32_t)vw - m->act_w) >> 1;
            }
        }
    }
}

static void st_project_q6_to_q4(const st_view_map_t *m, int32_t x_q6, int32_t y_q6,
                                int32_t *out_x_q4, int32_t *out_y_q4) {
    if (m->transpose_mode == 1u) {
        *out_x_q4 = (m->off_x << 4) + (int32_t)(((int64_t)y_q6 * m->act_w * 16) / (256 * 64));
        *out_y_q4 = (m->off_y << 4) + (int32_t)(((int64_t)(384 * 64 - x_q6) * m->act_h * 16) / (384 * 64));
    } else if (m->transpose_mode == 2u) {
        *out_x_q4 = (m->off_x << 4) + (int32_t)(((int64_t)(256 * 64 - y_q6) * m->act_w * 16) / (256 * 64));
        *out_y_q4 = (m->off_y << 4) + (int32_t)(((int64_t)x_q6 * m->act_h * 16) / (384 * 64));
    } else {
        *out_x_q4 = (m->off_x << 4) + (int32_t)(((int64_t)x_q6 * m->act_w * 16) / (384 * 64));
        *out_y_q4 = (m->off_y << 4) + (int32_t)(((int64_t)y_q6 * m->act_h * 16) / (256 * 64));
    }
}

static int st_compose_from_snap(
    const p18_stick_state_t *snap,
    uint32_t                 vw,
    uint32_t                 vh,
    uint8_t                  cam_pose,
    int                      og_3x2,
    uint8_t                 *buf,
    uint32_t                 cap,
    uint16_t                 out_rect[4],
    uint32_t                *out_bytes
) {
    if (!snap || !buf || !out_rect || !out_bytes || vw < 160u || vh < 120u) return 0;

    st_view_map_t vm;
    st_build_view_map(vw, vh, cam_pose, og_3x2, &vm);

    int32_t hcx_q4 = 0, hcy_q4 = 0;
    st_project_q6_to_q4(&vm, snap->head_cx_q6, snap->head_cy_q6, &hcx_q4, &hcy_q4);

    int32_t short_side = st_min(vm.act_w, vm.act_h);
    int32_t H_q4 = st_max(12 * 16, (int32_t)(((int64_t)snap->head_h_q6 * short_side * 16) / (256 * 64)));

    int32_t white_hw_q4 = st_clamp((18 * short_side + 540) / 1080, 11, 24);
    int32_t dark_hw_q4  = white_hw_q4 + st_max(10, (16 * short_side + 540) / 1080);
    int32_t jrad_q4     = st_clamp((96 * short_side + 540) / 1080, 48, 128);

    int32_t head_rx_q4  = st_max(48, (375 * H_q4 + 500) / 1000);
    int32_t head_ry_q4  = st_max(64, (500 * H_q4 + 500) / 1000);
    if (vm.transpose_mode == 0u && (cam_pose == 1u || cam_pose == 2u)) {
        int32_t t = head_rx_q4; head_rx_q4 = head_ry_q4; head_ry_q4 = t;
    }

    int32_t j_q4[P18_STICK_JOINTS][2];
    uint8_t j_ok[P18_STICK_JOINTS];
    for (uint32_t i = 0u; i < P18_STICK_JOINTS; ++i) {
        j_ok[i] = snap->joint_valid[i];
        if (j_ok[i]) {
            st_project_q6_to_q4(&vm, snap->joint_xy_q6[i][0], snap->joint_xy_q6[i][1],
                                &j_q4[i][0], &j_q4[i][1]);
        }
    }

    /* 2D Euclidean <= 0.12*H bilateral overlap hiding (draw-only: NEVER mutates L/R state!) */
    static const uint8_t k_pairs[6] = { 5u, 7u, 9u, 11u, 13u, 15u };
    int32_t ovl_thr_q4 = st_scale_pct(H_q4, 12);
    for (uint32_t pi = 0u; pi < 6u; ++pi) {
        uint32_t a = k_pairs[pi], b = a + 1u;
        if (!j_ok[a] || !j_ok[b]) continue;
        if (st_hypot(j_q4[a][0] - j_q4[b][0], j_q4[a][1] - j_q4[b][1]) <= ovl_thr_q4) {
            uint32_t hide = (snap->joint_conf[a] >= snap->joint_conf[b]) ? b : a;
            j_ok[hide] = 0u;
        }
    }

    /* Tight viewport-clipped bounding box around head ellipse + active joints */
    int32_t pad_px = ((jrad_q4 + dark_hw_q4) >> 4) + 6;
    int32_t min_x = (hcx_q4 - head_rx_q4) >> 4;
    int32_t max_x = ((hcx_q4 + head_rx_q4 + 15) >> 4);
    int32_t min_y = (hcy_q4 - head_ry_q4) >> 4;
    int32_t max_y = ((hcy_q4 + head_ry_q4 + 15) >> 4);
    for (uint32_t i = 5u; i < P18_STICK_JOINTS; ++i) {
        if (!j_ok[i]) continue;
        int32_t px = j_q4[i][0] >> 4, py = j_q4[i][1] >> 4;
        if (px < min_x) min_x = px;
        if (px > max_x) max_x = px;
        if (py < min_y) min_y = py;
        if (py > max_y) max_y = py;
    }
    int32_t rx0 = st_clamp(min_x - pad_px, 0, (int32_t)vw - 2);
    int32_t ry0 = st_clamp(min_y - pad_px, 0, (int32_t)vh - 2);
    int32_t rx1 = st_clamp(max_x + pad_px, rx0 + 2, (int32_t)vw);
    int32_t ry1 = st_clamp(max_y + pad_px, ry0 + 2, (int32_t)vh);
    int32_t rw  = (rx1 - rx0 + 1) & ~1;
    int32_t rh  = (ry1 - ry0 + 1) & ~1;
    if (rx0 + rw > (int32_t)vw) rw = (int32_t)vw - rx0;
    if (ry0 + rh > (int32_t)vh) rh = (int32_t)vh - ry0;
    if (rw < 8 || rh < 8) return 0;

    int32_t cw = rw, ch = rh;
    if (cw > P18_STICK_MAX_W) {
        ch = st_max(8, (ch * P18_STICK_MAX_W + (cw >> 1)) / cw);
        cw = P18_STICK_MAX_W;
    }
    if (ch > P18_STICK_MAX_H) {
        cw = st_max(8, (cw * P18_STICK_MAX_H + (ch >> 1)) / ch);
        ch = P18_STICK_MAX_H;
    }
    uint32_t img_bytes = (uint32_t)cw * (uint32_t)ch * 4u;
    if ((uint32_t)sizeof(p18_scene_img_hdr_t) + img_bytes > cap) return 0;

    p18_scene_img_hdr_t hdr = {
        (uint32_t)cw, (uint32_t)ch, (uint32_t)cw * 4u, 1u, (uint32_t)sizeof(p18_scene_img_hdr_t), 0u
    };
    const uint8_t *hp = (const uint8_t *)&hdr;
    for (size_t i = 0u; i < sizeof(hdr); ++i) buf[i] = hp[i];
    uint8_t *rgba = buf + sizeof(hdr);
    for (uint32_t i = 0u; i < img_bytes; ++i) rgba[i] = 0u;

    int32_t l_hcx = (int32_t)(((int64_t)(hcx_q4 - (rx0 << 4)) * cw) / rw);
    int32_t l_hcy = (int32_t)(((int64_t)(hcy_q4 - (ry0 << 4)) * ch) / rh);
    int32_t l_hrx = st_max(32, (int32_t)(((int64_t)head_rx_q4 * cw) / rw));
    int32_t l_hry = st_max(32, (int32_t)(((int64_t)head_ry_q4 * ch) / rh));
    int32_t l_H   = st_max(128, (int32_t)(((int64_t)H_q4 * ch) / rh));
    int32_t l_whw = st_max(9, (white_hw_q4 * cw + (rw >> 1)) / rw);
    int32_t l_dhw = st_max(l_whw + 8, (dark_hw_q4 * cw + (rw >> 1)) / rw);
    int32_t l_jr  = st_max(36, (jrad_q4 * cw + (rw >> 1)) / rw);
    int32_t l_cut = (l_jr * 11) / 12;

    int32_t lj[P18_STICK_JOINTS][2];
    for (uint32_t i = 5u; i < P18_STICK_JOINTS; ++i) {
        if (!j_ok[i]) continue;
        lj[i][0] = (int32_t)(((int64_t)(j_q4[i][0] - (rx0 << 4)) * cw) / rw);
        lj[i][1] = (int32_t)(((int64_t)(j_q4[i][1] - (ry0 << 4)) * ch) / rh);
    }

    /* Per-segment empirical P99 bone-length caps in % of l_H (replaces overly wide 360% uniform cap) */
    static const uint8_t k_segs[11][2] = {
        {5, 6}, {5, 7}, {7, 9}, {6, 8}, {8, 10},
        {11, 12}, {11, 13}, {13, 15}, {12, 14}, {14, 16}, {17, 18}
    };
    static const int16_t k_seg_max_pct[11] = {
        200, 230, 210, 230, 210,
        165, 280, 290, 280, 290, 340
    };
    static const uint8_t k_circles[8] = { 5, 6, 7, 8, 11, 12, 13, 14 };

    for (uint32_t pass = 0u; pass < 2u; ++pass) {
        uint8_t  cr = (pass == 0u) ?   8u : 249u;
        uint8_t  cg = (pass == 0u) ?  16u : 252u;
        uint8_t  cb = (pass == 0u) ?  29u : 255u;
        uint8_t  ca = (pass == 0u) ? 175u : 247u;
        int32_t  hw = (pass == 0u) ? l_dhw : l_whw;
        int32_t  jw = st_max(8, (hw * 3) / 4);
        int32_t  ew = st_max(8, (hw * 4) / 5);

        for (uint32_t si = 0u; si < 11u; ++si) {
            uint32_t a = k_segs[si][0], b = k_segs[si][1];
            if (!j_ok[a] || !j_ok[b]) continue;
            int32_t dx = lj[b][0] - lj[a][0];
            int32_t dy = lj[b][1] - lj[a][1];
            int32_t v  = st_hypot(dx, dy);
            if (v <= 28 || v >= st_scale_pct(l_H, k_seg_max_pct[si])) continue;
            int32_t cx = (v > 5 * 16) ? (int32_t)(((int64_t)l_cut * dx) / v) : st_scale_pct(dx, 12);
            int32_t cy = (v > 5 * 16) ? (int32_t)(((int64_t)l_cut * dy) / v) : st_scale_pct(dy, 12);
            int cut_a = (a != 9u && a != 10u && a != 15u && a != 16u && a != 17u && a != 18u);
            int cut_b = (b != 9u && b != 10u && b != 15u && b != 16u && b != 17u && b != 18u);
            st_draw_seg_q4(rgba, cw, ch,
                           lj[a][0] + (cut_a ? cx : 0), lj[a][1] + (cut_a ? cy : 0),
                           lj[b][0] - (cut_b ? cx : 0), lj[b][1] - (cut_b ? cy : 0),
                           hw, cr, cg, cb, ca);
        }

        for (uint32_t ci = 0u; ci < 8u; ++ci) {
            uint32_t j = k_circles[ci];
            if (!j_ok[j]) continue;
            st_draw_oval_q4(rgba, cw, ch, lj[j][0], lj[j][1], l_jr, l_jr, jw, cr, cg, cb, ca);
        }

        st_draw_oval_q4(rgba, cw, ch, l_hcx, l_hcy, l_hrx, l_hry, ew, cr, cg, cb, ca);
        if (snap->has_measured_head) {
            int32_t px_arm = st_scale_pct(l_H, 46);
            int32_t py_arm = st_scale_pct(l_H, 41);
            st_draw_seg_q4(rgba, cw, ch, l_hcx - px_arm, l_hcy, l_hcx + px_arm, l_hcy, ew, cr, cg, cb, ca);
            st_draw_seg_q4(rgba, cw, ch, l_hcx, l_hcy - py_arm, l_hcx, l_hcy + py_arm, ew, cr, cg, cb, ca);
        }
    }

    out_rect[0] = (uint16_t)rx0;
    out_rect[1] = (uint16_t)ry0;
    out_rect[2] = (uint16_t)rw;
    out_rect[3] = (uint16_t)rh;
    *out_bytes  = (uint32_t)sizeof(p18_scene_img_hdr_t) + img_bytes;
    return 1;
}

int z8_pose18_stick_compose_scene(
    uint32_t vw,
    uint32_t vh,
    uint8_t *buf,
    uint32_t cap,
    uint16_t out_rect[4],
    uint32_t *out_bytes
) {
    p18_stick_state_t snap;
    if (!st_read_snapshot(&snap)) return 0;
    uint8_t cam_pose = 0u;
    int og_3x2 = 0;
#ifndef Z8_POSE18_HOST_TEST
    uint32_t p = *(const volatile uint32_t *)(uintptr_t)P18_STOCK_CAM_POSE_VA;
    cam_pose = (p <= 2u) ? (uint8_t)p : 0u;
    og_3x2 = (*(const volatile uint32_t *)(uintptr_t)P18_STOCK_VIDEO_SW_VA != 0u &&
              *(const volatile uint8_t  *)(uintptr_t)P18_STOCK_OG_FLAG_VA == 1u) ? 1 : 0;
#endif
    return st_compose_from_snap(&snap, vw, vh, cam_pose, og_3x2, buf, cap, out_rect, out_bytes);
}
