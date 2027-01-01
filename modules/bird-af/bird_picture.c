/* SPDX-License-Identifier: GPL-3.0-only */

#include "bird_camera.h"
#include "bird_picture.h"
#include "rules/bird_vector.h"
#include "z8_faceprio_abi.h"

#define TAP (&((const volatile z8_faceprio_state_t *)(uintptr_t)Z8_FACEPRIO_STATE_VA)->l0_tap)
enum { SAME_SIZE = 2, WAIT_MS = 2, READS = 64, STEPS = 16, LINE = 64, STRIP = 48 };
enum { TINT_BITS = 5, TINT = 2 << TINT_BITS };
enum { BLOCK_BYTES = 0x1C2000, NODE_BYTES = 0x18 };

struct pick { uint8_t of[STEPS]; int32_t at; };

static int size_of(int n, int size) { return n - size <= SAME_SIZE && size - n <= SAME_SIZE ? size : n; }

struct bird_field bird_field_of(int w, int h, struct bird_frame frame)
{
    const int by_width = w * frame.h <= h * frame.w, of = by_width ? w : h, by = by_width ? frame.w : frame.h;
    const int all_w = size_of(FIELD_W * of / by, w), all_h = size_of(FIELD_H * of / by, h);

    return (struct bird_field){ all_w, all_h, (all_w - w) / 2, (all_h - h) / 2 };
}

/* Host tests use only bird_field_of. No hardware entry exists in that build. */
#ifndef Z8_BIRD_AF_HOST_TEST
int bird_tap(struct bird_tap *t, struct bird_frame frame)
{
    const uint32_t seq = __atomic_load_n(&TAP->seq, __ATOMIC_ACQUIRE);

    *t = (struct bird_tap){ seq, TAP->completed_ms, TAP->y_raw, TAP->uv_raw, TAP->width, TAP->height, TAP->y_stride, TAP->uv_stride, { 0, 0, 0, 0 } };
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (!seq || seq & 1u || TAP->seq != seq || !t->y || !t->uv || t->w < FIELD_W || t->h < FIELD_H || t->y_row < t->w || t->uv_row < t->w)
        return 0;
    t->field = bird_field_of(t->w, t->h, frame);
    return 1;
}

static int in_pool(uintptr_t at, uint64_t bytes) { return !(at & 7u) && at >= DRAM && at + bytes <= DRAM + 0x40000000u; }

static int still_held(uint64_t y)
{
    if (y & 63u || !in_pool(y, BLOCK_BYTES) || word(PICTURES_POOL) || wide(PICTURES_POOL + 0x10) != PICTURES_KIND)
        return 0;
    for (uintptr_t q = PICTURES_POOL + 0x20; q <= PICTURES_POOL + 0x60; q += 0x40) {
        const uint32_t count = (uint32_t)word(q + 0x10), room = (uint32_t)word(q + 0x14);
        const uintptr_t nodes = (uintptr_t)wide(q + 0x18);
        uintptr_t node = (uintptr_t)wide(q);

        if (count > room || !in_pool(nodes, (uint64_t)room * NODE_BYTES))
            return 0;
        for (uint32_t i = 0; i < count; i++, node = (uintptr_t)wide(node + 8)) {
            uintptr_t record, owner;

            if (node < nodes || node >= nodes + (uint64_t)room * NODE_BYTES || (node - nodes) % NODE_BYTES)
                return 0;
            record = (uintptr_t)wide(node + 0x10);
            owner = in_pool(record, 0x28) ? (uintptr_t)wide(record + 8) : 0;
            if (!in_pool(owner, 0x10))
                return 0;
            if ((uint64_t)wide(owner) == y)
                return (uint64_t)wide(record + 0x20) == y && (uint32_t)word(owner + 8) >= BLOCK_BYTES;
        }
    }
    return 0;
}

static int hold(const struct bird_tap *t)
{
    set_priority(LOCK_PRIORITY);
    if ((int32_t)STOCK(TRY_LOCK, PICTURES_LOCK, WAIT_MS) == 1) {
        if (TAP->seq == t->seq && still_held(t->y))
            return 1;
        (void)STOCK(LET_GO, PICTURES_LOCK);
    }
    set_priority(0);
    return 0;
}

static int release(const struct bird_tap *t)
{
    const int same = TAP->seq == t->seq;

    (void)STOCK(LET_GO, PICTURES_LOCK);
    set_priority(0);
    return same;
}

static const uint8_t *line(uint64_t plane, int row, int bytes, int from, int n)
{
    const uint8_t *in = (const uint8_t *)(uintptr_t)(plane + CACHED_WINDOW) + (long)row * bytes;

    const uintptr_t end = (uintptr_t)(in + from + n);
    uintptr_t at = (uintptr_t)(in + from) & ~(uintptr_t)(LINE - 1);

    for (; at + 3 * LINE < end; at += 4 * LINE)
        __asm__ volatile("dc ivac, %0\n\tdc ivac, %1\n\tdc ivac, %2\n\tdc ivac, %3" :: "r"(at), "r"(at + LINE), "r"(at + 2 * LINE), "r"(at + 3 * LINE));
    for (; at < end; at += LINE)
        __asm__ volatile("dc ivac, %0" :: "r"(at));
    return in;
}

static int up_to(int v, int low, int high) { return v < low ? low : v > high ? high : v; }

static uint16x8_t places(int from, uint32_t begin, uint32_t step)
{
    static const uint32_t four[4] = { 0, 1, 2, 3 };
    const uint32x4_t a = vmlaq_n_u32(vdupq_n_u32(begin), u32x4(four), step), b = vaddq_u32(a, vdupq_n_u32(4 * step));

    return vaddq_u16(vshrn_high_n_u32(vshrn_n_u32(a, 16), b, 16), vdupq_n_u16((uint16_t)from));
}

static uint16x8_t in_row(uint16x8_t x, int row) { return vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(vreinterpretq_s16_u16(x), vdupq_n_s16(0)), vdupq_n_s16((int16_t)(row - 1)))); }

static void picks(struct pick *q, int from, uint32_t step, int first, int last, int row, int pairs)
{
    for (int b = first; b < last; b++, q++) {
        const uint32_t begin = (uint32_t)(b * STEPS) * step;
        uint16x8_t x = in_row(places(from, begin, pairs ? 2 * step : step), row), y;

        if (pairs) {
            x = vbicq_u16(x, vdupq_n_u16(1));
            y = vaddq_u16(x, vdupq_n_u16(1));
        } else
            y = in_row(places(from, begin + STEPS / 2 * step, step), row);
        q->at = up_to(vgetq_lane_u16(x, 0), 0, row - READS);
        u8x16_to(q->of, vsubq_u8(vuzp1q_u8(vreinterpretq_u8_u16(x), vreinterpretq_u8_u16(y)), vdupq_n_u8((uint8_t)q->at)));
    }
}

static inline uint8x16_t picked(const uint8_t *in, const struct pick *q) { return vqtbl4q_u8(vld1q_u8_x4(in + q->at), u8x16(q->of)); }

static int own_row(const struct bird_tap *t, int y) { return up_to(y * t->field.h / BIRD_OWN_H - t->field.top, 0, t->h - 1); }

int bird_copy(const struct bird_tap *t, const struct bird_area *a, uint8_t *plane)
{
    const int first = a->x0 / STEPS, last = (a->x1 + STEPS - 1) / STEPS;
    const uint32_t step = ((uint32_t)t->field.w << 16) / BIRD_OWN_W;
    const int from = up_to((int)((uint32_t)(first * STEPS) * step >> 16) - t->field.left, 0, t->w - 1), end = up_to((int)((uint32_t)(last * STEPS) * step >> 16) - t->field.left, from + 1, t->w);
    struct pick x[BIRD_OWN_W / STEPS];

    picks(x, -t->field.left, step, first, last, t->w, 0);
    if (!hold(t))
        return 0;
    for (int y = a->y0; y < a->y1; y += a->every)
        (void)line(t->y, own_row(t, y), t->y_row, from, end - from);
    __asm__ volatile("dsb sy" ::: "memory");
    for (int y = a->y0; y < a->y1; y += a->every) {
        const uint8_t *in = (const uint8_t *)(uintptr_t)(t->y + CACHED_WINDOW) + (long)own_row(t, y) * t->y_row;
        uint8_t *out = plane + (long)y * BIRD_OWN_W + first * STEPS;

        for (const struct pick *q = x; q < x + last - first; q++, out += STEPS)
            u8x16_to(out, picked(in, q));
    }
    return release(t);
}

struct colour { uint8x16_t more, less; };

static inline struct colour shift_of(int16x8_t by)
{
    const uint8x16_t both = vqmovun_high_s16(vqmovun_s16(by), vnegq_s16(by));

    return (struct colour){ vzip1q_u8(both, both), vzip2q_u8(both, both) };
}

static inline void put(int16_t **out, uint8x16_t y, struct colour c)
{
    const uint8x16_t v = vqsubq_u8(vqaddq_u8(y, c.more), c.less);
    const int16x8x2_t wide = { { vreinterpretq_s16_u16(vshll_n_u8(vget_low_u8(v), 7)), vreinterpretq_s16_u16(vshll_high_n_u8(v, 7)) } };

    vst1q_s16_x2(*out, wide);
    *out += STEPS;
}

static inline uint8x16_t picked_by(const uint8_t *in, const struct pick *q, uint8x16_t of) { return vqtbl4q_u8(vld1q_u8_x4(in + q->at), of); }

static void two_rows(const uint8_t *const y[2], const uint8_t *uv, const struct pick *of_y, const struct pick *of_uv, int w, long plane, int16_t *out)
{
    int16_t *a = out, *b = out + plane, *c = b + plane, *d = out + w, *e = d + plane, *f = e + plane;

    __asm__("" : "+r"(b), "+r"(c), "+r"(d), "+r"(e), "+r"(f));
    for (const struct pick *end = of_y + w / STEPS; of_y < end; of_y++, of_uv++) {
        const uint8x16_t of = u8x16(of_y->of), first = picked_by(y[0], of_y, of), second = picked_by(y[1], of_y, of);
        const int8x16_t q = vreinterpretq_s8_u8(veorq_u8(picked(uv, of_uv), vdupq_n_u8(128)));
        const int16x8_t u = vmovl_s8(vget_low_s8(q)), v = vmovl_high_s8(q);
        const struct colour blue = shift_of(vrsraq_n_s16(u, vmulq_n_s16(u, 198), 8));
        const struct colour green = shift_of(vnegq_s16(vrsraq_n_s16(v, vmlsq_n_s16(vmulq_n_s16(u, 88), v, 73), 8)));
        const struct colour red = shift_of(vrsraq_n_s16(v, vmulq_n_s16(v, 103), 8));

        put(&a, first, blue);
        put(&b, first, green);
        put(&c, first, red);
        put(&d, second, blue);
        put(&e, second, green);
        put(&f, second, red);
    }
}

static void pairs_of(const struct bird_tap *t, const struct bird_crop *c, uint16_t *to)
{
    const int from = up_to(c->from.x, 0, t->w - 2), wide = up_to(CROP * c->pitch, 2, t->w - from);
    int at[BIRD_PAIRS];

    for (int i = 0; i < BIRD_PAIRS; i++)
        at[i] = up_to(c->from.x + (2 * i + 1) * c->pitch, 0, t->w - 2) / 2;
    for (int pass = 0; pass < 2; pass++) {
        for (int j = 0; j < BIRD_PAIRS; j++) {
            const int row = up_to(c->from.y + (2 * j + 1) * c->pitch, 0, t->h - 2) / 2;
            const uint16_t *const in = (const uint16_t *)(uintptr_t)(t->uv + CACHED_WINDOW + (uint64_t)row * t->uv_row);

            if (!pass)
                (void)line(t->uv, row, t->uv_row, from & ~1, wide);
            else
                for (int i = 0; i < BIRD_PAIRS; i++)
                    *to++ = in[at[i]];
        }
        __asm__ volatile("dsb sy" ::: "memory");
    }
}

static void tinted(const struct bird_colour *q, uint8_t *grey)
{
    const uint8x8_t blue = vdup_n_u8((uint8_t)q->u0), red = vdup_n_u8((uint8_t)q->v0);
    const uint16_t *in = q->pair;

    for (int j = 0; j < BIRD_PAIRS; j++, grey += CROP)
        for (int i = 0; i < CROP / STEPS; i++, in += STEPS / 2, grey += STEPS) {
            const uint8x8x2_t uv = vld2_u8((const uint8_t *)in);
            const int16x8_t u = vreinterpretq_s16_u16(vsubl_u8(uv.val[0], blue)), v = vreinterpretq_s16_u16(vsubl_u8(uv.val[1], red));
            const struct colour by = shift_of(vshrq_n_s16(vmlaq_n_s16(vmulq_n_s16(u, (int16_t)q->u), v, (int16_t)q->v), TINT_BITS));

            vst1q_u8(grey, vqsubq_u8(vqaddq_u8(vld1q_u8(grey), by.more), by.less));
            vst1q_u8(grey + CROP, vqsubq_u8(vqaddq_u8(vld1q_u8(grey + CROP), by.more), by.less));
        }
}

int bird_colours(struct bird_colour *q, const struct bird_crop *c, uint8_t *grey, struct bird_point at)
{
    const int x = (int)((at.x * c->w - c->from.x) / (2 * c->pitch)), y = (int)((at.y * c->h - c->from.y) / (2 * c->pitch));
    double n[2] = { 0, 0 }, sum[2][3] = { { 0 } }, square[2] = { 0, 0 }, by[3], far, k;

    for (int j = up_to(y - PATCH / 2, 0, BIRD_PAIRS); j < up_to(y + PATCH / 2, 0, BIRD_PAIRS); j++)
        for (int i = up_to(x - PATCH / 2, 0, BIRD_PAIRS); i < up_to(x + PATCH / 2, 0, BIRD_PAIRS); i++) {
            const int off = up_to(__builtin_abs(2 * (i - x) + 1), __builtin_abs(2 * (j - y) + 1), CROP), out = off > PATCH / 2;
            const int is[3] = { grey[2 * j * CROP + 2 * i], q->pair[j * BIRD_PAIRS + i] & 255, q->pair[j * BIRD_PAIRS + i] >> 8 };

            if (out && off < 2 * PATCH / 3)
                continue;
            n[out]++;
            for (int m = 0; m < 3; m++)
                sum[out][m] += is[m];
            square[out] += is[1] * is[1] + is[2] * is[2];
        }
    q->u = q->v = 0;
    if (n[0] < 1 || n[1] < 1)
        return 0;
    for (int m = 0; m < 3; m++)
        by[m] = sum[0][m] / n[0] - sum[1][m] / n[1];
    far = by[1] * by[1] + by[2] * by[2];
    k = far + 1. / 12;
    for (int m = 0; m < 2; m++)
        k += square[m] / n[m] - (sum[m][1] * sum[m][1] + sum[m][2] * sum[m][2]) / (n[m] * n[m]);
    k = (by[0] < 0 ? -TINT : TINT) * __builtin_sqrt(far) / k;
    q->u = (int32_t)(k * by[1]);
    q->v = (int32_t)(k * by[2]);
    q->u0 = (int32_t)(sum[1][1] / n[1] + .5);
    q->v0 = (int32_t)(sum[1][2] / n[1] + .5);
    if (!(q->u | q->v))
        return 0;
    tinted(q, grey);
    return 1;
}

int bird_take(const struct bird_tap *t, struct bird_crop *c, uint8_t *to, struct bird_point at, int pitch, struct bird_colour *q)
{
    const struct bird_plane v = { (const uint8_t *)(uintptr_t)(t->y + CACHED_WINDOW), t->w, t->h, t->y_row };
    const struct bird_field f = t->field;
    const struct bird_point here = { (at.x * f.w - f.left) / t->w, (at.y * f.h - f.top) / t->h };
    const int half = (CROP / 2 + 1) * pitch, x = up_to((int)(here.x * t->w), 0, t->w), y = up_to((int)(here.y * t->h), 0, t->h), left = up_to(x - half, 0, t->w - 1), end = up_to(y + half, 0, t->h);

    if (!hold(t))
        return 0;
    for (int row = up_to(y - half, 0, t->h - 1); row < end; row++)
        (void)line(t->y, row, t->y_row, left, up_to(x + half, left + 1, t->w) - left);
    __asm__ volatile("dsb sy" ::: "memory");
    bird_crop_take(c, to, &v, here, pitch);
    if (q)
        pairs_of(t, c, q->pair);
    c->from.x += f.left;
    c->from.y += f.top;
    c->w = f.w;
    c->h = f.h;
    if (!release(t))
        return 0;
    if (q && (q->u | q->v))
        tinted(q, to);
    return 1;
}

int bird_crop(const struct bird_tap *t, int x, int y, int w, int h, int to_w, int to_h, int16_t *out)
{
    const struct bird_field f = t->field;
    const int at = x * f.w / FIELD_W - f.left, wide = up_to(w * f.w / FIELD_W, 2, f.w), top = y * f.h / FIELD_H - f.top, high = h * f.h / FIELD_H;
    const int from = up_to(at, 0, t->w - 2), n = up_to(at + wide, from + 2, t->w) - from;
    const uint32_t step = ((uint32_t)wide << 16) / (uint32_t)to_w;
    struct pick of_y[640 / STEPS], of_uv[640 / STEPS];

    picks(of_y, at, step, 0, to_w / STEPS, t->w, 0);
    picks(of_uv, at, step, 0, to_w / STEPS, t->w & ~1, 1);
    for (int strip = 0; strip < to_h; strip += STRIP) {
        const int end = up_to(strip + STRIP, 0, to_h);

        if (!hold(t))
            return 0;
        for (int pass = 0; pass < 2; pass++) {
            for (int j = strip; j < end; j += 2) {
                const int row[2] = { up_to(top + j * high / to_h, 0, t->h - 1), up_to(top + (j + 1) * high / to_h, 0, t->h - 1) };
                const uint64_t base = CACHED_WINDOW;

                if (!pass) {
                    (void)line(t->y, row[0], t->y_row, from, n);
                    (void)line(t->y, row[1], t->y_row, from, n);
                    (void)line(t->uv, row[0] / 2, t->uv_row, from & ~1, n + 2);
                } else {
                    const uint8_t *const grey[2] = { (const uint8_t *)(uintptr_t)(t->y + base) + (long)row[0] * t->y_row, (const uint8_t *)(uintptr_t)(t->y + base) + (long)row[1] * t->y_row };

                    two_rows(grey, (const uint8_t *)(uintptr_t)(t->uv + base) + (long)(row[0] / 2) * t->uv_row, of_y, of_uv, to_w, (long)to_w * to_h, out + (long)j * to_w);
                }
            }
            __asm__ volatile("dsb sy" ::: "memory");
        }
        if (!release(t))
            return 0;
    }
    return 1;
}
#endif
