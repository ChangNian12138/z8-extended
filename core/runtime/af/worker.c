/* SPDX-License-Identifier: GPL-3.0-only */
/* CPU1 when there is no gallery, enrollment or Re-ID. Use the same RTOS task,
 * heap publication, NV12 copy, cache/pool discipline and priorities as the
 * combined worker. There is one producer for the shared HD workspace. */
#if !defined(Z8_NO_FACE_PRIORITY) || !defined(Z8_AF_RUNTIME)
#error "The frame-only worker must be the sole AF worker"
#endif

#include "z8_subject_select_abi.h"
#include "z8_faceprio_abi.h"
#include "z8_ai_res_guard.h"
#include "z8_nf_shared.h"
#include "z8_bird_af.h"
#include "z8_hd_crop.h"
#include "z8_c2_hd.h"
#include "z8_m1_u384_arm64.h"
#include "z8_people_async_coord.h"
#ifdef Z8_WITH_POSE18
#include "z8_pose18_abi.h"
#endif
#include "task.h"

typedef struct {
    uint32_t magic;
    void *self_raw, *stack_raw, *stack_aligned;
    int32_t task_id;
    uint64_t lock_hold_sum_us, lock_hold_count;
#ifdef Z8_WITH_POSE18
    uint8_t *pose_room;
    uint8_t pose_attempted;
#endif
    _Alignas(64) uint8_t a1a_ws[Z8_BHC_A1A_WS_BYTES];
} z8_fp_worker_ctx_t;

#define FP_463_ENRU
#define FP_R118_FS_SECTION
#include "platform.inc"
#include "frames.inc"

static void z8_faceprio_cpu1_task_entry(void *arg) {
    (void)arg;
    for (;;) {
        volatile z8_faceprio_state_t *st = w_fp_state();
        if (w_standby_quiesced() || st->magic != Z8_FACEPRIO_STATE_MAGIC ||
            z8_nf_is_safe_bypass()) {
            w_dly_tsk(Z8_FP_TICK_IDLE_MS);
            continue;
        }
#ifdef Z8_WITH_BIRD_AF
        uint32_t bird_ms = z8_bird_af_turn();
        if (bird_ms) {
            w_dly_tsk(bird_ms);
            continue;
        }
#endif
        uint32_t sleep_ms = 0;
        int ran = 0;
#ifdef Z8_AF_PEOPLE
        int rc = 0;
        if (z8_bhaf_is_armed()) {
            ran = z8_fhb1_people_worker_step(&rc, 0, &sleep_ms);
            if (!ran) z8_c2_hd_finish_disarm();
        }
#ifndef Z8_NO_AI_AF
        if (!ran && !w_read_photo_video_mode() && z8_m1_u384_active_is_armed())
            ran = z8_m1_u384_active_tick(&sleep_ms) > 0;
#endif
#endif
        st->reserved[Z8_FP_RES_TICK_COUNT]++;
        w_dly_tsk(sleep_ms ? sleep_ms : (ran ? Z8_FP_TICK_ACTIVE_MS : Z8_FP_TICK_IDLE_MS));
    }
}

#include "start.inc"
