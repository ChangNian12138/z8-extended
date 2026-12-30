/* SPDX-License-Identifier: GPL-3.0-only */

#include "bird_inside.h"
#include "bird_vector.h"

static struct bird_point turned(const struct bird_camera_way *c, unsigned int ms)
{
    int i = c->n - 1;
    double part;

    if (i < 0)
        return (struct bird_point){ 0, 0 };
    if ((int)(ms - c->ms[i]) >= 0) {
        const double on = min2((int)(ms - c->ms[i]), LASTS);

        return (struct bird_point){ c->at[i].x + c->v.x * on, c->at[i].y + c->v.y * on };
    }
    while (i > 0 && (int)(ms - c->ms[i - 1]) < 0)
        i--;
    if (!i) {
        const double ms_on = c->n > 1 ? (int)(c->ms[1] - c->ms[0]) : 1, back = max2((int)(ms - c->ms[0]), -LASTS) / ms_on;
        const struct bird_point way = c->n > 1 ? (struct bird_point){ c->at[1].x - c->at[0].x, c->at[1].y - c->at[0].y } : c->v;

        return (struct bird_point){ c->at[0].x + way.x * back, c->at[0].y + way.y * back };
    }
    part = (double)(int)(ms - c->ms[i - 1]) / (int)(c->ms[i] - c->ms[i - 1]);
    return (struct bird_point){ c->at[i - 1].x + part * (c->at[i].x - c->at[i - 1].x), c->at[i - 1].y + part * (c->at[i].y - c->at[i - 1].y) };
}

static double fills(struct bird_camera_way *c, double *at, int bit, double v)
{
    int i = c->n;

    while (i > 0 && !(c->known[i - 1] & bit))
        i--;
    for (int j = imax(i, 1); j < c->n; j++)
        at[2 * j] = at[2 * (j - 1)] + v * (int)(c->ms[j] - c->ms[j - 1]);
    return at[2 * (c->n - 1)];
}

static void turns(struct bird_camera_way *c, struct bird_point by, unsigned int known, unsigned int ms, double way_ms)
{
    const struct bird_point v = { known & 1 ? by.x / way_ms : c->v.x, known & 2 ? by.y / way_ms : c->v.y };
    struct bird_point at = turned(c, ms - (unsigned int)way_ms);

    if (c->n == BIRD_CAMERA_WAY) {
        for (int i = 1; i < BIRD_CAMERA_WAY; i++) {
            c->at[i - 1] = c->at[i];
            c->ms[i - 1] = c->ms[i];
            c->known[i - 1] = c->known[i];
        }
        c->n--;
    }
    if (c->n) {
        if (known & 1)
            at.x = fills(c, &c->at[0].x, 1, v.x);
        if (known & 2)
            at.y = fills(c, &c->at[0].y, 2, v.y);
    }
    c->at[c->n] = (struct bird_point){ at.x + v.x * way_ms, at.y + v.y * way_ms };
    c->ms[c->n] = ms;
    c->known[c->n++] = (unsigned char)known;
    c->v = v;
}

static struct bird_point on_ground(const struct bird_camera_way *c, struct bird_point p, unsigned int ms)
{
    const struct bird_point by = turned(c, ms);

    return (struct bird_point){ p.x - by.x, p.y - by.y };
}

static struct bird_point kept_in(const struct bird_camera_way *c, unsigned int ms)
{
    const struct bird_point from = turned(c, ms), to = turned(c, ms + LONG_STEP);

    return (struct bird_point){ (from.x - to.x) / LONG_STEP, (from.y - to.y) / LONG_STEP };
}

static struct bird_when when(double ms)
{
    const double left = ex(-ms / PUSH_LASTS);

    return (struct bird_when){ ms, left, 1 / left, PUSH_LASTS * (1 - left) };
}

static float64x2_t both_at(const struct bird_course *w, const struct bird_when *q, const struct bird_when *at)
{
    const float64x2x2_t a = vld1q_f64_x2(&q[0].ms), b = vld1q_f64_x2(&q[1].ms);
    const float64x2_t ms = vzip1q_f64(a.val[0], b.val[0]), left = vzip2q_f64(a.val[0], b.val[0]), back = vzip1q_f64(a.val[1], b.val[1]), on = vzip2q_f64(a.val[1], b.val[1]);
    const float64x2_t at_ms = vdupq_n_f64(at->ms), at_left = vdupq_n_f64(at->left), at_on = vdupq_n_f64(at->on);
    const uint64x2_t before = vcltq_f64(ms, at_ms);
    const float64x2_t s = vbslq_f64(before, ms, at_ms), t = vbslq_f64(before, at_ms, ms), s_on = vbslq_f64(before, on, at_on), t_on = vbslq_f64(before, at_on, on);
    const float64x2_t s_left = vbslq_f64(before, left, at_left), t_left = vbslq_f64(before, at_left, left), s_back = vbslq_f64(before, back, vdupq_n_f64(at->back));
    const float64x2_t all = s * t;
    const double last = PUSH_LASTS;

    return 1 + w->fast * all + w->push * last * (s * s * (t - s / 3) - last * (all - t * s_on - s * t_on + last * (2 * s - last * (1 - s_left - t_left + t_left * s_back))));
}

static double moved(const struct bird_course *w, const struct bird_when *q, const struct bird_when *at)
{
    const float64x2_t both = both_at(w, q, at);

    return both[0] - (q[1].ms < 0 ? 0 : both[1]);
}

static double speeds(const struct bird_course *w, const struct bird_when *s, const struct bird_when *end)
{
    const double last = PUSH_LASTS;

    return w->fast * s->ms + w->push * last * (s->ms * s->ms - last * (s->ms * (1 - end->left) - s->on + last * end->left * (s->back - 1)));
}

static double pushes(const struct bird_course *w, const struct bird_when *s, const struct bird_when *end) { return w->push * PUSH_LASTS * end->left * (PUSH_LASTS * (s->back - 1) - s->ms); }

static void solves(struct bird_course *w, unsigned int then)
{
    struct bird_solved *so = &w->so;
    int same = so->then == then && so->push == w->push && so->fast == w->fast;

    for (int i = 0; i < w->n; i++) {
        const struct bird_seen *q = w->seen + i;
        struct bird_row *r = so->row + i;

        same = same && i < so->n && r->ms == q->ms && r->from == q->from && r->errs == q->errs;
        if (same)
            continue;
        r->ms = q->ms;
        r->from = q->from;
        r->errs = q->errs;
        r->t[0] = when((int)(q->ms - then));
        r->t[1] = q->from ? when((int)(q->from - then)) : (struct bird_when){ .ms = -1 };
        for (int j = 0; j <= i; j++) {
            const struct bird_row *s = so->row + j;
            double k = moved(w, r->t, s->t) - (s->t[1].ms < 0 ? 0 : moved(w, r->t, s->t + 1));

            for (int m = 0; m + 1 < j; m += 2) {
                const float64x2_t by = f64x2(r->l + m) * f64x2(s->l + m);

                k -= by[0];
                k -= by[1];
            }
            if (j & 1)
                k -= r->l[j - 1] * s->l[j - 1];
            r->l[j] = i == j ? 1 / root(k + q->errs) : k * s->l[j];
        }
    }
    so->then = then;
    so->n = w->n;
    so->push = w->push;
    so->fast = w->fast;
}

static void goes_so(struct bird_course *w, const struct bird_camera_way *c)
{
    const int n = w->n;
    float64x2_t way[BIRD_SEEN], says[BIRD_SEEN], at, speed, push = { 0, 0 };
    double pushed[BIRD_SEEN], xx, xv, vv;
    struct bird_when end[2] = { { 0 } };
    unsigned int then = w->seen[0].ms;
    struct bird_point first = { 0, 0 }, v;

    for (int i = 0; i < n; i++) {
        const unsigned int ms = w->seen[i].from ? w->seen[i].from : w->seen[i].ms;

        then = (int)(ms - then) < 0 ? ms : then;
    }
    v = kept_in(c, then);
    solves(w, then);
    for (int i = n - 1; i >= 0; i--)
        if (!w->seen[i].from)
            first = on_ground(c, w->seen[i].at, w->seen[i].ms);
    for (int i = 0; i < n; i++)
        end[0] = w->so.row[i].t[0].ms >= end[0].ms ? w->so.row[i].t[0] : end[0];
    end[1] = end[0];
    at = (float64x2_t){ first.x + v.x * end[0].ms, first.y + v.y * end[0].ms };
    speed = (float64x2_t){ v.x, v.y };
    xx = both_at(w, end, end)[0];
    xv = speeds(w, end, end);
    vv = w->fast + 2 * w->push * PUSH_LASTS * (end[0].ms - end[0].on);
    for (int i = 0; i < n; i++) {
        const struct bird_seen *q = w->seen + i;
        const struct bird_row *r = w->so.row + i;
        const struct bird_point to = on_ground(c, q->at, q->ms), was = q->from ? turned(c, q->from) : (struct bird_point){ -first.x, -first.y };
        const int far = r->t[1].ms >= 0;
        const double ms = r->t[0].ms - max2(r->t[1].ms, 0);
        float64x2_t goes = { to.x + was.x - v.x * ms, to.y + was.y - v.y * ms };
        float64x2_t says_so = { moved(w, r->t, end), speeds(w, r->t, end) - (far ? speeds(w, r->t + 1, end) : 0) };
        double pushes_so = pushes(w, r->t, end) - (far ? pushes(w, r->t + 1, end) : 0);

        for (int m = 0; m + 1 < i; m += 2) {
            const float64x2_t l = f64x2(r->l + m), by = l * f64x2(pushed + m);

            goes -= way[m] * l[0];
            goes -= way[m + 1] * l[1];
            says_so -= says[m] * l[0];
            says_so -= says[m + 1] * l[1];
            pushes_so -= by[0];
            pushes_so -= by[1];
        }
        if (i & 1) {
            goes -= way[i - 1] * r->l[i - 1];
            says_so -= says[i - 1] * r->l[i - 1];
            pushes_so -= r->l[i - 1] * pushed[i - 1];
        }
        way[i] = goes *= r->l[i];
        says[i] = says_so *= r->l[i];
        pushed[i] = pushes_so *= r->l[i];
        at += says_so[0] * goes;
        speed += says_so[1] * goes;
        push += pushes_so * goes;
        xx -= says_so[0] * says_so[0];
        xv -= says_so[0] * says_so[1];
        vv -= says_so[1] * says_so[1];
    }
    w->is = (struct bird_state){ then + (unsigned int)end[0].ms, { at[0], at[1] }, { speed[0], speed[1] }, { push[0], push[1] }, xx, xv, vv };
}

static void forgets(struct bird_course *w, unsigned int before, int tracked)
{
    int n = 0;

    for (int i = 0; i < w->n; i++)
        if (tracked ? !w->seen[i].from : (int)((w->seen[i].from ? w->seen[i].from : w->seen[i].ms) - before) >= 0)
            w->seen[n++] = w->seen[i];
    w->n = n;
}

static void sees_way(struct bird_course *w, const struct bird_camera_way *c, const struct bird_seen *q)
{
    int at = w->n, i;

    for (i = 0; i < w->n; i++)
        if (q->from && w->seen[i].from == q->from)
            at = i;
    if (at == BIRD_SEEN) {
        for (i = OF_AN_ANSWER; i < BIRD_SEEN; i++)
            w->seen[i - OF_AN_ANSWER] = w->seen[i];
        w->n = at = BIRD_SEEN - OF_AN_ANSWER;
    }
    w->n = imax(w->n, at + 1);
    w->seen[at] = *q;
    goes_so(w, c);
}

static struct bird_point on_way(const struct bird_course *w, const struct bird_camera_way *c, unsigned int ms)
{
    const unsigned int last = w->is.ms + LASTS + w->more, to = (int)(ms - last) > 0 ? last : ms;
    const struct bird_point by = turned(c, to);
    const double on = (int)(to - w->is.ms), push = on > 0 ? PUSH_LASTS * (on - when(on).on) : on * on / 2;

    return (struct bird_point){ w->is.at.x + w->is.v.x * on + w->is.a.x * push + by.x, w->is.at.y + w->is.v.y * on + w->is.a.y * push + by.y };
}
