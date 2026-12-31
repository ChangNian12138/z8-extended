/* SPDX-License-Identifier: GPL-3.0-only */

#ifndef BIRD_INSIDE_H
#define BIRD_INSIDE_H

#include "bird_math.h"
#include "bird_tune.h"

static inline void clears(void *p, unsigned long size)
{
    for (unsigned long *q = p; size; size -= 8)
        *q++ = 0;
}
#define clear(p, size) do { _Static_assert(!((size) % 8), "clears() goes in steps of 8 bytes"); clears(p, size); } while (0)

static inline double between(double share, int n, int *k)
{
    double at = share * (n - 1);

    *k = imax(imin((int)at, n - 2), 0);
    return at - *k;
}

static inline double finds_to(const struct bird_focus *f) { return CELL_W / 2. * PX * f->sharp / SHARP; }
static inline double mix(double a, double b, double t) { return t >= .5 ? b - (b - a) * (1 - t) : a + (b - a) * t; }

#define PIXELS __attribute__((noinline))

#endif
