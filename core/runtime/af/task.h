/* SPDX-License-Identifier: GPL-3.0-only */
/* Shared CPU1 RTOS ABI and lifetime. */
#ifndef Z8_AF_TASK_H
#define Z8_AF_TASK_H
#define Z8_FP_WORKER_CTX_MAGIC      0x3157465Au /* 'ZFW1'                        */
#define Z8_FP_WORKER_STACK_BYTES    32768u      /* 32 KiB 16B-aligned CPU1 stack */
#define Z8_FP_WORKER_PRIORITY       30u         /* Cooperative prio-30 (never 28)*/
#define Z8_FP_WORKER_CPU1_PROC      2u          /* 1-based: 1=CPU0, 2=CPU1, 3=CPU2*/
#define Z8_FP_WORKER_CPU1_AFFIN     2u          /* 1u << (2 - 1)                 */

#define Z8_FP_POOL_LOCK_WAIT_MS     0u          /* r104: strictly non-blocking try-lock (0 ms) */
#define Z8_FP_TICK_ACTIVE_MS        33u         /* ~30 Hz when active & matched                */
#define Z8_FP_TICK_IDLE_MS          50u         /* ~20 Hz idle poll                            */
#define Z8_FP_ASSET_TSK_RUNNING     (1u << 2)
#define Z8_FP_ASSET_TSK_STARTING    (1u << 3)

/* Nikon Z8 C3.11 uITRON task creation ABI (exact match to photo_worker.c:36-49) */
typedef struct z8_fp_rtos_task_rec {
    uint32_t  attributes;
    uint32_t  reserved;
    uintptr_t context;
    uintptr_t entry;
    uint32_t  priority;
    uint32_t  reserved2;
    uint64_t  stack_bytes;
    uintptr_t stack;
    uint32_t  processor;
    uint32_t  affinity;
} z8_fp_rtos_task_rec_t;

_Static_assert(sizeof(z8_fp_rtos_task_rec_t) == 56u, "C3.11 task ABI must be 56 B");
_Static_assert(offsetof(z8_fp_rtos_task_rec_t, processor) == 48u, "processor offset");

#endif
