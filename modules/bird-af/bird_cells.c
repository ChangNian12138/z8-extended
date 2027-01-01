/* SPDX-License-Identifier: GPL-3.0-only */

#include "bird_camera.h"
#include "bird_link.h"
#include "rules/bird_inside.h"
#include "rules/bird_vector.h"

enum { MAP_MEAN, MAP_MEAN_RANK, MAP_SOURCE, MAP_FIRST, MAP_SECOND, MAP_CELL, MAP_RANK, MAP_ENTRY, MAPS };
enum { FROM_SECOND = 8, NO_ENTRY = 0xFFFF, ENTRIES = 4, ENTRY = 0x3BC };
enum { GRID_COLUMNS = 0x1106, GRID_ORDINARY = 0x1108, GRID_FIRST = 0x1160, GRID_STRIP = 0x11EC, COLUMNS_FINE = 0x40, PITCH = 256 };

struct bird_reading z8_bird_reading(const struct bird_cells *c, uintptr_t me, int i)
{
    const int x = i % CELLS_X, parts = PITCH / c->step, from = i - x + c->first + x / parts;
    const uintptr_t *map = MAPS_AT;
    uintptr_t entries = (uintptr_t)wide(me);
    struct bird_reading r = { 0, word(map[MAP_CELL] + 4u * (unsigned)i), half(map[MAP_RANK] + 2u * (unsigned)i) & NO_ENTRY, 1 };
    int entry = half(map[MAP_ENTRY] + 2u * (unsigned)i) & NO_ENTRY;

    if (r.rank >= 2 && x % parts == 0 && c->first + x / parts < CELLS_X && byte(map[MAP_SOURCE] + (unsigned)from) & FROM_SECOND) {
        entries = (uintptr_t)wide(me + 8);
        entry = half(map[MAP_SECOND] + 2u * (unsigned)from) & NO_ENTRY;
        r.d = word(map[MAP_MEAN] + 4u * (unsigned)from);
        r.rank = byte(map[MAP_MEAN_RANK] + (unsigned)from);
        r.lined = 0;
    }
    if (entry != NO_ENTRY)
        r.entry = entries + ENTRIES + (unsigned)entry * (uintptr_t)ENTRY;
    r.d = r.entry && r.d != BIRD_INVALID ? r.d - word(r.entry + ENTRY_ZERO) : BIRD_INVALID;
    return r;
}

struct frame { double bins, zero; int32_t gain, trim; };
struct scale { double bins, offset, each, bends, plain, from, zero; };

static int32x4_t words(uintptr_t at) { return s32x4((const int32_t *)at); }
static float64x2_t whole(int32x2_t v) { return vcvtq_f64_s64(vmovl_s32(v)); }

static float32x2_t distances(const struct scale *s, int32x2_t apart)
{
    const float64x2_t d = -(whole(apart) * s->bins + s->offset) * s->each;

    return vcvt_f32_f64(s->from + (d - s->plain) * s->bends * s->bends + s->zero);
}

static float32x2_t errors(const struct scale *s, int32x2_t first, int32x2_t second)
{
    const float64x2_t a = whole(first), b = whole(second);

    return vcvt_f32_f64(vsqrtq_f64(LINE_ERRS * LINE_ERRS * (a * a + b * b) + LINE_LEAST * LINE_LEAST) * s->bins * s->each * s->bends);
}

static void lines_of(struct bird_line *l, const struct frame *f, const struct bird_reading *r)
{
    const uintptr_t e = r->entry, curve = e + CURVE;
    const int32x4_t none = vdupq_n_s32(BIRD_INVALID), least = vdupq_n_s32(LINE_NONE);
    float32x4x2_t is = { { vdupq_n_f32(0), vdupq_n_f32(0) } };

    if (r->lined && e && word(e + ENTRY_KIND)) {
        const int32x4_t a = words(e + LINE_PHASE), b = words(curve + LINE_PHASE), first = words(e + LINE_ERROR), second = words(curve + LINE_ERROR), apart = a - b;
        const uint32x4_t bad = vcgeq_s32(words(e + LINE_RANK), least) | vcgeq_s32(words(curve + LINE_RANK), least) | vceqq_s32(a, none) | vceqq_s32(b, none);
        const int plain = r->d != BIRD_INVALID ? word(e + ENTRY_PLAIN) : 0;
        struct scale s = { f->bins, word(e + ENTRY_OFFSET), ((int64_t)word(e + ENTRY_GAIN) * f->gain >> 8) / 65536., 1, 0, 0, f->zero };

        if (plain) {
            s.plain = plain / 256.;
            s.bends = word(e + ENTRY_D) / 256. / s.plain;
            s.from = (r->d - f->trim) / 256.;
        }
        is.val[0] = vcombine_f32(distances(&s, vget_low_s32(apart)), distances(&s, vget_high_s32(apart)));
        is.val[1] = vbslq_f32(bad, is.val[1], vcombine_f32(errors(&s, vget_low_s32(first), vget_low_s32(second)), errors(&s, vget_high_s32(first), vget_high_s32(second))));
    }
    vst2q_f32(&l->d, is);
}

int z8_bird_grid(struct bird_cells *c, uintptr_t camera)
{
    const int fine = half(camera + GRID_COLUMNS) != half(camera + GRID_ORDINARY) || half(camera + GRID_ORDINARY) == COLUMNS_FINE;

    c->first = half(camera + GRID_FIRST);
    c->step = PITCH >> fine;
    c->strip = word(camera + GRID_STRIP);
    return (unsigned)c->first < CELLS_X && (unsigned)c->strip < STRIPS;
}

int z8_bird_there(struct bird_cells *c, uintptr_t camera, uintptr_t me)
{
    int known = in_dram((uintptr_t)wide(me)) && in_dram((uintptr_t)wide(me + 8));

    for (int i = 0; i < MAPS; i++)
        known &= in_dram(MAPS_AT[i]);
    return z8_bird_grid(c, camera) && known;
}

int z8_bird_cells(struct bird_cells *c, struct bird_line (*lines)[LINES], uintptr_t camera, uintptr_t me, int32_t zero, const struct bird_box *near)
{
    const struct frame f = { half(camera + BINS), (word(camera + TRIM) + zero) / 256., word(camera + GAIN), word(camera + TRIM) };
    struct bird_span q = { 0, 0, CELLS_X - 1, CELLS_Y - 1 };

    if (!z8_bird_there(c, camera, me))
        return 0;
    if (near)
        q = bird_near(c, near, near + 1);
    for (unsigned i = 0; i < sizeof c->rank / 4; i++)
        ((uint32_t *)(void *)c->rank)[i] = ~0u;
    for (int y = q.y0; y <= q.y1; y++)
        for (int x = q.x0; x <= q.x1; x++) {
            const int i = y * CELLS_X + x;
            const struct bird_reading r = z8_bird_reading(c, me, i);

            c->d[i] = r.d == BIRD_INVALID ? BIRD_INVALID : r.d + zero;
            c->rank[i] = (unsigned char)r.rank;
            if (lines)
                lines_of(lines[i], &f, &r);
        }
    return 1;
}
