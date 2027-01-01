/* SPDX-License-Identifier: GPL-3.0-only */
/* The chosen person while people cross: detector record -> keep -> subject database -> policy. */
#include "z8_people_link.h"
#include "z8_subject_policy_v2_abi.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { W = 384, H = 256, SLOT = 0x148, FACE = 0, TORSO = 1, HEAD = 2 };
static const int NAME_OF[3] = { 1, 0, 2 };
static _Alignas(8) uint8_t record[0x400], frame[0x40], slots[SLOT * 3];
static z8_subject_db_t db;
static z8_subject_policy_state_t st;
static uint32_t area = Z8_SETDB_AF_AREA_AUTO, valid, result;
static uint8_t manual;
struct person { int x, y, size, gid, score; };

static int32_t *box(int part, int i) { return (int32_t *)(void *)(slots + part * SLOT + i * 0x20); }
static int32_t *count(int part) { return (int32_t *)(void *)(slots + part * SLOT + 0x140); }
static void add(int part, int x, int y, int w, int h, int score, int name)
{
    const int32_t v[8] = { x, y, w, h, -1, score, part, name };

    memcpy(box(part, (*count(part))++), v, sizeof v);
}
static void start(void)
{
    const uint64_t f = (uintptr_t)frame, s = (uintptr_t)slots;
    static int16_t grid[2] = { -1, -1 }, rect[4];
    static z8_policy_host_env_t env;
    static z8_policy_v2_host_ext_t ext;

    memset(record, 0, sizeof record);
    memset(&db, 0, sizeof db);
    memcpy(record + 0x28, &f, 8);
    memcpy(record + 0x48, &s, 8);
    memcpy(record + 0x310, &s, 8);
    *(int16_t *)(void *)(frame + 0x36) = W;
    *(int16_t *)(void *)(frame + 0x38) = H;
    record[0xFC] = 1;
    z8_subject_policy_init_defaults(&st);
    st.flags |= Z8_POL_FLAG_STANDALONE_NO_NF;
    st.enabled = 1;
    st.profile = Z8_POL_PROFILE_PEOPLE;
    env = (z8_policy_host_env_t){ .pol_state = &st, .ss_primary_cache_valid = &valid, .ss_manual_switch_active = &manual };
    ext = (z8_policy_v2_host_ext_t){ .photo_af_area_mode = &area, .ss_af_grid_xy = grid, .ss_af_area_q12_rect = rect };
    z8_subject_policy_set_host_env(&env);
    z8_subject_policy_v2_set_host_ext(&ext);
    memset(&z8_people_host_keep, 0x5A, sizeof z8_people_host_keep);     /* memory that was never written */
    result = 100;
    manual = 0;
    area = Z8_SETDB_AF_AREA_AUTO;
}

/* One picture. The database says which boxes the camera filed under which number; `main` is Nikon's choice. */
static int picture(const struct person *p, int n, int main)
{
    z8_selection_list_t sl = { 0 };
    z8_commit_ctx_t ctx = { .db = &db, .selection_list = &sl };
    int chosen = -1;

    memset(slots, 0, sizeof slots);
    memset(&db, 0, sizeof db);
    for (int i = 0; i < n; i++) {
        if (!p[i].score)
            continue;
        add(HEAD, p[i].x, p[i].y, p[i].size, p[i].size, p[i].score, NAME_OF[HEAD]);
        add(TORSO, p[i].x, p[i].y + p[i].size * 2, p[i].size * 2, p[i].size * 3, p[i].score, NAME_OF[TORSO]);
    }
    *(uint32_t *)(void *)(record + 0x2D0) = ++result;
    z8_people_host_ms += 50;
    z8_people_hits((uintptr_t)record);
    db.frame_id = ctx.frame_id = result;
    for (int i = 0; i < n; i++) {
        z8_subject_group_t *g = &db.groups[i];

        for (int c = 0; c < (int)Z8_NUM_CATEGORIES; c++)
            g->part_slot[c] = -1;
        g->group_id = p[i].gid;
        g->state = p[i].score ? Z8_SUBJ_STATE_ACTIVE : 0;
        for (int c = TORSO; c <= HEAD && p[i].score; c++) {
            z8_subject_part_t *q = &db.banks[c].parts[i];

            g->part_slot[c] = (int8_t)i;
            q->state = Z8_SUBJ_STATE_ACTIVE;
            q->detect_state = 2;
            q->detect_streak = 9;
            q->confidence_score = q->det_conf = 900;
            q->det_valid = 1;
            q->pos_src_mode = q->size_src_mode = 1;
            q->group_id = p[i].gid;
            q->category_id = c;
            q->det_cx = (int16_t)p[i].x;
            q->det_cy = (int16_t)(p[i].y + (c == TORSO ? p[i].size * 2 : 0));
            q->det_w = (int16_t)(p[i].size * (c == TORSO ? 2 : 1));
            q->det_h = (int16_t)(p[i].size * (c == TORSO ? 3 : 1));
        }
        if (p[i].score) {
            sl.entries[sl.count++] = (z8_selection_entry_t){
                .action_mode = 2, .group_id = p[i].gid, .input_cat = Z8_CAT_HEAD_IND, .selected_part_cat = Z8_CAT_HEAD_IND,
                .selection_rank = p[i].gid == main ? Z8_RANK_PRIMARY : Z8_RANK_SECONDARY, .priority_flag = p[i].gid == main,
                .rect_x = (int16_t)p[i].x, .rect_y = (int16_t)p[i].y, .rect_w = (int16_t)p[i].size, .rect_h = (int16_t)p[i].size };
        }
    }
    db.group_count = (uint32_t)sl.count;
    valid = 1;
    z8_subject_policy_on_commit(&ctx);
    for (int i = 0; i < sl.count; i++)
        if (sl.entries[i].selection_rank == Z8_RANK_PRIMARY) {
            assert(chosen < 0);
            chosen = sl.entries[i].group_id;
        }
    return chosen;
}

/* Two people walk side by side, then Nikon's numbers change places. */
static void swapped_numbers(int held)
{
    struct person p[2] = { { 150, 80, 20, 1, 900 }, { 230, 80, 20, 2, 900 } };

    start();
    record[0xFC] = (uint8_t)held;
    for (int i = 0; i < 12; i++) {
        p[0].x++;
        p[1].x--;
        assert(picture(p, 2, 1) == 1);
    }
    p[0].gid = 2;
    p[1].gid = 1;
    for (int i = 0; i < 6; i++)
        assert(picture(p, 2, 1) == (held ? 2 : 1));
    assert(z8_people_host_keep.s.running == held);
}

static void lifted_score(void)
{
    const struct person p[2] = { { 150, 80, 20, 1, 900 }, { 250, 80, 20, 2, 900 } };
    struct person weak[2] = { p[0], p[1] };

    start();
    for (int i = 0; i < 5; i++)
        picture(p, 2, 1);
    weak[0].score = weak[1].score = 450;
    picture(weak, 2, 1);
    assert(box(HEAD, 0)[5] == 700 && box(TORSO, 0)[5] == 700);
    assert(box(HEAD, 1)[5] == 450 && box(TORSO, 1)[5] == 450);

    /* a box of another kind in front: the place in the camera's list must still be the right one */
    memset(slots, 0, sizeof slots);
    add(HEAD, 40, 40, 20, 20, 650, 6);
    add(HEAD, 150, 80, 20, 20, 460, NAME_OF[HEAD]);
    *(uint32_t *)(void *)(record + 0x2D0) = ++result;
    z8_people_host_ms += 50;
    z8_people_hits((uintptr_t)record);
    assert(box(HEAD, 0)[5] == 650 && box(HEAD, 1)[5] == 700);

    /* the same result again is no new look */
    const uint32_t looks = z8_people_host_keep.s.look;
    z8_people_hits((uintptr_t)record);
    assert(z8_people_host_keep.s.look == looks);
}

/* He goes behind somebody and Nikon's number stays on that person: nobody, for a while. */
static void hidden(void)
{
    struct person p[2] = { { 150, 80, 20, 1, 900 }, { 230, 80, 24, 2, 900 } };
    int nobody = 0, other = 0;

    start();
    for (int i = 0; i < 12; i++) {
        p[1].x -= 5;
        assert(picture(p, 2, 1) == 1);
    }
    p[0].score = 0;
    p[1].gid = 1;
    for (int i = 0; i < 60; i++) {
        p[1].x -= p[1].x > 110 ? 5 : 0;         /* he walks past and stops on the other side */
        const int r = picture(p, 2, 1);

        nobody += r < 0;
        other += r == 1;
        assert(!(other && r < 0));              /* it gives up once, it does not flicker */
    }
    assert(nobody >= 10 && nobody <= 26 && other >= 30);
}

static void lets_go(void)
{
    const struct person p[2] = { { 150, 80, 20, 1, 900 }, { 250, 80, 20, 2, 900 } };

    start();
    for (int i = 0; i < 5; i++)
        assert(picture(p, 2, 1) == 1);
    assert(z8_people_host_keep.s.me >= 0);
    manual = 1;                                 /* the user turns to the other one */
    for (int i = 0; i < 3; i++)
        assert(picture(p, 2, 2) == 2);
    assert(z8_people_host_keep.s.me < 0);
    manual = 0;
    for (int i = 0; i < 5; i++)
        assert(picture(p, 2, 2) == 2);
    assert(z8_people_host_keep.s.me >= 0);
    record[0xFC] = 0;                           /* AF released */
    picture(p, 2, 1);
    assert(!z8_people_host_keep.s.running && z8_people_host_keep.s.me < 0);
    record[0xFC] = 1;
    for (int i = 0; i < 5; i++)
        picture(p, 2, 1);
    z8_people_host_ms += 5000;                  /* a pause: old positions mean nothing */
    picture(p, 2, 1);
    assert(z8_people_host_keep.s.look == 1);
    area = Z8_SETDB_AF_AREA_SINGLE;             /* a point that the user sets */
    picture(p, 2, 1);
    assert(!z8_people_host_keep.s.running);
}

/* A registered person is recognised while the held one is hidden: he leads at once, and is held from then on. */
static void registered(void)
{
    struct person p[2] = { { 150, 80, 20, 1, 900 }, { 230, 80, 20, 2, 900 } };
    static z8_faceprio_state_t fp;
    z8_policy_host_env_t env = { .pol_state = &st, .ss_primary_cache_valid = &valid, .ss_manual_switch_active = &manual, .fp_state = &fp };

    start();
    memset(&fp, 0, sizeof fp);
    fp.magic = Z8_FACEPRIO_STATE_MAGIC;
    fp.mode = Z8_FP_MODE_REID;
    fp.hyst_active_gid = -1;
    z8_subject_policy_set_host_env(&env);
    for (int i = 0; i < 8; i++)
        assert(picture(p, 2, 1) == 1);
    p[0].score = 0;
    fp.hyst_active_gid = 2;
    for (int i = 0; i < 4; i++)
        assert(picture(p, 2, 2) == 2);
    fp.hyst_active_gid = -1;                    /* turned away: no face, the numbers change places */
    p[0].score = 900;
    p[0].gid = 2;
    p[1].gid = 1;
    for (int i = 0; i < 4; i++)
        assert(picture(p, 2, 2) == 1);
}

/* Any boxes, any numbers, any width: no overflow, no index outside. */
static void anything(void)
{
    static const int WIDTH[4] = { 384, 640, 1024, 1 };

    srand(7);
    start();
    for (int i = 0; i < 40000; i++) {
        const int wild = i % 7 == 0;

        memset(slots, 0, sizeof slots);
        if (i % 500 == 0)
            *(int16_t *)(void *)(frame + 0x36) = (int16_t)WIDTH[i / 500 % 4];
        for (int p = 0; p < 3; p++) {
            for (int k = rand() % 11; k > 0; k--)
                add(p, wild ? rand() % 65536 - 32768 : rand() % 384, wild ? rand() % 65536 - 32768 : rand() % 256, rand() % (wild ? 32768 : 90), rand() % (wild ? 32768 : 90), rand() % 1001, rand() % 9 ? NAME_OF[p] : 9);
            if (rand() % 50 == 0)
                *count(p) = rand() % 3 ? 1000 : -5;
        }
        for (int g = 0; g < (int)Z8_MAX_GROUPS; g++) {
            db.groups[g].state = rand() % 3 ? Z8_SUBJ_STATE_ACTIVE : 0;
            db.groups[g].group_id = rand() % 28 - 1;
            for (int p = 0; p < 3; p++) {
                const int s = rand() % 30 - 2;
                z8_subject_part_t *q = &db.banks[p].parts[(s + 26) % 26];

                db.groups[g].part_slot[p] = (int8_t)s;
                q->detect_state = (uint32_t)(rand() % 4);
                q->det_cx = (int16_t)(wild ? rand() : rand() % 384);
                q->det_cy = (int16_t)(wild ? rand() : rand() % 256);
                q->det_w = q->det_h = (int16_t)(rand() % 90);
            }
        }
        *(uint32_t *)(void *)(record + 0x2D0) = (uint32_t)rand();
        z8_people_host_ms += (uint32_t)(rand() % 120);
        z8_people_hits((uintptr_t)record);
        const int32_t r = z8_people_number(&db);
        assert(r >= KEEP_NOBODY && r < 28);
        z8_people_decided(&db, r >= 0 && rand() % 9 ? r : rand() % 28 - 1, rand() % 2, rand() % 20 == 0);
    }
    *(int16_t *)(void *)(frame + 0x36) = W;
}

/* e5-R10: Session-only BODYNP clothing memory (anchor_q7 vs live_q7), 3-tick coexisted peer
 * protection, 2-vote swap_body crossing reclaim, same_prior uniform twin guard, and long_cold block. */
static void make_body_emb(int8_t out[64], int seed_a, int seed_b)
{
    for (int d = 0; d < 64; ++d) {
        out[d] = (int8_t)((d & 1) ? seed_a : seed_b);
    }
}

static void publish_host_p0_body(z8_p0_body_mbox_t *mb, uint32_t fid, int n,
                                 const int gids[], const int8_t embs[][64])
{
    memset(mb, 0, sizeof(*mb));
    mb->cfg.magic            = Z8_P0_BODY_MBOX_MAGIC;
    mb->cfg.abi_ver          = Z8_P0_BODY_MBOX_ABI_VER;
    mb->resp_hdr.resp_seq    = (fid * 2u) + 2u; /* even = settled */
    mb->resp_hdr.frame_id    = fid;
    mb->resp_hdr.model_state = Z8_BODY_MODEL_STATE_READY;
    mb->resp_hdr.cand_count  = (uint8_t)n;
    for (int i = 0; i < n; ++i) {
        mb->resp_hdr.cand_gid[i] = (int16_t)gids[i];
        memcpy(mb->resp_vec.cand_emb_q7[i], embs[i], 64);
    }
}

static void e5_r10_body_crossing_and_twin_guard(void)
{
    static z8_p0_body_mbox_t bmb;
    int8_t coat_red[64], coat_blue[64], coat_twin[64];
    make_body_emb(coat_red,   22,  -4);
    make_body_emb(coat_blue,  -6,  21);
    make_body_emb(coat_twin,  21,  -4); /* cos > 0.99 with coat_red -> uniform twin! */

    start();
    z8_people_set_host_body_mbox(&bmb);
    struct person p[2] = { { 150, 80, 20, 1, 900 }, { 230, 80, 20, 2, 900 } };
    for (int f = 0; f < 6; ++f) {
        p[0].x += 4;
        p[1].x -= 4;
        int gids[2] = { p[0].gid, p[1].gid };
        int8_t e[2][64];
        memcpy(e[0], coat_red, 64);
        memcpy(e[1], coat_blue, 64);
        publish_host_p0_body(&bmb, result + 1u, 2, gids, e);
        assert(picture(p, 2, 1) == 1);
    }
    /* Crossing occlusion for 4 frames (>= 3 ticks): protagonist (coat_red) is hidden behind
     * bystander (coat_blue), while Nikon hands gid=1 to bystander! Coexisted peer guard must
     * refuse gid=1 (< 0 = nobody) rather than stealing bystander! */
    p[0].score = 0;
    p[1].gid   = 1;
    for (int f = 0; f < 4; ++f) {
        p[1].x -= 5;
        int gids[1] = { 1 };
        int8_t e[1][64];
        memcpy(e[0], coat_blue, 64);
        publish_host_p0_body(&bmb, result + 1u, 1, gids, e);
        assert(picture(p, 2, 1) < 0 && "3-tick coexisted peer guard MUST refuse bystander steal during crossing!");
    }
    /* Protagonist (coat_red) re-emerges far right (x=246, beyond cold kinematic gate from x=174!)
     * under swapped gid=2 while bystander (coat_blue) continues left under gid=1 ->
     * 2-vote BODYNP fragment/swap reclaim MUST recover gid=2! */
    p[0] = (struct person){ 246, 80, 20, 2, 900 };
    int reclaimed = 0;
    for (int f = 0; f < 4; ++f) {
        p[0].x += 2;
        p[1].x -= 2;
        int gids[2] = { 2, 1 };
        int8_t e[2][64];
        memcpy(e[0], coat_red,  64);
        memcpy(e[1], coat_blue, 64);
        publish_host_p0_body(&bmb, result + 1u, 2, gids, e);
        if (picture(p, 2, 1) == 2) reclaimed++;
    }
    assert(reclaimed >= 2 && "e5-R10 2-vote swap_body MUST reclaim distinct-clothing protagonist across swapped GID!");

    /* 2. Uniform twin guard (same_prior cos > 0.80 on pre-crossing anchor_q7):
     *    When two players wear identical team uniforms (coat_red vs coat_twin, cos > 0.99),
     *    far-distance body reclaim MUST be suppressed so identical jerseys never hijack focus! */
    start();
    z8_people_set_host_body_mbox(&bmb);
    p[0] = (struct person){ 150, 80, 20, 1, 900 };
    p[1] = (struct person){ 230, 80, 20, 2, 900 };
    for (int f = 0; f < 6; ++f) {
        int gids[2] = { 1, 2 };
        int8_t e[2][64];
        memcpy(e[0], coat_red,  64);
        memcpy(e[1], coat_twin, 64);
        publish_host_p0_body(&bmb, result + 1u, 2, gids, e);
        assert(picture(p, 2, 1) == 1);
    }
    p[0].score = 0;
    p[1].gid   = 1;
    for (int f = 0; f < 4; ++f) {
        int gids[1] = { 1 };
        int8_t e[1][64];
        memcpy(e[0], coat_twin, 64);
        publish_host_p0_body(&bmb, result + 1u, 1, gids, e);
        assert(picture(p, 2, 1) < 0);
    }
    /* Stranger in same uniform appears far right at x=255 under gid=3 -> same_prior MUST block body jump! */
    p[0] = (struct person){ 255, 80, 20, 3, 900 };
    for (int f = 0; f < 4; ++f) {
        int gids[2] = { 3, 1 };
        int8_t e[2][64];
        memcpy(e[0], coat_red,  64);
        memcpy(e[1], coat_twin, 64);
        publish_host_p0_body(&bmb, result + 1u, 2, gids, e);
        assert(picture(p, 2, 1) < 0 && "e5-R10 same_prior uniform twin guard MUST prevent false body jump!");
    }

    /* Duplicate P0BD resp_seq across 8 consecutive frames MUST only be ingested ONCE! */
    start();
    z8_people_set_host_body_mbox(&bmb);
    struct person solo[1] = { { 150, 80, 20, 1, 900 } };
    for (int f = 0; f < 4; ++f) (void)picture(solo, 1, 1);
    {
        int gids[1] = { 1 };
        int8_t e[1][64];
        memcpy(e[0], coat_red, 64);
        publish_host_p0_body(&bmb, result + 1u, 1, gids, e);
        for (int f = 0; f < 8; ++f) {
            solo[0].x += 2;
            (void)picture(solo, 1, 1);
        }
        struct keep_state *ks = &z8_people_host_keep.s;
        assert(ks->me >= 0 && ks->track[ks->me].body_slot >= 0);
        struct keep_body_slot *bs = &ks->body_pool[ks->track[ks->me].body_slot];
        assert(bs->live_n == 1u && bs->anchor_n == 1u &&
               "Unchanged P0BD resp_seq MUST NOT be double-counted into anchor_n or live_q7!");
    }

    z8_people_set_host_body_mbox(NULL);
}

int main(void)
{
    swapped_numbers(0);
    swapped_numbers(1);
    lifted_score();
    hidden();
    lets_go();
    registered();
    e5_r10_body_crossing_and_twin_guard();
    anything();
    puts("PASS: people keep");
    return 0;
}
