/* SPDX-License-Identifier: GPL-3.0-only */

#include "bird_camera.h"
#include "bird_link.h"
#include "z8_faceprio_abi.h"
#include "z8_people_link.h"

enum { FRAME_OF = 0x28, FRAME_W = 0x36, FRAME_H = 0x38, ASKED_W = 0x32, ASKED_H = 0x34, HITS_AT = 0x48, SLOT = 0x148, NUMBER = 0x140, HIT = 0x20, AF_ON = 0xFC, RESULT = 0x2D0, WINDOW = 0x2F0, OF_HITS = 0x310, SCORE = 990 };
static const struct { uint8_t slot, name, cls; } NAMES[6] = { { 7, 6, 0 }, { 6, 7, 1 }, { 11, 8, 2 }, { 10, 9, 3 }, { 7, 10, 4 }, { 14, 11, 5 } };
static const uint8_t OF_PART[BIRD_PARTS] = { 0, 1, 3, 2 };

static inline int least(int a, int b) { return b < a ? b : a; }
static inline int most(int a, int b) { return b > a ? b : a; }

static struct bird_frame frame_of(uintptr_t in)
{
    const uintptr_t of = (uintptr_t)wide(in + FRAME_OF);

    return in_dram(of) ? (struct bird_frame){ half(of + FRAME_W), half(of + FRAME_H) } : (struct bird_frame){ 0, 0 };
}

static void take(struct bird_memory *m, uintptr_t in, uintptr_t hits, struct bird_frame frame)
{
    const uint32_t result = (uint32_t)word(in + RESULT);
    struct bird_looks l;

    if (result && result == m->looks.result)
        return;
    l.result = result;
    l.picture = z8_l0_tap_seq_of(result);
    l.number = m->looks.number + 1u;
    l.held = byte(in + AF_ON) != 0;
    l.frame = frame;
    l.x = wide(in + WINDOW) + 1024 * bird_left(frame);
    l.y = wide(in + WINDOW + 8) + 1024 * bird_top(frame);
    l.scale = wide(in + WINDOW + 16);
    l.n = 0;
    for (int i = 0; i < 6; i++) {
        uintptr_t s = hits + NAMES[i].slot * SLOT;
        int n = word(s + NUMBER);

        for (uintptr_t q = s; n-- > 0 && q < s + NUMBER && l.n < BIRD_HITS; q += HIT)
            if (word(q + 0x1C) == NAMES[i].name)
                l.hit[l.n++] = (struct bird_look_hit){ NAMES[i].cls, word(q + 0x14), word(q) + bird_left(frame), word(q + 4) + bird_top(frame), word(q + 8), word(q + 12) };
    }
    if (l.scale > 0 && l.scale <= 1024)
        bird_put(&m->looks, &l, sizeof l);
}

static void hand_on(uintptr_t hits, const struct bird_target *t)
{
    for (int i = 0; i < 6; i++)
        put_word(hits + NAMES[i].slot * SLOT + NUMBER, 0);
    for (int i = 0; i < BIRD_PARTS && t->shown; i++) {
        uintptr_t s = hits + NAMES[OF_PART[i]].slot * SLOT;
        const struct bird_side x = bird_fits(t->part[i].x - bird_left(t->frame), t->part[i].w, t->frame.w), y = bird_fits(t->part[i].y - bird_top(t->frame), t->part[i].h, t->frame.h);
        const int32_t v[8] = { x.at, y.at, x.wide, y.wide, -1, SCORE, NAMES[OF_PART[i]].slot, NAMES[OF_PART[i]].name };

        if (!t->part[i].on)
            continue;
        for (int j = 0; j < 8; j++)
            ((volatile int32_t *)s)[j] = v[j];
        put_word(s + NUMBER, 1);
    }
}

uint64_t z8_bird_hits(uintptr_t in, uintptr_t b, OTHERS)
{
    struct bird_memory *m = bird_mem();

    if (bird_runs(m))
        z8_people_forget();
    else
        z8_people_hits(in);
    if (m) {
        uintptr_t hits = (uintptr_t)wide(in + HITS_AT);
        const struct bird_frame frame = frame_of(in);
        struct bird_target t;

        if (bird_runs(m) && in_dram(hits) && bird_frame_fits(frame)) {
            if ((uintptr_t)wide(in + OF_HITS) == hits)
                take(m, in, hits, frame);
            if (bird_get(&t, &m->target, sizeof t) && bird_same_frame(t.frame, frame) && bird_of_now(m, &t))
                hand_on(hits, &t);
        }
    }
    return STOCK(CAMERA_TAKES_HITS, in, b, c, d, e, f, g, h);
}

static int side(int at, int64_t scale, int n, int size, int of, int *step, int *fills)
{
    int64_t end = at + (scale * n / 1024) / 2, begin, last;
    int from;

    end = end >= size ? size - 1 : end;
    begin = end - scale * n / 1024 + 1;
    from = (int)((begin < 0 ? 0 : begin) * of / 2 / size) * 2;
    *step = most((int)(scale * 256 * of / size / 1024), 256);
    last = (int64_t)*step * (n - 1) / 256;
    if (from + last + 1 >= of)
        from = most((int)(of - 2 - last) & ~1, 0);
    *fills = from + last + 1 < of ? n : (int)(((of - 1 - from) * 256 - 256) / *step + 1) & ~1;
    return from;
}

uint64_t z8_bird_window(uintptr_t in, uintptr_t out, OTHERS)
{
    uint64_t r = STOCK(CAMERA_WINDOW, in, out, c, d, e, f, g, h);
    struct bird_memory *m = bird_mem();
    const struct bird_frame frame = { half(in + ASKED_W), half(in + ASKED_H) };
    int of_w, of_h, step[2], n[2], x, y;
    struct bird_asked a;
    struct bird_wanted q;
    struct bird_target t;
    volatile int64_t *map;
    int64_t scale;

    if (!m || !z8_bird_af_on() || word(in + 8) != (int)BIRD_SUBJECT || !bird_frame_fits(frame))
        return r;
    a = (struct bird_asked){ .area = word(in), .x = half(in + 0x14) + bird_left(frame), .y = half(in + 0x16) + bird_top(frame), .w = half(in + 0x10), .h = half(in + 0x12), .frame = frame };
    bird_put(&m->asked, &a, sizeof a);
    of_w = half(WINDOW_FIELD_W);
    of_h = half(WINDOW_FIELD_H);
    map = (volatile int64_t *)(uintptr_t)wide(out + 0x18);
    if (!r || !map || of_w <= 0 || of_h <= 0 || !bird_runs(m) || !bird_get(&t, &m->target, sizeof t) || !bird_of_now(m, &t) || !bird_get(&q, &m->wanted, sizeof q))
        return r;
    scale = least(most(q.scale, most((1024 * frame.w + of_w - 1) / of_w, (1024 * frame.h + of_h - 1) / of_h)), 1024);
    x = side(bird_inside(q.x - bird_left(frame), frame.w), scale, frame.w, frame.w, of_w, step, n);
    y = side(bird_inside(q.y - bird_top(frame), frame.h), scale, frame.h, frame.h, of_h, step + 1, n + 1);
    put_half(out, x);
    put_half(out + 2, y);
    put_half(out + 8, step[0]);
    put_half(out + 10, step[1]);
    put_half(out + 12, n[0]);
    put_half(out + 14, n[1]);
    map[0] = (int64_t)x * frame.w * 1024 / of_w;
    map[1] = (int64_t)y * frame.h * 1024 / of_h;
    map[2] = scale;
    return r;
}
