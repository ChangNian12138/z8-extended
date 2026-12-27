/* SPDX-License-Identifier: GPL-3.0-only */
/*
 * Host C11 ASan + UBSan unit tests for modules/bird-af:
 *   1. bird_math.h: ex() / share() extreme-value guard (no IEEE-754 sign-flip, NaN, or Inf)
 *   2. bird_focus.c: bird_follow() with duplicate/backward timestamps, bird_in_focus() & bird_read()
 *   3. bird_motion.c: bird_patch_cut() / bird_patch_find()
 *   4. bird_rules.c: bird_start() / bird_goes() / bird_step() / bird_answer() / bird_stays() / bird_proven() / bird_trial()
 *   5. bird_link.h: 16-byte DRAM anchor fail-closed behavior, 64B-aligned combined heap layout, seqlock
 */
#define Z8_BIRD_AF_HOST_TEST 1
#define V71R7_HOST_TEST 1

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../modules/bird-af/rules/bird_rules.c"
#include "../modules/bird-af/rules/bird_focus.c"
#ifdef __aarch64__          /* NEON */
#include "../modules/bird-af/rules/bird_motion.c"
#endif
#include "../modules/bird-af/bird_link.h"

/* Host-side backing storage required under Z8_BIRD_AF_HOST_TEST / V71R7_HOST_TEST */
Z8NfControlState z8_nf_host_ctrl;
Z8FpF2State z8_fp_f2_host_state;
struct bird_anchor z8_bird_host_anchor;
struct bird_memory z8_bird_host_memory;
struct bird_pictures z8_bird_host_pictures;
uint32_t z8_bird_host_ms;
uint32_t z8_bird_host_photo_area;

static void test_math_ex_and_share(void)
{
    static const double ex_xs[] = {
        -1e9, -10000.0, -750.0, -711.0, -710.0, -700.001, -700.0, -699.9,
        -100.0, -10.0, -1.0, 0.0, 1.0, 10.0, 100.0, 699.9, 700.0,
        700.001, 710.0, 711.0, 750.0, 1000.0, 1420.0, 10000.0, 1e9
    };
    double prev = -1.0;

    for (size_t i = 0; i < sizeof(ex_xs) / sizeof(ex_xs[0]); i++) {
        double x = ex_xs[i];
        double v = ex(x);
        assert(isfinite(v));
        assert(v >= 0.0);
        assert(v >= prev);
        if (x < -700.0)
            assert(v == 0.0);
        if (x >= -700.0)
            assert(v > 0.0);
        prev = v;
    }
    assert(fabs(ex(0.0) - 1.0) < 1e-12);
    assert(fabs(ex(1.0) - exp(1.0)) < 1e-12);
    assert(fabs(ex(-1.0) - exp(-1.0)) < 1e-12);
    assert(ex(700.0) > 1e303 && isfinite(ex(700.0)));
    assert(ex(710.0) > ex(700.0) && isfinite(ex(710.0)));
    assert(ex(10000.0) == ex(750.0) && isfinite(ex(10000.0)));
    assert(ex(NAN) == 0.0);

    static const double sh_xs[] = {
        -1e9, -10000.0, -1420.0, -750.0, -711.0, -710.0, -709.0, -700.0,
        -699.9, -50.0, -10.0, -1.0, 0.0, 1.0, 10.0, 50.0, 699.9, 700.0,
        709.0, 710.0, 711.0, 750.0, 1420.0, 10000.0, 1e9
    };
    prev = -1.0;
    for (size_t i = 0; i < sizeof(sh_xs) / sizeof(sh_xs[0]); i++) {
        double x = sh_xs[i];
        double v = share(x);
        assert(isfinite(v));
        assert(v >= 0.0 && v <= 1.0);
        assert(v >= prev);
        if (x <= -700.0)
            assert(v == 0.0);
        if (x >= 700.0)
            assert(v == 1.0);
        prev = v;
    }
    assert(fabs(share(0.0) - 0.5) < 1e-12);
    assert(fabs(share(1.0) + share(-1.0) - 1.0) < 1e-12);
    assert(fabs(share(10.0) + share(-10.0) - 1.0) < 1e-12);
    assert(share(NAN) == 0.0);

    /* Dense sweep across [-1500, +1500] checking monotonicity and no sign-flip */
    prev = 0.0;
    for (int step = -3000; step <= 3000; step++) {
        double x = step * 0.5;
        double v = share(x);
        assert(isfinite(v));
        assert(v >= 0.0 && v <= 1.0);
        assert(v >= prev);
        prev = v;
    }
    printf("PASS: test_math_ex_and_share\n");
}

static void check_filter(const struct bird_focus *f, const double *out)
{
    assert(isfinite(out[0]) && isfinite(out[1]));
    assert(isfinite(f->is.x) && isfinite(f->is.v) && isfinite(f->is.xv) && isfinite(f->off));
    assert(isfinite(f->is.xx) && f->is.xx >= 0.0 && isfinite(f->is.vv) && f->is.vv >= 0.0);
}

static void test_focus_duplicate_timestamps_and_read(void)
{
    struct bird_focus f;
    double out[2] = { 0.0, 0.0 };

    bird_focus_start(&f);
    bird_lens(&f, 5.6, 0.1);
    bird_follow_start(&f);
    assert(bird_in_focus(&f, 1000.0, 0.0, 0) == 0);

    /* 1. The first reading is the order */
    bird_follow(&f, 1000.0, 0.0, 0, 1e12, out);
    check_filter(&f, out);
    assert(out[0] == 0.0 && out[1] == 0.0);

    /* 2. Multiple large-jump readings at identical timestamp ms = 1033.0 */
    for (int i = 0; i < 6; i++) {
        bird_follow(&f, 1033.0, out[0], (5000 + i * 1000) * 256, 1e12, out);
        check_filter(&f, out);
    }
    assert(bird_in_focus(&f, 1033.0, out[0] / 256.0, 0) == 0);

    /* 3. Backward timestamp (ms < f.t) must not produce negative variance or NaN */
    bird_follow(&f, 1020.0, out[0], 5500 * 256, 1e12, out);
    check_filter(&f, out);

    /* 4. A bird that flies away steadily is followed at its speed (3 m/s on the image side).  It is in focus where the lens is with it once its place is known: by readings of four cells (36 um), not by those of a single one (72 um) */
    for (int four = 0; four < 2; four++) {
        bird_follow_start(&f);
        f.spread = four ? 36.0 : 72.0;
        for (int i = 0; i <= 30; i++) {
            bird_follow(&f, 2000.0 + i * 33.0, out[0] + out[1] * 33.0, (1000 + i * 99) * 256, 1e12, out);
            check_filter(&f, out);
        }
        assert(fabs(out[0] / 256.0 - (1000 + 30 * 99)) < 40.0);
        assert(fabs(out[1] / 256.0 - 3.0) < 0.5);
        assert(bird_in_focus(&f, 2990.0, out[0] / 256.0, 0) == four);
    }
    assert(bird_in_focus(&f, 2990.0, out[0] / 256.0 + 100.0, 1) == 0);          /* 13 um for each f-number */
    assert(bird_in_focus(&f, 4000.0, out[0] / 256.0, 1) == 0);          /* too old */

    /* A gap in the readings keeps the order going */
    bird_follow(&f, 3023.0, out[0] + out[1] * 33.0, BIRD_INVALID, 1e12, out);
    check_filter(&f, out);

    /* 5. Exercise bird_read() with synthetic 29x17 phase cells + degenerate box */
    int d[CELLS];
    unsigned char rank[CELLS];
    struct bird_box body = { 0.40, 0.40, 0.60, 0.60 };
    struct bird_box aim = { 0.46, 0.44, 0.54, 0.52 };
    for (int y = 0; y < CELLS_Y; y++) {
        for (int x = 0; x < CELLS_X; x++) {
            int idx = y * CELLS_X + x;
            int on_bird = (x >= 11 && x <= 17 && y >= 6 && y <= 10);
            d[idx] = on_bird ? 1000 * 256 : 4000 * 256;
            rank[idx] = 0;
        }
    }
    bird_focus_start(&f);
    int r1 = bird_read(&f, 1000.0, 1, BIRD_HEAD, &body, &aim, d, rank, 2000 * 256);
    assert(r1 != BIRD_INVALID);
    assert(abs(r1 - 1000 * 256) < 100 * 256);

    /* Degenerate zero-size box must not NaN/crash */
    struct bird_box zero_box = { 0.50, 0.50, 0.50, 0.50 };
    (void)bird_read(&f, 1000.0, 2, BIRD_HEAD, &zero_box, &zero_box, d, rank, 1000 * 256);
    assert(isfinite(f.spread) && isfinite(f.noise));

    /* Without any cell the first reading is that of the camera, and later there is none */
    for (int i = 0; i < CELLS; i++)
        d[i] = BIRD_INVALID;
    bird_focus_start(&f);
    assert(bird_read(&f, 1000.0, 1, BIRD_HEAD, &body, &aim, d, rank, 1234) == 1234);
    bird_follow(&f, 1000.0, 0.0, 1234, 1e12, out);
    assert(bird_read(&f, 1000.0, 1, BIRD_HEAD, &body, &aim, d, rank, 1234) == BIRD_INVALID);

    /* The last picture shows the ground alone where those before had the bird, and the cell in the corner reads nothing: there is no bird, and an end to the search for it */
    struct bird_box corner_box = { 0.0, 0.0, 0.25, 0.25 };
    bird_focus_start(&f);
    for (int k = 0; k < 5; k++) {
        for (int i = 0; i < CELLS; i++)
            d[i] = !i ? BIRD_INVALID : k < 4 && i % CELLS_X < 8 && i / CELLS_X < 5 ? 1000 * 256 : 4000 * 256;
        int r = bird_read(&f, 1000.0 + k * 16.0, 1, BIRD_HEAD, &corner_box, &corner_box, d, rank, 0);
        assert(r == BIRD_INVALID || abs(r - 1000 * 256) < 100 * 256 || k == 4);
        bird_follow(&f, 1000.0 + k * 16.0, 0.0, r, 1e12, out);
    }

    printf("PASS: test_focus_duplicate_timestamps_and_read\n");
}

#ifdef __aarch64__
static void fill_textured_luma(uint8_t *buf, int w, int h, int shift_x, int shift_y)
{
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int sx = x - shift_x;
            int sy = y - shift_y;
            unsigned v = 128u;
            /* Multi-frequency deterministic texture (non-periodic across patch window) */
            int dx = sx - w / 2;
            int dy = sy - h / 2;
            int r2 = dx * dx + dy * dy;
            v = (unsigned)(128 + ((sx * 7 + sy * 13) & 31) - 16);
            if (((sx / 5) ^ (sy / 7)) & 1)
                v += 32;
            if (r2 < 24 * 24)
                v += 60;
            if (dx > -6 && dx < 6 && dy > -14 && dy < 2)
                v = 20;
            if (v > 255)
                v = 255;
            buf[y * w + x] = (uint8_t)v;
        }
    }
}

static void test_motion_patch(void)
{
    struct bird_patch *patch = (struct bird_patch *)calloc(1, sizeof(*patch));
    uint8_t *img0 = (uint8_t *)calloc(BIRD_OWN_W * BIRD_OWN_H, 1);
    uint8_t *img1 = (uint8_t *)calloc(BIRD_OWN_W * BIRD_OWN_H, 1);
    assert(patch && img0 && img1);

    /* 1. bird_patch_cut + bird_patch_find on shifted textured image */
    fill_textured_luma(img0, BIRD_OWN_W, BIRD_OWN_H, 0, 0);
    fill_textured_luma(img1, BIRD_OWN_W, BIRD_OWN_H, 6, -4);
    struct bird_plane p0 = { .y = img0, .w = BIRD_OWN_W, .h = BIRD_OWN_H, .stride = BIRD_OWN_W, .x0 = 0, .y0 = 0, .sx = BIRD_OWN_W, .sy = BIRD_OWN_H };
    struct bird_plane p1 = { .y = img1, .w = BIRD_OWN_W, .h = BIRD_OWN_H, .stride = BIRD_OWN_W, .x0 = 0, .y0 = 0, .sx = BIRD_OWN_W, .sy = BIRD_OWN_H };
    struct bird_point at = { 0.5, 0.5 }, to = { 0.0, 0.0 };

    bird_patch_cut(patch, &p0, at, 0.12);
    double fit = bird_patch_find(patch, &p1, at, (struct bird_point){ 0.0, 0.0 }, &to);
    assert(isfinite(fit) && fit > 0.85);
    assert(isfinite(to.x) && isfinite(to.y));
    double err_x_px = fabs((to.x - at.x) * BIRD_OWN_W - 6.0);
    double err_y_px = fabs((to.y - at.y) * BIRD_OWN_H - (-4.0));
    assert(err_x_px < 2.0 && err_y_px < 2.0);

    /* 2. Edge/corner cuts must not OOB-read or divide-by-zero in taps() */
    struct bird_point corners[4] = { { 0.0, 0.0 }, { 1.0, 0.0 }, { 0.0, 1.0 }, { 1.0, 1.0 } };
    for (int i = 0; i < 4; i++) {
        bird_patch_cut(patch, &p0, corners[i], 0.10);
        double f_corner = bird_patch_find(patch, &p1, corners[i], (struct bird_point){ 0.0, 0.0 }, &to);
        assert(isfinite(f_corner) && isfinite(to.x) && isfinite(to.y));
    }

    free(img1);
    free(img0);
    free(patch);
    printf("PASS: test_motion_patch\n");
}
#else
static void test_motion_patch(void) { printf("SKIP: test_motion_patch (needs an AArch64 host)\n"); }
#endif

static void make_test_net(struct bird_net *net)
{
    memset(net, 0, sizeof(*net));
    net->tag = BIRD_NET_TAG;
    net->version = BIRD_NET_VERSION;
    for (int c = 0; c < 6; c++) {
        net->keep[0][c] = 450;
        net->keep[1][c] = 350;
        net->first[c] = 400;
    }
    /* Finder & examiner log-odds weights (in hundredths) */
    net->finder_says[0] = -250;
    net->finder_says[1] = 300;
    net->finder_says[2] = 80;
    net->finder_says[3] = 20;
    net->examiner_says[0] = -150;
    net->examiner_says[1] = 280;
    net->examiner_says[2] = 150;
    net->examiner_says[3] = 80;
}

static void test_rules_lifecycle(void)
{
    struct bird *s = (struct bird *)calloc(1, sizeof(*s));
    struct bird_net net;
    assert(s);
    make_test_net(&net);

    bird_start(s, &net, BIRD_AUTO, 2);
    s->held = 1;

    struct bird_view win = { 0.0, 0.0, 1.0 };
    int trial_seen = 0;
    int proven_seen = 0;

    for (int k = 0; k < 24; k += 2) {
        struct bird_hit finder_hits[3] = {
            { .cls = 4, .out = 0, .score = 720.0, .b = { 0.35, 0.35, 0.55, 0.65 } },
            { .cls = 1, .out = 0, .score = 860.0, .b = { 0.42, 0.36, 0.50, 0.46 } },
            { .cls = 2, .out = 0, .score = 880.0, .b = { 0.45, 0.39, 0.47, 0.42 } },
        };

        bird_window(s);
        assert(isfinite(s->out[0]) && isfinite(s->out[1]) && isfinite(s->out[2]));

        bird_step(s, win, finder_hits, 3, 1000 + 50 * k);

        /* Exercise bird_trial while nothing is held */
        if (s->obj < 0 && bird_trial(s, k + 1, 30.0)) {
            trial_seen = 1;
            assert(isfinite(s->out[1]) && isfinite(s->out[2]) && isfinite(s->out[3]) && isfinite(s->out[4]));
        }

        if (bird_aim(s)) {
            struct bird_hit exam_hits[3] = {
                { .cls = 4, .out = 0, .score = 920.0, .b = { 0.35, 0.35, 0.55, 0.65 } },
                { .cls = 1, .out = 0, .score = 900.0, .b = { 0.42, 0.36, 0.50, 0.46 } },
                { .cls = 2, .out = 0, .score = 910.0, .b = { 0.45, 0.39, 0.47, 0.42 } },
            };
            bird_answer(s, exam_hits, 3, 1000 + 50 * k);
        }

        /* Between-turn step of the image tracker + between-turn examiner look */
        if (s->obj >= 0) {
            const struct bird_box before = s->pool[s->obj].b;

            bird_goes(s, 1, (struct bird_point){ 0.001, -0.001 });
            assert(fabs(s->pool[s->obj].b.x0 - before.x0 - 0.001) < 1e-9 && fabs(s->pool[s->obj].b.y1 - before.y1 + 0.001) < 1e-9);
        }
        if (bird_between(s)) {
            struct bird_hit exam_hits[3] = {
                { .cls = 4, .out = 0, .score = 920.0, .b = { 0.35, 0.35, 0.55, 0.65 } },
                { .cls = 1, .out = 0, .score = 900.0, .b = { 0.42, 0.36, 0.50, 0.46 } },
                { .cls = 2, .out = 0, .score = 910.0, .b = { 0.45, 0.39, 0.47, 0.42 } },
            };
            bird_answer(s, exam_hits, 3, 1050 + 50 * k);
        }

        if (bird_proven(s))
            proven_seen = 1;
    }

    assert(s->obj >= 0);
    assert(proven_seen == 1);
    assert(bird_proven(s) == 1);
    assert(bird_stays(s) == 1);
    assert(bird_in_area(s, s->pool[s->obj].b) == 1);
    /* The head of all looks is the one that is shown */
    assert(s->part[BIRD_BODY].on && s->part[BIRD_HEAD].on);

    /* A bird that neither network sees any more is let go, also when the examiner never answers */
    struct bird *gone = (struct bird *)malloc(sizeof(*gone));
    assert(gone);
    for (int answers = 0; answers < 2; answers++) {
        int n = 0;

        *gone = *s;
        while (gone->obj >= 0 && n < 90) {
            bird_step(gone, win, 0, 0, 2200 + 100 * n);
            if (bird_aim(gone) && answers)
                bird_answer(gone, 0, 0, 2200 + 100 * n);
            if (bird_between(gone) && answers)
                bird_answer(gone, 0, 0, 2250 + 100 * n);
            n++;
        }
        assert(gone->obj < 0);
    }
    free(gone);

    /* Now test bird_again() resets lock cleanly and bird_trial() can fire on weak candidate */
    bird_again(s);
    assert(s->obj == -1);
    assert(bird_proven(s) == 0);
    for (int k = 0; k < 6; k += 2) {
        struct bird_hit weak_hits[1] = {
            { .cls = 4, .out = 0, .score = 450.0, .b = { 0.20, 0.20, 0.35, 0.40 } },
        };
        bird_step(s, win, weak_hits, 1, 3000 + 50 * k);
        if (s->obj < 0 && bird_trial(s, k + 1, 30.0))
            trial_seen = 1;
    }
    assert(trial_seen == 1);

    free(s);
    printf("PASS: test_rules_lifecycle\n");
}

static void test_anchor_and_fail_closed(void)
{
    assert(sizeof(struct bird_anchor) == 16u);
    assert(BIRD_ANCHOR_VA == UINT64_C(0x0A1171D380));
    assert(BIRD_HEAP_PLANE_OFF == 0u);
    assert(BIRD_HEAP_PLANE_SIZE == (size_t)BIRD_OWN_W * (size_t)BIRD_OWN_H);
    assert((BIRD_HEAP_MEM_OFF & 63u) == 0u);
    assert((BIRD_HEAP_PIC_OFF & 63u) == 0u);
    assert(BIRD_HEAP_PIC_OFF >= BIRD_HEAP_MEM_OFF + sizeof(struct bird_memory));
    assert(BIRD_HEAP_LEAST_BYTES == BIRD_HEAP_PIC_OFF + BIRD_HEAP_PIC_SIZE);
    assert((BIRD_HEAP_STACK_OFF & 15u) == 0u && BIRD_HEAP_STACK_OFF >= BIRD_HEAP_LEAST_BYTES);
    assert((BIRD_HEAP_OLDER_OFF & 63u) == 0u && BIRD_HEAP_OLDER_OFF >= BIRD_HEAP_STACK_OFF + BIRD_HEAP_STACK_SIZE);
    assert(BIRD_HEAP_TOTAL_BYTES == BIRD_HEAP_OLDER_OFF + BIRD_HEAP_PLANE_SIZE);

    /* Uninitialized anchor fails closed cleanly */
    memset(&z8_bird_host_anchor, 0, sizeof(z8_bird_host_anchor));
    assert(bird_mem() == NULL);
    assert(bird_pics(bird_mem()) == NULL);
    assert(bird_runs() == 0);

    /* Publish memory pointer via release semantics */
    memset(&z8_bird_host_memory, 0, sizeof(z8_bird_host_memory));
    memset(&z8_bird_host_pictures, 0, sizeof(z8_bird_host_pictures));
    __atomic_store_n(&z8_bird_host_anchor.mem_ptr, (uint64_t)(uintptr_t)&z8_bird_host_memory, __ATOMIC_RELEASE);
    __atomic_store_n(&z8_bird_host_anchor.magic, BIRD_ANCHOR_MAGIC, __ATOMIC_RELEASE);
    assert(bird_mem() == &z8_bird_host_memory);
    assert(bird_pics(bird_mem()) == &z8_bird_host_pictures);

    /* Seqlock put/get round-trip */
    struct bird_wanted in_w = { .seq = 0, .x = 192, .y = 128, .scale = 512 };
    struct bird_wanted out_w = { 0 };
    bird_put(&z8_bird_host_memory.wanted, &in_w, sizeof(in_w));
    assert(bird_get(&out_w, &z8_bird_host_memory.wanted, sizeof(out_w)) == 1);
    assert(out_w.x == 192 && out_w.y == 128 && out_w.scale == 512 && (out_w.seq & 1u) == 0u);

    printf("PASS: test_anchor_and_fail_closed\n");
}

static void test_single_point_handoff(void)
{
    struct bird_memory *m = &z8_bird_host_memory;
    struct bird_asked request = { .area = Z8_SETDB_AF_AREA_AUTO };
    struct bird_target previous = { .run = 1, .area = Z8_SETDB_AF_AREA_AUTO, .shown = 1 };
    memset(m, 0, sizeof(*m));
    bird_put(&m->target, &previous, sizeof previous);
    z8_bird_host_photo_area = Z8_SETDB_AF_AREA_AUTO;
    assert(!bird_area_current(m, m->target.area));
    bird_put(&m->asked, &request, sizeof request);
    assert(bird_area_current(m, m->target.area));

    /* Hold the worker's last auto-area result across both possible update orders. */
    z8_bird_host_photo_area = Z8_SETDB_AF_AREA_SINGLE;
    assert(!bird_area_current(m, m->target.area));
    z8_bird_host_photo_area = Z8_SETDB_AF_AREA_AUTO;
    request.area = Z8_SETDB_AF_AREA_SINGLE;
    bird_put(&m->asked, &request, sizeof request);
    assert(!bird_area_current(m, m->target.area));
    z8_bird_host_photo_area = Z8_SETDB_AF_AREA_SINGLE;
    assert(!bird_area_current(m, m->target.area));
    assert(!bird_area_current(m, Z8_SETDB_AF_AREA_SINGLE));
    assert(!bird_area_current(m, 0));

    /* The hooks must not acknowledge a torn request or an old area. */
    request.area = Z8_SETDB_AF_AREA_WIDE_S;
    bird_put(&m->asked, &request, sizeof request);
    z8_bird_host_photo_area = Z8_SETDB_AF_AREA_WIDE_S;
    assert(!bird_area_current(m, m->target.area));
    assert(bird_area_current(m, Z8_SETDB_AF_AREA_WIDE_S));
    request.area = Z8_SETDB_AF_AREA_AUTO;
    z8_bird_host_photo_area = Z8_SETDB_AF_AREA_AUTO;
    bird_put(&m->asked, &request, sizeof request);
    m->asked.seq |= 1u;
    assert(!bird_area_current(m, m->target.area));
    bird_put(&m->asked, &request, sizeof request);
    assert(bird_area_current(m, m->target.area));
    puts("PASS: test_single_point_handoff");
}

/* ---- The reading visits only the cells that can lie on a box.  They must be the cells it visited when it
 * walked over all of them, with the same values.  The walks over all cells are kept here as the reference. ---- */

static uint32_t g_rs = 20261227u;

static double u01(void)
{
    g_rs = g_rs * 1664525u + 1013904223u;
    return (double)((g_rs >> 8) & 0xffffu) / 65536.0;
}

static double col_edge(void) { return (double)(LEFT + CELL_W * (int)(u01() * (CELLS_X + 1)) - CELL_W); }
static double row_edge(void) { return (double)(ABOVE + CELL_H * (int)(u01() * (CELLS_Y + 1)) - CELL_H); }

/* A box on the sensor, in px: at large, and at times with a side on the edge of a cell or a hair off it, shut,
 * inverted, far off, or not a number. */
static struct bird_box odd_box(void)
{
    struct bird_box b = { u01() * 8256.0, u01() * 5504.0, u01() * 8256.0, u01() * 5504.0 };
    double e;

    switch ((int)(u01() * 14.0)) {
    case 0: b.x0 = col_edge() + (u01() - .5) * 1e-6; break;
    case 1: b.x1 = col_edge() + (u01() - .5) * 1e-6; break;
    case 2: b.y0 = row_edge() + (u01() - .5) * 1e-6; break;
    case 3: b.y1 = row_edge() + (u01() - .5) * 1e-6; break;
    case 4: b = (struct bird_box){ col_edge(), row_edge(), col_edge(), row_edge() }; break;
    case 5: b.x1 = b.x0 + (u01() < .5 ? 0.0 : 1e-9); break;
    case 6: b = (struct bird_box){ b.x1, b.y1, b.x0, b.y0 }; break;
    case 7: b.x0 -= 1e7; break;
    case 8: b.x1 = NAN; break;
    case 9: b.y0 = -INFINITY; break;
    case 10: e = col_edge(); b.x0 = e - 128.0; b.x1 = e + 128.0; break;
    case 11: e = col_edge(); b.x0 = u01() < .5 ? nextafter(e, -INFINITY) : nextafter(nextafter(e, -INFINITY), -INFINITY); break;   /* a step or two of the last bit below */
    case 12: e = row_edge(); b.y0 = u01() < .5 ? nextafter(e, -INFINITY) : nextafter(nextafter(e, -INFINITY), -INFINITY); break;
    case 13: e = col_edge(); b.x1 = nextafter(e, INFINITY); b.y1 = nextafter(row_edge(), INFINITY); break;
    default: break;
    }
    return b;
}

/* A reading at random: pictures in the pool, each with cells that say something or not, and boxes of every kind. */
static void random_reading(struct bird_focus *f)
{
    memset(f, 0, sizeof *f);
    f->k = 1 + (int)(u01() * (2 * POOLED));
    f->maps = 1 + (int)(u01() * (double)imin(f->k, POOLED));
    f->started = u01() < .5;
    f->apart = u01() * 200.0;
    f->is.v = (u01() - .5) * 4000.0;
    f->size = 100.0 + u01() * 3000.0;
    f->steep = .01 + u01() * 5.0;
    f->noise = 1.0 + u01() * 100.0;
    for (int a = 0; a < POOLED; a++) {
        struct bird_map *m = &f->map[a];

        for (int i = 0; i < CELLS; i++) {
            m->d[i] = (int)(u01() * 5.0) == 0 ? BIRD_INVALID : ((int)(u01() * 6000.0) - 2000) * 256;
            m->rank[i] = (unsigned char)(u01() * 4.0);
        }
        m->b = odd_box();
        m->aim = odd_box();
        m->move = (u01() - .5) * 300.0;
    }
    f->last = &f->map[(f->k - 1 + POOLED) % POOLED];
}

/* The walks over all cells, as they were before the ranges were clipped. */
static int all_pairs(const struct bird_map *now, const struct bird_map *with, int up, double ring, struct bird_cell *v)
{
    int n = 0;

    for (int i = up; i < CELLS; i++)
        if (has_read(now, i) && has_read(with, i - up) && touches(i, now->b, ring) && touches(i - up, now->b, ring))
            v[n++].d = (now->d[i] - with->d[i - up]) / 256.;
    return n;
}

static int all_weighed(struct bird_focus *f, struct bird_cell *v)
{
    int n = 0;

    for (int age = 0; age < f->maps; age++) {
        struct bird_map *m = past(f, age);

        m->move += age && f->started ? f->apart / 1000 * f->is.v : 0;
        for (int i = 0; i < CELLS; i++)
            if (counts(m, i)) {
                double in = covered(m, i), out = touches(i, m->b, 0) ? 0 : 1;

                if (in > 0 || out > 0) {
                    v[n].d = m->d[i] / 256. + m->move;
                    v[n].in = in * SHARE(age);
                    v[n++].out = out * SHARE(age);
                }
            }
    }
    return n;
}

static void all_pieces(const struct bird_focus *f, double about, struct bird_cell *c, unsigned char *open)
{
    const double deep = f->steep * f->size, same = KEEP * KEEP * f->noise * f->noise;

    for (int i = 0; i < CELLS; i++) {
        c[i] = (struct bird_cell){ 0, 0, 0 };
        for (int age = 0; age < f->maps; age++) {
            const struct bird_map *m = past((struct bird_focus *)f, age);

            if (counts(m, i)) {
                const double t = SHARE(age), e = m->d[i] / 256. + m->move - c[i].d;

                if (c[i].in > 0 && e * e > 2 * same)
                    continue;
                c[i].in += t;
                c[i].d += t / c[i].in * e;
                c[i].out += touches(i, m->b, .5) ? 0 : t;
            }
        }
        double u = c[i].d - about, v = root(same / max2(c[i].in, 1e-9));

        open[i] = u >= -NECK_NEAR * deep - v && u <= NECK_FAR * deep + v && c[i].in > 0;
    }
}

/* The range of a box holds every cell that touches it, for boxes of every kind. */
static void test_focus_cell_span(void)
{
    static const double rings[] = { 0.0, .5, RING, 2.0 * RING };
    long with_cells = 0, without = 0;

    for (int t = 0; t < 40000; t++) {
        struct bird_box b = odd_box();

        for (size_t r = 0; r < sizeof rings / sizeof rings[0]; r++) {
            int x0, x1, y0, y1, any = 0;

            cell_span(b, rings[r], &x0, &x1, &y0, &y1);
            assert(x0 >= 0 && x0 <= CELLS_X && x1 >= -1 && x1 < CELLS_X && y0 >= 0 && y0 <= CELLS_Y && y1 >= -1 && y1 < CELLS_Y);
            for (int i = 0; i < CELLS; i++)
                if (touches(i, b, rings[r])) {
                    int cx = i % CELLS_X, cy = i / CELLS_X;

                    any = 1;
                    if (!(x0 <= cx && cx <= x1 && y0 <= cy && cy <= y1)) {
                        fprintf(stderr, "cell %d (%d, %d) touches box {%g, %g, %g, %g} with ring %g but is outside %d..%d x %d..%d\n",
                                i, cx, cy, b.x0, b.y0, b.x1, b.y1, rings[r], x0, x1, y0, y1);
                        abort();
                    }
                }
            with_cells += any;
            without += !any;
        }
    }
    assert(with_cells > 1000 && without > 1000);          /* both kinds of scene came up, and many of each */
    printf("PASS: test_focus_cell_span (%ld ranges with cells, %ld without)\n", with_cells, without);
}

/* The walks over a range of cells take the same cells, in the same order and with the same values, as the walks over all of them. */
static void test_focus_clipped_walks(void)
{
    struct bird_focus f, g;
    static struct bird_cell got[POOLED * CELLS + 1], want[POOLED * CELLS + 1], ref[CELLS];
    unsigned char open[CELLS];
    long counted = 0, opened = 0;

    for (int t = 0; t < 4000; t++) {
        random_reading(&f);

        /* 1. the pairs of the scatter: with the picture before, and with the row above when there is none */
        for (int kind = 0; kind < 2; kind++) {
            const struct bird_map *now = f.last, *with = kind ? &f.map[(f.k * 7) % POOLED] : now;
            int up = kind ? 0 : CELLS_X;

            for (int ring = 0; ring < 2; ring++) {
                int n = pairs(now, with, up, ring * RING, got), m = all_pairs(now, with, up, ring * RING, want);

                assert(n == m);
                for (int k = 0; k < n; k++)
                    assert(memcmp(&got[k].d, &want[k].d, sizeof got[k].d) == 0);
                counted += n;
            }
        }

        /* 2. the cells weighed for a reading: they move with the bird, so each side has a copy of its own */
        g = f;
        int n = weigh_cells(&g), m = all_weighed(&f, want);

        assert(n == m);
        for (int k = 0; k < n; k++)
            assert(memcmp(&g.cell[k], &want[k], sizeof want[k]) == 0);
        counted += n;

        /* 3. the cells of the shape: what each cell weighs, and which are open to the bird */
        double about = 500.0 + u01() * 3000.0;          /* um, as the distances of the cells are */

        all_pieces(&f, about, ref, open);
        g = f;
        (void)pieces(&g, about, 50.0 + u01() * 500.0);
        assert(memcmp(g.cell, ref, CELLS * sizeof ref[0]) == 0);
        for (int i = 0; i < CELLS; i++) {
            opened += open[i] != 0;
            assert((g.piece[i] == OTHER) == !open[i]);
        }
    }
    assert(counted > 100000 && opened > 1000);          /* cells came out open, so the marks were compared too */
    printf("PASS: test_focus_clipped_walks (%ld cells taken, %ld of them open, over 4000 readings)\n", counted, opened);
}
int main(void)
{
    test_math_ex_and_share();
    test_focus_duplicate_timestamps_and_read();
    test_focus_cell_span();
    test_focus_clipped_walks();
    test_motion_patch();
    test_rules_lifecycle();
    test_anchor_and_fail_closed();
    test_single_point_handoff();
    printf("ALL BIRD-AF HOST TESTS PASSED\n");
    return 0;
}
