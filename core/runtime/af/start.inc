/* SPDX-License-Identifier: GPL-3.0-only */
FP_R118_FS_SECTION int z8_faceprio_worker_start_once(void) {
    volatile z8_faceprio_state_t *st = w_fp_state();
    if (!st) return 0;
    fp_ensure_state_init(st);

    uint32_t flags = st->reserved[Z8_FP_RES_ASSET_FLAGS];
    if ((flags & Z8_FP_ASSET_TSK_RUNNING) != 0u) {
        return 1;
    }
    if ((flags & Z8_FP_ASSET_TSK_STARTING) != 0u) {
        return 0;
    }
    z8_fp_worker_ctx_t *ctx = fp_worker_ctx_get(1);
    if (!ctx) {
        return 0;
    }

    uint32_t prev = __atomic_fetch_or(&st->reserved[Z8_FP_RES_ASSET_FLAGS],
                                      Z8_FP_ASSET_TSK_STARTING, __ATOMIC_ACQ_REL);
    if ((prev & (Z8_FP_ASSET_TSK_RUNNING | Z8_FP_ASSET_TSK_STARTING)) != 0u) {
        return (prev & Z8_FP_ASSET_TSK_RUNNING) != 0u;
    }

    int32_t tid = w_spawn_cpu1(ctx, z8_faceprio_cpu1_task_entry);
    if (tid > 0) {
        __atomic_fetch_or(&st->reserved[Z8_FP_RES_ASSET_FLAGS],
                          Z8_FP_ASSET_TSK_RUNNING, __ATOMIC_RELEASE);
        return 1;
    }
    __atomic_fetch_and(&st->reserved[Z8_FP_RES_ASSET_FLAGS],
                       ~Z8_FP_ASSET_TSK_STARTING, __ATOMIC_RELEASE);
    return 0;
}
