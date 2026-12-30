/* SPDX-License-Identifier: GPL-3.0-only */

static int net_busy(const struct bird_memory *m) { return __atomic_load_n(&m->exam.state, __ATOMIC_ACQUIRE) == EXAM_ASKED; }

static void halve(uintptr_t mem, const struct bird_net_part *p)
{
    const unsigned w = p->in_row, rows = p->planes * (p->in_plane / w);
    const int16_t *in = (const int16_t *)(mem + p->source);
    int16_t *out = (int16_t *)(mem + p->in);

    flush(mem + p->source, p->planes * p->in_plane * 8u);
    for (unsigned y = 0; y < rows; y++, in += w * 4u, out += w)
        for (unsigned x = 0; x < w; x += 8) {
            const unsigned at = x + 8 > w ? w - 8 : x;
            const int16x8x2_t a = vld2q_s16(in + at * 2u), b = vld2q_s16(in + at * 2u + w * 2u);

            s16x8_to(out + at, vmaxq_s16(vmaxq_s16(a.val[0], a.val[1]), vmaxq_s16(b.val[0], b.val[1])));
        }
    flush(mem + p->in, p->planes * p->in_plane * 2u);
}

static int worth(int token, float v)
{
    const uint16_t *tokens = (const uint16_t *)(uintptr_t)TOKENS;
    const float *curve = (const float *)(uintptr_t)TOKEN_CURVES;
    int low = 298, high = 1000;

    for (int i = 0; tokens[i] != token; i++, curve += 1000)
        if (i == 23)
            return 0;
    while (low < high) {
        int m = (low + high) / 2;

        if (curve[m] < v)
            low = m + 1;
        else
            high = m;
    }
    return low;
}

enum { FOUND = 32, BIRD_AND_WHOLE = 4, OBJECT = 4, CLASSES = 5 };
struct found { int cls, score; double x, y, w, h; };

static int place_for(struct found *f, int *n)
{
    int least = 0;

    if (*n < FOUND) {
        f[*n].score = 0;
        return (*n)++;
    }
    for (int i = 1; i < FOUND; i++)
        least = f[i].score < f[least].score ? i : least;
    return least;
}

static int hits_in(const struct bird_net *net, uintptr_t mem, struct found *f)
{
    static const uint8_t box[2][3][2] = { { { 7, 7 }, { 60, 60 } }, { { 80, 80 }, { 160, 140 }, { 200, 200 } } };
    int n = 0;

    for (int stage = 0; stage < 2; stage++) {
        const struct bird_net_out *o = stage ? &net->coarse : &net->fine;
        const double scale = o->scale;
        const int16_t least = (int16_t)max2(-2.1972245773362196 / scale, -32767);

        for (int a = 0; a < o->anchors; a++)
            for (int y = 0; y < o->h; y++) {
                const int16_t *row = (const int16_t *)(mem + o->at) + a * o->step * o->plane + y * (int)o->row;
                const int16_t *thing_at = row + OBJECT * o->plane;
                int16x8_t top = s16x8(thing_at + o->w - 8);
                int most;

                for (int x = 0; x < o->w - 8; x += 8)
                    top = vmaxq_s16(top, s16x8(thing_at + x));
                most = vmaxvq_s16(top);
                for (int x = 0; x < o->w && most >= least; x++) {
                    const int16_t *at = row + x;
                    int to;
                    struct found b = { 0, 0, 0, 0, 0, 0 };
                    double thing = at[OBJECT * o->plane] * scale;

                    if (at[OBJECT * o->plane] < least)
                        continue;
                    thing = share(thing);
                    for (int c = 0; c < 6; c++) {
                        const int says = at[(CLASSES + c) * o->plane];
                        const double v = says < least ? 0 : share(says * scale) * thing;
                        const int score = v < .1f ? 0 : worth(c << 8 | stage << 4 | (2 * stage + a), (float)v);

                        if (score > b.score) {
                            b.score = score;
                            b.cls = c;
                        }
                    }
                    if (!b.score)
                        continue;
                    b.x = (share(at[0] * scale) + x) / o->w * net->w;
                    b.y = (share(at[o->plane] * scale) + y) / o->h * net->h;
                    b.w = box[stage][a][0] * ex(min2(at[2 * o->plane] * scale, 20));
                    b.h = box[stage][a][1] * ex(min2(at[3 * o->plane] * scale, 20));
                    to = place_for(f, &n);
                    if (b.score > f[to].score)
                        f[to] = b;
                }
            }
    }
    return n;
}

int z8_bird_decode(const struct bird_net *net, uintptr_t mem, struct found *f)
{
    int n = hits_in(net, mem, f), kept = 0;

    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n && f[i].score; j++) {
            const struct found *a = f + i, *b = f + j;
            int both = a->cls + b->cls == BIRD_AND_WHOLE && a->cls * b->cls == 0;

            if (!b->score || (a->cls != b->cls && !both) || mag(a->x - b->x) >= .4 * (a->w + b->w) || mag(a->y - b->y) >= .4 * (a->h + b->h))
                continue;
            f[both ? (a->cls ? j : i) : b->score > a->score ? i : j].score = 0;
        }
    for (int i = 0; i < n; i++) {
        struct found b = f[i];
        int j = kept;

        if (!b.score)
            continue;
        for (; j > 0 && f[j - 1].score < b.score; j--)
            f[j] = f[j - 1];
        f[j] = b;
        kept++;
    }
    return imin(kept, BIRD_HITS);
}

static double blur_of(const struct bird_net *net, uintptr_t mem, const struct found *b)
{
    const struct bird_net_out *o = &net->coarse;
    const unsigned at = net->way + 3u;
    const int16_t *q = (const int16_t *)(mem + o->at) + at * o->plane;
    const double sx = (double)o->w / net->w, sy = (double)o->h / net->h;
    const int x0 = iclip((int)((b->x - b->w / 2) * sx), 0, o->w - 1), x1 = iclip((int)((b->x + b->w / 2) * sx), x0, o->w - 1), y0 = iclip((int)((b->y - b->h / 2) * sy), 0, o->h - 1), y1 = iclip((int)((b->y + b->h / 2) * sy), y0, o->h - 1);
    double v = 0;

    if (at >= o->channels)
        return 0;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            v += q[y * (int)o->row + x];
    return v * o->scale / ((x1 - x0 + 1) * (y1 - y0 + 1));
}

static int examine(const struct bird_net *net, const struct bird_exam *e, struct bird_hit *hit)
{
    const uintptr_t mem = e->engine.mem;
    struct found f[FOUND];
    int n, kept = 0;

    flush(mem, 6u * net->w * net->h);
    for (int i = 0; i < net->parts; i++) {
        if (net->part[i].in != net->part[i].source)
            halve(mem, net->part + i);
        if (!bird_engine_run(&e->engine, i, net->part + i))
            return -1;
    }
    flush(mem + net->fine.at, net->fine.channels * net->fine.plane * 2u);
    flush(mem + net->coarse.at, net->coarse.channels * net->coarse.plane * 2u);
    n = z8_bird_decode(net, mem, f);
    for (int i = 0; i < n; i++) {
        if (bird_too_small(f[i].cls, max2(f[i].w, f[i].h)))
            continue;
        hit[kept] = bird_hit(f[i].cls, f[i].score, (e->x + f[i].x / net->w * e->w) / 384, (e->y + f[i].y / net->h * e->h) / 256, f[i].w / net->w * e->w / 384, f[i].h / net->h * e->h / 256);
        hit[kept].blur = blur_of(net, mem, f + i);
        kept++;
    }
    return kept;
}

int z8_bird_af_exam(void)
{
    struct bird_memory *m = bird_mem();

    if (!m || !net_busy(m))
        return 0;
    m->exam.n = examine(&m->work.net, &m->exam, m->exam.hit);
    m->exam.count++;
    __atomic_store_n(&m->exam.state, EXAM_DONE, __ATOMIC_RELEASE);
    return 1;
}

static void examiner_task(void *context)
{
    (void)context;
    for (;;)
        if (!z8_bird_af_exam())
            sleep_task(IDLE);
}

static int net_start(struct bird_memory *m)
{
    if (!m->exam.task)
        m->exam.task = start_task(examiner_task, EXAMINER_PRIORITY, 3, (uintptr_t)m - BIRD_HEAP_MEM_OFF + BIRD_HEAP_STACK_OFF, BIRD_HEAP_STACK_SIZE);
    return m->exam.task;
}

static int fits(const struct bird_net *q, const struct bird_net_out *o, int anchors)
{
    return o->anchors == anchors && o->step >= BIRD_NET_READ && o->step * anchors <= o->channels && o->w >= 8 && o->h && o->row >= o->w && o->plane >= o->row * o->h
        && o->at % 2 == 0 && o->at < q->room && (uint64_t)o->channels * o->plane * 2u <= q->room - o->at && o->scale > 0;
}

static int usable(const struct bird_net *q)
{
    if (q->tag != BIRD_NET_TAG || q->version != BIRD_NET_VERSION || q->finder != bird_engine_finder() || !q->parts || q->parts > BIRD_NET_PARTS
        || q->w < 128 || q->w > 640 || q->w % 32 || q->h < 128 || q->h > 480 || q->h % 32 || q->room < 6u * q->w * q->h || !fits(q, &q->fine, 2) || !fits(q, &q->coarse, 3) || q->way + 3 > q->coarse.channels)
        return 0;
    for (int i = 0; i < q->parts; i++) {
        const struct bird_net_part *p = q->part + i;
        const uint64_t in = (uint64_t)p->planes * p->in_plane * 2u;

        if (p->in_row < 8 || p->in + in > q->room || p->source + (p->in == p->source ? in : in * 4u) > q->room || p->out >= q->room)
            return 0;
    }
    return 1;
}

static int net_ready(struct bird_memory *m)
{
    struct bird_net *net = &m->work.net;
    const uint32_t *from;

    if (!bird_engine_open(&m->exam.engine, 0))
        return 0;
    from = (const uint32_t *)(m->exam.engine.file + BIRD_NET_AT);
    for (unsigned i = 0; i < sizeof *net / 4u; i++)
        ((uint32_t *)net)[i] = from[i];
    return usable(net) && bird_engine_open(&m->exam.engine, net->room);
}

static int net_ask(struct bird_memory *m, const struct bird_tap *tap, struct bird_view win)
{
    struct bird_exam *e = &m->exam;
    const struct bird_net *net = &m->work.net;

    if (!bird_engine_open(&e->engine, net->room))
        return 0;
    e->w = iclip((int)(win.width * 384 + .5), 12, 384);
    e->h = iclip((int)(win.width * 256 + .5), 8, 256);
    e->x = iclip((int)(win.x * 384 + (win.width * 384 - e->w) / 2 + .5), 0, 384 - e->w);
    e->y = iclip((int)(win.y * 256 + (win.width * 256 - e->h) / 2 + .5), 0, 256 - e->h);
    if (!bird_crop(tap, e->x, e->y, e->w, e->h, net->w, net->h, (int16_t *)e->engine.mem))
        return 0;
    e->picture = tap->seq;
    __atomic_store_n(&e->state, EXAM_ASKED, __ATOMIC_RELEASE);
    wake_task(e->task);
    return 1;
}

static int net_answer(struct bird_memory *m, struct bird_hit *hit)
{
    struct bird_exam *e = &m->exam;
    int n;

    if (__atomic_load_n(&e->state, __ATOMIC_ACQUIRE) != EXAM_DONE)
        return -1;
    n = e->n;
    for (int i = 0; i < n; i++)
        hit[i] = e->hit[i];
    __atomic_store_n(&e->state, EXAM_FREE, __ATOMIC_RELEASE);
    return n;
}
