/* SPDX-License-Identifier: GPL-3.0-only */

#include "bird_engine.h"
#include "bird_link.h"
#include "m1/z8_m1_u384_arm64.h"
#include "z8_ai_hub_abi.h"
#include "z8_c2_hd.h"
#include "z8_hd_crop.h"
#include "z8_xm6_c2_probe.h"

static Z8M1U384ArmState *examiner(void) { return (Z8M1U384ArmState *)(uintptr_t)Z8_M1_ARM_STATE_VA; }
static int holds_ours(void) { return ((Z8Core2LoaderExtTelem *)(uintptr_t)Z8_C2_EXT_TELEM_VA)->active_model == Z8_C2_MODEL_BIRD; }

uint32_t bird_engine_finder(void)
{
    const volatile Z8AiSlotDesc *finder = ((volatile Z8AiHubState *)(uintptr_t)Z8_AI_HUB_STATE_VA)->slots;

    return finder->state == Z8_AI_SLOT_COMMITTED ? finder->computed_crc32 : 0;
}

int bird_engine_open(struct bird_engine *e, uint32_t room)
{
    volatile z8_bhaf_state_t *st = z8_c2_hd_state();
    uint64_t mem;

    if (!st || word(SECOND_STATE) != 2 || z8_c2_hd_open(st, Z8_C2_MODEL_BIRD, BIRD_SUBJECT, &mem) < 0)
        return 0;
    e->mem = mem + CACHED_WINDOW;
    e->mem_dsp = z8_c2_hd_dsp_va(mem, room ? (room + 63u) & ~63u : 64u);
    e->file = examiner()->bundle_arm_va;
    e->file_dsp = examiner()->bundle_dsp_va;
    return e->mem_dsp != 0;
}

int bird_engine_run(const struct bird_engine *e, int part, const struct bird_net_part *p)
{
    if (word(SECOND_STATE) != 2 || !examiner()->active || !holds_ours())
        return 0;
    if (!z8_xm6_c2_dispatch_neupro_registry(e->file_dsp + bird_engine_part(e->file, part), e->mem_dsp + p->in, e->mem_dsp + p->out, p->in_row, p->in_plane, p->out_row, p->out_plane))
        return 1;
    z8_xm6_c2_begin_anew();
    return 0;
}

void bird_engine_close(void)
{
    volatile z8_bhaf_state_t *st = z8_c2_hd_state();

    if (st && word(SECOND_STATE) == 2 && examiner()->qdata_clobbered && holds_ours())
        z8_c2_hd_restore_slot29(st);
}
