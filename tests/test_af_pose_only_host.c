/* SPDX-License-Identifier: GPL-3.0-only */
/* Exercise the production B1 hook and pose mailbox with no AF policy or VIP. */
#include <assert.h>
#include <string.h>
#include "z8_af_b1_abi.h"
#include "z8_pose18_anchor.c"

static z8_af_subject_packet_t packet;
static z8_af_subject_packet_t before;
static Z8AfB1State state;
static z8_nf_ctrl_view_t control = {.magic = Z8_NF_CTRL_MAGIC};
static z8_b1_l4_sync_mbox_t sync_box;
static uint32_t area = Z8_SETDB_AF_AREA_AUTO;
static uint8_t manual;

static void unchanged(void) {
    before = packet;
    z8_hook_b1_on_af_packet(&packet);
    assert(!memcmp(&before, &packet, sizeof(packet)));
}

int main(void) {
    z8_af_b1_host_env_t env = {
        .nf_ctrl = &control, .b1_state = &state, .ss_manual_switch_active = &manual,
        .photo_af_area_mode = &area
    };
    z8_af_b1_set_host_env(&env);
    z8_af_b1_set_host_l4_buffers(NULL, NULL, &sync_box, NULL);
    z8_af_b1_init_defaults(&state);
    z8_pose18_on_start();
    packet.frame_id = 8;
    packet.entry_count = 1;
    z8_af_subject_entry_t *e = &packet.entries[0];
    e->group_id = 7;
    e->head = (z8_af_subject_part_t){.detect_status=1, .cx=192, .cy=120, .w=56, .h=72, .conf=850};
    unchanged();
    uint8_t on = 1;
    z8_pose18_apply(&on);
    /* Simulate a completed worker inference for the current generation. */
    g_pose18.history_generation = p18_active_generation();
    p18_mbox_publish(8, 7, 192*64, 88*64, 22*64, 24*64, 850, 0);
    assert(!control.enabled_mask && !state.enabled);
    manual = 1;
    unchanged();
    manual = 0;
    area = Z8_SETDB_AF_AREA_WIDE_C1;
    unchanged();
    area = Z8_SETDB_AF_AREA_AUTO;
    control.safe_bypass = 1;
    unchanged();
    control.safe_bypass = 0;
    state.flags |= Z8_B1_FLAG_SHADOW_ONLY;
    unchanged();
    state.flags &= ~Z8_B1_FLAG_SHADOW_ONLY;
    e->eye_left = e->head;
    unchanged();
    e->eye_left.detect_status = 8;
    e->group_id = 8;
    unchanged();
    e->group_id = 7;
    z8_hook_b1_on_af_packet(&packet);
    assert(e->head.cy == 88 && e->head.w == 22 && e->head.h == 24);
    assert(state.bias_gid == 7 && !state.enabled && !control.enabled_mask);
    assert(sync_box.frame_id == 8 && sync_box.post_cy == 88 && sync_box.final_slot == 1);
    assert(sync_box.flags & Z8_B1_L4_FL_MUTATED);
    manual = 1;
    unchanged();
    assert(!(sync_box.flags & Z8_B1_L4_FL_MUTATED));
    manual = 0;
    on = 0;
    z8_pose18_apply(&on);
    state.enabled = 1;
    control.enabled_mask = ~0u;
    e->head.cy = 120;
    unchanged();
    return 0;
}
