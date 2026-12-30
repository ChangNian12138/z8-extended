/* SPDX-License-Identifier: GPL-3.0-only */

struct view { uint32_t seq, w, ms; const uint8_t *y; struct bird_area area; struct bird_tap tap; };
enum { OWN_W = BIRD_OWN_W, OWN_H = BIRD_OWN_H };

static int look_up(const struct bird_memory *m, struct view *v)
{
    const int there = bird_tap(&v->tap, m->work.frame);

    v->y = 0;
    v->seq = v->tap.seq;
    v->w = there ? v->tap.w : 0;
    if (there)
        v->ms = v->tap.ms;
    return there;
}

static uint8_t *room_of(struct bird_memory *m, int i) { return (uint8_t *)m - BIRD_HEAP_MEM_OFF + (i ? BIRD_HEAP_OLDER_OFF : BIRD_HEAP_PLANE_OFF); }

static int counted(uint64_t *all, uint64_t since, int r)
{
    *all += bird_ticks() - since;
    return r;
}

static struct bird_plane plane(const struct view *v) { return (struct bird_plane){ .y = v->y, .w = OWN_W, .h = OWN_H, .stride = OWN_W }; }

static struct bird_point expected(const struct bird_memory *m, const struct bird_cut *c, uint32_t ms)
{
    const struct bird_point speed = bird_speed(&m->rules);
    const double way = max2((int32_t)(ms - c->was), 1);

    return (struct bird_point){ c->at.x + speed.x * way, c->at.y + speed.y * way };
}

static int followable(const struct bird_cut *c, uint32_t ms) { return c->on && ms - c->ms <= LASTS; }

static int reads(struct bird_memory *m, struct view *v, struct bird_area need)
{
    struct bird_work *t = &m->work;
    const struct bird_area *a = &v->area;
    const int to = (t->newest + 1) % t->planes;

    if (v->y && (a->every == 1 || a->every == need.every) && need.x0 >= a->x0 && need.y0 >= a->y0 && need.x1 <= a->x1 && need.y1 <= a->y1)
        return 1;
    if (!v->w)
        return 0;
    t->kept[to] = 0;
    for (int tries = v->y ? 1 : TRIES_OF_COPY; tries && v->w; tries--) {
        const uint64_t since = bird_ticks();

        if (counted(&t->copying, since, bird_copy(&v->tap, &need, room_of(m, to)))) {
            v->y = room_of(m, to);
            v->area = need;
            return 1;
        }
        v->y = 0;
        if (tries > 1)
            (void)look_up(m, v);
    }
    return 0;
}

static void keeps(struct bird_memory *m, struct view *v, struct bird_area need)
{
    struct bird_work *t = &m->work;
    const int to = (t->newest + 1) % t->planes;

    if (t->kept[t->newest] == v->seq || !reads(m, v, need))
        return;
    t->kept[to] = v->seq;
    t->took[to] = v->ms;
    t->extent[to] = v->area;
    t->newest = to;
}

#define SWIFT 5e-5
#define DETAIL .5
#define GRASP .3
#define SURE_REACH 3
#define FILLED .7
#define MOSTLY 1
#define STEP .8
#define PITCH_LESS .7
#define PITCH_MORE 1.5

static double fills(const struct bird_part *bird, const struct bird_part *p, double size)
{
    const double half = PATCH * bird_piece_pitch(size) / 2., x = (p->x - bird->x) / 384 * OWN_PX, y = (p->y - bird->y) / 256 * OWN_ROWS, w = bird->w / 768 * OWN_PX, h = bird->h / 512 * OWN_ROWS;

    return max2(min2(w, x + half) - max2(-w, x - half), 0) * max2(min2(h, y + half) - max2(-h, y - half), 0) / (4 * half * half);
}

static double part_size(const struct bird *s, const struct bird_part *p)
{
    const struct bird_part *big = s->part[BIRD_HEAD].on ? s->part + BIRD_HEAD : p, *bird = s->part + BIRD_BODY;

    return max2(max2(big->w, GRASP * bird->w) / 384, max2(big->h, GRASP * bird->h) / 256 / 1.5);
}

static struct bird_point grip(const struct bird *s, double *size)
{
    const struct bird_part *p = s->part + BIRD_EYE_L, *bird = s->part + BIRD_BODY;

    while (p > bird && !p->on)
        p--;
    *size = part_size(s, p);
    p = fills(bird, p, *size) < FILLED ? bird : p;
    return (struct bird_point){ p->x / 384, p->y / 256 };
}

static void cut_out(struct bird_memory *m, struct view *v, struct bird_point by)
{
    struct bird_cut *c = &bird_pics(m)->part;
    struct bird_plane q;
    double size;
    const struct bird_point from = grip(&m->rules, &size), at = { from.x + by.x, from.y + by.y };

    if (!reads(m, v, bird_cut_area(at, size)))
        return;
    c->at = at;
    c->gone = (struct bird_point){ 0, 0 };
    q = plane(v);
    const uint64_t since = bird_ticks();
    bird_piece_cut(&c->piece, &q, c->at, size);
    c->ms = c->was = v->ms;
    c->on = counted(&m->work.finding, since, bird_piece_detail(&c->piece) > DETAIL * PATCH * PATCH);
}

static int reads_round(struct bird_memory *m, struct view *v)
{
    const struct bird_cut *c = &bird_pics(m)->part;

    return followable(c, v->ms) && reads(m, v, bird_piece_area(&c->piece, expected(m, c, v->ms), bird_reach(&m->rules, max2((int32_t)(v->ms - c->was), 1))));
}

static struct bird_point goes_on(const struct bird_memory *m, uint32_t ms)
{
    const struct bird_path *q = &m->work.path;

    return q->n && q->of == m->rules.main && (int32_t)(ms - q->ms[q->n - 1]) > 0 ? bird_ahead(&m->rules, q->ms[q->n - 1], ms) : (struct bird_point){ 0, 0 };
}

static int follow(struct bird_memory *m, struct view *v, struct bird_point *way)
{
    struct bird_pictures *pics = bird_pics(m);
    struct bird_cut *c = &pics->part;
    const int there = c->was != v->ms && reads_round(m, v) && reads_round(m, v);
    const double ms = max2((int32_t)(v->ms - c->was), 1);
    const struct bird_point to = expected(m, c, v->ms);
    const struct bird_plane p = plane(v);
    const uint64_t since = bird_ticks();
    struct bird_point seen;

    if (c->on && c->was == v->ms) {
        *way = (struct bird_point){ 0, 0 };
        return 1;
    }
    if (!there || bird_covered(&m->rules, v->ms) || !counted(&m->work.finding, since, bird_piece_find(&pics->patch, &c->piece, &p, to, bird_reach(&m->rules, ms), &seen) != 0)) {
        *way = goes_on(m, v->ms);
        c->gone = (struct bird_point){ c->gone.x + way->x, c->gone.y + way->y };
        return 0;
    }
    bird_moves(&m->rules, (struct bird_point){ seen.x - to.x, seen.y - to.y }, (double)c->piece.pitch / OWN_W, ms, v->ms);
    *way = (struct bird_point){ seen.x - c->at.x - c->gone.x, seen.y - c->at.y - c->gone.y };
    c->at = seen;
    c->gone = (struct bird_point){ 0, 0 };
    c->was = v->ms;
    return 1;
}

static struct view kept_at(struct bird_memory *m, int i)
{
    const struct bird_work *t = &m->work;

    return (struct view){ .seq = t->kept[i], .ms = t->took[i], .y = room_of(m, i), .area = t->extent[i] };
}

static int nearest_kept(const struct bird_work *t, uint32_t then)
{
    int at = t->newest;

    for (int i = 0; i < t->planes; i++)
        if (t->kept[i] && __builtin_abs((int32_t)(then - t->took[i])) < __builtin_abs((int32_t)(then - t->took[at])))
            at = i;
    return at;
}

static void lets_go(struct bird_memory *m)
{
    struct bird_pictures *q = bird_pics(m);

    q->part.on = q->chain.on = q->mark.of = q->mark.colour.u = q->mark.colour.v = 0;
}

static void rooms(struct bird_memory *m)
{
    struct bird_crops *q = &bird_pics(m)->crops;
    const int fast = m->rules.fast;

    if (fast == q->on)
        return;
    q->on = fast;
    q->n = q->many = 0;
    m->work.planes = fast ? 1 : BIRD_PLANES;
    m->work.newest = 0;
    clear(m->work.kept, sizeof m->work.kept);
    lets_go(m);
}

static struct bird_crop *crop(struct bird_memory *m, int i) { return bird_pics(m)->crops.of + i % BIRD_CROPS; }
static uint8_t *crop_room(struct bird_memory *m, int i) { return room_of(m, 1) + i % BIRD_CROPS * CROP * CROP; }

static int grips(const struct bird *s)
{
    int i = BIRD_EYE_L;

    while (i > BIRD_BODY && !s->part[i].on)
        i--;
    return i;
}

static struct bird_point gripped(const struct bird *s, uint32_t ms, double *size)
{
    const struct bird_part *p = s->part + grips(s);
    const struct bird_point by = bird_on(s, ms);

    *size = part_size(s, p);
    return (struct bird_point){ p->x / 384 + by.x, p->y / 256 + by.y };
}

struct witness { struct bird_point at; double errs, own, fine, unlike; };

static void errs_by(struct witness *w, double before, double holds, double reach, const struct bird_crop *q)
{
    const double each = (double)q->pitch / q->w, wrong = w->unlike / (1 + w->unlike) * min2(reach, WIDE * PATCH / SMALL * each);

    w->fine = __builtin_sqrt(w->unlike) * STEP * holds * each;
    w->own = square(w->fine) + square(wrong) / 2;
    w->errs = square(w->fine + __builtin_sqrt(before)) + square(wrong) / 2;
}

static struct witness finds(struct bird_memory *m, const struct bird_sample *p, int i)
{
    const struct bird *s = &m->rules;
    const struct bird_crop *q = crop(m, i);
    const struct bird_point by = bird_ahead(s, p->ms, q->ms);
    const double reach = SURE_REACH * bird_slips(s, p->ms, q->ms);
    struct witness w = { { p->at.x + by.x, p->at.y + by.y }, 0, 0, 0, 0 };
    const uint64_t since = bird_ticks();
    double holds = 0;

    if (!p->on || q->ms - p->ms > LASTS)
        return w;
    w.unlike = bird_crop_find(&bird_pics(m)->patch, &p->piece, q, crop_room(m, i), w.at, reach, &w.at, &holds);
    (void)counted(&m->work.finding, since, 0);
    errs_by(&w, p->errs, holds, reach, q);
    return w;
}

static struct witness together(struct witness a, struct witness b)
{
    struct witness is = b.unlike <= 0 || (a.unlike > 0 && a.errs <= b.errs) ? a : b;

    if (a.unlike > 0 && b.unlike > 0)
        is.errs += is.errs / (a.errs + b.errs) * square(far(a.at, b.at));
    return is;
}

static void no_pieces(struct bird_chain *c) { c->first = c->last = c->of[0].on = 0; }

static void next_piece(struct bird_memory *m, struct bird_chain *c, int i)
{
    int free = 0;
    struct bird_sample *p;

    while (free == c->first || free == c->last)
        free++;
    p = c->of + free;
    p->ms = crop(m, i)->ms;
    p->at = c->at;
    p->errs = c->errs;
    p->on = bird_crop_cut(&p->piece, crop(m, i), crop_room(m, i), c->at) && bird_piece_detail(&p->piece) > DETAIL * PATCH * PATCH;
    if (!p->on)
        return;
    c->last = free;
    if (!c->of[c->first].on)
        c->first = free;
}

static void measures(struct bird_memory *m, int i)
{
    struct bird *s = &m->rules;
    struct bird_chain *c = &bird_pics(m)->chain;
    const uint32_t ms = crop(m, i)->ms;
    const struct witness step = finds(m, c->of + c->last, i), is = c->first == c->last ? step : together(step, finds(m, c->of + c->first, i));
    const struct bird_point by = bird_ahead(s, c->was, ms);
    const double goes = square(bird_slips(s, c->was, ms));

    s->strange = step.unlike <= 0 || step.unlike > MOSTLY;
    c->at = (struct bird_point){ c->at.x + by.x, c->at.y + by.y };
    c->errs += goes;
    c->fine = step.fine;
    c->was = ms;
    if (is.unlike > 0) {
        const double part = goes / (goes + is.own);

        c->at = (struct bird_point){ c->at.x + part * (is.at.x - c->at.x), c->at.y + part * (is.at.y - c->at.y) };
        c->errs = is.errs - (1 - part) * is.own;
        bird_tracked(s, c->ms, ms, (struct bird_point){ is.at.x - c->from.x, is.at.y - c->from.y }, is.errs);
    }
    next_piece(m, c, i);
}

static int pitch_of(const struct bird_crop *was, double size, int w)
{
    const double pitch = size * w / PATCH;

    return was && was->w == w && pitch > PITCH_LESS * was->pitch && pitch < PITCH_MORE * was->pitch ? was->pitch : imax((int)(min2(pitch, THINNEST) + .5), 1);
}

static void runs_on(struct bird_memory *m, struct view *v)
{
    struct bird_pictures *pics = bird_pics(m);
    struct bird_crops *q = &pics->crops;
    const struct bird_crop *was = q->many ? crop(m, q->n + BIRD_CROPS - 1) : 0;
    struct bird_crop *is = crop(m, q->n);
    double size;
    const struct bird_point at = gripped(&m->rules, v->ms, &size);

    if (!m->rules.main)
        return;
    q->many = imin(q->many, BIRD_CROPS - 1);
    const uint64_t since = bird_ticks();
    if (!counted(&m->work.copying, since, bird_take(&v->tap, is, crop_room(m, q->n), at, pitch_of(was, size, v->tap.field.w), m->rules.pick ? &pics->mark.colour : 0)))
        return;
    if (was && (was->pitch != is->pitch || was->w != is->w)) {
        q->many = 0;
        no_pieces(&pics->chain);
    }
    is->ms = v->ms;
    q->many++;
    q->n = (q->n + 1) % BIRD_CROPS;
    pics->chain.on &= !bird_covered(&m->rules, v->ms);
    if (pics->chain.on)
        measures(m, q->n + BIRD_CROPS - 1);
}

static void runs_again(struct bird_memory *m, uint32_t then)
{
    struct bird_pictures *pics = bird_pics(m);
    struct bird_chain *c = &pics->chain;
    const int n = pics->crops.n + BIRD_CROPS;
    double size;
    int at = n - pics->crops.many;

    while (at < n && (int32_t)(crop(m, at)->ms - then) < 0)
        at++;
    c->on = 1;
    c->ms = c->was = then;
    c->from = c->at = gripped(&m->rules, then, &size);
    c->errs = c->fine = 0;
    no_pieces(c);
    for (; at < n; at++)
        if (at == n - 1 || bird_slips(&m->rules, c->was, crop(m, at)->ms) >= c->fine)
            measures(m, at);
}

static void pan(struct bird_memory *m, struct view *v)
{
    struct bird_pictures *pics = bird_pics(m);
    struct bird_scene *was = pics->scene + (pics->scenes & 1), *is = pics->scene + (~pics->scenes & 1);
    const struct bird_part *b = m->rules.part + BIRD_BODY;
    const double half = m->rules.main ? .5 : 0, ms = max2(v->ms - was->ms, 1);
    const struct bird_box bird = { (b->x - b->w * half) / 384, (b->y - b->h * half) / 256, (b->x + b->w * half) / 384, (b->y + b->h * half) / 256 };
    const struct bird_area rows = { 0, 0, OWN_W, OWN_H, SCENE_ROWS };
    struct bird_point by = { m->rules.pans.x * ms, m->rules.pans.y * ms };
    struct bird_plane p;
    unsigned int known = 0;

    if (v->ms == was->ms || !reads(m, v, rows))
        return;
    p = plane(v);
    bird_scene_cut(is, &p);
    is->ms = v->ms;
    pics->scenes++;
    if (ms <= LASTS)
        known = (unsigned int)bird_scene_find(was, is, bird, m->rules.frame, &by);
    else
        by = (struct bird_point){ 0, 0 };
    bird_pans(&m->rules, by, known, ms, v->ms);
}

static double looked_at(const struct bird *s, int area)
{
    const double cells = area == AREA_AUTO ? CELLS_X : max2(max2(s->cells.x, s->cells.y), 3);

    return cells * s->cell.x;
}

static void watches(struct bird_memory *m, struct view *v)
{
    struct bird_pictures *pics = bird_pics(m);
    const uint32_t spent = *(const volatile uint32_t *)&m->from_lens.spent;
    const double size = looked_at(&m->rules, (int)m->work.area);
    struct bird_plane p;

    if (!spent || m->changed == spent || !reads(m, v, bird_rest_area(m->rules.point, size)))
        return;
    p = plane(v);
    if (!bird_rests(pics->rest, pics->patch.area, &p, m->rules.point, size, pics->rests == spent) && pics->rests == spent)
        *(volatile uint32_t *)&m->changed = spent;
    pics->rests = spent;
}

static void went(struct bird_path *q, int bird, const struct view *v, struct bird_point way)
{
    struct bird_point at = { 0, 0 };

    if (bird != q->of)
        q->n = 0;
    q->of = bird;
    if (q->n)
        at = (struct bird_point){ q->at[q->n - 1].x + way.x, q->at[q->n - 1].y + way.y };
    if (q->n && (int32_t)(v->ms - q->ms[q->n - 1]) <= 0) {
        q->at[q->n - 1] = at;
        return;
    }
    if (q->n == BIRD_PATH)
        for (q->n = 0; q->n < BIRD_PATH / 2; q->n++) {
            q->seq[q->n] = q->seq[q->n + BIRD_PATH / 2];
            q->ms[q->n] = q->ms[q->n + BIRD_PATH / 2];
            q->at[q->n] = q->at[q->n + BIRD_PATH / 2];
        }
    q->seq[q->n] = v->seq;
    q->ms[q->n] = v->ms;
    q->at[q->n++] = at;
}

static struct bird_point since(const struct bird_path *q, uint32_t then, struct bird_point speed)
{
    int i = q->n - 1;
    double late, part = 0;
    struct bird_point way;

    if (i < 0)
        return (struct bird_point){ 0, 0 };
    way = q->at[i];
    while (i > 0 && (int32_t)(q->ms[i - 1] - then) > 0)
        i--;
    late = (int32_t)(q->ms[i] - then);
    if (i && late > 0) {
        part = late / (q->ms[i] - q->ms[i - 1]);
        late = 0;
    }
    way = (struct bird_point){ way.x - q->at[i].x + speed.x * late, way.y - q->at[i].y + speed.y * late };
    return part > 0 ? (struct bird_point){ way.x + part * (q->at[i].x - q->at[i - 1].x), way.y + part * (q->at[i].y - q->at[i - 1].y) } : way;
}

static struct bird_point goes_again(struct bird_path *q, const struct bird *s, uint32_t then, struct bird_point by)
{
    const struct bird_point end = q->at[q->n - 1], from = { end.x - by.x, end.y - by.y };

    for (int i = 0; i < q->n; i++)
        if (q->of != s->main || (int32_t)(q->ms[i] - then) > 0) {
            const struct bird_point on = bird_ahead(s, then, q->ms[i]);

            q->at[i] = (struct bird_point){ from.x + on.x, from.y + on.y };
        }
    q->of = s->main;
    return (struct bird_point){ q->at[q->n - 1].x - from.x, q->at[q->n - 1].y - from.y };
}

static uint32_t taken_at(const struct bird_work *t, const struct view *v, uint32_t seq)
{
    for (int i = 0; i < t->planes; i++)
        if (t->kept[i] == seq)
            return t->took[i];
    for (int i = 0; i < t->path.n; i++)
        if (t->path.seq[i] == seq)
            return t->path.ms[i];
    return v->w ? v->ms - (uint32_t)(int32_t)((int32_t)(v->seq - seq) * t->each + .5) : v->ms;
}

static int catches_up(struct bird_memory *m, struct view *q, struct bird_point *way)
{
    struct bird_point step = { 0, 0 };
    const int followed = follow(m, q, &step);

    went(&m->work.path, m->rules.main, q, step);
    *way = (struct bird_point){ way->x + step.x, way->y + step.y };
    return followed;
}

static int catch_up(struct bird_memory *m, struct view *v, uint32_t then, struct bird_point *way)
{
    struct bird_work *t = &m->work;
    struct bird_cut *c = &bird_pics(m)->part;
    int at = nearest_kept(t, then), followed;
    struct view q = kept_at(m, at);

    m->perf.catch_ups++;
    c->on = 0;
    if (t->kept[at] && __builtin_abs((int32_t)(then - q.ms)) <= LASTS) {
        const struct bird_point from = bird_ahead(&m->rules, then, q.ms);

        cut_out(m, &q, from);
        if (c->on) {
            *way = from;
            t->path.n = 0;
            went(&t->path, m->rules.main, &q, *way);
        }
    }
    if (!c->on) {
        *way = goes_again(&t->path, &m->rules, then, *way);
        return 0;
    }
    for (followed = 1; at != t->newest;) {
        at = (at + 1) % t->planes;
        if (!t->kept[at])
            continue;
        q = kept_at(m, at);
        followed = catches_up(m, &q, way);
    }
    return t->kept[at] == v->seq || !v->w ? followed : catches_up(m, v, way);
}
