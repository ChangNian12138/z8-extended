/* SPDX-License-Identifier: GPL-3.0-only */
/* The focus box has to stay on one eye: play packets through hook B1 at 30 per second. */
#include "z8_af_b1_abi.h"
#include "z8_subject_policy_v2_abi.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define LEFT 2
#define RIGHT 3
static uint64_t now_us;
static uint64_t clock_us(void) { return now_us; }
static Z8AfB1State st;
static uint8_t helper[0x180];
static uint32_t area = Z8_SETDB_AF_AREA_AUTO, gyro = Z8_GYRO_STATE_STATIC, frame;
static z8_b1_l4_sync_mbox_t l4;
static struct { int left, right, face, moves, last, box_jump; int16_t cx; } seen;

static void begin(const char *name) {
    z8_af_b1_init_defaults(&st);
    st.enabled = 1u;
    st.flags |= Z8_B1_FLAG_STANDALONE_NO_NF;
    memset(helper, 0, sizeof helper);
    memset(&seen, 0, sizeof seen);
    memset(&l4, 0, sizeof l4);
    now_us = 5000000u; frame = 100u;
    z8_af_b1_host_env_t env = {.b1_state=&st, .photo_af_area_mode=&area, .cv_gyro_state=&gyro, .now_us_fn=clock_us};
    env.ss_helper = helper;
    z8_af_b1_set_host_env(&env);
    z8_af_b1_set_host_l4_buffers(NULL, NULL, &l4, NULL);
    printf("%-34s", name);
}
static z8_af_subject_part_t part(int cx, int cy, int w, uint32_t status) {
    return (z8_af_subject_part_t){.detect_status=status, .cx=(int16_t)cx, .cy=(int16_t)cy, .w=(int16_t)w, .h=(int16_t)w, .conf=850};
}
/* Eyes at lx and rx (0: absent), face centre fx. Returns the slot that focusing gets. */
static int play(int gid, int fx, int lx, uint32_t ls, int rx, uint32_t rs) {
    z8_af_subject_packet_t p = {.frame_id=frame, .entry_count=1};
    z8_af_subject_part_t none = {.detect_status=8};
    p.entries[0] = (z8_af_subject_entry_t){.group_id=gid, .face=part(fx,120,80,1), .head=none, .body=none, .body_alt=none,
        .eye_left=lx ? part(lx,110,14,ls) : none, .eye_right=rx ? part(rx,110,14,rs) : none};
    z8_hook_b1_on_af_packet(&p);
    int slot = l4.final_slot;
    if (slot == LEFT) seen.left++; else if (slot == RIGHT) seen.right++; else seen.face++;
    if (slot == LEFT || slot == RIGHT) {
        if (seen.last && seen.last != slot) seen.moves++;
        if (seen.last) { int d = l4.post_cx - seen.cx; if (d < 0) d = -d; if (d > seen.box_jump) seen.box_jump = d; }
        seen.last = slot; seen.cx = l4.post_cx;
    }
    frame++; now_us += 33333u;
    return slot;
}
static void model(int gid, int cx, int right) {
    uint32_t q = st.wave2_mbox.seq + 2u;
    st.wave2_mbox = (z8_b1_wave2_mbox_t){.seq=q & ~1u, .frame_id=frame, .group_id=gid, .eye_cx=(int16_t)cx, .eye_cy=110,
        .eye_w=14, .eye_h=14, .eye_conf_q15=30000, .flags=Z8_B1_W2_FLAG_EYE_VALID | (right ? Z8_B1_W2_FLAG_RIGHT_EYE : 0u)};
}
static void show(void) {
    printf("left %3d  right %3d  face %3d  changes %3d  largest step %3d px\n", seen.left, seen.right, seen.face, seen.moves, seen.box_jump);
}
int main(void) {
    begin("nose model names the other eye");
    for (int i=0; i<240; ++i) { if (i % 6 == 0) model(3, 176, 1); play(3, 192, 208, 1, 0, 1); }
    show(); assert(seen.moves == 0 && seen.left == 240);

    begin("left eye drops out now and then");
    for (int i=0; i<240; ++i) play(3, 192, i % 7 >= 5 ? 0 : 208, 1, 176, 1);
    show(); assert(seen.moves == 0 && seen.right == 0 && seen.face <= 70);

    begin("pair to profile, new person");
    for (int i=0; i<10; ++i) assert(play(3, 192, 208, 1, 176, 1) == LEFT);
    assert(play(4, 192, 208, 1, 0, 1) == LEFT);
    assert(play(4, 192, 0, 1, 176, 1) != RIGHT);
    assert(play(4, 192, 0, 1, 176, 1) == RIGHT);
    for (int i=0; i<10; ++i) assert(play(4, 192, 208, 1, 176, 1) == RIGHT);
    for (int i=0; i<2; ++i) assert(play(4, 192, 208, 1, 0, 1) != LEFT);
    assert(play(4, 192, 208, 1, 176, 1) == RIGHT);
    show(); assert(seen.moves == 1);

    begin("left eye expired for a moment");
    for (int i=0; i<240; ++i) play(3, 192, 208, i % 7 >= 5 ? 5 : 1, 176, 1);
    show(); assert(seen.moves == 0 && seen.left == 240);

    begin("looking at the camera, box jitters");
    for (int i=0; i<240; ++i) { int j = (i * 7) % 9 - 4; model(3, j > 0 ? 176 : 208, j > 0); play(3, 192 + j / 2, 208 + j / 4, 1, 176 + j / 4, 1); }
    show(); assert(seen.moves == 0);

    begin("models disagree, no native eye");
    for (int i=0; i<240; ++i) { if (i % 2 == 0) model(3, i % 4 ? 176 : 208, i % 4 != 0); play(3, 192, 0, 1, 0, 1); }
    show(); assert(seen.moves == 0 && seen.left > 100);

    begin("head turns, once each way");
    for (int i=0; i<60; ++i) play(3, 192, 200, 1, 170, 1);
    int t = 0;
    while (play(3, 192, 214, 1, 184, 1) != RIGHT) assert(++t < 60);
    for (int i=0; i<60; ++i) play(3, 192, 214, 1, 184, 1);
    assert(t >= 3 && t <= 6 && seen.moves == 1);
    for (int i=0; i<60; ++i) play(3, 192, 200, 1, 170, 1);
    show(); assert(seen.moves == 2);

    begin("far eye disappears for good");
    for (int i=0; i<30; ++i) play(3, 192, 208, 1, 176, 1);
    for (t=0; play(3, 192, 0, 1, 184, 1) != RIGHT; ++t) assert(t < 30);
    show(); assert(t >= 3 && t <= 6 && seen.moves == 1);

    begin("the same eye under two names");
    for (int i=0; i<120; ++i) play(3, 192, i & 1 ? 190 : 0, 1, i & 1 ? 0 : 190, 1);
    show(); assert(seen.box_jump <= 2 && seen.face == 0);

    begin("eye picked by the user");
    for (int i=0; i<30; ++i) play(3, 192, 200, 1, 170, 1);
    assert(seen.right == 0);
    *(int32_t *)(void *)(helper + Z8_SS_HELPER_USER_EYE_GID) = 3;
    *(uint32_t *)(void *)(helper + Z8_SS_HELPER_USER_EYE) = 2;
    for (int i=0; i<60; ++i) { model(3, 200, 0); assert(play(3, 192, 200, 1, 170, 1) == RIGHT); }
    *(uint32_t *)(void *)(helper + Z8_SS_HELPER_USER_EYE) = 1;
    assert(play(3, 192, 200, 1, 170, 1) == LEFT);
    *(uint32_t *)(void *)(helper + Z8_SS_HELPER_USER_EYE) = 2;
    *(int32_t *)(void *)(helper + Z8_SS_HELPER_USER_EYE_GID) = 4;      /* another subject's choice */
    for (int i=0; i<30; ++i) assert(play(3, 192, 200, 1, 170, 1) == LEFT);
    show();

    begin("eye held by Nikon while AF runs");
    for (int i=0; i<10; ++i) play(3, 192, 200, 1, 170, 1);
    helper[Z8_SS_HELPER_EYE_HOLD_ON] = 1; *(uint32_t *)(void *)(helper + Z8_SS_HELPER_EYE_HOLD) = 2;
    for (int i=0; i<10; ++i) assert(play(3, 192, 200, 1, 170, 1) == RIGHT);
    assert(*(uint32_t *)(void *)(helper + Z8_SS_HELPER_EYE_HOLD) == 2 && helper[Z8_SS_HELPER_EYE_HOLD_ON] == 1);
    show();

    begin("screen is told, next person is new");
    for (int i=0; i<10; ++i) play(3, 192, 214, 1, 184, 1);
    assert(*(uint32_t *)(void *)(helper + Z8_SS_HELPER_EYE_HOLD) == 2 && helper[Z8_SS_HELPER_EYE_HOLD_ON] == 0);
    assert(play(4, 192, 200, 1, 170, 1) == LEFT);
    assert(*(uint32_t *)(void *)(helper + Z8_SS_HELPER_EYE_HOLD) == 1);
    show();

    begin("repeated packets do not count");
    for (int i=0; i<30; ++i) play(3, 192, 200, 1, 170, 1);
    for (int i=0; i<40; ++i) { assert(play(3, 192, 214, 1, 184, 1) == LEFT); frame--; now_us -= 33333u; }
    show();
    puts("PASS: one eye at a time");
    return 0;
}
