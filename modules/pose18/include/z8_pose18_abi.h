/* SPDX-License-Identifier: GPL-3.0-only
 * Nikon Z8 Feature-Zone Module: 18-Keypoint V4 Pose Causal Head AF Anchor (pose18).
 *
 * Strictly freestanding scalar C11 (-mgeneral-regs-only, 0 FP/SIMD/.data/fixed VAs):
 *   - Never synthesizes eye slots (slots 2/3) or face slots (slot 0)
 *   - Never alters SubjectDb identity birth/continuation thresholds
 *   - Yields 100% to FC2Z / native Eye-AF, uncontested Face-AF, and fresh native HeadInd
 *   - A7R6 5-tier causal skeleton head anchor + 6-slot x 20-sample UnitPose matcher
 *     + Anatomical Asymmetric pupil_roi + BirdAF behind/certain_lock portrait helpers.
 */
#ifndef Z8_POSE18_ABI_H
#define Z8_POSE18_ABI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    Z8_POSE18_GRID_W    = 48,
    Z8_POSE18_GRID_H    = 32,
    Z8_POSE18_GRID_N    = 1536,
    Z8_POSE18_CHANNELS  = 120,
    Z8_POSE18_NUM_KPTS  = 18,
    Z8_POSE18_MAX_DETS  = 16,
    Z8_POSE18_Q16       = 65536,
    Z8_POSE18_SCALE_Q24 = 8585
};

enum {
    Z8_POSE18_CUT_LOW          = 0,
    Z8_POSE18_CUT_HIGH         = 1,
    Z8_POSE18_CUT_FACE_VIS     = 2,
    Z8_POSE18_CUT_BODY_VIS     = 3,
    Z8_POSE18_CUT_FALLBACK_VIS = 4,
    Z8_POSE18_CUT_HEAT         = 5,
    Z8_POSE18_CUT_FACE_PEAK    = 6
};

enum {
    Z8_POSE18_OVL_OFF       = 0,
    Z8_POSE18_OVL_DUAL_BOX  = 1,
    Z8_POSE18_OVL_SKEL_HUD  = 2
};

enum {
    Z8_POSE18_PATH_MAIN_IPU0 = 0,
    Z8_POSE18_PATH_SUB_C2    = 1,
    Z8_POSE18_PATH_POSE_HEAD = 2,
    Z8_POSE18_PATH_COAST     = 3
};

typedef struct z8_pose18_cfg {
    int32_t  q24;
    int32_t  cut[7];
    uint16_t sig[385]; /* sigmoid(0..12), Q15, step 1/32 */
    uint32_t exp[161]; /* exp(-3..2), Q16, step 1/32     */
} z8_pose18_cfg_t;

typedef struct z8_pose18_person {
    int16_t  box[4];                         /* Q6 pixel coords in 384x256 crop */
    int16_t  xy[Z8_POSE18_NUM_KPTS][2];      /* Q6 pixel coords in 384x256 crop */
    uint16_t conf[Z8_POSE18_NUM_KPTS];       /* Q15 */
    uint16_t vis[Z8_POSE18_NUM_KPTS];        /* Q15 */
    uint16_t heat[Z8_POSE18_NUM_KPTS];       /* Q15 */
    uint16_t score;                          /* Q15 */
    uint16_t cell;
    uint32_t measured;                       /* bitmask of peak-backed keypoints */
    uint32_t fallback;                       /* bitmask of offset-only keypoints */
    int32_t  face_vec[3];                    /* Q6 px, Q15 conf */
    int32_t  face_peak[5];                   /* Q6 px, Q15 conf */
} z8_pose18_person_t;

typedef struct z8_pose18_work {
    int32_t x, y, w, h, fx, fy, head_count;
    int64_t r2;
    int32_t gx, gy, claim, dist, visibility, own;
} z8_pose18_work_t;

/* Scratch types for multi-candidate K=2 bilateral kinematic joint decoder (.bss / caller-owned, 0 heap/stack bloat) */
typedef struct z8_pose18_jpt {
    uint16_t conf;
    int16_t  x;
    int16_t  y;
    int16_t  cell;  /* >= 0: grid cell, -1: regression fallback */
    int16_t  score;
    uint8_t  valid;
    uint8_t  _pad;
} z8_pose18_jpt_t;

typedef struct z8_pose18_jtop {
    z8_pose18_jpt_t pt;
    int32_t         md;
} z8_pose18_jtop_t;

typedef struct z8_pose18_jowner {
    z8_pose18_jpt_t pt;
    int32_t         md;
    uint16_t        vis;
    uint16_t        center;
    int16_t         cell;
    uint8_t         high;
    uint8_t         owner;
} z8_pose18_jowner_t;

typedef struct z8_pose18_jrec {
    int32_t         cx, cy, w, h;
    int64_t         r2;
    int32_t         H;
    uint16_t        center;
    uint16_t        cell;
    int16_t         reg_x[Z8_POSE18_NUM_KPTS];
    int16_t         reg_y[Z8_POSE18_NUM_KPTS];
    uint16_t        vis[Z8_POSE18_NUM_KPTS];
    z8_pose18_jpt_t base0;
    z8_pose18_jpt_t base17;
} z8_pose18_jrec_t;

typedef struct z8_pose18_jstate {
    z8_pose18_jpt_t prev_l;
    z8_pose18_jpt_t prev_r;
    int32_t         cost;
    z8_pose18_jpt_t path[6];
} z8_pose18_jstate_t;

typedef struct z8_pose18_joint_ws {
    z8_pose18_person_t crop_dets[Z8_POSE18_MAX_DETS];
    z8_pose18_jrec_t   recs[Z8_POSE18_MAX_DETS];
    z8_pose18_jpt_t    solved[Z8_POSE18_MAX_DETS][Z8_POSE18_NUM_KPTS];
    z8_pose18_jpt_t    group_cands[6][Z8_POSE18_MAX_DETS][2];
    uint8_t            group_cnt[6][Z8_POSE18_MAX_DETS];
    uint8_t            p_idx[Z8_POSE18_MAX_DETS];
    union {
        struct {
            z8_pose18_jtop_t   tops[Z8_POSE18_MAX_DETS][2];
            z8_pose18_jowner_t owners[Z8_POSE18_MAX_DETS * 2];
            uint8_t            tcnt[Z8_POSE18_MAX_DETS];
        } assign;
        struct {
            z8_pose18_jstate_t states[16];
            z8_pose18_jstate_t next_states[16];
        } dp;
    } u;
} z8_pose18_joint_ws_t;

/* Active SubjectDb human summary in 384x256 CV coordinates (size unchanged: 36 B) */
typedef struct z8_pose18_subj {
    int32_t  gid;
    int16_t  body_cx, body_cy, body_w, body_h;
    int16_t  head_cx, head_cy, head_w, head_h;
    int16_t  face_cx, face_cy, face_w, face_h;
    uint16_t face_rank;
    uint8_t  has_body;
    uint8_t  has_head;
    uint8_t  has_face;
    uint8_t  has_eye;
    uint8_t  is_vip;
    uint8_t  head_stale; /* 1 = back-of-head / low-conf / predicted stale HeadInd */
} z8_pose18_subj_t;

/* Lock-free visual overlay snapshot for 60/120 Hz Hardware Plane 3 & 60x60 HUD */
typedef struct z8_pose18_overlay_snap {
    uint32_t frame_id;
    int32_t  gid;
    uint8_t  overlay_mode;    /* Z8_POSE18_OVL_* (0..2) */
    uint8_t  active_path;     /* Z8_POSE18_PATH_* (0..3) */
    uint8_t  n_vis_kpts;      /* 0..10 */
    uint8_t  kpt_head_mask;   /* bit i = 1 -> cranial/neck (Sky-Blue), 0 -> torso/limb (Gold) */
    int16_t  head_box_q6[4];  /* cx, cy, w, h in 384x256 Q6 */
    int16_t  torso_box_q6[4]; /* cx, cy, w, h in 384x256 Q6 */
    int16_t  kpts_xy_q6[10][2];
} z8_pose18_overlay_snap_t;

/* Callback supplied by ai-af (z8_c2_hd.c) to run Mode 3 crop + Core 2 Slot 36 V4 Pose */
typedef int (*z8_pose18_exec_crop_fn)(
    void           *user,
    int32_t         cv_x0,
    int32_t         cv_y0,
    int32_t         cv_w,
    int32_t         cv_h,
    const int16_t **out_pose_i16,
    uint32_t       *out_scale_q24,
    uint32_t       *out_crop_us,
    uint32_t       *out_c2_us
);

/* Internal / Host-testable pure-integer decoder, hygiene & multi-tier geometry helpers */
const z8_pose18_cfg_t *z8_pose18_default_cfg(void);

int z8_pose18_decode_fixed(
    const int16_t         *z,
    const z8_pose18_cfg_t *cfg,
    z8_pose18_person_t    *out,
    z8_pose18_work_t      *work_buf
);

int z8_pose18_decode_joint_k2_ws(
    const int16_t         *z,
    const z8_pose18_cfg_t *cfg,
    int32_t                act_y0_q6,
    int32_t                act_y1_q6,
    z8_pose18_person_t    *io_people,
    int                    n_people,
    z8_pose18_joint_ws_t  *ws,
    int16_t               *out_cells_16x18,
    int32_t               *out_H_16
);

void z8_pose18_set_active_y_q6(int32_t act_y0_q6, int32_t act_y1_q6);

int z8_pose18_hygiene_person_q6(
    z8_pose18_person_t *p,
    int32_t            *out_head_ref_x_q6,
    int32_t            *out_head_ref_y_q6
);

int z8_pose18_torso_geometry_q6(
    int32_t                   torso_cx_q6,
    int32_t                   torso_cy_q6,
    int32_t                   torso_w_q6,
    int32_t                   torso_h_q6,
    const z8_pose18_person_t *p_full_q6,
    int32_t                  *out_hcx_q6,
    int32_t                  *out_hcy_q6,
    int32_t                  *out_hw_q6,
    int32_t                  *out_hh_q6,
    uint16_t                 *out_conf_permille
);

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
);

void z8_pose18_apply_ex(uint8_t mode, uint8_t overlay);

/* Feature Zone entry points compiled when the module is selected */

/* Owned by the serial People worker. The buffer addresses never cross this ABI. */
typedef struct z8_pose18_serial_state {
    uint32_t loads, load_errors, load_us, peak_load_us;
    uint32_t missing, repeated, crop_fail, crop_attempts;
    uint32_t tears, odd, yields, staged;
    uint32_t tensor_mapped, last_source, last_seq, last_epoch;
    uint32_t copy_us, convert_us, burst_us, flush_us;
    uint32_t crop_peak_hold, peak_failed_us, late_skips, discarded;
    uint32_t lock_skips, pool_misses, seq_misses, changed;
    uint32_t pace_event, fresh_retries;
    uint64_t next_tick_us;
    uint32_t previous_yields, pressure, cooldown, phase_adjustments;
} z8_pose18_serial_t;
z8_pose18_serial_t *z8_pose18_serial(void);
#define Z8_P18_CROP_BYTES (384u * (256u + 128u + 3u * 16u))
#define Z8_P18_DECODE_BYTES 4736u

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
);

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
);

int z8_pose18_get_rc1_crop_hint(
    int32_t  target_gid,
    uint32_t ref_fid,
    int16_t *out_cv_cx,
    int16_t *out_cv_cy
);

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
);

int z8_pose18_l4_inferior_eye_floor(
    uint8_t  rot_mode,
    int32_t  sensor_max_w,
    int32_t  sensor_max_h,
    int32_t *io_scx,
    int32_t *io_scy,
    int32_t *io_sw,
    int32_t *io_sh
);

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
);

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
);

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
);

void z8_pose18_note_sub_path(
    int32_t  gid,
    uint32_t frame_id,
    uint8_t  active_path
);

int z8_pose18_get_overlay_snapshot(z8_pose18_overlay_snap_t *out);

/* LiveView Sony A7R-style white stick-figure renderer & 60/120 Hz protagonist head/torso tracker */
void z8_pose18_note_protagonist_box(
    int32_t  gid,
    uint32_t frame_id,
    int32_t  fw,
    int32_t  fh,
    int16_t  head_cx,
    int16_t  head_cy,
    int16_t  head_h,
    uint8_t  has_measured_head
);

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
);

void z8_pose18_stick_set_fid_hz(uint32_t fid_hz);

void z8_pose18_stick_seed_luma_y8(
    uint32_t       generation,
    int32_t        gid,
    uint32_t       frame_id,
    const uint8_t *y_384x256,
    uint32_t       y_stride
);

int z8_pose18_stick_track_luma_y8(
    uint32_t       generation,
    int32_t        gid,
    uint32_t       frame_id,
    const uint8_t *y_384x256,
    uint32_t       y_stride
);

typedef uint8_t *(*z8_pose18_room_fn)(int acquire);
typedef int (*z8_pose18_l0_snap_fn)(
    uint32_t *out_seq, uint32_t *out_w, uint32_t *out_h,
    uint32_t *out_cv_fid, int32_t *out_cv_w, int32_t *out_cv_h
);
typedef int (*z8_pose18_copy_strip_fn)(
    uint32_t  expect_tap_seq,
    int32_t   src_x0, int32_t src_y0, int32_t src_w, int32_t src_h,
    uint32_t  dst_w,  uint32_t dst_h,
    int32_t   strip_y0, int32_t strip_h,
    uint8_t  *out_y,  uint8_t *out_uv,
    uint32_t *out_hold_us
);

int z8_pose18_stick_worker_luma_step(
    int32_t                  pri_gid,
    uint32_t                 frame_id,
    uint32_t                 ewma_tick_us,
    int                      did_pose,
    z8_pose18_room_fn        room_fn,
    z8_pose18_l0_snap_fn     snap_fn,
    z8_pose18_copy_strip_fn  copy_strip_fn
);

uint32_t z8_pose18_stick_status(void);

int z8_pose18_stick_compose_scene(
    uint32_t  vw,
    uint32_t  vh,
    uint8_t  *buf,
    uint32_t  cap,
    uint16_t  out_rect[4],
    uint32_t *out_bytes
);

/* Host-testable People-mode Shallow-DoF Pupil PDAF (D_fix / R14b) & Z-Axis Optical Focus Engine */
int32_t z8_pose18_pupil_calc_sa_fw(int32_t focal_q8, uint32_t f_num_q8);

int z8_pose18_r14b_side(
    int32_t el,
    int32_t er,
    int32_t hl,
    int32_t hr,
    int32_t fh,
    int32_t fv,
    int32_t yaw_sin_q8
);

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
);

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
);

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
);

enum {
    Z8_P18_ZS_ONE        = 1,
    Z8_P18_ZS_WIDE       = 2,
    Z8_P18_ZS_POOL       = 4,
    Z8_P18_ZS_STEP       = 8,
    Z8_P18_ZS_COVER      = 16,
    Z8_P18_ZS_RING       = 32,
    Z8_P18_ZS_BRACKET    = 64,
    Z8_P18_ZS_STOCK      = 128,
    Z8_P18_ZS_BLEND      = 256,
    Z8_P18_ZS_GEOMETRY   = 512,
    Z8_P18_ZS_SIDE       = 1024,
    Z8_P18_ZS_NEAR_GUARD = 2048,
    Z8_P18_ZS_FRESH      = 4096,
    Z8_P18_ZS_RESTART    = 8192,
    Z8_P18_ZS_GAIN_SHIFT = 14,
    Z8_P18_ZS_SNR_SHIFT  = 23,
    Z8_P18_ZS_DEFAULT_FLAGS = (Z8_P18_ZS_ONE | Z8_P18_ZS_WIDE | Z8_P18_ZS_POOL |
                               Z8_P18_ZS_STEP | Z8_P18_ZS_COVER | Z8_P18_ZS_RING |
                               Z8_P18_ZS_BRACKET | Z8_P18_ZS_BLEND | Z8_P18_ZS_RESTART |
                               (14 << Z8_P18_ZS_SNR_SHIFT))
};

typedef struct z8_pose18_zservo_mode {
    int32_t x, v, xx, xv, vv, p;
} z8_pose18_zservo_mode_t;

typedef struct z8_pose18_zservo_strip {
    int32_t  d;
    uint32_t frame;
} z8_pose18_zservo_strip_t;

typedef struct z8_pose18_zservo_state {
    z8_pose18_zservo_mode_t  m[3];
    z8_pose18_zservo_strip_t strip[3];
    uint32_t                 frame;
    int32_t                  head1, head2, head_n;
    int32_t                  ready, step, conf, x, v, skip, other, doubt, id;
    int32_t                  scan, origin, left, dir, turns, claim, have_claim, best, best_at;
} z8_pose18_zservo_state_t;

typedef struct z8_pose18_zservo_input {
    int32_t  flags, id;
    uint32_t frame;
    int32_t  phase, lens, lo, hi, slew, f100, mag4096, noise, sa;
    int32_t  head, base, blink, n, ring_n, sharp, sharp_sd, search;
    int32_t  cell[32], outer[16];
} z8_pose18_zservo_input_t;

typedef struct z8_pose18_zservo_output {
    int32_t command, green, iris_green, x, v, calm, step, conf, source, raw, used, tol;
    int32_t scan, dir, near_drop, ring_drop, pool_n;
} z8_pose18_zservo_output_t;

int z8_pose18_zservo_tick(
    z8_pose18_zservo_state_t       *s,
    const z8_pose18_zservo_input_t *a,
    z8_pose18_zservo_output_t      *o
);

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
);

int z8_pose18_zservo_lens_place(int32_t v, int32_t *out_placed);
int z8_pose18_zservo_lens_leads(void);

#ifdef __cplusplus
}
#endif

#endif /* Z8_POSE18_ABI_H */
