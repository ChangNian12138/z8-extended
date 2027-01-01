/* SPDX-License-Identifier: GPL-3.0-only */
#include "z8_features.h"
#include "z8_nf_shared.h"

uint32_t z8_body_epoch(void)
{
    return __atomic_load_n(&z8_nf_ctrl()->card_change_seen, __ATOMIC_ACQUIRE);
}

int z8_body_permitted(uint32_t epoch)
{
    volatile Z8NfControlState *c = z8_nf_ctrl();
#ifndef V71R7_HOST_TEST
    if (__atomic_load_n((volatile uint32_t *)(uintptr_t)Z8_NF_STANDBY_QUIESCE_VA, __ATOMIC_ACQUIRE))
        return 0;
#endif
    uint32_t reason = __atomic_load_n(&c->bypass_reason, __ATOMIC_ACQUIRE);
    uint32_t phase = __atomic_load_n(&c->boot_phase, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&c->magic, __ATOMIC_ACQUIRE) == Z8_NF_CTRL_MAGIC &&
           ((reason == Z8_NF_BYPASS_NONE && phase == Z8_NF_BOOT_ACTIVE && !z8_nf_is_safe_bypass()) ||
            (reason == Z8_NF_BYPASS_NO_CARD && phase == Z8_NF_BOOT_BYPASS && z8_nf_is_safe_bypass())) &&
           __atomic_load_n(&c->card_change_seen, __ATOMIC_ACQUIRE) == epoch &&
           !(__atomic_load_n(&c->save_dirty_mask, __ATOMIC_ACQUIRE) & Z8_NF_ACT_REPROBE);
}

void z8_body_result(int ok)
{
    volatile Z8NfControlState *c = z8_nf_ctrl();
    __atomic_fetch_add(ok ? &c->cfg_saves_ok : &c->cfg_saves_err, 1, __ATOMIC_RELAXED);
}
