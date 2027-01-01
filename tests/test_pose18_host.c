/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include "z8_pose18_anchor.c"

static void enable(uint8_t value) {
    z8_pose18_apply(&value);
}

static int apply(int slot, uint32_t frame, int *conf) {
    int16_t x, y, w, h;
    return z8_pose18_b1_apply_head(7, 1, 0, &slot, 384, 256, frame, 0,
                                    192, 120, 56, 72, &x, &y, &w, &h, conf);
}

static int complete(void *user, int32_t x, int32_t y, int32_t w, int32_t h,
                    const int16_t **out, uint32_t *scale, uint32_t *crop, uint32_t *core) {
    static const int16_t blank[Z8_POSE18_CHANNELS * Z8_POSE18_GRID_N] = {0};
    assert(w * 2 == h * 3);
    assert(x >= 0 && x + w <= 384 && y >= 0 && y + h <= 256);
    *out = user ? (const int16_t *)user : blank;
    *scale = Z8_POSE18_SCALE_Q24;
    *crop = 2000;
    *core = 18000;
    return 1;
}

static int step(uint32_t frame, uint32_t eye) {
    z8_pose18_subj_t s = {.gid=7, .has_body=1, .has_eye=eye, .body_cx=192,
                        .body_cy=120, .body_w=56, .body_h=72};
    return z8_pose18_people_step(&s, 1, 7, frame, 18000, 0, 1, 0,
                                 complete, NULL, NULL, NULL, NULL, NULL);
}

static void publish(void) {
    p18_mbox_publish(8, 7, 192*64, 88*64, 22*64, 24*64, 850, 0);
}

/* One synthetic back-turned person. All five points fall in the search
 * window around the centre, so their displacement and offset channels are 0. */
static void measured_anchor(void) {
    enum { n = Z8_POSE18_GRID_N, w = Z8_POSE18_GRID_W, cell = 14 * w + 24 };
    static int16_t z[Z8_POSE18_CHANNELS * n];
    const int points[][3] = {{17,24,10}, {5,21,11}, {6,27,11}, {11,22,18}, {12,26,18}};
    for (int i = 0; i < Z8_POSE18_CHANNELS * n; ++i) z[i] = -12000;
    z[108*n + cell] = 8000;
    z[109*n + cell] = z[110*n + cell] = 0;
    z[111*n + cell] = 2800;
    z[112*n + cell] = 4200;
    for (size_t i = 0; i < sizeof(points) / sizeof(points[0]); ++i) {
        int j = points[i][0], k = points[i][2] * w + points[i][1];
        z[j*n + k] = z[(18 + j)*n + cell] = 6500;
        z[(36 + 2*j)*n + cell] = z[(37 + 2*j)*n + cell] = 0;
        z[(72 + 2*j)*n + k] = z[(73 + 2*j)*n + k] = 0;
    }
    z8_pose18_subj_t s = {.gid=7, .has_body=1, .is_vip=1, .body_cx=192,
                         .body_cy=120, .body_w=56, .body_h=72};
    for (uint32_t frame = 110; frame < 112; ++frame)
        assert(z8_pose18_people_step(&s, 1, 7, frame, 18000, 0, 1, 0, complete, z, NULL, NULL, NULL, NULL));
    int16_t x, y, width, height;
    int32_t conf, slot = 5;
    assert(!z8_pose18_b1_apply_head(7, 1, 1, &slot, 384, 256, 111, 0, 192, 120, 56, 72,
                                    &x, &y, &width, &height, &conf));
    assert(!z8_pose18_b1_apply_head(8, 1, 0, &slot, 384, 256, 111, 0, 192, 120, 56, 72,
                                    &x, &y, &width, &height, &conf));
    assert(z8_pose18_b1_apply_head(7, 1, 0, &slot, 384, 256, 111, 0, 192, 120, 56, 72,
                                   &x, &y, &width, &height, &conf));
    assert(slot == 1 && y < 120 && width >= 14 && height >= 14 && conf >= 200);
    int16_t measured_x = x;
    s.body_cx += 10;
    assert(!z8_pose18_people_step(&s, 1, 7, 112, 18000, 1, 2, 0, complete, z, NULL, NULL, NULL, NULL));
    assert(z8_pose18_b1_apply_head(7, 1, 0, &slot, 384, 256, 112, 0, 202, 120, 56, 72,
                                   &x, &y, &width, &height, &conf));
    assert(x == measured_x + 10 && !apply(1, 114, &conf));
    enable(0);
    enable(1);
    assert(!z8_pose18_people_step(&s, 1, 7, 113, 18000, 1, 2, 0, complete, z, NULL, NULL, NULL, NULL));
    assert(!apply(1, 113, &conf));
}

static void *people(void *unused) {
    (void)unused;
    for (int i = 0; i < 5000; ++i) {
        (void)step(8, (i % 32) != 0);
        publish();
    }
    return NULL;
}

static void *menu(void *unused) {
    (void)unused;
    char status[Z8_FEATURE_TEXT];
    for (int i = 0; i < 5000; ++i) {
        enable(0);
        z8_pose18_show_status(NULL, status);
        enable(1);
    }
    return NULL;
}

static void *autofocus(void *unused) {
    (void)unused;
    for (int i = 0; i < 40000; ++i) {
        int conf = -1;
        if (apply(1, 8, &conf)) assert(conf == 850);
    }
    return NULL;
}

int main(void) {
    z8_pose18_on_start();
    enable(1);
    measured_anchor();
    assert(step(8, 0) == 1);
    publish();
    int conf = -1;
    assert(apply(1, 8, &conf) && conf == 850);
    for (int slot = 0; slot <= 5; ++slot)
        assert(apply(slot, 8, &conf) == (slot == 1 || slot == 5));
    assert(!apply(1, 14, &conf));
    p18_mbox_publish(8, 7, 192*64, 88*64, 22*64, 24*64, 850, 1);
    assert(apply(1, 10, &conf));
    assert(!apply(1, 11, &conf));
    assert(!step(8, 1));
    assert(!apply(1, 8, &conf));
    pthread_t p, m, a;
    assert(!pthread_create(&p, NULL, people, NULL));
    assert(!pthread_create(&m, NULL, menu, NULL));
    assert(!pthread_create(&a, NULL, autofocus, NULL));
    assert(!pthread_join(a, NULL));
    assert(!pthread_join(m, NULL));
    assert(!pthread_join(p, NULL));
    enable(0);
    assert(!apply(1, 8, &conf));
    /* Simulate a result from a worker that started before an Off / On cycle. */
    enable(1);
    publish();
    assert(!apply(1, 8, &conf));
    assert(step(9, 0));
    publish();
    assert(apply(1, 9, &conf));
    z8_pose18_on_shutdown();
    assert(!apply(1, 9, &conf));
    z8_pose18_on_start();
    assert(!apply(1, 9, &conf));
    assert(step(10, 0));
    publish();
    assert(apply(1, 10, &conf));
    puts("Pose18 worker, settings, AF and stale result checks passed");
    return 0;
}
