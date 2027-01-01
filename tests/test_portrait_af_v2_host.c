/* SPDX-License-Identifier: GPL-3.0-only
 * Comprehensive Host C11 ASan + UBSan + TSan Verification Suite for Portrait-AF v2:
 *   1. A7R6 Exclusive Auxiliary Face-Peak Arbitration (d_faces) & Duplicate-Person Merge (0xb0941e4)
 *   2. A7R6 Pre-Anchor Hygiene: Ear-Midpoint (0xb0916b6, 0 eye bits) & 25x 5-Limb Outlier Filter (0xb090e88)
 *   3. A7R6 5-Tier Multi-Tier Anchor (Tiers 1..4 including Gate G6 90-deg Side-Profile)
 *   4. A7R6 6-Slot x 20-Sample UnitPose 5-Vector Matcher & HH/HB/BH/BB Crossing Guard
 *   5. Gate G3 (Bystander Eye/Face Non-Veto & head_stale Non-Veto) + Gate G5 (384x256 Full-Frame Close-Up)
 *   6. Gate G7 (Torso-Delta Forward Lag Compensation & pan_now max_age=3 vs from_hold max_age=2)
 *   7. Gate G4 (FC2Z CLS_HEAD Non-Deadlock & SubjectLinker z8_pose18_get_rc1_crop_hint Crop Steering)
 *   8. Anatomical Asymmetric pupil_roi + L4 Sensor-Space Inferior-Only Floor (>=204 > 0xC0, rot=0/1/2)
 *   9. BirdAF behind Neck-Depth Clamp on Pose18 Synthetic Head Boxes in Hook B1
 *  10. Portrait CVT1 R1 Turn-Bridge (560/680/650 fresh, 450/640/600 track; Idle 100% stock; Birds untouched)
 *  11. BirdAF certain_lock Crowd Anti-Steal Hysteresis in SubjectPolicy v2
 *  12. LiveView Real-Time Display Option (overlay_mode=0/1/2), Plane 3 Save-and-Restore, 60x60 HUD & TSan
 */
#define V71R7_HOST_TEST 1

#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "z8_nf_shared.h"
#include "z8_ai_ui_abi.h"
#include "z8_pose18_abi.h"
#include "z8_face_c2_zoom.h"
#include "z8_af_b1_abi.h"
#include "z8_cv_thresh_abi.h"
#include "z8_subject_policy_v2_abi.h"
#include "fp_f2_ui.h"
#include "ext_menu.h"

extern void z8_pose18_on_start(void);
extern void z8_pose18_on_shutdown(void);
extern void z8_pose18_apply(const uint8_t *values);
extern void z8_pose18_show_status(const uint8_t *values, char out[32]);
extern uint32_t z8_pose18_pupil_active;
extern void z8_pose18_pupil_set_host_stock_ptrs(uintptr_t g_va, uintptr_t ctx_ptr_va);
extern void z8_pose18_pupil_begin_c(uintptr_t camera, uintptr_t rec_ptr);
extern int32_t z8_pose18_pupil_strip_core_c(
    uintptr_t part_ptr, const int32_t *dist_base, const uint16_t *rank_base,
    int32_t col_lo, int32_t col_hi, int32_t row_lo, int32_t row_hi, uint16_t *cell_out
);
extern void z8_af_b1_set_host_rot_mode(uint8_t rot_mode);
extern void z8_ai_bluebox_set_host_route_c(
    const z8_subject_db_t *db, const void *dv, int32_t cv_w, int32_t cv_h
);
extern void z8_ai_hud_compose_rgba(uint32_t hud_status, uint32_t rot_mode, uint8_t *rgba_out);

typedef struct z8_fp_p3_pose_save {
    uintptr_t orig_arr_va;
    uint16_t  orig_cnt;
    uint8_t   ptr_swapped;
    uint8_t   color_changed;
    uint8_t   is_inline;
    uint8_t   box_idx;
    uint8_t   orig_color;
    uint8_t   _pad;
} z8_fp_p3_pose_save_t;

extern int z8_fp_plane3_pose18_overlay_apply(
    void                 *af_frame,
    z8_fp_p3_pose_save_t *save,
    uint8_t               skel_boxes[32 * 16],
    int                   vip_already_colored
);
extern void z8_fp_plane3_pose18_overlay_restore(
    void *af_frame, const z8_fp_p3_pose_save_t *save
);

/* Host environment globals required by z8_ai_bluebox.c / ext_cfg.c */
Z8NfControlState     z8_nf_host_ctrl;
uint32_t             z8_sq_host_movie_mode  = 0u;
uint32_t             z8_sq_host_liveview_ok = 1u;
uint32_t             z8_sq_host_imenu_open  = 0u;
uint64_t             z8_ai_host_now_us      = UINT64_C(1000000);
z8_faceprio_state_t *z8_ai_host_fp_state    = NULL;
Z8FpF2State          z8_fp_f2_host_state;
Z8FpF2HostMocks      z8_fp_f2_host_mocks;
extern Z8AiUiState   z8_ai_ui_host_state;

int live_ipc_service_call(uint32_t raw_op, const void *req, uint32_t req_bytes,
                          void *resp, uint32_t *resp_bytes) {
    (void)raw_op; (void)req; (void)req_bytes; (void)resp; (void)resp_bytes;
    return 0;
}
int filmsim_runtime_service_call(uint32_t op, const void *req, uint32_t req_bytes,
                                 void *resp, uint32_t *resp_bytes) {
    (void)op; (void)req; (void)req_bytes; (void)resp; (void)resp_bytes;
    return 0;
}
int v71r7_lut_ipc_service_call(uint32_t op, const void *req, uint32_t req_bytes,
                               void *resp, uint32_t *resp_bytes) {
    (void)op; (void)req; (void)req_bytes; (void)resp; (void)resp_bytes;
    return 0;
}
uint32_t z8_ai_crc32_buf(const uint8_t *buf, uint32_t len) {
    return ext_crc32_ieee(buf, len);
}

static uint64_t g_sim_now_us = UINT64_C(1000000);
static uint64_t sim_now_us_fn(void) { return g_sim_now_us; }

/* Helper to build a synthetic 120x1536 int16 V4 pose tensor */
static void clear_pose_tensor(int16_t *z) {
    for (int i = 0; i < Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N; ++i) {
        z[i] = -12000;
    }
}

static void add_pose_person_cell(
    int16_t *z, int cx_cell, int cy_cell, int16_t cent_raw,
    int16_t w_raw, int16_t h_raw, int16_t face_vis_raw,
    const int kpts[][3], size_t n_kpts
) {
    const int n = Z8_POSE18_GRID_N;
    const int w = Z8_POSE18_GRID_W;
    int cell = cy_cell * w + cx_cell;
    z[108 * n + cell] = cent_raw;
    z[109 * n + cell] = 0;
    z[110 * n + cell] = 0;
    z[111 * n + cell] = w_raw;
    z[112 * n + cell] = h_raw;
    z[115 * n + cell] = face_vis_raw;
    const z8_pose18_cfg_t *cfg = z8_pose18_default_cfg();
    /* Exact inverse of d_displacement so fallback/search window lands directly on (kx, ky)! */
    int32_t lw = ((int32_t)w_raw * cfg->q24 + 128) >> 8;
    int32_t lh = ((int32_t)h_raw * cfg->q24 + 128) >> 8;
    int32_t uw = (lw < -3 * Z8_POSE18_Q16 ? -3 * Z8_POSE18_Q16 : (lw > 2 * Z8_POSE18_Q16 ? 2 * Z8_POSE18_Q16 : lw)) + 3 * Z8_POSE18_Q16;
    int32_t uh = (lh < -3 * Z8_POSE18_Q16 ? -3 * Z8_POSE18_Q16 : (lh > 2 * Z8_POSE18_Q16 ? 2 * Z8_POSE18_Q16 : lh)) + 3 * Z8_POSE18_Q16;
    int32_t side_w = 8 * (int32_t)cfg->exp[(uw >> 11) > 160 ? 160 : (uw >> 11)];
    int32_t side_h = 8 * (int32_t)cfg->exp[(uh >> 11) > 160 ? 160 : (uh >> 11)];
    if (side_w > Z8_POSE18_GRID_W * Z8_POSE18_Q16) side_w = Z8_POSE18_GRID_W * Z8_POSE18_Q16;
    if (side_h > Z8_POSE18_GRID_H * Z8_POSE18_Q16) side_h = Z8_POSE18_GRID_H * Z8_POSE18_Q16;
    for (size_t i = 0u; i < n_kpts; ++i) {
        int j  = kpts[i][0];
        int kx = kpts[i][1];
        int ky = kpts[i][2];
        int k  = ky * w + kx;
        int64_t dx_q16 = ((int64_t)(kx - cx_cell) * (int64_t)Z8_POSE18_Q16 * (int64_t)Z8_POSE18_Q16) / side_w;
        int64_t dy_q16 = ((int64_t)(ky - cy_cell) * (int64_t)Z8_POSE18_Q16 * (int64_t)Z8_POSE18_Q16) / side_h;
        z[j * n + k]               = 7200;
        z[(18 + j) * n + cell]     = 7200;
        z[(36 + 2 * j) * n + cell] = (int16_t)((dx_q16 * 256) / cfg->q24);
        z[(37 + 2 * j) * n + cell] = (int16_t)((dy_q16 * 256) / cfg->q24);
        z[(72 + 2 * j) * n + k]    = 0;
        z[(73 + 2 * j) * n + k]    = 0;
    }
}

/* ============================================================================
 * 1. A7R6 Decoder: Exclusive d_faces Arbitration & Duplicate-Person Merge
 * ============================================================================ */
static void test_a7r6_decoder_dfaces_and_merge(void) {
    static int16_t z[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N];
    static z8_pose18_person_t out[Z8_POSE18_MAX_DETS];
    static z8_pose18_work_t work[Z8_POSE18_MAX_DETS];
    const int N = Z8_POSE18_GRID_N;
    const int W = Z8_POSE18_GRID_W;

    /* 1A. Two distinct people near a single auxiliary face_peak cell (24, 10):
     *     Only ONE person may claim face_peak (loser's face_peak[0..4] must be 0!). */
    clear_pose_tensor(z);
    const int p0_kpts[][3] = { {0, 21, 10}, {17, 20, 12}, {5, 19, 13}, {6, 21, 13} };
    const int p1_kpts[][3] = { {0, 27, 10}, {17, 28, 12}, {5, 27, 13}, {6, 29, 13} };
    add_pose_person_cell(z, 20, 14, 8200, 1200, 1800, -5000 /* back-turned */, p0_kpts, 4);
    add_pose_person_cell(z, 28, 14, 8000, 1200, 1800,  4000 /* frontal!    */, p1_kpts, 4);
    /* Single shared auxiliary face peak at (24, 10) */
    int fp_cell = 10 * W + 24;
    z[116 * N + fp_cell] = 6800;
    z[117 * N + fp_cell] = 0;
    z[118 * N + fp_cell] = 0;
    z[119 * N + fp_cell] = 1200;

    int n = z8_pose18_decode_fixed(z, z8_pose18_default_cfg(), out, work);
    assert(n == 2);
    int owners = (out[0].face_peak[4] > 0 ? 1 : 0) + (out[1].face_peak[4] > 0 ? 1 : 0);
    assert(owners == 1 && "A7R6 d_faces MUST prevent two people from sharing one face_peak cell!");
    /* Frontal person (cell 14*48+28) has higher face_vec visibility, so it must win over back-turned! */
    int frontal_idx = (out[0].cell == (uint16_t)(14 * W + 28)) ? 0 : 1;
    assert(out[frontal_idx].face_peak[4] > 0);
    for (int j = 0; j < 5; ++j) assert(out[1 - frontal_idx].face_peak[j] == 0);

    /* 1B. Duplicate-person merge (0xb0941e4): two overlapping center peaks (separated by 2 cells so both
     *     are local 3x3 peaks) representing the SAME person, where weaker peak B measures RSho(6) that
     *     stronger peak A missed -> merged into n==1 with RSho(6) transferred into out[0]! */
    clear_pose_tensor(z);
    const int dup_a[][3] = { {17, 24, 10}, {5, 21, 11}, {11, 22, 18}, {12, 26, 18} };
    const int dup_b[][3] = { {17, 24, 10}, {5, 21, 11}, {6, 27, 11},  {11, 22, 18} };
    add_pose_person_cell(z, 24, 13, 8500, 0, 0, 2000, dup_a, 4);
    add_pose_person_cell(z, 24, 15, 7600, 0, 0, 2000, dup_b, 4);
    n = z8_pose18_decode_fixed(z, z8_pose18_default_cfg(), out, work);
    assert(n == 1 && "Overlapping duplicate person candidates (IoMin > 0.50 & >50% matching joints) MUST merge!");
    assert((out[0].measured & (1u << 6)) != 0u && "Non-conflicting measured RSho(6) MUST transfer on merge!");

    printf("  [PASS] 1. A7R6 exclusive d_faces arbitration + duplicate-person merge\n");
}

/* ============================================================================
 * 2. A7R6 Hygiene (Ear-Midpoint & 25x Outlier) + 5-Tier Multi-Tier Anchor
 * ============================================================================ */
static void test_a7r6_hygiene_and_multi_tier_anchor(void) {
    z8_pose18_person_t p;
    memset(&p, 0, sizeof(p));

    /* 2A. Ear-midpoint head reference (Nose unmeasured, LEar+REar peak-measured) + 25x outlier on LHip(11) */
    p.measured = (1u << 3) | (1u << 4) | (1u << 17) | (1u << 5) | (1u << 6) | (1u << 11) | (1u << 12);
    p.xy[3][0]  = 184 * 64; p.xy[3][1]  =  84 * 64; p.conf[3]  = 24000;
    p.xy[4][0]  = 200 * 64; p.xy[4][1]  =  84 * 64; p.conf[4]  = 24000;
    p.xy[17][0] = 192 * 64; p.xy[17][1] = 100 * 64; p.conf[17] = 26000;
    p.xy[5][0]  = 176 * 64; p.xy[5][1]  = 104 * 64; p.conf[5]  = 25000;
    p.xy[6][0]  = 208 * 64; p.xy[6][1]  = 104 * 64; p.conf[6]  = 25000;
    p.xy[12][0] = 200 * 64; p.xy[12][1] = 120 * 64; p.conf[12] = 23000; /* d ~ 21.5 px */
    /* Wild outlier on LHip(11): 160 px away -> d2 = 25600*4096 > 25 * (21.5^2 * 4096)! */
    p.xy[11][0] =  32 * 64; p.xy[11][1] = 100 * 64; p.conf[11] = 22000;

    int32_t hrx = 0, hry = 0;
    int hk = z8_pose18_hygiene_person_q6(&p, &hrx, &hry);
    assert(hk == 2 && hrx == 192 * 64 && hry == 84 * 64);
    assert((p.measured & ((1u << 1) | (1u << 2))) == 0u && "Ear-midpoint MUST NEVER set eye bits 1 or 2!");
    assert((p.measured & (1u << 11)) == 0u && "25x squared 5-limb outlier filter MUST clear wild LHip(11)!");
    assert((p.measured & (1u << 12)) != 0u && "Valid RHip(12) MUST survive 25x outlier filter!");

    int32_t hcx = 0, hcy = 0, hw = 0, hh = 0;
    uint16_t conf = 0u;
    uint8_t tier = 0u;

    /* Tier 1: LEar+REar tethered cranial fused with Neck+2Sho */
    assert(z8_pose18_multi_tier_anchor_q6(192 * 64, 130 * 64, 56 * 64, 72 * 64, &p,
                                          &hcx, &hcy, &hw, &hh, &conf, &tier) == 1);
    assert(tier == 1u && hcy < 100 * 64 && conf >= 700u);

    /* Tier 2: Pure Neck + LSho + RSho (0 cranial points) */
    p.measured &= ~((1u << 3) | (1u << 4));
    uint16_t conf_t2 = 0u;
    assert(z8_pose18_multi_tier_anchor_q6(192 * 64, 130 * 64, 56 * 64, 72 * 64, &p,
                                          &hcx, &hcy, &hw, &hh, &conf_t2, &tier) == 1);
    assert(tier == 2u && hcy < 100 * 64);

    /* Tier 3 (0xb331c64): Missing Neck(17), measured LSho(5) + RSho(6) -> conf * 7/8 */
    p.measured &= ~(1u << 17);
    uint16_t conf_t3 = 0u;
    assert(z8_pose18_multi_tier_anchor_q6(192 * 64, 130 * 64, 56 * 64, 72 * 64, &p,
                                          &hcx, &hcy, &hw, &hh, &conf_t3, &tier) == 1);
    assert(tier == 3u && conf_t3 < conf_t2 && conf_t3 >= 200u);

    /* Tier 4 (0xb331bca, Gate G6 90-deg side profile): Neck(17) + ONLY 1 near shoulder LSho(5), !RSho(6) */
    p.measured = (1u << 17) | (1u << 5) | (1u << 12);
    p.xy[5][0] = 182 * 64; p.xy[5][1] = 108 * 64; /* d_ns ~ 12.8 px in [0.10*56, 0.95*56] */
    uint16_t conf_t4 = 0u;
    assert(z8_pose18_multi_tier_anchor_q6(192 * 64, 130 * 64, 56 * 64, 72 * 64, &p,
                                          &hcx, &hcy, &hw, &hh, &conf_t4, &tier) == 1);
    assert(tier == 4u && hcy < 100 * 64 && conf_t4 < conf_t2 && conf_t4 >= 200u);

    printf("  [PASS] 2. A7R6 ear-midpoint + 25x outlier filter + Tiers 1..4 (incl. G6 90-deg profile)\n");
}

/* ============================================================================
 * 3. Gates G3, G5, G7 + UnitPose 5-Vector Crossing Guard + ASan 1-Byte Apply
 * ============================================================================ */
typedef struct crop_capture {
    const int16_t *tensor;
    int32_t last_x, last_y, last_w, last_h;
    uint32_t calls;
} crop_capture_t;

static int mock_pose_exec(
    void *user, int32_t x, int32_t y, int32_t w, int32_t h,
    const int16_t **out_pose, uint32_t *out_scale, uint32_t *out_crop, uint32_t *out_c2
) {
    crop_capture_t *cap = (crop_capture_t *)user;
    assert(w * 2 == h * 3);
    assert(x >= 0 && x + w <= 384 && y >= 0 && y + h <= 256);
    cap->last_x = x;
    cap->last_y = y;
    cap->last_w = w;
    cap->last_h = h;
    cap->calls++;
    *out_pose  = cap->tensor;
    *out_scale = Z8_POSE18_SCALE_Q24;
    *out_crop  = 1500u;
    *out_c2    = 14000u;
    return 1;
}

static void test_gates_g3_g5_g7_and_crossing(void) {
    static int16_t z[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N];
    z8_pose18_on_start();
    /* ASan 1-byte stack variable safety check on z8_pose18_apply(&one_byte)! */
    uint8_t one_byte = 1u;
    z8_pose18_apply(&one_byte);

    clear_pose_tensor(z);
    const int pri_kpts[][3] = { {17, 24, 10}, {5, 21, 11}, {6, 27, 11}, {11, 22, 18}, {12, 26, 18} };
    add_pose_person_cell(z, 24, 14, 8200, 2800, 4200, -4000, pri_kpts, 5);
    crop_capture_t cap = { .tensor = z };

    /* G3: Bystander (gid=9) has high-conf Face+Eye, while back-turned primary (gid=7) has stale HeadInd:
     *     Pose18 MUST NOT be vetoed by bystander eye or primary's stale back-of-head HeadInd! */
    z8_pose18_subj_t subjs[2];
    memset(subjs, 0, sizeof(subjs));
    subjs[0].gid        = 7;
    subjs[0].is_vip     = 1u;
    subjs[0].has_body   = 1u;
    subjs[0].body_cx    = 192;
    subjs[0].body_cy    = 124;
    subjs[0].body_w     = 56;
    subjs[0].body_h     = 72;
    subjs[0].has_head   = 1u;
    subjs[0].head_stale = 1u; /* Stale low-conf back-of-head HeadInd */
    subjs[0].head_cx    = 192;
    subjs[0].head_cy    = 90;
    subjs[0].head_w     = 22;
    subjs[0].head_h     = 24;

    subjs[1].gid       = 9;
    subjs[1].has_body  = 1u;
    subjs[1].body_cx   = 72;
    subjs[1].body_cy   = 130;
    subjs[1].body_w    = 50;
    subjs[1].body_h    = 70;
    subjs[1].has_face  = 1u;
    subjs[1].has_eye   = 1u;
    subjs[1].face_cx   = 72;
    subjs[1].face_cy   = 92;
    subjs[1].face_w    = 36;
    subjs[1].face_h    = 36;
    subjs[1].face_rank = 940u;

    int rc = z8_pose18_people_step(subjs, 2u, 7, 200u, 18000u, 0u, 2u, 0u,
                                   mock_pose_exec, &cap, NULL, NULL, NULL, NULL);
    assert(rc == 1 && "G3 Fix: bystander Eye/Face + primary head_stale MUST NOT veto Pose18!");

    /* Fresh uncontested primary HeadInd (head_stale = 0, bystander far away at x=72) MUST yield! */
    subjs[0].head_stale = 0u;
    rc = z8_pose18_people_step(subjs, 2u, 7, 201u, 18000u, 0u, 2u, 0u,
                               mock_pose_exec, &cap, NULL, NULL, NULL, NULL);
    assert(rc == 0 && "Fresh uncontested primary HeadInd MUST yield cleanly!");

    /* Contested primary HeadInd during 2-person HH/BB crossing: bystander moves onto x=198 overlapping primary!
     * Build 4 frames of UnitPose history for primary first (including 2D shoulder dx sign flip on frame 202). */
    subjs[0].has_head = 0u;
    for (uint32_t f = 202u; f <= 205u; ++f) {
        clear_pose_tensor(z);
        const int turn_kpts[][3] = {
            {17, 24, 10},
            {5, (f == 202u) ? 27 : 21, 11},
            {6, (f == 202u) ? 21 : 27, 11},
            {11, 22, 18},
            {12, 26, 18}
        };
        add_pose_person_cell(z, 24, 14, 8300, 2800, 4200, -4000, turn_kpts, 5);
        assert(z8_pose18_people_step(&subjs[0], 1u, 7, f, 18000u, 0u, 2u, 0u,
                                     mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);
    }
    /* Frame 206: HH+BB crossing! Primary has contested non-stale HeadInd overlapping bystander at x=198 */
    subjs[0].has_head   = 1u;
    subjs[0].head_stale = 0u;
    subjs[1].body_cx    = 198;
    subjs[1].face_cx    = 198;
    rc = z8_pose18_people_step(subjs, 2u, 7, 206u, 18000u, 0u, 2u, 0u,
                               mock_pose_exec, &cap, NULL, NULL, NULL, NULL);
    assert(rc == 1 && "Contested primary HeadInd during 2-person HH/BB crossing MUST run Pose18 arbitration!");

    /* G7: Torso-delta forward lag compensation + pan_now max_age = 3 CV frames!
     * Frame 206 was cropped at torso=(192, 124). First check reference head at (192, 124),
     * then apply at ref_fid = 209 (age == 3 under pan_now = 1!) with live torso=(206, 118) -> (+14, -6)! */
    int16_t hcx0 = 0, hcy0 = 0, hw0 = 0, hh0 = 0;
    int32_t hconf0 = 0, slot0 = 5;
    assert(z8_pose18_b1_apply_head(7, 1u, 0u, &slot0, 384, 256, 206u, 0,
                                   192, 124, 56, 72, &hcx0, &hcy0, &hw0, &hh0, &hconf0) == 1);
    int16_t hcx3 = 0, hcy3 = 0, hw3 = 0, hh3 = 0;
    int32_t hconf3 = 0, slot3 = 5;
    assert(z8_pose18_b1_apply_head(7, 1u, 0u, &slot3, 384, 256, 209u, 1 /* pan_now! */,
                                   206, 118, 56, 72, &hcx3, &hcy3, &hw3, &hh3, &hconf3) == 1);
    assert(hcx3 == hcx0 + 14 && hcy3 == hcy0 - 6 &&
           "G7 Fix: fresh anchor MUST forward-compensate (cur_torso - crop_torso) and survive age=3 under pan!");
    int32_t slot4 = 5;
    assert(z8_pose18_b1_apply_head(7, 1u, 0u, &slot4, 384, 256, 210u, 1 /* age=4 under pan */,
                                   206, 118, 56, 72, &hcx3, &hcy3, &hw3, &hh3, &hconf3) == 0);

    /* G5: Full-frame 384x256 (3:2) clamp on close-up half-body portrait (req_w >= 384 && req_h >= 256) */
    z8_pose18_subj_t closeup;
    memset(&closeup, 0, sizeof(closeup));
    closeup.gid      = 7;
    closeup.is_vip   = 1u;
    closeup.has_body = 1u;
    closeup.body_cx  = 192;
    closeup.body_cy  = 140;
    closeup.body_w   = 250;
    closeup.body_h   = 190;
    cap.calls = 0u;
    rc = z8_pose18_people_step(&closeup, 1u, 7, 210u, 18000u, 0u, 2u, 0u,
                               mock_pose_exec, &cap, NULL, NULL, NULL, NULL);
    assert(rc == 1 && cap.calls == 1u);
    assert(cap.last_x == 0 && cap.last_y == 0 && cap.last_w == 384 && cap.last_h == 256 &&
           "G5 Fix: close-up half-body MUST clamp to full-frame (0, 0, 384, 256) instead of aborting!");

    printf("  [PASS] 3. Gates G3 (bystander/stale non-veto), G5 (384x256 close-up), G7 (torso-lag + pan age=3) & crossing\n");
}

/* ============================================================================
 * 4. Gate G4: FC2Z CLS_HEAD Non-Deadlock + SubjectLinker RC1 Crop Feedback
 * ============================================================================ */
static void test_gate_g4_fc2z_and_rc1_crop_feedback(void) {
    /* Publish a leaned/crouched Pose18 head anchor far from blind (body_cx, body_cy - 0.30*body_h) */
    static int16_t z[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N];
    clear_pose_tensor(z);
    /* Head leaned far left-down near cell (15, 16) while torso is at (192, 140) */
    const int lean_kpts[][3] = {
        {0, 14, 15}, {3, 14, 15}, {4, 15, 15},
        {17, 17, 16}, {5, 16, 18}, {6, 20, 15}, {11, 22, 20}, {12, 26, 20}
    };
    add_pose_person_cell(z, 22, 18, 8400, 4200, 4800, -3000, lean_kpts, 8);
    crop_capture_t cap = { .tensor = z };

    z8_pose18_subj_t s;
    memset(&s, 0, sizeof(s));
    s.gid      = 12;
    s.is_vip   = 1u;
    s.has_body = 1u;
    s.body_cx  = 192;
    s.body_cy  = 140;
    s.body_w   = 250;
    s.body_h   = 190;
    assert(z8_pose18_people_step(&s, 1u, 12, 300u, 18000u, 0u, 2u, 0u,
                                 mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);

    int16_t hint_x = 0, hint_y = 0;
    assert(z8_pose18_get_rc1_crop_hint(12, 301u, &hint_x, &hint_y) == 1);
    assert(hint_x < 150 && "Pose18 RC1 crop hint MUST track the leaned head X (< 150 vs torso 192)!");

    /* Verify z8_fc2z_select_crop_roi steers Z8_FC2Z_TRIG_RC1 crop directly onto (hint_x, hint_y)! */
    z8_fc2z_state_t fc;
    z8_fc2z_init(&fc, 1u);
    fc.mbox.frame_id   = 301u;
    fc.rc1_miss_streak = 1u;
    z8_fc2z_ipu_person_t ipu;
    memset(&ipu, 0, sizeof(ipu));
    ipu.gid      = 12;
    ipu.is_vip   = 1u;
    ipu.has_body = 1u;
    ipu.body_cx  = 192;
    ipu.body_cy  = 140;
    ipu.body_w   = 70;
    ipu.body_h   = 90;
    z8_fc2z_crop_roi_t roi;
    z8_fc2z_select_crop_roi(&fc, &ipu, 1u, 1024u, 680u, 0u, &roi);
    assert(roi.active == 1u && roi.trigger == Z8_FC2Z_TRIG_RC1);
    int32_t roi_cx = (int32_t)roi.cv_x0 + ((int32_t)roi.cv_w / 2);
    assert(roi_cx < 155 && "FC2Z RC1 scout crop MUST steer onto Pose18 head hint instead of blind body_cx=192!");

    /* Verify G4 Deadlock Fix: head-only CLS_HEAD detection MUST increment rc1_miss_streak (never reset to 0!) */
    z8_fc2z_det_t head_only = {
        .cx = 192, .cy = 128, .w = 64, .h = 68, .score = 720u, .cls_id = Z8_FC2Z_CLS_HEAD, .stage = 0u
    };
    z8_fc2z_person_out_t out_p[2];
    uint32_t n_assoc = z8_fc2z_associate_and_map(&fc, &head_only, 1u, &roi, &ipu, 1u, 1024u, 680u, out_p);
    assert(n_assoc == 1u && (out_p[0].flags & Z8_FC2Z_PFL_HAS_HEAD) != 0u);
    assert(fc.rc1_miss_streak == 2u &&
           "G4 Fix: head-only CLS_HEAD MUST increment rc1_miss_streak so Pose18 is never deadlocked!");

    /* Now FC2Z detects a real frontal CLS_FACE -> rc1_miss_streak MUST reset to 0! */
    z8_fc2z_det_t real_face = {
        .cx = 192, .cy = 128, .w = 56, .h = 62, .score = 810u, .cls_id = Z8_FC2Z_CLS_FACE, .stage = 0u
    };
    n_assoc = z8_fc2z_associate_and_map(&fc, &real_face, 1u, &roi, &ipu, 1u, 1024u, 680u, out_p);
    assert(n_assoc == 1u && fc.rc1_miss_streak == 0u &&
           "Real CLS_FACE rescue MUST reset rc1_miss_streak = 0!");

    printf("  [PASS] 4. Gate G4 FC2Z CLS_HEAD non-deadlock + SubjectLinker RC1 crop steering\n");
}

/* ============================================================================
 * 5. Anatomical Asymmetric pupil_roi + L4 Inferior Floor (>0xC0) + Neck-Depth Clamp
 * ============================================================================ */
static void write_l4_slot(uint8_t *rec, uint32_t off, uint32_t state,
                          int16_t cx, int16_t cy, int16_t w, int16_t h, uint16_t score) {
    *(uint32_t *)(rec + off + 0x00u) = state;
    *(int16_t  *)(rec + off + 0x04u) = cx;
    *(int16_t  *)(rec + off + 0x06u) = cy;
    *(int16_t  *)(rec + off + 0x08u) = w;
    *(int16_t  *)(rec + off + 0x0Au) = h;
    *(uint16_t *)(rec + off + 0x0Cu) = score;
    rec[off + 0x0Eu] = (state != 0u) ? 1u : 0u;
}

static void test_pupil_roi_l4_inferior_floor_and_neck_depth(void) {
    /* 5A. Orientation-aware downward palpebral shift & 3/4-yaw temporal shift across rot_mode = 0, 1, 2 */
    int16_t ecx = 180, ecy = 100, ew = 20, eh = 20;
    assert(z8_pose18_b1_pupil_roi(0u /* landscape: u_down=+Y */, 384, 256,
                                  1, 192, 108, 36, 52 /* 3/4 profile foreshortened face */,
                                  0, &ecx, &ecy, &ew, &eh) == 1);
    assert(ecy == 102 && eh == 10 && "Landscape pupil_roi MUST trim upper lashes (20->10) & shift +2 px down (+Y)!");
    assert(ecx > 180 && "3/4-yaw profile MUST shift temporal eye away from foreshortened left nasal edge!");

    /* Vertical CW90 (rot_mode = 1: u_down = +X) */
    ecx = 100; ecy = 128; ew = 20; eh = 20;
    assert(z8_pose18_b1_pupil_roi(1u, 384, 256, 1, 110, 128, 52, 46, 30, &ecx, &ecy, &ew, &eh) == 1);
    assert(ecx == 102 && ew == 10 && ecy > 128 && "CW90 pupil_roi MUST shift +X (down) and +Y (temporal yaw=30)!");

    /* Vertical CCW90 (rot_mode = 2: u_down = -X) */
    ecx = 200; ecy = 128; ew = 20; eh = 20;
    assert(z8_pose18_b1_pupil_roi(2u, 384, 256, 1, 190, 128, 52, 46, -35, &ecx, &ecy, &ew, &eh) == 1);
    assert(ecx == 198 && ew == 10 && ecy < 128 && "CCW90 pupil_roi MUST shift -X (down) and -Y (temporal yaw=-35)!");

    /* 5B. L4 Sensor-Space Inferior-Only Floor (>= 204 > 0xC0 = 192) via Hook B1 -> z8_l4_post_copy_sync */
    for (uint8_t rot = 0u; rot <= 2u; ++rot) {
        int32_t scx = 4000, scy = 2600, sw = 150, sh = 150;
        int32_t sup_before = (rot == 0u) ? (scy - (sh >> 1))
                           : ((rot == 1u) ? (scx - (sw >> 1)) : (scx + (sw >> 1)));
        assert(z8_pose18_l4_inferior_eye_floor(rot, 8256, 5504, &scx, &scy, &sw, &sh) == 1);
        assert(sw >= 204 && sh >= 204 && "L4 eye dimensions MUST be >= 204 (> 0xC0 = 192)!");
        int32_t sup_after = (rot == 0u) ? (scy - (sh >> 1))
                          : ((rot == 1u) ? (scx - (sw >> 1)) : (scx + (sw >> 1)));
        assert(sup_after == sup_before &&
               "L4 inferior eye floor MUST extend ONLY the inferior edge (0 upward brow expansion)!");
    }

    /* Full Hook B1 -> B1L4 -> z8_l4_post_copy_sync integration on tiny 6x6 CV Human Eye (rot=1 vertical) */
    Z8AfB1State st;
    z8_b1_l4_sync_mbox_t mbox;
    z8_b1_l4_sync_telem_t telem;
    uint8_t l4_buf[0x2B68];
    const uint16_t grid_rect[4] = { 0x01A8u, 0x0138u, 0x1EA8u, 0x1458u };
    uint32_t gyro = Z8_GYRO_STATE_STATIC;
    uint8_t af_lock = 1u;
    z8_af_b1_init_defaults(&st);
    st.enabled = 1u;
    st.flags  |= Z8_B1_FLAG_STANDALONE_NO_NF;
    memset(&mbox, 0, sizeof(mbox));
    memset(&telem, 0, sizeof(telem));
    memset(l4_buf, 0, sizeof(l4_buf));

    z8_af_b1_host_env_t env = {
        .b1_state      = &st,
        .cv_gyro_state = &gyro,
        .l4_af_in_focus= &af_lock,
        .now_us_fn     = sim_now_us_fn,
    };
    z8_af_b1_set_host_env(&env);
    z8_af_b1_set_host_rot_mode(1u); /* Vertical CW90 */
    z8_af_b1_set_host_l4_buffers(l4_buf, grid_rect, &mbox, &telem);

    *(uint32_t *)(l4_buf + 0x00u) = 2u;
    *(uint32_t *)(l4_buf + 0x04u) = 500u;
    l4_buf[0x08u] = 1u;
    uint8_t *pri_rec = l4_buf + 0x10u;
    *(uint32_t *)(pri_rec + 0x0Cu) = 0u; /* Human */
    *(uint32_t *)(pri_rec + 0x10u) = 0u;
    *(uint32_t *)(pri_rec + 0x14u) = 1u;
    write_l4_slot(pri_rec, 0x5Cu, 2u, 4140, 2760, 130, 130, 860u); /* 130x130 < 0xC0! */

    z8_af_subject_packet_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.frame_id = 500u;
    pkt.entry_count = 1u;
    pkt.entries[0].group_id     = 3;
    pkt.entries[0].priority_inv = 0u;
    pkt.entries[0].subject_type = 0u;
    pkt.entries[0].aux_code     = 0u;
    pkt.entries[0].face.detect_status = 1u;
    pkt.entries[0].face.cx = 196; pkt.entries[0].face.cy = 128;
    pkt.entries[0].face.w  = 44;  pkt.entries[0].face.h  = 40;
    pkt.entries[0].face.conf = 880;
    pkt.entries[0].head.detect_status      = 8u;
    pkt.entries[0].body_alt.detect_status  = 8u;
    pkt.entries[0].body.detect_status      = 8u;
    pkt.entries[0].eye_right.detect_status = 8u;
    pkt.entries[0].eye_left.detect_status  = 1u;
    pkt.entries[0].eye_left.cx = 192;
    pkt.entries[0].eye_left.cy = 128;
    pkt.entries[0].eye_left.w  = 6;
    pkt.entries[0].eye_left.h  = 6;
    pkt.entries[0].eye_left.conf = 860;

    z8_hook_b1_on_af_packet(&pkt);
    z8_l4_post_copy_sync();
    int16_t l4_sw  = *(int16_t *)(pri_rec + 0x64u);
    int16_t l4_sh  = *(int16_t *)(pri_rec + 0x66u);
    int16_t l4_scx = *(int16_t *)(pri_rec + 0x60u);
    assert(l4_sw >= 204 && l4_sh >= 204 && l4_scx > 4140 &&
           "Vertical CW90 Human Eye in L4 MUST reach >=204 sensor px and shift +X toward lower lid!");
    z8_af_b1_set_host_rot_mode(0u);

    /* 5C. BirdAF behind Neck-Depth Clamp on Pose18 synthetic Head box */
    z8_pdaf_depth_grid_t grid;
    memset(&grid, 0, sizeof(grid));
    grid.origin_x = 0; grid.origin_y = 0;
    grid.cell_w = 110; grid.cell_h = 164;
    for (uint32_t r = 0u; r < Z8_PDAF_GRID_ROWS; ++r) {
        for (uint32_t c = 0u; c < Z8_PDAF_GRID_COLS; ++c) {
            /* Rows >= 10 (neck & torso) are clean foreground bin 12; upper rows < 10 are sky/background bin 25 */
            grid.depth_bin[r][c]    = (r >= 10u) ? 12u : 25u;
            grid.invalid_flag[r][c] = 0u;
        }
    }
    int16_t h_cx = 192, h_cy = 78 /* row ~7, pure sky bin 25! */, h_w = 24, h_h = 24;
    assert(z8_pose18_head_neck_depth_clamp(
        &grid.depth_bin[0][0], &grid.invalid_flag[0][0],
        grid.origin_x, grid.origin_y, grid.cell_w, grid.cell_h,
        384, 256, 192, 148, 56, 76, &h_cx, &h_cy, &h_w, &h_h) == 1);
    assert(h_cy >= 100 && "BirdAF behind neck-depth clamp MUST pull phase-void head downward onto neck bin 12!");

    printf("  [PASS] 5. Anatomical asymmetric pupil_roi + L4 >=204 inferior floor (rot=0/1/2) + neck-depth clamp\n");
}

/* ============================================================================
 * 6. Portrait CVT1 R1 Turn-Bridge & BirdAF certain_lock Crowd Anti-Steal
 * ============================================================================ */
static void test_cvt1_turn_bridge_and_certain_lock(void) {
    Z8CvThreshState cvt;
    memset(&cvt, 0, sizeof(cvt));
    z8_cv_thresh_host_set_state(&cvt);
    z8_cv_thresh_ensure_init();
    /* Keep cvt.enabled == 0 (default cold-boot stock state) to prove Pose18 Turn-Bridge works out-of-the-box! */

    /* First ensure certain_lock is cleared by expiring out-of-sight */
    g_sim_now_us = UINT64_C(5000000);
    (void)z8_pose18_policy_certain_lock(-1, 0u, 0u, 0u, 0, 0u, 900u, g_sim_now_us, 0, 0, NULL, NULL, NULL);

    /* Mark human seen at frame 910 (not yet certain_lock: only 1 frame, Idle AF-ON == 0) */
    g_sim_now_us = UINT64_C(6000000);
    (void)z8_pose18_policy_certain_lock(3, Z8_POL_FAM_PEOPLE, 1u, 3u, 850, 0u, 910u, g_sim_now_us, 0, 0, NULL, NULL, NULL);

    /* 6A. Idle (AF-ON == 0, certain_lock == 0) MUST keep 900/800/800 100% stock! */
    z8_cv_thresh_host_set_cv_flags(0u, 0u);
    uint32_t sub_torso = 0u, sub_face = 2u, sub_eye = 0u;
    uint32_t meta_p_body = 0u | (0u << 8) | (Z8_CVT_SUBJ_PEOPLE << 16);
    uint32_t meta_p_face = 1u | (0u << 8) | (Z8_CVT_SUBJ_PEOPLE << 16);
    uint32_t meta_p_eye  = 4u | (0u << 8) | (Z8_CVT_SUBJ_PEOPLE << 16);
    assert(z8_cv_thresh_eval_s1(900, meta_p_body, 0u, &sub_torso, 0ULL, 700) == 900);
    assert(z8_cv_thresh_eval_s1(800, meta_p_face, 0u, &sub_face,  0ULL, 700) == 800);
    assert(z8_cv_thresh_eval_s1(800, meta_p_eye,  0u, &sub_eye,   0ULL, 700) == 800);

    /* 6B. Press AF-ON (afon = 1) with active human seen < 1.5 s -> 560/680/650 fresh, 450/640/600 track! */
    z8_cv_thresh_host_set_cv_flags(0u, 1u);
    assert(z8_cv_thresh_eval_s1(900, meta_p_body, 0u, &sub_torso, 0ULL, 600) == 560);
    assert(z8_cv_thresh_eval_s1(800, meta_p_face, 0u, &sub_face,  0ULL, 700) == 680);
    assert(z8_cv_thresh_eval_s1(800, meta_p_eye,  0u, &sub_eye,   0ULL, 700) == 650);

    /* Continuity (is_track == 1: has_tracked=1, cat_grp=0/1/2 matching tracked_cat) */
    uint32_t trk_body = 1u | (0u << 8) | (0u << 16); /* k_cat_map[0][0] == 0 */
    uint32_t trk_face = 1u | (1u << 8) | (1u << 16); /* k_cat_map[1][2] == 1 */
    uint32_t trk_eye  = 1u | (2u << 8) | (4u << 16); /* k_cat_map[2][0] == 4 */
    assert(z8_cv_thresh_eval_s1(800, meta_p_body, trk_body, &sub_torso, 0ULL, 500) == 450);
    assert(z8_cv_thresh_eval_s1(800, meta_p_face, trk_face, &sub_face,  0ULL, 650) == 640);
    assert(z8_cv_thresh_eval_s1(800, meta_p_eye,  trk_eye,  &sub_eye,   0ULL, 620) == 600);

    /* Stage 2 fresh row 0 (0x44006690 + idx*4): strict '>' converts 560 -> 559 */
    uint8_t fake_ctx[0x100];
    memset(fake_ctx, 0, sizeof(fake_ctx));
    *(uint32_t *)(fake_ctx + 0xD8u) = Z8_CVT_SUBJ_PEOPLE;
    assert(z8_cv_thresh_eval_s2(900, Z8_CVT_ROM_TBL_S2_FRESH_VA + 0u, 0u, NULL, fake_ctx) == 559);

    /* Birds mode (Z8_CVT_SUBJ_BIRDS == 5) MUST remain 100% stock untouched! */
    uint32_t meta_birds = 0u | (0u << 8) | (Z8_CVT_SUBJ_BIRDS << 16);
    assert(z8_cv_thresh_eval_s1(800, meta_birds, 0u, &sub_torso, 0ULL, 700) == 800);
    z8_cv_thresh_host_set_cv_flags(0u, 0u);

    /* 6C. BirdAF certain_lock Crowd Anti-Steal Hysteresis in SubjectPolicy v2 */
    z8_subject_policy_state_t pol;
    z8_subject_db_t db;
    z8_selection_list_t sl;
    uint32_t gyro = Z8_GYRO_STATE_STATIC;
    uint8_t manual_sw = 0u;
    uint32_t manual_ovr = 0u;
    uint32_t cache_valid = 1u;
    int16_t frame_rect[4] = { 0, 0, 384, 256 };

    z8_subject_policy_init_defaults(&pol);
    pol.enabled = 1u;
    pol.flags  |= Z8_POL_FLAG_STANDALONE_NO_NF;
    z8_policy_host_env_t penv = {
        .pol_state                = &pol,
        .ss_manual_switch_active  = &manual_sw,
        .ss_manual_override_state = &manual_ovr,
        .ss_primary_cache_valid   = &cache_valid,
        .ss_frame_rect            = frame_rect,
        .cv_gyro_state            = &gyro,
        .now_us_fn                = sim_now_us_fn,
    };
    z8_subject_policy_set_host_env(&penv);
    z8_subject_policy_v2_set_host_ext(NULL);

    /* Frames 1..8: Primary human gid=3 seen cleanly with Eye+Face (latches certain_lock!) */
    for (uint32_t f = 1u; f <= 8u; ++f) {
        g_sim_now_us += UINT64_C(33333);
        memset(&db, 0, sizeof(db));
        memset(&sl, 0, sizeof(sl));
        db.frame_id = 1000u + f;
        db.groups[0].state          = Z8_SUBJ_STATE_ACTIVE;
        db.groups[0].group_id       = 3;
        db.groups[0].selection_rank = Z8_RANK_PRIMARY;
        for (uint32_t c = 0u; c < Z8_NUM_CATEGORIES; ++c) db.groups[0].part_slot[c] = -1;
        db.groups[0].part_slot[Z8_CAT_FACE_IND] = 0;
        db.groups[0].part_slot[Z8_CAT_LEYE_IND] = 0;
        db.groups[0].part_slot[Z8_CAT_BODY_IND] = 0;

        z8_subject_part_t *fp = &db.banks[Z8_CAT_FACE_IND].parts[0];
        fp->state = Z8_SUBJ_STATE_ACTIVE; fp->group_id = 3;
        fp->det_cx = 188; fp->det_cy = 96; fp->det_w = 36; fp->det_h = 42;
        fp->confidence_score = 860; fp->detect_streak = (uint16_t)f;

        z8_subject_part_t *ep = &db.banks[Z8_CAT_LEYE_IND].parts[0];
        ep->state = Z8_SUBJ_STATE_ACTIVE; ep->group_id = 3;
        ep->det_cx = 182; ep->det_cy = 92; ep->det_w = 10; ep->det_h = 10;
        ep->confidence_score = 880; ep->detect_streak = (uint16_t)f;

        z8_subject_part_t *bp = &db.banks[Z8_CAT_BODY_IND].parts[0];
        bp->state = Z8_SUBJ_STATE_ACTIVE; bp->group_id = 3;
        bp->det_cx = 188; bp->det_cy = 144; bp->det_w = 64; bp->det_h = 88;
        bp->confidence_score = 820; bp->detect_streak = (uint16_t)f;

        sl.count = 1u;
        sl.entries[0] = (z8_selection_entry_t){
            .action_mode       = 2,
            .group_id          = 3,
            .input_cat         = Z8_CAT_FACE_IND,
            .selection_rank    = Z8_RANK_PRIMARY,
            .priority_flag     = 1,
            .selected_part_cat = Z8_CAT_LEYE_IND,
            .rect_x            = 182,
            .rect_y            = 92,
            .rect_w            = 10,
            .rect_h            = 10
        };
        z8_commit_ctx_t ctx = { .db = &db, .selection_list = &sl, .frame_id = db.frame_id };
        z8_subject_policy_on_commit(&ctx);
        assert(sl.entries[0].group_id == 3 && pol.active_gid == 3);
    }

    /* Even with AF-ON released, latched certain_lock MUST now activate CVT1 Turn-Bridge on People! */
    assert(z8_cv_thresh_eval_s1(900, meta_p_body, 0u, &sub_torso, 0ULL, 600) == 560);

    /* Frames 9..28 (20 frames!): Locked subject gid=3 turns back (BodyInd only, lower score),
     * while frontal bystander gid=4 appears off-center with high-conf Eye + Face!
     * certain_lock MUST prevent frontal bystander gid=4 from stealing focus! */
    for (uint32_t f = 9u; f <= 28u; ++f) {
        g_sim_now_us += UINT64_C(33333);
        db.frame_id = 1000u + f;
        db.groups[0].part_slot[Z8_CAT_FACE_IND] = -1;
        db.groups[0].part_slot[Z8_CAT_LEYE_IND] = -1;
        db.banks[Z8_CAT_BODY_IND].parts[0].confidence_score = 620;

        db.groups[1].state          = Z8_SUBJ_STATE_ACTIVE;
        db.groups[1].group_id       = 4;
        db.groups[1].selection_rank = Z8_RANK_PRIMARY;
        db.groups[0].selection_rank = Z8_RANK_SECONDARY;
        for (uint32_t c = 0u; c < Z8_NUM_CATEGORIES; ++c) db.groups[1].part_slot[c] = -1;
        db.groups[1].part_slot[Z8_CAT_FACE_IND] = 1;
        db.groups[1].part_slot[Z8_CAT_LEYE_IND] = 1;
        db.groups[1].part_slot[Z8_CAT_BODY_IND] = 1;

        z8_subject_part_t *f2 = &db.banks[Z8_CAT_FACE_IND].parts[1];
        f2->state = Z8_SUBJ_STATE_ACTIVE; f2->group_id = 4;
        f2->det_cx = 132; f2->det_cy = 102; f2->det_w = 32; f2->det_h = 38;
        f2->confidence_score = 860; f2->detect_streak = (uint16_t)(f - 8u);

        z8_subject_part_t *e2 = &db.banks[Z8_CAT_LEYE_IND].parts[1];
        e2->state = Z8_SUBJ_STATE_ACTIVE; e2->group_id = 4;
        e2->det_cx = 128; e2->det_cy = 98; e2->det_w = 10; e2->det_h = 10;
        e2->confidence_score = 870; e2->detect_streak = (uint16_t)(f - 8u);

        z8_subject_part_t *b2 = &db.banks[Z8_CAT_BODY_IND].parts[1];
        b2->state = Z8_SUBJ_STATE_ACTIVE; b2->group_id = 4;
        b2->det_cx = 132; b2->det_cy = 148; b2->det_w = 56; b2->det_h = 80;
        b2->confidence_score = 830; b2->detect_streak = (uint16_t)(f - 8u);

        memset(&sl, 0, sizeof(sl));
        sl.count = 2u;
        sl.entries[0] = (z8_selection_entry_t){
            .action_mode       = 2,
            .group_id          = 4,
            .input_cat         = Z8_CAT_FACE_IND,
            .selection_rank    = Z8_RANK_PRIMARY,
            .priority_flag     = 1,
            .selected_part_cat = Z8_CAT_LEYE_IND,
            .rect_x            = 128,
            .rect_y            = 98,
            .rect_w            = 10,
            .rect_h            = 10
        };
        sl.entries[1] = (z8_selection_entry_t){
            .action_mode       = 2,
            .group_id          = 3,
            .input_cat         = Z8_CAT_BODY_IND,
            .selection_rank    = Z8_RANK_SECONDARY,
            .priority_flag     = 0,
            .selected_part_cat = Z8_CAT_BODY_IND,
            .rect_x            = 188,
            .rect_y            = 144,
            .rect_w            = 64,
            .rect_h            = 88
        };
        z8_commit_ctx_t ctx = { .db = &db, .selection_list = &sl, .frame_id = db.frame_id };
        z8_subject_policy_on_commit(&ctx);
        assert(pol.active_gid == 3 &&
               sl.entries[1].selection_rank == Z8_RANK_PRIMARY &&
               sl.entries[0].selection_rank != Z8_RANK_PRIMARY &&
               "BirdAF certain_lock MUST block frontal bystander from stealing back-turned portrait subject!");
    }

    printf("  [PASS] 6. Portrait CVT1 R1 turn-bridge (Idle 100%% stock) + BirdAF certain_lock anti-steal\n");
}

/* ============================================================================
 * 7. LiveView Real-Time Overlay (Mode 0/1/2), Plane 3 Save/Restore, HUD & TSan
 * ============================================================================ */
static void init_plane3_frame(uint8_t af_frame[0x80], uint8_t boxes[4 * 16], uint16_t cnt, uint32_t primary_clut) {
    memset(af_frame, 0, 0x80);
    memset(boxes, 0, 4 * 16);
    *(uint32_t *)(void *)(af_frame + 0x00u) = 2u; /* pointer arr_va draw_mode */
    *(int16_t  *)(void *)(af_frame + 0x0Cu) = 640;
    *(int16_t  *)(void *)(af_frame + 0x0Eu) = 480;
    *(uintptr_t*)(void *)(af_frame + 0x18u) = (uintptr_t)boxes;
    *(uint16_t *)(void *)(af_frame + 0x20u) = cnt;

    /* Box 0: primary focus box */
    *(int16_t  *)(void *)(boxes + 0x00u) = 3;
    *(int16_t  *)(void *)(boxes + 0x04u) = 280;
    *(int16_t  *)(void *)(boxes + 0x06u) = 140;
    *(int16_t  *)(void *)(boxes + 0x08u) = 64;
    *(int16_t  *)(void *)(boxes + 0x0Au) = 64;
    *(uint32_t *)(void *)(boxes + 0x0Cu) = UINT32_C(0x00010000) | primary_clut;

    if (cnt >= 2u) {
        /* Box 1: secondary gray bystander box (CLUT 4) -> must never be recolored! */
        *(int16_t  *)(void *)(boxes + 16u + 0x00u) = 2;
        *(int16_t  *)(void *)(boxes + 16u + 0x04u) = 100;
        *(int16_t  *)(void *)(boxes + 16u + 0x06u) = 150;
        *(int16_t  *)(void *)(boxes + 16u + 0x08u) = 48;
        *(int16_t  *)(void *)(boxes + 16u + 0x0Au) = 48;
        *(uint32_t *)(void *)(boxes + 16u + 0x0Cu) = UINT32_C(0x00010000) | 4u;
    }
}

static void *ovl_tsan_writer(void *arg) {
    const int16_t *z = (const int16_t *)arg;
    crop_capture_t cap = { .tensor = z };
    z8_pose18_subj_t s;
    memset(&s, 0, sizeof(s));
    s.gid = 7; s.is_vip = 1u; s.has_body = 1u;
    s.body_cx = 192; s.body_cy = 124; s.body_w = 56; s.body_h = 72;
    for (uint32_t i = 1u; i <= 1500u; ++i) {
        z8_pose18_apply_ex(1u, (uint8_t)(i % 3u));
        (void)z8_pose18_people_step(&s, 1u, 7, 2000u + i, 18000u, 0u, 2u, 0u,
                                    mock_pose_exec, &cap, NULL, NULL, NULL, NULL);
        z8_pose18_note_protagonist_box(7, 2000u + i, 384, 256, 192, 92, 26, (uint8_t)(i & 1u));
        if ((i & 3u) == 0u) {
            z8_pose18_note_sub_path(7, 2000u + i, Z8_POSE18_PATH_SUB_C2);
        }
    }
    return NULL;
}

static void *ovl_tsan_plane3_reader(void *arg) {
    (void)arg;
    uint8_t af_frame[0x80], orig_frame[0x80];
    uint8_t boxes[4 * 16], orig_boxes[4 * 16];
    _Alignas(16) uint8_t skel_boxes[32 * 16];
    init_plane3_frame(af_frame, boxes, 2u, 3u);
    memcpy(orig_frame, af_frame, sizeof(af_frame));
    memcpy(orig_boxes, boxes, sizeof(boxes));

    for (uint32_t i = 0u; i < 3000u; ++i) {
        z8_fp_p3_pose_save_t save;
        int applied = z8_fp_plane3_pose18_overlay_apply(af_frame, &save, skel_boxes, 0);
        if (applied) {
            uint16_t cur_cnt = *(const uint16_t *)(const void *)(af_frame + 0x20u);
            assert(cur_cnt >= 2u && cur_cnt <= 32u);
            z8_fp_plane3_pose18_overlay_restore(af_frame, &save);
        }
        assert(memcmp(af_frame, orig_frame, sizeof(af_frame)) == 0);
        assert(memcmp(boxes, orig_boxes, sizeof(boxes)) == 0);
    }
    return NULL;
}

static void *ovl_tsan_status_reader(void *arg) {
    (void)arg;
    char status[32];
    static _Alignas(8) uint8_t stick_buf[24u + 320u * 480u * 4u];
    for (uint32_t i = 0u; i < 1500u; ++i) {
        z8_pose18_show_status(NULL, status);
        assert(strlen(status) <= 31u);
        (void)z8_ai_hud_status();
        if (z8_pose18_stick_status() != 0u && (i & 7u) == 0u) {
            uint16_t r[4] = {0};
            uint32_t bytes = 0u;
            (void)z8_pose18_stick_compose_scene(720u, 480u, stick_buf, sizeof(stick_buf), r, &bytes);
        }
    }
    return NULL;
}

static void test_liveview_overlay_plane3_and_hud(void) {
    memset(&z8_nf_host_ctrl, 0, sizeof(z8_nf_host_ctrl));
    z8_nf_host_ctrl.magic        = Z8_NF_CTRL_MAGIC;
    z8_nf_host_ctrl.safe_bypass  = 0u;
    z8_nf_host_ctrl.enabled_mask = Z8_NF_MOD_FACEPRIO | Z8_NF_MOD_AF_B1;
    memset(&z8_ai_ui_host_state, 0, sizeof(z8_ai_ui_host_state));
    z8_ai_ui_host_state.magic        = Z8_AI_UI_STATE_MAGIC;
    z8_ai_ui_host_state.enroll_state = Z8_ENROLL_IDLE;
    z8_sq_host_liveview_ok = 1u;
    z8_sq_host_imenu_open  = 0u;

    z8_subject_db_t db;
    memset(&db, 0, sizeof(db));
    db.frame_id = 1500u;
    z8_ai_bluebox_set_host_route_c(&db, NULL, 384, 256);

    static int16_t z[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N];
    clear_pose_tensor(z);
    const int full_kpts[][3] = {
        {0, 24, 8}, {3, 23, 8}, {4, 25, 8}, {17, 24, 10},
        {5, 21, 11}, {6, 27, 11}, {7, 19, 14}, {8, 29, 14},
        {11, 22, 18}, {12, 26, 18}
    };
    add_pose_person_cell(z, 24, 14, 8500, 3400, 4800, -4000, full_kpts, 10);
    crop_capture_t cap = { .tensor = z };
    z8_pose18_subj_t s;
    memset(&s, 0, sizeof(s));
    s.gid = 7; s.is_vip = 1u; s.has_body = 1u;
    s.body_cx = 192; s.body_cy = 124; s.body_w = 56; s.body_h = 72;

    uint8_t af_frame[0x80], orig_frame[0x80];
    uint8_t boxes[4 * 16], orig_boxes[4 * 16];
    _Alignas(16) uint8_t skel_boxes[32 * 16];
    z8_fp_p3_pose_save_t save;

    /* 7A. Mode 0 (Off): 0 Plane 3 changes, z8_ai_hud_status() == 0 */
    z8_pose18_apply_ex(1u, Z8_POSE18_OVL_OFF);
    assert(z8_pose18_people_step(&s, 1u, 7, 1500u, 18000u, 0u, 2u, 0u,
                                 mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);
    init_plane3_frame(af_frame, boxes, 2u, 3u);
    memcpy(orig_frame, af_frame, sizeof(af_frame));
    memcpy(orig_boxes, boxes, sizeof(boxes));
    assert(z8_fp_plane3_pose18_overlay_apply(af_frame, &save, skel_boxes, 0) == 0);
    assert(memcmp(af_frame, orig_frame, sizeof(af_frame)) == 0);
    assert(z8_ai_hud_status() == 0u && "overlay_mode=0 MUST leave z8_ai_hud_status() == 0!");

    /* 7B. Mode 1 (Dual-path box): Pose18 active_path=2 -> Warm Gold (CLUT 8), AF-S Green (CLUT 2) untouched */
    z8_pose18_apply_ex(1u, Z8_POSE18_OVL_DUAL_BOX);
    assert(z8_fp_plane3_pose18_overlay_apply(af_frame, &save, skel_boxes, 0) == 1);
    assert((*(uint32_t *)(void *)(boxes + 0x0Cu) & 0xFFFFu) == 8u && "Pose18 head takeover MUST paint Warm Gold CLUT 8!");
    assert((*(uint32_t *)(void *)(boxes + 16u + 0x0Cu) & 0xFFFFu) == 4u && "Secondary gray CLUT 4 MUST stay untouched!");
    z8_fp_plane3_pose18_overlay_restore(af_frame, &save);
    assert(memcmp(af_frame, orig_frame, sizeof(af_frame)) == 0);
    assert(memcmp(boxes, orig_boxes, sizeof(boxes)) == 0);

    /* Sub-path C2 Eye/Pupil-ROI active_path=1 -> Vivid Sky-Blue (CLUT 11), then restore bit-exact */
    z8_pose18_note_sub_path(7, 1500u, Z8_POSE18_PATH_SUB_C2);
    assert(z8_fp_plane3_pose18_overlay_apply(af_frame, &save, skel_boxes, 0) == 1);
    assert((*(uint32_t *)(void *)(boxes + 0x0Cu) & 0xFFFFu) == 11u && "Core 2 sub-path MUST paint Sky-Blue CLUT 11!");
    z8_fp_plane3_pose18_overlay_restore(af_frame, &save);
    assert(memcmp(boxes, orig_boxes, sizeof(boxes)) == 0);

    /* AF-S Green lock box (CLUT 2) MUST NEVER be recolored! */
    uint8_t green_frame[0x80], green_boxes[4 * 16];
    init_plane3_frame(green_frame, green_boxes, 1u, 2u /* GREEN */);
    assert(z8_fp_plane3_pose18_overlay_apply(green_frame, &save, skel_boxes, 0) == 0);
    assert((*(uint32_t *)(void *)(green_boxes + 0x0Cu) & 0xFFFFu) == 2u);

    /* 7C. Mode 2 (Skeleton + HUD): appends torso bracket + 10 joint node boxes (Sky-Blue head/neck + Gold limbs),
     *     restores af_frame & boxes bit-exact, emits Z8_AI_HUD_POSE_DUAL 60x60 badge, and formats status <= 31 chars! */
    z8_pose18_apply_ex(1u, Z8_POSE18_OVL_SKEL_HUD);
    db.frame_id = 1501u;
    assert(z8_pose18_people_step(&s, 1u, 7, 1501u, 18000u, 0u, 2u, 0u,
                                 mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);
    assert(z8_fp_plane3_pose18_overlay_apply(af_frame, &save, skel_boxes, 0) == 1);
    assert(*(uintptr_t *)(void *)(af_frame + 0x18u) == (uintptr_t)skel_boxes);
    uint16_t skel_cnt = *(uint16_t *)(void *)(af_frame + 0x20u);
    assert(skel_cnt == 2u + 1u + 10u && "Mode 2 MUST append 1 torso bracket + 10 measured joint nodes (13 boxes <= 32)!");
    assert((*(uint32_t *)(void *)(skel_boxes + 0x0Cu) & 0xFFFFu) == 8u); /* Primary box in skel_boxes -> Gold */
    /* Joint 0 (Nose) -> Sky-Blue CLUT 11; last joint (RHip) -> Warm Gold CLUT 8 */
    assert((*(uint32_t *)(void *)(skel_boxes + 3u * 16u + 0x0Cu) & 0xFFFFu) == 11u);
    assert((*(uint32_t *)(void *)(skel_boxes + 12u * 16u + 0x0Cu) & 0xFFFFu) == 8u);
    /* Original boxes[] array was not even mutated during pointer swap! */
    assert(memcmp(boxes, orig_boxes, sizeof(boxes)) == 0);
    z8_fp_plane3_pose18_overlay_restore(af_frame, &save);
    assert(memcmp(af_frame, orig_frame, sizeof(af_frame)) == 0);
    assert(memcmp(boxes, orig_boxes, sizeof(boxes)) == 0);

    uint32_t hud = z8_ai_hud_status();
    assert((hud & UINT32_C(0x400000FF)) == (UINT32_C(0x40000000) | Z8_AI_HUD_POSE_DUAL));
    uint8_t rgba[Z8_AI_HUD_FP_ICON_SIZE * Z8_AI_HUD_FP_ICON_SIZE * 4u + 16u];
    memset(rgba, 0xA5, sizeof(rgba));
    z8_ai_hud_compose_rgba(hud, 0u, rgba);
    for (uint32_t g = 0u; g < 16u; ++g) {
        assert(rgba[Z8_AI_HUD_FP_ICON_SIZE * Z8_AI_HUD_FP_ICON_SIZE * 4u + g] == 0xA5u);
    }
    uint32_t lit_px = 0u;
    for (uint32_t i = 0u; i < Z8_AI_HUD_FP_ICON_SIZE * Z8_AI_HUD_FP_ICON_SIZE; ++i) {
        if (rgba[i * 4u + 3u] > 0u) lit_px++;
    }
    assert(lit_px > 200u && lit_px < 3000u && "60x60 skeleton HUD badge MUST render crisp non-empty vector glyph!");

    char status_str[32];
    z8_pose18_show_status(NULL, status_str);
    assert(strncmp(status_str, "P18 R:", 6) == 0 && strlen(status_str) <= 31u);

    /* 7E. A followed face keeps its skeleton on the screen, and the focus hears nothing of it */
    {
        z8_pose18_subj_t n = s;
        n.has_face = n.has_eye = 1u; n.face_cx = 192; n.face_cy = 84; n.face_w = 22; n.face_h = 26;
        z8_pose18_overlay_snap_t o;
        uint32_t fid = 1600u, seen = 0u;
        for (uint32_t t = 0u; t < 40u; ++t, fid += 2u) {
            int ran = z8_pose18_people_step(&n, 1u, 7, fid, 18000u, 0u, 0u, t, mock_pose_exec, &cap, NULL, NULL, NULL, NULL);
            assert(ran == ((t & 1u) == 0u ? 1 : 0) && "every other tick is enough for the screen");
            z8_pose18_note_sub_path(7, fid + 1u, Z8_POSE18_PATH_SUB_C2);     /* the eye keeps being refined */
            assert(z8_pose18_get_overlay_snapshot(&o));
            seen += o.n_vis_kpts == 10u;
            int32_t slot = 5; int16_t cx, cy, w, h; int32_t conf;
            assert(!z8_pose18_b1_apply_head(7, 1u, 0u, &slot, 384, 256, fid, 0, 192, 124, 56, 72, &cx, &cy, &w, &h, &conf));
        }
        assert(seen == 40u && o.active_path == Z8_POSE18_PATH_SUB_C2);
        db.frame_id = fid;
        assert(z8_fp_plane3_pose18_overlay_apply(af_frame, &save, skel_boxes, 0) == 1);
        assert(*(uint16_t *)(void *)(af_frame + 0x20u) == 2u + 1u + 10u);
        assert((*(uint32_t *)(void *)(skel_boxes + 0x0Cu) & 0xFFFFu) == 11u && "the eye box keeps its own colour");
        z8_fp_plane3_pose18_overlay_restore(af_frame, &save);
        assert(memcmp(boxes, orig_boxes, sizeof(boxes)) == 0);
        /* The eye pass takes three ticks of four, and 120 Hz pictures: no blinking */
        for (uint32_t t = 0u; t < 40u; ++t, fid += 4u) {
            (void)z8_pose18_people_step(&n, 1u, 7, fid, 18000u, (t & 3u) != 0u, 0u, t, mock_pose_exec, &cap, NULL, NULL, NULL, NULL);
            z8_pose18_note_sub_path(7, fid + 3u, Z8_POSE18_PATH_SUB_C2);
            assert(z8_pose18_get_overlay_snapshot(&o) && o.n_vis_kpts == 10u);
        }
        /* The eye pass has every tick: the joints leave after four */
        for (uint32_t t = 0u; t < 6u; ++t, fid += 2u) {
            assert(!z8_pose18_people_step(&n, 1u, 7, fid, 18000u, 1u, 0u, t, mock_pose_exec, &cap, NULL, NULL, NULL, NULL));
            z8_pose18_note_sub_path(7, fid, Z8_POSE18_PATH_SUB_C2);
        }
        assert(z8_pose18_get_overlay_snapshot(&o) && o.n_vis_kpts == 0u && o.torso_box_q6[2] == 0);
        /* Another person never inherits them, a slow tick and the other overlay modes never run the network */
        assert(z8_pose18_people_step(&n, 1u, 7, fid, 18000u, 0u, 0u, 0u, mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);
        n.gid = 8;
        assert(!z8_pose18_people_step(&n, 1u, 8, fid + 1u, 18000u, 0u, 0u, 1u, mock_pose_exec, &cap, NULL, NULL, NULL, NULL));
        z8_pose18_note_sub_path(8, fid + 1u, Z8_POSE18_PATH_SUB_C2);
        assert(z8_pose18_get_overlay_snapshot(&o) && o.gid == 8 && o.n_vis_kpts == 0u);
        assert(!z8_pose18_people_step(&n, 1u, 8, fid + 2u, 32000u, 0u, 0u, 0u, mock_pose_exec, &cap, NULL, NULL, NULL, NULL));
        z8_pose18_apply_ex(1u, Z8_POSE18_OVL_DUAL_BOX);
        assert(!z8_pose18_people_step(&n, 1u, 8, fid + 3u, 18000u, 0u, 0u, 0u, mock_pose_exec, &cap, NULL, NULL, NULL, NULL));
        z8_pose18_apply_ex(1u, Z8_POSE18_OVL_SKEL_HUD);
        /* A poor result makes the next pass look at the other region; a good one keeps the region */
        static int16_t nobody[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N];
        clear_pose_tensor(nobody);
        crop_capture_t none = { .tensor = nobody };
        n.gid = 7; n.body_w = 40; n.body_h = 40;
        int32_t wd[4];
        for (uint32_t t = 0u; t < 4u; ++t, fid += 2u) {
            assert(z8_pose18_people_step(&n, 1u, 7, fid + 10u, 18000u, 0u, 0u, 2u * t, mock_pose_exec, &none, NULL, NULL, NULL, NULL) == 1 || none.calls == t + 1u);
            wd[t] = none.last_w;
        }
        assert(none.calls == 4u && wd[0] == wd[2] && wd[1] == wd[3] && wd[0] != wd[1]);
        int32_t lo = wd[0] < wd[1] ? wd[0] : wd[1], hi = wd[0] < wd[1] ? wd[1] : wd[0];
        assert(hi * 10 >= lo * 16 && hi * 10 <= lo * 17);
        /* Focus passes (nothing native left) always use the close region */
        z8_pose18_subj_t back = n;
        back.has_face = back.has_eye = back.has_head = 0u;
        for (uint32_t t = 0u; t < 2u; ++t, fid += 2u) {
            (void)z8_pose18_people_step(&back, 1u, 7, fid + 10u, 18000u, 0u, 2u, 2u * t, mock_pose_exec, &none, NULL, NULL, NULL, NULL);
            assert(none.calls == 5u + t && none.last_w == lo);
        }
        n.body_w = s.body_w; n.body_h = s.body_h;
        int32_t kept = 0;
        for (uint32_t t = 0u; t < 6u; ++t, fid += 2u) {
            assert(z8_pose18_people_step(&n, 1u, 7, fid + 10u, 18000u, 0u, 0u, 2u * t, mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);
            if (t > 0u) assert(cap.last_w == kept);
            kept = cap.last_w;
        }
    }

    /* 7D. Multi-thread TSan stress test across People worker + 120 Hz Plane 3 + Menu/HUD */
    db.frame_id = 0u; /* disable fixed frame_id age cutoff during rollingfid stress */
    pthread_t t_w, t_p3, t_st;
    assert(pthread_create(&t_w,  NULL, ovl_tsan_writer,        z)    == 0);
    assert(pthread_create(&t_p3, NULL, ovl_tsan_plane3_reader, NULL) == 0);
    assert(pthread_create(&t_st, NULL, ovl_tsan_status_reader, NULL) == 0);
    assert(pthread_join(t_w,  NULL) == 0);
    assert(pthread_join(t_p3, NULL) == 0);
    assert(pthread_join(t_st, NULL) == 0);

    z8_pose18_apply_ex(0u, Z8_POSE18_OVL_OFF);
    z8_ai_bluebox_set_host_route_c(NULL, NULL, 384, 256);
    printf("  [PASS] 7. LiveView overlay (Mode 0/1/2), Plane 3 bit-exact save/restore, 60x60 HUD & TSan stress\n");
}

/* ============================================================================
 * 8. Portrait-AF v3: Shallow-DoF Pupil Strip Selector (D_fix) & Sony White Stick-Figure
 * ============================================================================ */
static void test_dfix_pupil_strip_and_sony_stick_overlay(void) {
    /* 8A. Live (F_max / F_cur)^2 aperture-scaled lens SA focus-shift compensation:
     *     50mm f/1.2 -> +7.5 um (1920 fw); stopped down to f/2.4 (614 q8) -> 1920 / 4 = 480 fw;
     *     85mm f/1.2 -> +5.5 um (1408 fw); 135mm f/1.8 -> +1.0 um (256 fw). */
    int32_t sa_50_f12 = z8_pose18_pupil_calc_sa_fw(50 * 256, 307u);
    int32_t sa_50_f24 = z8_pose18_pupil_calc_sa_fw(50 * 256, 614u);
    int32_t sa_85_f12 = z8_pose18_pupil_calc_sa_fw(85 * 256, 307u);
    int32_t sa_135_18 = z8_pose18_pupil_calc_sa_fw(135 * 256, 461u);
    assert(sa_50_f12 == 1920 && "50mm f/1.2 MUST apply +7.5 um (1920 fw) iris SA offset!");
    assert(sa_50_f24 >= 475 && sa_50_f24 <= 485 && "50mm @ f/2.4 MUST scale as (1.2/2.4)^2 = 1/4 (+1.875 um)!");
    assert(sa_85_f12 == 1408 && "85mm f/1.2 MUST apply +5.5 um (1408 fw) iris SA offset!");
    assert(sa_135_18 == 256  && "135mm f/1.8 MUST apply +1.0 um (256 fw) iris SA offset!");

    /* 8B. D_fix pupil_strip_core: Eyelash front-focus rejection!
     *     Suppose head reference d_head = 0 fw, while row 8 cols 12..15 inside eye box have:
     *     c=12: upper eyelash at -140 um (-35840 fw), c=13: cornea/iris at -18 um (-4608 fw),
     *     c=14: limbus at -8 um (-2048 fw), c=15: far hair at +290 um (> d_head + 260 um bg_guard).
     *     Stock argmin would pick eyelash (-35840 fw -> front-focused!); D_fix MUST reject the
     *     +290 um background bleed AND reject the -140 um lash spike via [10..240 um] 67th-pct plateau,
     *     returning the iris/limbus plateau + SA micro-offset! */
    int32_t  dist_grid[29 * 17];
    uint16_t rank_grid[29 * 17];
    for (int i = 0; i < 29 * 17; ++i) {
        dist_grid[i] = INT32_C(0x7fffffff);
        rank_grid[i] = 9u;
    }
    dist_grid[8 * 29 + 12] = -140 * 256; rank_grid[8 * 29 + 12] = 0u;
    dist_grid[8 * 29 + 13] =  -18 * 256; rank_grid[8 * 29 + 13] = 0u;
    dist_grid[8 * 29 + 14] =   -8 * 256; rank_grid[8 * 29 + 14] = 0u;
    dist_grid[8 * 29 + 15] =  290 * 256; rank_grid[8 * 29 + 15] = 0u;
    /* Also add a top lash strip at row 7 (ys0=2320..2416) with only 20 px overlap (< 46 px!) at -220 um */
    dist_grid[7 * 29 + 13] = -220 * 256; rank_grid[7 * 29 + 13] = 0u;

    /* Eye box in sensor px: x=[3872..4256] (scx=4064, sw=384), y=[2396..2704] (scy=2550, sh=308) ->
     * row 7 has ov_y = 2416 - 2396 = 20 px (< 46 px -> rejected!), row 8 has ov_y = 96 px (accepted!) */
    const int16_t eye_box_spx[4] = { 4064, 2550, 384, 308 };
    uint16_t cell_out[2] = { 0u, 0u };
    int32_t picked = z8_pose18_pupil_eval_strip_host(
        /*is_eye=*/1, eye_box_spx, /*strip_ph=*/0, /*pred=*/0, /*d_head=*/0,
        /*behind_state=*/1, sa_85_f12, /*ema_conf=*/6,
        dist_grid, rank_grid, /*col_lo=*/11, /*col_hi=*/16, /*row_lo=*/7, /*row_hi=*/9, cell_out
    );
    assert(picked > -30 * 256 && picked < 10 * 256 && cell_out[1] == 8u &&
           "D_fix pupil_strip_core MUST reject <46px top strip, -140um eyelash spike, AND +290um overhang!");

    /* D_fix [cap]: when nearest eye strip is behind d_head + 42 um (e.g. +85 um background bleed through gap),
     * pupil_strip_core MUST return INV_DIST rather than pulling focus behind the head! */
    dist_grid[8 * 29 + 12] = 85 * 256;
    dist_grid[8 * 29 + 13] = 92 * 256;
    rank_grid[8 * 29 + 14] = 9u;
    rank_grid[8 * 29 + 15] = 9u;
    int32_t picked_cap = z8_pose18_pupil_eval_strip_host(
        1, eye_box_spx, 0, 0, /*d_head=*/0, 1, 0, 6,
        dist_grid, rank_grid, 12, 16, 8, 9, cell_out
    );
    assert(picked_cap == INT32_C(0x7fffffff) &&
           "D_fix [cap] MUST reject eye strips > d_head + 42 um so focus never slips to background!");

    /* 8C. Tightened People-mode 160 um Face->Iris EMA guard (vs stock 200 um):
     *     A -180 um jump (> 160 um) with active confidence MUST clamp w2 back to expected (d_head + step)! */
    int32_t  ema_step = -10 * 256, ema_conf = 8, prev_hw = 600, w2 = -190 * 256;
    uint32_t cells_p[3] = { 0x0008000Du, 0x0008000Cu, 0x0008000Eu };
    uint8_t  flags_b[3] = { 1u, 1u, 1u };
    uint32_t w8 = 0u, w9 = 0u, w1 = 0u;
    assert(z8_pose18_pupil_eval_ema_host(
        &ema_step, &ema_conf, &prev_hw, /*d_head=*/0,
        /*d_eye1=*/-190 * 256 /* |d_eye - expected| = 180 um > 160 um! */,
        /*d_eye2=*/INT32_C(0x7fffffff), /*picked_sel=*/1, /*head_w_spx=*/600u,
        cells_p, flags_b, &w2, &w8, &w9, &w1) == 1);
    assert(w2 == -10 * 256 && w8 == cells_p[0] &&
           "180 um (>160 um) Face->Iris jump MUST be rejected by People EMA guard!");

    w2 = -110 * 256;
    assert(z8_pose18_pupil_eval_ema_host(
        &ema_step, &ema_conf, &prev_hw, /*d_head=*/0,
        /*d_eye1=*/-110 * 256 /* |d_eye - expected| = 100 um <= 160 um! */,
        /*d_eye2=*/INT32_C(0x7fffffff), /*picked_sel=*/1, /*head_w_spx=*/600u,
        cells_p, flags_b, &w2, &w8, &w9, &w1) == 1);
    assert(w2 == -110 * 256 && w8 == cells_p[1] &&
           "100 um (<=160 um) genuine iris offset MUST pass People EMA guard!");

    /* 8D. Sony A7R-Style White Stick-Figure RGBA Renderer (DISPLAY.md):
     *     Verify white limbs (249,252,255) + dark outline (8,16,29), crosshair present when
     *     cranial head is measured (Tier 1) vs crosshair OMITTED when only neck+shoulders are
     *     measured (Tier 2), 60/120 Hz translation shift, and instant clear on Off / gid=-1! */
    static _Alignas(8) uint8_t sbuf_cran[24u + 320u * 480u * 4u];
    static _Alignas(8) uint8_t sbuf_neck[24u + 320u * 480u * 4u];
    static int16_t z[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N];
    crop_capture_t cap = { .tensor = z };
    z8_pose18_subj_t s;
    memset(&s, 0, sizeof(s));
    s.gid = 5; s.is_vip = 1u; s.has_body = 1u;
    s.body_cx = 192; s.body_cy = 124; s.body_w = 56; s.body_h = 72;

    z8_pose18_on_start();
    z8_pose18_apply_ex(1u, Z8_POSE18_OVL_SKEL_HUD);

    /* Tier 1 (cranial nose+ears + neck+shoulders+elbows+hips+knees -> has_measured_head == 1 -> WITH crosshair) */
    clear_pose_tensor(z);
    const int cran_kpts[][3] = {
        {0, 24, 8}, {3, 23, 8}, {4, 25, 8}, {17, 24, 10},
        {5, 21, 11}, {6, 27, 11}, {7, 19, 14}, {8, 29, 14},
        {11, 22, 18}, {12, 26, 18}, {13, 22, 21}, {14, 26, 21}
    };
    add_pose_person_cell(z, 24, 14, 8500, 1800, 3000, 2000, cran_kpts, 12);
    assert(z8_pose18_people_step(&s, 1u, 5, 3000u, 18000u, 0u, 2u, 0u,
                                 mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);
    uint32_t tok1 = z8_pose18_stick_status();
    assert((tok1 & UINT32_C(0xFF000000)) == UINT32_C(0x20000000));
    uint16_t r1[4] = {0};
    uint32_t b1 = 0u;
    assert(z8_pose18_stick_compose_scene(720u, 480u, sbuf_cran, sizeof(sbuf_cran), r1, &b1) == 1);
    assert(r1[2] > 24u && r1[2] <= 320u && r1[3] > 40u && r1[3] <= 480u && b1 > 24u);

    uint32_t white_px_cran = 0u, dark_px_cran = 0u;
    for (uint32_t p = 24u; p + 3u < b1; p += 4u) {
        if (sbuf_cran[p + 3u] == 0u) continue;
        if (sbuf_cran[p] >= 230u && sbuf_cran[p + 1u] >= 235u && sbuf_cran[p + 2u] >= 240u) white_px_cran++;
        else if (sbuf_cran[p] <= 30u && sbuf_cran[p + 1u] <= 40u && sbuf_cran[p + 2u] <= 60u) dark_px_cran++;
    }
    assert(white_px_cran > 120u && dark_px_cran > 80u &&
           "Sony stick-figure MUST render crisp white limbs (249,252,255) with dark outline (8,16,29)!");

    /* Tier 2 (pure back-turned neck+shoulders+elbows+hips+knees, ZERO cranial points -> NO crosshair!) */
    z8_pose18_apply_ex(1u, Z8_POSE18_OVL_OFF);
    assert(z8_pose18_stick_status() == 0u && "Switching overlay Off MUST immediately clear stick state!");
    z8_pose18_apply_ex(1u, Z8_POSE18_OVL_SKEL_HUD);
    assert(z8_pose18_stick_status() == 0u && "Re-enabling SKEL_HUD MUST NOT resurrect stale pre-Off skeleton!");

    clear_pose_tensor(z);
    const int neck_only_kpts[][3] = {
        {17, 24, 10},
        {5, 21, 11}, {6, 27, 11}, {7, 19, 14}, {8, 29, 14},
        {11, 22, 18}, {12, 26, 18}, {13, 22, 21}, {14, 26, 21}
    };
    add_pose_person_cell(z, 24, 14, 8500, 1800, 3000, -4500, neck_only_kpts, 9);
    assert(z8_pose18_people_step(&s, 1u, 5, 3010u, 18000u, 0u, 2u, 0u,
                                 mock_pose_exec, &cap, NULL, NULL, NULL, NULL) == 1);
    uint16_t r2[4] = {0};
    uint32_t b2 = 0u;
    assert(z8_pose18_stick_compose_scene(720u, 480u, sbuf_neck, sizeof(sbuf_neck), r2, &b2) == 1);
    uint32_t white_px_neck = 0u;
    for (uint32_t p = 24u; p + 3u < b2; p += 4u) {
        if (sbuf_neck[p + 3u] > 0u && sbuf_neck[p] >= 230u) white_px_neck++;
    }
    assert(white_px_neck > 100u && white_px_neck < white_px_cran &&
           "DISPLAY.md: Neck/shoulder-only head inference MUST omit the head crosshair axes!");

    /* 60/120 Hz protagonist translation shift + transposed portrait (480x720) + instant clear on gid=-1 */
    z8_pose18_note_protagonist_box(5, 3011u, 384, 256, 212 /* +20 CV px right */, 84, 26, 2u);
    uint16_t r_shift[4] = {0};
    uint32_t b_shift = 0u;
    assert(z8_pose18_stick_compose_scene(720u, 480u, sbuf_neck, sizeof(sbuf_neck), r_shift, &b_shift) == 1);
    assert(r_shift[0] > r2[0] && "60/120 Hz protagonist head delta MUST translate persisted skeleton smoothly!");
    assert(z8_pose18_stick_compose_scene(480u, 720u, sbuf_neck, sizeof(sbuf_neck), r_shift, &b_shift) == 1);
    z8_pose18_note_protagonist_box(-1, 3012u, 384, 256, 0, 0, 0, 0u);
    assert(z8_pose18_stick_status() == 0u && "Tracking release (gid=-1) MUST clear stick-figure immediately!");

    /* 8E. Codex Round 6 Edge-Case Regression Checks:
     *     - Reuse same gid without new pose after release MUST stay 0 (no ghost resurrection)
     *     - Stale pre-Off->On DSP completion with older frame_id MUST stay 0
     *     - Single unconfirmed 1-frame eye step MUST NOT bias subsequent eye-less frame
     *     - Extreme INT32_MAX / -INT32_MAX fuzz inputs MUST have 0 UBSan signed overflows */
    extern void z8_pose18_stick_set_mode(uint32_t generation, uint8_t overlay_mode);
    extern void z8_pose18_stick_ingest_person(
        uint32_t generation, int32_t gid, uint32_t frame_id,
        int32_t head_cx_q6, int32_t head_cy_q6, int32_t head_h_q6,
        uint8_t has_measured_head, const z8_pose18_person_t *p_full_q6);
    z8_pose18_note_protagonist_box(5, 3013u, 384, 256, 212, 84, 26, 1u);
    assert(z8_pose18_stick_status() == 0u && "Reusing gid=5 after release without new pose MUST stay cleared!");

    z8_pose18_stick_set_mode(77u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_person_t p77;
    memset(&p77, 0, sizeof(p77));
    p77.measured = (1u << 17u);
    p77.xy[17][0] = 6400; p77.xy[17][1] = 7680; p77.conf[17] = 30000u;
    z8_pose18_stick_ingest_person(77u, 1, 10u, 6400, 6400, 1280, 1u, &p77);
    z8_pose18_note_protagonist_box(1, 10u, 384, 256, 100, 100, 20, 1u);
    assert(z8_pose18_stick_status() != 0u);
    z8_pose18_note_protagonist_box(-1, 11u, 384, 256, 0, 0, 0, 0u);
    assert(z8_pose18_stick_status() == 0u);
    z8_pose18_note_protagonist_box(1, 12u, 384, 256, 100, 100, 20, 1u);
    assert(z8_pose18_stick_status() == 0u);
    z8_pose18_stick_set_mode(77u, Z8_POSE18_OVL_OFF);
    z8_pose18_stick_set_mode(77u, Z8_POSE18_OVL_SKEL_HUD);
    assert(z8_pose18_stick_status() == 0u);
    z8_pose18_stick_ingest_person(77u, 1, 10u, 6400, 6400, 1280, 1u, &p77);
    assert(z8_pose18_stick_status() == 0u && "Stale pre-toggle DSP completion MUST be rejected!");

    /* 8F. e5-R12 Edge-Case & Anatomical / Real-TTL / 2D-Overlap / 9x9-SAD Verification:
     *     1. A -> B -> A subject switch without new pose MUST stay 0 (no ghost A resurrection)
     *     2. >0.75*H jump and return to old position without new pose MUST stay 0
     *     3. Off -> On with un-watermarked stale fid=101 arriving after B1 fid=102 MUST be rejected
     *     4. Release -> submit illegal fid=0 MUST be rejected
     *     5. Out-of-order completion 110 -> 108 MUST keep 110 (never overwrite with older pose)
     *     6. Neck-only refresh at fid=119 MUST NOT resurrect arms measured at fid=100 (expired >150ms)
     *     7. UINT32_MAX modular wrap-around MUST preserve short valid TTL without false expiry
     *     8. Partial single-shoulder skeleton (Neck occluded) MUST render; 2D vertical separation at
     *        identical X MUST NOT hide hands; 9x9 Y-luma SAD MUST track moving wrist between inferences */
    z8_pose18_stick_set_fid_hz(60u);
    z8_pose18_stick_set_mode(88u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_note_protagonist_box(1, 50u, 384, 256, 100, 100, 20, 1u);
    z8_pose18_stick_ingest_person(88u, 1, 50u, 6400, 6400, 1280, 1u, &p77);
    assert(z8_pose18_stick_status() != 0u);
    /* 1. A -> B -> A without new pose */
    z8_pose18_note_protagonist_box(2, 51u, 384, 256, 200, 100, 20, 1u);
    assert(z8_pose18_stick_status() == 0u);
    z8_pose18_note_protagonist_box(1, 52u, 384, 256, 100, 100, 20, 1u);
    assert(z8_pose18_stick_status() == 0u && "A -> B -> A without new pose MUST NEVER resurrect old skeleton!");

    /* 2. >0.75*H jump and return without new pose */
    z8_pose18_stick_ingest_person(88u, 1, 53u, 6400, 6400, 1280, 1u, &p77);
    assert(z8_pose18_stick_status() != 0u);
    z8_pose18_note_protagonist_box(1, 54u, 384, 256, 160 /* +60px > 0.75*20 */, 100, 20, 1u);
    assert(z8_pose18_stick_status() == 0u);
    z8_pose18_note_protagonist_box(1, 55u, 384, 256, 100, 100, 20, 1u);
    assert(z8_pose18_stick_status() == 0u && "Large jump + return without new pose MUST stay cleared!");

    /* 3. Off -> On on fresh generation, B1=102 arrives first, then stale fid=101 arrives */
    z8_pose18_stick_set_mode(89u, Z8_POSE18_OVL_OFF);
    z8_pose18_stick_set_mode(89u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_note_protagonist_box(1, 102u, 384, 256, 100, 100, 20, 1u);
    z8_pose18_stick_ingest_person(89u, 1, 101u, 6400, 6400, 1280, 1u, &p77);
    assert(z8_pose18_stick_status() == 0u && "Pre-epoch fid=101 after B1=102 MUST be rejected!");

    /* 4. Release -> submit fid=0 */
    z8_pose18_note_protagonist_box(-1, 103u, 384, 256, 0, 0, 0, 0u);
    z8_pose18_stick_ingest_person(89u, 1, 0u, 6400, 6400, 1280, 1u, &p77);
    assert(z8_pose18_stick_status() == 0u && "fid=0 MUST always be rejected!");

    /* 5 & 6. Full arm skeleton at fid=200 -> out-of-order fid=198 ignored -> neck-only at fid=219 MUST NOT revive expired arms! */
    z8_pose18_stick_set_mode(90u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_person_t p_arms;
    memset(&p_arms, 0, sizeof(p_arms));
    p_arms.measured = (1u << 17u) | (1u << 5u) | (1u << 6u) | (1u << 7u) | (1u << 8u) | (1u << 9u) | (1u << 10u);
    p_arms.xy[17][0] = 12288; p_arms.xy[17][1] = 7040; p_arms.conf[17] = 28000u;
    p_arms.xy[5][0]  = 11200; p_arms.xy[5][1]  = 7168; p_arms.conf[5]  = 28000u;
    p_arms.xy[6][0]  = 13376; p_arms.xy[6][1]  = 7168; p_arms.conf[6]  = 28000u;
    p_arms.xy[7][0]  =  9920; p_arms.xy[7][1]  = 8000; p_arms.conf[7]  = 28000u;
    p_arms.xy[8][0]  = 14656; p_arms.xy[8][1]  = 8000; p_arms.conf[8]  = 28000u;
    p_arms.xy[9][0]  =  8800; p_arms.xy[9][1]  = 8800; p_arms.conf[9]  = 28000u;
    p_arms.xy[10][0] = 15776; p_arms.xy[10][1] = 8800; p_arms.conf[10] = 28000u;
    z8_pose18_note_protagonist_box(3, 200u, 384, 256, 192, 92, 24, 1u);
    z8_pose18_stick_ingest_person(90u, 3, 200u, 12288, 5888, 1536, 1u, &p_arms);
    uint16_t rect_full[4] = {0}, rect_neck[4] = {0};
    uint32_t bytes_tmp = 0u;
    assert(z8_pose18_stick_compose_scene(720u, 480u, sbuf_neck, sizeof(sbuf_neck), rect_full, &bytes_tmp) == 1);
    /* Out-of-order fid=198 with tiny neck-only must NOT overwrite fid=200 full arms */
    z8_pose18_person_t p_neck_only;
    memset(&p_neck_only, 0, sizeof(p_neck_only));
    p_neck_only.measured = (1u << 17u);
    p_neck_only.xy[17][0] = 12288; p_neck_only.xy[17][1] = 7040; p_neck_only.conf[17] = 28000u;
    z8_pose18_stick_ingest_person(90u, 3, 198u, 12288, 5888, 1536, 1u, &p_neck_only);
    assert(z8_pose18_stick_compose_scene(720u, 480u, sbuf_neck, sizeof(sbuf_neck), rect_neck, &bytes_tmp) == 1);
    assert(rect_neck[2] == rect_full[2] && "Out-of-order fid=198 MUST NOT overwrite fid=200 full arms!");
    /* Advance to fid=219 (19 frames @ 60Hz = 316 ms > 150ms elbow & 100ms wrist TTL):
     * refreshing ONLY neck at fid=219 MUST shrink bounding width back to head-only! */
    z8_pose18_note_protagonist_box(3, 219u, 384, 256, 192, 92, 24, 1u);
    z8_pose18_stick_ingest_person(90u, 3, 219u, 12288, 5888, 1536, 1u, &p_neck_only);
    assert(z8_pose18_stick_compose_scene(720u, 480u, sbuf_neck, sizeof(sbuf_neck), rect_neck, &bytes_tmp) == 1);
    assert(rect_neck[2] * 2 < rect_full[2] && "Neck-only refresh at fid=219 MUST NOT resurrect expired fid=200 arms!");

    /* 7. UINT32_MAX modular wrap-around + Partial single-shoulder skeleton (Neck occluded) */
    z8_pose18_stick_set_mode(91u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_person_t p_part;
    memset(&p_part, 0, sizeof(p_part));
    p_part.measured = (1u << 5u) | (1u << 7u) | (1u << 9u); /* Left shoulder + elbow + wrist ONLY, Neck=0! */
    p_part.xy[5][0] = 11200; p_part.xy[5][1] = 7168; p_part.conf[5] = 26000u;
    p_part.xy[7][0] = 10000; p_part.xy[7][1] = 8100; p_part.conf[7] = 26000u;
    p_part.xy[9][0] =  9000; p_part.xy[9][1] = 8900; p_part.conf[9] = 26000u;
    z8_pose18_note_protagonist_box(4, UINT32_MAX - 1u, 384, 256, 192, 92, 24, 1u);
    z8_pose18_stick_ingest_person(91u, 4, UINT32_MAX - 1u, 12288, 5888, 1536, 1u, &p_part);
    z8_pose18_note_protagonist_box(4, 2u /* wrapped across UINT32_MAX (+4 frames < 100ms) */, 384, 256, 192, 92, 24, 1u);
    assert(z8_pose18_stick_status() != 0u &&
           "Partial single-shoulder skeleton MUST be admitted AND survive UINT32_MAX wrap-around!");

    /* 8. Pure-integer 648-byte 9x9 Y-luma SAD inter-frame wrist tracking */
    static uint8_t y0_img[384u * 256u], y1_img[384u * 256u];
    memset(y0_img, 40, sizeof(y0_img));
    memset(y1_img, 40, sizeof(y1_img));
    /* Place a high-contrast 5x5 bright wrist feature at (137, 137) on frame 300, shifted by (+4, -3) px on frame 301 */
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            uint8_t val = (uint8_t)(180 + dx * 12 + dy * 9);
            y0_img[(137 + dy) * 384 + (137 + dx)] = val;
            y1_img[(134 + dy) * 384 + (141 + dx)] = val;
            /* Also textured elbow at (155, 125) */
            y0_img[(125 + dy) * 384 + (155 + dx)] = val;
            y1_img[(125 + dy) * 384 + (155 + dx)] = val;
        }
    }
    z8_pose18_stick_set_mode(92u, Z8_POSE18_OVL_SKEL_HUD);
    p_arms.xy[7][0] = (int16_t)(155 * 64); p_arms.xy[7][1] = (int16_t)(125 * 64);
    p_arms.xy[9][0] = (int16_t)(137 * 64); p_arms.xy[9][1] = (int16_t)(137 * 64);
    z8_pose18_note_protagonist_box(6, 300u, 384, 256, 192, 92, 24, 1u);
    z8_pose18_stick_ingest_person(92u, 6, 300u, 12288, 5888, 1536, 1u, &p_arms);
    z8_pose18_stick_seed_luma_y8(92u, 6, 300u, y0_img, 384u);
    uint16_t r_sad0[4] = {0}, r_sad1[4] = {0};
    assert(z8_pose18_stick_compose_scene(384u, 256u, sbuf_neck, sizeof(sbuf_neck), r_sad0, &bytes_tmp) == 1);
    int n_sad = z8_pose18_stick_track_luma_y8(92u, 6, 301u, y1_img, 384u);
    assert(n_sad >= 2 && "9x9 Y-luma SAD MUST refine textured elbow & wrist on inter-inference frame!");
    assert(z8_pose18_stick_compose_scene(384u, 256u, sbuf_neck, sizeof(sbuf_neck), r_sad1, &bytes_tmp) == 1);
    assert(r_sad1[0] > r_sad0[0] && "Leftmost wrist moving +4 px right MUST shift stick bounding rect right!");
    /* Duplicate fid=301 or wrong generation MUST return 0 without double-stepping! */
    assert(z8_pose18_stick_track_luma_y8(92u, 6, 301u, y1_img, 384u) == 0 &&
           "Duplicate frame_id track_luma_y8 MUST return 0!");
    assert(z8_pose18_stick_track_luma_y8(91u, 6, 302u, y1_img, 384u) == 0 &&
           "Mismatched generation track_luma_y8 MUST return 0!");

    /* 8G. Codex R12b Audit Invariants & Lower-Limb Double-X Uncrosser:
     *     - B1 out-of-order 120 -> 101 MUST NOT resurrect expired skeleton
     *     - Duplicate ingest(210) MUST NOT re-ingest or shift coordinates
     *     - worker_clear(402) MUST block late pending submit(401) even when B1 stays at 400
     *     - Identical image SAD step MUST NOT add extra snapshot drift (pos_fid aligned)
     *     - Double-X frontal knees (11 right, 12 left, 13 left, 14 right, 15 right, 16 left) MUST uncross! */
    extern uint64_t z8_pose18_stick_capture_ticket(uint32_t generation, int32_t gid, uint32_t frame_id);
    extern void z8_pose18_stick_worker_clear(uint32_t generation, uint32_t frame_id);
    extern void z8_pose18_stick_ingest_person_ex(
        uint64_t capture_ticket, uint32_t generation, int32_t gid, uint32_t frame_id,
        int32_t head_cx_q6, int32_t head_cy_q6, int32_t head_h_q6,
        int32_t torso_cx_q6, int32_t torso_cy_q6, uint8_t has_torso_ref,
        uint8_t has_measured_head, const z8_pose18_person_t *p_full_q6);

    z8_pose18_stick_set_mode(93u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_note_protagonist_box(3, 100u, 384, 256, 192, 92, 24, 1u);
    z8_pose18_stick_ingest_person(93u, 3, 100u, 12288, 5888, 1536, 1u, &p_arms);
    assert(z8_pose18_stick_status() != 0u);
    z8_pose18_note_protagonist_box(3, 120u, 384, 256, 192, 92, 24, 1u);
    assert(z8_pose18_stick_status() == 0u && "Pose 100 at B1=120 (@60Hz >300ms) MUST be expired!");
    z8_pose18_note_protagonist_box(3, 101u, 384, 256, 192, 92, 24, 1u);
    assert(z8_pose18_stick_status() == 0u && "Out-of-order late B1=101 after B1=120 MUST NOT resurrect!");

    z8_pose18_stick_set_mode(94u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_note_protagonist_box(3, 400u, 384, 256, 192, 92, 24, 1u);
    z8_pose18_stick_ingest_person(94u, 3, 400u, 12288, 5888, 1536, 1u, &p_arms);
    uint64_t t401 = z8_pose18_stick_capture_ticket(94u, 3, 401u);
    z8_pose18_stick_worker_clear(94u, 402u);
    assert(z8_pose18_stick_status() == 0u);
    z8_pose18_stick_ingest_person_ex(t401, 94u, 3, 401u, 12288, 5888, 1536, 0, 0, 0u, 1u, &p_arms);
    assert(z8_pose18_stick_status() == 0u && "Pending job 401 arriving after worker_clear(402) MUST stay cleared!");
    /* Conversely, newer Pose(810) followed by out-of-order late worker_clear(808) MUST keep Pose(810)! */
    z8_pose18_note_protagonist_box(3, 810u, 384, 256, 192, 92, 24, 1u);
    z8_pose18_stick_ingest_person(94u, 3, 810u, 12288, 5888, 1536, 1u, &p_arms);
    assert(z8_pose18_stick_status() != 0u);
    z8_pose18_stick_worker_clear(94u, 808u);
    assert(z8_pose18_stick_status() != 0u && "Out-of-order late worker_clear(808) MUST NOT wipe newer Pose(810)!");

    /* Double-X lower-limb uncrossing check: narrow vertical legs vs crossed X mid-section */
    z8_pose18_stick_set_mode(95u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_person_t p_dx;
    memset(&p_dx, 0, sizeof(p_dx));
    p_dx.measured = (1u << 17u) | (1u << 11u) | (1u << 12u) | (1u << 13u) | (1u << 14u) | (1u << 15u) | (1u << 16u);
    p_dx.xy[17][0] = (int16_t)(192 * 64); p_dx.xy[17][1] = (int16_t)( 80 * 64); p_dx.conf[17] = 28000u;
    p_dx.xy[11][0] = (int16_t)(204 * 64); p_dx.xy[11][1] = (int16_t)(128 * 64); p_dx.conf[11] = 28000u; /* LHip right */
    p_dx.xy[12][0] = (int16_t)(180 * 64); p_dx.xy[12][1] = (int16_t)(128 * 64); p_dx.conf[12] = 28000u; /* RHip left */
    p_dx.xy[13][0] = (int16_t)(178 * 64); p_dx.xy[13][1] = (int16_t)(172 * 64); p_dx.conf[13] = 28000u; /* LKne SWAPPED left! */
    p_dx.xy[14][0] = (int16_t)(206 * 64); p_dx.xy[14][1] = (int16_t)(172 * 64); p_dx.conf[14] = 28000u; /* RKne SWAPPED right! */
    p_dx.xy[15][0] = (int16_t)(205 * 64); p_dx.xy[15][1] = (int16_t)(216 * 64); p_dx.conf[15] = 28000u; /* LAnk right */
    p_dx.xy[16][0] = (int16_t)(179 * 64); p_dx.xy[16][1] = (int16_t)(216 * 64); p_dx.conf[16] = 28000u; /* RAnk left */
    z8_pose18_note_protagonist_box(7, 500u, 384, 256, 192, 64, 24, 1u);
    z8_pose18_stick_ingest_person(95u, 7, 500u, 192 * 64, 64 * 64, 24 * 64, 1u, &p_dx);
    uint16_t r_dx[4] = {0};
    assert(z8_pose18_stick_compose_scene(384u, 256u, sbuf_neck, sizeof(sbuf_neck), r_dx, &bytes_tmp) == 1);
    /* Verify center gap between vertical legs (x=192, y=150 & y=194 in local canvas) is transparent (NOT crossed X)! */
    {
        uint32_t cw = (uint32_t)sbuf_neck[0] | ((uint32_t)sbuf_neck[1] << 8u);
        uint32_t ch = (uint32_t)sbuf_neck[4] | ((uint32_t)sbuf_neck[5] << 8u);
        int32_t mid_x = (int32_t)(cw / 2u);
        int32_t thigh_mid_y = (int32_t)((150 - (int32_t)r_dx[1]) * (int32_t)ch / (int32_t)r_dx[3]);
        assert(thigh_mid_y > 0 && (uint32_t)thigh_mid_y < ch);
        uint8_t mid_alpha = sbuf_neck[24u + ((uint32_t)thigh_mid_y * cw + (uint32_t)mid_x) * 4u + 3u];
        assert(mid_alpha == 0u && "Double-X swapped knees MUST be uncrossed into clean parallel vertical legs!");
    }

    {
        int32_t st1 = 0, cf1 = 0, pw1 = 0, dout = 0;
        uint32_t cp1[3] = {0};
        uint8_t  fb1[3] = {0};
        assert(z8_pose18_pupil_eval_ema_host(&st1, &cf1, &pw1, 0, 100 * 256, INT32_C(0x7fffffff), 1, 100u, cp1, fb1, &dout, NULL, NULL, NULL) == 1);
        assert(dout == 100 * 256);
        assert(z8_pose18_pupil_eval_ema_host(&st1, &cf1, &pw1, 0, INT32_C(0x7fffffff), INT32_C(0x7fffffff), 1, 100u, cp1, fb1, &dout, NULL, NULL, NULL) == 1);
        assert(dout == 0 && cf1 == 0 && "Single unconfirmed eye sample MUST NOT bias eye-less next frame!");
        assert(z8_pose18_pupil_calc_sa_fw(INT32_MAX, 307u) == 0);
        (void)z8_pose18_pupil_eval_ema_host(&st1, &cf1, &pw1, INT32_MAX - 1, -INT32_MAX, INT32_C(0x7fffffff), 1, 100u, cp1, fb1, &dout, NULL, NULL, NULL);
    }

    z8_pose18_apply_ex(0u, Z8_POSE18_OVL_OFF);
    printf("  [PASS] 8. Shallow-DoF D_fix pupil strip + (F_max/F_cur)^2 SA + 160um EMA + Sony white stick-figure\n");
}

/* ============================================================================
 * 9. Portrait-AF v3 (e5-R13 / p10): K=2 Bilateral Kinematic Joint Decoder,
 *    Same-Cell Peak De-Collision, Bottom-Crop Lower-Limb Suppression & Fallback Lease
 * ============================================================================ */
static void test_joint_k2_decoder_and_validated_fallback(void) {
    static int16_t z[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N];
    static z8_pose18_person_t base_out[Z8_POSE18_MAX_DETS];
    static z8_pose18_person_t jnt_out[Z8_POSE18_MAX_DETS];
    static z8_pose18_work_t work[Z8_POSE18_MAX_DETS];
    static z8_pose18_joint_ws_t jws;
    const z8_pose18_cfg_t *cfg = z8_pose18_default_cfg();
    const int N = Z8_POSE18_GRID_N;
    const int W = Z8_POSE18_GRID_W;

    /* 9A. Same-cell L/R ankle peak collision + 2nd peak recovery + head-anchor isolation:
     *     Build a full-body person where BOTH LAnk(15) and RAnk(16) heatmaps have their strongest
     *     peak at the EXACT same grid cell (22, 26), while RAnk(16) has a slightly weaker 2nd peak
     *     at its true anatomical cell (26, 26).
     *     Legacy z8_pose18_decode_fixed snaps BOTH 15 & 16 onto cell (22, 26) (0 px separation < 0.12*H!).
     *     z8_pose18_decode_joint_k2_ws MUST forbid same-cell ownership and recover RAnk(16) at (26, 26)! */
    clear_pose_tensor(z);
    const int p_kpts[][3] = {
        {0, 24, 7}, {17, 24, 9},
        {5, 22, 10}, {6, 26, 10},
        {7, 21, 13}, {8, 27, 13},
        {11, 22, 17}, {12, 26, 17},
        {13, 22, 21}, {14, 26, 21},
        {15, 22, 26}, {16, 26, 26}
    };
    add_pose_person_cell(z, 24, 15, 8500, 1400, 3200, 2000, p_kpts, 12);
    /* Inject a contralateral steal peak for RAnk(16) at LAnk's cell (22, 26) AND place RAnk(16)'s
     * center-offset regression slightly closer to x=22 than x=26 (x_reg ~ 23.6 vs LAnk x_reg = 22.0,
     * preserving R > L direction!), reproducing V5's real midline-shifted same-cell peak steal:
     *   - d_search picks min(|x - x_reg|) -> |22 - 23.6| = 1.6 < |26 - 23.6| = 2.4 -> snaps BOTH to (22, 26)!
     *   - K=2 bilateral DP retains both peaks in r2, forbids L.cell == R.cell, and recovers (26, 26)! */
    int cell_l_ank = 26 * W + 22;
    int cell_r_ank = 26 * W + 26;
    int p_cell     = 15 * W + 24;
    z[16 * N + cell_l_ank] = 7400;
    z[16 * N + cell_r_ank] = 7100;
    z[(72 + 32) * N + cell_l_ank] = 0;
    z[(73 + 32) * N + cell_l_ank] = 0;
    z[(36 + 32) * N + p_cell]     = (int16_t)(z[(36 + 32) * N + p_cell] / 5); /* x_reg ~ 24 + 0.4 = 24.4? wait: 24 - 0.4! */
    z[(36 + 32) * N + p_cell]     = (int16_t)(-z[(36 + 32) * N + p_cell]);    /* x_reg ~ 23.6: closer to 22 than 26, still > 22! */
    /* Omit RWri(10) heatmap peak completely while keeping high vis + valid regression -> DP fallback! */
    z[(18 + 9)  * N + p_cell] = 6800;
    z[(18 + 10) * N + p_cell] = 6800;
    z[9 * N + (16 * W + 20)]  = 7000; /* LWri(9) measured peak */
    z[(36 + 18) * N + p_cell] = -900;
    z[(37 + 18) * N + p_cell] = 200;
    z[(36 + 20) * N + p_cell] = 900;  /* RWri(10) offset-only regression -> DP fallback */
    z[(37 + 20) * N + p_cell] = 200;

    int nb = z8_pose18_decode_fixed(z, cfg, base_out, work);
    assert(nb == 1);
    /* Legacy independent decoder collapses LAnk(15) & RAnk(16) onto the same cell (22, 26) */
    assert(base_out[0].xy[15][0] == base_out[0].xy[16][0] && base_out[0].xy[15][1] == base_out[0].xy[16][1]);

    memcpy(jnt_out, base_out, sizeof(z8_pose18_person_t));
    int16_t cells[16 * 18];
    int32_t H_out[16];
    int nj = z8_pose18_decode_joint_k2_ws(z, cfg, 20 * 64, 236 * 64, jnt_out, nb, &jws, cells, H_out);
    assert(nj == 1);
    assert(cells[15] == cell_l_ank && cells[16] == cell_r_ank &&
           "K=2 bilateral joint decoder MUST de-collide same-cell L/R ankle steal onto true 2nd peak!");
    assert((jnt_out[0].xy[16][0] - jnt_out[0].xy[15][0]) >= 24 * 64 &&
           "De-collided L/R ankles MUST have true anatomical separation!");
    assert(((jnt_out[0].measured >> 9u) & 1u) != 0u && ((jnt_out[0].fallback >> 10u) & 1u) != 0u &&
           "Occluded high-vis RWri(10) connected to RElb(8) MUST be recovered as DP-validated fallback!");

    /* 9B. Half-body close-up bottom truncation (40596/bride gate):
     *     Neck(17) is low in 16:9 frame (y = 148 px > 84 px, reach extends past y = 236 px).
     *     Even if V5 hallucinated high vis on off-screen hips/knees/ankles (11..16) with regressions
     *     clamped inside the lower frame, crop == 1 MUST block lower-limb fallback hallucinations! */
    clear_pose_tensor(z);
    const int bride_kpts[][3] = {
        {0, 24, 14}, {17, 24, 19}, {5, 19, 20}, {6, 29, 20}, {7, 17, 25}, {8, 31, 25}
    };
    add_pose_person_cell(z, 24, 23, 8600, 3600, 4400, 3000, bride_kpts, 6);
    int b_cell = 23 * W + 24;
    for (int lj = 11; lj <= 16; ++lj) {
        z[(18 + lj) * N + b_cell]     = 5200; /* simulated V5 off-screen vis hallucination (> 0.60) */
        z[(36 + 2 * lj) * N + b_cell] = (lj & 1) ? -500 : 500;
        z[(37 + 2 * lj) * N + b_cell] = 300;  /* regression inside bottom margin */
    }
    nb = z8_pose18_decode_fixed(z, cfg, base_out, work);
    assert(nb == 1);
    memcpy(jnt_out, base_out, sizeof(z8_pose18_person_t));
    nj = z8_pose18_decode_joint_k2_ws(z, cfg, 20 * 64, 236 * 64, jnt_out, nb, &jws, cells, H_out);
    assert(nj == 1);
    assert(((jnt_out[0].measured | jnt_out[0].fallback) & 0xFC00u /* bits 10..15? check 11..16 = 0x1F800 */) == 0u ||
           ((jnt_out[0].measured | jnt_out[0].fallback) & 0x1F800u) == 0u);
    assert(((jnt_out[0].measured | jnt_out[0].fallback) & 0x1F800u) == 0u &&
           "Bottom-cropped half-body portrait MUST suppress 100% of off-screen lower-limb fallback hallucinations!");

    /* 9C. Stick renderer 100 ms validated-fallback lease + measured-only SAD seeding guard:
     *     Verify a DP-validated fallback wrist (j=10) renders immediately, NEVER seeds 9x9 SAD,
     *     survives <= 100 ms (50 ms at 20 Hz), and expires cleanly at 150 ms (> 100 ms) unless refreshed! */
    extern void z8_pose18_stick_set_mode(uint32_t generation, uint8_t overlay_mode);
    extern void z8_pose18_stick_ingest_person(
        uint32_t generation, int32_t gid, uint32_t frame_id,
        int32_t head_cx_q6, int32_t head_cy_q6, int32_t head_h_q6,
        uint8_t has_measured_head, const z8_pose18_person_t *p_full_q6);
    static _Alignas(8) uint8_t sbuf[24u + 320u * 480u * 4u];
    static uint8_t y_tex[384u * 256u];
    memset(y_tex, 40, sizeof(y_tex));
    /* Put high-contrast texture ONLY around fallback RWri(10) at (250, 136), flat 40 everywhere else */
    for (int dy = -3; dy <= 3; ++dy) {
        for (int dx = -3; dx <= 3; ++dx) {
            y_tex[(136 + dy) * 384 + (250 + dx)] = (uint8_t)(190 + dx * 10 + dy * 8);
        }
    }
    z8_pose18_stick_set_fid_hz(20u);
    z8_pose18_stick_set_mode(96u, Z8_POSE18_OVL_SKEL_HUD);
    z8_pose18_person_t p_fb;
    memset(&p_fb, 0, sizeof(p_fb));
    p_fb.measured = (1u << 17u) | (1u << 6u) | (1u << 8u);
    p_fb.fallback = (1u << 10u); /* RWri(10) is DP-validated fallback (vis >= 0.60) */
    p_fb.xy[17][0] = 192 * 64; p_fb.xy[17][1] = 100 * 64; p_fb.conf[17] = 28000u; p_fb.vis[17] = 28000u;
    p_fb.xy[6][0]  = 212 * 64; p_fb.xy[6][1]  = 104 * 64; p_fb.conf[6]  = 28000u; p_fb.vis[6]  = 28000u;
    p_fb.xy[8][0]  = 232 * 64; p_fb.xy[8][1]  = 120 * 64; p_fb.conf[8]  = 28000u; p_fb.vis[8]  = 28000u;
    p_fb.xy[10][0] = 250 * 64; p_fb.xy[10][1] = 136 * 64; p_fb.conf[10] =  4500u; p_fb.vis[10] = 24000u;
    z8_pose18_note_protagonist_box(8, 100u, 384, 256, 192, 82, 24, 1u);
    z8_pose18_stick_ingest_person(96u, 8, 100u, 192 * 64, 82 * 64, 24 * 64, 1u, &p_fb);
    z8_pose18_stick_seed_luma_y8(96u, 8, 100u, y_tex, 384u);
    /* Since measured joints (17, 6, 8) sit on flat luma=40 and textured RWri(10) is fallback, SAD MUST refine 0 joints! */
    assert(z8_pose18_stick_track_luma_y8(96u, 8, 101u, y_tex, 384u) == 0 &&
           "Fallback joint MUST NEVER seed a 9x9 SAD template!");
    uint16_t r_with_fb[4] = {0}, r_exp_fb[4] = {0};
    uint32_t bytes_fb = 0u;
    assert(z8_pose18_stick_compose_scene(384u, 256u, sbuf, sizeof(sbuf), r_with_fb, &bytes_fb) == 1);
    assert(r_with_fb[0] + r_with_fb[2] >= 250 && "DP-validated fallback RWri(10) at x=250 MUST render within 100 ms lease!");
    /* At fid=103 (3 frames @ 20 Hz = 150 ms > 100 ms TIP TTL), RWri(10) MUST expire while CORE/MID (<=150/250 ms) remain! */
    z8_pose18_note_protagonist_box(8, 103u, 384, 256, 192, 82, 24, 1u);
    assert(z8_pose18_stick_compose_scene(384u, 256u, sbuf, sizeof(sbuf), r_exp_fb, &bytes_fb) == 1);
    assert(r_exp_fb[0] + r_exp_fb[2] < r_with_fb[0] + r_with_fb[2] &&
           "Unrefreshed fallback RWri(10) MUST expire cleanly after 100 ms!");

    z8_pose18_stick_set_fid_hz(60u);
    z8_pose18_stick_set_mode(0u, Z8_POSE18_OVL_OFF);

    /* 9D. Torso shoulder<->hip chirality coupling + lower-limb segment anti-intersection (51295/leader j120 & j144):
     *     Frontal dancer facing camera: anatomical LSho(5) on viewer-right (x=27), RSho(6) on viewer-left (x=21),
     *     LKne(13)/LAnk(15) on viewer-right (x=26), RKne(14)/RAnk(16) on viewer-left (x=22),
     *     while OUT3 hip & knee regressions collapse near the midline (|reg_L.x - reg_R.x| < 0.25*H).
     *     Inject slightly stronger mirror-swapped peaks for LHip(11) at viewer-left (x=21) and LKne(13)/RKne(14)
     *     swapped across {22, 26}. Joint v2 MUST couple pelvis chirality to LSho-RSho and reject Double-X
     *     thigh/shin intersections, selecting LHip(11) on viewer-right (x=27) and uncrossed knees (26 vs 22)! */
    clear_pose_tensor(z);
    const int dancer_kpts[][3] = {
        {0, 24, 7}, {17, 24, 9},
        {5, 27, 10}, {6, 21, 10},
        {11, 27, 16}, {12, 22, 16},
        {13, 26, 21}, {14, 22, 21},
        {15, 27, 26}, {16, 21, 26}
    };
    add_pose_person_cell(z, 24, 15, 8600, 1600, 3400, 2000, dancer_kpts, 10);
    int d_cell = 15 * W + 24;
    /* Collapse hip (11,12) and knee (13,14) OUT3 X-regressions to midline so reg_d < 0.25*H */
    z[(36 + 22) * N + d_cell] = 40;   z[(36 + 24) * N + d_cell] = -40;
    z[(36 + 26) * N + d_cell] = 40;   z[(36 + 28) * N + d_cell] = -40;
    /* LHip(11): stronger mirror peak at viewer-left (21, 16), slightly weaker true peak at viewer-right (27, 16) */
    z[11 * N + (16 * W + 21)] = 7300;
    z[11 * N + (16 * W + 27)] = 6900;
    z[(72 + 22) * N + (16 * W + 21)] = 0; z[(73 + 22) * N + (16 * W + 21)] = 0;
    /* LKne(13) & RKne(14): both see {22, 26}, with slight asymmetry favoring crossed assignment without v2 */
    z[13 * N + (21 * W + 22)] = 7250; z[13 * N + (21 * W + 26)] = 7000;
    z[14 * N + (21 * W + 26)] = 7250; z[14 * N + (21 * W + 22)] = 7000;
    z[(72 + 26) * N + (21 * W + 22)] = 0; z[(73 + 26) * N + (21 * W + 22)] = 0;
    z[(72 + 28) * N + (21 * W + 26)] = 0; z[(73 + 28) * N + (21 * W + 26)] = 0;

    nb = z8_pose18_decode_fixed(z, cfg, base_out, work);
    assert(nb == 1);
    memcpy(jnt_out, base_out, sizeof(z8_pose18_person_t));
    nj = z8_pose18_decode_joint_k2_ws(z, cfg, 20 * 64, 236 * 64, jnt_out, nb, &jws, cells, H_out);
    assert(nj == 1);
    assert(jnt_out[0].xy[5][0] > jnt_out[0].xy[6][0] && "Frontal dancer LSho(5) is on viewer-right of RSho(6)");
    assert(jnt_out[0].xy[11][0] > jnt_out[0].xy[12][0] &&
           "Joint v2 torso chirality coupling MUST align LHip(11)-RHip(12) with LSho(5)-RSho(6)!");
    assert(jnt_out[0].xy[13][0] > jnt_out[0].xy[14][0] && jnt_out[0].xy[15][0] > jnt_out[0].xy[16][0] &&
           "Joint v2 bilateral segment anti-intersection MUST prevent thigh/shin X-crossing!");

    printf("  [PASS] 9. K=2 v2 bilateral joint decoder (same-cell de-collision, bride crop, anti-crossing & 100ms lease)\n");
}

/* ============================================================================
 * 10. Portrait-AF v4 (R14b): Z-Axis Optical Focus Engine, One-Sided 320um Iris
 *     Plateau, 2D Silhouette Exterior Ring, FC2Z Eye-Miss, Single-Eye Failover
 * ============================================================================ */
static void test_portrait_af_v4_r14b_zservo_and_single_eye_makeup(void) {
    int32_t  dist_grid[29 * 17];
    uint16_t rank_grid[29 * 17];
    uint16_t cell_out[2] = { 0u, 0u };
    int32_t  raw32[32], ring16[16], raw_n = 0, ring_n = 0, side = 0;
    const int32_t sa_85_f12 = z8_pose18_pupil_calc_sa_fw(85 * 256, 307u); /* +1408 fw (+5.5 um) */

    /* 10A. Interior eye (heavy false eyelashes & close-up eyeglasses):
     *      Head box [2600..5600] encloses eye box [3700..4400] -> side == 0!
     *      Even when d_head sits at -220 um (eyeglass frame), ONE | WIDE 320 um plateau
     *      MUST lock onto the 0 um iris (+ SA) instead of clipping or snapping to -230 um! */
    for (int i = 0; i < 29 * 17; ++i) { dist_grid[i] = INT32_C(0x7fffffff); rank_grid[i] = 9u; }
    dist_grid[8 * 29 + 12] = -232 * 256; rank_grid[8 * 29 + 12] = 0u; /* eyeglass rim */
    dist_grid[8 * 29 + 13] = -226 * 256; rank_grid[8 * 29 + 13] = 0u; /* eyeglass rim */
    dist_grid[8 * 29 + 14] =   -2 * 256; rank_grid[8 * 29 + 14] = 0u; /* iris */
    dist_grid[8 * 29 + 15] =    0 * 256; rank_grid[8 * 29 + 15] = 0u; /* iris */
    dist_grid[8 * 29 + 16] =    3 * 256; rank_grid[8 * 29 + 16] = 0u; /* limbus */
    /* Cheek skin in outer ring around eye is coplanar with iris (~0 um): MUST NOT veto iris! */
    dist_grid[7 * 29 + 14] =    2 * 256; rank_grid[7 * 29 + 14] = 0u;
    dist_grid[9 * 29 + 14] =   -1 * 256; rank_grid[9 * 29 + 14] = 0u;

    const int16_t head_front_spx[4] = { 4100, 2550, 2800, 3200 };
    const int16_t eye_front_spx[4]  = { 4128, 2550,  768,  260 };
    int32_t p_glass = z8_pose18_pupil_eval_strip_v4_host(
        1, 0u, eye_front_spx, head_front_spx, 0, 0, 0, /*d_head=*/-220 * 256,
        1, sa_85_f12, 6, dist_grid, rank_grid, 11, 18, 8, 9,
        cell_out, raw32, &raw_n, ring16, &ring_n, &side
    );
    assert(side == 0 && raw_n == 5 && "Frontal enclosed eye MUST have side == 0 and 5 raw cells!");
    assert(p_glass >= sa_85_f12 - 4 * 256 && p_glass <= sa_85_f12 + 4 * 256 &&
           "R14b ONE|WIDE MUST lock onto 0 um iris (+SA) behind -230 um eyeglass rim!");

    /* 10B. 75-deg single-eye profile near left head outline against +240 um far wall:
     *      Eye box [3744..4256], Head box [3720..5200] -> left margin = 24 < 12% of 1480 -> side == -1!
     *      Case (i): 2 exterior wall columns (c=10,11 at xs=[3488..3744] <= hl=3720? c=9,10: xs1=3616,3744)
     *                at +240 um -> exterior half-ring vetoes +240/+242 um wall cells inside eye box!
     *      Case (ii): 0 exterior wall columns (featureless white wall, r_ext == 0) -> +48 um wall cap
     *                 still blocks +240 um wall cells and locks onto 0 um iris! */
    for (int i = 0; i < 29 * 17; ++i) { dist_grid[i] = INT32_C(0x7fffffff); rank_grid[i] = 9u; }
    const int16_t head_prof_spx[4] = { 4460, 2550, 1480, 2200 }; /* hl = 3720, hr = 5200 */
    const int16_t eye_prof_spx[4]  = { 4000, 2550,  512,  260 }; /* el = 3744, er = 4256 */
    dist_grid[8 * 29 + 12] =  240 * 256; rank_grid[8 * 29 + 12] = 0u; /* wall bleed in eye box */
    dist_grid[8 * 29 + 13] =  242 * 256; rank_grid[8 * 29 + 13] = 0u; /* wall bleed in eye box */
    dist_grid[8 * 29 + 14] =    0 * 256; rank_grid[8 * 29 + 14] = 0u; /* true profile iris */
    /* Exterior columns strictly outside hl=3720: c=9 (xs=[3360..3616]), c=8 (xs=[3232..3488]) */
    dist_grid[8 * 29 + 8]  =  238 * 256; rank_grid[8 * 29 + 8]  = 0u;
    dist_grid[8 * 29 + 9]  =  241 * 256; rank_grid[8 * 29 + 9]  = 0u;
    /* Interior temple cells (c=16,17 inside head at 0 um) MUST NOT dilute exterior ring! */
    dist_grid[8 * 29 + 16] =    1 * 256; rank_grid[8 * 29 + 16] = 0u;
    dist_grid[8 * 29 + 17] =   -1 * 256; rank_grid[8 * 29 + 17] = 0u;

    int32_t p_prof_ext = z8_pose18_pupil_eval_strip_v4_host(
        1, 0u, eye_prof_spx, head_prof_spx, 0, 0, 0, /*d_head=*/0,
        1, 0, 6, dist_grid, rank_grid, 11, 16, 8, 9,
        cell_out, raw32, &raw_n, ring16, &ring_n, &side
    );
    assert(side == -1 && ring_n == 2 && p_prof_ext == 0 &&
           "R14b exterior half-ring MUST veto +240um far wall even with only 2 exterior columns (2/8)!");

    /* Case (ii): 0/8 featureless white far wall (wipe c=8,9 exterior phase) */
    rank_grid[8 * 29 + 8] = 9u;
    rank_grid[8 * 29 + 9] = 9u;
    int32_t p_prof_zero = z8_pose18_pupil_eval_strip_v4_host(
        1, 0u, eye_prof_spx, head_prof_spx, 0, 0, 0, /*d_head=*/0,
        1, 0, 6, dist_grid, rank_grid, 11, 16, 8, 9,
        cell_out, raw32, &raw_n, ring16, &ring_n, &side
    );
    assert(side == -1 && ring_n == 0 && p_prof_zero == 0 &&
           "R14b silhouette r_ext<2 fallback (+48um cap) MUST protect 0/8 featureless far wall!");

    /* 10C. Pure-integer 3-mode IMM Z-Servo: eyeglasses 3-phase pool + blink nose-spike cover
     *      + coherent 3-frame fast-motion RESTART + gate14 contrast-bracket pull-in! */
    z8_pose18_zservo_state_t zs;
    memset(&zs, 0, sizeof(zs));
    int32_t lens = 120 * 256;
    z8_pose18_zservo_output_t zo;
    for (uint32_t k = 1u; k <= 15u; ++k) {
        z8_pose18_zservo_input_t zi;
        memset(&zi, 0, sizeof(zi));
        zi.flags   = Z8_P18_ZS_DEFAULT_FLAGS;
        zi.id      = 11;
        zi.frame   = k;
        zi.phase   = (int32_t)(k % 3u);
        zi.lens    = lens;
        zi.lo      = -6000 * 256;
        zi.hi      =  6000 * 256;
        zi.slew    =   920 * 256;
        zi.f100    = 120;  /* f/1.2 */
        zi.mag4096 = 410;  /* m = 0.10 */
        zi.noise   = 3 * 256;
        zi.sa      = 0;
        zi.base    = INT32_C(0x7fffffff);
        int is_blink = (k >= 9u && k <= 11u);
        zi.blink   = is_blink;
        zi.head    = is_blink ? (-210 * 256) /* -13mm nose tip during blink! */ : (-220 * 256);
        if (!is_blink && (k % 3u) != 2u) {
            zi.n = 5;
            zi.cell[0] = -225 * 256; zi.cell[1] = -220 * 256;
            zi.cell[2] =   -1 * 256; zi.cell[3] =    0 * 256; zi.cell[4] = 2 * 256;
        }
        assert(z8_pose18_zservo_tick(&zs, &zi, &zo) == 1);
        if (is_blink) {
            assert(zo.green == 0 && zo.command > -18 * 256 &&
                   "Blink COVER MUST block -210um nose jump AND suppress green verdict while closed!");
        }
        lens = zo.command;
    }
    assert(zo.green == 1 && lens >= -8 * 256 && lens <= 8 * 256 &&
           "3-mode IMM + 3-strip pool + step MUST converge within f/1.2 2-px iris DoF!");

    /* Coherent 3-frame fast-motion RESTART: sudden +48 um/frame sprint from standstill */
    for (uint32_t k = 16u; k <= 21u; ++k) {
        int32_t true_z = (int32_t)(k - 15u) * 48 * 256;
        z8_pose18_zservo_input_t zi;
        memset(&zi, 0, sizeof(zi));
        zi.flags = Z8_P18_ZS_DEFAULT_FLAGS;
        zi.id = 11; zi.frame = k; zi.phase = (int32_t)(k % 3u);
        zi.lens = lens; zi.lo = -6000 * 256; zi.hi = 6000 * 256; zi.slew = 920 * 256;
        zi.f100 = 120; zi.mag4096 = 410; zi.noise = 3 * 256; zi.base = INT32_C(0x7fffffff);
        zi.head = true_z;
        zi.n = 3; zi.cell[0] = true_z - 256; zi.cell[1] = true_z; zi.cell[2] = true_z + 256;
        assert(z8_pose18_zservo_tick(&zs, &zi, &zo) == 1);
        lens = zo.command;
    }
    int32_t final_true_z = (21 - 15) * 48 * 256 + 48 * 256; /* next exposure at k=22 */
    int32_t err_sprint = (lens >= final_true_z) ? (lens - final_true_z) : (final_true_z - lens);
    assert(err_sprint <= zo.tol + 4 * 256 &&
           "Coherent 3-frame fast-motion RESTART MUST catch sudden 48um/frame sprint within DoF!");

    /* High-SNR gate14 BRACKET severe-defocus pull-in from +3600 um (true iris at 0 um -> dir MUST pick -1!) */
    memset(&zs, 0, sizeof(zs));
    lens = 3600 * 256;
    int saw_neg_dir = 0;
    for (uint32_t k = 1u; k <= 18u; ++k) {
        int32_t err_um = lens / 256;
        int32_t abs_err_um = (err_um < 0) ? -err_um : err_um;
        int32_t sharp  = (int32_t)(40960000LL / (10000LL + ((int64_t)err_um * err_um * 10000LL) / (2000LL * 2000LL)));
        z8_pose18_zservo_input_t zi;
        memset(&zi, 0, sizeof(zi));
        zi.flags = Z8_P18_ZS_DEFAULT_FLAGS;
        zi.id = 22; zi.frame = k; zi.phase = (int32_t)(k % 3u);
        zi.lens = lens; zi.lo = -6500 * 256; zi.hi = 6500 * 256; zi.slew = 600 * 256;
        zi.f100 = 120; zi.mag4096 = 368; zi.noise = 3 * 256;
        zi.head = INT32_C(0x7fffffff); zi.base = INT32_C(0x7fffffff);
        zi.sharp = sharp; zi.sharp_sd = 8; zi.search = 1;
        if (abs_err_um <= 360) {
            zi.n = 4;
            zi.cell[0] = -256; zi.cell[1] = 0; zi.cell[2] = 0; zi.cell[3] = 256;
        }
        assert(z8_pose18_zservo_tick(&zs, &zi, &zo) == 1);
        if (zo.scan == 3 && zo.dir == -1) saw_neg_dir = 1;
        lens = zo.command;
    }
    int32_t abs_lens = (lens < 0) ? -lens : lens;
    assert(saw_neg_dir == 1 && zo.green == 1 && abs_lens <= zo.tol &&
           "gate14 BRACKET search MUST detect negative gradient from +3600um and lock onto 0um iris!");

    /* 10D. FC2Z Z8_FC2Z_TRIG_EYE_MISS (>32 cv384 px close-up makeup face without EyeInd) */
    z8_fc2z_state_t fc;
    z8_fc2z_init(&fc, 1u);
    fc.active = 1u;
    z8_fc2z_ipu_person_t ipu_m;
    memset(&ipu_m, 0, sizeof(ipu_m));
    ipu_m.gid = 9; ipu_m.is_vip = 1u; ipu_m.has_body = 1u; ipu_m.has_face = 1u; ipu_m.has_eye = 0u;
    ipu_m.face_cx = 192; ipu_m.face_cy = 104; ipu_m.face_w = 58; ipu_m.face_h = 74;
    z8_fc2z_crop_roi_t croi;
    z8_fc2z_select_crop_roi(&fc, &ipu_m, 1u, 1024u, 680u, 0u, &croi);
    assert(croi.active == 1u && croi.trigger == Z8_FC2Z_TRIG_EYE_MISS && croi.target_gid == 9 &&
           "Large makeup/glasses face (>32 px) missing EyeInd MUST trigger Z8_FC2Z_TRIG_EYE_MISS!");
    ipu_m.has_eye = 1u;
    z8_fc2z_select_crop_roi(&fc, &ipu_m, 1u, 1024u, 680u, 0u, &croi);
    assert(croi.active == 0u && "Large face WITH clean native eye MUST remain 0 ms idle!");

    /* 10E. Close-up large-eye lash shift + profile posterior-only L4 204 spx + 3-frame single-eye failover
     *      + cold-start People AF-ON CVT1 acquisition bridge */
    z8_pose18_on_start();
    z8_pose18_apply_ex(1u, Z8_POSE18_OVL_OFF);
    int16_t le_cx = 180, le_cy = 100, le_w = 30, le_h = 30;
    assert(z8_pose18_b1_pupil_roi(0u, 384, 256, 1, 196, 108, 72, 98, 40 /* +X temple */,
                                  &le_cx, &le_cy, &le_w, &le_h) == 1);
    assert(le_cy >= 104 && le_h <= 15 &&
           "Close-up large eye (h=30>=24) MUST shift >=4 px downward below heavy false-eyelash curl!");
    int32_t p_scx = 4000, p_scy = 2600, p_sw = 140, p_sh = 140;
    int32_t ant_left_before = p_scx - (p_sw >> 1);
    assert(z8_pose18_l4_inferior_eye_floor(0u, 8256, 5504, &p_scx, &p_scy, &p_sw, &p_sh) == 1);
    assert(p_sw == 204 && (p_scx - (p_sw >> 1)) == ant_left_before &&
           "Profile L4 204 spx floor MUST anchor anterior silhouette edge and expand 100% posteriorly!");

    /* Fast single-eye failover (<= 3 ticks = 50ms when kept eye vanishes!) */
    Z8AfB1State bst;
    uint32_t gyro = Z8_GYRO_STATE_STATIC;
    uint8_t af_lock = 1u;
    z8_af_b1_init_defaults(&bst);
    bst.enabled = 1u;
    bst.flags  |= Z8_B1_FLAG_STANDALONE_NO_NF;
    z8_af_b1_host_env_t benv = {
        .b1_state = &bst, .cv_gyro_state = &gyro, .l4_af_in_focus = &af_lock, .now_us_fn = sim_now_us_fn
    };
    z8_af_b1_set_host_env(&benv);
    z8_af_subject_packet_t pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.entry_count = 1u;
    pkt.entries[0].group_id = 4;
    pkt.entries[0].face.detect_status = 1u;
    pkt.entries[0].face.cx = 192; pkt.entries[0].face.cy = 108;
    pkt.entries[0].face.w  = 48;  pkt.entries[0].face.h  = 60; pkt.entries[0].face.conf = 880;
    pkt.entries[0].head.detect_status = 8u;
    pkt.entries[0].body_alt.detect_status = 8u;
    pkt.entries[0].body.detect_status = 8u;
    pkt.entries[0].eye_left.detect_status  = 1u;
    pkt.entries[0].eye_left.cx = 180; pkt.entries[0].eye_left.cy = 100;
    pkt.entries[0].eye_left.w  = 10;  pkt.entries[0].eye_left.h  = 10; pkt.entries[0].eye_left.conf = 870;
    pkt.entries[0].eye_right.detect_status = 8u;
    pkt.frame_id = 700u; pkt.timestamp = UINT64_C(1000000);
    z8_hook_b1_on_af_packet(&pkt);
    assert((bst.eye_side & 3u) == 1u);

    /* Occlude left eye, expose right eye (conf = 850): MUST switch to right eye (side=2) within 2 frames (~66 ms)! */
    pkt.entries[0].eye_left.detect_status  = 8u;
    pkt.entries[0].eye_right.detect_status = 1u;
    pkt.entries[0].eye_right.cx = 204; pkt.entries[0].eye_right.cy = 100;
    pkt.entries[0].eye_right.w  = 10;  pkt.entries[0].eye_right.h  = 10; pkt.entries[0].eye_right.conf = 850;
    for (uint32_t t = 1u; t <= 2u; ++t) {
        g_sim_now_us += UINT64_C(33333);
        pkt.frame_id  = 700u + 2u * t;
        pkt.timestamp = g_sim_now_us;
        z8_hook_b1_on_af_packet(&pkt);
    }
    assert((bst.eye_side & 3u) == 2u &&
           "Single-eye occlusion MUST fail over to the visible opposite eye within <= 2 frames (~33-66 ms)!");

    /* Cold-start dedicated People mode AF-ON CVT1 bridge (human_seen_active == 0 -> Idle=800, AF-ON=680/650!) */
    Z8CvThreshState cvt10;
    memset(&cvt10, 0, sizeof(cvt10));
    z8_cv_thresh_host_set_state(&cvt10);
    z8_cv_thresh_ensure_init();
    g_sim_now_us += UINT64_C(5000000);
    (void)z8_pose18_policy_certain_lock(-1, 0u, 0u, 0u, 0, 0u, 2000u, g_sim_now_us, 0, 0, NULL, NULL, NULL);
    uint32_t sub_face = 2u, sub_eye = 0u;
    uint32_t meta_p_face = 1u | (0u << 8) | (Z8_CVT_SUBJ_PEOPLE << 16);
    uint32_t meta_p_eye  = 4u | (0u << 8) | (Z8_CVT_SUBJ_PEOPLE << 16);
    z8_cv_thresh_host_set_cv_flags(0u, 0u);
    assert(z8_cv_thresh_eval_s1(800, meta_p_face, 0u, &sub_face, 0ULL, 700) == 800 &&
           "Cold-boot Idle (AF-ON == 0) MUST stay 100% stock 800!");
    z8_cv_thresh_host_set_cv_flags(0u, 1u);
    assert(z8_cv_thresh_eval_s1(800, meta_p_face, 0u, &sub_face, 0ULL, 700) == 680 &&
           z8_cv_thresh_eval_s1(800, meta_p_eye,  0u, &sub_eye,  0ULL, 660) == 650 &&
           "Cold-boot People AF-ON press MUST unlock 680/650 acquisition without waiting for 800 latch!");
    z8_cv_thresh_host_set_cv_flags(0u, 0u);
    z8_cv_thresh_host_set_state(NULL);

    /* 10F. Real-Silicon AfService L4 (0x40E09058) People Gate & Head/Body/Eye-Width Isolation:
     *      In L4 rec_ptr, subj_type (+0x0C) is 0=Human, 1=Animal/Bird, 2=Vehicle, 3=None;
     *      rec[+0x08] == 0 means valid non-vetoed; af_in[+0x148] is 1=Auto or 2=People;
     *      eye1.w/h sit at +0x64/+0x66 (cx/cy at +0x60/+0x62) and eye2.w/h at +0x78/+0x7A. */
    uint8_t mock_g[0x300];
    uint8_t mock_af_in[0x160];
    uint8_t mock_rec[0xA0];
    uint8_t mock_cam[0x100];
    uintptr_t mock_ctx_ptr = (uintptr_t)mock_af_in;
    memset(mock_g, 0, sizeof(mock_g));
    memset(mock_af_in, 0, sizeof(mock_af_in));
    memset(mock_rec, 0, sizeof(mock_rec));
    memset(mock_cam, 0, sizeof(mock_cam));
    *(int32_t *)(void *)(mock_g + 0x40u)   = 0;                   /* d0[0] = d_head = 0 */
    *(int32_t *)(void *)(mock_g + 0x21Cu)  = INT32_C(0x7fffffff); /* pred */
    *(int32_t *)(void *)(mock_g + 0x230u)  = 0;
    *(uintptr_t *)(void *)(mock_g + 0x2B0u)= (uintptr_t)mock_rec;
    *(uint16_t *)(void *)(mock_cam + 0x4Eu)= 307u;      /* f/1.2 */
    *(int32_t *)(void *)(mock_cam + 0x58u) = 85 * 256;  /* 85 mm */
    *(uint32_t *)(void *)(mock_af_in + 0x148u) = 2u;    /* People mode */
    z8_pose18_pupil_set_host_stock_ptrs((uintptr_t)mock_g, (uintptr_t)&mock_ctx_ptr);

    *(int32_t *)(void *)(mock_rec + 0x04u) = 9;   /* subj_id */
    mock_rec[0x08u]                        = 0u;  /* active non-vetoed */
    *(int32_t *)(void *)(mock_rec + 0x0Cu) = 0;   /* 0 = Human! */
    *(int32_t *)(void *)(mock_rec + 0x10u) = 7;   /* AF-ON sec_rec latch aux=7 MUST pass! */
    *(int32_t *)(void *)(mock_rec + 0x14u) = 2;   /* eye2 picked */
    *(int16_t *)(void *)(mock_rec + 0x24u) = 4100;
    *(int16_t *)(void *)(mock_rec + 0x26u) = 2550;
    *(int16_t *)(void *)(mock_rec + 0x28u) = 2800;
    *(int16_t *)(void *)(mock_rec + 0x2Au) = 3200;
    /* Stale non-zero eye1.cx (+0x60) with w=0 (+0x64), valid eye2 at +0x74..+0x7A */
    *(int16_t *)(void *)(mock_rec + 0x60u) = 3700;
    *(int16_t *)(void *)(mock_rec + 0x64u) = 0;
    *(int16_t *)(void *)(mock_rec + 0x66u) = 0;
    *(int16_t *)(void *)(mock_rec + 0x74u) = 4128;
    *(int16_t *)(void *)(mock_rec + 0x76u) = 2550;
    *(int16_t *)(void *)(mock_rec + 0x78u) = 768;
    *(int16_t *)(void *)(mock_rec + 0x7Au) = 260;

    z8_pose18_pupil_begin_c((uintptr_t)mock_cam, (uintptr_t)mock_rec);
    assert(z8_pose18_pupil_active == 1u &&
           "AfService L4 Human (subj_type==0, aux==7) in People mode MUST activate pupil_active=1!");

    /* Auto subject-detect (subj_mode==1) tracking Human (subj_type==0) + wrapper *(x19+0x10)->camera
     * + real Full-Frame FX PDAF grid (step_x=256, width_x=256, orig_x=424, orig_y=312) MUST match
     * FX eye2 at (3310, 3324, 204, 216) on c=11, r=10 (strip_ph=1) with plateau_used! */
    uint8_t mock_x19_wrap[0x30];
    memset(mock_x19_wrap, 0, sizeof(mock_x19_wrap));
    *(uintptr_t *)(void *)(mock_x19_wrap + 0x10u) = (uintptr_t)mock_cam;
    *(int32_t *)(void *)(mock_g + 0x250u) = 256; /* FX step_x */
    *(int32_t *)(void *)(mock_g + 0x254u) = 256; /* FX width_x */
    *(int32_t *)(void *)(mock_g + 0x258u) = 424; /* FX orig_x */
    *(int32_t *)(void *)(mock_g + 0x25Cu) = 312; /* FX orig_y */
    *(int32_t *)(void *)(mock_af_in + 0x64u)  = 1;  /* strip_ph = 1 */
    *(uint32_t *)(void *)(mock_af_in + 0x148u)= 1u; /* Auto mode */
    *(int16_t *)(void *)(mock_rec + 0x24u) = 3473;
    *(int16_t *)(void *)(mock_rec + 0x26u) = 3508;
    *(int16_t *)(void *)(mock_rec + 0x28u) = 816;
    *(int16_t *)(void *)(mock_rec + 0x2Au) = 858;
    *(int16_t *)(void *)(mock_rec + 0x74u) = 3310;
    *(int16_t *)(void *)(mock_rec + 0x76u) = 3324;
    *(int16_t *)(void *)(mock_rec + 0x78u) = 204;
    *(int16_t *)(void *)(mock_rec + 0x7Au) = 216;
    z8_pose18_pupil_begin_c((uintptr_t)mock_x19_wrap, (uintptr_t)mock_rec);
    assert(z8_pose18_pupil_active == 1u && z8_pose18_zservo_lens_leads() == 0 &&
           "AfService L4 Human (subj_type==0) in Auto mode via *(x19+0x10) wrapper MUST activate!");

    /* Head (+0x24), FX Eye2 (+0x74 at c=11 -> xs0=3240..3496, r=10 ph=1 -> ys0=3288..3384), and Body (+0x38) */
    for (int i = 0; i < 29 * 17; ++i) { dist_grid[i] = INT32_C(0x7fffffff); rank_grid[i] = 9u; }
    dist_grid[10 * 29 + 11] = 10 * 256; rank_grid[10 * 29 + 11] = 0u;
    int32_t d_hd = z8_pose18_pupil_strip_core_c((uintptr_t)(mock_rec + 0x24u), dist_grid, rank_grid, 10, 14, 10, 12, cell_out);
    int32_t d_fx_eye = z8_pose18_pupil_strip_core_c((uintptr_t)(mock_rec + 0x74u), dist_grid, rank_grid, 10, 13, 10, 11, cell_out);
    assert(d_fx_eye == 10 * 256 + sa_85_f12 && cell_out[0] == 11u && cell_out[1] == 10u &&
           "Full-Frame FX PDAF grid (424+256*c) MUST match eye2 at x=3310 AND apply *(x19+0x10) SA (+1408 fw)!");
    dist_grid[10 * 29 + 11] = -180 * 256; /* closer chest/torso in Body (+0x38) */
    int32_t d_bd = z8_pose18_pupil_strip_core_c((uintptr_t)(mock_rec + 0x38u), dist_grid, rank_grid, 10, 14, 10, 12, cell_out);
    assert(d_hd != INT32_C(0x7fffffff) && d_bd != INT32_C(0x7fffffff));

    /* Non-Human L4 records (1=Animal/Bird, 2=Vehicle, 3=None), vetoed rec[+0x08]=1, or Birds subj_mode=5 MUST stay 0! */
    for (int non_hum = 1; non_hum <= 3; ++non_hum) {
        *(int32_t *)(void *)(mock_rec + 0x0Cu) = non_hum;
        z8_pose18_pupil_begin_c((uintptr_t)mock_cam, (uintptr_t)mock_rec);
        assert(z8_pose18_pupil_active == 0u && "Non-Human L4 subj_type (1/2/3) MUST keep pupil_active=0!");
    }
    *(int32_t *)(void *)(mock_rec + 0x0Cu) = 0;
    mock_rec[0x08u] = 1u;
    z8_pose18_pupil_begin_c((uintptr_t)mock_cam, (uintptr_t)mock_rec);
    assert(z8_pose18_pupil_active == 0u && "Vetoed L4 record (rec[+0x08]!=0) MUST keep pupil_active=0!");
    mock_rec[0x08u] = 0u;
    *(uint32_t *)(void *)(mock_af_in + 0x148u) = 5u; /* Birds mode */
    z8_pose18_pupil_begin_c((uintptr_t)mock_cam, (uintptr_t)mock_rec);
    assert(z8_pose18_pupil_active == 0u && "Birds mode (subj_mode==5) MUST keep pupil_active=0!");

    /* 10G. Real-Silicon Multi-Press AF-ON Re-Acquisition Guard (seq_30hz 77 -> 1 on same subj_id):
     *      When Press 1 runs 77 frames (s.frame == 77, s.id == 19), releasing AF-ON (>200 ms gap)
     *      resets seq_30hz = 1 & s.ready = 0. Press 2 on the SAME tracked person (a.id == 19,
     *      a.frame == 1..6) after a -215 um lens defocus MUST NOT trip unsigned wraparound
     *      (1u - 77u >= 0x80000000) and MUST re-lock green without contrast-wobble hunting! */
    memset(&zs, 0, sizeof(zs));
    lens = 0;
    for (uint32_t k = 1u; k <= 77u; ++k) {
        z8_pose18_zservo_input_t zi;
        memset(&zi, 0, sizeof(zi));
        zi.flags = Z8_P18_ZS_DEFAULT_FLAGS;
        zi.id = 19; zi.frame = k; zi.phase = (int32_t)(k % 3u);
        zi.lens = lens; zi.lo = -6000 * 256; zi.hi = 6000 * 256; zi.slew = 1400 * 256;
        zi.f100 = 400; zi.mag4096 = 859; zi.noise = 6 * 256; zi.sa = 173;
        zi.head = 0; zi.base = INT32_C(0x7fffffff);
        zi.n = 3; zi.cell[0] = -256; zi.cell[1] = 0; zi.cell[2] = 256;
        assert(z8_pose18_zservo_tick(&zs, &zi, &zo) == 1);
        lens = zo.command;
    }
    assert(zs.frame == 77u && zs.ready == 1 && zo.green == 1);
    /* Simulate >200 ms AF-ON release & manual -215 um defocus before Press 2 (seq_30hz resets to 1..6) */
    zs.ready = 0;
    lens = -215 * 256;
    for (uint32_t k = 1u; k <= 6u; ++k) {
        z8_pose18_zservo_input_t zi;
        memset(&zi, 0, sizeof(zi));
        zi.flags = Z8_P18_ZS_DEFAULT_FLAGS;
        zi.id = 19; zi.frame = k; zi.phase = (int32_t)(k % 3u);
        zi.lens = lens; zi.lo = -6000 * 256; zi.hi = 6000 * 256; zi.slew = 1400 * 256;
        zi.f100 = 400; zi.mag4096 = 859; zi.noise = 6 * 256; zi.sa = 173;
        zi.head = 0; zi.base = INT32_C(0x7fffffff);
        zi.n = 3; zi.cell[0] = -256; zi.cell[1] = 0; zi.cell[2] = 256;
        assert(z8_pose18_zservo_tick(&zs, &zi, &zo) == 1 &&
               "Press 2 (frame 1..6 after 77-frame Press 1 on same subj_id) MUST NOT deadlock!");
        lens = zo.command;
    }
    assert(zo.green == 1 && lens >= -4 * 256 && lens <= 4 * 256 &&
           "Press 2 MUST re-converge directly to 0 um target plane without hunting!");

    z8_pose18_pupil_set_host_stock_ptrs(0u, 0u);
    z8_pose18_apply_ex(0u, Z8_POSE18_OVL_OFF);

    printf("  [PASS] 10. Portrait-AF v4 R14b Z-servo (lashes/glasses/profile/blink/restart/pull-in) + FC2Z eye-miss + 50ms single-eye failover\n");
}

int main(void) {
    printf("Running Portrait-AF v2/v3/v4 (A7R6 + e5-R14b Z-Servo + Single-Eye/Makeup + Stick-Figure) Host Suite...\n");
    test_a7r6_decoder_dfaces_and_merge();
    test_a7r6_hygiene_and_multi_tier_anchor();
    test_gates_g3_g5_g7_and_crossing();
    test_gate_g4_fc2z_and_rc1_crop_feedback();
    test_pupil_roi_l4_inferior_floor_and_neck_depth();
    test_cvt1_turn_bridge_and_certain_lock();
    test_liveview_overlay_plane3_and_hud();
    test_dfix_pupil_strip_and_sony_stick_overlay();
    test_joint_k2_decoder_and_validated_fallback();
    test_portrait_af_v4_r14b_zservo_and_single_eye_makeup();
    printf("ALL PORTRAIT-AF V2/V3/V4 HOST TESTS PASSED!\n");
    return 0;
}
