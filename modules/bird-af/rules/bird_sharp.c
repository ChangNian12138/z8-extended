/* SPDX-License-Identifier: GPL-3.0-only */

#include "bird_inside.h"

void bird_sharp_start(struct bird_sharp *q)
{
    clear(q, sizeof *q);
    q->errs = square(LOOK_ERRS);
    q->known = NOISE_TRUST;
    q->can = (struct bird_reach){ -ANYWHERE, ANYWHERE };
}

void bird_sharp_goes(struct bird_sharp *q, double way)
{
    for (int i = 0; i < BIRD_SPOTS; i++)
        q->spot[i].at += way;
    q->can.near += way;
    q->can.far += way;
}

static int spot_of(const struct bird_sharp *q, double at, double same)
{
    int is = q->best ? 0 : 1;

    for (int i = 0; i < BIRD_SPOTS; i++) {
        if (q->spot[i].n > 0 && mag(q->spot[i].at - at) <= same)
            return i;
        if (i != q->best && q->spot[i].n < q->spot[is].n)
            is = i;
    }
    return q->spot[q->best].n > 0 ? is : q->best;
}

static double told_by(const struct bird_sharp *q, const struct bird_spot *a, const struct bird_spot *b) { return SIGMAS * root(q->errs * (1 / a->n + 1 / b->n)); }

static int blurs(const struct bird_sharp *q, const struct bird_spot *p)
{
    const struct bird_spot *best = q->spot + q->best;

    return p->n > 0 && p->blur - best->blur > max2(ln(SHARPER), told_by(q, p, best));
}

int bird_sharp_here(const struct bird_sharp *q, double at, double same)
{
    const struct bird_spot *here = q->spot + q->last;
    int is = here->n > 0 && mag(here->at - at) <= same;

    for (const struct bird_spot *p = q->spot; p < q->spot + BIRD_SPOTS; p++)
        is &= p == here || !(p->n > 0) || here->blur - p->blur + told_by(q, here, p) < ln(SHARPER);
    return is;
}

struct bird_reach bird_sharp_bare(const struct bird_sharp *q, double whole)
{
    const struct bird_spot *best = q->spot + q->best;
    const int off = best->n > 1 && best->blur >= ln(BLURRED) && q->can.near <= -ANYWHERE && q->can.far >= ANYWHERE;

    return (struct bird_reach){ best->at - off * BLUR_LEAST * whole, best->at + off * BLUR_LEAST * whole };
}

void bird_sharp_sees(struct bird_sharp *q, unsigned int ms, double at, double disk, double same, int stays)
{
    const double blur = ln(max2(disk, BLUR_NONE));
    const double fade = stays ? ex(-(double)(ms - q->ms) / KEEPS_MS[1][BIRD_SITS]) : 0;
    struct bird_spot *p;
    double e;

    for (int i = 0; i < BIRD_SPOTS; i++)
        q->spot[i].n *= fade;
    p = q->spot + spot_of(q, at, same);
    if (!(p->n > 0) || mag(p->at - at) > same)
        *p = (struct bird_spot){ 0, 0, 0 };
    e = blur - p->blur;
    if (p->n > 0) {
        q->known = min2(q->known + 1, RECENT);
        q->errs += (e * e * p->n / (p->n + 1) - q->errs) / q->known;
    }
    p->n = min2(p->n + 1, KEPT);
    p->blur += e / p->n;
    p->at += (at - p->at) / p->n;
    q->ms = ms;
    q->best = q->last = (int)(p - q->spot);
    for (int i = 0; i < BIRD_SPOTS; i++)
        if (q->spot[i].n > 0 && q->spot[i].blur < q->spot[q->best].blur)
            q->best = i;
    q->can = (struct bird_reach){ -ANYWHERE, ANYWHERE };
    for (int i = 0; i < BIRD_SPOTS; i++)
        if (blurs(q, q->spot + i)) {
            const double half = (q->spot[i].at + q->spot[q->best].at) / 2;

            if (q->spot[i].at < q->spot[q->best].at)
                q->can.near = max2(q->can.near, half);
            else
                q->can.far = min2(q->can.far, half);
        }
}
